
#include "stdafx.h"
#include "ImageLoadThread.h"
#include <gdiplus.h>
#include "JPEGImage.h"
#include "MessageDef.h"
#include "Helpers.h"
#include "SettingsProvider.h"
#include "ReaderBMP.h"
#include "ReaderDDS.h"
#include "ReaderTGA.h"
#include "ReaderICO.h"
#include "BasicProcessing.h"
#include "dcraw_mod.h"
#include "TJPEGWrapper.h"
#include "PNGWrapper.h"
#include "JXLWrapper.h"
#include "HEIFWrapper.h"
#include "AVIFWrapper.h"
#include "RAWWrapper.h"
#include "WEBPWrapper.h"
#include "QOIWrapper.h"
#include "PSDWrapper.h"
#include "SVGWrapper.h"
#include "JP2Wrapper.h"
#include "MaxImageDef.h"
#include "ICCProfileTransform.h"
#include <vector>

using namespace Gdiplus;

// static initializers
std::atomic<int> CImageLoadThread::m_curHandle(0);

/////////////////////////////////////////////////////////////////////////////////////////////
// static helpers
/////////////////////////////////////////////////////////////////////////////////////////////

struct MagicSignature
{
    int offset1;
    const char* bytes1;
    int len1;
    int offset2;
    const char* bytes2;
    int len2;
    EImageFormat format;
};

static bool MatchMagicBytes(const unsigned char* header,
                            int nSize,
                            int offset,
                            const char* bytes,
                            int len)
{
    return len == 0 || (nSize >= offset + len &&
                        memcmp(header + offset, bytes, (size_t)len) == 0);
}

static EImageFormat MatchMagicTable(const unsigned char* header,
                                    int nSize,
                                    const MagicSignature* table,
                                    size_t count)
{
    for (size_t i = 0; i < count; i++)
    {
        if (MatchMagicBytes(header, nSize, table[i].offset1, table[i].bytes1,
                            table[i].len1) &&
            MatchMagicBytes(header, nSize, table[i].offset2, table[i].bytes2,
                            table[i].len2))
        {
            return table[i].format;
        }
    }
    return IF_Unknown;
}

// find image format of this image by reading some header bytes
static EImageFormat GetImageFormat(LPCWSTR sFileName)
{
    static const MagicSignature kPrimarySignatures[] = {
        {0, "\x42\x4d", 2, 0, NULL, 0, IF_WindowsBMP},
        {0, "\xff\xd8", 2, 0, NULL, 0, IF_JPEG},
        {0, "\x89PNG\x0d\x0a\x1a\x0a", 8, 0, NULL, 0, IF_PNG},
        {0, "GIF87a", 6, 0, NULL, 0, IF_GIF},
        {0, "GIF89a", 6, 0, NULL, 0, IF_GIF},
        {0, "RIFF", 4, 8, "WEBP", 4, IF_WEBP},
        {0, "\xff\x0a", 2, 0, NULL, 0, IF_JXL},
        {0, "\x00\x00\x00\x0cJXL\x20\x0d\x0a\x87\x0a", 12, 0, NULL, 0, IF_JXL},
        // https://github.com/strukturag/libheif/issues/83
        // AV1: avif, avis; H265: heic/heix/hevc/hevx/heim/heis/hevm/hevs; Canon
        // CR3: crx
        {4, "ftyp", 4, 8, "avi", 3, IF_AVIF},
        {4, "ftyp", 4, 8, "hei", 3, IF_HEIF},
        {4, "ftyp", 4, 8, "hev", 3, IF_HEIF},
        {4, "ftyp", 4, 8, "crx ", 4, IF_CameraRAW},
        {0, "qoif", 4, 0, NULL, 0, IF_QOI},
        {0, "8BPS", 4, 0, NULL, 0, IF_PSD},
        {0, "DDS ", 4, 0, NULL, 0, IF_DDS},
        {0, "\xff\x4f\xff\x51", 4, 0, NULL, 0, IF_JP2},
        {0, "\x00\x00\x00\x0cjP\x20\x20\x0d\x0a\x87\x0a", 12, 0, NULL, 0,
         IF_JP2},
    };
    static const MagicSignature kFallbackSignatures[] = {
        // Unspecified ftyp encoding (possibly AVIF or HEIF): mif1, mif2, msf1,
        // miaf, 1pic
        {4, "ftyp", 4, 0, NULL, 0, IF_AVIF},
        // Checked after file extension to avoid classifying TIFF-container RAW
        // (CR2, DNG) as TIFF
        {0, "II*\0", 4, 0, NULL, 0, IF_TIFF},
        {0, "MM\0*", 4, 0, NULL, 0, IF_TIFF},
        // Checked after file extension to avoid classifying uncompressed RGB
        // TGA (00 00 02 00) as CUR
        {0, "\x00\x00\x01\x00", 4, 0, NULL, 0, IF_ICO},
        {0, "\x00\x00\x02\x00", 4, 0, NULL, 0, IF_ICO},
    };

    FILE* fptr = _wfopen(sFileName, L"rb");
    if (fptr == NULL)
    {
        return IF_Unknown;
    }
    unsigned char header[16] = {};
    int nSize = (int)fread((void*)header, 1, sizeof(header), fptr);
    fclose(fptr);
    if (nSize < 2)
    {
        return IF_Unknown;
    }

    EImageFormat eImageFormat = MatchMagicTable(
        header, nSize, kPrimarySignatures, _countof(kPrimarySignatures));
    if (eImageFormat != IF_Unknown)
    {
        return eImageFormat;
    }

    // default fallback if no matches based on magic bytes
    eImageFormat = Helpers::GetImageFormat(sFileName);
    if (eImageFormat != IF_Unknown)
    {
        return eImageFormat;
    }

    return MatchMagicTable(header, nSize, kFallbackSignatures,
                           _countof(kFallbackSignatures));
}

static EImageFormat GetBitmapFormat(Gdiplus::Bitmap* pBitmap)
{
    GUID guid{};
    pBitmap->GetRawFormat(&guid);
    if (guid == Gdiplus::ImageFormatBMP)
    {
        return IF_WindowsBMP;
    }
    else if (guid == Gdiplus::ImageFormatPNG)
    {
        return IF_PNG;
    }
    else if (guid == Gdiplus::ImageFormatGIF)
    {
        return IF_GIF;
    }
    else if (guid == Gdiplus::ImageFormatTIFF)
    {
        return IF_TIFF;
    }
    else if (guid == Gdiplus::ImageFormatJPEG ||
             guid == Gdiplus::ImageFormatEXIF)
    {
        return IF_JPEG;
    }
    else
    {
        return IF_Unknown;
    }
}

