/*
 *  solarsys.cpp
 *  PHD Guiding
 *
 *  Solar system detection capabilities created by Leo Shatz,
 *  extended by Bruce Waddington
 *  Copyright (c) 2023-2026 PHD2 Developers
 *  All rights reserved.
 *
 *  This source code is distributed under the following "BSD" license
 *  Redistribution and use in source and binary forms, with or without
 *  modification, are permitted provided that the following conditions are met:
 *    Redistributions of source code must retain the above copyright notice,
 *     this list of conditions and the following disclaimer.
 *    Redistributions in binary form must reproduce the above copyright notice,
 *     this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 *    Neither the name of openphdguiding.org nor the names of its
 *     contributors may be used to endorse or promote products derived from
 *     this software without specific prior written permission.
 *
 *  THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 *  AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 *  IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 *  ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
 *  LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 *  CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 *  SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 *  INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 *  CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 *  ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 *  POSSIBILITY OF SUCH DAMAGE.
 *
 */

#include "phd.h"
#include "solarsys.h"
// #include "solarsys_tool.h"

#include <algorithm>
#include <numeric>
#include <opencv2/features2d.hpp>

#if ((wxMAJOR_VERSION < 3) && (wxMINOR_VERSION < 9))
# define wxPENSTYLE_DOT wxDOT
#endif

// Using OpenCV namespace
using namespace cv;

// Gaussian weights lookup table for contour processing
#define GAUSSIAN_SIZE 2000
static float gaussianWeight[GAUSSIAN_SIZE];

// Initialize SolarSystem detection module
SolarSystemObject::SolarSystemObject()
{
    m_paramDetectionPaused = false;
    m_paramRoiEnabled = false;
    m_prevCaptureActive = false;
    m_detected = false;
    m_radius = 0;
    m_searchRegion = 0;
    m_prevSearchRegion = 0;
    m_starProfileSize = 50;
    m_measuringSharpnessMode = false;
    m_unknownHFD = true;
    m_focusSharpness = 0;
    m_paramResamplingEnabled = false;
    m_lostTargetEvents = 0;
    m_totalGuidedSamples = 0;

    m_center_x = m_center_y = 0;

    m_userLClick = false;
    m_roiActive = false;
    m_detectionCounter = 0;
    m_clicked_x = 0;
    m_clicked_y = 0;
    m_prevClickedPoint = Point2f(0, 0);
    m_diskContour.clear();
    m_paramShowContours = false;
    m_paramShowMinMaxDiameters = false;
    m_frameWidth = 0;
    m_frameHeight = 0;
    m_eccentricity = 0;
    m_angle = 0;
    m_lastElapsedTime = 0;

    // Build gaussian weighting function table used for circle feature detection
    float sigma = 1.0;
    memset(gaussianWeight, 0, sizeof(gaussianWeight));
    for (double x = 0; x < 20; x += 0.01)
    {
        int i = x * 100 + 0.5;
        if (i < GAUSSIAN_SIZE)
            gaussianWeight[i] += exp(-(pow(x, 2) / (2 * pow(sigma, 2))));
    }

    // Set some rational default values to avoid any uninitialized variable errors; but actual, profile-driven
    // values will be handled by SolarSystemTool
    InitializeDetectionParams();

    // Remove the alert dialog setting for pausing SSG detection
    // pConfig->Global.DeleteEntry(PauseSsgDetectionAlertEnabledKey());
    m_distanceStats = new DescriptiveStats();
    m_retryingFind = false;
}

SolarSystemObject::~SolarSystemObject()
{
    delete m_distanceStats;
}

// Report detected object size or sharpness depending on measurement mode
double SolarSystemObject::GetHFD()
{
    if (m_unknownHFD)
        return std::nan("1");
    if (m_measuringSharpnessMode)
        return m_focusSharpness;
    else
        return m_detected ? m_radius : 0;
}

wxString SolarSystemObject::GetHfdLabel()
{
    if (m_measuringSharpnessMode)
        return _("SHARPNESS: ");
    else
        return _("RADIUS: ");
}

bool SolarSystemObject::IsPixelMetrics()
{
    return !m_measuringSharpnessMode;
}

// Toggle between sharpness and radius display in the Profile window
void SolarSystemObject::ToggleSharpness()
{
    m_measuringSharpnessMode = !m_measuringSharpnessMode;
    m_unknownHFD = true;
}

void SolarSystemObject::InitializeDetectionParams()
{
    m_paramMinRadius = (double) SsgDefaultSettings::MIN_RADIUS_DEFAULT;
    m_paramMaxRadius = (double) SsgDefaultSettings::MAX_RADIUS_DEFAULT;
    m_paramLowThreshold = (double) SsgDefaultSettings::CONTOUR_THRESHOLD_DEFAULT / 2;
    m_paramHighThreshold = (double) SsgDefaultSettings::CONTOUR_THRESHOLD_DEFAULT;
    m_paramMinBlobDiameter = (double) SsgDefaultSettings::MIN_BLOB_DIAMETER_DEFAULT;
    m_paramMaxBlobDiameter = (double) SsgDefaultSettings::MAX_BLOB_DIAMETER_DEFAULT;
}

void SolarSystemObject::SetDetectionMode(DetectionModes mode)
{
    m_paramDetectionMode = mode;
    Debug.Write(
        wxString::Format("SSG: Param DetectionMode set to %s\n", mode == DetectionModes::modeBlob ? "Blob" : "Contour"));
}

void SolarSystemObject::SetMinBlobDiameter(double val)
{
    m_paramMinBlobDiameter = val;
    Debug.Write(wxString::Format("SSG: Param BlobMinDiameter set to %0.1f\n", val));
}

void SolarSystemObject::SetMaxBlobDiameter(double val)
{
    m_paramMaxBlobDiameter = val;
    Debug.Write(wxString::Format("SSG: Param BlobMaxDiameter set to %0.1f\n", val));
}

// Inversion option is needed for blob detection to work at all in eclipse conditions
void SolarSystemObject::SetBlobInversion(bool val)
{
    m_paramInvertBlob = val;
    Debug.Write(wxString::Format("SSG: Param BlobInversion set to %s\n", val ? "true" : "false"));
}

void SolarSystemObject::SetMinCntrRadius(double val)
{
    m_paramMinRadius = val;
    Debug.Write(wxString::Format("SSG: Param ContourMinRadius set to %0.1f\n", val));
}
void SolarSystemObject::SetMaxCntrRadius(double val)
{
    m_paramMaxRadius = val;
    Debug.Write(wxString::Format("SSG: Param ContourMaxRadius set to %0.1f\n", val));
}

// These are the thresholds used for Canny edge detection
void SolarSystemObject::SetContourEdgeThresholds(double highValue)
{
    m_paramHighThreshold = highValue;
    m_paramLowThreshold = (int) (highValue / 2.);
    Debug.Write(wxString::Format("SSG: Param ContourThresholds set to %0.1f, %0.1f\n", m_paramLowThreshold, highValue));
}

// Don't use the "time delay" or "variable delay" properties for stellar guiding, create a new one.  This eliminates
// the need to save/restore settings when a profile is being used for both stellar and solar system guiding.  GetGuiderCadence()
// is called from MyFrame::GetExposureDelay()
void SolarSystemObject::SetGuiderCadence(int cadenceMS)
{
    m_paramGuiderCadence = cadenceMS;
    Debug.Write(wxString::Format("SSG: Param GuiderCadence set to %d\n", cadenceMS));
}

