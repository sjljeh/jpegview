#include "stdafx.h"
#include "JPEGImage.h"
#include "BasicProcessing.h"
#include "XMMImage.h"
#include "Helpers.h"
#include "SettingsProvider.h"
#include "HistogramCorr.h"
#include "LocalDensityCorr.h"
#include "ParameterDB.h"
#include "EXIFReader.h"
#include "RawMetadata.h"
#include "SVGWrapper.h"
#include "MaxImageDef.h"
#include <turbojpeg.h>
#include <math.h>
#include <assert.h>

///////////////////////////////////////////////////////////////////////////////////
// Static helpers
///////////////////////////////////////////////////////////////////////////////////

static void RotateInplace(const CSize& imageSize,
                          double& dX,
                          double& dY,
                          double dAngle)
{
    dX -= (imageSize.cx - 1) * 0.5;
    dY -= (imageSize.cy - 1) * 0.5;
    double dXr = cos(dAngle) * dX - sin(dAngle) * dY;
    double dYr = sin(dAngle) * dX + cos(dAngle) * dY;
    dX = dXr;
    dY = dYr;
}

static bool SupportsSIMD(Helpers::CPUType cpuType)
{
    switch (cpuType)
    {
        case Helpers::CPU_MMX:
        case Helpers::CPU_SSE:
        case Helpers::CPU_AVX2:
            return true;
        default:
            return false;
    }
}

static CBasicProcessing::SIMDArchitecture ToSIMDArchitecture(
    Helpers::CPUType cpuType)
{
    switch (cpuType)
    {
        case Helpers::CPU_MMX:
            return CBasicProcessing::MMX;
        case Helpers::CPU_SSE:
            return CBasicProcessing::SSE;
        case Helpers::CPU_AVX2:
            return CBasicProcessing::AVX2;
        default:
            assert(false);
            return (CBasicProcessing::SIMDArchitecture)(-1);
    }
}

static bool IsMirroredEXIFOrientation(int nOrient)
{
    return nOrient == 2 || nOrient == 4 || nOrient == 5 || nOrient == 7;
}

static bool HasContrastOrGammaChanged(const CImageProcessingParams& a,
                                      const CImageProcessingParams& b)
{
    return fabs(a.Contrast - b.Contrast) > 1e-4 ||
           fabs(a.Gamma - b.Gamma) > 1e-4;
}

static bool HasColorCastChanged(const CImageProcessingParams& a,
                                const CImageProcessingParams& b)
{
    return fabs(a.CyanRed - b.CyanRed) > 1e-4 ||
           fabs(a.MagentaGreen - b.MagentaGreen) > 1e-4 ||
           fabs(a.YellowBlue - b.YellowBlue) > 1e-4;
}

static bool HasCorrectionFactorChanged(const CImageProcessingParams& a,
                                       const CImageProcessingParams& b)
{
    return fabs(a.ColorCorrectionFactor - b.ColorCorrectionFactor) > 1e-4 ||
           fabs(a.ContrastCorrectionFactor - b.ContrastCorrectionFactor) > 1e-4;
}

static bool HasLDCParamsChanged(const CImageProcessingParams& a,
                                const CImageProcessingParams& b)
{
    return fabs(a.LightenShadows - b.LightenShadows) > 1e-4 ||
           fabs(a.DarkenHighlights - b.DarkenHighlights) > 1e-4 ||
           fabs(a.LightenShadowSteepness - b.LightenShadowSteepness) > 1e-4;
}

static bool HasNoColorCastCorrection(const CImageProcessingParams& params)
{
    return fabs(params.CyanRed) < 1e-4 && fabs(params.MagentaGreen) < 1e-4 &&
           fabs(params.YellowBlue) < 1e-4;
}

static void* CopyDIBPixels(void* pSourceDIB, CSize dibSize)
{
    if (dibSize.cx <= 0 || dibSize.cy <= 0)
    {
        return NULL;
    }
    size_t nPixels = (size_t)dibSize.cx * (size_t)dibSize.cy;
    void* pCopy = new (std::nothrow) uint32[nPixels];
    if (pCopy != NULL)
    {
        memcpy(pCopy, pSourceDIB, nPixels * 4);
    }
    return pCopy;
}

///////////////////////////////////////////////////////////////////////////////////
// Public interface
///////////////////////////////////////////////////////////////////////////////////

CJPEGImage::CJPEGImage(int nWidth,
                       int nHeight,
                       void* pPixels,
                       void* pEXIFData,
                       int nChannels,
                       __int64 nJPEGHash,
                       EImageFormat eImageFormat,
                       bool bIsAnimation,
                       int nFrameIndex,
                       int nNumberOfFrames,
                       int nFrameTimeMs,
                       CLocalDensityCorr* pLDC,
                       bool bIsThumbnailImage,
                       CRawMetadata* pRawMetadata)
    : m_rotationParams{0}, m_fColorCorrectionFactorsNull{0}
{
    InitOriginalPixels(nWidth, nHeight, pPixels, nChannels);
    m_pOrigStraightBGRA = NULL;
    m_nBitsPerPixel = (nChannels == 1) ? 8 : (nChannels * 8);
    InitEXIFData(pEXIFData, eImageFormat);

    m_pRawMetadata = pRawMetadata;
    m_pSvgDoc = NULL;
    m_bLastDIBWasVector = false;

    m_nPixelHash = nJPEGHash;
    m_eImageFormat = eImageFormat;
    m_bIsAnimation = bIsAnimation;
    m_nFrameIndex = nFrameIndex;
    m_nNumberOfFrames = nNumberOfFrames;
    m_nFrameTimeMs = nFrameTimeMs;
    m_eJPEGChromoSampling = TJSAMP_420;
    m_nInputJPEGQuality = -1;
    m_nJFIFDensityUnits = 0;
    m_nJFIFXDensity = 1;
    m_nJFIFYDensity = 1;

    m_nOrigWidth = m_nInitOrigWidth = nWidth;
    m_nOrigHeight = m_nInitOrigHeight = nHeight;
    m_pDIBPixels = NULL;
    m_pDIBPixelsLUTProcessed = NULL;
    m_pLastDIB = NULL;
    m_pThumbnail = NULL;
    m_pHistogramThumbnail = NULL;
    m_pGrayImage = NULL;
    m_pSmoothGrayImage = NULL;

    m_pLUTAllChannels = NULL;
    m_pLUTRGB = NULL;
    m_pSaturationLUTs = NULL;
    m_eProcFlags = PFLAG_None;
    m_eProcFlagsInitial = PFLAG_None;
    m_nInitialRotation = 0;
    m_dInitialZoom = -1;
    m_initialOffsets = CPoint(0, 0);
    m_pDimRects = 0;
    m_nNumDimRects = 0;
    m_bEnableDimming = true;
    m_bShowGrid = false;
    m_bInParamDB = false;
    m_bHasZoomStoredInParamDB = false;
    m_bUnsharpMaskParamsValid = false;
    m_bIsThumbnailImage = bIsThumbnailImage;
    m_pCachedProcessedHistogram = NULL;

    m_bCropped = false;
    m_bIsDestructivelyProcessed = false;
    m_bIsProcessedNoParamDB = false;
    m_bRotationByEXIF = false;
    m_bFirstReprocessing = true;
    m_dLastOpTickCount = 0;
    m_dLoadTickCount = 0;
    m_dUnsharpMaskTickCount = 0;
    m_FullTargetSize = CSize(0, 0);
    m_ClippingSize = CSize(0, 0);
    m_TargetOffset = CPoint(0, 0);
    m_dRotationLQ = 0.0;
    m_bTrapezoidValid = false;

    ApplyEXIFOrientationMirroring();

    // Create the LDC object on the image
    m_pLDC = (pLDC == NULL) ? (new CLocalDensityCorr(*this, true)) : pLDC;
    m_bLDCOwned = pLDC == NULL;
    if (nJPEGHash == 0)
    {
        // Use the decompressed pixel hash in this case
        m_nPixelHash = m_pLDC->GetPixelHash();
    }
    m_fLightenShadowFactor = (1.0f - m_pLDC->GetHistogram()->IsNightShot()) *
                             (1.0f - m_pLDC->IsSunset());

    // Initialize to INI value, may be overriden later by parameter DB
    memcpy(m_fColorCorrectionFactors,
           CSettingsProvider::This().ColorCorrectionAmounts(),
           sizeof(m_fColorCorrectionFactors));
}

void CJPEGImage::InitOriginalPixels(int nWidth,
                                    int nHeight,
                                    void* pPixels,
                                    int nChannels)
{
    if (nChannels == 3 || nChannels == 4)
    {
        m_pOrigPixels = pPixels;
        m_nOriginalChannels = nChannels;
    }
    else if (nChannels == 1)
    {
        m_pOrigPixels =
            CBasicProcessing::Convert1To4Channels(nWidth, nHeight, pPixels);
        delete[] (uint8*)pPixels;
        m_nOriginalChannels = 4;
    }
    else
    {
        assert(false);
        m_pOrigPixels = NULL;
        m_nOriginalChannels = 0;
    }
}

void CJPEGImage::InitEXIFData(void* pEXIFData, EImageFormat eImageFormat)
{
    m_nEXIFSize = 0;
    m_pEXIFData = NULL;
    m_pEXIFReader = NULL;
    if (pEXIFData == NULL)
    {
        return;
    }
    unsigned char* pEXIF = (unsigned char*)pEXIFData;
    int nSegLen = pEXIF[2] * 256 + pEXIF[3];
    if (pEXIF[0] == 0xFF && pEXIF[1] == 0xE1 && nSegLen >= 6)
    {
        int nTotalSize = nSegLen + 2;
        char* pCopy = new (std::nothrow) char[nTotalSize];
        if (pCopy != NULL)
        {
            memcpy(pCopy, pEXIFData, nTotalSize);
            m_nEXIFSize = nTotalSize;
            m_pEXIFData = pCopy;
            m_pEXIFReader =
                new CEXIFReader(m_pEXIFData, m_nEXIFSize, eImageFormat);
        }
    }
}

bool CJPEGImage::IsEXIFOrientationConsistentWithThumbnail() const
{
    if (m_pEXIFReader->GetThumbnailWidth() > 0 &&
        m_pEXIFReader->GetThumbnailHeight() > 0)
    {
        bool bWHOrig = m_nInitOrigWidth > m_nInitOrigHeight;
        bool bWHThumb = m_pEXIFReader->GetThumbnailWidth() >
                        m_pEXIFReader->GetThumbnailHeight();
        if (bWHOrig != bWHThumb)
        {
            return false;
        }
    }
    return true;
}

void CJPEGImage::ApplyEXIFOrientationMirroring()
{
    // Apply EXIF Orientation mirroring (orientations 2, 4, 5, 7) on original
    // pixels without marking the image as destructively processed.
    if (m_bIsThumbnailImage || m_pOrigPixels == NULL || m_pEXIFReader == NULL ||
        !m_pEXIFReader->ImageOrientationPresent() ||
        !CSettingsProvider::This().AutoRotateEXIF())
    {
        return;
    }
    if (!IsEXIFOrientationConsistentWithThumbnail())
    {
        return;
    }
    int nOrient = m_pEXIFReader->GetImageOrientation();
    if (!IsMirroredEXIFOrientation(nOrient) || !ConvertSrcTo4Channels())
    {
        return;
    }
    bool bHorizontally = (nOrient != 4);
    void* pMirrored = CBasicProcessing::Mirror32bpp(
        m_nOrigWidth, m_nOrigHeight, m_pOrigPixels, bHorizontally);
    if (pMirrored != NULL)
    {
        delete[] (uint8*)m_pOrigPixels;
        m_pOrigPixels = pMirrored;
        if (m_pOrigStraightBGRA != NULL)
        {
            void* pMirroredAlpha = CBasicProcessing::Mirror32bpp(
                m_nOrigWidth, m_nOrigHeight, m_pOrigStraightBGRA,
                bHorizontally);
            if (pMirroredAlpha != NULL)
            {
                delete[] m_pOrigStraightBGRA;
                m_pOrigStraightBGRA = (uint8*)pMirroredAlpha;
            }
            else
            {
                delete[] m_pOrigStraightBGRA;
                m_pOrigStraightBGRA = NULL;
            }
        }
    }
}

CJPEGImage::~CJPEGImage(void)
{
    delete[] (uint8*)m_pOrigPixels;
    m_pOrigPixels = NULL;
    delete[] m_pOrigStraightBGRA;
    m_pOrigStraightBGRA = NULL;
    delete[] (uint8*)m_pDIBPixels;
    m_pDIBPixels = NULL;
    delete[] (uint8*)m_pDIBPixelsLUTProcessed;
    m_pDIBPixelsLUTProcessed = NULL;
    delete[] m_pGrayImage;
    m_pGrayImage = NULL;
    delete[] m_pSmoothGrayImage;
    m_pSmoothGrayImage = NULL;
    delete[] m_pLUTAllChannels;
    m_pLUTAllChannels = NULL;
    delete[] m_pLUTRGB;
    m_pLUTRGB = NULL;
    delete[] m_pSaturationLUTs;
    m_pSaturationLUTs = NULL;
    if (m_bLDCOwned)
    {
        delete m_pLDC;
    }
    m_pLDC = NULL;
    m_pLastDIB = NULL;
    delete[] (char*)m_pEXIFData;
    m_pEXIFData = NULL;
    delete m_pEXIFReader;
    m_pEXIFReader = NULL;
    delete[] m_pDimRects;
    m_pDimRects = NULL;
    delete m_pThumbnail;
    m_pThumbnail = NULL;
    delete m_pHistogramThumbnail;
    m_pHistogramThumbnail = NULL;
    delete m_pCachedProcessedHistogram;
    m_pCachedProcessedHistogram = NULL;
    delete m_pRawMetadata;
    m_pRawMetadata = NULL;
    delete m_pSvgDoc;
    m_pSvgDoc = NULL;
}

