#pragma once

#include "WorkThread.h"
#include <atomic>
#include <vector>

class CJPEGImage;
class CImageLoadThread;

// View mode when quality comparison is active
enum ECompareViewMode
{
    CVM_Current = 0,
    CVM_Reference = 1,
    CVM_Split = 2,
    CVM_ErrorMap = 3
};

// State of the active SSIMULACRA2 comparison
enum ECompareStatus
{
    CS_Idle = 0,
    CS_LoadingRef,
    CS_SameAsReference,
    CS_Computing,
    CS_Ready,
    CS_SizeMismatch,
    CS_TooSmall,
    CS_OutOfMemory,
    CS_LoadFailed
};

// Completed result delivered from CQualityCompareThread to the UI thread
struct CQualityCompareResult
{
    CQualityCompareResult()
        : RequestId(0),
          IsRefLoad(false),
          Status(CS_Idle),
          Score(0.0),
          ComputeMs(0.0),
          RefFileSize(-1),
          LoadedRefImage(NULL),
          ErrorMapImage(NULL)
    {
    }

    int RequestId;
    bool IsRefLoad;
    ECompareStatus Status;
    double Score;
    double ComputeMs;
    CString RefFileName;
    __int64 RefFileSize;
    CJPEGImage* LoadedRefImage;  // Non-NULL for IsRefLoad on success
    CJPEGImage* ErrorMapImage;   // Non-NULL for compute on success
};

// Utility functions for SSIMULACRA2 scoring, ratings, and image cloning
namespace QualityCompare
{
// Returns a human-readable quality tier for a SSIMULACRA2 score
LPCWSTR GetScoreRatingText(double dScore);

// Returns an accent color matching the SSIMULACRA2 quality tier
COLORREF GetScoreRatingColor(double dScore);

// Formats a file size delta string such as "318.2 KB (-92.3%)"
void FormatSizeDelta(CString& sOut, __int64 nRefBytes, __int64 nCurBytes);

// Extracts the base filename from a full path
CString ExtractFileNameOnly(LPCWSTR sPath);

// Queries the file size in bytes on disk (-1 if unavailable)
__int64 QueryFileSizeBytes(LPCWSTR sPath);

// Converts BGR(A) top-down DIB pixels (4-byte padded rows) into tightly packed
// RGBA8 bytes suitable for ic_ssimulacra2_score. Returns false on OOM.
bool ConvertOriginalPixelsToRGBA(int nWidth,
                                 int nHeight,
                                 const void* pOrigPixels,
                                 int nChannels,
                                 std::vector<unsigned char>& outRgba);

// Clones an image's original pixels into a standalone CJPEGImage for reference
// display and comparison. Caller owns the returned CJPEGImage.
CJPEGImage* CloneImageForReference(const CJPEGImage* pSrc);

// Runs SSIMULACRA2 on two packed RGBA8 buffers of identical dimensions.
// On CS_Ready, populates dOutScore and optionally pOutErrorBgra (4*w*h bytes
// in Windows BGRA layout, allocated with new[] when bCreateErrorMap is true).
ECompareStatus ComputeSSIMULACRA2RGBA(int nWidth,
                                      int nHeight,
                                      const unsigned char* pRefRgba,
                                      const unsigned char* pCurRgba,
                                      double& dOutScore,
                                      unsigned char*& pOutErrorBgra,
                                      bool bCreateErrorMap);
}  // namespace QualityCompare

// Background worker thread for async SSIMULACRA2 computation and reference
// file decoding (using JPEGView's full multi-format CImageLoadThread).
class CQualityCompareThread : public CWorkThread
{
public:
    CQualityCompareThread();
    virtual ~CQualityCompareThread();

    // Asynchronously loads a reference image from disk. Posts
    // WM_QUALITY_COMPARE_COMPLETED with lParam = requestId.
    int AsyncLoadReference(LPCWSTR sFileName, HWND hTargetWnd);

    // Asynchronously computes SSIMULACRA2 + error map between two RGBA8
    // snapshots. Takes ownership of the moved vectors. Posts
    // WM_QUALITY_COMPARE_COMPLETED with lParam = requestId.
    int AsyncCompute(int nWidth,
                     int nHeight,
                     std::vector<unsigned char>& refRgba,
                     std::vector<unsigned char>& curRgba,
                     HWND hTargetWnd);

    // Invalidates any older in-flight requests so they exit early
    void CancelPending();

    // Retrieves and consumes a completed result by request ID.
    // Returns false if no matching completed request is found.
    bool TakeResult(int nRequestId, CQualityCompareResult& outResult);

protected:
    virtual void ProcessRequest(CRequestBase& request);
    virtual void AfterFinishProcess(CRequestBase& request);

private:
    enum ERequestKind
    {
        RK_LoadRef = 1,
        RK_Compute = 2
    };

    class CCompareRequest : public CRequestBase
    {
    public:
        CCompareRequest(ERequestKind eKind, int nRequestId, HWND hTargetWnd)
            : CRequestBase(),
              Kind(eKind),
              RequestId(nRequestId),
              TargetWnd(hTargetWnd),
              Width(0),
              Height(0),
              Result()
        {
            Result.RequestId = nRequestId;
            Result.IsRefLoad = (eKind == RK_LoadRef);
        }

        virtual ~CCompareRequest();

        ERequestKind Kind;
        int RequestId;
        HWND TargetWnd;
        CString FileName;
        int Width;
        int Height;
        std::vector<unsigned char> RefRgba;
        std::vector<unsigned char> CurRgba;
        CQualityCompareResult Result;
    };

    CImageLoadThread* m_pRefLoader;
    std::atomic<int> m_nNextRequestId;
    std::atomic<int> m_nLatestComputeId;
    std::atomic<int> m_nLatestLoadId;
};