// Suspension/resumption of user-specified guider cadence is needed for "resampling"
void SolarSystemObject::SetResamplingEnabled(bool Enabled)
{
    m_paramResamplingEnabled = Enabled;
    m_resampleCount = 0;
    m_resampleReductionCount = 0;
    if (!Enabled)
        m_distanceStats->ClearAll();
    Debug.Write(wxString::Format("SSG: Param ResamplingEnabled set to %s\n", Enabled ? "true" : "false"));
}
void SolarSystemObject::ResetGuidedDetectionStats()
{
    m_resampleCount = 0;
    m_resampleReductionCount = 0;
    m_lostTargetEvents = 0;
    m_totalGuidedSamples = 1;
}
// The Sobel operator can be used to detect edges in an image, which are more
// pronounced in focused images. You can apply the Sobel operator to the image
// and calculate the sum or mean of the absolute values of the gradients.
double SolarSystemObject::ComputeSobelSharpness(const Mat& img) const
{
    Mat grad_x, grad_y;
    Sobel(img, grad_x, CV_32F, 1, 0);
    Sobel(img, grad_y, CV_32F, 0, 1);

    Mat grad;
    magnitude(grad_x, grad_y, grad);

    double sharpness = cv::mean(grad)[0];
    return sharpness;
}

// Calculate focus metrics around the updated tracked position
double SolarSystemObject::CalcSharpness(const Mat& FullFrame, const Point2f& clickedPoint, bool detectionResult) const
{
    double scaleFactor;
    cv::Scalar meanSignal;
    Mat focusRoi;
    int focusX;
    int focusY;

    if (detectionResult)
    {
        focusX = m_center_x;
        focusY = m_center_y;
    }
    else if (norm(clickedPoint))
    {
        focusX = clickedPoint.x;
        focusY = clickedPoint.y;
    }
    else
    {
        // Compute scaling factor to normalize the signal
        meanSignal = cv::mean(focusRoi);
        scaleFactor = meanSignal[0] ? (65536.0 / 256) / meanSignal[0] : 1.0;

        // For failed auto selected disk use entire frame for sharpness calculation
        FullFrame.convertTo(focusRoi, CV_32F, scaleFactor);
        return ComputeSobelSharpness(focusRoi);
    }

    const int focusSize = m_paramMaxRadius * 3 / 2.0;
    focusX = wxMax(0, focusX - focusSize / 2);
    focusX = wxMax(0, wxMin(focusX, m_frameWidth - focusSize));
    focusY = wxMax(0, focusY - focusSize / 2);
    focusY = wxMax(0, wxMin(focusY, m_frameHeight - focusSize));
    Rect focusSubFrame = Rect(focusX, focusY, focusSize, focusSize);
    focusRoi = FullFrame(focusSubFrame);

    meanSignal = cv::mean(focusRoi);
    scaleFactor = meanSignal[0] ? (65536.0 / 256) / meanSignal[0] : 1.0;

    focusRoi.convertTo(focusRoi, CV_32F, scaleFactor);
    return ComputeSobelSharpness(focusRoi);
}

// Get current detection status, independent of detection mode
wxString SolarSystemObject::GetDetectionStatus()
{
    return wxString::Format(_("Disk at (%.1f, %.1f) diameter=%d"), m_center_x, m_center_y, 2 * m_radius);
}

// Update state used to visualize internally detected features (contours and bounding circles)
void SolarSystemObject::SetShowContours(bool state)
{
    m_syncLock.Lock();
    m_diskContour.clear();
    m_paramShowContours = state;
    m_syncLock.Unlock();
}

// Helper for visualizing detection diameters and internal features
void SolarSystemObject::VisualHelper(wxDC& dc, const Star& diskObject, double scaleFactor)
{
    // Do nothing if no visual elements are enabled
    if (!m_paramShowMinMaxDiameters && !m_paramShowContours)
        return;

    // Clip drawing region to displayed image frame
    wxImage *pImg = pFrame->pGuider->DisplayedImage();
    if (pImg)
        dc.SetClippingRegion(wxRect(0, 0, pImg->GetWidth(), pImg->GetHeight()));

    // Make sure to use transparent brush
    dc.SetBrush(*wxTRANSPARENT_BRUSH);

    // Display internally detected elements (if enabled in UI)
    if (GetShowContours())
    {
        m_syncLock.Lock();

        // Draw contour points in blob mode
        if (m_paramDetectionMode == DetectionModes::modeBlob && m_blobContour.size() > 1)
        {
            if (!m_roiActive) // For some reason SimpleBlobDetector::getBlobContours() doesn't return reliable results with roi
                              // active
            {
                dc.SetPen(wxPen(wxColour(255, 255, 0), 2, wxPENSTYLE_SOLID));
                for (auto contourPoint = m_blobContour.begin(); contourPoint < m_blobContour.end(); contourPoint++)
                {
                    dc.DrawCircle((contourPoint->x + m_roiRect.x) * scaleFactor, (contourPoint->y + m_roiRect.y) * scaleFactor,
                                  2);
                }
            }
        }
        else if (m_diskContour.size() > 1)
        {
            dc.SetPen(wxPen(wxColour(230, 0, 0), 2, wxPENSTYLE_SOLID));
            for (const Point2f& contourPoint : m_diskContour)
                dc.DrawCircle((contourPoint.x + m_roiRect.x) * scaleFactor, (contourPoint.y + m_roiRect.y) * scaleFactor, 2);
        }

        m_syncLock.Unlock();
    }

    // Reset clipping region (don't clip min/max circles)
    dc.DestroyClippingRegion();

    // Display min/max diameters for visual feedback
    if (m_paramShowMinMaxDiameters)
    {
        if (pFrame->CaptureActive && pImg)
        {
            int x = 0;
            int y = 0;
            const wxString labelTextMin("min diameter");
            const wxString labelTextMax("max diameter");
            if (m_detected)
            {
                x = int(diskObject.X * scaleFactor + 0.5);
                y = int(diskObject.Y * scaleFactor + 0.5);
            }
            else if (m_clicked_x != 0 && m_clicked_y != 0)
            {
                x = m_clicked_x * scaleFactor;
                y = m_clicked_y * scaleFactor;
            }
            else
            {
                x = pImg->GetWidth() / 2;
                y = pImg->GetHeight() / 2;
            }
            int radius = int(m_radius * scaleFactor + 0.5);
            float minRadius;
            float maxRadius;
            if (m_paramDetectionMode == DetectionModes::modeBlob)
            {
                minRadius = (m_paramMinBlobDiameter / 2.0) * scaleFactor;
                maxRadius = (m_paramMaxBlobDiameter / 2.0) * scaleFactor;
            }
            else
            {
                minRadius = m_paramMinRadius * scaleFactor;
                maxRadius = m_paramMaxRadius * scaleFactor;
            }
            int minRadius_x = x + minRadius;
            int maxRadius_x = x + maxRadius;
            int lineMin_x = x;
            int lineMax_x = x;

            // Center the elements at the tracking point
            {
                minRadius_x = maxRadius_x = x;
                lineMin_x -= minRadius;
                lineMax_x -= maxRadius;
            }

            // Draw min and max diameters legends
            dc.SetPen(wxPen(wxColour(230, 130, 30), 1, wxPENSTYLE_DOT));
            dc.SetTextForeground(wxColour(230, 130, 30));
            dc.DrawLine(lineMin_x, y - 5, lineMin_x + minRadius * 2, y - 5);
            dc.DrawCircle(minRadius_x, y, minRadius);
            dc.DrawText(labelTextMin, minRadius_x - dc.GetTextExtent(labelTextMin).GetWidth() / 2,
                        y - 10 - dc.GetTextExtent(labelTextMin).GetHeight());

            dc.SetPen(wxPen(wxColour(130, 230, 30), 1, wxPENSTYLE_DOT));
            dc.SetTextForeground(wxColour(130, 230, 30));
            dc.DrawLine(lineMax_x, y + 5, lineMax_x + maxRadius * 2, y + 5);
            dc.DrawCircle(maxRadius_x, y, maxRadius);
            dc.DrawText(labelTextMax, maxRadius_x - dc.GetTextExtent(labelTextMax).GetWidth() / 2, y + 5);
        }
    }
}