void CJPEGImage::SetSvgDocument(CSvgDocument* pSvgDoc)
{
    if (m_pSvgDoc != pSvgDoc)
    {
        delete m_pSvgDoc;
        m_pSvgDoc = pSvgDoc;
        m_bLastDIBWasVector = false;
    }
}

void CJPEGImage::SetOrigStraightBGRA(uint8* pStraightBGRA)
{
    if (m_pOrigStraightBGRA != pStraightBGRA)
    {
        delete[] m_pOrigStraightBGRA;
        m_pOrigStraightBGRA = pStraightBGRA;
    }
}

uint8* CJPEGImage::ExtractStraightAlphaAndBlend(void* pPixelData,
                                                int nWidth,
                                                int nHeight,
                                                COLORREF bgColor)
{
    if (pPixelData == NULL || nWidth <= 0 || nHeight <= 0)
    {
        return NULL;
    }
    size_t nTotalPixels = (size_t)nWidth * (size_t)nHeight;
    if (nTotalPixels > SIZE_MAX / 4u)
    {
        return NULL;
    }
    uint8* pBytes = (uint8*)pPixelData;
    bool bHasTransparency = false;
    for (size_t i = 0; i < nTotalPixels; ++i)
    {
        if (pBytes[i * 4u + 3u] < 255u)
        {
            bHasTransparency = true;
            break;
        }
    }
    if (!bHasTransparency)
    {
        return NULL;
    }
    uint8* pStraightCopy = new (std::nothrow) uint8[nTotalPixels * 4u];
    if (pStraightCopy != NULL)
    {
        memcpy(pStraightCopy, pBytes, nTotalPixels * 4u);
    }
    for (size_t i = 0; i < nTotalPixels; ++i)
    {
        uint32 px = 0;
        memcpy(&px, pBytes + i * 4u, sizeof(uint32));
        px = Helpers::AlphaBlendBackground(px, bgColor) | 0xFF000000u;
        memcpy(pBytes + i * 4u, &px, sizeof(uint32));
    }
    return pStraightCopy;
}

uint8* CJPEGImage::ResizeStraightBGRA(const uint8* pSrc,
                                      CSize srcSize,
                                      CSize dstSize)
{
    if (pSrc == NULL || srcSize.cx <= 0 || srcSize.cy <= 0 || dstSize.cx <= 0 ||
        dstSize.cy <= 0)
    {
        return NULL;
    }
    size_t dstPixels = (size_t)dstSize.cx * (size_t)dstSize.cy;
    if (dstPixels > SIZE_MAX / 4u)
    {
        return NULL;
    }
    uint8* pDst = new (std::nothrow) uint8[dstPixels * 4u];
    if (pDst == NULL)
    {
        return NULL;
    }
    if (srcSize == dstSize)
    {
        memcpy(pDst, pSrc, dstPixels * 4u);
        return pDst;
    }

    const double scaleX = (double)srcSize.cx / (double)dstSize.cx;
    const double scaleY = (double)srcSize.cy / (double)dstSize.cy;
    const bool bDownscale = (scaleX > 1.0 || scaleY > 1.0);

    for (int y = 0; y < dstSize.cy; ++y)
    {
        uint8* pDstRow = pDst + (size_t)y * (size_t)dstSize.cx * 4u;
        if (bDownscale)
        {
            double y0 = (double)y * scaleY;
            double y1 = (double)(y + 1) * scaleY;
            int iy0 = max(0, (int)floor(y0));
            int iy1 = min(srcSize.cy - 1, (int)ceil(y1) - 1);
            if (iy1 < iy0)
            {
                iy1 = iy0;
            }
            for (int x = 0; x < dstSize.cx; ++x)
            {
                double x0 = (double)x * scaleX;
                double x1 = (double)(x + 1) * scaleX;
                int ix0 = max(0, (int)floor(x0));
                int ix1 = min(srcSize.cx - 1, (int)ceil(x1) - 1);
                if (ix1 < ix0)
                {
                    ix1 = ix0;
                }
                double sumB = 0.0, sumG = 0.0, sumR = 0.0, sumA = 0.0;
                double sumW = 0.0;
                for (int sy = iy0; sy <= iy1; ++sy)
                {
                    double wy = min(y1, (double)(sy + 1)) - max(y0, (double)sy);
                    if (wy <= 0.0)
                    {
                        wy = 1.0;
                    }
                    const uint8* pSrcRow =
                        pSrc + (size_t)sy * (size_t)srcSize.cx * 4u;
                    for (int sx = ix0; sx <= ix1; ++sx)
                    {
                        double wx =
                            min(x1, (double)(sx + 1)) - max(x0, (double)sx);
                        if (wx <= 0.0)
                        {
                            wx = 1.0;
                        }
                        double w = wx * wy;
                        const uint8* px = pSrcRow + (size_t)sx * 4u;
                        double a = (double)px[3] / 255.0;
                        sumB += (double)px[0] * a * w;
                        sumG += (double)px[1] * a * w;
                        sumR += (double)px[2] * a * w;
                        sumA += a * w;
                        sumW += w;
                    }
                }
                uint8* dstPx = pDstRow + (size_t)x * 4u;
                double outA = (sumW > 0.0) ? (sumA / sumW) : 0.0;
                int aByte = (int)(outA * 255.0 + 0.5);
                if (aByte <= 0)
                {
                    dstPx[0] = dstPx[1] = dstPx[2] = dstPx[3] = 0;
                }
                else
                {
                    if (aByte > 255)
                    {
                        aByte = 255;
                    }
                    double invA = (sumA > 1e-9) ? (1.0 / sumA) : 0.0;
                    int bVal = (int)(sumB * invA + 0.5);
                    int gVal = (int)(sumG * invA + 0.5);
                    int rVal = (int)(sumR * invA + 0.5);
                    dstPx[0] = (uint8)max(0, min(255, bVal));
                    dstPx[1] = (uint8)max(0, min(255, gVal));
                    dstPx[2] = (uint8)max(0, min(255, rVal));
                    dstPx[3] = (uint8)aByte;
                }
            }
        }
        else
        {
            double fy = ((double)y + 0.5) * scaleY - 0.5;
            int iy0 = (int)floor(fy);
            double dy = fy - (double)iy0;
            int iy1 = iy0 + 1;
            iy0 = max(0, min(srcSize.cy - 1, iy0));
            iy1 = max(0, min(srcSize.cy - 1, iy1));
            const uint8* pRow0 = pSrc + (size_t)iy0 * (size_t)srcSize.cx * 4u;
            const uint8* pRow1 = pSrc + (size_t)iy1 * (size_t)srcSize.cx * 4u;
            for (int x = 0; x < dstSize.cx; ++x)
            {
                double fx = ((double)x + 0.5) * scaleX - 0.5;
                int ix0 = (int)floor(fx);
                double dx = fx - (double)ix0;
                int ix1 = ix0 + 1;
                ix0 = max(0, min(srcSize.cx - 1, ix0));
                ix1 = max(0, min(srcSize.cx - 1, ix1));

                const uint8* p00 = pRow0 + (size_t)ix0 * 4u;
                const uint8* p10 = pRow0 + (size_t)ix1 * 4u;
                const uint8* p01 = pRow1 + (size_t)ix0 * 4u;
                const uint8* p11 = pRow1 + (size_t)ix1 * 4u;

                double w00 = (1.0 - dx) * (1.0 - dy);
                double w10 = dx * (1.0 - dy);
                double w01 = (1.0 - dx) * dy;
                double w11 = dx * dy;

                double a00 = (double)p00[3] / 255.0;
                double a10 = (double)p10[3] / 255.0;
                double a01 = (double)p01[3] / 255.0;
                double a11 = (double)p11[3] / 255.0;

                double outA = w00 * a00 + w10 * a10 + w01 * a01 + w11 * a11;
                uint8* dstPx = pDstRow + (size_t)x * 4u;
                int aByte = (int)(outA * 255.0 + 0.5);
                if (aByte <= 0)
                {
                    dstPx[0] = dstPx[1] = dstPx[2] = dstPx[3] = 0;
                }
                else
                {
                    if (aByte > 255)
                    {
                        aByte = 255;
                    }
                    double invA = (outA > 1e-9) ? (1.0 / outA) : 0.0;
                    double b = (w00 * a00 * p00[0] + w10 * a10 * p10[0] +
                                w01 * a01 * p01[0] + w11 * a11 * p11[0]) *
                               invA;
                    double g = (w00 * a00 * p00[1] + w10 * a10 * p10[1] +
                                w01 * a01 * p01[1] + w11 * a11 * p11[1]) *
                               invA;
                    double r = (w00 * a00 * p00[2] + w10 * a10 * p10[2] +
                                w01 * a01 * p01[2] + w11 * a11 * p11[2]) *
                               invA;
                    dstPx[0] = (uint8)max(0, min(255, (int)(b + 0.5)));
                    dstPx[1] = (uint8)max(0, min(255, (int)(g + 0.5)));
                    dstPx[2] = (uint8)max(0, min(255, (int)(r + 0.5)));
                    dstPx[3] = (uint8)aByte;
                }
            }
        }
    }
    return pDst;
}

void CJPEGImage::CompositeStraightBGRA(const uint8* pSrcBGRA,
                                       int nWidth,
                                       int nHeight,
                                       COLORREF bgColor,
                                       void* pDstDIB32)
{
    if (pSrcBGRA == NULL || pDstDIB32 == NULL || nWidth <= 0 || nHeight <= 0)
    {
        return;
    }
    uint8* pDst = (uint8*)pDstDIB32;
    size_t nTotalPixels = (size_t)nWidth * (size_t)nHeight;
    for (size_t i = 0; i < nTotalPixels; ++i)
    {
        uint32 px = 0;
        memcpy(&px, pSrcBGRA + i * 4u, sizeof(uint32));
        px = Helpers::AlphaBlendBackground(px, bgColor) | 0xFF000000u;
        memcpy(pDst + i * 4u, &px, sizeof(uint32));
    }
}

int CJPEGImage::MaxVirtualDimension() const
{
    return (m_pSvgDoc != NULL) ? Helpers::MAX_VECTOR_VIRTUAL_DIMENSION
                               : Helpers::MAX_IMAGE_DIMENSION;
}

bool CJPEGImage::CanUseLosslessJPEGTransformations()
{
    int nSampling = (int)m_eJPEGChromoSampling;
    if (m_eImageFormat != IF_JPEG || nSampling < 0 || nSampling >= TJ_NUMSAMP)
    {
        return false;
    }
    int nBlockWidth = tjMCUWidth[nSampling];
    int nBlockHeight = tjMCUHeight[nSampling];
    if (nBlockWidth <= 0 || nBlockHeight <= 0)
    {
        return false;
    }
    return (m_nOrigWidth % nBlockWidth) == 0 &&
           (m_nOrigHeight % nBlockHeight) == 0;
}

void CJPEGImage::TrimRectToMCUBlockSize(CRect& rect)
{
    int nSampling = (int)m_eJPEGChromoSampling;
    if (nSampling < 0 || nSampling >= TJ_NUMSAMP)
    {
        return;
    }
    int nBlockWidth = tjMCUWidth[nSampling];
    int nBlockHeight = tjMCUHeight[nSampling];
    if (nBlockWidth <= 0 || nBlockHeight <= 0)
    {
        return;
    }
    rect.left = rect.left & ~(nBlockWidth - 1);
    rect.right = (rect.right + (nBlockWidth - 1)) & ~(nBlockWidth - 1);
    if (rect.right > m_nOrigWidth)
    {
        rect.right -= nBlockWidth;
    }

    rect.top = rect.top & ~(nBlockHeight - 1);
    rect.bottom = (rect.bottom + (nBlockHeight - 1)) & ~(nBlockHeight - 1);
    if (rect.bottom > m_nOrigHeight)
    {
        rect.bottom -= nBlockHeight;
    }
}

void* CJPEGImage::GetThumbnailDIB(CSize size,
                                  const CImageProcessingParams& imageProcParams,
                                  EProcessingFlags eProcFlags)
{
    return GetThumbnailDIB(size, size, CPoint(0, 0), imageProcParams,
                           eProcFlags);
}

void* CJPEGImage::GetThumbnailDIB(CSize fullTargetSize,
                                  CSize clippingSize,
                                  CPoint targetOffset,
                                  const CImageProcessingParams& imageProcParams,
                                  EProcessingFlags eProcFlags)
{
    assert(!m_bIsThumbnailImage);
    if (m_pThumbnail == NULL)
    {
        m_pThumbnail = CreateThumbnailImage();
    }
    return m_pThumbnail->GetDIB(fullTargetSize, clippingSize, targetOffset,
                                imageProcParams, eProcFlags);
}

void* CJPEGImage::GetThumbnailDIBRotated(
    CSize size,
    const CImageProcessingParams& imageProcParams,
    EProcessingFlags eProcFlags,
    double dRotation)
{
    assert(!m_bIsThumbnailImage);
    if (m_pThumbnail == NULL)
    {
        m_pThumbnail = CreateThumbnailImage();
    }
    return m_pThumbnail->GetDIBRotated(size, size, CPoint(0, 0),
                                       imageProcParams, eProcFlags, dRotation,
                                       false);
}

void* CJPEGImage::GetThumbnailDIBTrapezoid(
    CSize size,
    const CImageProcessingParams& imageProcParams,
    EProcessingFlags eProcFlags,
    const CTrapezoid& trapezoid)
{
    assert(!m_bIsThumbnailImage);
    if (m_pThumbnail == NULL)
    {
        m_pThumbnail = CreateThumbnailImage();
    }
    return m_pThumbnail->GetDIBTrapezoid(size, size, CPoint(0, 0),
                                         imageProcParams, eProcFlags,
                                         &trapezoid, false);
}