static CJPEGImage* ConvertGDIPlusBitmapToJPEGImage(Gdiplus::Bitmap* pBitmap,
                                                   int nFrameIndex,
                                                   void* pEXIFData,
                                                   __int64 nJPEGHash,
                                                   bool& isOutOfMemory,
                                                   bool& isAnimatedGIF)
{
    isOutOfMemory = false;
    isAnimatedGIF = false;
    Gdiplus::Status lastStatus = pBitmap->GetLastStatus();
    if (lastStatus != Gdiplus::Ok)
    {
        isOutOfMemory = lastStatus == Gdiplus::OutOfMemory;
        return NULL;
    }

    if (pBitmap->GetWidth() > MAX_IMAGE_DIMENSION ||
        pBitmap->GetHeight() > MAX_IMAGE_DIMENSION)
    {
        return NULL;
    }
    if ((double)pBitmap->GetWidth() * pBitmap->GetHeight() > MAX_IMAGE_PIXELS)
    {
        isOutOfMemory = true;
        return NULL;
    }

    EImageFormat eImageFormat = GetBitmapFormat(pBitmap);

    // Handle multiframe images.
    // Note that only the first frame dimension is looked at, it is unclear if
    // GDI+ anyway supports image formats with more dimensions
    UINT nDimensions = pBitmap->GetFrameDimensionsCount();
    int nFrameCount = 1;
    if (nDimensions > 0)
    {
        GUID* pDimensionIDs = new GUID[nDimensions];
        pBitmap->GetFrameDimensionsList(pDimensionIDs, nDimensions);
        nFrameCount = pBitmap->GetFrameCount(&pDimensionIDs[0]);
        delete[] pDimensionIDs;
    }
    nFrameIndex = max(0, min(nFrameCount - 1, nFrameIndex));
    int nFrameTimeMs = 100;
    if (nFrameCount > 1)
    {
        isAnimatedGIF = eImageFormat == IF_GIF;
        int nTagFrameDelaySize =
            pBitmap->GetPropertyItemSize(PropertyTagFrameDelay);
        if (nTagFrameDelaySize > 0)
        {
            PropertyItem* pPropertyItem =
                (PropertyItem*)new char[nTagFrameDelaySize];
            if (pBitmap->GetPropertyItem(PropertyTagFrameDelay,
                                         nTagFrameDelaySize,
                                         pPropertyItem) == Gdiplus::Ok &&
                pPropertyItem->value != NULL &&
                pPropertyItem->length >=
                    (ULONG)(nFrameIndex + 1) * sizeof(long))
            {
                nFrameTimeMs = ((long*)pPropertyItem->value)[nFrameIndex] * 10;
            }
            delete[] (char*)pPropertyItem;
        }
        GUID pageGuid =
            (eImageFormat == IF_TIFF) ? FrameDimensionPage : FrameDimensionTime;
        pBitmap->SelectActiveFrame(&pageGuid, nFrameIndex);
    }

    // If there is an alpha channel in the original file we must blit the image
    // onto a background color offscreen bitmap first to achieve proper
    // rendering.
    CJPEGImage* pJPEGImage = NULL;
    Gdiplus::PixelFormat pixelFormat = pBitmap->GetPixelFormat();
    bool bHasAlphaChannel =
        ((pixelFormat & (PixelFormatAlpha | PixelFormatPAlpha)) != 0) ||
        ((pBitmap->GetFlags() & (UINT)Gdiplus::ImageFlagsHasAlpha) != 0);
    Gdiplus::Bitmap* pBmTarget = NULL;
    Gdiplus::Graphics* pBmGraphics = NULL;
    Gdiplus::Bitmap* pBitmapToUse;
    uint8* pStraightBGRA = NULL;
    if (bHasAlphaChannel)
    {
        // Preserve straight-alpha BGRA before compositing onto background
        {
            Gdiplus::Rect srcRect(0, 0, pBitmap->GetWidth(),
                                  pBitmap->GetHeight());
            Gdiplus::BitmapData srcData;
            if (pBitmap->LockBits(&srcRect, Gdiplus::ImageLockModeRead,
                                  PixelFormat32bppARGB,
                                  &srcData) == Gdiplus::Ok)
            {
                bool bAnyTransparent = false;
                for (INT y = 0; y < srcRect.Height && !bAnyTransparent; ++y)
                {
                    const uint8* pRow = (const uint8*)srcData.Scan0 +
                                        (ptrdiff_t)y * srcData.Stride;
                    for (INT x = 0; x < srcRect.Width; ++x)
                    {
                        if (pRow[x * 4 + 3] < 255u)
                        {
                            bAnyTransparent = true;
                            break;
                        }
                    }
                }
                if (bAnyTransparent)
                {
                    size_t nPixels =
                        (size_t)srcRect.Width * (size_t)srcRect.Height;
                    if (nPixels <= SIZE_MAX / 4u)
                    {
                        pStraightBGRA = new (std::nothrow) uint8[nPixels * 4u];
                        if (pStraightBGRA != NULL)
                        {
                            for (INT y = 0; y < srcRect.Height; ++y)
                            {
                                const uint8* pRow =
                                    (const uint8*)srcData.Scan0 +
                                    (ptrdiff_t)y * srcData.Stride;
                                memcpy(
                                    pStraightBGRA +
                                        (size_t)y * (size_t)srcRect.Width * 4u,
                                    pRow, (size_t)srcRect.Width * 4u);
                            }
                        }
                    }
                }
                pBitmap->UnlockBits(&srcData);
            }
        }
        pBmTarget = new Gdiplus::Bitmap(
            pBitmap->GetWidth(), pBitmap->GetHeight(), PixelFormat32bppRGB);
        pBmGraphics = new Gdiplus::Graphics(pBmTarget);
        COLORREF bkColor = CSettingsProvider::This().ColorTransparency();
        Gdiplus::SolidBrush bkBrush(Gdiplus::Color(
            GetRValue(bkColor), GetGValue(bkColor), GetBValue(bkColor)));
        pBmGraphics->FillRectangle(&bkBrush, 0, 0, pBmTarget->GetWidth(),
                                   pBmTarget->GetHeight());
        pBmGraphics->DrawImage(pBitmap, 0, 0, pBmTarget->GetWidth(),
                               pBmTarget->GetHeight());
        pBitmapToUse = pBmTarget;
        if (pBmGraphics->GetLastStatus() == Gdiplus::OutOfMemory)
        {
            isOutOfMemory = true;
            delete[] pStraightBGRA;
            delete pBmGraphics;
            delete pBmTarget;
            return NULL;
        }
    }
    else
    {
        pBitmapToUse = pBitmap;
    }

    Gdiplus::Rect bmRect(0, 0, pBitmap->GetWidth(), pBitmap->GetHeight());
    Gdiplus::BitmapData bmData;
    lastStatus = pBitmapToUse->LockBits(&bmRect, Gdiplus::ImageLockModeRead,
                                        PixelFormat32bppRGB, &bmData);
    if (lastStatus == Gdiplus::Ok)
    {
        assert(bmData.PixelFormat == PixelFormat32bppRGB);
        void* pDIB = CBasicProcessing::ConvertGdiplus32bppRGB(
            bmRect.Width, bmRect.Height, bmData.Stride, bmData.Scan0);
        if (pDIB != NULL)
        {
            pJPEGImage = new CJPEGImage(
                bmRect.Width, bmRect.Height, pDIB, pEXIFData, 4, nJPEGHash,
                eImageFormat, eImageFormat == IF_GIF && nFrameCount > 1,
                nFrameIndex, nFrameCount, nFrameTimeMs);
            if (pStraightBGRA != NULL)
            {
                pJPEGImage->SetOrigStraightBGRA(pStraightBGRA);
                pStraightBGRA = NULL;
            }
            int nGdiBpp = (int)Gdiplus::GetPixelFormatSize(pixelFormat);
            if (nGdiBpp > 0)
            {
                pJPEGImage->SetBitsPerPixel(nGdiBpp);
            }
            UINT nIccPropSize =
                pBitmap->GetPropertyItemSize(PropertyTagICCProfile);
            if (nIccPropSize > (UINT)sizeof(PropertyItem) &&
                nIccPropSize <= 16U * 1024U * 1024U)
            {
                char* pPropBuf = new (std::nothrow) char[nIccPropSize];
                if (pPropBuf != NULL)
                {
                    PropertyItem* pProp = (PropertyItem*)pPropBuf;
                    if (pBitmap->GetPropertyItem(PropertyTagICCProfile,
                                                 nIccPropSize,
                                                 pProp) == Gdiplus::Ok &&
                        pProp->value != NULL && pProp->length > 0)
                    {
                        CString sICCName;
                        if (ICCProfileTransform::GetProfileDescription(
                                pProp->value, (unsigned int)pProp->length,
                                sICCName))
                        {
                            pJPEGImage->SetICCProfileName(sICCName);
                        }
                    }
                    delete[] pPropBuf;
                }
            }
        }
        pBitmapToUse->UnlockBits(&bmData);
    }
    else if (lastStatus == Gdiplus::ValueOverflow)
    {
        isOutOfMemory = true;
    }

    delete[] pStraightBGRA;
    if (pBmGraphics != NULL && pBmTarget != NULL)
    {
        delete pBmGraphics;
        delete pBmTarget;
    }

    pBitmap->GetLastStatus();  // reset status

    return pJPEGImage;
}

/////////////////////////////////////////////////////////////////////////////////////////////
// Public
/////////////////////////////////////////////////////////////////////////////////////////////

CImageLoadThread::CImageLoadThread(void) : CWorkThread(true)
{
    m_pLastBitmap = NULL;
}

CImageLoadThread::~CImageLoadThread(void)
{
    Terminate();
    DeleteCachedGDIBitmap();
    DeleteCachedWebpDecoder();
    DeleteCachedPngDecoder();
    DeleteCachedJxlDecoder();
    DeleteCachedAvifDecoder();
}

int CImageLoadThread::AsyncLoad(LPCWSTR strFileName,
                                int nFrameIndex,
                                const CProcessParams& processParams,
                                HWND targetWnd,
                                HANDLE eventFinished,
                                bool bClearNoProcAfterLoad)
{
    CRequest* pRequest = new CRequest(strFileName, nFrameIndex, targetWnd,
                                      processParams, eventFinished);
    if (bClearNoProcAfterLoad)
    {
        pRequest->ProcessParams.ProcFlags =
            SetProcessingFlag(pRequest->ProcessParams.ProcFlags,
                              PFLAG_NoProcessingAfterLoad, false);
    }

    ProcessAsync(pRequest);

    return pRequest->RequestHandle;
}

CImageData CImageLoadThread::GetLoadedImage(int nHandle)
{
    Helpers::CAutoCriticalSection criticalSection(m_csList);
    CJPEGImage* imageFound = NULL;
    bool bFailedMemory = false;
    bool bFailedException = false;
    std::list<CRequestBase*>::iterator iter;
    for (iter = m_requestList.begin(); iter != m_requestList.end(); iter++)
    {
        if ((*iter)->Type != 0)
        {
            continue;
        }
        CRequest* pRequest = (CRequest*)(*iter);
        if (pRequest->Processed && pRequest->Deleted == false &&
            pRequest->RequestHandle == nHandle)
        {
            imageFound = pRequest->Image;
            bFailedMemory = pRequest->OutOfMemory;
            bFailedException = pRequest->ExceptionError;
            // only mark as deleted
            pRequest->Deleted = true;
            break;
        }
    }
    return CImageData(imageFound, bFailedMemory, bFailedException);
}