void SolarSystemObject::CalcLineParams(const CircleDescriptor& p1, const CircleDescriptor& p2,
                                       LineParameters *lineParameters) const
{
    float dx = p1.x - p2.x;
    float dy = p1.y - p2.y;
    if ((p1.radius == 0) || (p2.radius == 0) || (dx * dx + dy * dy < 3))
    {
        lineParameters->valid = false;
        lineParameters->vertical = false;
        lineParameters->slope = 0;
        lineParameters->b = 0;
        return;
    }
    // Check to see if line is vertical
    if (fabs(p1.x - p2.x) < 1)
    {
        // Vertical line, slope is undefined
        lineParameters->valid = true;
        lineParameters->vertical = true;
        lineParameters->slope = std::numeric_limits<double>::infinity();
        lineParameters->b = 0;
    }
    else
    {
        // Calculate slope (m) and y-intercept (b) for a non-vertical line
        lineParameters->valid = true;
        lineParameters->vertical = false;
        lineParameters->slope = (p2.y - p1.y) / (p2.x - p1.x);
        lineParameters->b = p1.y - (lineParameters->slope * p1.x);
    }
}

// Calculate score for given point
static float CalcContourScore(float *radius, Point2f pointToMeasure, const std::vector<Point2f>& diskContour, int minRadius,
                              int maxRadius)
{
    std::vector<float> distances;
    distances.reserve(diskContour.size());
    float minIt = FLT_MAX;
    float maxIt = FLT_MIN;

    for (const auto& contourPoint : diskContour)
    {
        float distance = norm(contourPoint - pointToMeasure);
        if (distance >= minRadius && distance <= maxRadius)
        {
            minIt = wxMin(minIt, distance);
            maxIt = wxMax(maxIt, distance);
            distances.push_back(distance);
        }
    }

    // Note: calculating histogram on 0-sized data can create a crash.
    // Reject small sets of points as they usually aren't related to the features
    // we are looking for.
    if (distances.size() < 16)
    {
        *radius = 0;
        return 0;
    }

    // Calculate the number of bins
    int bins = int(std::sqrt(distances.size()) + 0.5) | 1;
    float range[] = { std::floor(minIt), std::ceil(maxIt) };
    const float *histRange[] = { range };

    // Calculate the histogram
    Mat hist;
    Mat distData(distances); // Use vector directly to create Mat object
    cv::calcHist(&distData, 1, nullptr, Mat(), hist, 1, &bins, histRange, true, false);

    // Find the peak of the histogram
    double max_value;
    Point max_loc;
    cv::minMaxLoc(hist, nullptr, &max_value, nullptr, &max_loc);
    int max_idx = max_loc.y;

    // Middle of the bin
    float peakDistance = range[0] + (max_idx + 0.5) * ((range[1] - range[0]) / bins);

    float scorePoints = 0;
    for (float distance : distances)
    {
        int index = fabs(distance - peakDistance) * 100 + 0.5;
        if (index < GAUSSIAN_SIZE)
            scorePoints += gaussianWeight[index];
    }

    // Normalize score by total number points in the contour
    *radius = peakDistance;
    return scorePoints / diskContour.size();
}

// In contour mode, evaluation of candidate contours is multi-threaded
class AsyncCalcScoreThread : public wxThread
{
public:
    std::vector<Point2f> points;
    std::vector<Point2f> contour;
    Point2f center;
    float radius;
    float threadBestScore;
    int minRadius;
    int maxRadius;

public:
    AsyncCalcScoreThread(float bestScore, const std::vector<Point2f>& diskContour, std::vector<Point2f> *workLoad,
                         int min_radius, int max_radius)
        : wxThread(wxTHREAD_JOINABLE), threadBestScore(bestScore), contour(diskContour), points(*workLoad),
          minRadius(min_radius), maxRadius(max_radius)
    {
        radius = 0;
    }
    // A thread function to run HoughCircles method. Contour mode is looking for circular objects
    wxThread::ExitCode Entry()
    {
        for (const Point2f& point : points)
        {
            float score = ::CalcContourScore(&radius, point, contour, minRadius, maxRadius);
            if (score > threadBestScore)
            {
                threadBestScore = score;
                radius = radius;
                center.x = point.x;
                center.y = point.y;
            }
        }
        return this;
    }
};

// Find best circle candidate for contour-based detection
int SolarSystemObject::RefineDiskCenter(float *bestScore, CircleDescriptor *diskCenter, const std::vector<Point2f>& diskContour,
                                        int minRadius, int maxRadius, float searchRadius, float resolution) const
{
    const int maxWorkloadSize = 256;
    const Point2f center = { diskCenter->x, diskCenter->y };
    std::vector<AsyncCalcScoreThread *> threads;

    // Check all points within small circle for search of higher score
    int threadCount = 0;
    bool useThreads = true;
    int workloadSize = 0;
    std::vector<Point2f> workload;
    workload.reserve(maxWorkloadSize);
    for (float x = diskCenter->x - searchRadius; x < diskCenter->x + searchRadius; x += resolution)
        for (float y = diskCenter->y - searchRadius; y < diskCenter->y + searchRadius; y += resolution)
        {
            Point2f pointToMeasure = { x, y };
            float dist = norm(pointToMeasure - center);
            if (dist > searchRadius)
                continue;

            // When finished creating a workload, create and run new processing thread
            if (useThreads && (workloadSize++ >= maxWorkloadSize))
            {
                AsyncCalcScoreThread *thread =
                    new AsyncCalcScoreThread(*bestScore, diskContour, &workload, minRadius, maxRadius);
                if ((thread->Create() == wxTHREAD_NO_ERROR) && (thread->Run() == wxTHREAD_NO_ERROR))
                {
                    threads.push_back(thread);
                    workload.clear();
                    workloadSize = 0;
                    threadCount++;
                }
                else
                {
                    useThreads = false;
                    Debug.Write(_("RefineDiskCenter: failed to start a thread\n"));
                }
            }
            workload.push_back(pointToMeasure);
        }

    // Process remaining points locally
    for (const Point2f& point : workload)
    {
        float radius;
        float score = ::CalcContourScore(&radius, point, diskContour, minRadius, maxRadius);
        if (score > *bestScore)
        {
            *bestScore = score;
            diskCenter->radius = radius;
            diskCenter->x = point.x;
            diskCenter->y = point.y;
        }
    }

    // Wait for all threads to terminate and process their results
    for (auto thread : threads)
    {
        thread->Wait();
        if (thread->threadBestScore > *bestScore)
        {
            *bestScore = thread->threadBestScore;
            diskCenter->radius = thread->radius;
            diskCenter->x = thread->center.x;
            diskCenter->y = thread->center.y;
        }

        delete thread;
    }
    return threadCount;
}