void* CJPEGImage::GetDIBUnsharpMasked(
    CSize clippingSize,
    CPoint targetOffset,
    const CImageProcessingParams& imageProcParams,
    EProcessingFlags eProcFlags,
    const CUnsharpMaskParams& unsharpMaskParams)
{
    assert(!m_bIsThumbnailImage);
    bool bUseUnsharpMask =
        unsharpMaskParams.Amount > 0 && unsharpMaskParams.Radius > 0;
    bool bParametersChanged;
    return GetDIBInternal(CSize(m_nOrigWidth, m_nOrigHeight), clippingSize,
                          targetOffset, imageProcParams, eProcFlags,
                          bUseUnsharpMask ? &unsharpMaskParams : NULL, NULL,
                          0.0, false, bParametersChanged);
}

const CHistogram* CJPEGImage::GetOriginalHistogram()
{
    assert(!m_bIsThumbnailImage);
    if (m_pLDC == NULL)
    {
        m_pLDC = new CLocalDensityCorr(*this, true);
    }
    return m_pLDC->GetHistogram();
}

const CHistogram* CJPEGImage::GetProcessedHistogram()
{
    assert(!m_bIsThumbnailImage);
    if (m_pHistogramThumbnail == NULL)
    {
        m_pHistogramThumbnail = CreateThumbnailImage();
    }
    return (m_imageProcParams.Contrast == -1)
               ? NULL
               : m_pHistogramThumbnail->GetHistogramOfProcessedDIB(
                     CImageProcessingParams(
                         m_imageProcParams.Contrast, m_imageProcParams.Gamma,
                         m_imageProcParams.Saturation, 0.0,
                         m_imageProcParams.ColorCorrectionFactor,
                         m_imageProcParams.ContrastCorrectionFactor,
                         m_imageProcParams.LightenShadows,
                         m_imageProcParams.DarkenHighlights,
                         m_imageProcParams.LightenShadowSteepness,
                         m_imageProcParams.CyanRed,
                         m_imageProcParams.MagentaGreen,
                         m_imageProcParams.YellowBlue),
                     SetProcessingFlag(m_eProcFlags,
                                       PFLAG_HighQualityResampling, false));
}

const CHistogram* CJPEGImage::GetHistogramOfProcessedDIB(
    const CImageProcessingParams& imageProcParams,
    EProcessingFlags eProcFlags)
{
    assert(m_bIsThumbnailImage);
    CSize origSize(m_nOrigWidth, m_nOrigHeight);
    bool bParametersChanged;
    void* pDIBPixels =
        GetDIBInternal(origSize, origSize, CPoint(0, 0), imageProcParams,
                       eProcFlags, NULL, NULL, 0.0, false, bParametersChanged);
    if (bParametersChanged || m_pCachedProcessedHistogram == NULL)
    {
        delete m_pCachedProcessedHistogram;
        m_pCachedProcessedHistogram = NULL;
        if (pDIBPixels == NULL)
        {
            return NULL;
        }
        m_pCachedProcessedHistogram = new CHistogram(pDIBPixels, origSize);
    }
    return m_pCachedProcessedHistogram;
}

void CJPEGImage::FreeUnsharpMaskResources()
{
    delete[] m_pGrayImage;
    m_pGrayImage = NULL;
    delete[] m_pSmoothGrayImage;
    m_pSmoothGrayImage = NULL;
}

bool CJPEGImage::ApplyUnsharpMaskToOriginalPixels(
    const CUnsharpMaskParams& unsharpMaskParams)
{
    if (unsharpMaskParams.Amount <= 0 || unsharpMaskParams.Radius <= 0)
    {
        return true;
    }
    if (m_pOrigPixels == NULL || m_nOrigWidth <= 0 || m_nOrigHeight <= 0)
    {
        return false;
    }

    InvalidateAllCachedPixelData();

    double dStartTime = Helpers::GetExactTickCount();

    bool bSuccess = false;
    int16* pGray = CBasicProcessing::Create1Channel16bppGrayscaleImage(
        m_nOrigWidth, m_nOrigHeight, m_pOrigPixels, m_nOriginalChannels);
    if (pGray != NULL)
    {
        int16* pSmoothed = CBasicProcessing::GaussFilter16bpp1Channel(
            CSize(m_nOrigWidth, m_nOrigHeight), CPoint(0, 0),
            CSize(m_nOrigWidth, m_nOrigHeight), unsharpMaskParams.Radius,
            pGray);
        if (pSmoothed != NULL)
        {
            bSuccess =
                NULL != CBasicProcessing::UnsharpMask(
                            CSize(m_nOrigWidth, m_nOrigHeight), CPoint(0, 0),
                            CSize(m_nOrigWidth, m_nOrigHeight),
                            unsharpMaskParams.Amount,
                            unsharpMaskParams.Threshold, pGray, pSmoothed,
                            m_pOrigPixels, m_pOrigPixels, m_nOriginalChannels);
        }
        delete[] pSmoothed;
    }
    delete[] pGray;

    m_dUnsharpMaskTickCount = Helpers::GetExactTickCount() - dStartTime;

    if (bSuccess)
    {
        if (m_pOrigStraightBGRA != NULL)
        {
            size_t nPixels = (size_t)m_nOrigWidth * (size_t)m_nOrigHeight;
            uint8* pSavedAlpha = new (std::nothrow) uint8[nPixels];
            if (pSavedAlpha != NULL)
            {
                for (size_t i = 0; i < nPixels; ++i)
                {
                    pSavedAlpha[i] = m_pOrigStraightBGRA[i * 4u + 3u];
                }
                int16* pGrayA =
                    CBasicProcessing::Create1Channel16bppGrayscaleImage(
                        m_nOrigWidth, m_nOrigHeight, m_pOrigStraightBGRA, 4);
                if (pGrayA != NULL)
                {
                    int16* pSmoothA =
                        CBasicProcessing::GaussFilter16bpp1Channel(
                            CSize(m_nOrigWidth, m_nOrigHeight), CPoint(0, 0),
                            CSize(m_nOrigWidth, m_nOrigHeight),
                            unsharpMaskParams.Radius, pGrayA);
                    if (pSmoothA != NULL)
                    {
                        CBasicProcessing::UnsharpMask(
                            CSize(m_nOrigWidth, m_nOrigHeight), CPoint(0, 0),
                            CSize(m_nOrigWidth, m_nOrigHeight),
                            unsharpMaskParams.Amount,
                            unsharpMaskParams.Threshold, pGrayA, pSmoothA,
                            m_pOrigStraightBGRA, m_pOrigStraightBGRA, 4);
                        delete[] pSmoothA;
                    }
                    delete[] pGrayA;
                }
                for (size_t i = 0; i < nPixels; ++i)
                {
                    m_pOrigStraightBGRA[i * 4u + 3u] = pSavedAlpha[i];
                }
                delete[] pSavedAlpha;
            }
        }
        delete m_pSvgDoc;
        m_pSvgDoc = NULL;
        MarkAsDestructivelyProcessed();
        m_bIsProcessedNoParamDB = true;
    }

    return bSuccess;
}

bool CJPEGImage::RotateOriginalPixels(double dRotation,
                                      bool bAutoCrop,
                                      bool bKeepAspectRatio)
{
    InvalidateAllCachedPixelData();

    CPoint offset;
    CSize newSize =
        GetSizeAfterFreeRotation(CSize(m_nOrigWidth, m_nOrigHeight), dRotation,
                                 bAutoCrop, bKeepAspectRatio, offset);
    void* pRotatedPixels = CBasicProcessing::RotateHQ(
        offset, newSize, dRotation, CSize(m_nOrigWidth, m_nOrigHeight),
        m_pOrigPixels, m_nOriginalChannels,
        CSettingsProvider::This().ColorBackground());
    if (pRotatedPixels == NULL)
    {
        return false;
    }
    delete[] (uint8*)m_pOrigPixels;

    m_nOrigWidth = newSize.cx;
    m_nOrigHeight = newSize.cy;
    m_nOriginalChannels = 4;
    m_pOrigPixels = pRotatedPixels;
    delete[] m_pOrigStraightBGRA;
    m_pOrigStraightBGRA = NULL;
    delete m_pSvgDoc;
    m_pSvgDoc = NULL;
    MarkAsDestructivelyProcessed();

    m_rotationParams.FreeRotation =
        fmod(360 * dRotation / (2 * 3.141592653), 360);
    m_rotationParams.Flags =
        SetRotationFlag(m_rotationParams.Flags, RFLAG_AutoCrop, bAutoCrop);
    m_rotationParams.Flags = SetRotationFlag(
        m_rotationParams.Flags, RFLAG_KeepAspectRatio, bKeepAspectRatio);

    return true;
}

bool CJPEGImage::TrapezoidOriginalPixels(const CTrapezoid& trapezoid,
                                         bool bAutoCrop,
                                         bool bKeepAspectRatio)
{
    InvalidateAllCachedPixelData();

    int nXStart, nXEnd;
    int nYStart = trapezoid.y1, nYEnd = trapezoid.y2;

    if (bAutoCrop)
    {
        if (bKeepAspectRatio)
        {
            CRect rect = Helpers::CalculateMaxIncludedRectKeepAR(
                trapezoid, (double)m_nOrigWidth / m_nOrigHeight);
            nXStart = rect.left;
            nXEnd = rect.right;
            nYStart = rect.top;
            nYEnd = rect.bottom;
        }
        else
        {
            // Calculate the maximum included rectangle
            nXStart = max(trapezoid.x1s, trapezoid.x2s);
            nXEnd = min(trapezoid.x1e, trapezoid.x2e);
        }
    }
    else
    {
        nXStart = min(trapezoid.x1s, trapezoid.x2s);
        nXEnd = max(trapezoid.x1e, trapezoid.x2e);
    }

    if (nXStart >= nXEnd || nYStart >= nYEnd || trapezoid.Height() <= 0)
    {
        return false;
    }

    CSize newSize(nXEnd - nXStart + 1, nYEnd - nYStart + 1);
    void* pTransformedPixels = CBasicProcessing::TrapezoidHQ(
        CPoint(nXStart, nYStart), newSize, trapezoid,
        CSize(m_nOrigWidth, m_nOrigHeight), m_pOrigPixels, m_nOriginalChannels,
        CSettingsProvider::This().ColorBackground());
    if (pTransformedPixels == NULL)
    {
        return false;
    }
    delete[] (uint8*)m_pOrigPixels;

    m_nOrigWidth = newSize.cx;
    m_nOrigHeight = newSize.cy;
    m_nOriginalChannels = 4;
    m_pOrigPixels = pTransformedPixels;
    delete[] m_pOrigStraightBGRA;
    m_pOrigStraightBGRA = NULL;
    delete m_pSvgDoc;
    m_pSvgDoc = NULL;
    MarkAsDestructivelyProcessed();
    m_bIsProcessedNoParamDB = true;

    return true;
}

bool CJPEGImage::ResizeOriginalPixels(EResizeFilter filter, CSize newSize)
{
    int newWidth = newSize.cx, newHeight = newSize.cy;
    if (newWidth <= 0 || newHeight <= 0)
    {
        return false;
    }
    if (((long long)newWidth) * newHeight > MAX_IMAGE_PIXELS)
    {
        return false;
    }
    if ((unsigned int)newWidth > MAX_IMAGE_DIMENSION ||
        (unsigned int)newHeight > MAX_IMAGE_DIMENSION)
    {
        return false;
    }
    if (m_pOrigPixels == NULL || m_nOrigWidth <= 0 || m_nOrigHeight <= 0)
    {
        return false;
    }
    if (newWidth == m_nOrigWidth && newHeight == m_nOrigHeight)
    {
        return true;
    }

    InvalidateAllCachedPixelData();

    if (m_pSvgDoc != NULL)
    {
        void* pVectorPixels = m_pSvgDoc->RenderScaled(newSize);
        if (pVectorPixels != NULL)
        {
            void* pVectorAlpha = m_pSvgDoc->RenderScaledWithAlpha(newSize);
            m_pSvgDoc->ApplyResize(newSize);
            delete[] (uint8*)m_pOrigPixels;
            m_nOrigWidth = newSize.cx;
            m_nOrigHeight = newSize.cy;
            m_nOriginalChannels = 4;
            m_pOrigPixels = pVectorPixels;
            delete[] m_pOrigStraightBGRA;
            m_pOrigStraightBGRA = NULL;
            if (pVectorAlpha != NULL)
            {
                bool bHasTrans = false;
                size_t nPx = (size_t)newSize.cx * (size_t)newSize.cy;
                uint8* pAlphaBytes = (uint8*)pVectorAlpha;
                for (size_t i = 0; i < nPx; ++i)
                {
                    if (pAlphaBytes[i * 4u + 3u] < 255u)
                    {
                        bHasTrans = true;
                        break;
                    }
                }
                if (bHasTrans)
                {
                    m_pOrigStraightBGRA = pAlphaBytes;
                }
                else
                {
                    delete[] pAlphaBytes;
                }
            }
            MarkAsDestructivelyProcessed();
            m_bIsProcessedNoParamDB = true;
            return true;
        }
    }

    void* pResizedPixels = m_pOrigPixels;
    int currentWidth = m_nOrigWidth;
    int currentHeight = m_nOrigHeight;
    int channels = m_nOriginalChannels;
    double totalFactorX = (double)currentWidth / newWidth;
    double totalFactorY = (double)currentHeight / newHeight;
    double maxDownFactor = max(totalFactorX, totalFactorY);
    int steps = (filter != Resize_PointFilter && maxDownFactor > 5.0)
                    ? (int)ceil(log(maxDownFactor) / log(5.0))
                    : 1;
    double factorX = (steps > 1) ? pow(totalFactorX, 1.0 / steps) : 1.0;
    double factorY = (steps > 1) ? pow(totalFactorY, 1.0 / steps) : 1.0;
    for (int i = 0; i < steps; i++)
    {
        EResizeFilter usedFilter;
        int oldWidth = currentWidth, oldHeight = currentHeight;
        if (i != steps - 1 && filter != Resize_PointFilter)
        {
            int nextWidth = max(1, (int)(currentWidth / factorX + 0.5));
            int nextHeight = max(1, (int)(currentHeight / factorY + 0.5));
            currentWidth = (totalFactorX >= 1.0)
                               ? max(newWidth, min(oldWidth, nextWidth))
                               : min(newWidth, max(oldWidth, nextWidth));
            currentHeight = (totalFactorY >= 1.0)
                                ? max(newHeight, min(oldHeight, nextHeight))
                                : min(newHeight, max(oldHeight, nextHeight));
            usedFilter = (filter == Resize_SharpenMedium) ? Resize_SharpenLow
                                                          : Resize_NoAliasing;
        }
        else
        {
            currentWidth = newWidth;
            currentHeight = newHeight;
            usedFilter = filter;
        }
        void* pOldPixels = pResizedPixels;
        pResizedPixels = InternalResize(pOldPixels, channels, usedFilter,
                                        CSize(currentWidth, currentHeight),
                                        CSize(oldWidth, oldHeight));
        if (pResizedPixels == NULL)
        {
            if (pOldPixels != m_pOrigPixels)
            {
                delete[] (uint8*)pOldPixels;
            }
            return false;
        }
        if (pOldPixels != m_pOrigPixels)
        {
            delete[] (uint8*)pOldPixels;
        }
        channels = 4;
    }

    int oldOrigWidth = m_nOrigWidth;
    int oldOrigHeight = m_nOrigHeight;
    delete[] (uint8*)m_pOrigPixels;
    m_nOrigWidth = newWidth;
    m_nOrigHeight = newHeight;
    m_nOriginalChannels = 4;
    m_pOrigPixels = pResizedPixels;
    if (m_pOrigStraightBGRA != NULL)
    {
        uint8* pResizedAlpha = ResizeStraightBGRA(
            m_pOrigStraightBGRA, CSize(oldOrigWidth, oldOrigHeight), newSize);
        delete[] m_pOrigStraightBGRA;
        m_pOrigStraightBGRA = pResizedAlpha;
    }
    if (m_pSvgDoc != NULL)
    {
        m_pSvgDoc->ApplyResize(newSize);
    }
    MarkAsDestructivelyProcessed();
    m_bIsProcessedNoParamDB = true;

    return true;
}