void CImageLoadThread::ReleaseFile(LPCWSTR strFileName)
{
    CReleaseFileRequest* pRequest = new CReleaseFileRequest(strFileName);
    ProcessAndWait(pRequest);
}

/////////////////////////////////////////////////////////////////////////////////////////////
// Protected
/////////////////////////////////////////////////////////////////////////////////////////////

// Called on the processing thread
void CImageLoadThread::ProcessRequest(CRequestBase& request)
{
    if (request.Type == CReleaseFileRequest::ReleaseFileRequest)
    {
        CReleaseFileRequest& rq = (CReleaseFileRequest&)request;
        if (rq.FileName == m_sLastFileName)
        {
            DeleteCachedGDIBitmap();
        }
        if (rq.FileName == m_sLastWebpFileName)
        {
            DeleteCachedWebpDecoder();
        }
        if (rq.FileName == m_sLastPngFileName)
        {
            DeleteCachedPngDecoder();
        }
        if (rq.FileName == m_sLastJxlFileName)
        {
            DeleteCachedJxlDecoder();
        }
        if (rq.FileName == m_sLastAvifFileName)
        {
            DeleteCachedAvifDecoder();
        }
        return;
    }

    CRequest& rq = (CRequest&)request;
    double dStartTime = Helpers::GetExactTickCount();
    ICCProfileTransform::ClearLastProfileDescription();
    // Get image format and read the image
    switch (GetImageFormat(rq.FileName))
    {
        case IF_JPEG:
            DeleteUnusedCachedDecoders(CACHE_NONE);
            ProcessReadJPEGRequest(&rq);
            break;
        case IF_WindowsBMP:
            DeleteUnusedCachedDecoders(CACHE_NONE);
            ProcessReadBMPRequest(&rq);
            break;
        case IF_TGA:
            DeleteUnusedCachedDecoders(CACHE_NONE);
            ProcessReadTGARequest(&rq);
            break;
        case IF_DDS:
            DeleteUnusedCachedDecoders(CACHE_NONE);
            ProcessReadDDSRequest(&rq);
            break;
        case IF_ICO:
            DeleteUnusedCachedDecoders(CACHE_NONE);
            ProcessReadICORequest(&rq);
            break;
        case IF_WEBP:
            DeleteUnusedCachedDecoders(CACHE_WEBP);
            ProcessReadWEBPRequest(&rq);
            break;
        case IF_PNG:
            DeleteUnusedCachedDecoders(CACHE_PNG);
            ProcessReadPNGRequest(&rq);
            break;
        case IF_JXL:
            DeleteUnusedCachedDecoders(CACHE_JXL);
            ProcessReadJXLRequest(&rq);
            break;
        case IF_AVIF:
            DeleteUnusedCachedDecoders(CACHE_AVIF);
            ProcessReadAVIFRequest(&rq);
            break;
        case IF_HEIF:
            DeleteUnusedCachedDecoders(CACHE_NONE);
            ProcessReadHEIFRequest(&rq);
            break;
        case IF_PSD:
            DeleteUnusedCachedDecoders(CACHE_NONE);
            ProcessReadPSDRequest(&rq);
            break;
        case IF_CameraRAW:
            DeleteUnusedCachedDecoders(CACHE_NONE);
            ProcessReadRAWRequest(&rq);
            break;
        case IF_QOI:
            DeleteUnusedCachedDecoders(CACHE_NONE);
            ProcessReadQOIRequest(&rq);
            break;
        case IF_SVG:
            DeleteUnusedCachedDecoders(CACHE_NONE);
            ProcessReadSVGRequest(&rq);
            break;
        case IF_JP2:
            DeleteUnusedCachedDecoders(CACHE_NONE);
            ProcessReadJP2Request(&rq);
            break;
        case IF_WIC:
            DeleteUnusedCachedDecoders(CACHE_NONE);
            ProcessReadWICRequest(&rq);
            break;
        default:
            // try with GDI+
            DeleteUnusedCachedDecoders(CACHE_GDI);
            ProcessReadGDIPlusRequest(&rq);
            break;
    }
    // then process the image if read was successful
    if (rq.Image != NULL)
    {
        if (rq.Image->GetICCProfileName()[0] == 0)
        {
            CString sICCProfileName;
            if (ICCProfileTransform::GetLastProfileDescription(sICCProfileName))
            {
                rq.Image->SetICCProfileName(sICCProfileName);
            }
        }
        rq.Image->SetLoadTickCount(Helpers::GetExactTickCount() - dStartTime);
        if (!ProcessImageAfterLoad(&rq))
        {
            delete rq.Image;
            rq.Image = NULL;
            rq.OutOfMemory = true;
        }
    }
}

// Called on the processing thread
void CImageLoadThread::AfterFinishProcess(CRequestBase& request)
{
    if (request.Type == CReleaseFileRequest::ReleaseFileRequest)
    {
        return;
    }

    CRequest& rq = (CRequest&)request;
    if (rq.TargetWnd != NULL)
    {
        // post message to window that request has been processed
        ::PostMessage(rq.TargetWnd, WM_IMAGE_LOAD_COMPLETED, 0,
                      rq.RequestHandle);
    }
}

/////////////////////////////////////////////////////////////////////////////////////////////
// Private
/////////////////////////////////////////////////////////////////////////////////////////////

static void LimitOffsets(CPoint& offsets,
                         CSize clippingSize,
                         const CSize& imageSize)
{
    int nMaxOffsetX = (imageSize.cx - clippingSize.cx) / 2;
    nMaxOffsetX = max(0, nMaxOffsetX);
    int nMaxOffsetY = (imageSize.cy - clippingSize.cy) / 2;
    nMaxOffsetY = max(0, nMaxOffsetY);
    offsets.x = max(-nMaxOffsetX, min(+nMaxOffsetX, offsets.x));
    offsets.y = max(-nMaxOffsetY, min(+nMaxOffsetY, offsets.y));
}

void CImageLoadThread::DeleteCachedGDIBitmap()
{
    if (m_pLastBitmap != NULL)
    {
        delete m_pLastBitmap;
    }
    m_pLastBitmap = NULL;
    m_sLastFileName.Empty();
}

void CImageLoadThread::DeleteCachedWebpDecoder()
{
    WebpReaderWriter::DeleteCache();
    m_sLastWebpFileName.Empty();
}

void CImageLoadThread::DeleteCachedPngDecoder()
{
    PngReader::DeleteCache();
    m_sLastPngFileName.Empty();
}

void CImageLoadThread::DeleteCachedJxlDecoder()
{
    JxlReader::DeleteCache();
    m_sLastJxlFileName.Empty();
}

void CImageLoadThread::DeleteCachedAvifDecoder()
{
    // prevent crashing when libavif/dav1d fail or missing
    UINT nPrevErrorMode = SetErrorMode(SEM_FAILCRITICALERRORS);
    try
    {
        AvifReader::DeleteCache();
    }
    catch (...)
    {
    }
    SetErrorMode(nPrevErrorMode);
    m_sLastAvifFileName.Empty();
}

void CImageLoadThread::DeleteUnusedCachedDecoders(CachedDecoderKind keepKind)
{
    if (keepKind != CACHE_GDI)
    {
        DeleteCachedGDIBitmap();
    }
    if (keepKind != CACHE_WEBP)
    {
        DeleteCachedWebpDecoder();
    }
    if (keepKind != CACHE_PNG)
    {
        DeleteCachedPngDecoder();
    }
    if (keepKind != CACHE_JXL)
    {
        DeleteCachedJxlDecoder();
    }
    if (keepKind != CACHE_AVIF)
    {
        DeleteCachedAvifDecoder();
    }
}

struct JPEGSegment
{
    unsigned char marker;
    const unsigned char* payload;
    size_t payloadLen;
};

// Advances pos to the next JPEG marker segment with a 2-byte length field.
static bool NextJPEGSegment(const unsigned char* pData,
                            size_t nSize,
                            size_t& pos,
                            JPEGSegment& seg)
{
    while (pos < nSize)
    {
        if (pData[pos] != 0xFF)
        {
            return false;
        }
        while (pos < nSize && pData[pos] == 0xFF)
        {
            pos++;
        }
        if (pos >= nSize)
        {
            return false;
        }
        unsigned char marker = pData[pos++];
        if (marker == 0xDA || marker == 0xD9)
        {
            return false;
        }
        if (marker == 0x00 || marker == 0x01 ||
            (marker >= 0xD0 && marker <= 0xD8))
        {
            continue;
        }
        if (nSize - pos < 2)
        {
            return false;
        }
        size_t segLen = ((size_t)pData[pos] << 8) | (size_t)pData[pos + 1];
        if (segLen < 2 || segLen > nSize - pos)
        {
            return false;
        }
        seg.marker = marker;
        seg.payload = pData + pos + 2;
        seg.payloadLen = segLen - 2;
        pos += segLen;
        return true;
    }
    return false;
}