// An algorithm to find contour center
float SolarSystemObject::FindContourCenter(CircleDescriptor *diskCenter, CircleDescriptor *smallestCircle,
                                           std::vector<Point2f> *diskContour, Moments *mu, int minRadius, int maxRadius) const
{
    float score;
    float maxScore = 0;
    float bestScore = 0;
    float radius = 0;
    int searchRadius = smallestCircle->radius / 2;
    Point2f pointToMeasure;
    std::vector<WeightedCircle> WeightedCircles;
    WeightedCircles.reserve(searchRadius * 2);

    // When center of mass (centroid) wasn't found use smallest circle for
    // measurement
    if (!m_DiameterLineParameters.valid)
    {
        pointToMeasure.x = smallestCircle->x;
        pointToMeasure.y = smallestCircle->y;
        score = CalcContourScore(&radius, pointToMeasure, *diskContour, minRadius, maxRadius);
        *diskCenter = *smallestCircle;
        diskCenter->radius = radius;
        return score;
    }

    if (!m_DiameterLineParameters.vertical && (fabs(m_DiameterLineParameters.slope) <= 1.0))
    {
        // Search along x-axis when line slope is below 45 degrees
        for (pointToMeasure.x = smallestCircle->x - searchRadius; pointToMeasure.x <= smallestCircle->x + searchRadius;
             pointToMeasure.x++)
        {
            // Count number of points of the contour which are equidistant from
            // pointToMeasure. The point with maximum score is identified as contour
            // center.
            pointToMeasure.y = m_DiameterLineParameters.slope * pointToMeasure.x + m_DiameterLineParameters.b;
            score = CalcContourScore(&radius, pointToMeasure, *diskContour, minRadius, maxRadius);
            maxScore = max(score, maxScore);
            WeightedCircle wcircle = { pointToMeasure.x, pointToMeasure.y, radius, score };
            WeightedCircles.push_back(wcircle);
        }
    }
    else
    {
        // Search along y-axis when slope is above 45 degrees
        for (pointToMeasure.y = smallestCircle->y - searchRadius; pointToMeasure.y <= smallestCircle->y + searchRadius;
             pointToMeasure.y++)
        {
            // Count number of points of the contour which are equidistant from
            // pointToMeasure. The point with maximum score is identified as contour
            // center.
            if (m_DiameterLineParameters.vertical)
                pointToMeasure.x = smallestCircle->x;
            else
                pointToMeasure.x = (pointToMeasure.y - m_DiameterLineParameters.b) / m_DiameterLineParameters.slope;
            score = CalcContourScore(&radius, pointToMeasure, *diskContour, minRadius, maxRadius);
            maxScore = max(score, maxScore);
            WeightedCircle wcircle = { pointToMeasure.x, pointToMeasure.y, radius, score };
            WeightedCircles.push_back(wcircle);
        }
    }

    // Find local maxima point closer to center of mass,
    // this will help not to select center of a dark disk
    int bestIndex = 0;
    float bestCenterOfMassDistance = 999999;
    Point2f centroid = { float(mu->m10 / mu->m00), float(mu->m01 / mu->m00) };
    for (int i = 1; i < WeightedCircles.size() - 1; i++)
    {
        if ((WeightedCircles[i].score > maxScore * 0.65) && (WeightedCircles[i].score > WeightedCircles[i - 1].score) &&
            (WeightedCircles[i].score > WeightedCircles[i + 1].score))
        {
            WeightedCircle *localMax = &WeightedCircles[i];
            Point2f center = { localMax->x, localMax->y };
            float centerOfMassDistance = norm(centroid - center);
            if (centerOfMassDistance < bestCenterOfMassDistance)
            {
                bestCenterOfMassDistance = centerOfMassDistance;
                bestIndex = i;
            }
        }
    }
    if (WeightedCircles.size() < 3)
    {
        for (int i = 0; i < WeightedCircles.size(); i++)
            if (WeightedCircles[i].score > bestScore)
            {
                bestScore = WeightedCircles[i].score;
                bestIndex = i;
            }
    }

    bestScore = WeightedCircles[bestIndex].score;
    diskCenter->radius = WeightedCircles[bestIndex].r;
    diskCenter->x = WeightedCircles[bestIndex].x;
    diskCenter->y = WeightedCircles[bestIndex].y;

    return bestScore;
}

// Find a minimum enclosing circle of the contour and also its center of mass
void SolarSystemObject::FindCenters(const std::vector<Point>& contour, CircleDescriptor *centroid, CircleDescriptor *minCircle,
                                    std::vector<Point2f> *diskContour, Moments *mu, int minRadius, int maxRadius)
{
    const std::vector<Point> *effectiveContour = &contour;
    std::vector<Point> decimatedContour;
    Point2f circleCenter;
    float circle_radius = 0;

    // Add extra margins for min/max radii allowing inclusion of contours
    // outside and inside the given range.
    maxRadius = (maxRadius * 5) / 4;
    minRadius = (minRadius * 3) / 4;

    m_eccentricity = 0;
    m_angle = 0;
    minCircle->radius = 0;
    centroid->radius = 0;
    diskContour->clear();

    // If input contour is too large, decimate it to avoid performance issues
    int decimateRatio = contour.size() > 4096 ? contour.size() / 4096 : 1;
    if (decimateRatio > 1)
    {
        decimatedContour.reserve(contour.size() / decimateRatio);
        for (int i = 0; i < contour.size(); i += decimateRatio)
            decimatedContour.push_back(contour[i]);
        effectiveContour = &decimatedContour;
    }
    diskContour->reserve(effectiveContour->size());
    minEnclosingCircle(*effectiveContour, circleCenter, circle_radius);

    if ((circle_radius <= maxRadius) && (circle_radius >= minRadius))
    {
        // Convert contour to vector of floating points
        for (int i = 0; i < effectiveContour->size(); i++)
        {
            Point pt = (*effectiveContour)[i];
            diskContour->push_back(Point2f(pt.x, pt.y));
        }

        minCircle->x = circleCenter.x;
        minCircle->y = circleCenter.y;
        minCircle->radius = circle_radius;

        // Calculate center of mass based on contour points
        *mu = cv::moments(*diskContour, false);
        if (mu->m00 > 0)
        {
            centroid->x = mu->m10 / mu->m00;
            centroid->y = mu->m01 / mu->m00;
            centroid->radius = minCircle->radius;

            // Calculate eccentricity
            double a = mu->mu20 + mu->mu02;
            double b = sqrt(4 * mu->mu11 * mu->mu11 + (mu->mu20 - mu->mu02) * (mu->mu20 - mu->mu02));
            double major_axis = sqrt(2 * (a + b));
            double minor_axis = sqrt(2 * (a - b));
            m_eccentricity = sqrt(1 - (minor_axis * minor_axis) / (major_axis * major_axis));

            // Calculate orientation (theta) in radians and convert to degrees
            float theta = 0.5 * atan2(2 * mu->mu11, (mu->mu20 - mu->mu02));
            m_angle = theta * (180.0 / CV_PI);
        }
    }
}