void CJPEGImage::ResampleWithPan(void*& pDIBPixels,
                                 void*& pDIBPixelsLUTProcessed,
                                 CSize fullTargetSize,
                                 CSize clippingSize,
                                 CPoint targetOffset,
                                 CRect oldClippingRect,
                                 EProcessingFlags eProcFlags,
                                 const CImageProcessingParams& imageProcParams,
                                 double dRotation,
                                 EResizeType eResizeType)
{
    CPoint oldOffset = oldClippingRect.TopLeft();
    CSize oldSize = oldClippingRect.Size();
    CRect newClippingRect = CRect(targetOffset, clippingSize);
    CRect sourceRect;
    if (!sourceRect.IntersectRect(oldClippingRect, newClippingRect))
    {
        delete[] (uint8*)pDIBPixels;
        pDIBPixels = NULL;
        delete[] (uint8*)pDIBPixelsLUTProcessed;
        pDIBPixelsLUTProcessed = NULL;
        return;
    }

    // there is an intersection, reuse the non LUT processed DIB
    sourceRect.OffsetRect(-oldOffset.x, -oldOffset.y);
    CRect targetRect = CRect(CPoint(max(0, oldOffset.x - newClippingRect.left),
                                    max(0, oldOffset.y - newClippingRect.top)),
                             CSize(sourceRect.Width(), sourceRect.Height()));

    bool bCanUseLUTProcDIB =
        ApplyCorrectionLUTandLDC(imageProcParams, eProcFlags,
                                 pDIBPixelsLUTProcessed, fullTargetSize,
                                 targetOffset, pDIBPixels, clippingSize, false,
                                 true, false) != NULL &&
        (m_pDimRects == NULL || !m_bEnableDimming);

    // the LUT processed pixels cannot be used and the original pixels are not
    // available - full recreation of DIBs is needed
    if (!bCanUseLUTProcDIB && pDIBPixels == NULL)
    {
        delete[] (uint8*)pDIBPixelsLUTProcessed;
        pDIBPixelsLUTProcessed = NULL;
        return;
    }

    // Copy the reusable part of either the processed or original DIB pixels
    void* pReusableSource =
        bCanUseLUTProcDIB ? pDIBPixelsLUTProcessed : pDIBPixels;
    if (bCanUseLUTProcDIB)
    {
        // get rid of original DIB early to reduce peak memory; recreated
        // automatically when needed
        delete[] (uint8*)pDIBPixels;
        pDIBPixels = NULL;
    }
    void* pTargetDIB = CBasicProcessing::CopyRect32bpp(
        NULL, pReusableSource, clippingSize, targetRect, oldSize, sourceRect);
    delete[] (uint8*)pDIBPixels;
    pDIBPixels = NULL;
    delete[] (uint8*)pDIBPixelsLUTProcessed;
    pDIBPixelsLUTProcessed = NULL;
    if (pTargetDIB == NULL)
    {
        return;
    }

    struct PanStrip
    {
        CPoint Pos;
        CSize Size;
    };
    const PanStrip strips[4] = {
        {CPoint(0, 0), CSize(clippingSize.cx, targetRect.top)},
        {CPoint(0, targetRect.bottom),
         CSize(clippingSize.cx, clippingSize.cy - targetRect.bottom)},
        {CPoint(0, 0), CSize(targetRect.left, clippingSize.cy)},
        {CPoint(targetRect.right, 0),
         CSize(clippingSize.cx - targetRect.right, clippingSize.cy)}};

    for (int i = 0; i < 4; i++)
    {
        if (strips[i].Size.cx > 0 && strips[i].Size.cy > 0)
        {
            if (!ResamplePanStrip(pTargetDIB, bCanUseLUTProcDIB, fullTargetSize,
                                  clippingSize, targetOffset, strips[i].Pos,
                                  strips[i].Size, eProcFlags, imageProcParams,
                                  dRotation, eResizeType))
            {
                delete[] (uint8*)pTargetDIB;
                return;
            }
        }
    }

    if (bCanUseLUTProcDIB)
    {
        pDIBPixelsLUTProcessed = pTargetDIB;
    }
    else
    {
        pDIBPixels = pTargetDIB;
    }
}

bool CJPEGImage::ResamplePanStrip(void* pTargetDIB,
                                  bool bApplyLUTandLDC,
                                  CSize fullTargetSize,
                                  CSize clippingSize,
                                  CPoint targetOffset,
                                  CPoint stripPos,
                                  CSize stripSize,
                                  EProcessingFlags eProcFlags,
                                  const CImageProcessingParams& imageProcParams,
                                  double dRotation,
                                  EResizeType eResizeType)
{
    CPoint stripOffset(targetOffset.x + stripPos.x,
                       targetOffset.y + stripPos.y);
    void* pStrip = Resample(fullTargetSize, stripSize, stripOffset, eProcFlags,
                            imageProcParams.Sharpen, dRotation, eResizeType);
    if (pStrip == NULL)
    {
        return false;
    }

    bool bSuccess = true;
    if (!bApplyLUTandLDC)
    {
        CBasicProcessing::CopyRect32bpp(pTargetDIB, pStrip, clippingSize,
                                        CRect(stripPos, stripSize), stripSize,
                                        CRect(CPoint(0, 0), stripSize));
    }
    else
    {
        void* pStripProc = NULL;
        void* pStripResult = ApplyCorrectionLUTandLDC(
            imageProcParams, eProcFlags, pStripProc, fullTargetSize,
            stripOffset, pStrip, stripSize, false, false, false);
        if (pStripResult == NULL)
        {
            bSuccess = false;
        }
        else
        {
            CBasicProcessing::CopyRect32bpp(
                pTargetDIB, pStripResult, clippingSize,
                CRect(stripPos, stripSize), stripSize,
                CRect(CPoint(0, 0), stripSize));
        }
        delete[] (uint8*)pStripProc;
    }

    delete[] (uint8*)pStrip;
    return bSuccess;
}

void* CJPEGImage::Resample(CSize fullTargetSize,
                           CSize clippingSize,
                           CPoint targetOffset,
                           EProcessingFlags eProcFlags,
                           double dSharpen,
                           double dRotation,
                           EResizeType eResizeType)
{
    if (m_pSvgDoc != NULL)
    {
        bool bHQ = GetProcessingFlag(eProcFlags, PFLAG_HighQualityResampling);
        bool bExceedsRasterLimit =
            fullTargetSize.cx > 65535 || fullTargetSize.cy > 65535;
        bool bFastVector =
            fabs(dRotation) <= 1e-6 && m_pSvgDoc->LastRenderTimeMs() < 40.0;
        if (bHQ || bExceedsRasterLimit || bFastVector)
        {
            void* pVectorDIB = m_pSvgDoc->RenderRegion(
                fullTargetSize, clippingSize, targetOffset, dRotation);
            if (pVectorDIB != NULL)
            {
                m_bLastDIBWasVector = true;
                return pVectorDIB;
            }
        }
        m_bLastDIBWasVector = false;
    }

    Helpers::CPUType cpu = CSettingsProvider::This().AlgorithmImplementation();
    // NOTE: Hacky workaround... there is probably a very obscure bug in the
    // AVX2 implementation
    //       which causes WaitForSingleObject to wait indefinitely on
    //       SampleUp_HQ_SIMD() when window dimensions are > 3224 pixels wide.
    //
    EFilterType filter = CSettingsProvider::This().DownsamplingFilter();

    if (fullTargetSize.cx > 65535 || fullTargetSize.cy > 65535)
    {
        return NULL;
    }

    if (GetProcessingFlag(eProcFlags, PFLAG_HighQualityResampling) &&
        !(eResizeType == NoResize &&
          (filter == Filter_Downsampling_Best_Quality ||
           filter == Filter_Downsampling_No_Aliasing)))
    {
        if (SupportsSIMD(cpu))
        {
            if (eResizeType == UpSample)
            {
                return CBasicProcessing::SampleUp_HQ_SIMD(
                    fullTargetSize, targetOffset, clippingSize,
                    CSize(m_nOrigWidth, m_nOrigHeight), m_pOrigPixels,
                    m_nOriginalChannels, ToSIMDArchitecture(cpu));
            }
            else
            {
                return CBasicProcessing::SampleDown_HQ_SIMD(
                    fullTargetSize, targetOffset, clippingSize,
                    CSize(m_nOrigWidth, m_nOrigHeight), m_pOrigPixels,
                    m_nOriginalChannels, dSharpen, filter,
                    ToSIMDArchitecture(cpu));
            }
        }
        else
        {
            if (eResizeType == UpSample)
            {
                return CBasicProcessing::SampleUp_HQ(
                    fullTargetSize, targetOffset, clippingSize,
                    CSize(m_nOrigWidth, m_nOrigHeight), m_pOrigPixels,
                    m_nOriginalChannels);
            }
            else
            {
                return CBasicProcessing::SampleDown_HQ(
                    fullTargetSize, targetOffset, clippingSize,
                    CSize(m_nOrigWidth, m_nOrigHeight), m_pOrigPixels,
                    m_nOriginalChannels, dSharpen, filter);
            }
        }
    }
    else
    {
        bool bHasRotation = fabs(dRotation) > 1e-3;
        if (bHasRotation)
        {
            return CBasicProcessing::PointSampleWithRotation(
                fullTargetSize, targetOffset, clippingSize,
                CSize(m_nOrigWidth, m_nOrigHeight), dRotation, m_pOrigPixels,
                m_nOriginalChannels,
                CSettingsProvider::This().ColorBackground());
        }
        else
        {
            return CBasicProcessing::PointSample(
                fullTargetSize, targetOffset, clippingSize,
                CSize(m_nOrigWidth, m_nOrigHeight), m_pOrigPixels,
                m_nOriginalChannels);
        }
    }
}

void* CJPEGImage::InternalResize(void* pixels,
                                 int channels,
                                 EResizeFilter filter,
                                 CSize targetSize,
                                 CSize sourceSize)
{
    EResizeType eResizeType = GetResizeType(targetSize, sourceSize);
    Helpers::CPUType cpu = CSettingsProvider::This().AlgorithmImplementation();

    if (filter == Resize_PointFilter)
    {
        return CBasicProcessing::PointSample(
            targetSize, CPoint(0, 0), targetSize, sourceSize, pixels, channels);
    }

    EFilterType downSamplingFilter = (filter == Resize_NoAliasing)
                                         ? Filter_Downsampling_No_Aliasing
                                         : Filter_Downsampling_Best_Quality;
    double dSharpen = (filter == Resize_SharpenLow)      ? 0.15
                      : (filter == Resize_SharpenMedium) ? 0.3
                                                         : 0.0;

    if (SupportsSIMD(cpu))
    {
        if (eResizeType == UpSample)
        {
            return CBasicProcessing::SampleUp_HQ_SIMD(
                targetSize, CPoint(0, 0), targetSize, sourceSize, pixels,
                channels, ToSIMDArchitecture(cpu));
        }
        else
        {
            return CBasicProcessing::SampleDown_HQ_SIMD(
                targetSize, CPoint(0, 0), targetSize, sourceSize, pixels,
                channels, dSharpen, downSamplingFilter,
                ToSIMDArchitecture(cpu));
        }
    }
    else
    {
        if (eResizeType == UpSample)
        {
            return CBasicProcessing::SampleUp_HQ(targetSize, CPoint(0, 0),
                                                 targetSize, sourceSize, pixels,
                                                 channels);
        }
        else
        {
            return CBasicProcessing::SampleDown_HQ(
                targetSize, CPoint(0, 0), targetSize, sourceSize, pixels,
                channels, dSharpen, downSamplingFilter);
        }
    }
}