struct ICCChunk
{
    const unsigned char* data;
    size_t length;
    bool present;
};

struct ICCChunkSet
{
    ICCChunk chunks[255];
    unsigned int expectedTotal;
    size_t totalLength;
};

static bool AddJPEGICCChunk(const JPEGSegment& seg,
                            size_t nMaxSize,
                            ICCChunkSet& chunkSet)
{
    if (seg.payloadLen < 14 || memcmp(seg.payload, "ICC_PROFILE\0", 12) != 0)
    {
        return true;
    }
    unsigned int seqNo = seg.payload[12];
    unsigned int numChunks = seg.payload[13];
    if (numChunks == 0 || seqNo == 0 || seqNo > numChunks)
    {
        return false;
    }
    if (chunkSet.expectedTotal == 0)
    {
        chunkSet.expectedTotal = numChunks;
    }
    else if (numChunks != chunkSet.expectedTotal)
    {
        return false;
    }
    unsigned int idx = seqNo - 1;
    size_t chunkLen = seg.payloadLen - 14;
    if (chunkSet.chunks[idx].present ||
        chunkLen > nMaxSize - chunkSet.totalLength)
    {
        return false;
    }
    chunkSet.chunks[idx].data = seg.payload + 14;
    chunkSet.chunks[idx].length = chunkLen;
    chunkSet.chunks[idx].present = true;
    chunkSet.totalLength += chunkLen;
    return true;
}

static bool AssembleICCChunks(const ICCChunkSet& chunkSet,
                              std::vector<unsigned char>& iccProfile)
{
    if (chunkSet.expectedTotal == 0 || chunkSet.totalLength == 0 ||
        chunkSet.totalLength > UINT_MAX)
    {
        return false;
    }
    for (unsigned int i = 0; i < chunkSet.expectedTotal; i++)
    {
        if (!chunkSet.chunks[i].present)
        {
            return false;
        }
    }
    try
    {
        iccProfile.resize(chunkSet.totalLength);
    }
    catch (...)
    {
        iccProfile.clear();
        return false;
    }
    size_t writePos = 0;
    for (unsigned int i = 0; i < chunkSet.expectedTotal; i++)
    {
        if (chunkSet.chunks[i].length > 0)
        {
            memcpy(iccProfile.data() + writePos, chunkSet.chunks[i].data,
                   chunkSet.chunks[i].length);
            writePos += chunkSet.chunks[i].length;
        }
    }
    return true;
}

// Extracts and reassembles multi-chunk JPEG APP2 ("ICC_PROFILE\0") segments
// with full bounds checking.
static bool ExtractJPEGICCProfile(const void* pBuffer,
                                  int nFileSize,
                                  std::vector<unsigned char>& iccProfile)
{
    iccProfile.clear();
    if (pBuffer == NULL || nFileSize < 4)
    {
        return false;
    }
    const unsigned char* pData = (const unsigned char*)pBuffer;
    size_t nSize = (size_t)nFileSize;
    if (pData[0] != 0xFF || pData[1] != 0xD8)
    {
        return false;
    }

    ICCChunkSet chunkSet = {};
    size_t pos = 2;
    JPEGSegment seg = {};
    while (NextJPEGSegment(pData, nSize, pos, seg))
    {
        if (seg.marker == 0xE2 && !AddJPEGICCChunk(seg, nSize, chunkSet))
        {
            return false;
        }
    }
    return AssembleICCChunks(chunkSet, iccProfile);
}

// Reads JFIF APP0 density metadata from a JPEG buffer with bounds checking.
static bool ReadJFIFDensity(const void* pBuffer,
                            int nFileSize,
                            int& densityUnits,
                            int& xDensity,
                            int& yDensity)
{
    densityUnits = 0;
    xDensity = 1;
    yDensity = 1;
    if (pBuffer == NULL || nFileSize < 20)
    {
        return false;
    }
    const unsigned char* pData = (const unsigned char*)pBuffer;
    size_t nSize = (size_t)nFileSize;
    if (pData[0] != 0xFF || pData[1] != 0xD8)
    {
        return false;
    }
    size_t pos = 2;
    JPEGSegment seg = {};
    while (NextJPEGSegment(pData, nSize, pos, seg))
    {
        if (seg.marker == 0xE0 && seg.payloadLen >= 12 &&
            memcmp(seg.payload, "JFIF\0", 5) == 0)
        {
            int units = seg.payload[7];
            int xDens = ((int)seg.payload[8] << 8) | (int)seg.payload[9];
            int yDens = ((int)seg.payload[10] << 8) | (int)seg.payload[11];
            if (units >= 0 && units <= 2 && xDens >= 1 && yDens >= 1)
            {
                densityUnits = units;
                xDensity = xDens;
                yDensity = yDens;
                return true;
            }
        }
    }
    return false;
}

static bool ReadFileToHGlobal(LPCWSTR strFileName,
                              long long nMaxFileSize,
                              HGLOBAL& hFileBuffer,
                              void*& pBuffer,
                              DWORD& nFileSize,
                              bool& bOutOfMemory)
{
    hFileBuffer = NULL;
    pBuffer = NULL;
    nFileSize = 0;

    HANDLE hFile = ::CreateFile(strFileName, GENERIC_READ, FILE_SHARE_READ,
                                NULL, OPEN_EXISTING, 0, NULL);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    long long nFileSize64 = Helpers::GetFileSize(hFile);
    if (nFileSize64 <= 0 || nFileSize64 > nMaxFileSize)
    {
        bOutOfMemory = nFileSize64 > nMaxFileSize;
        ::CloseHandle(hFile);
        return false;
    }
    nFileSize = (DWORD)nFileSize64;
    hFileBuffer = ::GlobalAlloc(GMEM_MOVEABLE, nFileSize);
    pBuffer = (hFileBuffer == NULL) ? NULL : ::GlobalLock(hFileBuffer);
    if (pBuffer == NULL)
    {
        if (hFileBuffer != NULL)
        {
            ::GlobalFree(hFileBuffer);
            hFileBuffer = NULL;
        }
        bOutOfMemory = true;
        ::CloseHandle(hFile);
        return false;
    }
    DWORD nNumBytesRead = 0;
    bool bReadOk =
        (::ReadFile(hFile, pBuffer, nFileSize, &nNumBytesRead, NULL) &&
         nNumBytesRead == nFileSize);
    ::CloseHandle(hFile);
    if (!bReadOk)
    {
        ::GlobalUnlock(hFileBuffer);
        ::GlobalFree(hFileBuffer);
        hFileBuffer = NULL;
        pBuffer = NULL;
        return false;
    }
    return true;
}

static void FreeHGlobalBuffer(HGLOBAL hFileBuffer, void* pBuffer)
{
    if (pBuffer != NULL)
    {
        ::GlobalUnlock(hFileBuffer);
    }
    if (hFileBuffer != NULL)
    {
        ::GlobalFree(hFileBuffer);
    }
}

static CJPEGImage* DecodeHGlobalWithGDIPlus(HGLOBAL hFileBuffer,
                                            void* pEXIFData,
                                            __int64 nJPEGHash,
                                            bool& bOutOfMemory)
{
    IStream* pStream = NULL;
    if (::CreateStreamOnHGlobal(hFileBuffer, FALSE, &pStream) != S_OK)
    {
        bOutOfMemory = true;
        return NULL;
    }
    Gdiplus::Bitmap* pBitmap = Gdiplus::Bitmap::FromStream(
        pStream, CSettingsProvider::This().UseEmbeddedColorProfiles());
    CJPEGImage* pImage = NULL;
    if (pBitmap == NULL)
    {
        bOutOfMemory = true;
    }
    else
    {
        bool isOutOfMemory = false;
        bool isAnimatedGIF = false;
        pImage = ConvertGDIPlusBitmapToJPEGImage(
            pBitmap, 0, pEXIFData, nJPEGHash, isOutOfMemory, isAnimatedGIF);
        bOutOfMemory = (pImage == NULL && isOutOfMemory);
        delete pBitmap;
    }
    pStream->Release();
    return pImage;
}

static void ApplyJPEGICCProfile(const void* pBuffer,
                                int nFileSize,
                                void* pPixelData,
                                int nWidth,
                                int nHeight,
                                bool bApplyTransform)
{
    std::vector<unsigned char> iccProfile;
    if (!ExtractJPEGICCProfile(pBuffer, nFileSize, iccProfile))
    {
        return;
    }
    if (!bApplyTransform ||
        !CSettingsProvider::This().UseEmbeddedColorProfiles())
    {
        CString sProfileName;
        if (ICCProfileTransform::GetProfileDescription(
                iccProfile.data(), (unsigned int)iccProfile.size(),
                sProfileName))
        {
            ICCProfileTransform::SetLastProfileDescription(sProfileName);
        }
        return;
    }
    void* transform = ICCProfileTransform::CreateTransform(
        iccProfile.data(), (unsigned int)iccProfile.size(),
        ICCProfileTransform::FORMAT_BGR);
    if (transform != NULL)
    {
        unsigned int stride =
            (unsigned int)(((uint64_t)nWidth * 3ULL + 3ULL) & ~3ULL);
        ICCProfileTransform::DoTransform(transform, pPixelData, pPixelData,
                                         (unsigned int)nWidth,
                                         (unsigned int)nHeight, stride);
        ICCProfileTransform::DeleteTransform(transform);
    }
}