// Find disk center using circle matching with contours
bool SolarSystemObject::FindContoursCentroid(const Mat img8, bool roiActive, const Point2f& clickedPoint, const Rect& roiRect,
                                             bool activeRoiLimits, float distanceRoiMax, CentroidResult *centroidResult,
                                             std::vector<cv::Point2f> *SelectedDiskContour)
{
    int LowThreshold = m_paramLowThreshold;
    int HighThreshold = m_paramHighThreshold;
    int minRadius = m_paramMinRadius;
    int maxRadius = m_paramMaxRadius;

    // Apply Canny edge detection
    Debug.Write(wxString::Format("SSG: Contour find (roi:%d "
                                 "low_tr=%d,high_tr=%d,minr=%d,maxr=%d)\n",
                                 roiActive, LowThreshold, HighThreshold, minRadius, maxRadius));
    Mat edges, dilatedEdges;
    Canny(img8, edges, LowThreshold, HighThreshold, 5, true);
    dilate(edges, dilatedEdges, Mat(), Point(-1, -1), 2);

    // Find contours
    std::vector<std::vector<Point>> contours;
    cv::findContours(dilatedEdges, contours, RETR_LIST, CHAIN_APPROX_NONE);

    // Find total number of contours. If the number is too large, it means that
    // edge detection threshold value is possibly too low, or we'll need to
    // decimate number of points before further processing to avoid performance
    // issues.
    int totalPoints = 0;
    for (const auto& contour : contours)
    {
        totalPoints += contour.size();
    }
    if (totalPoints > 512 * 1024)
    {
        Debug.Write(wxString::Format("Too many contour points detected (%d)\n", totalPoints));
        wxString statusMsg = _("Too many contour points detected. Please apply pixel binning, "
                               "enable ROI, or increase the Edge Detection Threshold.");
        SetStatusMessage(statusMsg);
        pFrame->Alert(statusMsg, wxICON_WARNING);
        // SsgTool::UpdateContourInfoStats(0, totalPoints);
        return false;
    }

    // Iterate between sets of contours to find the best match
    int contourAllCount = 0;
    int contourMatchingCount = 0;
    float bestScore = 0;
    std::vector<Point2f> bestContour;
    CircleDescriptor bestCircle = { 0 };
    CircleDescriptor bestCentroid = { 0 };
    CircleDescriptor bestDiskCenter = { 0 };
    bestContour.clear();
    int maxThreadsCount = 0;
    for (const auto& contour : contours)
    {
        // Ignore contours with small number of points
        if (contour.size() < 32)
            continue;

        // Find the smallest circle encompassing contour of the object
        // and also center of mass within the contour.
        cv::Moments mu;
        std::vector<Point2f> diskContour;
        CircleDescriptor circle = { 0 };
        CircleDescriptor centroid = { 0 };
        CircleDescriptor diskCenter = { 0 };
        FindCenters(contour, &centroid, &circle, &diskContour, &mu, minRadius, maxRadius);

        // Skip circles not within radius range
        if ((circle.radius == 0) || (diskContour.size() == 0))
            continue;

        // Look for a point along the line connecting centers of the smallest circle
        // and center of mass which is equidistant from the outmost edge of the
        // contour. Consider this point as the best match for contour central point.
        CalcLineParams(circle, centroid, &m_DiameterLineParameters);
        float score = FindContourCenter(&diskCenter, &circle, &diskContour, &mu, minRadius, maxRadius);

        // When user clicks a point in the main window, discard detected features
        // that are far away from it, similar to manual selection of stars in PHD2.
        Point2f circlePoint = { roiRect.x + diskCenter.x, roiRect.y + diskCenter.y };
        if (activeRoiLimits && (norm(clickedPoint - circlePoint) > distanceRoiMax))
            score = 0;

        // Refine the best fit
        if (score > 0.01)
        {
            float searchRadius = 20 * m_eccentricity + 3;
            int threadCount = RefineDiskCenter(&score, &diskCenter, diskContour, minRadius, maxRadius, searchRadius);
            maxThreadsCount = max(maxThreadsCount, threadCount);
            if (score > bestScore * 0.8)
                threadCount = RefineDiskCenter(&score, &diskCenter, diskContour, minRadius, maxRadius, 0.5, 0.1);
            maxThreadsCount = max(maxThreadsCount, threadCount);
        }

        // Select best fit based on highest score
        if (score > bestScore)
        {
            bestScore = score;
            bestDiskCenter = diskCenter;
            bestCentroid = centroid;
            bestContour = diskContour;
            bestCircle = circle;
        }
        contourMatchingCount++;
    }

    // Publish detection stats
    Debug.Write(wxString::Format("SSG: Contour find result (t=%d): r=%.1f, x=%.1f, y=%.1f, "
                                 "score=%.3f, contours=%d/%d, threads=%d\n",
                                 m_SolarSystemObjWatchdog.Time(), bestDiskCenter.radius, roiRect.x + bestDiskCenter.x,
                                 roiRect.y + bestDiskCenter.y, bestScore, contourMatchingCount, contourAllCount,
                                 maxThreadsCount));

    // Debug.Write(wxString::Format("Centroids:,%0.2f,%0.2f,%0.2f,%0.2f\n", blobX, blobY, bestDiskCenter.x, bestDiskCenter.y));
    // //testing only

    // SsgTool::UpdateContourInfoStats(contourMatchingCount, bestContour.size());
    // SsgTool::UpdateScoreStats(bestScore);

    if (bestDiskCenter.radius > 0)
    {
        centroidResult->mode = DetectionModes::modeContours;
        centroidResult->centroidX = bestDiskCenter.x + roiRect.x;
        centroidResult->centroidY = bestDiskCenter.y + roiRect.y;
        centroidResult->objectSize = cvRound(bestDiskCenter.radius);
        *SelectedDiskContour = bestContour;
        return true;
    }

    return false;
}

// Handle retries for blob-based detection.  If the object isn't found, decrease the MinBlobDiameter property
// in small steps until the object is found or until 50 attempts have been made.  MinBlobDiameter steps start at
// 80% of the MaxBlobDiameter. All attempts are done using the same image
bool SolarSystemObject::RetryBlobDetection(Mat img8, int roiX, int roiY, CentroidResult *centroidInfo,
                                           std::vector<cv::Point> *blobContour)
{
    bool done = false;
    bool found = false;
    int retryCount = 0;
    int origMinBlob = m_paramMinBlobDiameter;
    int retryLimit;
    if (m_lastElapsedTime != 0)
    {
        retryLimit = wxMin(50, std::ceil(2000. / m_lastElapsedTime)); // Don't spend more than 2 sec doing retries
    }
    else
        retryLimit = 50;
    m_paramMinBlobDiameter = 0.8 * m_paramMaxBlobDiameter;
    Debug.Write(wxString::Format("SSG: AutoFind retry started with MinBlobDiameter of %d, retry limit of %d\n",
                                 (int) m_paramMinBlobDiameter, retryLimit));
    while (!done && pFrame->CaptureActive)
    {
        found = FindBlobCentroid(img8, roiX, roiY, centroidInfo, blobContour);
        if (found)
        {
            Debug.Write(wxString::Format("SSG:: Retry detection found object at (%.1f, %.1f) with MinBlobDiameter of %d \n",
                                         m_center_x, m_center_x, (int) m_paramMinBlobDiameter));
            if (retryCount > 0)
            {
                wxString msg = GetDetectionStatus();
                pFrame->StatusMsg(msg);
                // SsgTool::UpdateToolStatus(msg);
            }
            done = true;
        }
        else
        {
            if (retryCount++ < retryLimit && m_paramMinBlobDiameter > 20)
            {
                m_paramMinBlobDiameter -= wxMax(10, 0.1 * m_paramMinBlobDiameter);
                Debug.Write(
                    wxString::Format("SSG: Retry detection with MinBlobDiameter of %d\n", (int) m_paramMinBlobDiameter));
                wxString msg = wxString::Format(_("Search # %d"), retryCount);
                pFrame->StatusMsg(msg);
                // SsgTool::UpdateToolStatus(msg);
            }
            else
            {
                Debug.Write("SSG: Retry detection, no target found, retries exhausted\n");
                // SsgTool::UpdateToolStatus(_("Object not found.  Check Min and Max blob diameters"));
                done = true;
            }
        }
    }

    // if (found)
    //     SsgTool::ChangeMinBlobDiameter(m_paramMinBlobDiameter);
    // else
    //     SsgTool::ChangeMinBlobDiameter(origMinBlob);

    return found;
}