CPoint CJPEGImage::ConvertOffset(CSize fullTargetSize,
                                 CSize clippingSize,
                                 CPoint targetOffset)
{
    int nStartX = (fullTargetSize.cx - clippingSize.cx) / 2 - targetOffset.x;
    int nStartY = (fullTargetSize.cy - clippingSize.cy) / 2 - targetOffset.y;
    return CSize(nStartX, nStartY);
}

bool CJPEGImage::VerifyRotation(const CRotationParams& rotationParams)
{
    // First integer rotation (fast)
    int nDiff =
        ((rotationParams.Rotation - m_rotationParams.Rotation) + 360) % 360;
    if (nDiff != 0)
    {
        if (!Rotate(nDiff))
        {
            return false;
        }
    }
    if (fabs(rotationParams.FreeRotation - m_rotationParams.FreeRotation) >=
        0.009)
    {
        return RotateOriginalPixels(
            2 * 3.141592653 * rotationParams.FreeRotation / 360,
            GetRotationFlag(rotationParams.Flags, RFLAG_AutoCrop),
            GetRotationFlag(rotationParams.Flags, RFLAG_KeepAspectRatio));
    }
    return true;
}

bool CJPEGImage::Rotate(int nRotation)
{
    double dStartTickCount = Helpers::GetExactTickCount();

    // Rotation can only be done in 32 bpp
    if (!ConvertSrcTo4Channels())
    {
        return false;
    }

    InvalidateAllCachedPixelData();
    void* pNewOriginalPixels = CBasicProcessing::Rotate32bpp(
        m_nOrigWidth, m_nOrigHeight, m_pOrigPixels, nRotation);
    if (pNewOriginalPixels == NULL)
    {
        return false;
    }
    delete[] (uint8*)m_pOrigPixels;
    m_pOrigPixels = pNewOriginalPixels;
    if (m_pOrigStraightBGRA != NULL)
    {
        void* pRotAlpha = CBasicProcessing::Rotate32bpp(
            m_nOrigWidth, m_nOrigHeight, m_pOrigStraightBGRA, nRotation);
        delete[] m_pOrigStraightBGRA;
        m_pOrigStraightBGRA = (uint8*)pRotAlpha;
    }
    if (nRotation != 180)
    {
        // swap width and height
        int nTemp = m_nOrigWidth;
        m_nOrigWidth = m_nOrigHeight;
        m_nOrigHeight = nTemp;
    }
    if (m_pSvgDoc != NULL)
    {
        m_pSvgDoc->ApplyRotate90(nRotation);
    }
    m_rotationParams.Rotation = (m_rotationParams.Rotation + nRotation) % 360;

    m_dLastOpTickCount = Helpers::GetExactTickCount() - dStartTickCount;
    return true;
}

bool CJPEGImage::Mirror(bool bHorizontally)
{
    double dStartTickCount = Helpers::GetExactTickCount();

    // Rotation can only be done in 32 bpp
    if (!ConvertSrcTo4Channels())
    {
        return false;
    }

    InvalidateAllCachedPixelData();
    void* pNewOriginalPixels = CBasicProcessing::Mirror32bpp(
        m_nOrigWidth, m_nOrigHeight, m_pOrigPixels, bHorizontally);
    if (pNewOriginalPixels == NULL)
    {
        return false;
    }
    delete[] (uint8*)m_pOrigPixels;
    m_pOrigPixels = pNewOriginalPixels;
    if (m_pOrigStraightBGRA != NULL)
    {
        void* pMirAlpha = CBasicProcessing::Mirror32bpp(
            m_nOrigWidth, m_nOrigHeight, m_pOrigStraightBGRA, bHorizontally);
        delete[] m_pOrigStraightBGRA;
        m_pOrigStraightBGRA = (uint8*)pMirAlpha;
    }
    if (m_pSvgDoc != NULL)
    {
        m_pSvgDoc->ApplyMirror(bHorizontally);
    }
    MarkAsDestructivelyProcessed();
    m_bIsProcessedNoParamDB = true;

    m_dLastOpTickCount = Helpers::GetExactTickCount() - dStartTickCount;
    return true;
}

bool CJPEGImage::Crop(CRect cropRect)
{
    // Cropping can only be done in 32 bpp
    if (!ConvertSrcTo4Channels())
    {
        return false;
    }

    InvalidateAllCachedPixelData();
    void* pNewOriginalPixels = CBasicProcessing::Crop32bpp(
        m_nOrigWidth, m_nOrigHeight, m_pOrigPixels, cropRect);
    if (pNewOriginalPixels == NULL)
    {
        return false;
    }
    delete[] (uint8*)m_pOrigPixels;
    m_pOrigPixels = pNewOriginalPixels;
    if (m_pOrigStraightBGRA != NULL)
    {
        void* pCropAlpha = CBasicProcessing::Crop32bpp(
            m_nOrigWidth, m_nOrigHeight, m_pOrigStraightBGRA, cropRect);
        delete[] m_pOrigStraightBGRA;
        m_pOrigStraightBGRA = (uint8*)pCropAlpha;
    }
    m_nOrigWidth = cropRect.Width();
    m_nOrigHeight = cropRect.Height();
    if (m_pSvgDoc != NULL)
    {
        m_pSvgDoc->ApplyCrop(cropRect);
    }
    m_bCropped = true;
    MarkAsDestructivelyProcessed();
    m_bIsProcessedNoParamDB = true;

    return true;
}

void CJPEGImage::SetDimRects(const CDimRect* dimRects, int numberOfRects)
{
    bool bIdentical = false;
    if (m_pDIBPixelsLUTProcessed)
    {
        bool bCanReuseDIB = false;
        if (numberOfRects >= m_nNumDimRects)
        {
            bCanReuseDIB = true;
            for (int i = 0; i < m_nNumDimRects; i++)
            {
                if (dimRects[i].Rect != m_pDimRects[i].Rect ||
                    dimRects[i].Factor != m_pDimRects[i].Factor)
                {
                    bCanReuseDIB = false;
                    break;
                }
            }
        }
        if (bCanReuseDIB)
        {
            bIdentical = numberOfRects == m_nNumDimRects;
            // only dim the new rectangles
            for (int i = m_nNumDimRects; i < numberOfRects; i++)
            {
                CBasicProcessing::DimRectangle32bpp(
                    DIBWidth(), DIBHeight(), m_pDIBPixelsLUTProcessed,
                    dimRects[i].Rect, dimRects[i].Factor);
            }
        }
        else
        {
            // force to recreate processed DIB on next access
            delete[] (uint8*)m_pDIBPixelsLUTProcessed;
            m_pDIBPixelsLUTProcessed = NULL;
            m_pLastDIB = NULL;
        }
    }
    if (!bIdentical)
    {
        delete[] m_pDimRects;
        m_pDimRects = NULL;
        m_nNumDimRects = numberOfRects;
        if (numberOfRects > 0)
        {
            m_pDimRects = new CDimRect[numberOfRects];
            memcpy(m_pDimRects, dimRects, numberOfRects * sizeof(CDimRect));
        }
    }
}

void CJPEGImage::EnableDimming(bool bEnable)
{
    if (bEnable != m_bEnableDimming && m_pDimRects != NULL)
    {
        m_bEnableDimming = bEnable;
        delete[] (uint8*)m_pDIBPixelsLUTProcessed;
        m_pDIBPixelsLUTProcessed = NULL;
        m_pLastDIB = NULL;
    }
}

void* CJPEGImage::DIBPixelsLastProcessed(bool bGenerateDIBIfNeeded)
{
    if (bGenerateDIBIfNeeded && m_pLastDIB == NULL)
    {
        m_pLastDIB = GetDIB(m_FullTargetSize, m_ClippingSize, m_TargetOffset,
                            m_imageProcParams, m_eProcFlags);
    }
    return m_pLastDIB;
}

void CJPEGImage::VerifyDIBPixelsCreated()
{
    if (m_pDIBPixels == NULL)
    {
        EResizeType eResizeType =
            GetResizeType(m_FullTargetSize, CSize(m_nOrigWidth, m_nOrigHeight));
        m_pDIBPixels = Resample(
            m_FullTargetSize, m_ClippingSize, m_TargetOffset, m_eProcFlags,
            m_imageProcParams.Sharpen, m_dRotationLQ, eResizeType);
    }
}

float CJPEGImage::IsNightShot() const
{
    if (m_pLDC != NULL)
    {
        return m_pLDC->GetHistogram()->IsNightShot();
    }
    else
    {
        return -1;
    }
}

float CJPEGImage::IsSunset() const
{
    if (m_pLDC != NULL)
    {
        return m_pLDC->IsSunset();
    }
    else
    {
        return -1;
    }
}

void CJPEGImage::SetInitialParameters(
    const CImageProcessingParams& imageProcParams,
    EProcessingFlags procFlags,
    int nRotation,
    double dZoom,
    CPoint offsets)
{
    m_nInitialRotation = nRotation;
    m_eProcFlagsInitial = procFlags;
    m_imageProcParamsInitial = imageProcParams;
    m_dInitialZoom = dZoom;
    m_initialOffsets = offsets;
}

void CJPEGImage::RestoreInitialParameters(
    LPCWSTR sFileName,
    const CImageProcessingParams& imageProcParams,
    EProcessingFlags& procFlags,
    int nRotation,
    double dZoom,
    CPoint offsets,
    CSize targetSize,
    CSize monitorSize)
{
    // zoom and offsets must be initialized in all cases as they may be not in
    // param DB even when other parameters are
    m_dInitialZoom = dZoom;
    m_initialOffsets = offsets;

    CParameterDBEntry dbEntry;
    m_bInParamDB = CParameterDB::This().FindEntry(GetPixelHash(), dbEntry);
    m_bHasZoomStoredInParamDB = m_bInParamDB && dbEntry.HasZoomOffsetStored();
    bool bKeepParams = ::GetProcessingFlag(procFlags, PFLAG_KeepParams);
    if (m_bInParamDB && !bKeepParams)
    {
        CRotationParams rotationParams(m_nInitialRotation);
        dbEntry.WriteToProcessParams(m_imageProcParamsInitial,
                                     m_eProcFlagsInitial, rotationParams);
        m_nInitialRotation = rotationParams.Rotation;
        dbEntry.GetColorCorrectionAmounts(m_fColorCorrectionFactors);

        dbEntry.WriteToGeometricParams(
            m_dInitialZoom, m_initialOffsets,
            SizeAfterRotation(
                CRotationParams(m_rotationParams, m_nInitialRotation)),
            dbEntry.IsStoredRelativeToScreenSize() ? monitorSize : targetSize);
    }
    else
    {
        m_nInitialRotation = GetRotationFromEXIF(nRotation);
        m_eProcFlagsInitial = bKeepParams ? procFlags
                                          : GetProcFlagsIncludeExcludeFolders(
                                                sFileName, procFlags);
        procFlags = m_eProcFlagsInitial;
        m_imageProcParamsInitial = imageProcParams;
        m_imageProcParamsInitial.LightenShadows *= m_fLightenShadowFactor;
    }
}

void CJPEGImage::GetFileParams(LPCWSTR sFileName,
                               EProcessingFlags& eFlags,
                               CImageProcessingParams& params) const
{
    if (IsClipboardImage())
    {
        return;
    }
    CParameterDBEntry dbEntry;
    bool bFound = CParameterDB::This().FindEntry(GetPixelHash(), dbEntry);
    if (m_bInParamDB && bFound)
    {
        CRotationParams notUsed(0);
        if (!::GetProcessingFlag(eFlags, PFLAG_KeepParams))
        {
            dbEntry.WriteToProcessParams(params, eFlags, notUsed);
        }
    }
    else
    {
        params.LightenShadows *= m_fLightenShadowFactor;
        if (!::GetProcessingFlag(eFlags, PFLAG_KeepParams))
        {
            eFlags = GetProcFlagsIncludeExcludeFolders(sFileName, eFlags);
        }
    }
}

void CJPEGImage::SetFileDependentProcessParams(LPCWSTR sFileName,
                                               CProcessParams* pParams)
{
    CParameterDBEntry dbEntry;
    m_bInParamDB = CParameterDB::This().FindEntry(GetPixelHash(), dbEntry);
    m_bHasZoomStoredInParamDB = m_bInParamDB && dbEntry.HasZoomOffsetStored();
    if (m_bInParamDB)
    {
        if (!::GetProcessingFlag(pParams->ProcFlags, PFLAG_KeepParams))
        {
            dbEntry.WriteToProcessParams(pParams->ImageProcParams,
                                         pParams->ProcFlags,
                                         pParams->RotationParams);
            dbEntry.GetColorCorrectionAmounts(m_fColorCorrectionFactors);
            dbEntry.WriteToGeometricParams(
                pParams->Zoom, pParams->Offsets,
                SizeAfterRotation(pParams->RotationParams),
                dbEntry.IsStoredRelativeToScreenSize()
                    ? pParams->MonitorSize
                    : CSize(pParams->TargetWidth, pParams->TargetHeight));
        }
    }
    else
    {
        pParams->RotationParams.Rotation =
            GetRotationFromEXIF(pParams->RotationParams.Rotation);
        pParams->ImageProcParams.LightenShadows *= m_fLightenShadowFactor;
        if (!::GetProcessingFlag(pParams->ProcFlags, PFLAG_KeepParams))
        {
            pParams->ProcFlags = GetProcFlagsIncludeExcludeFolders(
                sFileName, pParams->ProcFlags);
        }
    }

    m_nInitialRotation = pParams->RotationParams.Rotation;
    m_dInitialZoom = pParams->Zoom;
    m_initialOffsets = pParams->Offsets;
    m_eProcFlagsInitial = pParams->ProcFlags;
    m_imageProcParamsInitial = pParams->ImageProcParams;
}