static void ApplyJFIFDensity(CJPEGImage* pImage,
                             const void* pBuffer,
                             int nFileSize)
{
    int nDensityUnits = 0, nXDensity = 1, nYDensity = 1;
    if (pImage != NULL && ReadJFIFDensity(pBuffer, nFileSize, nDensityUnits,
                                          nXDensity, nYDensity))
    {
        pImage->SetJFIFDensity(nDensityUnits, nXDensity, nYDensity);
    }
}

static uint8* ExtractAndBlendAlphaWithBackground(void* pPixelData,
                                                 int nWidth,
                                                 int nHeight)
{
    COLORREF bgColor = CSettingsProvider::This().ColorTransparency();
    return CJPEGImage::ExtractStraightAlphaAndBlend(pPixelData, nWidth, nHeight,
                                                    bgColor);
}

void CImageLoadThread::DecodeJPEGWithTurboJpeg(CRequest* request,
                                               void* pBuffer,
                                               int nFileSize)
{
    int nWidth = 0, nHeight = 0, nBPP = 0;
    TJSAMP eChromoSubSampling = (TJSAMP)0;
    bool bOutOfMemory = false;
    int nDensityUnits = 0, nXDensity = 1, nYDensity = 1;
    int nInputQuality = -1;

    void* pPixelData = TurboJpeg::ReadImage(
        nWidth, nHeight, nBPP, eChromoSubSampling, bOutOfMemory, pBuffer,
        nFileSize, &nDensityUnits, &nXDensity, &nYDensity, &nInputQuality);

    // Color and b/w JPEG is supported
    if (pPixelData != NULL && (nBPP == 3 || nBPP == 1))
    {
        ApplyJPEGICCProfile(pBuffer, nFileSize, pPixelData, nWidth, nHeight,
                            nBPP == 3);
        request->Image =
            new CJPEGImage(nWidth, nHeight, pPixelData,
                           Helpers::FindEXIFBlock(pBuffer, nFileSize), nBPP,
                           Helpers::CalculateJPEGFileHash(pBuffer, nFileSize),
                           IF_JPEG, false, 0, 1, 0);
        request->Image->SetJPEGComment(
            Helpers::GetJPEGComment(pBuffer, nFileSize));
        request->Image->SetJPEGChromoSampling(eChromoSubSampling);
        request->Image->SetInputJPEGQuality(nInputQuality);
        request->Image->SetJFIFDensity(nDensityUnits, nXDensity, nYDensity);
        return;
    }

    delete[] (unsigned char*)pPixelData;
    if (bOutOfMemory)
    {
        request->OutOfMemory = true;
        return;
    }
    // failed, try GDI+
    ProcessReadGDIPlusRequest(request);
    ApplyJFIFDensity(request->Image, pBuffer, nFileSize);
    if (request->Image != NULL)
    {
        request->Image->SetInputJPEGQuality(
            TurboJpeg::EstimateQuality(pBuffer, nFileSize));
    }
}

void CImageLoadThread::ProcessReadJPEGRequest(CRequest* request)
{
    HGLOBAL hFileBuffer = NULL;
    void* pBuffer = NULL;
    DWORD nFileSizeDword = 0;
    if (!ReadFileToHGlobal(request->FileName, MAX_JPEG_FILE_SIZE, hFileBuffer,
                           pBuffer, nFileSizeDword, request->OutOfMemory))
    {
        return;
    }
    int nFileSize = (int)nFileSizeDword;
    try
    {
        bool bUseGDIPlus = CSettingsProvider::This().ForceGDIPlus();
        if (bUseGDIPlus)
        {
            request->Image = DecodeHGlobalWithGDIPlus(
                hFileBuffer, Helpers::FindEXIFBlock(pBuffer, nFileSize),
                Helpers::CalculateJPEGFileHash(pBuffer, nFileSize),
                request->OutOfMemory);
            if (request->Image != NULL)
            {
                request->Image->SetJPEGComment(
                    Helpers::GetJPEGComment(pBuffer, nFileSize));
                ApplyJFIFDensity(request->Image, pBuffer, nFileSize);
                request->Image->SetInputJPEGQuality(
                    TurboJpeg::EstimateQuality(pBuffer, nFileSize));
            }
        }
        if (!bUseGDIPlus || request->OutOfMemory)
        {
            DecodeJPEGWithTurboJpeg(request, pBuffer, nFileSize);
        }
    }
    catch (...)
    {
        delete request->Image;
        request->Image = NULL;
        request->ExceptionError = true;
    }
    FreeHGlobalBuffer(hFileBuffer, pBuffer);
}

void CImageLoadThread::ProcessReadBMPRequest(CRequest* request)
{
    bool bOutOfMemory;
    request->Image = CReaderBMP::ReadBmpImage(request->FileName, bOutOfMemory);
    if (bOutOfMemory)
    {
        request->OutOfMemory = true;
    }
    else if (request->Image == NULL)
    {
        // probably one of the bitmap formats that can not be read directly, try
        // with GDI+
        ProcessReadGDIPlusRequest(request);
    }
}

void CImageLoadThread::ProcessReadTGARequest(CRequest* request)
{
    bool bOutOfMemory;
    request->Image = CReaderTGA::ReadTgaImage(
        request->FileName, CSettingsProvider::This().ColorTransparency(),
        bOutOfMemory);
    if (bOutOfMemory)
    {
        request->OutOfMemory = true;
    }
}

void CImageLoadThread::ProcessReadDDSRequest(CRequest* request)
{
    bool bOutOfMemory = false;
    request->Image = CReaderDDS::ReadDdsImage(
        request->FileName, request->FrameIndex,
        CSettingsProvider::This().ColorTransparency(), bOutOfMemory);
    if (bOutOfMemory)
    {
        request->OutOfMemory = true;
    }
}

void CImageLoadThread::ProcessReadICORequest(CRequest* request)
{
    bool bOutOfMemory = false;
    try
    {
        request->Image = CReaderICO::ReadIcoImage(
            request->FileName, request->FrameIndex,
            CSettingsProvider::This().ColorTransparency(), bOutOfMemory);
    }
    catch (...)
    {
        delete request->Image;
        request->Image = NULL;
        request->ExceptionError = true;
    }
    if (bOutOfMemory)
    {
        request->OutOfMemory = true;
    }
}

void CImageLoadThread::ProcessReadWEBPRequest(CRequest* request)
{
    bool bUseCachedDecoder = false;
    const wchar_t* sFileName;
    sFileName = (const wchar_t*)request->FileName;
    if (sFileName != m_sLastWebpFileName)
    {
        DeleteCachedWebpDecoder();
    }
    else
    {
        bUseCachedDecoder = true;
    }

    HANDLE hFile = INVALID_HANDLE_VALUE;
    if (!bUseCachedDecoder)
    {
        hFile = ::CreateFile(request->FileName, GENERIC_READ, FILE_SHARE_READ,
                             NULL, OPEN_EXISTING, 0, NULL);
        if (hFile == INVALID_HANDLE_VALUE)
        {
            return;
        }
    }
    char* pBuffer = NULL;
    try
    {
        int nFileSize = 0;
        unsigned int nNumBytesRead;
        if (!bUseCachedDecoder)
        {
            // Don't read too huge files
            long long nFileSize64 = Helpers::GetFileSize(hFile);
            if (nFileSize64 <= 0 || nFileSize64 > MAX_WEBP_FILE_SIZE)
            {
                request->OutOfMemory = nFileSize64 > MAX_WEBP_FILE_SIZE;
                ::CloseHandle(hFile);
                return;
            }
            nFileSize = (int)nFileSize64;

            pBuffer = new (std::nothrow) char[nFileSize];
            if (pBuffer == NULL)
            {
                request->OutOfMemory = true;
                ::CloseHandle(hFile);
                return;
            }
        }
        if (bUseCachedDecoder || (::ReadFile(hFile, pBuffer, (DWORD)nFileSize,
                                             (LPDWORD)&nNumBytesRead, NULL) &&
                                  nNumBytesRead == (DWORD)nFileSize))
        {
            int nWidth, nHeight;
            bool bHasAnimation = bUseCachedDecoder;
            int nFrameCount = 1;
            int nFrameTimeMs = 0;
            int nBPP;
            void* pEXIFData;
            uint8* pPixelData = (uint8*)WebpReaderWriter::ReadImage(
                nWidth, nHeight, nBPP, bHasAnimation, nFrameCount, nFrameTimeMs,
                pEXIFData, request->OutOfMemory, pBuffer, nFileSize,
                request->FrameIndex);
            if (pPixelData && nBPP == 4)
            {
                uint8* pStraightBGRA = ExtractAndBlendAlphaWithBackground(
                    pPixelData, nWidth, nHeight);

                if (bHasAnimation)
                {
                    m_sLastWebpFileName = sFileName;
                }
                int nClampedFrame =
                    max(0, min(max(1, nFrameCount) - 1, request->FrameIndex));
                request->Image = new CJPEGImage(
                    nWidth, nHeight, pPixelData, pEXIFData, nBPP, 0, IF_WEBP,
                    bHasAnimation, nClampedFrame, nFrameCount, nFrameTimeMs);
                request->Image->SetOrigStraightBGRA(pStraightBGRA);
                free(pEXIFData);
            }
            else
            {
                delete[] pPixelData;
                free(pEXIFData);
                DeleteCachedWebpDecoder();
            }
        }
    }
    catch (...)
    {
        delete request->Image;
        request->Image = NULL;
    }
    if (!bUseCachedDecoder)
    {
        ::CloseHandle(hFile);
        delete[] pBuffer;
    }
}