// Find center of object using OpenCV SimpleBlobDetector - no assumptions made about shape but
// target is assumed to be bright-on-dark (unless inversion is specified in the tool); and must have a size within user-defined
// limits.
bool SolarSystemObject::FindBlobCentroid(Mat img8, int roiX, int roiY, CentroidResult *centroidInfo,
                                         std::vector<cv::Point> *blobContour) const
{
    SimpleBlobDetector::Params params;
    Mat preppedMat;

    Debug.Write(wxString::Format("SSG: MinD=%d,maxD=%d\n", (int) m_paramMinBlobDiameter, (int) m_paramMaxBlobDiameter));

    params.filterByCircularity = false;
    params.filterByConvexity = false;
    params.filterByInertia = false;
    params.minRepeatability = 2;
    // Filter by Area.
    params.filterByArea = true;
    params.minArea = m_paramMinBlobDiameter * m_paramMinBlobDiameter;
    params.maxArea = m_paramMaxBlobDiameter * m_paramMaxBlobDiameter;
    // Filter by Color.
    params.filterByColor = true;
    params.blobColor = 255;
    // Apply auto-thresholding
    params.minThreshold = 20;
    params.maxThreshold = 220;
    params.thresholdStep = 10;
    preppedMat = img8;

    if (m_paramInvertBlob)
        cv::bitwise_not(preppedMat, preppedMat);

    // Save the contours for possible display
    params.collectContours = true;
    // Storage for single keypoint which contains centroid and size info
    std::vector<KeyPoint> keypoints;

    // Set up detector with params
    Ptr<SimpleBlobDetector> detector = SimpleBlobDetector::create(params);

    // Detect blob
    blobContour->clear();
    detector->detect(preppedMat, keypoints);
    centroidInfo->mode = DetectionModes::modeBlob;
    // The returned contour is used only for display purposes when the user has chosen to look at them
    if (keypoints.size() > 0)
    {
        centroidInfo->centroidX = keypoints[0].pt.x + roiX;
        centroidInfo->centroidY = keypoints[0].pt.y + roiY;
        centroidInfo->objectSize = keypoints[0].size;
        std::vector<std::vector<cv::Point>> contours;
        contours = detector->getBlobContours();
        // Contours in the collection can include vectors that didn't satisfy the filter criteria.  So find the contour whose
        // centroid matches the centroid result from the filtered blob search.  This happens rarely and only when user is
        // looking at contours.
        if (contours.size() > 1)
        {
            int contourCounter = 0;
            for (auto pCtr = contours.begin(); pCtr != contours.end(); pCtr++)
            {
                cv::Moments moment = cv::moments(contours[contourCounter]);
                double area = moment.m00;
                if (area > 1)
                {
                    int cx = static_cast<int>(moment.m10 / moment.m00);
                    int cy = static_cast<int>(moment.m01 / moment.m00);
                    int resultX = static_cast<int>(centroidInfo->centroidX - roiX);
                    int resultY = static_cast<int>(centroidInfo->centroidY - roiY);
                    *blobContour = contours.front(); // Belt and suspenders in case the search fails
                    if (std::abs(resultX - cx) < 10 && std::abs(resultY - cy) < 10)
                    {
                        Debug.Write(wxString::Format("SSG: Choosing contour# %d of %d\n", contourCounter, contours.size()));
                        *blobContour = contours.at(contourCounter);
                        break;
                    }
                }
                contourCounter++;
            }
        }
        else
            *blobContour = contours.front();
        Debug.Write(wxString::Format("SSG: Blob find returns X:%.1f, Y:%.1f, Sz:%d\n", centroidInfo->centroidX,
                                     centroidInfo->centroidY, centroidInfo->objectSize));
    }
    else
    {
        centroidInfo->centroidX = -1.0;
        centroidInfo->centroidY = -1.0;
    }

    return centroidInfo->centroidX != -1.0;
}

// Find the targeted disk object and populate all the properties needed for
// star or disk surface
bool SolarSystemObject::FindDisk(const usImage *image, bool autoSelect, Star *pDisk)
{
    Star::FindResult Result = Star::STAR_OK;
    double newX = 0.;
    double newY = 0.;

    if (!FindSolarSystemObject(image, false))
    {
        Result = Star::STAR_ERROR;
        pDisk->Mass = 0.0;
        pDisk->SNR = 0.0;
        pDisk->HFD = 0.0;
        pDisk->X = 0;
        pDisk->Y = 0;
        pDisk->Invalidate();
    }
    else
    {
        // Use detected center of the object for guiding
        Result = Star::STAR_OK;
        newX = m_center_x;
        newY = m_center_y;
        pDisk->SNR = CalcDiskMetrics(image, newX, newY, m_searchRegion, 15, pDisk);
        pDisk->HFD = GetHFD();
    }

    // update state
    pDisk->SetXY(newX, newY);
    if (!autoSelect && pFrame->pGuider->GetState() == STATE_GUIDING)
    {
        const PHD_Point& lockPos = pFrame->pGuider->LockPosition();
        double distance;
        bool raOnly = MyFrame::GuidingRAOnly();
        if (lockPos.IsValid())
        {
            if (raOnly)
                distance = fabs(newX - lockPos.X);
            else
                distance = hypot(newX - lockPos.X, newY - lockPos.Y);
            if (m_paramResamplingEnabled)
            {
                m_distanceStats->AddValue(distance);
                if (m_distanceStats->GetCount() > 10)
                {
                    double thresh = 1.75 * m_distanceStats->GetSigma();
                    double meanV = m_distanceStats->GetMean();
                    if (!m_retryingFind && distance >= 2.0 * thresh)
                    {
                        // For a large excursion, quickly take another exposure to help suppress seeing effects.  The long
                        // guiding cadence is avoided so the 2nd exposure is essentially free in terms of elapsed time
                        SuspendGuiderCadence();
                        Debug.Write(wxString::Format("SSG: resampling after large excursion, dist: %0.1f, thresh: %0.1f\n",
                                                     distance, thresh));
                        Result = Star::FindResult::STAR_RESAMPLE;
                        pFrame->StatusMsg(_("Resampling"));
                        m_lastDistance = distance;
                        m_retryingFind = true;
                    }
                    else if (m_retryingFind)
                    {
                        // We use the 2nd sample because there are two situations: 1) the first sample was flawed or 2) there
                        // really is a large mechanical excursion underway and we need to react to it
                        m_retryingFind = false;
                        m_resampleCount++;
                        if (distance <= m_lastDistance)
                            m_resampleReductionCount++;
                        Debug.Write(wxString::Format("SSG: Resampled, new dist: %0.1f, last dist: %0.1f, success: %d / %d, "
                                                     "total_samples: %d, thresh: %0.1f\n",
                                                     distance, m_lastDistance, m_resampleReductionCount, m_resampleCount,
                                                     m_totalGuidedSamples + 1, thresh));
                        pFrame->StatusMsg(_("Guiding"));
                        ResumeGuiderCadence();
                    }
                }
            }
        }
        else
        {
            distance = 0.;
            m_retryingFind = false;
        }
    }
    else
        m_retryingFind = false;

    pDisk->SetError(Result);

    bool wasFound = Star::WasFound(Result) || m_retryingFind;
    if (pFrame->pGuider->GetState() == STATE_GUIDING)
    {
        m_totalGuidedSamples++;
        if (!wasFound)
            m_lostTargetEvents++;
        // SsgTool::UpdateDetectionStats(m_resampleCount, m_resampleReductionCount, m_lostTargetEvents, m_totalGuidedSamples);
    }
    Debug.Write(wxString::Format("SSG::Find returns %d (%d), X=%.2f, Y=%.2f, Mass=%.f, SNR=%.1f, Peak=%hu HFD=%.1f\n", wasFound,
                                 Result, newX, newY, pDisk->Mass, pDisk->SNR, pDisk->PeakVal, pDisk->HFD));
    return wasFound;
}