void CJPEGImage::DIBToOrig(float& fX, float& fY)
{
    float fXo = m_TargetOffset.x + fX;
    float fYo = m_TargetOffset.y + fY;
    fX = fXo / m_FullTargetSize.cx * m_nOrigWidth;
    fY = fYo / m_FullTargetSize.cy * m_nOrigHeight;
}

void CJPEGImage::OrigToDIB(float& fX, float& fY)
{
    float fXo = fX / m_nOrigWidth * m_FullTargetSize.cx;
    float fYo = fY / m_nOrigHeight * m_FullTargetSize.cy;
    fX = fXo - m_TargetOffset.x;
    fY = fYo - m_TargetOffset.y;
}

__int64 CJPEGImage::GetUncompressedPixelHash() const
{
    return (m_pLDC == NULL) ? 0 : m_pLDC->GetPixelHash();
}

///////////////////////////////////////////////////////////////////////////////////
// Private
///////////////////////////////////////////////////////////////////////////////////

CJPEGImage::DIBChangeFlags CJPEGImage::DetectDIBChanges(
    CSize fullTargetSize,
    CSize clippingSize,
    CPoint targetOffset,
    const CImageProcessingParams& imageProcParams,
    EProcessingFlags eProcFlags,
    const CTrapezoid* pTrapezoid,
    double dRotation,
    bool bShowGrid) const
{
    DIBChangeFlags changes;
    changes.MustResampleQuality =
        GetProcessingFlag(eProcFlags, PFLAG_HighQualityResampling) !=
        GetProcessingFlag(m_eProcFlags, PFLAG_HighQualityResampling);
    if (m_pSvgDoc != NULL && m_bLastDIBWasVector &&
        GetProcessingFlag(eProcFlags, PFLAG_HighQualityResampling))
    {
        changes.MustResampleQuality = false;
    }
    changes.TargetSizeChanged = fullTargetSize != m_FullTargetSize;
    changes.MustResampleRotation = fabs(dRotation - m_dRotationLQ) > 1e-6;
    bool bHasTrapezoid = (pTrapezoid != NULL);
    changes.MustResampleTrapezoid =
        (m_bTrapezoidValid != bHasTrapezoid) ||
        (bHasTrapezoid && *pTrapezoid != m_trapezoid);
    changes.MustResampleGeometry =
        changes.TargetSizeChanged || clippingSize != m_ClippingSize ||
        targetOffset != m_TargetOffset || changes.MustResampleRotation ||
        changes.MustResampleTrapezoid;
    changes.MustResampleProcessings =
        fabs(imageProcParams.Sharpen - m_imageProcParams.Sharpen) > 1e-2 &&
        GetProcessingFlag(eProcFlags, PFLAG_HighQualityResampling);
    changes.ShowGridChanged = m_bShowGrid != bShowGrid;
    return changes;
}

void* CJPEGImage::TryReuseCachedDIB(
    CSize fullTargetSize,
    CSize clippingSize,
    CPoint targetOffset,
    const CImageProcessingParams& imageProcParams,
    EProcessingFlags eProcFlags,
    const CUnsharpMaskParams* pUnsharpMaskParams,
    bool bGeometryChanged,
    bool& bParametersChanged)
{
    bool bNoChangesLDCandLUTs =
        ApplyCorrectionLUTandLDC(imageProcParams, eProcFlags,
                                 m_pDIBPixelsLUTProcessed, fullTargetSize,
                                 targetOffset, m_pDIBPixels, clippingSize,
                                 bGeometryChanged, true, false) != NULL;
    void* pDIBUnsharpMasked =
        ApplyUnsharpMask(pUnsharpMaskParams, bNoChangesLDCandLUTs);
    void* pDIB = ApplyCorrectionLUTandLDC(
        imageProcParams, eProcFlags, m_pDIBPixelsLUTProcessed, fullTargetSize,
        targetOffset,
        (pDIBUnsharpMasked != NULL) ? pDIBUnsharpMasked : m_pDIBPixels,
        clippingSize, bGeometryChanged, false, pDIBUnsharpMasked != NULL,
        bParametersChanged);
    if (m_pDIBPixelsLUTProcessed != pDIBUnsharpMasked)
    {
        delete[] (uint8*)pDIBUnsharpMasked;
    }
    return pDIB;
}

void* CJPEGImage::RecreateDIB(CSize fullTargetSize,
                              CSize clippingSize,
                              CPoint targetOffset,
                              CRect oldClippingRect,
                              const CImageProcessingParams& imageProcParams,
                              EProcessingFlags eProcFlags,
                              const CUnsharpMaskParams* pUnsharpMaskParams,
                              const CTrapezoid* pTrapezoid,
                              double dRotation,
                              bool bShowGrid,
                              EResizeType eResizeType,
                              const DIBChangeFlags& changes)
{
    // if the image is reprocessed more than once, it is worth to convert the
    // original to 4 channels as this is faster for further processing
    if (!m_bFirstReprocessing)
    {
        ConvertSrcTo4Channels();
    }

    // If we only pan, we can resample far more efficiently by only calculating
    // the newly visible areas
    bool bPanningOnly = !m_bFirstReprocessing && changes.AllowsPanReuse() &&
                        !bShowGrid && pTrapezoid == NULL &&
                        pUnsharpMaskParams == NULL;
    m_bFirstReprocessing = false;

    if (bPanningOnly)
    {
        ResampleWithPan(m_pDIBPixels, m_pDIBPixelsLUTProcessed, fullTargetSize,
                        clippingSize, targetOffset, oldClippingRect, eProcFlags,
                        imageProcParams, dRotation, eResizeType);
    }
    else
    {
        delete[] (uint8*)m_pDIBPixelsLUTProcessed;
        m_pDIBPixelsLUTProcessed = NULL;
        delete[] (uint8*)m_pDIBPixels;
        m_pDIBPixels = NULL;
    }
    delete[] m_pGrayImage;
    m_pGrayImage = NULL;
    delete[] m_pSmoothGrayImage;
    m_pSmoothGrayImage = NULL;

    // both DIBs are NULL, do normal resampling
    if (m_pDIBPixels == NULL && m_pDIBPixelsLUTProcessed == NULL)
    {
        if (pTrapezoid == NULL)
        {
            m_pDIBPixels =
                Resample(fullTargetSize, clippingSize, targetOffset, eProcFlags,
                         imageProcParams.Sharpen, dRotation, eResizeType);
        }
        else
        {
            m_pDIBPixels = CBasicProcessing::PointSampleTrapezoid(
                fullTargetSize, *pTrapezoid, targetOffset, clippingSize,
                CSize(m_nOrigWidth, m_nOrigHeight), m_pOrigPixels,
                m_nOriginalChannels,
                CSettingsProvider::This().ColorBackground());
        }
    }

    // if ResampleWithPan() has preserved this DIB, we can reuse it
    if (m_pDIBPixelsLUTProcessed != NULL)
    {
        return m_pDIBPixelsLUTProcessed;
    }

    void* pDIBUnsharpMasked = ApplyUnsharpMask(pUnsharpMaskParams, false);
    void* pDIB = ApplyCorrectionLUTandLDC(
        imageProcParams, eProcFlags, m_pDIBPixelsLUTProcessed, fullTargetSize,
        targetOffset,
        (pDIBUnsharpMasked != NULL) ? pDIBUnsharpMasked : m_pDIBPixels,
        clippingSize, changes.MustResampleGeometry, false,
        pDIBUnsharpMasked != NULL);
    if (m_pDIBPixelsLUTProcessed != pDIBUnsharpMasked)
    {
        delete[] (uint8*)pDIBUnsharpMasked;
    }
    return pDIB;
}

void CJPEGImage::UpdateCachedProcParams(
    const CImageProcessingParams& imageProcParams,
    EProcessingFlags eProcFlags,
    const CUnsharpMaskParams* pUnsharpMaskParams,
    bool bUpdateSharpen)
{
    double dOldSharpen = m_imageProcParams.Sharpen;
    m_imageProcParams = imageProcParams;
    if (pUnsharpMaskParams != NULL)
    {
        m_unsharpMaskParams = *pUnsharpMaskParams;
        m_bUnsharpMaskParamsValid = true;
    }
    else
    {
        m_bUnsharpMaskParamsValid = false;
    }
    // do not touch sharpen parameter if no resampling done - avoids cumulative
    // error propagation
    if (!bUpdateSharpen)
    {
        m_imageProcParams.Sharpen = dOldSharpen;
    }
    m_eProcFlags = eProcFlags;
}

void* CJPEGImage::GetDIBInternal(CSize fullTargetSize,
                                 CSize clippingSize,
                                 CPoint targetOffset,
                                 const CImageProcessingParams& imageProcParams,
                                 EProcessingFlags eProcFlags,
                                 const CUnsharpMaskParams* pUnsharpMaskParams,
                                 const CTrapezoid* pTrapezoid,
                                 double dRotation,
                                 bool bShowGrid,
                                 bool& bParametersChanged)
{
    bool bHasLQTransform = fabs(dRotation) > 1e-6 || pTrapezoid != NULL;
    if (bHasLQTransform)
    {
        assert(!GetProcessingFlag(eProcFlags, PFLAG_HighQualityResampling));
        eProcFlags =
            SetProcessingFlag(eProcFlags, PFLAG_LDC,
                              false);  // not supported during rotation or
                                       // trapezoid processing with low quality
    }

    DIBChangeFlags changes = DetectDIBChanges(
        fullTargetSize, clippingSize, targetOffset, imageProcParams, eProcFlags,
        pTrapezoid, dRotation, bShowGrid);
    EResizeType eResizeType =
        GetResizeType(fullTargetSize, CSize(m_nOrigWidth, m_nOrigHeight));

    // the geometrical parameters must be set before calling
    // ApplyCorrectionLUT()
    CRect oldClippingRect = CRect(m_TargetOffset, m_ClippingSize);
    m_FullTargetSize = fullTargetSize;
    m_ClippingSize = clippingSize;
    m_TargetOffset = targetOffset;
    m_dRotationLQ = dRotation;
    m_bShowGrid = bShowGrid;
    m_bTrapezoidValid = pTrapezoid != NULL;
    m_trapezoid = (pTrapezoid != NULL) ? *pTrapezoid : CTrapezoid();

    double dStartTickCount = Helpers::GetExactTickCount();

    if (changes.ShowGridChanged)
    {
        delete[] (uint8*)m_pDIBPixels;
        m_pDIBPixels = NULL;
        delete[] (uint8*)m_pDIBPixelsLUTProcessed;
        m_pDIBPixelsLUTProcessed = NULL;
        m_pLastDIB = NULL;
    }

    // Check if only the LUT must be reapplied but no resampling (resampling is
    // much slower than the LUTs)
    void* pDIB = NULL;
    if (!changes.NeedsResampling())
    {
        pDIB =
            TryReuseCachedDIB(fullTargetSize, clippingSize, targetOffset,
                              imageProcParams, eProcFlags, pUnsharpMaskParams,
                              changes.MustResampleGeometry, bParametersChanged);
    }
    // ApplyCorrectionLUTandLDC() could have failed, then recreate the DIBs
    if (pDIB == NULL)
    {
        bParametersChanged = true;
        pDIB = RecreateDIB(fullTargetSize, clippingSize, targetOffset,
                           oldClippingRect, imageProcParams, eProcFlags,
                           pUnsharpMaskParams, pTrapezoid, dRotation, bShowGrid,
                           eResizeType, changes);
    }

    double dLastOpTickCount = Helpers::GetExactTickCount() - dStartTickCount;
    if (dLastOpTickCount > 1)
    {
        m_dLastOpTickCount = dLastOpTickCount;
    }

    // set these parameters after ApplyCorrectionLUT() - else it cannot be
    // detected that the parameters changed
    UpdateCachedProcParams(imageProcParams, eProcFlags, pUnsharpMaskParams,
                           changes.MustResampleProcessings);
    m_pLastDIB = pDIB;

    return pDIB;
}