void CImageLoadThread::DecodePNGImage(CRequest* request,
                                      bool bUseCachedDecoder,
                                      HGLOBAL hFileBuffer,
                                      void* pBuffer,
                                      DWORD nFileSize)
{
    int nWidth = 0, nHeight = 0, nBPP = 0, nFrameCount = 1, nFrameTimeMs = 0;
    bool bHasAnimation = false;
    uint8* pPixelData = NULL;
    void* pEXIFData = NULL;

    bool bUseGDIPlus = CSettingsProvider::This().ForceGDIPlus();
    if (bUseCachedDecoder || !bUseGDIPlus ||
        PngReader::MustUseLibpng(pBuffer, nFileSize))
    {
        pPixelData = (uint8*)PngReader::ReadImage(
            nWidth, nHeight, nBPP, bHasAnimation, nFrameCount, nFrameTimeMs,
            pEXIFData, request->OutOfMemory, pBuffer, nFileSize,
            request->FrameIndex);
    }

    if (pPixelData != NULL)
    {
        if (bHasAnimation)
        {
            m_sLastPngFileName = request->FileName;
        }
        uint8* pStraightBGRA =
            ExtractAndBlendAlphaWithBackground(pPixelData, nWidth, nHeight);
        int nClampedFrame =
            max(0, min(max(1, nFrameCount) - 1, request->FrameIndex));
        request->Image = new CJPEGImage(
            nWidth, nHeight, pPixelData, pEXIFData, 4, 0, IF_PNG, bHasAnimation,
            nClampedFrame, nFrameCount, nFrameTimeMs);
        request->Image->SetOrigStraightBGRA(pStraightBGRA);
    }
    else
    {
        DeleteCachedPngDecoder();
        if (hFileBuffer != NULL)
        {
            pEXIFData = PngReader::GetEXIFBlock(pBuffer, nFileSize);
            request->Image = DecodeHGlobalWithGDIPlus(hFileBuffer, pEXIFData, 0,
                                                      request->OutOfMemory);
        }
    }
    free(pEXIFData);
}

void CImageLoadThread::ProcessReadPNGRequest(CRequest* request)
{
    bool bUseCachedDecoder = (request->FileName == m_sLastPngFileName);
    if (!bUseCachedDecoder)
    {
        DeleteCachedPngDecoder();
    }

    HGLOBAL hFileBuffer = NULL;
    void* pBuffer = NULL;
    DWORD nFileSize = 0;
    if (!bUseCachedDecoder &&
        !ReadFileToHGlobal(request->FileName, MAX_PNG_FILE_SIZE, hFileBuffer,
                           pBuffer, nFileSize, request->OutOfMemory))
    {
        return;
    }

    try
    {
        DecodePNGImage(request, bUseCachedDecoder, hFileBuffer, pBuffer,
                       nFileSize);
    }
    catch (...)
    {
        delete request->Image;
        request->Image = NULL;
        request->ExceptionError = true;
    }
    if (!bUseCachedDecoder)
    {
        FreeHGlobalBuffer(hFileBuffer, pBuffer);
    }
}

void CImageLoadThread::ProcessReadJXLRequest(CRequest* request)
{
    bool bUseCachedDecoder = false;
    const wchar_t* sFileName;
    sFileName = (const wchar_t*)request->FileName;
    if (sFileName != m_sLastJxlFileName)
    {
        DeleteCachedJxlDecoder();
    }
    else
    {
        bUseCachedDecoder = true;
    }

    HANDLE hFile = INVALID_HANDLE_VALUE;
    if (!bUseCachedDecoder)
    {
        hFile = ::CreateFile(request->FileName, GENERIC_READ, FILE_SHARE_READ,
                             NULL, OPEN_EXISTING, 0, NULL);
        if (hFile == INVALID_HANDLE_VALUE)
        {
            return;
        }
    }
    char* pBuffer = NULL;
    UINT nPrevErrorMode = SetErrorMode(SEM_FAILCRITICALERRORS);
    try
    {
        int nFileSize = 0;
        unsigned int nNumBytesRead;
        if (!bUseCachedDecoder)
        {
            // Don't read too huge files
            long long nFileSize64 = Helpers::GetFileSize(hFile);
            if (nFileSize64 <= 0 || nFileSize64 > MAX_JXL_FILE_SIZE)
            {
                request->OutOfMemory = nFileSize64 > MAX_JXL_FILE_SIZE;
                ::CloseHandle(hFile);
                return;
            }
            nFileSize = (int)nFileSize64;

            pBuffer = new (std::nothrow) char[nFileSize];
            if (pBuffer == NULL)
            {
                request->OutOfMemory = true;
                ::CloseHandle(hFile);
                return;
            }
        }
        if (bUseCachedDecoder || (::ReadFile(hFile, pBuffer, (DWORD)nFileSize,
                                             (LPDWORD)&nNumBytesRead, NULL) &&
                                  nNumBytesRead == (DWORD)nFileSize))
        {
            int nWidth, nHeight, nBPP, nFrameCount, nFrameTimeMs;
            bool bHasAnimation;
            void* pEXIFData;
            uint8* pPixelData = (uint8*)JxlReader::ReadImage(
                nWidth, nHeight, nBPP, bHasAnimation, nFrameCount, nFrameTimeMs,
                pEXIFData, request->OutOfMemory, pBuffer, nFileSize,
                request->FrameIndex);
            if (pPixelData != NULL)
            {
                if (bHasAnimation)
                {
                    m_sLastJxlFileName = sFileName;
                }
                uint8* pStraightBGRA = ExtractAndBlendAlphaWithBackground(
                    pPixelData, nWidth, nHeight);

                int nClampedFrame =
                    max(0, min(max(1, nFrameCount) - 1, request->FrameIndex));
                request->Image = new CJPEGImage(
                    nWidth, nHeight, pPixelData, pEXIFData, 4, 0, IF_JXL,
                    bHasAnimation, nClampedFrame, nFrameCount, nFrameTimeMs);
                request->Image->SetOrigStraightBGRA(pStraightBGRA);
                free(pEXIFData);
            }
            else
            {
                DeleteCachedJxlDecoder();
            }
        }
    }
    catch (...)
    {
        delete request->Image;
        request->Image = NULL;
        request->ExceptionError = true;
    }
    SetErrorMode(nPrevErrorMode);
    if (!bUseCachedDecoder)
    {
        ::CloseHandle(hFile);
        delete[] pBuffer;
    }
}