// Calculate metric for a solar system object
double SolarSystemObject::CalcDiskMetrics(const usImage *pImg, int center_x, int center_y, int r, int annulusWidth,
                                          Star *pDisk) const
{
    const double sigma_factor = 1.0;
    int scopeOuter = r + annulusWidth * 3;
    int scopeInner = r + annulusWidth;
    int scopeOuter2 = scopeOuter * scopeOuter;
    int scopeInner2 = scopeInner * scopeInner;
    int start_x = wxMax(0, center_x - scopeOuter);
    int end_x = wxMin(center_x + scopeOuter, pImg->Size.GetWidth() - 1);
    int start_y = wxMax(0, center_y - scopeOuter);
    int end_y = wxMin(center_y + scopeOuter, pImg->Size.GetHeight() - 1);

    const unsigned short *imgdata = pImg->ImageData;
    const int rowsize = pImg->Size.GetWidth();

    // Calculate the statistics within the larger annulus
    double snr = 0.0;
    double mass = 0;
    double sum = 0.0;
    double sq_sum = 0.0;
    int count = 0;
    const unsigned short *row = imgdata + rowsize * start_y;
    for (int y = start_y; y <= end_y; y++, row += rowsize)
    {
        for (int x = start_x; x <= end_x; x++)
        {
            int r2 = (x - center_x) * (x - center_x) + (y - center_y) * (y - center_y);
            if ((r2 < scopeOuter2) && (r2 > scopeInner2))
            {
                double pixel = (double) row[x];
                sum += pixel;
                sq_sum += pixel * pixel;
                count++;
            }
        }
    }

    // Calculate mean, variance and standard deviation in the annulus
    double mean = (count > 0) ? sum / count : 0.0;
    double variance = (count > 0) ? (sq_sum / count) - (mean * mean) : 0.0;
    double stdDev = sqrt(variance);
    int signalThreshold = mean + stdDev * sigma_factor;

    // Calculate signal and noise within the circle
    unsigned short peak_val = 0;
    double meanSignal = 0.0;
    int signalCount = 0;
    double meanNoise = 0.0;
    int noiseCount = 0;
    double noiseVariance = 0.0;
    row = imgdata + rowsize * start_y;
    for (int y = start_y; y <= end_y; y++, row += rowsize)
    {
        for (int x = start_x; x <= end_x; x++)
        {
            int r2 = (x - center_x) * (x - center_x) + (y - center_y) * (y - center_y);
            if (r2 < scopeInner2)
            {
                double pixel = (double) row[x];
                if (pixel > peak_val)
                    peak_val = pixel;
                if (pixel > signalThreshold)
                {
                    meanSignal += pixel;
                    signalCount++;
                }
            }
            else if (r2 < scopeOuter2)
            {
                double pixel = (double) row[x];
                if (pixel <= signalThreshold)
                {
                    meanNoise += pixel;
                    noiseVariance += pixel * pixel;
                    noiseCount++;
                }
            }
        }
    }

    // Use sum of all pixels considered as signal as the mass metric
    mass = meanSignal;
    meanSignal = (signalCount > 0) ? meanSignal / signalCount : 0.0;

    double noiseStdDev = 0.0;
    if (noiseCount > 0)
    {
        meanNoise /= noiseCount;
        noiseVariance = noiseVariance / noiseCount - meanNoise * meanNoise;
        noiseStdDev = sqrt(noiseVariance);
        snr = (noiseStdDev > 1) ? (meanSignal - meanNoise) / noiseStdDev : 0.0;
    }
    pDisk->SNR = snr;
    pDisk->PeakVal = peak_val;
    pDisk->Mass = mass;
    Debug.Write(
        wxString::Format("SsgDiskMetrics: signalThreshold=%d, meanSignal=%.1f, meanNoise=%.1f (stddev=%.1f), SNR=%.1f\n",
                         signalThreshold, meanSignal, meanNoise, noiseStdDev, snr));
    return snr;
}