void* CJPEGImage::ApplyUnsharpMask(const CUnsharpMaskParams* pUnsharpMaskParams,
                                   bool bNoChangesLDCandLUT)
{
    bool bThisUnsharpMaskValid = pUnsharpMaskParams != NULL;
    if (bThisUnsharpMaskValid != m_bUnsharpMaskParamsValid)
    {
        delete[] (uint8*)m_pDIBPixelsLUTProcessed;
        m_pDIBPixelsLUTProcessed = NULL;
    }
    bool bAmountChanged = true;
    bool bRadiusChanged = true;
    bool bThresholdChanged = true;
    if (bThisUnsharpMaskValid && m_bUnsharpMaskParamsValid)
    {
        bAmountChanged = fabs(pUnsharpMaskParams->Amount -
                              m_unsharpMaskParams.Amount) > 1e-4;
        bRadiusChanged = fabs(pUnsharpMaskParams->Radius -
                              m_unsharpMaskParams.Radius) > 1e-4;
        bThresholdChanged = fabs(pUnsharpMaskParams->Threshold -
                                 m_unsharpMaskParams.Threshold) > 1e-4;
        if (bAmountChanged || bRadiusChanged || bThresholdChanged)
        {
            delete[] (uint8*)m_pDIBPixelsLUTProcessed;
            m_pDIBPixelsLUTProcessed = NULL;
        }
    }
    if (m_pDIBPixels == NULL || pUnsharpMaskParams == NULL)
    {
        return NULL;
    }
    if (!(bAmountChanged || bRadiusChanged || bThresholdChanged) &&
        bNoChangesLDCandLUT)
    {
        return NULL;  // nothing changed, we can reuse m_pDIBPixelsLUTProcessed
                      // later on
    }
    if (bRadiusChanged)
    {
        delete[] m_pSmoothGrayImage;
        m_pSmoothGrayImage = NULL;
    }
    if (m_pGrayImage == NULL)
    {
        m_pGrayImage = CBasicProcessing::Create1Channel16bppGrayscaleImage(
            m_ClippingSize.cx, m_ClippingSize.cy, m_pDIBPixels, 4);
    }
    if (m_pSmoothGrayImage == NULL)
    {
        m_pSmoothGrayImage = CBasicProcessing::GaussFilter16bpp1Channel(
            m_ClippingSize, CPoint(0, 0), m_ClippingSize,
            pUnsharpMaskParams->Radius, m_pGrayImage);
    }
    if (m_pGrayImage == NULL || m_pSmoothGrayImage == NULL)
    {
        return NULL;
    }

    if (m_ClippingSize.cx <= 0 || m_ClippingSize.cy <= 0)
    {
        return NULL;
    }
    uint32* pNewImage = new (std::nothrow)
        uint32[(size_t)m_ClippingSize.cx * (size_t)m_ClippingSize.cy];
    if (pNewImage == NULL)
    {
        return NULL;
    }
    void* pResult = CBasicProcessing::UnsharpMask(
        m_ClippingSize, CPoint(0, 0), m_ClippingSize,
        pUnsharpMaskParams->Amount, pUnsharpMaskParams->Threshold, m_pGrayImage,
        m_pSmoothGrayImage, m_pDIBPixels, pNewImage, 4);
    if (pResult == NULL)
    {
        delete[] pNewImage;
        return NULL;
    }
    return pResult;
}

bool CJPEGImage::NeedsLUTReapply(const CorrectionState& state)
{
    bool bFlagsChanged =
        state.AutoContrast != state.AutoContrastOld ||
        state.AutoContrastSection != state.AutoContrastSectionOld ||
        state.LDC != state.LDCOld;
    bool bParamsChanged = state.CorrectionFactorChanged ||
                          state.ContrastOrGammaChanged ||
                          state.ColorCastCorrChanged || state.SaturationChanged;
    return bFlagsChanged || bParamsChanged;
}

bool CJPEGImage::CanReuseCachedTargetDIB(const CorrectionState& state,
                                         const void* pCachedTargetDIB)
{
    if (state.MustReapplyLUTs || state.MustReapplyLDC ||
        pCachedTargetDIB == NULL)
    {
        return false;
    }
    // consider special case that nothing is dimmed and no LUT and LDC is
    // applied but processed pixel is here, we do not want to use it - in this
    // case we just continue.
    return !(state.NoLUTsApplied && !state.UseDimming && !state.LDC);
}

void CJPEGImage::EvaluateCorrectionState(
    const CImageProcessingParams& imageProcParams,
    EProcessingFlags eProcFlags,
    bool bGeometryChanged,
    CorrectionState& state) const
{
    state.AutoContrast = GetProcessingFlag(eProcFlags, PFLAG_AutoContrast);
    state.AutoContrastOld = GetProcessingFlag(m_eProcFlags, PFLAG_AutoContrast);
    state.AutoContrastSection =
        GetProcessingFlag(eProcFlags, PFLAG_AutoContrastSection) &&
        state.AutoContrast;
    state.AutoContrastSectionOld =
        GetProcessingFlag(m_eProcFlags, PFLAG_AutoContrastSection);
    state.LDC = GetProcessingFlag(eProcFlags, PFLAG_LDC);
    state.LDCOld = GetProcessingFlag(m_eProcFlags, PFLAG_LDC);

    state.NoContrastAndGammaLUT = fabs(imageProcParams.Contrast) < 1e-4 &&
                                  fabs(imageProcParams.Gamma - 1) < 1e-4;
    state.MustUseSaturationLUTs = fabs(imageProcParams.Saturation - 1.0) > 1e-4;
    state.NoColorCastCorrection = HasNoColorCastCorrection(imageProcParams);
    state.NoLUTsApplied = state.NoContrastAndGammaLUT &&
                          state.NoColorCastCorrection && !state.AutoContrast &&
                          !state.MustUseSaturationLUTs;
    state.ContrastOrGammaChanged =
        HasContrastOrGammaChanged(imageProcParams, m_imageProcParams);
    state.ColorCastCorrChanged =
        HasColorCastChanged(imageProcParams, m_imageProcParams);
    state.CorrectionFactorChanged =
        HasCorrectionFactorChanged(imageProcParams, m_imageProcParams);
    state.SaturationChanged =
        fabs(imageProcParams.Saturation - m_imageProcParams.Saturation) > 1e-4;
    state.MustReapplyLUTs = NeedsLUTReapply(state);
    state.LDCParametersChanged =
        HasLDCParamsChanged(imageProcParams, m_imageProcParams);
    state.MustReapplyLDC = state.LDC && (!state.LDCOld || bGeometryChanged ||
                                         state.LDCParametersChanged);
    state.MustUse3ChannelLUT =
        state.AutoContrast || !state.NoColorCastCorrection;
    state.UseDimming = m_bShowGrid || (m_pDimRects != NULL && m_bEnableDimming);
}

void CJPEGImage::UpdateLDCForCorrection(
    const CImageProcessingParams& imageProcParams,
    CorrectionState& state)
{
    if (m_pLDC == NULL)
    {
        m_pLDC = new CLocalDensityCorr(*this, true);
        state.LDCParametersChanged = true;
    }
    if (state.LDC)
    {
        // maybe only partially constructed, we need fully constructed object
        // here
        m_pLDC->VerifyFullyConstructed();
    }
    if (state.LDCParametersChanged && m_pLDC->IsMaskAvailable())
    {
        m_pLDC->SetLDCAmount(imageProcParams.LightenShadows,
                             imageProcParams.DarkenHighlights);
    }
}

void CJPEGImage::UpdateRGBCorrectionLUT(
    const CImageProcessingParams& imageProcParams,
    const CorrectionState& state)
{
    if (!state.MustUse3ChannelLUT)
    {
        delete[] m_pLUTRGB;
        m_pLUTRGB = NULL;
        return;
    }

    const CHistogram* pHistogram = m_pLDC->GetHistogram();
    bool bSpecialHistogram = false;
    if (state.AutoContrast && state.AutoContrastSection && m_bLDCOwned &&
        (!state.AutoContrastSectionOld || state.CorrectionFactorChanged ||
         state.ColorCastCorrChanged))
    {
        pHistogram = new CHistogram(*this, false);
        bSpecialHistogram = true;
        delete[] m_pLUTRGB;
        m_pLUTRGB = NULL;
    }

    if (m_pLUTRGB == NULL || state.CorrectionFactorChanged ||
        state.ColorCastCorrChanged ||
        state.AutoContrast != state.AutoContrastOld)
    {
        delete[] m_pLUTRGB;
        float fColorCastCorrs[3] = {(float)imageProcParams.CyanRed,
                                    (float)imageProcParams.MagentaGreen,
                                    (float)imageProcParams.YellowBlue};
        float fColorCorrFactor = 0.0f;
        float fBrightnessCorrFactor = 0.0f;
        float fContrastCorrFactor = 0.0f;
        const float* pColorCorrAmounts = m_fColorCorrectionFactorsNull;
        if (state.AutoContrast)
        {
            fColorCorrFactor = (float)imageProcParams.ColorCorrectionFactor;
            fBrightnessCorrFactor = 1.0f;
            fContrastCorrFactor =
                (float)imageProcParams.ContrastCorrectionFactor;
            pColorCorrAmounts = m_fColorCorrectionFactors;
        }
        m_pLUTRGB = CHistogramCorr::CalculateCorrectionLUT(
            *pHistogram, fColorCorrFactor, fBrightnessCorrFactor,
            fColorCastCorrs, pColorCorrAmounts, fContrastCorrFactor);
    }

    if (bSpecialHistogram)
    {
        delete pHistogram;
    }
}

void CJPEGImage::UpdateCorrectionLUTs(
    const CImageProcessingParams& imageProcParams,
    const CorrectionState& state)
{
    if (state.ContrastOrGammaChanged || m_pLUTAllChannels == NULL)
    {
        delete[] m_pLUTAllChannels;
        m_pLUTAllChannels =
            state.NoContrastAndGammaLUT
                ? NULL
                : CBasicProcessing::CreateSingleChannelLUT(
                      imageProcParams.Contrast, imageProcParams.Gamma);
    }

    UpdateRGBCorrectionLUT(imageProcParams, state);

    if (!state.MustUseSaturationLUTs)
    {
        delete[] m_pSaturationLUTs;
        m_pSaturationLUTs = NULL;
    }
    else if (m_pSaturationLUTs == NULL || state.SaturationChanged)
    {
        delete[] m_pSaturationLUTs;
        m_pSaturationLUTs = CBasicProcessing::CreateColorSaturationLUTs(
            imageProcParams.Saturation);
    }
}

void* CJPEGImage::ApplyLUTAndLDCPixels(
    const CImageProcessingParams& imageProcParams,
    const CorrectionState& state,
    CSize fullTargetSize,
    CPoint targetOffset,
    void* pSourceDIB,
    CSize dibSize)
{
    uint8* pLUT = CHistogramCorr::CombineLUTs(m_pLUTAllChannels, m_pLUTRGB);
    void* pResult = NULL;
    if (state.LDC)
    {
        pResult = CBasicProcessing::ApplyLDC32bpp(
            fullTargetSize, targetOffset, dibSize, m_pLDC->GetLDCMapSize(),
            pSourceDIB, state.MustUseSaturationLUTs ? m_pSaturationLUTs : NULL,
            pLUT, m_pLDC->GetLDCMap(), m_pLDC->GetBlackPt(),
            m_pLDC->GetWhitePt(),
            (float)imageProcParams.LightenShadowSteepness);
    }
    else if (state.MustUseSaturationLUTs)
    {
        pResult = CBasicProcessing::ApplySaturationAnd3ChannelLUT32bpp(
            dibSize.cx, dibSize.cy, pSourceDIB, m_pSaturationLUTs, pLUT);
    }
    else
    {
        pResult = CBasicProcessing::Apply3ChannelLUT32bpp(
            dibSize.cx, dibSize.cy, pSourceDIB, pLUT);
    }
    delete[] pLUT;
    return pResult;
}

void CJPEGImage::ApplyDimmingAndGrid(void* pDIB,
                                     CSize dibSize,
                                     bool bUseDimming)
{
    if (pDIB == NULL)
    {
        return;
    }
    if (bUseDimming)
    {
        for (int i = 0; i < m_nNumDimRects; i++)
        {
            CBasicProcessing::DimRectangle32bpp(dibSize.cx, dibSize.cy, pDIB,
                                                m_pDimRects[i].Rect,
                                                m_pDimRects[i].Factor);
        }
    }
    if (m_bShowGrid)
    {
        DrawGridLines(pDIB, dibSize);
    }
}

void* CJPEGImage::ApplyCorrectionLUTandLDC(
    const CImageProcessingParams& imageProcParams,
    EProcessingFlags eProcFlags,
    void*& pCachedTargetDIB,
    CSize fullTargetSize,
    CPoint targetOffset,
    void* pSourceDIB,
    CSize dibSize,
    bool bGeometryChanged,
    bool bOnlyCheck,
    bool bCanTakeOwnershipOfSourceDIB,
    bool& bParametersChanged)
{
    CorrectionState state;
    EvaluateCorrectionState(imageProcParams, eProcFlags, bGeometryChanged,
                            state);
    bParametersChanged = state.MustReapplyLUTs || state.MustReapplyLDC;

    if (CanReuseCachedTargetDIB(state, pCachedTargetDIB))
    {
        return pCachedTargetDIB;
    }

    // If it shall only be checked if this method would be able to reuse the
    // existing pCachedTargetDIB, return
    if (bOnlyCheck || pSourceDIB == NULL)
    {
        return NULL;
    }

    UpdateLDCForCorrection(imageProcParams, state);
    UpdateCorrectionLUTs(imageProcParams, state);

    delete[] (uint8*)pCachedTargetDIB;
    pCachedTargetDIB = NULL;

    if (!state.NoLUTsApplied || state.LDC)
    {
        // LUT or/and LDC --> apply correction
        pCachedTargetDIB =
            ApplyLUTAndLDCPixels(imageProcParams, state, fullTargetSize,
                                 targetOffset, pSourceDIB, dibSize);
    }
    else if (bCanTakeOwnershipOfSourceDIB)
    {
        // no LUTs, no LDC just take over ownership of source DIB if we are
        // allowed
        pCachedTargetDIB = pSourceDIB;
    }
    else if (!state.UseDimming)
    {
        // no LUTs, no LDC, no dimming --> return original pixels
        return pSourceDIB;
    }
    else
    {
        // no LUTs, no LDC but dimming --> make copy of original pixels
        pCachedTargetDIB = CopyDIBPixels(pSourceDIB, dibSize);
    }

    ApplyDimmingAndGrid(pCachedTargetDIB, dibSize, state.UseDimming);
    return pCachedTargetDIB;
}

bool CJPEGImage::ConvertSrcTo4Channels()
{
    if (m_nOriginalChannels == 3)
    {
        void* pNewOriginalPixels = CBasicProcessing::Convert3To4Channels(
            m_nOrigWidth, m_nOrigHeight, m_pOrigPixels);
        if (pNewOriginalPixels != NULL)
        {
            delete[] (uint8*)m_pOrigPixels;
            m_pOrigPixels = pNewOriginalPixels;
            m_nOriginalChannels = 4;
        }
        return pNewOriginalPixels != NULL;
    }
    return true;
}