void CImageLoadThread::ProcessReadAVIFRequest(CRequest* request)
{
    bool bSuccess = false;
    bool bUseCachedDecoder = false;
    const wchar_t* sFileName;
    sFileName = (const wchar_t*)request->FileName;
    if (sFileName != m_sLastAvifFileName)
    {
        DeleteCachedAvifDecoder();
    }
    else
    {
        bUseCachedDecoder = true;
    }

    HANDLE hFile = INVALID_HANDLE_VALUE;
    if (!bUseCachedDecoder)
    {
        hFile = ::CreateFile(request->FileName, GENERIC_READ, FILE_SHARE_READ,
                             NULL, OPEN_EXISTING, 0, NULL);
        if (hFile == INVALID_HANDLE_VALUE)
        {
            return;
        }
    }
    char* pBuffer = NULL;
    UINT nPrevErrorMode = SetErrorMode(SEM_FAILCRITICALERRORS);
    try
    {
        int nFileSize = 0;
        unsigned int nNumBytesRead;
        if (!bUseCachedDecoder)
        {
            // Don't read too huge files
            long long nFileSize64 = Helpers::GetFileSize(hFile);
            if (nFileSize64 <= 0 || nFileSize64 > MAX_HEIF_FILE_SIZE)
            {
                request->OutOfMemory = nFileSize64 > MAX_HEIF_FILE_SIZE;
                ::CloseHandle(hFile);
                return;
            }
            nFileSize = (int)nFileSize64;

            pBuffer = new (std::nothrow) char[nFileSize];
            if (pBuffer == NULL)
            {
                request->OutOfMemory = true;
                ::CloseHandle(hFile);
                return;
            }
        }
        if (bUseCachedDecoder || (::ReadFile(hFile, pBuffer, (DWORD)nFileSize,
                                             (LPDWORD)&nNumBytesRead, NULL) &&
                                  nNumBytesRead == (DWORD)nFileSize))
        {
            int nWidth, nHeight, nBPP, nFrameCount, nFrameTimeMs;
            bool bHasAnimation;
            void* pEXIFData;
            uint8* pPixelData = (uint8*)AvifReader::ReadImage(
                nWidth, nHeight, nBPP, bHasAnimation, request->FrameIndex,
                nFrameCount, nFrameTimeMs, pEXIFData, request->OutOfMemory,
                pBuffer, nFileSize);
            if (pPixelData != NULL)
            {
                if (bHasAnimation)
                {
                    m_sLastAvifFileName = sFileName;
                }
                uint8* pStraightBGRA = ExtractAndBlendAlphaWithBackground(
                    pPixelData, nWidth, nHeight);

                request->Image =
                    new CJPEGImage(nWidth, nHeight, pPixelData, pEXIFData, 4, 0,
                                   IF_AVIF, bHasAnimation, request->FrameIndex,
                                   nFrameCount, nFrameTimeMs);
                request->Image->SetOrigStraightBGRA(pStraightBGRA);
                free(pEXIFData);
                bSuccess = true;
            }
            else
            {
                DeleteCachedAvifDecoder();
            }
        }
    }
    catch (...)
    {
        delete request->Image;
        request->Image = NULL;
        request->ExceptionError = true;
    }
    SetErrorMode(nPrevErrorMode);
    if (!bUseCachedDecoder)
    {
        ::CloseHandle(hFile);
        delete[] pBuffer;
    }
    if (!bSuccess)
    {
        return ProcessReadHEIFRequest(request);
    }
}

void CImageLoadThread::ProcessReadHEIFRequest(CRequest* request)
{
    HANDLE hFile;
    hFile = ::CreateFile(request->FileName, GENERIC_READ, FILE_SHARE_READ, NULL,
                         OPEN_EXISTING, 0, NULL);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        return;
    }
    char* pBuffer = NULL;
    UINT nPrevErrorMode = SetErrorMode(SEM_FAILCRITICALERRORS);
    try
    {
        unsigned int nNumBytesRead;
        // Don't read too huge files
        long long nFileSize64 = Helpers::GetFileSize(hFile);
        if (nFileSize64 <= 0 || nFileSize64 > MAX_HEIF_FILE_SIZE)
        {
            request->OutOfMemory = nFileSize64 > MAX_HEIF_FILE_SIZE;
            ::CloseHandle(hFile);
            return;
        }
        int nFileSize = (int)nFileSize64;

        pBuffer = new (std::nothrow) char[nFileSize];
        if (pBuffer == NULL)
        {
            request->OutOfMemory = true;
            ::CloseHandle(hFile);
            return;
        }
        if (::ReadFile(hFile, pBuffer, (DWORD)nFileSize,
                       (LPDWORD)&nNumBytesRead, NULL) &&
            nNumBytesRead == (DWORD)nFileSize)
        {
            int nWidth, nHeight, nBPP, nFrameCount, nFrameTimeMs;
            nFrameCount = 1;
            nFrameTimeMs = 0;
            void* pEXIFData;
            uint8* pPixelData = (uint8*)HeifReader::ReadImage(
                nWidth, nHeight, nBPP, nFrameCount, pEXIFData,
                request->OutOfMemory, request->FrameIndex, pBuffer, nFileSize);
            if (pPixelData != NULL)
            {
                uint8* pStraightBGRA = ExtractAndBlendAlphaWithBackground(
                    pPixelData, nWidth, nHeight);

                request->Image = new CJPEGImage(
                    nWidth, nHeight, pPixelData, pEXIFData, nBPP, 0, IF_HEIF,
                    false, request->FrameIndex, nFrameCount, nFrameTimeMs);
                request->Image->SetOrigStraightBGRA(pStraightBGRA);
                free(pEXIFData);
            }
        }
    }
    catch (const heif::Error&)
    {
        // invalid image
        delete request->Image;
        request->Image = NULL;
    }
    catch (...)
    {
        delete request->Image;
        request->Image = NULL;
        request->ExceptionError = true;
    }
    SetErrorMode(nPrevErrorMode);
    ::CloseHandle(hFile);
    delete[] pBuffer;
}

void CImageLoadThread::ProcessReadPSDRequest(CRequest* request)
{
    request->Image =
        PsdReader::ReadImage(request->FileName, request->OutOfMemory);
    if (request->Image == NULL && !request->OutOfMemory)
    {
        request->Image =
            PsdReader::ReadThumb(request->FileName, request->OutOfMemory);
    }
}

void CImageLoadThread::ProcessReadQOIRequest(CRequest* request)
{
    HANDLE hFile;
    hFile = ::CreateFile(request->FileName, GENERIC_READ, FILE_SHARE_READ, NULL,
                         OPEN_EXISTING, 0, NULL);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        return;
    }
    char* pBuffer = NULL;
    try
    {
        unsigned int nNumBytesRead;
        // Don't read too huge files
        long long nFileSize64 = Helpers::GetFileSize(hFile);
        if (nFileSize64 <= 0 || nFileSize64 > MAX_PNG_FILE_SIZE)
        {
            request->OutOfMemory = nFileSize64 > MAX_PNG_FILE_SIZE;
            ::CloseHandle(hFile);
            return;
        }
        int nFileSize = (int)nFileSize64;

        pBuffer = new (std::nothrow) char[nFileSize];
        if (pBuffer == NULL)
        {
            request->OutOfMemory = true;
            ::CloseHandle(hFile);
            return;
        }
        if (::ReadFile(hFile, pBuffer, (DWORD)nFileSize,
                       (LPDWORD)&nNumBytesRead, NULL) &&
            nNumBytesRead == (DWORD)nFileSize)
        {
            int nWidth, nHeight, nBPP;
            void* pPixelData = QoiReaderWriter::ReadImage(nWidth, nHeight, nBPP,
                                                          request->OutOfMemory,
                                                          pBuffer, nFileSize);
            if (pPixelData != NULL)
            {
                uint8* pStraightBGRA = NULL;
                if (nBPP == 4)
                {
                    pStraightBGRA = ExtractAndBlendAlphaWithBackground(
                        pPixelData, nWidth, nHeight);
                }
                request->Image =
                    new CJPEGImage(nWidth, nHeight, pPixelData, NULL, nBPP, 0,
                                   IF_QOI, false, 0, 1, 0);
                request->Image->SetOrigStraightBGRA(pStraightBGRA);
            }
        }
    }
    catch (...)
    {
        delete request->Image;
        request->Image = NULL;
        request->ExceptionError = true;
    }
    ::CloseHandle(hFile);
    delete[] pBuffer;
}

void CImageLoadThread::ProcessReadSVGRequest(CRequest* request)
{
    HANDLE hFile = ::CreateFile(request->FileName, GENERIC_READ,
                                FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        return;
    }
    char* pBuffer = NULL;
    CSvgDocument* pSvgDoc = NULL;
    void* pPixelData = NULL;
    try
    {
#ifdef _WIN64
        const long long nMaxSvgFileSize = 64LL * 1024LL * 1024LL;
#else
        const long long nMaxSvgFileSize = 50LL * 1024LL * 1024LL;
#endif
        long long nFileSize64 = Helpers::GetFileSize(hFile);
        if (nFileSize64 <= 0 || nFileSize64 > nMaxSvgFileSize)
        {
            request->OutOfMemory = nFileSize64 > nMaxSvgFileSize;
            ::CloseHandle(hFile);
            return;
        }
        int nFileSize = (int)nFileSize64;

        pBuffer = new (std::nothrow) char[nFileSize];
        if (pBuffer == NULL)
        {
            request->OutOfMemory = true;
            ::CloseHandle(hFile);
            return;
        }
        DWORD nNumBytesRead = 0;
        if (::ReadFile(hFile, pBuffer, (DWORD)nFileSize, &nNumBytesRead,
                       NULL) &&
            nNumBytesRead == (DWORD)nFileSize)
        {
            COLORREF bgColor = CSettingsProvider::This().ColorTransparency();
            pSvgDoc = CSvgDocument::CreateFromBuffer(
                pBuffer, nFileSize, bgColor, request->OutOfMemory);
            if (pSvgDoc != NULL)
            {
                pPixelData = pSvgDoc->RenderFullWithAlpha(request->OutOfMemory);
                if (pPixelData != NULL)
                {
                    uint8* pStraightBGRA =
                        CJPEGImage::ExtractStraightAlphaAndBlend(
                            pPixelData, pSvgDoc->OrigWidth(),
                            pSvgDoc->OrigHeight(), bgColor);
                    CJPEGImage* pImage = new CJPEGImage(
                        pSvgDoc->OrigWidth(), pSvgDoc->OrigHeight(), pPixelData,
                        NULL, 4, 0, IF_SVG, false, 0, 1, 0);
                    pPixelData = NULL;
                    pImage->SetOrigStraightBGRA(pStraightBGRA);
                    pImage->SetSvgDocument(pSvgDoc);
                    pSvgDoc = NULL;
                    request->Image = pImage;
                }
            }
        }
    }
    catch (...)
    {
        delete[] (uint8*)pPixelData;
        delete pSvgDoc;
        delete request->Image;
        request->Image = NULL;
        request->ExceptionError = true;
    }
    delete[] (uint8*)pPixelData;
    delete pSvgDoc;
    ::CloseHandle(hFile);
    delete[] pBuffer;
}

