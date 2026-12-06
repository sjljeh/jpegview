#include "stdafx.h"
#include "QualityCompare.h"
#include "JPEGImage.h"
#include "ImageLoadThread.h"
#include "Helpers.h"
#include "MessageDef.h"
#include "NLS.h"
#include <ic_metrics.h>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <new>

namespace QualityCompare
{

LPCWSTR GetScoreRatingText(double dScore)
{
    if (dScore >= 99.5)
    {
        return CNLS::GetString(L"Lossless");
    }
    if (dScore >= 80.0)
    {
        return CNLS::GetString(L"Very High");
    }
    if (dScore >= 70.0)
    {
        return CNLS::GetString(L"High");
    }
    if (dScore >= 50.0)
    {
        return CNLS::GetString(L"Medium");
    }
    if (dScore >= 30.0)
    {
        return CNLS::GetString(L"Low");
    }
    return CNLS::GetString(L"Very Low");
}

COLORREF GetScoreRatingColor(double dScore)
{
    if (dScore >= 80.0)
    {
        return RGB(110, 235, 130);  // Vivid green
    }
    if (dScore >= 70.0)
    {
        return RGB(175, 235, 110);  // Yellow-green
    }
    if (dScore >= 50.0)
    {
        return RGB(255, 215, 90);  // Warm yellow
    }
    if (dScore >= 30.0)
    {
        return RGB(255, 155, 75);  // Orange
    }
    return RGB(255, 100, 100);  // Soft red
}

static void FormatShortSize(CString& sOut, __int64 nBytes)
{
    if (nBytes < 0)
    {
        sOut.Empty();
        return;
    }
    if (nBytes < 1024)
    {
        sOut.Format(L"%lld B", nBytes);
    }
    else if (nBytes < 1024LL * 1024LL)
    {
        sOut.Format(L"%.1f KB", (double)nBytes / 1024.0);
    }
    else
    {
        sOut.Format(L"%.2f MB", (double)nBytes / (1024.0 * 1024.0));
    }
}

void FormatSizeDelta(CString& sOut, __int64 nRefBytes, __int64 nCurBytes)
{
    if (nCurBytes < 0)
    {
        sOut.Empty();
        return;
    }
    CString sCur;
    FormatShortSize(sCur, nCurBytes);
    if (nRefBytes > 0)
    {
        double dPct =
            ((double)(nCurBytes - nRefBytes) / (double)nRefBytes) * 100.0;
        if (dPct >= 0.05)
        {
            sOut.Format(L"%s (+%.1f%%)", (LPCWSTR)sCur, dPct);
        }
        else if (dPct <= -0.05)
        {
            sOut.Format(L"%s (%.1f%%)", (LPCWSTR)sCur, dPct);
        }
        else
        {
            sOut.Format(L"%s (0%%)", (LPCWSTR)sCur);
        }
    }
    else
    {
        sOut = sCur;
    }
}

CString ExtractFileNameOnly(LPCWSTR sPath)
{
    if (sPath == NULL || sPath[0] == 0)
    {
        return CString(L"");
    }
    LPCWSTR pSlash = wcsrchr(sPath, L'\\');
    LPCWSTR pFwd = wcsrchr(sPath, L'/');
    LPCWSTR pLast = pSlash;
    if (pFwd != NULL && (pLast == NULL || pFwd > pLast))
    {
        pLast = pFwd;
    }
    return CString((pLast != NULL) ? (pLast + 1) : sPath);
}

__int64 QueryFileSizeBytes(LPCWSTR sPath)
{
    if (sPath == NULL || sPath[0] == 0)
    {
        return -1;
    }
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!::GetFileAttributesExW(sPath, GetFileExInfoStandard, &fad))
    {
        return -1;
    }
    ULARGE_INTEGER uli{};
    uli.LowPart = fad.nFileSizeLow;
    uli.HighPart = fad.nFileSizeHigh;
    return (__int64)uli.QuadPart;
}

