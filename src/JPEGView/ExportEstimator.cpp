#include "stdafx.h"
#include "ExportEstimator.h"
#include "SaveImage.h"
#include "MessageDef.h"
#include "Helpers.h"
#include "TJPEGWrapper.h"
#include "ic_metrics.h"
#include "webp/decode.h"
#include "jxl/decode.h"
#include "jxl/decode_cxx.h"
#include "jxl/thread_parallel_runner.h"
#include "jxl/thread_parallel_runner_cxx.h"
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace
{

// Converts prepared top-down BGR(3ch) or BGRA(4ch) to tightly packed RGBA8.
// When 4-channel alpha is present, composites over a neutral mid-gray backdrop
// so alpha quantization errors also reflect in SSIMULACRA2.
bool ConvertPreparedToRGBA8(const CPreparedExportImage& prep,
                            std::vector<uint8_t>& outRGBA)
{
    outRGBA.clear();
    if (prep.Pixels.empty() || prep.Width <= 0 || prep.Height <= 0 ||
        (prep.Channels != 3 && prep.Channels != 4))
    {
        return false;
    }
    const size_t nPixels = (size_t)prep.Width * (size_t)prep.Height;
    if (nPixels > SIZE_MAX / 4u)
    {
        return false;
    }
    try
    {
        outRGBA.resize(nPixels * 4u);
    }
    catch (...)
    {
        return false;
    }
    const uint8_t* pSrcBase = prep.Pixels.data();
    uint8_t* pDstBase = outRGBA.data();
    for (int y = 0; y < prep.Height; ++y)
    {
        const uint8_t* pSrcRow = pSrcBase + (size_t)y * prep.StrideBytes;
        uint8_t* pDstRow = pDstBase + (size_t)y * (size_t)prep.Width * 4u;
        if (prep.Channels == 3)
        {
            for (int x = 0; x < prep.Width; ++x)
            {
                pDstRow[x * 4 + 0] = pSrcRow[x * 3 + 2];
                pDstRow[x * 4 + 1] = pSrcRow[x * 3 + 1];
                pDstRow[x * 4 + 2] = pSrcRow[x * 3 + 0];
                pDstRow[x * 4 + 3] = 255u;
            }
        }
        else
        {
            for (int x = 0; x < prep.Width; ++x)
            {
                uint32_t b = pSrcRow[x * 4 + 0];
                uint32_t g = pSrcRow[x * 4 + 1];
                uint32_t r = pSrcRow[x * 4 + 2];
                uint32_t a = pSrcRow[x * 4 + 3];
                if (a < 255u)
                {
                    uint32_t invA = 255u - a;
                    r = (r * a + 128u * invA + 127u) / 255u;
                    g = (g * a + 128u * invA + 127u) / 255u;
                    b = (b * a + 128u * invA + 127u) / 255u;
                }
                pDstRow[x * 4 + 0] = (uint8_t)r;
                pDstRow[x * 4 + 1] = (uint8_t)g;
                pDstRow[x * 4 + 2] = (uint8_t)b;
                pDstRow[x * 4 + 3] = 255u;
            }
        }
    }
    return true;
}

void CompositeRGBA8InPlace(std::vector<uint8_t>& rgba, int width, int height)
{
    const size_t nPixels = (size_t)width * (size_t)height;
    uint8_t* p = rgba.data();
    for (size_t i = 0; i < nPixels; ++i)
    {
        uint32_t a = p[i * 4 + 3];
        if (a < 255u)
        {
            uint32_t invA = 255u - a;
            p[i * 4 + 0] =
                (uint8_t)((p[i * 4 + 0] * a + 128u * invA + 127u) / 255u);
            p[i * 4 + 1] =
                (uint8_t)((p[i * 4 + 1] * a + 128u * invA + 127u) / 255u);
            p[i * 4 + 2] =
                (uint8_t)((p[i * 4 + 2] * a + 128u * invA + 127u) / 255u);
            p[i * 4 + 3] = 255u;
        }
    }
}

bool DecodeJpegToRGBA8(const std::vector<uint8_t>& encoded,
                       int expectedW,
                       int expectedH,
                       std::vector<uint8_t>& outRGBA)
{
    outRGBA.clear();
    if (encoded.empty() || encoded.size() > (size_t)INT_MAX)
    {
        return false;
    }
    int w = 0, h = 0, bpp = 0;
    TJSAMP subsamp = TJSAMP_420;
    bool bOom = false;
    void* pPixels = TurboJpeg::ReadImage(w, h, bpp, subsamp, bOom,
                                         encoded.data(), (int)encoded.size());
    if (pPixels == NULL || w != expectedW || h != expectedH ||
        (bpp != 3 && bpp != 1))
    {
        delete[] (unsigned char*)pPixels;
        return false;
    }
    const size_t nPixels = (size_t)w * (size_t)h;
    try
    {
        outRGBA.resize(nPixels * 4u);
    }
    catch (...)
    {
        delete[] (unsigned char*)pPixels;
        return false;
    }
    const uint8_t* pSrc = (const uint8_t*)pPixels;
    uint8_t* pDst = outRGBA.data();
    size_t srcStride = (size_t)Helpers::DoPadding(w * bpp, 4);
    for (int y = 0; y < h; ++y)
    {
        const uint8_t* pSrcRow = pSrc + (size_t)y * srcStride;
        uint8_t* pDstRow = pDst + (size_t)y * (size_t)w * 4u;
        if (bpp == 3)
        {
            for (int x = 0; x < w; ++x)
            {
                pDstRow[x * 4 + 0] = pSrcRow[x * 3 + 2];
                pDstRow[x * 4 + 1] = pSrcRow[x * 3 + 1];
                pDstRow[x * 4 + 2] = pSrcRow[x * 3 + 0];
                pDstRow[x * 4 + 3] = 255u;
            }
        }
        else
        {
            for (int x = 0; x < w; ++x)
            {
                uint8_t v = pSrcRow[x];
                pDstRow[x * 4 + 0] = v;
                pDstRow[x * 4 + 1] = v;
                pDstRow[x * 4 + 2] = v;
                pDstRow[x * 4 + 3] = 255u;
            }
        }
    }
    delete[] (unsigned char*)pPixels;
    return true;
}

bool DecodeWebpToRGBA8(const std::vector<uint8_t>& encoded,
                       int expectedW,
                       int expectedH,
                       bool hasAlpha,
                       std::vector<uint8_t>& outRGBA)
{
    outRGBA.clear();
    if (encoded.empty())
    {
        return false;
    }
    int w = 0, h = 0;
    if (!WebPGetInfo(encoded.data(), encoded.size(), &w, &h) ||
        w != expectedW || h != expectedH)
    {
        return false;
    }
    const size_t nBytes = (size_t)w * (size_t)h * 4u;
    try
    {
        outRGBA.resize(nBytes);
    }
    catch (...)
    {
        return false;
    }
    uint8_t* pRes = WebPDecodeRGBAInto(encoded.data(), encoded.size(),
                                       outRGBA.data(), nBytes, w * 4);
    if (pRes == NULL)
    {
        outRGBA.clear();
        return false;
    }
    if (hasAlpha)
    {
        CompositeRGBA8InPlace(outRGBA, w, h);
    }
    return true;
}

bool DecodeJxlToRGBA8(const std::vector<uint8_t>& encoded,
                      int expectedW,
                      int expectedH,
                      bool hasAlpha,
                      std::vector<uint8_t>& outRGBA)
{
    outRGBA.clear();
    if (encoded.empty())
    {
        return false;
    }
    JxlDecoderPtr dec = JxlDecoderMake(nullptr);
    if (!dec)
    {
        return false;
    }
    size_t nThreads = JxlThreadParallelRunnerDefaultNumWorkerThreads();
    if (nThreads < 1)
    {
        nThreads = 1;
    }
    JxlThreadParallelRunnerPtr runner =
        JxlThreadParallelRunnerMake(nullptr, nThreads);
    if (!runner)
    {
        return false;
    }
    if (JXL_DEC_SUCCESS != JxlDecoderSetParallelRunner(dec.get(),
                                                       JxlThreadParallelRunner,
                                                       runner.get()))
    {
        return false;
    }
    if (JXL_DEC_SUCCESS !=
        JxlDecoderSubscribeEvents(dec.get(),
                                  JXL_DEC_BASIC_INFO | JXL_DEC_FULL_IMAGE))
    {
        return false;
    }
    if (JXL_DEC_SUCCESS !=
        JxlDecoderSetInput(dec.get(), encoded.data(), encoded.size()))
    {
        return false;
    }
    JxlDecoderCloseInput(dec.get());

    JxlPixelFormat fmt = {4, JXL_TYPE_UINT8, JXL_NATIVE_ENDIAN, 0};
    bool bGotFull = false;
    for (;;)
    {
        JxlDecoderStatus st = JxlDecoderProcessInput(dec.get());
        if (st == JXL_DEC_BASIC_INFO)
        {
            JxlBasicInfo info = {};
            if (JXL_DEC_SUCCESS != JxlDecoderGetBasicInfo(dec.get(), &info) ||
                (int)info.xsize != expectedW || (int)info.ysize != expectedH)
            {
                return false;
            }
        }
        else if (st == JXL_DEC_NEED_IMAGE_OUT_BUFFER)
        {
            size_t bufSize = 0;
            if (JXL_DEC_SUCCESS !=
                JxlDecoderImageOutBufferSize(dec.get(), &fmt, &bufSize))
            {
                return false;
            }
            if (bufSize != (size_t)expectedW * (size_t)expectedH * 4u)
            {
                return false;
            }
            try
            {
                outRGBA.resize(bufSize);
            }
            catch (...)
            {
                return false;
            }
            if (JXL_DEC_SUCCESS != JxlDecoderSetImageOutBuffer(dec.get(), &fmt,
                                                               outRGBA.data(),
                                                               outRGBA.size()))
            {
                outRGBA.clear();
                return false;
            }
        }
        else if (st == JXL_DEC_FULL_IMAGE)
        {
            bGotFull = true;
        }
        else if (st == JXL_DEC_SUCCESS)
        {
            break;
        }
        else
        {
            outRGBA.clear();
            return false;
        }
    }
    if (!bGotFull || outRGBA.empty())
    {
        outRGBA.clear();
        return false;
    }
    if (hasAlpha)
    {
        CompositeRGBA8InPlace(outRGBA, expectedW, expectedH);
    }
    return true;
}

bool ComputeSSIMULACRA2(const std::vector<uint8_t>& refRGBA,
                        const std::vector<uint8_t>& dstRGBA,
                        int width,
                        int height,
                        double& outScore)
{
    outScore = 0.0;
    if (width < 8 || height < 8 || refRGBA.size() != dstRGBA.size() ||
        refRGBA.size() != (size_t)width * (size_t)height * 4u)
    {
        return false;
    }
    size_t scratchBytes = ic_ssimulacra2_score_scratch_size(width, height);
    if (scratchBytes == 0)
    {
        return false;
    }
    void* pScratch = malloc(scratchBytes);
    if (pScratch == NULL)
    {
        return false;
    }
    double score =
        ic_ssimulacra2_score(width, height, refRGBA.data(), dstRGBA.data(),
                             pScratch, NULL, false, 0.5f);
    free(pScratch);
    if (!std::isfinite(score))
    {
        return false;
    }
    outScore = score;
    return true;
}

}  // namespace