// Find object in the given image using whichever detection mode the user has chosen.  For blob-based detection,
// and depending on user settings, the blob detection may be tried up to 50 times via calls on RetryBlobDetection()
bool SolarSystemObject::FindSolarSystemObject(const usImage *pImage, bool autoSelect)
{
    m_SolarSystemObjWatchdog.Start();

    // Default error status message
    SetStatusMessage(_("Object not found"));

    // Skip detection when paused
    if (m_paramDetectionPaused)
    {
        m_syncLock.Lock();
        m_detected = false;
        m_detectionCounter = 0;
        m_diskContour.clear();
        m_syncLock.Unlock();
        return false;
    }

    // Auto select star was requested
    if (autoSelect)
    {
        m_clicked_x = 0;
        m_clicked_y = 0;
        m_userLClick = false;
        m_detectionCounter = 0;
    }
    Point2f clickedPoint = Point2f(m_clicked_x, m_clicked_y);

    // Use ROI for CPU time optimization
    bool roiActive = false;
    int maxRadius;
    if (m_paramDetectionMode == DetectionModes::modeBlob)
    {
        maxRadius = (int) m_paramMaxBlobDiameter / 2.0;
    }
    else
    {
        maxRadius = (int) m_paramMaxRadius;
    }
    int roiRadius = (int) (maxRadius * 3 / 2.0 + 0.5);
    int roiOffsetX = 0;
    int roiOffsetY = 0;
    Mat FullFrame(pImage->Size.GetHeight(), pImage->Size.GetWidth(), CV_16UC1, pImage->ImageData);

    // Refuse to process images larger than 4096x4096 and request to use camera
    // binning
    if (FullFrame.cols > 4096 || FullFrame.rows > 4096)
    {
        Debug.Write(wxString::Format("Find solar system object: image is too large %dx%d\n", FullFrame.cols, FullFrame.rows));
        pFrame->Alert(_("ERROR: camera frame size exceeds maximum limit. Please "
                        "apply binning to reduce the frame size."),
                      wxICON_ERROR);
        m_syncLock.Lock();
        m_detected = false;
        m_detectionCounter = 0;
        m_diskContour.clear();
        m_syncLock.Unlock();
        return false;
    }

    // Limit image processing to ROI when enabled
    Mat RoiFrame;
    Rect roiRect(0, 0, pImage->Size.GetWidth(), pImage->Size.GetHeight());
    bool useROI =
        (!autoSelect && m_paramRoiEnabled && m_detected && (m_center_x < m_frameWidth) && (m_center_y < m_frameHeight) &&
         (m_frameWidth == pImage->Size.GetWidth()) && (m_frameHeight == pImage->Size.GetHeight()));
    if (useROI)
    {
        // If user has clicked to define a bounding region, this will incrementally move the region to the
        // actual center of the detected object
        if (m_userLClick && m_detectionCounter <= 4)
        {
            float blendAmt = (1.0 - m_detectionCounter / 4.0);
            int xBlend = cvRound(m_clicked_x * blendAmt + m_center_x * (1.0 - blendAmt));
            int yBlend = cvRound(m_clicked_y * blendAmt + m_center_y * (1.0 - blendAmt));
            roiOffsetX = wxMax(0, xBlend - roiRadius);
            roiOffsetY = wxMax(0, yBlend - roiRadius);
        }
        else
        {
            roiOffsetX = wxMax(0, m_center_x - roiRadius);
            roiOffsetY = wxMax(0, m_center_y - roiRadius);
        }
        int w = wxMin(roiRadius * 2, pImage->Size.GetWidth() - roiOffsetX);
        int h = wxMin(roiRadius * 2, pImage->Size.GetHeight() - roiOffsetY);
        roiRect = Rect(roiOffsetX, roiOffsetY, w, h);
        RoiFrame = FullFrame(roiRect);
        roiActive = true;
        Debug.Write(wxString::Format("SSG::Find: ROI: {x:%d, y:%d w:%d, h:%d}, full:%s, frame %u\n", roiOffsetX, roiOffsetY, w,
                                     h, "false", pImage->FrameNum));
    }
    else
    {
        RoiFrame = FullFrame;
        roiActive = false;
        Debug.Write(wxString::Format("SSG::Find: Fullframe %d X %d, frame %u\n", pImage->Size.GetWidth(),
                                     pImage->Size.GetHeight(), pImage->FrameNum));
    }

    //
    // Make sure to use 8-bit grayscale image for feature detection
    // pImage always has 16-bit pixels, but depending on camera bpp
    // we should properly scale the image.
    Mat img8;
    int bppFactor = (pImage->BitsPerPixel >= 8) ? 1 << (pImage->BitsPerPixel - 8) : 1;
    RoiFrame.convertTo(img8, CV_8U, 1.0 / bppFactor);

    // Save latest frame dimensions
    m_frameWidth = pImage->Size.GetWidth();
    m_frameHeight = pImage->Size.GetHeight();

    // ROI current state and limit
    bool activeRoiLimits = m_userLClick && m_paramRoiEnabled;
    float distanceRoiMax = maxRadius * 3 / 2.0;

    bool detectionResult = false;
    try
    {
        // Find object depending on the selected detection mode
        // Object centers are in absolute sensor coordinates regardless of ROI use
        if (m_paramDetectionMode == DetectionModes::modeBlob)
        {
            bool autoRetry = false;
            if (m_paramRetriesEnabled)
            {
                autoRetry = autoSelect || !m_paramRetryAutofindsOnly;
            }

            detectionResult = FindBlobCentroid(img8, roiOffsetX, roiOffsetY, &m_lastCentroidResult, &m_blobContour);
            if (detectionResult)
                m_lastElapsedTime = m_SolarSystemObjWatchdog.Time();
            else if (autoRetry)
            {
                detectionResult = RetryBlobDetection(img8, roiOffsetX, roiOffsetY, &m_lastCentroidResult, &m_blobContour);
            }
        }
        else
        {
            // Do slight image blurring to decrease noise impact on results
            Mat imgFiltered;
            GaussianBlur(img8, imgFiltered, cv::Size(3, 3), 1.5);
            detectionResult = FindContoursCentroid(imgFiltered, roiActive, clickedPoint, roiRect, activeRoiLimits,
                                                   distanceRoiMax, &m_lastCentroidResult, &m_diskContour);
        }
        if (detectionResult)
        {
            m_center_x = m_lastCentroidResult.centroidX;
            m_center_y = m_lastCentroidResult.centroidY;
            if (m_lastCentroidResult.mode == DetectionModes::modeBlob)
            {
                m_radius = cvRound(m_lastCentroidResult.objectSize / 2.0);
                // SsgTool::UpdateContourInfoStats(1, m_blobContour.size());
                // SsgTool::UpdateScoreStats(1.);
            }
            else
                m_radius = cvRound(m_lastCentroidResult.objectSize);
            m_searchRegion = m_radius;
            // SsgTool::UpdateCentroidInfoStats(m_lastCentroidResult.centroidX, m_lastCentroidResult.centroidY, m_radius);
        }
        // For use by visual aid for parameter tuning
        if (GetShowContours())
        {
            m_syncLock.Lock();
            m_roiRect = roiRect;
            m_syncLock.Unlock();
        }
        // Calculate sharpness of the image
        if (m_measuringSharpnessMode)
            m_focusSharpness = CalcSharpness(FullFrame, clickedPoint, detectionResult);

        // Update detection time stats
        // SsgTool::UpdateTimingStats(m_SolarSystemObjWatchdog.Time());

        if (detectionResult)
        {
            m_detected = true;
            if (m_detectionCounter++ > 3)
            {
                // Smooth search region to avoid sudden jumps in star find stats
                m_searchRegion = cvRound(m_searchRegion * 0.3 + m_prevSearchRegion * 0.7);

                // Forget about the clicked point after a few successful detections
                m_userLClick = false;
            }
            m_prevSearchRegion = m_searchRegion;
        }
        if (m_measuringSharpnessMode || detectionResult)
            m_unknownHFD = false;
    }
    catch (const wxString& msg)
    {
        POSSIBLY_UNUSED(msg);
        Debug.Write(wxString::Format("Find solar system object: exception %s\n", msg));
    }
    catch (const cv::Exception& ex)
    {
        // Handle OpenCV exceptions
        Debug.Write(wxString::Format("Find solar system object: OpenCV exception %s\n", ex.what()));
        pFrame->Alert(_("ERROR: exception occurred during image processing: change "
                        "detection parameters"),
                      wxICON_ERROR);
    }
    catch (...)
    {
        // Handle any other exceptions
        Debug.Write("Find solar system object: unknown exception\n");
        pFrame->Alert(_("ERROR: unknown exception occurred in solar system object detection"), wxICON_ERROR);
    }

    // Update data shared with other thread
    m_syncLock.Lock();
    m_roiRect = roiRect;
    if (!detectionResult)
    {
        m_detected = false;
        m_detectionCounter = 0;
        m_diskContour.clear();
    }
    m_roiActive = roiActive;
    m_prevClickedPoint = clickedPoint;
    m_syncLock.Unlock();

    return m_detected;
}
