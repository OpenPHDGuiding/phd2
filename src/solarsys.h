/*
 *  solarsys.h
 *  PHD Guiding
 *
 *  Solar system detection extensions created by Leo Shatz
 *  and extended by Bruce Waddington
 *  Copyright (c) 2023-2024 PHD2 Developers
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

#ifndef SSG_INCLUDED

#define SSG_INCLUDED

#include <opencv2/highgui.hpp>
#include <opencv2/imgproc.hpp>

// Default solar system object detection parameters values used to initialize UI and prevent
// uninitialized variable problems
enum class SsgDefaultSettings
{
    MIN_RADIUS = 1,
    MIN_RADIUS_DEFAULT = 100,
    MAX_RADIUS = 2000,
    MAX_RADIUS_DEFAULT = 1000,
    MIN_BLOB_DIAMETER_DEFAULT = 50,
    MAX_BLOB_DIAMETER_DEFAULT = 600,
    MAX_CONTOUR_THRESHOLD = 500,
    MIN_CONTOUR_THRESHOLD = 5,
    CONTOUR_THRESHOLD_DEFAULT = 200,
};

enum DetectionModes
{
    modeBlob = 1,
    modeContours = 2
};
struct CentroidResult
{
    DetectionModes mode;
    float centroidX;
    float centroidY;
    int objectSize;
};
// Solar, lunar and planetary detection state and control class
class SolarSystemObject
{
private:
    // Solar system object guiding parameters
    bool m_paramDetectionPaused;
    bool m_paramRoiEnabled;
    double m_paramMinRadius;
    double m_paramMaxRadius;
    int m_paramLowThreshold;
    int m_paramHighThreshold;
    bool m_paramResamplingEnabled;
    DetectionModes m_paramDetectionMode;
    bool m_paramShowContours;
    bool m_paramShowMinMaxDiameters;
    bool m_prevCaptureActive;
    bool m_measuringSharpnessMode;
    bool m_unknownHFD;
    double m_focusSharpness;
    int m_starProfileSize;

    float m_eccentricity;
    float m_angle;

    wxMutex m_syncLock;
    cv::Point2f m_prevClickedPoint;

    std::vector<cv::Point2f> m_diskContour;
    std::vector<cv::Point> m_blobContour;
    CentroidResult m_lastCentroidResult;
    int m_frameWidth;
    int m_frameHeight;
    int m_guiderCadence;

    DescriptiveStats *m_distanceStats;
    double m_lastDistance;
    int m_resampleCount;
    int m_resampleReductionCount;
    bool m_retryingFind;
    int m_lostTargetEvents;
    int m_totalGuidedSamples; // Used on tool stats tab for resampling activity
    wxString m_statusMsg;

    float m_center_x;
    float m_center_y;
    int m_searchRegion;
    float m_prevSearchRegion;
    double m_paramMinBlobDiameter;
    double m_paramMaxBlobDiameter;
    bool m_paramInvertBlob;
    int m_paramGuiderCadence;
    bool m_paramRetriesEnabled;
    bool m_paramRetryAutofindsOnly;
    int m_savedGuiderCadence;
    int m_detectionCounter;

public:
    // Public members used for rendering in GuiderSolarSys or StarProfile
    bool m_detected;
    int m_radius;
    bool m_roiActive;
    cv::Rect m_roiRect;
    bool m_userLClick;
    int m_clicked_x;
    int m_clicked_y;

public:
    SolarSystemObject();
    ~SolarSystemObject();

    bool FindDisk(const usImage *image, bool autoSelect, Star *pDisk);
    //  Calculate SNR, peak value and mass of a solar system object
    double CalcDiskMetrics(const usImage *pImg, int center_x, int center_y, int radius, int annulusWidth, Star *pDisk) const;
    bool FindSolarSystemObject(const usImage *pImage, bool autoSelect);
    double GetHFD();
    wxString GetHfdLabel();
    bool IsPixelMetrics();
    void ToggleSharpness();
    wxString GetDetectionStatus();
    CentroidResult GetLastCentroidResult() const;

    DetectionModes GetDetectionMode() const;
    void SetDetectionMode(DetectionModes mode);
    bool GetDetectionPausedState() const;
    void SetDetectionPausedState(bool paused);
    double GetMinBlobDiameter() const;
    void SetMinBlobDiameter(double val);
    double GetMaxBlobDiameter() const;
    void SetMaxBlobDiameter(double val);
    void SetBlobInversion(bool val);
    double GetMinCntrRadius() const;
    void SetMinCntrRadius(double val);
    double GetMaxCntrRadius() const;
    void SetMaxCntrRadius(double val);
    void RefreshMinMaxDiameters();
    bool GetRoiEnableState() const;
    void SetRoiEnableState(bool enabled);
    int GetLowCntrThreshold() const;
    void SetContourEdgeThresholds(double highValue); // Low set to High/2
    int GetHighCntrThreshold() const;
    int GetGuiderCadence() const;
    void SetGuiderCadence(int cadenceMS);
    void SuspendGuiderCadence();
    void ResumeGuiderCadence();
    bool GetResamplingEnabled() const;
    void SetResamplingEnabled(bool Enabled);
    bool GetRetriesEnabled() const;
    void SetRetriesEnabled(bool val);
    bool GetRetriesAutofindOnly() const;
    void SetRetriesAutofindOnly(bool val);
    wxString GetStatusMessage() const;
    void SetStatusMessage(wxString Msg);
    bool GetShowContours() const;
    void SetShowContours(bool state);
    bool GetShowMinMaxDiameters() const;
    void SetShowMinMaxDiameters(bool state);

    void ResetDetectionCounter();
    void ResetGuidedDetectionStats();

    // Displaying visual aid for solar system object parameter tuning
    void VisualHelper(wxDC& dc, const Star& diskObject, double scaleFactor);
    void InitializeDetectionParams();

private:
    wxStopWatch m_SolarSystemObjWatchdog;
    long m_lastElapsedTime;
    typedef struct
    {
        float x;
        float y;
        float radius;
    } CircleDescriptor;
    struct LineParameters
    {
        bool valid;
        bool vertical;
        float slope;
        float b;
    } m_DiameterLineParameters;
    typedef struct WeightedCircle
    {
        float x;
        float y;
        float r;
        float score;
    } WeightedCircle;

private:
    double ComputeSobelSharpness(const cv::Mat& img) const;
    double CalcSharpness(const cv::Mat& FullFrame, const cv::Point2f& clickedPoint, bool detectionResult) const;
    void CalcLineParams(const CircleDescriptor& p1, const CircleDescriptor& p2, LineParameters *lineParameters) const;
    int RefineDiskCenter(float *bestScore, CircleDescriptor *diskCenter, const std::vector<cv::Point2f>& diskContour,
                         int minRadius, int maxRadius, float searchRadius, float resolution = 1.0) const;
    float FindContourCenter(CircleDescriptor *diskCenter, CircleDescriptor *smallestCircle,
                            std::vector<cv::Point2f> *bestContourVector, cv::Moments *mu, int minRadius, int maxRadius) const;
    void FindCenters(const std::vector<cv::Point>& contour, CircleDescriptor *bestCentroid, CircleDescriptor *smallestCircle,
                     std::vector<cv::Point2f> *bestContour, cv::Moments *mu, int minRadius, int maxRadius);
    bool FindContoursCentroid(const cv::Mat img8, bool roiActive, const cv::Point2f& clickedPoint, const cv::Rect& roiRect,
                              bool activeRoiLimits, float distanceRoiMax, CentroidResult *rslt,
                              std::vector<cv::Point2f> *SelectedDiskContour);
    bool FindBlobCentroid(cv::Mat img8, int roiX, int roiY, CentroidResult *rslt, std::vector<cv::Point> *blobContour) const;
    bool RetryBlobDetection(cv::Mat img8, int roiX, int roiY, CentroidResult *centroidInfo,
                            std::vector<cv::Point> *blobContour);
};

// Inline function definitions for basic get/set properties of SSO
inline CentroidResult SolarSystemObject::GetLastCentroidResult() const
{
    return m_lastCentroidResult;
}
inline DetectionModes SolarSystemObject::GetDetectionMode() const
{
    return m_paramDetectionMode;
}
inline bool SolarSystemObject::GetDetectionPausedState() const
{
    return m_paramDetectionPaused;
}

inline double SolarSystemObject::GetMinBlobDiameter() const
{
    return m_paramMinBlobDiameter;
}
inline double SolarSystemObject::GetMaxBlobDiameter() const
{
    return m_paramMaxBlobDiameter;
}
inline double SolarSystemObject::GetMinCntrRadius() const
{
    return m_paramMinRadius;
}
inline double SolarSystemObject::GetMaxCntrRadius() const
{
    return m_paramMaxRadius;
}
inline bool SolarSystemObject::GetRoiEnableState() const
{
    return m_paramRoiEnabled;
}
inline int SolarSystemObject::GetLowCntrThreshold() const
{
    return m_paramLowThreshold;
}
inline int SolarSystemObject::GetHighCntrThreshold() const
{
    return m_paramHighThreshold;
}
inline int SolarSystemObject::GetGuiderCadence() const
{
    return m_paramGuiderCadence;
}
inline bool SolarSystemObject::GetResamplingEnabled() const
{
    return m_paramResamplingEnabled;
}
inline bool SolarSystemObject::GetRetriesEnabled() const
{
    return m_paramRetriesEnabled;
}
inline bool SolarSystemObject::GetRetriesAutofindOnly() const
{
    return m_paramRetryAutofindsOnly;
}

inline wxString SolarSystemObject::GetStatusMessage() const
{
    return m_statusMsg;
}
inline bool SolarSystemObject::GetShowContours() const
{
    return m_paramShowContours;
}

inline void SolarSystemObject::SetRetriesEnabled(bool val)
{
    m_paramRetriesEnabled = val;
}
inline void SolarSystemObject::SetRetriesAutofindOnly(bool val)
{
    m_paramRetryAutofindsOnly = val;
}
inline bool SolarSystemObject::GetShowMinMaxDiameters() const
{
    return m_paramShowMinMaxDiameters;
}
inline void SolarSystemObject::SetShowMinMaxDiameters(bool state)
{
    m_paramShowMinMaxDiameters = state;
}
inline void SolarSystemObject::RefreshMinMaxDiameters()
{
    m_paramShowMinMaxDiameters = true;
}
inline void SolarSystemObject::SetDetectionPausedState(bool paused)
{
    m_paramDetectionPaused = paused;
}
inline void SolarSystemObject::SetRoiEnableState(bool enabled)
{
    m_paramRoiEnabled = enabled;
}
inline void SolarSystemObject::ResetDetectionCounter()
{
    m_detectionCounter = 0;
}
inline void SolarSystemObject::SuspendGuiderCadence()
{
    m_savedGuiderCadence = m_guiderCadence;
}
inline void SolarSystemObject::ResumeGuiderCadence()
{
    m_guiderCadence = m_savedGuiderCadence;
}
inline void SolarSystemObject::SetStatusMessage(wxString Msg)
{
    m_statusMsg = Msg;
}

#endif // SSG_INCLUDED
