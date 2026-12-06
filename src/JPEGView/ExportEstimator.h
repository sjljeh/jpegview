#pragma once

#include "ExportOptions.h"
#include "WorkThread.h"
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

enum EExportEstimateStatus
{
    EES_Idle = 0,
    EES_DisabledSlowEffort = 1,
    EES_Estimating = 2,
    EES_Ready = 3,
    EES_Error = 4
};

struct CExportEstimateResult
{
    int RequestId;
    EExportEstimateStatus Status;
    CExportOptions Options;
    size_t EncodedBytes;
    bool HasSSIM2;
    bool IsLossless;
    double SSIM2Score;
    double EncodeMs;
    double TotalMs;
    std::vector<uint8_t> EncodedBuffer;

    CExportEstimateResult()
        : RequestId(0),
          Status(EES_Idle),
          EncodedBytes(0),
          HasSSIM2(false),
          IsLossless(false),
          SSIM2Score(0.0),
          EncodeMs(0.0),
          TotalMs(0.0)
    {
    }
};

// Background worker thread that asynchronously encodes a prepared export image
// to measure exact output byte size and (for lossy codecs) computes the
// SSIMULACRA2 perceptual quality score against the prepared reference pixels.
class CExportEstimatorThread : public CWorkThread
{
public:
    CExportEstimatorThread();
    virtual ~CExportEstimatorThread();

    // Queues a new estimation job and invalidates any earlier pending/running
    // jobs. Returns the assigned request ID.
    int StartEstimate(HWND hTargetWnd,
                      const std::shared_ptr<const CPreparedExportImage>& pPrep,
                      const CExportOptions& options);

    // Invalidates any in-flight estimation job so its completion will be
    // ignored.
    void CancelPending();

    // Retrieves the completed result matching nRequestId. Returns false if the
    // result is stale or unavailable.
    bool TakeResult(int nRequestId, CExportEstimateResult& outResult);

protected:
    virtual void ProcessRequest(CRequestBase& request);
    virtual void AfterFinishProcess(CRequestBase& request);

private:
    class CEstimateRequest : public CRequestBase
    {
    public:
        CEstimateRequest(
            int nId,
            HWND hTargetWnd,
            const std::shared_ptr<const CPreparedExportImage>& pPrep,
            const CExportOptions& opts)
            : RequestId(nId),
              TargetWnd(hTargetWnd),
              Prepared(pPrep),
              Options(opts)
        {
            Type = 1;
            Deleted = false;
            Processed = false;
            EventFinished = NULL;
        }

        int RequestId;
        HWND TargetWnd;
        std::shared_ptr<const CPreparedExportImage> Prepared;
        CExportOptions Options;
        CExportEstimateResult Result;
    };

    bool IsStale(int nRequestId) const
    {
        return nRequestId != m_nLatestRequestId.load();
    }

    std::atomic<int> m_nLatestRequestId;
    std::mutex m_resultMutex;
    CExportEstimateResult m_lastResult;
    bool m_bHasResult;
};