bool ConvertOriginalPixelsToRGBA(int nWidth,
                                 int nHeight,
                                 const void* pOrigPixels,
                                 int nChannels,
                                 std::vector<unsigned char>& outRgba)
{
    if (pOrigPixels == NULL || nWidth <= 0 || nHeight <= 0 ||
        (nChannels != 3 && nChannels != 4))
    {
        return false;
    }
    const uint64_t nPixels = (uint64_t)nWidth * (uint64_t)nHeight;
    const uint64_t nOutBytes = nPixels * 4ULL;
    if (nOutBytes == 0 || nOutBytes > (uint64_t)(SIZE_MAX / 2))
    {
        return false;
    }
    try
    {
        outRgba.resize((size_t)nOutBytes);
    }
    catch (...)
    {
        outRgba.clear();
        return false;
    }

    const unsigned char* pSrc = (const unsigned char*)pOrigPixels;
    unsigned char* pDst = outRgba.data();
    const size_t nSrcStride = (size_t)Helpers::DoPadding(nWidth * nChannels, 4);
    const size_t nDstStride = (size_t)nWidth * 4;
    for (int y = 0; y < nHeight; ++y)
    {
        const unsigned char* pSrcRow = pSrc + (size_t)y * nSrcStride;
        unsigned char* pDstRow = pDst + (size_t)y * nDstStride;
        for (int x = 0; x < nWidth; ++x)
        {
            const unsigned char* pPx = pSrcRow + (size_t)x * (size_t)nChannels;
            unsigned char* pOut = pDstRow + (size_t)x * 4;
            pOut[0] = pPx[2];  // R
            pOut[1] = pPx[1];  // G
            pOut[2] = pPx[0];  // B
            pOut[3] = 255;
        }
    }
    return true;
}

CJPEGImage* CloneImageForReference(const CJPEGImage* pSrc)
{
    if (pSrc == NULL || pSrc->OriginalPixels() == NULL)
    {
        return NULL;
    }
    int nWidth = pSrc->OrigWidth();
    int nHeight = pSrc->OrigHeight();
    int nChannels = pSrc->OriginalChannels();
    if (nWidth <= 0 || nHeight <= 0 || (nChannels != 3 && nChannels != 4))
    {
        return NULL;
    }
    const size_t nStride = (size_t)Helpers::DoPadding(nWidth * nChannels, 4);
    const uint64_t nTotal64 = (uint64_t)nStride * (uint64_t)nHeight;
    if (nTotal64 == 0 || nTotal64 > (uint64_t)(SIZE_MAX / 2))
    {
        return NULL;
    }
    unsigned char* pCopy = new (std::nothrow) unsigned char[(size_t)nTotal64];
    if (pCopy == NULL)
    {
        return NULL;
    }
    memcpy(pCopy, pSrc->OriginalPixels(), (size_t)nTotal64);
    CJPEGImage* pClone = new (std::nothrow) CJPEGImage(
        nWidth, nHeight, pCopy, NULL, nChannels, pSrc->GetPixelHash(),
        pSrc->GetImageFormat(), false, 0, 1, 0);
    if (pClone == NULL)
    {
        delete[] pCopy;
        return NULL;
    }
    return pClone;
}

ECompareStatus ComputeSSIMULACRA2RGBA(int nWidth,
                                      int nHeight,
                                      const unsigned char* pRefRgba,
                                      const unsigned char* pCurRgba,
                                      double& dOutScore,
                                      unsigned char*& pOutErrorBgra,
                                      bool bCreateErrorMap)
{
    dOutScore = 0.0;
    pOutErrorBgra = NULL;

    if (pRefRgba == NULL || pCurRgba == NULL)
    {
        return CS_LoadFailed;
    }
    if (nWidth < 8 || nHeight < 8)
    {
        return CS_TooSmall;
    }

    const uint64_t nPixels = (uint64_t)nWidth * (uint64_t)nHeight;
    const uint64_t nScratchBytes64 = nPixels * sizeof(float) * 29ULL;
    const uint64_t nRgbaBytes64 = nPixels * 4ULL;
    if (nScratchBytes64 > (uint64_t)(SIZE_MAX / 2) ||
        nRgbaBytes64 > (uint64_t)(SIZE_MAX / 2))
    {
        return CS_OutOfMemory;
    }

    const size_t nScratchSize =
        ic_ssimulacra2_score_scratch_size(nWidth, nHeight);
    void* pScratch = std::malloc(nScratchSize);
    if (pScratch == NULL)
    {
        return CS_OutOfMemory;
    }

    unsigned char* pErrRgba = NULL;
    if (bCreateErrorMap)
    {
        pErrRgba = new (std::nothrow) unsigned char[(size_t)nRgbaBytes64];
        if (pErrRgba == NULL)
        {
            std::free(pScratch);
            return CS_OutOfMemory;
        }
    }

    double dScore = ic_ssimulacra2_score(nWidth, nHeight, pRefRgba, pCurRgba,
                                         pScratch, pErrRgba, false, 0.5f);
    std::free(pScratch);

    if (std::isnan(dScore) || std::isinf(dScore))
    {
        delete[] pErrRgba;
        return CS_TooSmall;
    }

    if (pErrRgba != NULL)
    {
        // Convert RGBA Magma heatmap in-place to Windows BGRA 32bpp DIB
        for (size_t i = 0; i < (size_t)nPixels; ++i)
        {
            unsigned char* pPx = pErrRgba + i * 4;
            unsigned char nR = pPx[0];
            pPx[0] = pPx[2];  // B
            pPx[2] = nR;      // R
            pPx[3] = 255;     // A
        }
        pOutErrorBgra = pErrRgba;
    }

    dOutScore = dScore;
    return CS_Ready;
}

}  // namespace QualityCompare