CExportEstimatorThread::CExportEstimatorThread()
    : CWorkThread(true), m_nLatestRequestId(0), m_bHasResult(false)
{
}

CExportEstimatorThread::~CExportEstimatorThread()
{
    CancelPending();
    Terminate();
}

int CExportEstimatorThread::StartEstimate(
    HWND hTargetWnd,
    const std::shared_ptr<const CPreparedExportImage>& pPrep,
    const CExportOptions& options)
{
    int nId = m_nLatestRequestId.fetch_add(1) + 1;
    CEstimateRequest* pReq =
        new CEstimateRequest(nId, hTargetWnd, pPrep, options);
    ProcessAsync(pReq);
    return nId;
}

void CExportEstimatorThread::CancelPending()
{
    m_nLatestRequestId.fetch_add(1);
    std::lock_guard<std::mutex> lock(m_resultMutex);
    m_bHasResult = false;
    m_lastResult = CExportEstimateResult();
}

bool CExportEstimatorThread::TakeResult(int nRequestId,
                                        CExportEstimateResult& outResult)
{
    std::lock_guard<std::mutex> lock(m_resultMutex);
    if (!m_bHasResult || m_lastResult.RequestId != nRequestId ||
        IsStale(nRequestId))
    {
        return false;
    }
    outResult = std::move(m_lastResult);
    m_lastResult = CExportEstimateResult();
    m_bHasResult = false;
    return true;
}