void CImageLoadThread::ProcessReadJP2Request(CRequest* request)
{
    HANDLE hFile = ::CreateFile(request->FileName, GENERIC_READ,
                                FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        return;
    }
    char* pBuffer = NULL;
    void* pPixelData = NULL;
    try
    {
        DWORD nNumBytesRead = 0;
        long long nFileSize64 = Helpers::GetFileSize(hFile);
        if (nFileSize64 <= 0 || nFileSize64 > MAX_PNG_FILE_SIZE)
        {
            request->OutOfMemory = nFileSize64 > MAX_PNG_FILE_SIZE;
            ::CloseHandle(hFile);
            return;
        }
        size_t nFileSize = (size_t)nFileSize64;

        pBuffer = new (std::nothrow) char[nFileSize];
        if (pBuffer == NULL)
        {
            request->OutOfMemory = true;
            ::CloseHandle(hFile);
            return;
        }
        if (::ReadFile(hFile, pBuffer, (DWORD)nFileSize, &nNumBytesRead,
                       NULL) &&
            nNumBytesRead == (DWORD)nFileSize)
        {
            int nWidth = 0;
            int nHeight = 0;
            int nBPP = 0;
            pPixelData =
                Jp2Reader::ReadImage(nWidth, nHeight, nBPP,
                                     request->OutOfMemory, pBuffer, nFileSize);
            if (pPixelData != NULL)
            {
                uint8* pStraightBGRA = NULL;
                if (nBPP == 4)
                {
                    pStraightBGRA = ExtractAndBlendAlphaWithBackground(
                        pPixelData, nWidth, nHeight);
                }
                request->Image =
                    new CJPEGImage(nWidth, nHeight, pPixelData, NULL, nBPP, 0,
                                   IF_JP2, false, 0, 1, 0);
                request->Image->SetOrigStraightBGRA(pStraightBGRA);
                pPixelData = NULL;
            }
        }
    }
    catch (...)
    {
        delete[] (uint8*)pPixelData;
        delete request->Image;
        request->Image = NULL;
        request->ExceptionError = true;
    }
    ::CloseHandle(hFile);
    delete[] pBuffer;
}

void CImageLoadThread::ProcessReadRAWRequest(CRequest* request)
{
    bool bOutOfMemory = false;
    try
    {
        int fullsize = CSettingsProvider::This().DisplayFullSizeRAW();

        // Try with libraw
        UINT nPrevErrorMode = SetErrorMode(SEM_FAILCRITICALERRORS);
        try
        {
            if (fullsize == 2 || fullsize == 3)
            {
                request->Image = RawReader::ReadImage(
                    request->FileName, bOutOfMemory, fullsize == 2);
            }
            if (request->Image == NULL && fullsize == 2)
            {
                request->Image =
                    CReaderRAW::ReadRawImage(request->FileName, bOutOfMemory);
            }
            if (request->Image == NULL)
            {
                request->Image =
                    RawReader::ReadImage(request->FileName, bOutOfMemory,
                                         fullsize == 0 || fullsize == 3);
            }
        }
        catch (...)
        {
            // libraw.dll not found or VC++ Runtime not installed
        }
        SetErrorMode(nPrevErrorMode);

        // Try with dcraw_mod
        if (request->Image == NULL && fullsize != 1 && fullsize != 2)
        {
            request->Image =
                CReaderRAW::ReadRawImage(request->FileName, bOutOfMemory);
        }
    }
    catch (...)
    {
        delete request->Image;
        request->Image = NULL;
    }
    if (bOutOfMemory)
    {
        request->OutOfMemory = true;
    }
}

void CImageLoadThread::ProcessReadGDIPlusRequest(CRequest* request)
{
    const wchar_t* sFileName;
    sFileName = (const wchar_t*)request->FileName;

    Gdiplus::Bitmap* pBitmap = NULL;
    if (sFileName == m_sLastFileName)
    {
        pBitmap = m_pLastBitmap;
    }
    else
    {
        DeleteCachedGDIBitmap();
        m_pLastBitmap = pBitmap = new Gdiplus::Bitmap(
            sFileName, CSettingsProvider::This().UseEmbeddedColorProfiles());
        m_sLastFileName = sFileName;
    }
    bool isOutOfMemory, isAnimatedGIF;
    request->Image = ConvertGDIPlusBitmapToJPEGImage(
        pBitmap, request->FrameIndex, NULL, 0, isOutOfMemory, isAnimatedGIF);
    request->OutOfMemory = request->Image == NULL && isOutOfMemory;
    if (!isAnimatedGIF)
    {
        DeleteCachedGDIBitmap();
    }
}

static unsigned char* alloc(size_t sizeInBytes)
{
    return new (std::nothrow) unsigned char[sizeInBytes];
}

static void dealloc(unsigned char* buffer)
{
    delete[] buffer;
}

typedef unsigned char* Allocator(size_t sizeInBytes);
typedef void Deallocator(unsigned char* buffer);

__declspec(dllimport) unsigned char* __stdcall LoadImageWithWIC(
    LPCWSTR fileName,
    Allocator* allocator,
    Deallocator* deallocator,
    unsigned int* width,
    unsigned int* height);

void CImageLoadThread::ProcessReadWICRequest(CRequest* request)
{
    const wchar_t* sFileName;
    sFileName = (const wchar_t*)request->FileName;

    try
    {
        uint32 nWidth = 0, nHeight = 0;
        unsigned char* pDIB =
            LoadImageWithWIC(sFileName, &alloc, &dealloc, &nWidth, &nHeight);
        if (pDIB != NULL)
        {
            request->Image = new CJPEGImage(nWidth, nHeight, pDIB, NULL, 4, 0,
                                            IF_WIC, false, 0, 1, 0);
        }
    }
    catch (...)
    {
        // fatal error in WIC
    }
}

bool CImageLoadThread::ProcessImageAfterLoad(CRequest* request)
{
    // set process parameters depending on filename
    request->Image->SetFileDependentProcessParams(request->FileName,
                                                  &(request->ProcessParams));

    // First do rotation, this maybe modifies the width and height
    if (!request->Image->VerifyRotation(
            CRotationParams(request->ProcessParams.RotationParams,
                            request->ProcessParams.RotationParams.Rotation +
                                request->ProcessParams.UserRotation)))
    {
        return false;
    }

    // Do nothing (except rotation) if processing after load turned off
    if (GetProcessingFlag(request->ProcessParams.ProcFlags,
                          PFLAG_NoProcessingAfterLoad))
    {
        return true;
    }

    int nWidth = request->Image->OrigWidth();
    int nHeight = request->Image->OrigHeight();
    int nMaxDim = request->Image->MaxVirtualDimension();
    Helpers::EAutoZoomMode eAutoZoom = Helpers::EffectiveAutoZoomMode(
        request->ProcessParams.AutoZoomMode, request->Image->IsVectorImage());

    double dZoom = request->ProcessParams.Zoom;
    CSize newSize;
    if (dZoom < 0.0)
    {
        newSize = Helpers::GetImageRect(
            nWidth, nHeight, request->ProcessParams.TargetWidth,
            request->ProcessParams.TargetHeight, eAutoZoom, dZoom);
    }
    else
    {
        double dW =
            min((double)nMaxDim, max(1.0, (double)nWidth * dZoom + 0.5));
        double dH =
            min((double)nMaxDim, max(1.0, (double)nHeight * dZoom + 0.5));
        newSize = CSize((int)dW, (int)dH);
    }

    newSize.cx = max(1, min(nMaxDim, newSize.cx));
    newSize.cy = max(
        1,
        min(nMaxDim,
            newSize.cy));  // max size must not be bigger than this after zoom

    // clip to target rectangle
    CSize clippedSize(min(request->ProcessParams.TargetWidth, newSize.cx),
                      min(request->ProcessParams.TargetHeight, newSize.cy));

    LimitOffsets(request->ProcessParams.Offsets,
                 CSize(request->ProcessParams.TargetWidth,
                       request->ProcessParams.TargetHeight),
                 newSize);

    // this will process the image and cache the processed DIB in the CJPEGImage
    // instance
    CPoint offsetInImage = request->Image->ConvertOffset(
        newSize, clippedSize, request->ProcessParams.Offsets);
    return NULL !=
           request->Image->GetDIB(newSize, clippedSize, offsetInImage,
                                  request->ProcessParams.ImageProcParams,
                                  request->ProcessParams.ProcFlags);
}