/////////////////////////////////////////////////////////////////////////////
// CQualityCompareThread
/////////////////////////////////////////////////////////////////////////////

CQualityCompareThread::CCompareRequest::~CCompareRequest()
{
    delete Result.LoadedRefImage;
    Result.LoadedRefImage = NULL;
    delete Result.ErrorMapImage;
    Result.ErrorMapImage = NULL;
}

CQualityCompareThread::CQualityCompareThread()
    : CWorkThread(true),
      m_pRefLoader(NULL),
      m_nNextRequestId(1),
      m_nLatestComputeId(0),
      m_nLatestLoadId(0)
{
}

CQualityCompareThread::~CQualityCompareThread()
{
    Terminate();
    if (m_pRefLoader != NULL)
    {
        m_pRefLoader->Terminate();
        delete m_pRefLoader;
        m_pRefLoader = NULL;
    }
}

int CQualityCompareThread::AsyncLoadReference(LPCWSTR sFileName,
                                              HWND hTargetWnd)
{
    int nId = m_nNextRequestId.fetch_add(1, std::memory_order_acq_rel);
    m_nLatestLoadId.store(nId, std::memory_order_release);
    CCompareRequest* pReq = new CCompareRequest(RK_LoadRef, nId, hTargetWnd);
    pReq->FileName = (sFileName != NULL) ? sFileName : L"";
    ProcessAsync(pReq);
    return nId;
}

int CQualityCompareThread::AsyncCompute(int nWidth,
                                        int nHeight,
                                        std::vector<unsigned char>& refRgba,
                                        std::vector<unsigned char>& curRgba,
                                        HWND hTargetWnd)
{
    int nId = m_nNextRequestId.fetch_add(1, std::memory_order_acq_rel);
    m_nLatestComputeId.store(nId, std::memory_order_release);
    CCompareRequest* pReq = new CCompareRequest(RK_Compute, nId, hTargetWnd);
    pReq->Width = nWidth;
    pReq->Height = nHeight;
    pReq->RefRgba.swap(refRgba);
    pReq->CurRgba.swap(curRgba);
    ProcessAsync(pReq);
    return nId;
}

void CQualityCompareThread::CancelPending()
{
    int nBump = m_nNextRequestId.fetch_add(1, std::memory_order_acq_rel);
    m_nLatestComputeId.store(nBump, std::memory_order_release);
    m_nLatestLoadId.store(nBump, std::memory_order_release);
}

bool CQualityCompareThread::TakeResult(int nRequestId,
                                       CQualityCompareResult& outResult)
{
    bool bFound = false;
    ::EnterCriticalSection(&m_csList);
    for (std::list<CRequestBase*>::iterator iter = m_requestList.begin();
         iter != m_requestList.end(); ++iter)
    {
        CCompareRequest* pReq = (CCompareRequest*)(*iter);
        if (pReq->RequestId == nRequestId &&
            pReq->Processed.load(std::memory_order_acquire) &&
            !pReq->Deleted.load(std::memory_order_acquire))
        {
            outResult = pReq->Result;
            pReq->Result.LoadedRefImage = NULL;
            pReq->Result.ErrorMapImage = NULL;
            pReq->Deleted.store(true, std::memory_order_release);
            bFound = true;
            break;
        }
    }
    ::LeaveCriticalSection(&m_csList);
    return bFound;
}