EProcessingFlags CJPEGImage::GetProcFlagsIncludeExcludeFolders(
    LPCWSTR sFileName,
    EProcessingFlags procFlags) const
{
    EProcessingFlags eFlags = procFlags;
    CSettingsProvider& sp = CSettingsProvider::This();
    LPCWSTR sPatternInclude;
    LPCWSTR sPatternExclude;

    bool bIncludeACCMatch =
        Helpers::PatternMatch(sPatternInclude, sFileName, sp.ACCInclude());
    bool bExcludeACCMatch =
        Helpers::PatternMatch(sPatternExclude, sFileName, sp.ACCExclude());
    if (bIncludeACCMatch && bExcludeACCMatch)
    {
        // Take more specific pattern if both match
        int nSpec =
            Helpers::FindMoreSpecificPattern(sPatternInclude, sPatternExclude);
        if (nSpec == -1)
        {
            bIncludeACCMatch = false;  // Exclude is more specific
        }
        else
        {
            bExcludeACCMatch =
                false;  // Include is more specific (or no difference)
        }
    }
    if (bIncludeACCMatch || bExcludeACCMatch)
    {
        eFlags =
            SetProcessingFlag(eFlags, PFLAG_AutoContrast, bIncludeACCMatch);
    }

    bool bIncludeLDCMatch =
        Helpers::PatternMatch(sPatternInclude, sFileName, sp.LDCInclude());
    bool bExcludeLDCMatch =
        Helpers::PatternMatch(sPatternExclude, sFileName, sp.LDCExclude());
    if (bIncludeLDCMatch && bExcludeLDCMatch)
    {
        // Take more specific pattern if both match
        int nSpec =
            Helpers::FindMoreSpecificPattern(sPatternInclude, sPatternExclude);
        if (nSpec == -1)
        {
            bIncludeLDCMatch = false;  // Exclude is more specific
        }
        else
        {
            bExcludeLDCMatch =
                false;  // Include is more specific (or no difference)
        }
    }
    if (bIncludeLDCMatch || bExcludeLDCMatch)
    {
        eFlags = SetProcessingFlag(eFlags, PFLAG_LDC, bIncludeLDCMatch);
    }

    return eFlags;
}

CSize CJPEGImage::SizeAfterRotation(const CRotationParams& rotationParams)
{
    int nDiff =
        ((rotationParams.Rotation - m_rotationParams.Rotation) + 360) % 360;
    CSize size = (nDiff == 90 || nDiff == 270)
                     ? CSize(m_nOrigHeight, m_nOrigWidth)
                     : CSize(m_nOrigWidth, m_nOrigHeight);
    double dDiff =
        fabs(rotationParams.FreeRotation - m_rotationParams.FreeRotation);
    if (dDiff >= 0.009)
    {
        CPoint offset;
        return GetSizeAfterFreeRotation(
            size, 2 * 3.141592653 * rotationParams.FreeRotation / 360,
            GetRotationFlag(rotationParams.Flags, RFLAG_AutoCrop),
            GetRotationFlag(rotationParams.Flags, RFLAG_KeepAspectRatio),
            offset);
    }
    return size;
}

CSize CJPEGImage::GetSizeAfterFreeRotation(const CSize& sourceSize,
                                           double dRotation,
                                           bool bAutoCrop,
                                           bool bKeepAspectRatio,
                                           CPoint& offset)
{
    double dCoords[] = {0.0,
                        0.0,
                        (double)(sourceSize.cx - 1),
                        0.0,
                        (double)(sourceSize.cx - 1),
                        (double)(sourceSize.cy - 1),
                        0.0,
                        (double)(sourceSize.cy - 1)};
    double dXMin = HUGE_VAL, dXMax = -HUGE_VAL;
    double dYMin = HUGE_VAL, dYMax = -HUGE_VAL;
    for (int i = 0; i < 4; i++)
    {
        RotateInplace(sourceSize, dCoords[i * 2], dCoords[i * 2 + 1],
                      dRotation);
        dXMin = min(dXMin, dCoords[i * 2]);
        dXMax = max(dXMax, dCoords[i * 2]);
        dYMin = min(dYMin, dCoords[i * 2 + 1]);
        dYMax = max(dYMax, dCoords[i * 2 + 1]);
    }

    double dCenterX = (sourceSize.cx - 1) * 0.5;
    double dCenterY = (sourceSize.cy - 1) * 0.5;

    int nXStart, nXEnd;
    int nYStart, nYEnd;

    if (bAutoCrop)
    {
        // Calculate the maximum enclosed rectangle by intersecting the diagonal
        // lines of the bounding box with the rotated rectangle sides
        if (bKeepAspectRatio)
        {
            double dNeededX =
                ((double)sourceSize.cx / sourceSize.cy) * (dYMax - dYMin);
            double dBoundsCenterX = (dXMax + dXMin) * 0.5;
            dXMin = dBoundsCenterX - 0.5 * dNeededX;
            dXMax = dBoundsCenterX + 0.5 * dNeededX;
        }
        double dBestX = (dXMax - dXMin) * 0.5;
        double dBestY = (dYMax - dYMin) * 0.5;
        double dBestDistance = dBestX * dBestX + dBestY * dBestY;
        for (int nSign = -1; nSign < 2; nSign += 2)
        {
            for (int i = 0; i < 4; i++)
            {
                int j = (i + 1) % 4;
                double dV1x = dCoords[j * 2] - dCoords[i * 2];
                double dV1y = dCoords[j * 2 + 1] - dCoords[i * 2 + 1];
                double dNumerator =
                    dCoords[i * 2] * dYMin - dCoords[i * 2 + 1] * nSign * dXMax;
                double dDenumerator = dV1y * nSign * dXMax - dV1x * dYMin;
                double dT = dNumerator / dDenumerator;
                if (dT > -1e-8 && dT - 1 < 1e-8)
                {
                    double dX = dCoords[i * 2] + dT * dV1x;
                    double dY = dCoords[i * 2 + 1] + dT * dV1y;
                    double dDist = dX * dX + dY * dY;
                    if (dDist < dBestDistance)
                    {
                        dBestDistance = dDist;
                        dBestX = dX;
                        dBestY = dY;
                    }
                }
            }
        }
        nXStart = Helpers::RoundToInt(-fabs(dBestX) + dCenterX);
        nXEnd = Helpers::RoundToInt(fabs(dBestX) + dCenterX);
        nYStart = Helpers::RoundToInt(-fabs(dBestY) + dCenterY);
        nYEnd = Helpers::RoundToInt(fabs(dBestY) + dCenterY);
    }
    else
    {
        nXStart = (int)(dXMin + dCenterX - 0.999);
        nXEnd = (int)(dXMax + dCenterX + 0.999);
        nYStart = (int)(dYMin + dCenterY - 0.999);
        nYEnd = (int)(dYMax + dCenterY + 0.999);
    }

    offset = CPoint(nXStart, nYStart);

    return CSize(nXEnd - nXStart + 1, nYEnd - nYStart + 1);
}

CJPEGImage::EResizeType CJPEGImage::GetResizeType(CSize targetSize,
                                                  CSize sourceSize)
{
    if (targetSize.cx == sourceSize.cx && targetSize.cy == sourceSize.cy)
    {
        return NoResize;
    }
    else if (targetSize.cx <= sourceSize.cx && targetSize.cy <= sourceSize.cy)
    {
        return DownSample;
    }
    else
    {
        return UpSample;
    }
}

int CJPEGImage::GetRotationFromEXIF(int nOrigRotation)
{
    if (m_pEXIFReader != NULL && m_pEXIFReader->ImageOrientationPresent() &&
        CSettingsProvider::This().AutoRotateEXIF())
    {
        // Some tools rotate the pixel data but do not reset the EXIF
        // orientation flag. In this case the EXIF thumbnail is normally also
        // not rotated. So check if the thumbnail orientation is the same as the
        // image orientation. If not, it can be assumed that someone touched the
        // pixels and we ignore the EXIF orientation.
        if (!IsEXIFOrientationConsistentWithThumbnail())
        {
            return nOrigRotation;
        }

        switch (m_pEXIFReader->GetImageOrientation())
        {
            case 1:
            case 2:
            case 4:
                m_bRotationByEXIF = true;
                return 0;
            case 3:
                m_bRotationByEXIF = true;
                return 180;
            case 6:
            case 7:
                m_bRotationByEXIF = true;
                return 90;
            case 5:
            case 8:
                m_bRotationByEXIF = true;
                return 270;
        }
    }

    if (m_pRawMetadata != NULL && CSettingsProvider::This().AutoRotateEXIF())
    {
        // Only rotate by 90 or 270 deg if not already rotated by camera
        if (m_pRawMetadata->GetWidth() >= m_pRawMetadata->GetHeight())
        {
            int orientation = m_pRawMetadata->GetOrientation();
            if ((orientation & 4) != 0)
            {
                m_bRotationByEXIF = true;
                return ((orientation & 1) != 0) ? 270 : 90;
            }
        }
    }
    return nOrigRotation;
}

void CJPEGImage::MarkAsDestructivelyProcessed()
{
    m_bIsDestructivelyProcessed = true;
    m_rotationParams.FreeRotation = 0.0;
    m_rotationParams.Flags = RFLAG_None;
}

void CJPEGImage::InvalidateAllCachedPixelData()
{
    m_pLastDIB = NULL;
    if (m_bLDCOwned)
    {
        delete m_pLDC;  // LDC mask must be recalculated!
    }
    m_pLDC = NULL;
    delete[] (uint8*)m_pDIBPixels;
    m_pDIBPixels = NULL;
    delete[] (uint8*)m_pDIBPixelsLUTProcessed;
    m_pDIBPixelsLUTProcessed = NULL;
    delete[] m_pGrayImage;
    m_pGrayImage = NULL;
    delete[] m_pSmoothGrayImage;
    m_pSmoothGrayImage = NULL;
    delete m_pThumbnail;
    m_pThumbnail = NULL;
    delete m_pHistogramThumbnail;
    m_pHistogramThumbnail = NULL;
    m_ClippingSize = CSize(0, 0);
    m_bLastDIBWasVector = false;
}

CJPEGImage* CJPEGImage::CreateThumbnailImage()
{
    if (m_pLDC == NULL)
    {
        m_pLDC = new CLocalDensityCorr(*this, true);
    }
    void* pPixels = NULL;
    int nWidth = 0;
    int nHeight = 0;
    if (m_pSvgDoc != NULL && m_nOrigWidth > 0 && m_nOrigHeight > 0)
    {
        double dThumbScale =
            min(400.0 / (double)m_nOrigWidth, 300.0 / (double)m_nOrigHeight);
        int nThumbW = max(1, Helpers::RoundToInt(m_nOrigWidth * dThumbScale));
        int nThumbH = max(1, Helpers::RoundToInt(m_nOrigHeight * dThumbScale));
        pPixels = m_pSvgDoc->RenderScaled(CSize(nThumbW, nThumbH));
        if (pPixels != NULL)
        {
            nWidth = nThumbW;
            nHeight = nThumbH;
        }
    }
    if (pPixels != NULL)
    {
        // Rendered directly from vector document at crisp thumbnail resolution
    }
    else if ((long long)m_nOrigWidth * m_nOrigHeight < 120000 &&
             m_nOrigWidth > 0 && m_nOrigHeight > 0 && m_pOrigPixels != NULL)
    {
        // take a copy of the original pixels
        nWidth = m_nOrigWidth;
        nHeight = m_nOrigHeight;
        if (m_nOriginalChannels == 3)
        {
            pPixels = CBasicProcessing::Convert3To4Channels(
                m_nOrigWidth, m_nOrigHeight, m_pOrigPixels);
        }
        else
        {
            size_t nSizeBytes =
                (size_t)m_nOrigWidth * (size_t)m_nOrigHeight * 4;
            pPixels = new (std::nothrow) uint8[nSizeBytes];
            if (pPixels != NULL)
            {
                memcpy(pPixels, m_pOrigPixels, nSizeBytes);
            }
        }
    }
    else
    {
        // take the small image from the LDC
        CSize psiSize = m_pLDC->GetPSISize();
        nWidth = psiSize.cx;
        nHeight = psiSize.cy;
        pPixels = m_pLDC->GetPSImageAsDIB();
    }
    return new CJPEGImage(nWidth, nHeight, pPixels, NULL, 4, -1, IF_CLIPBOARD,
                          false, 0, 1, 0, m_pLDC, true);
}

void CJPEGImage::DrawGridLines(void* pDIB, const CSize& dibSize)
{
    const int cnNumGridLines = 8;
    int nGridLinesX = min(cnNumGridLines, dibSize.cx / 40);
    int nGridLinesY = min(cnNumGridLines, dibSize.cy / 40);
    if (nGridLinesX > 0)
    {
        for (int i = 0; i <= nGridLinesX; i++)
        {
            int nX = i * (dibSize.cx - 1) / nGridLinesX;
            CBasicProcessing::FillRectangle32bpp(
                dibSize.cx, dibSize.cy, pDIB, CRect(nX, 0, nX + 1, dibSize.cy),
                RGB(192, 192, 192));
        }
    }
    if (nGridLinesY > 0)
    {
        for (int i = 0; i <= nGridLinesY; i++)
        {
            int nY = i * (dibSize.cy - 1) / nGridLinesY;
            CBasicProcessing::FillRectangle32bpp(
                dibSize.cx, dibSize.cy, pDIB, CRect(0, nY, dibSize.cx, nY + 1),
                RGB(192, 192, 192));
        }
    }
}