void CExportEstimatorThread::ProcessRequest(CRequestBase& request)
{
    CEstimateRequest& req = static_cast<CEstimateRequest&>(request);
    req.Result = CExportEstimateResult();
    req.Result.RequestId = req.RequestId;
    req.Result.Options = req.Options;

    if (IsStale(req.RequestId) || !req.Prepared ||
        req.Prepared->Pixels.empty() || req.Prepared->Width <= 0 ||
        req.Prepared->Height <= 0)
    {
        req.Result.Status = EES_Error;
        return;
    }

    double dStartTotal = Helpers::GetExactTickCount();
    std::vector<uint8_t> encoded;
    bool bEncoded =
        CSaveImage::EncodePreparedToBuffer(*req.Prepared, req.Options, encoded);
    double dAfterEncode = Helpers::GetExactTickCount();

    if (IsStale(req.RequestId))
    {
        return;
    }

    if (!bEncoded || encoded.empty())
    {
        req.Result.Status = EES_Error;
        return;
    }

    req.Result.EncodedBytes = encoded.size();
    req.Result.EncodeMs = dAfterEncode - dStartTotal;
    req.Result.IsLossless = !req.Options.IsLossy();

    if (req.Options.IsLossy() && req.Prepared->Width >= 8 &&
        req.Prepared->Height >= 8)
    {
        std::vector<uint8_t> decRGBA;
        bool bDecoded = false;
        if (req.Options.Format == EF_JPEG)
        {
            bDecoded = DecodeJpegToRGBA8(encoded, req.Prepared->Width,
                                         req.Prepared->Height, decRGBA);
        }
        else if (req.Options.Format == EF_WEBP)
        {
            bDecoded = DecodeWebpToRGBA8(encoded, req.Prepared->Width,
                                         req.Prepared->Height,
                                         req.Prepared->HasAlpha, decRGBA);
        }
        else if (req.Options.Format == EF_JXL)
        {
            bDecoded = DecodeJxlToRGBA8(encoded, req.Prepared->Width,
                                        req.Prepared->Height,
                                        req.Prepared->HasAlpha, decRGBA);
        }

        if (bDecoded && !IsStale(req.RequestId))
        {
            std::vector<uint8_t> refRGBA;
            if (ConvertPreparedToRGBA8(*req.Prepared, refRGBA) &&
                !IsStale(req.RequestId))
            {
                double dScore = 0.0;
                if (ComputeSSIMULACRA2(refRGBA, decRGBA, req.Prepared->Width,
                                       req.Prepared->Height, dScore))
                {
                    req.Result.HasSSIM2 = true;
                    req.Result.SSIM2Score = dScore;
                }
            }
        }
    }

    if (IsStale(req.RequestId))
    {
        return;
    }

    req.Result.TotalMs = Helpers::GetExactTickCount() - dStartTotal;
    req.Result.EncodedBuffer.swap(encoded);
    req.Result.Status = EES_Ready;
}

void CExportEstimatorThread::AfterFinishProcess(CRequestBase& request)
{
    CEstimateRequest& req = static_cast<CEstimateRequest&>(request);
    if (!IsStale(req.RequestId))
    {
        {
            std::lock_guard<std::mutex> lock(m_resultMutex);
            m_lastResult = std::move(req.Result);
            m_bHasResult = true;
        }
        if (req.TargetWnd != NULL && ::IsWindow(req.TargetWnd))
        {
            ::PostMessage(req.TargetWnd, WM_EXPORT_ESTIMATE_COMPLETED, 0,
                          (LPARAM)req.RequestId);
        }
    }
    req.Deleted = true;
}