void CQualityCompareThread::ProcessRequest(CRequestBase& request)
{
    CCompareRequest& req = (CCompareRequest&)request;
    if (req.Kind == RK_LoadRef)
    {
        if (req.RequestId != m_nLatestLoadId.load(std::memory_order_acquire))
        {
            req.Result.Status = CS_Idle;
            return;
        }
        if (m_pRefLoader == NULL)
        {
            m_pRefLoader = new CImageLoadThread();
        }
        HANDLE hDone = ::CreateEvent(NULL, TRUE, FALSE, NULL);
        if (hDone == NULL)
        {
            req.Result.Status = CS_LoadFailed;
            return;
        }
        CImageProcessingParams neutralParams(0.0, 1.0, 1.0, 0.0, 0.0, 0.0, 0.0,
                                             0.0, 0.0, 0.0, 0.0, 0.0);
        CProcessParams procParams(1, 1, CSize(1, 1), CRotationParams(0), 0,
                                  -1.0, Helpers::ZM_FitToScreenNoZoom,
                                  CPoint(0, 0), neutralParams,
                                  PFLAG_NoProcessingAfterLoad);
        int nLoadHandle =
            m_pRefLoader->AsyncLoad(req.FileName, 0, procParams, NULL, hDone);
        ::WaitForSingleObject(hDone, INFINITE);
        ::CloseHandle(hDone);

        CImageData imgData = m_pRefLoader->GetLoadedImage(nLoadHandle);
        m_pRefLoader->ReleaseFile(req.FileName);
        if (imgData.Image != NULL)
        {
            req.Result.LoadedRefImage = imgData.Image;
            req.Result.RefFileName = req.FileName;
            req.Result.RefFileSize =
                QualityCompare::QueryFileSizeBytes(req.FileName);
            req.Result.Status = CS_Ready;
        }
        else if (imgData.IsRequestFailedOutOfMemory)
        {
            req.Result.Status = CS_OutOfMemory;
        }
        else
        {
            req.Result.Status = CS_LoadFailed;
        }
    }
    else if (req.Kind == RK_Compute)
    {
        if (req.RequestId != m_nLatestComputeId.load(std::memory_order_acquire))
        {
            req.Result.Status = CS_Idle;
            req.RefRgba.clear();
            req.CurRgba.clear();
            return;
        }
        double dStartMs = Helpers::GetExactTickCount();
        double dScore = 0.0;
        unsigned char* pErrorBgra = NULL;
        ECompareStatus eStatus = QualityCompare::ComputeSSIMULACRA2RGBA(
            req.Width, req.Height, req.RefRgba.data(), req.CurRgba.data(),
            dScore, pErrorBgra, true);
        req.RefRgba.clear();
        req.CurRgba.clear();

        req.Result.ComputeMs = Helpers::GetExactTickCount() - dStartMs;
        req.Result.Status = eStatus;
        req.Result.Score = dScore;
        if (eStatus == CS_Ready && pErrorBgra != NULL)
        {
            CJPEGImage* pErrImg = new (std::nothrow)
                CJPEGImage(req.Width, req.Height, pErrorBgra, NULL, 4, 0,
                           IF_Unknown, false, 0, 1, 0);
            if (pErrImg != NULL)
            {
                req.Result.ErrorMapImage = pErrImg;
            }
            else
            {
                delete[] pErrorBgra;
            }
        }
    }
}

void CQualityCompareThread::AfterFinishProcess(CRequestBase& request)
{
    CCompareRequest& req = (CCompareRequest&)request;
    if (req.TargetWnd != NULL && ::IsWindow(req.TargetWnd))
    {
        ::PostMessage(req.TargetWnd, WM_QUALITY_COMPARE_COMPLETED, 0,
                      (LPARAM)req.RequestId);
    }
    else
    {
        req.Deleted.store(true, std::memory_order_release);
    }
}
