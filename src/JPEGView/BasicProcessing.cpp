#include "stdafx.h"
#include "BasicProcessing.h"
#include "ResizeFilter.h"
#include "XMMImage.h"
#include "Helpers.h"
#include "WorkThread.h"
#include "ProcessingThreadPool.h"
#if defined(JPEGVIEW_USE_HANDWRITTEN_SIMD) && JPEGVIEW_USE_HANDWRITTEN_SIMD && \
    (defined(_M_AMD64) || defined(_M_X64))
#include "ApplyFilterAVX.h"
#include <emmintrin.h>
#endif
#include <malloc.h>
#include <math.h>
#include <mutex>

#if defined(JPEGVIEW_USE_HANDWRITTEN_SIMD) && JPEGVIEW_USE_HANDWRITTEN_SIMD
// This macro allows for aligned definition of a 16 byte value with
// initialization of the 8 components to a single value
#define DECLARE_ALIGNED_DQWORD(name, initializer)                         \
    int16 _tempVal##name[16];                                             \
    int16* name =                                                         \
        (int16*)((((PTR_INTEGRAL_TYPE) & (_tempVal##name) + 15) & ~15));  \
    name[0] = name[1] = name[2] = name[3] = name[4] = name[5] = name[6] = \
        name[7] = initializer;
#endif

#define ALPHA_OPAQUE 0xFF000000

// holds last resize timing info
static std::mutex s_timingInfoMutex;
static WCHAR s_TimingInfo[256];

static inline bool CalcElementCount(int nWidth,
                                    int nHeight,
                                    size_t nElemSize,
                                    size_t& nOutCount)
{
    if (nWidth <= 0 || nHeight <= 0 || nElemSize == 0)
    {
        return false;
    }
    size_t w = (size_t)nWidth;
    size_t h = (size_t)nHeight;
    if (w > SIZE_MAX / h)
    {
        return false;
    }
    size_t count = w * h;
    if (count > SIZE_MAX / nElemSize)
    {
        return false;
    }
    nOutCount = count;
    return true;
}

/////////////////////////////////////////////////////////////////////////////////////////////
// Processing images stripwise on thread pool
/////////////////////////////////////////////////////////////////////////////////////////////

static void* SampleDown_HQ_Generic_Core(CSize fullTargetSize,
                                        CPoint fullTargetOffset,
                                        CSize clippedTargetSize,
                                        CSize sourceSize,
                                        const void* pPixels,
                                        int nChannels,
                                        double dSharpen,
                                        EFilterType eFilter,
                                        uint8* pTarget);

static void* SampleUp_HQ_Generic_Core(CSize fullTargetSize,
                                      CPoint fullTargetOffset,
                                      CSize clippedTargetSize,
                                      CSize sourceSize,
                                      const void* pPixels,
                                      int nChannels,
                                      uint8* pTarget);

#if defined(JPEGVIEW_USE_HANDWRITTEN_SIMD) && JPEGVIEW_USE_HANDWRITTEN_SIMD
static void* SampleDown_HQ_MMX_SSE_Core(CSize fullTargetSize,
                                        CPoint fullTargetOffset,
                                        CSize clippedTargetSize,
                                        CSize sourceSize,
                                        const void* pIJLPixels,
                                        int nChannels,
                                        double dSharpen,
                                        EFilterType eFilter,
                                        bool bSSE,
                                        uint8* pTarget);

static void* SampleDown_HQ_AVX_Core(CSize fullTargetSize,
                                    CPoint fullTargetOffset,
                                    CSize clippedTargetSize,
                                    CSize sourceSize,
                                    const void* pIJLPixels,
                                    int nChannels,
                                    double dSharpen,
                                    EFilterType eFilter,
                                    uint8* pTarget);

static void* SampleUp_HQ_MMX_SSE_Core(CSize fullTargetSize,
                                      CPoint fullTargetOffset,
                                      CSize clippedTargetSize,
                                      CSize sourceSize,
                                      const void* pIJLPixels,
                                      int nChannels,
                                      bool bSSE,
                                      uint8* pTarget);

static void* SampleUp_HQ_AVX_Core(CSize fullTargetSize,
                                  CPoint fullTargetOffset,
                                  CSize clippedTargetSize,
                                  CSize sourceSize,
                                  const void* pIJLPixels,
                                  int nChannels,
                                  uint8* pTarget);
#endif

static void* ApplyLDC32bpp_Core(CSize fullTargetSize,
                                CPoint fullTargetOffset,
                                CSize dibSize,
                                CSize ldcMapSize,
                                const void* pDIBPixels,
                                const int32* pSatLUTs,
                                const uint8* pLUT,
                                const uint8* pLDCMap,
                                const int32* pMulLUT,
                                uint32* pTarget);

static void GaussFilter16bpp1ChannelX_Core(CSize fullSize,
                                           CPoint offset,
                                           CSize rect,
                                           const FilterKernelBlock& filterX,
                                           const int16* pSourcePixels,
                                           int16* pTargetPixels);

static void GaussFilter16bpp1ChannelY_Core(int nWidth,
                                           int nStartY,
                                           int nSizeY,
                                           const FilterKernelBlock& filterY,
                                           const int16* pSourcePixels,
                                           int16* pTargetPixels);

static void* UnsharpMask_Core(CSize fullSize,
                              CPoint offset,
                              CSize rect,
                              const int32* pSharpenLUT,
                              bool bFitsInt16,
                              const int16* pGrayImage,
                              const int16* pSmoothedGrayImage,
                              const void* pSourcePixels,
                              void* pTargetPixels,
                              int nChannels);

static void* RotateHQ_Core(CPoint targetOffset,
                           CSize targetSize,
                           double dRotation,
                           CSize sourceSize,
                           const void* pSourcePixels,
                           void* pTargetPixels,
                           int nChannels,
                           COLORREF backColor);

static void* TrapezoidHQ_Core(CPoint targetOffset,
                              CSize targetSize,
                              const CTrapezoid& trapezoid,
                              CSize sourceSize,
                              const void* pSourcePixels,
                              void* pTargetPixels,
                              int nChannels,
                              COLORREF backColor);

//---------------------------------------------------------------------------------------------

// Request for upsampling or downsampling
class CRequestUpDownSampling : public CProcessingRequest
{
public:
    CRequestUpDownSampling(const void* pSourcePixels,
                           CSize sourceSize,
                           void* pTargetPixels,
                           CSize fullTargetSize,
                           CPoint fullTargetOffset,
                           CSize clippedTargetSize,
                           int nChannels,
                           double dSharpen,
                           EFilterType eFilter,
                           CBasicProcessing::SIMDArchitecture simd,
                           bool bForceGeneric = false)
        : CProcessingRequest(pSourcePixels,
                             sourceSize,
                             pTargetPixels,
                             fullTargetSize,
                             fullTargetOffset,
                             clippedTargetSize)
    {
        Channels = nChannels;
        Sharpen = dSharpen;
        Filter = eFilter;
        SIMD = simd;
        ForceGeneric = bForceGeneric;
#if defined(JPEGVIEW_USE_HANDWRITTEN_SIMD) && JPEGVIEW_USE_HANDWRITTEN_SIMD
        StripPadding = (!bForceGeneric && simd == CBasicProcessing::AVX2)
                           ? 16
                           : 8;  // important to set for AVX
#else
        StripPadding = 8;
#endif
    }

    virtual bool ProcessStrip(int offsetY, int sizeY)
    {
        uint8* pStripTarget =
            (uint8*)TargetPixels +
            (size_t)ClippedTargetSize.cx * 4 * (size_t)offsetY;
#if defined(JPEGVIEW_USE_HANDWRITTEN_SIMD) && JPEGVIEW_USE_HANDWRITTEN_SIMD
        if (!ForceGeneric)
        {
            if (Filter == Filter_Upsampling_Bicubic)
            {
                if (SIMD == CBasicProcessing::AVX2)
                {
                    return NULL != SampleUp_HQ_AVX_Core(
                                       FullTargetSize,
                                       CPoint(FullTargetOffset.x,
                                              FullTargetOffset.y + offsetY),
                                       CSize(ClippedTargetSize.cx, sizeY),
                                       SourceSize, SourcePixels, Channels,
                                       pStripTarget);
                }
                else
                {
                    return NULL != SampleUp_HQ_MMX_SSE_Core(
                                       FullTargetSize,
                                       CPoint(FullTargetOffset.x,
                                              FullTargetOffset.y + offsetY),
                                       CSize(ClippedTargetSize.cx, sizeY),
                                       SourceSize, SourcePixels, Channels,
                                       SIMD == CBasicProcessing::SSE,
                                       pStripTarget);
                }
            }
            else if (SIMD == CBasicProcessing::AVX2)
            {
                return NULL != SampleDown_HQ_AVX_Core(
                                   FullTargetSize,
                                   CPoint(FullTargetOffset.x,
                                          FullTargetOffset.y + offsetY),
                                   CSize(ClippedTargetSize.cx, sizeY),
                                   SourceSize, SourcePixels, Channels, Sharpen,
                                   Filter, pStripTarget);
            }
            else
            {
                return NULL != SampleDown_HQ_MMX_SSE_Core(
                                   FullTargetSize,
                                   CPoint(FullTargetOffset.x,
                                          FullTargetOffset.y + offsetY),
                                   CSize(ClippedTargetSize.cx, sizeY),
                                   SourceSize, SourcePixels, Channels, Sharpen,
                                   Filter, SIMD == CBasicProcessing::SSE,
                                   pStripTarget);
            }
        }
#endif
        if (Filter == Filter_Upsampling_Bicubic)
        {
            return NULL !=
                   SampleUp_HQ_Generic_Core(
                       FullTargetSize,
                       CPoint(FullTargetOffset.x, FullTargetOffset.y + offsetY),
                       CSize(ClippedTargetSize.cx, sizeY), SourceSize,
                       SourcePixels, Channels, pStripTarget);
        }
        return NULL !=
               SampleDown_HQ_Generic_Core(
                   FullTargetSize,
                   CPoint(FullTargetOffset.x, FullTargetOffset.y + offsetY),
                   CSize(ClippedTargetSize.cx, sizeY), SourceSize, SourcePixels,
                   Channels, Sharpen, Filter, pStripTarget);
    }

    int Channels;
    double Sharpen;
    EFilterType Filter;
    CBasicProcessing::SIMDArchitecture SIMD;
    bool ForceGeneric;
};

class CRequestLDC : public CProcessingRequest
{
public:
    CRequestLDC(const void* pSourcePixels,
                CSize sourceSize,
                void* pTargetPixels,
                CSize fullTargetSize,
                CPoint fullTargetOffset,
                CSize ldcMapSize,
                const int32* pSatLUTs,
                const uint8* pLUT,
                const uint8* pLDCMap,
                const int32* pMulLUT)
        : CProcessingRequest(pSourcePixels,
                             sourceSize,
                             pTargetPixels,
                             fullTargetSize,
                             fullTargetOffset,
                             sourceSize)
    {
        LDCMapSize = ldcMapSize;
        SatLUTs = pSatLUTs;
        LUT = pLUT;
        LDCMap = pLDCMap;
        MulLUT = pMulLUT;
    }

    virtual bool ProcessStrip(int offsetY, int sizeY)
    {
        size_t nPixelOffset = (size_t)ClippedTargetSize.cx * (size_t)offsetY;
        return NULL !=
               ApplyLDC32bpp_Core(
                   FullTargetSize,
                   CPoint(FullTargetOffset.x, FullTargetOffset.y + offsetY),
                   CSize(ClippedTargetSize.cx, sizeY), LDCMapSize,
                   (const uint32*)SourcePixels + nPixelOffset, SatLUTs, LUT,
                   LDCMap, MulLUT, (uint32*)TargetPixels + nPixelOffset);
    }

    CSize LDCMapSize;
    const int32* SatLUTs;
    const uint8* LUT;
    const uint8* LDCMap;
    const int32* MulLUT;
};

class CRequestGaussX : public CProcessingRequest
{
public:
    CRequestGaussX(const int16* pSourcePixels,
                   CSize fullSize,
                   CPoint offset,
                   CSize rect,
                   const FilterKernelBlock& filterX,
                   int16* pTargetPixels)
        : CProcessingRequest(pSourcePixels,
                             fullSize,
                             pTargetPixels,
                             rect,
                             offset,
                             rect),
          FilterX(filterX)
    {
    }

    virtual bool ProcessStrip(int offsetY, int sizeY)
    {
        GaussFilter16bpp1ChannelX_Core(
            SourceSize,
            CPoint(FullTargetOffset.x, FullTargetOffset.y + offsetY),
            CSize(FullTargetSize.cx, sizeY), FilterX,
            (const int16*)SourcePixels,
            (int16*)TargetPixels + (size_t)offsetY * (size_t)FullTargetSize.cx);
        return true;
    }

    const FilterKernelBlock& FilterX;
};

class CRequestGaussY : public CProcessingRequest
{
public:
    CRequestGaussY(const int16* pSourcePixels,
                   CSize rect,
                   const FilterKernelBlock& filterY,
                   int16* pTargetPixels)
        : CProcessingRequest(pSourcePixels,
                             rect,
                             pTargetPixels,
                             rect,
                             CPoint(0, 0),
                             rect),
          FilterY(filterY)
    {
    }

    virtual bool ProcessStrip(int offsetY, int sizeY)
    {
        GaussFilter16bpp1ChannelY_Core(
            FullTargetSize.cx, offsetY, sizeY, FilterY,
            (const int16*)SourcePixels,
            (int16*)TargetPixels + (size_t)offsetY * (size_t)FullTargetSize.cx);
        return true;
    }

    const FilterKernelBlock& FilterY;
};

class CRequestUnsharpMask : public CProcessingRequest
{
public:
    CRequestUnsharpMask(const void* pSourcePixels,
                        CSize fullSize,
                        CPoint offset,
                        CSize rect,
                        const int32* pSharpenLUT,
                        bool bFitsInt16,
                        const int16* pGrayImage,
                        const int16* pSmoothedGrayImage,
                        void* pTargetPixels,
                        int nChannels)
        : CProcessingRequest(pSourcePixels,
                             fullSize,
                             pTargetPixels,
                             rect,
                             offset,
                             rect)
    {
        SharpenLUT = pSharpenLUT;
        FitsInt16 = bFitsInt16;
        GrayImage = pGrayImage;
        SmoothedGrayImage = pSmoothedGrayImage;
        Channels = nChannels;
    }

    virtual bool ProcessStrip(int offsetY, int sizeY)
    {
        return NULL !=
               UnsharpMask_Core(
                   SourceSize,
                   CPoint(FullTargetOffset.x, FullTargetOffset.y + offsetY),
                   CSize(FullTargetSize.cx, sizeY), SharpenLUT, FitsInt16,
                   GrayImage, SmoothedGrayImage, SourcePixels, TargetPixels,
                   Channels);
    }

    const int32* SharpenLUT;
    bool FitsInt16;
    const int16* GrayImage;
    const int16* SmoothedGrayImage;
    int Channels;
};

class CRequestRotate : public CProcessingRequest
{
public:
    CRequestRotate(const void* pSourcePixels,
                   CPoint targetOffset,
                   CSize targetSize,
                   double dRotation,
                   CSize sourceSize,
                   void* pTargetPixels,
                   int nChannels,
                   COLORREF backColor)
        : CProcessingRequest(pSourcePixels,
                             sourceSize,
                             pTargetPixels,
                             targetSize,
                             targetOffset,
                             targetSize)
    {
        Rotation = dRotation;
        Channels = nChannels;
        BackColor = backColor;
    }

    virtual bool ProcessStrip(int offsetY, int sizeY)
    {
        return NULL !=
               RotateHQ_Core(
                   CPoint(FullTargetOffset.x, FullTargetOffset.y + offsetY),
                   CSize(FullTargetSize.cx, sizeY), Rotation, SourceSize,
                   SourcePixels,
                   (uint8*)TargetPixels +
                       (size_t)FullTargetSize.cx * 4 * (size_t)offsetY,
                   Channels, BackColor);
    }

    double Rotation;
    int Channels;
    COLORREF BackColor;
};

class CRequestTrapezoid : public CProcessingRequest
{
public:
    CRequestTrapezoid(const void* pSourcePixels,
                      CPoint targetOffset,
                      CSize targetSize,
                      const CTrapezoid& trapezoid,
                      CSize sourceSize,
                      void* pTargetPixels,
                      int nChannels,
                      COLORREF backColor)
        : CProcessingRequest(pSourcePixels,
                             sourceSize,
                             pTargetPixels,
                             targetSize,
                             targetOffset,
                             targetSize)
    {
        Trapezoid = trapezoid;
        Channels = nChannels;
        BackColor = backColor;
    }

    virtual bool ProcessStrip(int offsetY, int sizeY)
    {
        return NULL !=
               TrapezoidHQ_Core(
                   CPoint(FullTargetOffset.x, FullTargetOffset.y + offsetY),
                   CSize(FullTargetSize.cx, sizeY), Trapezoid, SourceSize,
                   SourcePixels,
                   (uint8*)TargetPixels +
                       (size_t)FullTargetSize.cx * 4 * (size_t)offsetY,
                   Channels, BackColor);
    }

    CTrapezoid Trapezoid;
    int Channels;
    COLORREF BackColor;
};

/////////////////////////////////////////////////////////////////////////////////////////////
// LUT creation for saturation, contrast and brightness and application of LUT
/////////////////////////////////////////////////////////////////////////////////////////////

uint8* CBasicProcessing::CreateSingleChannelLUT(double dContrastEnh,
                                                double dGamma)
{
    dContrastEnh = min(0.5, max(-0.5, dContrastEnh));
    dGamma = min(10.0, max(0.1, dGamma));

    double dX = 0.0;
    double dInc = 1.0 / 255.0;
    double dValue;
    uint8* pLUT = new uint8[256];

    if (dContrastEnh >= 0)
    {
        // we define a piecewise function with quadratic terms on the left and
        // right and a linear term between
        dContrastEnh = dContrastEnh * 0.5;
        double dA = 1.0 / (1 - dContrastEnh);
        double dB = -dA * dContrastEnh / 2;

        double dXs = (0.25 - dB) / dA;
        double dXe = (0.75 - dB) / dA;

        double dAs = (dA * dXs - 0.25) / (dXs * dXs);
        double dBs = dA - 2 * dAs * dXs;

        for (int i = 0; i < 256; i++)
        {
            if (dX < dXs)
            {
                dValue = dAs * dX * dX + dBs * dX;
            }
            else if (dX > dXe)
            {
                dValue =
                    1.0 - (dAs * (1.0 - dX) * (1.0 - dX) + dBs * (1.0 - dX));
            }
            else
            {
                dValue = dA * dX + dB;
            }
            pLUT[i] =
                (uint8)(0.5 + 255 * pow(min(1.0, max(0.0, dValue)), dGamma));
            dX += dInc;
        }
    }
    else
    {
        // define a quadratic piecewise S-curve
        double dFactor = -dContrastEnh * 1.5;
        for (int i = 0; i < 256; i++)
        {
            if (dX < 0.5)
            {
                dValue =
                    dX + dFactor * (0.25 * 0.25 - (dX - 0.25) * (dX - 0.25));
            }
            else
            {
                dValue =
                    dX - dFactor * (0.25 * 0.25 - (dX - 0.75) * (dX - 0.75));
            }
            pLUT[i] =
                (uint8)(0.5 + 255 * pow(min(1.0, max(0.0, dValue)), dGamma));
            dX += dInc;
        }
    }

    return pLUT;
}

int32* CBasicProcessing::CreateColorSaturationLUTs(double dSaturation)
{
    const double cdScaler = 1 << 16;
    int32* pLUTs = new int32[6 * 256];
    for (int i = 0; i < 256; i++)
    {
        pLUTs[i] =
            Helpers::RoundToInt(i * (0.299 + 0.701 * dSaturation) * cdScaler);
        pLUTs[i + 256] =
            Helpers::RoundToInt(i * 0.587 * (1.0 - dSaturation) * cdScaler);
        pLUTs[i + 512] =
            Helpers::RoundToInt(i * 0.114 * (1.0 - dSaturation) * cdScaler);
        pLUTs[i + 768] =
            Helpers::RoundToInt(i * 0.299 * (1.0 - dSaturation) * cdScaler);
        pLUTs[i + 1024] =
            Helpers::RoundToInt(i * (0.587 + 0.413 * dSaturation) * cdScaler);
        pLUTs[i + 1280] =
            Helpers::RoundToInt(i * (0.114 + 0.886 * dSaturation) * cdScaler);
    }

    return pLUTs;
}

int16* CBasicProcessing::Create1Channel16bppGrayscaleImage(
    int nWidth,
    int nHeight,
    const void* pDIBPixels,
    int nChannels)
{
    if (pDIBPixels == NULL || (nChannels != 3 && nChannels != 4))
    {
        return NULL;
    }
    size_t nPixels = 0;
    if (!CalcElementCount(nWidth, nHeight, sizeof(int16), nPixels))
    {
        return NULL;
    }

    int16* pNewImage = new (std::nothrow) int16[nPixels];
    if (pNewImage == NULL)
    {
        return NULL;
    }

    // Fixed-point weights matching round(w * 65536): 0.299, 0.587, 0.114
    const uint32 cWeight0 = 19595u;
    const uint32 cWeight1 = 38470u;
    const uint32 cWeight2 = 7471u;
    if (nChannels == 4)
    {
        const uint32* __restrict pSrc = (const uint32*)pDIBPixels;
        int16* __restrict pTgt = pNewImage;
        for (size_t i = 0; i < nPixels; i++)
        {
            uint32 px = pSrc[i];
            uint32 c0 = px & 0xFFu;
            uint32 c1 = (px >> 8) & 0xFFu;
            uint32 c2 = (px >> 16) & 0xFFu;
            pTgt[i] = (int16)((c0 * cWeight0 + c1 * cWeight1 + c2 * cWeight2 +
                               32767u) >>
                              10);
        }
    }
    else
    {
        const size_t nSrcStride = (size_t)Helpers::DoPadding(nWidth * 3, 4);
        const uint8* pSrcBase = (const uint8*)pDIBPixels;
        for (int j = 0; j < nHeight; j++)
        {
            const uint8* __restrict pSource = pSrcBase + (size_t)j * nSrcStride;
            int16* __restrict pTarget = pNewImage + (size_t)j * (size_t)nWidth;
            for (int i = 0; i < nWidth; i++)
            {
                size_t s = (size_t)i * 3;
                uint32 c0 = pSource[s];
                uint32 c1 = pSource[s + 1];
                uint32 c2 = pSource[s + 2];
                pTarget[i] = (int16)((c0 * cWeight0 + c1 * cWeight1 +
                                      c2 * cWeight2 + 32767u) >>
                                     10);
            }
        }
    }
    return pNewImage;
}

void* CBasicProcessing::Apply3ChannelLUT32bpp(int nWidth,
                                              int nHeight,
                                              const void* pDIBPixels,
                                              const uint8* pLUT)
{
    size_t nPixels = 0;
    if (pDIBPixels == NULL || pLUT == NULL ||
        !CalcElementCount(nWidth, nHeight, sizeof(uint32), nPixels))
    {
        return NULL;
    }

    uint32* pTarget = new (std::nothrow) uint32[nPixels];
    if (pTarget == NULL)
    {
        return NULL;
    }
    const uint32* __restrict pSrc = (const uint32*)pDIBPixels;
    uint32* __restrict pTgt = pTarget;
    const uint8* __restrict pLUTB = pLUT;
    const uint8* __restrict pLUTG = pLUT + 256;
    const uint8* __restrict pLUTR = pLUT + 512;
    for (size_t i = 0; i < nPixels; i++)
    {
        uint32 px = pSrc[i];
        pTgt[i] = (uint32)pLUTB[px & 0xFFu] |
                  ((uint32)pLUTG[(px >> 8) & 0xFFu] << 8) |
                  ((uint32)pLUTR[(px >> 16) & 0xFFu] << 16) | ALPHA_OPAQUE;
    }
    return pTarget;
}

void* CBasicProcessing::ApplySaturationAnd3ChannelLUT32bpp(
    int nWidth,
    int nHeight,
    const void* pDIBPixels,
    const int32* pSatLUTs,
    const uint8* pLUT)
{
    size_t nPixels = 0;
    if (pDIBPixels == NULL || pSatLUTs == NULL || pLUT == NULL ||
        !CalcElementCount(nWidth, nHeight, sizeof(uint32), nPixels))
    {
        return NULL;
    }

    const int32 cnMax = 255 * (1 << 16);
    uint32* pTarget = new (std::nothrow) uint32[nPixels];
    if (pTarget == NULL)
    {
        return NULL;
    }
    const uint32* __restrict pSrc = (const uint32*)pDIBPixels;
    uint32* __restrict pTgt = pTarget;
    const int32* __restrict pSat0 = pSatLUTs;
    const int32* __restrict pSat1 = pSatLUTs + 256;
    const int32* __restrict pSat2 = pSatLUTs + 512;
    const int32* __restrict pSat3 = pSatLUTs + 768;
    const int32* __restrict pSat4 = pSatLUTs + 1024;
    const int32* __restrict pSat5 = pSatLUTs + 1280;
    const uint8* __restrict pLUTB = pLUT;
    const uint8* __restrict pLUTG = pLUT + 256;
    const uint8* __restrict pLUTR = pLUT + 512;
    for (size_t i = 0; i < nPixels; i++)
    {
        uint32 px = pSrc[i];
        uint32 srcB = px & 0xFFu;
        uint32 srcG = (px >> 8) & 0xFFu;
        uint32 srcR = (px >> 16) & 0xFFu;
        int32 g0 = pSat1[srcG];
        int32 b0 = pSat2[srcB];
        int32 r1 = pSat3[srcR];
        int32 nRed = pSat0[srcR] + g0 + b0;
        int32 nGreen = r1 + pSat4[srcG] + b0;
        int32 nBlue = r1 + g0 + pSat5[srcB];
        nBlue = (nBlue < 0) ? 0 : ((nBlue > cnMax) ? cnMax : nBlue);
        nGreen = (nGreen < 0) ? 0 : ((nGreen > cnMax) ? cnMax : nGreen);
        nRed = (nRed < 0) ? 0 : ((nRed > cnMax) ? cnMax : nRed);
        pTgt[i] = (uint32)pLUTB[nBlue >> 16] |
                  ((uint32)pLUTG[nGreen >> 16] << 8) |
                  ((uint32)pLUTR[nRed >> 16] << 16) | ALPHA_OPAQUE;
    }
    return pTarget;
}

// Create the LDC response LUT between black and white points. This LUT makes
// sure that neither black nor white point is altered by the LDC.
static int32* CreateMulLUT(float fBlackPt,
                           float fWhitePt,
                           float fBlackPtSteepness)
{
    const float cfFactor = 0.8f;  // multiplication factor -> Strength of LDC
    const float cfSteepnessBlack =
        0.6f;  // how fast is the full strength reached after black pt
    const float cfSteepnessWhite =
        0.6f;  // how fast is the full strength reached after white pt

    int32* pNewLUT = new int32[256];
    if (fWhitePt <= fBlackPt)
    {
        memset(pNewLUT, 0, 256 * sizeof(int32));
        return pNewLUT;
    }
    fBlackPtSteepness =
        max(0.0f, min(1.0f, (1.0f - 0.98f * fBlackPtSteepness)));
    float fMid = (fBlackPt + fWhitePt) / 2;
    float fEndSlopeB = fBlackPt + cfSteepnessBlack * (fMid - fBlackPt);
    float fEndSlopeW = fWhitePt - cfSteepnessWhite * (fWhitePt - fMid);
    for (int i = 0; i < 256; i++)
    {
        int nLUTValue;
        float f = i * (1.0f / 255.0f);
        if (f < fBlackPt)
        {
            nLUTValue = 0;
        }
        else if (f >= fWhitePt)
        {
            nLUTValue = 0;
        }
        else
        {
            if (f < fEndSlopeB)
            {
                float fValue = (f - fBlackPt) / (fEndSlopeB - fBlackPt);
                nLUTValue =
                    (int)(cfFactor * 16384 * powf(fValue, fBlackPtSteepness) +
                          0.5f);
            }
            else if (f > fEndSlopeW)
            {
                nLUTValue = (int)(cfFactor * 16384 *
                                      (1.0f - (f - fEndSlopeW) /
                                                  (fWhitePt - fEndSlopeW)) +
                                  0.5f);
            }
            else
            {
                nLUTValue = (int)(cfFactor * 16384 + 0.5f);
            }
        }
        pNewLUT[i] = (int32)nLUTValue;
    }
    return pNewLUT;
}

static void ApplyLDCTileNoSat(const uint32* __restrict pSrc,
                              uint32* __restrict pTgt,
                              const int32* __restrict pMaskBuf,
                              const uint8* __restrict pLUTB,
                              const uint8* __restrict pLUTG,
                              const uint8* __restrict pLUTR,
                              const int32* __restrict pMulLUT,
                              int nCount)
{
    int k = 0;
#if defined(JPEGVIEW_USE_HANDWRITTEN_SIMD) && JPEGVIEW_USE_HANDWRITTEN_SIMD && \
    (defined(_M_AMD64) || defined(_M_X64))
    const __m128i alphaMask = _mm_set1_epi32((int)ALPHA_OPAQUE);
    for (; k + 4 <= nCount; k += 4)
    {
        uint32 px0 = pSrc[k];
        uint32 px1 = pSrc[k + 1];
        uint32 px2 = pSrc[k + 2];
        uint32 px3 = pSrc[k + 3];
        int16 b0 = pLUTB[px0 & 0xFFu];
        int16 g0 = pLUTG[(px0 >> 8) & 0xFFu];
        int16 r0 = pLUTR[(px0 >> 16) & 0xFFu];
        int16 b1 = pLUTB[px1 & 0xFFu];
        int16 g1 = pLUTG[(px1 >> 8) & 0xFFu];
        int16 r1 = pLUTR[(px1 >> 16) & 0xFFu];
        int16 b2 = pLUTB[px2 & 0xFFu];
        int16 g2 = pLUTG[(px2 >> 8) & 0xFFu];
        int16 r2 = pLUTR[(px2 >> 16) & 0xFFu];
        int16 b3 = pLUTB[px3 & 0xFFu];
        int16 g3 = pLUTG[(px3 >> 8) & 0xFFu];
        int16 r3 = pLUTR[(px3 >> 16) & 0xFFu];

        __m128i bgr01 = _mm_set_epi16(0, r1, g1, b1, 0, r0, g0, b0);
        __m128i bgr23 = _mm_set_epi16(0, r3, g3, b3, 0, r2, g2, b2);
        __m128i mul01 = _mm_set_epi16(0, (int16)pMulLUT[r1], (int16)pMulLUT[g1],
                                      (int16)pMulLUT[b1], 0, (int16)pMulLUT[r0],
                                      (int16)pMulLUT[g0], (int16)pMulLUT[b0]);
        __m128i mul23 = _mm_set_epi16(0, (int16)pMulLUT[r3], (int16)pMulLUT[g3],
                                      (int16)pMulLUT[b3], 0, (int16)pMulLUT[r2],
                                      (int16)pMulLUT[g2], (int16)pMulLUT[b2]);
        int16 m0 = (int16)pMaskBuf[k];
        int16 m1 = (int16)pMaskBuf[k + 1];
        int16 m2 = (int16)pMaskBuf[k + 2];
        int16 m3 = (int16)pMaskBuf[k + 3];
        __m128i mask01 = _mm_set_epi16(0, m1, m1, m1, 0, m0, m0, m0);
        __m128i mask23 = _mm_set_epi16(0, m3, m3, m3, 0, m2, m2, m2);

        __m128i lo01 = _mm_mullo_epi16(mul01, mask01);
        __m128i hi01 = _mm_mulhi_epi16(mul01, mask01);
        __m128i d01 =
            _mm_or_si128(_mm_slli_epi16(hi01, 2), _mm_srli_epi16(lo01, 14));
        __m128i lo23 = _mm_mullo_epi16(mul23, mask23);
        __m128i hi23 = _mm_mulhi_epi16(mul23, mask23);
        __m128i d23 =
            _mm_or_si128(_mm_slli_epi16(hi23, 2), _mm_srli_epi16(lo23, 14));

        __m128i res01 = _mm_add_epi16(bgr01, d01);
        __m128i res23 = _mm_add_epi16(bgr23, d23);
        __m128i packed =
            _mm_or_si128(_mm_packus_epi16(res01, res23), alphaMask);
        _mm_storeu_si128((__m128i*)(pTgt + k), packed);
    }
#else
    int32 bBuf[64], gBuf[64], rBuf[64];
    int32 mbBuf[64], mgBuf[64], mrBuf[64];
    for (int i = 0; i < nCount; i++)
    {
        uint32 px = pSrc[i];
        int32 b = pLUTB[px & 0xFFu];
        int32 g = pLUTG[(px >> 8) & 0xFFu];
        int32 r = pLUTR[(px >> 16) & 0xFFu];
        bBuf[i] = b;
        gBuf[i] = g;
        rBuf[i] = r;
        mbBuf[i] = pMulLUT[b];
        mgBuf[i] = pMulLUT[g];
        mrBuf[i] = pMulLUT[r];
    }
    for (int i = 0; i < nCount; i++)
    {
        int32 v = bBuf[i] + ((pMaskBuf[i] * mbBuf[i]) >> 14);
        if (v < 0)
        {
            v = 0;
        }
        if (v > 255)
        {
            v = 255;
        }
        bBuf[i] = v;
    }
    for (int i = 0; i < nCount; i++)
    {
        int32 v = gBuf[i] + ((pMaskBuf[i] * mgBuf[i]) >> 14);
        if (v < 0)
        {
            v = 0;
        }
        if (v > 255)
        {
            v = 255;
        }
        gBuf[i] = v;
    }
    for (int i = 0; i < nCount; i++)
    {
        int32 v = rBuf[i] + ((pMaskBuf[i] * mrBuf[i]) >> 14);
        if (v < 0)
        {
            v = 0;
        }
        if (v > 255)
        {
            v = 255;
        }
        rBuf[i] = v;
    }
    for (int i = 0; i < nCount; i++)
    {
        pTgt[i] = (uint32)bBuf[i] | ((uint32)gBuf[i] << 8) |
                  ((uint32)rBuf[i] << 16) | ALPHA_OPAQUE;
    }
    k = nCount;
#endif
    for (; k < nCount; k++)
    {
        uint32 px = pSrc[k];
        int32 m = pMaskBuf[k];
        int32 b = pLUTB[px & 0xFFu];
        b = b + ((m * pMulLUT[b]) >> 14);
        int32 g = pLUTG[(px >> 8) & 0xFFu];
        g = g + ((m * pMulLUT[g]) >> 14);
        int32 r = pLUTR[(px >> 16) & 0xFFu];
        r = r + ((m * pMulLUT[r]) >> 14);
        b = (b < 0) ? 0 : ((b > 255) ? 255 : b);
        g = (g < 0) ? 0 : ((g > 255) ? 255 : g);
        r = (r < 0) ? 0 : ((r > 255) ? 255 : r);
        pTgt[k] =
            (uint32)b | ((uint32)g << 8) | ((uint32)r << 16) | ALPHA_OPAQUE;
    }
}

void* ApplyLDC32bpp_Core(CSize fullTargetSize,
                         CPoint fullTargetOffset,
                         CSize dibSize,
                         CSize ldcMapSize,
                         const void* pDIBPixels,
                         const int32* pSatLUTs,
                         const uint8* pLUT,
                         const uint8* pLDCMap,
                         const int32* pMulLUT,
                         uint32* pTarget)
{
    uint32 nIncXRaw =
        (uint32)(((unsigned __int64)65536 * (uint32)(ldcMapSize.cx - 1)) /
                 (uint32)(fullTargetSize.cx - 1));
    uint32 nIncYRaw =
        (uint32)(((unsigned __int64)65536 * (uint32)(ldcMapSize.cy - 1)) /
                 (uint32)(fullTargetSize.cy - 1));
    uint32 nIncrementX = (nIncXRaw > 0) ? (nIncXRaw - 1) : 0;
    uint32 nIncrementY = (nIncYRaw > 0) ? (nIncYRaw - 1) : 0;

    uint32 nCurY = (uint32)fullTargetOffset.y * nIncrementY;
    uint32 nStartX = (uint32)fullTargetOffset.x * nIncrementX;
    uint32 nMaxMapX = (uint32)(ldcMapSize.cx - 2);
    uint32 nMaxMapY = (uint32)(ldcMapSize.cy - 2);

    const int32 cnMax = 255 * (1 << 16);
    const uint8* __restrict pLUTB = pLUT;
    const uint8* __restrict pLUTG = pLUT + 256;
    const uint8* __restrict pLUTR = pLUT + 512;

    int16 vRowStack[1024];
    int16* pVRowHeap = NULL;
    int16* __restrict pVRow = vRowStack;
    if (ldcMapSize.cx > 1024)
    {
        pVRowHeap = new (std::nothrow) int16[ldcMapSize.cx];
        if (pVRowHeap == NULL)
        {
            return NULL;
        }
        pVRow = pVRowHeap;
    }

    const uint32* pSrc = (const uint32*)pDIBPixels;
    uint32* pTgt = pTarget;
    const int cTile = 64;
    int32 maskBuf[cTile];

    for (int j = 0; j < dibSize.cy; j++)
    {
        uint32 nCurYTrunc = min(nCurY >> 16, nMaxMapY);
        int32 nCurYFrac = (int32)(nCurY & 0xFFFFu);
        const uint8* __restrict pRowTop =
            pLDCMap + (size_t)ldcMapSize.cx * (size_t)nCurYTrunc;
        const uint8* __restrict pRowBot = pRowTop + ldcMapSize.cx;
        // Vertically interpolate the narrow LDC map row once per output
        // scanline
        for (int m = 0; m < ldcMapSize.cx; m++)
        {
            int32 top = pRowTop[m];
            int32 bot = pRowBot[m];
            pVRow[m] = (int16)(((nCurYFrac * (bot - top)) >> 16) + top);
        }

        uint32 nCurX = nStartX;
        if (pSatLUTs == NULL)
        {
            for (int i = 0; i < dibSize.cx; i += cTile)
            {
                int count = min(cTile, dibSize.cx - i);
                for (int k = 0; k < count; k++)
                {
                    uint32 nCurXTrunc = min(nCurX >> 16, nMaxMapX);
                    int32 nCurXFrac = (int32)(nCurX & 0xFFFFu);
                    int32 nLeft = pVRow[nCurXTrunc];
                    int32 nRight = pVRow[nCurXTrunc + 1];
                    maskBuf[k] =
                        ((nCurXFrac * (nRight - nLeft)) >> 16) + nLeft - 127;
                    nCurX += nIncrementX;
                }
                ApplyLDCTileNoSat(pSrc + i, pTgt + i, maskBuf, pLUTB, pLUTG,
                                  pLUTR, pMulLUT, count);
            }
        }
        else
        {
            const int32* __restrict pSat0 = pSatLUTs;
            const int32* __restrict pSat1 = pSatLUTs + 256;
            const int32* __restrict pSat2 = pSatLUTs + 512;
            const int32* __restrict pSat3 = pSatLUTs + 768;
            const int32* __restrict pSat4 = pSatLUTs + 1024;
            const int32* __restrict pSat5 = pSatLUTs + 1280;
            const uint32* __restrict pRowSrc = pSrc;
            uint32* __restrict pRowTgt = pTgt;
            for (int i = 0; i < dibSize.cx; i++)
            {
                uint32 nCurXTrunc = min(nCurX >> 16, nMaxMapX);
                int32 nCurXFrac = (int32)(nCurX & 0xFFFFu);
                int32 nLeft = pVRow[nCurXTrunc];
                int32 nRight = pVRow[nCurXTrunc + 1];
                int32 nMaskValue =
                    ((nCurXFrac * (nRight - nLeft)) >> 16) + nLeft - 127;

                uint32 px = pRowSrc[i];
                uint32 srcB = px & 0xFFu;
                uint32 srcG = (px >> 8) & 0xFFu;
                uint32 srcR = (px >> 16) & 0xFFu;
                int32 g0 = pSat1[srcG];
                int32 b0 = pSat2[srcB];
                int32 r1 = pSat3[srcR];
                int32 nRed = pSat0[srcR] + g0 + b0;
                int32 nGreen = r1 + pSat4[srcG] + b0;
                int32 nBlue = r1 + g0 + pSat5[srcB];
                nBlue = (nBlue < 0) ? 0 : ((nBlue > cnMax) ? cnMax : nBlue);
                nGreen = (nGreen < 0) ? 0 : ((nGreen > cnMax) ? cnMax : nGreen);
                nRed = (nRed < 0) ? 0 : ((nRed > cnMax) ? cnMax : nRed);
                nBlue = pLUTB[nBlue >> 16];
                nBlue = nBlue + ((nMaskValue * pMulLUT[nBlue]) >> 14);
                nGreen = pLUTG[nGreen >> 16];
                nGreen = nGreen + ((nMaskValue * pMulLUT[nGreen]) >> 14);
                nRed = pLUTR[nRed >> 16];
                nRed = nRed + ((nMaskValue * pMulLUT[nRed]) >> 14);
                nBlue = (nBlue < 0) ? 0 : ((nBlue > 255) ? 255 : nBlue);
                nGreen = (nGreen < 0) ? 0 : ((nGreen > 255) ? 255 : nGreen);
                nRed = (nRed < 0) ? 0 : ((nRed > 255) ? 255 : nRed);

                pRowTgt[i] = (uint32)nBlue | ((uint32)nGreen << 8) |
                             ((uint32)nRed << 16) | ALPHA_OPAQUE;
                nCurX += nIncrementX;
            }
        }
        pSrc += dibSize.cx;
        pTgt += dibSize.cx;
        nCurY += nIncrementY;
    }
    delete[] pVRowHeap;
    return pTarget;
}

void* CBasicProcessing::ApplyLDC32bpp(CSize fullTargetSize,
                                      CPoint fullTargetOffset,
                                      CSize clippedTargetSize,
                                      CSize ldcMapSize,
                                      const void* pDIBPixels,
                                      const int32* pSatLUTs,
                                      const uint8* pLUT,
                                      const uint8* pLDCMap,
                                      float fBlackPt,
                                      float fWhitePt,
                                      float fBlackPtSteepness)
{
    if (pDIBPixels == NULL || pLUT == NULL || pLDCMap == NULL)
    {
        return NULL;
    }
    if (fullTargetSize.cx <= 2 || fullTargetSize.cy <= 2 || ldcMapSize.cx < 2 ||
        ldcMapSize.cy < 2)
    {
        // cannot apply to tiny images or tiny LDC maps
        if (pSatLUTs != NULL)
        {
            return ApplySaturationAnd3ChannelLUT32bpp(
                clippedTargetSize.cx, clippedTargetSize.cy, pDIBPixels,
                pSatLUTs, pLUT);
        }
        return Apply3ChannelLUT32bpp(clippedTargetSize.cx, clippedTargetSize.cy,
                                     pDIBPixels, pLUT);
    }
    size_t nPixels = 0;
    if (fullTargetOffset.x < 0 || fullTargetOffset.y < 0 ||
        !CalcElementCount(clippedTargetSize.cx, clippedTargetSize.cy,
                          sizeof(uint32), nPixels))
    {
        return NULL;
    }

    uint32* pTarget = new (std::nothrow) uint32[nPixels];
    if (pTarget == NULL)
    {
        return NULL;
    }
    const int32* pMulLUT = CreateMulLUT(fBlackPt, fWhitePt, fBlackPtSteepness);
    CProcessingThreadPool& threadPool = CProcessingThreadPool::This();
    CRequestLDC request(pDIBPixels, clippedTargetSize, pTarget, fullTargetSize,
                        fullTargetOffset, ldcMapSize, pSatLUTs, pLUT, pLDCMap,
                        pMulLUT);
    bool bSuccess = threadPool.Process(&request);
    delete[] pMulLUT;

    if (!bSuccess)
    {
        delete[] pTarget;
        return NULL;
    }
    return pTarget;
}

/////////////////////////////////////////////////////////////////////////////////////////////
// Dimming of part of image and drawing of rectangles
/////////////////////////////////////////////////////////////////////////////////////////////

void CBasicProcessing::DimRectangle32bpp(int nWidth,
                                         int nHeight,
                                         void* pDIBPixels,
                                         CRect rect,
                                         float fDimValue)
{
    CRect rectTarget;
    rectTarget.IntersectRect(CRect(0, 0, nWidth, nHeight), rect);
    if (pDIBPixels == NULL || rectTarget.IsRectEmpty())
    {
        return;
    }
    uint8 alphaLUT[256];
    int nFactor = (int)(fDimValue * 65536 + 0.5f);
    for (int a = 0; a < 256; a++)
    {
        alphaLUT[a] = (uint8)(a * nFactor >> 16);
    }

    uint32* pSrc = (uint32*)pDIBPixels +
                   (size_t)rectTarget.top * (size_t)nWidth + rectTarget.left;
    for (int j = 0; j < rectTarget.Height(); j++)
    {
        uint32* pLine = pSrc;
        for (int i = 0; i < rectTarget.Width(); i++)
        {
            uint32 nPixel = *pLine;
            *pLine++ = alphaLUT[nPixel & 0xFF] +
                       256 * alphaLUT[(nPixel >> 8) & 0xFF] +
                       65536 * alphaLUT[(nPixel >> 16) & 0xFF] + ALPHA_OPAQUE;
        }
        pSrc += nWidth;
    }
}

void CBasicProcessing::FillRectangle32bpp(int nWidth,
                                          int nHeight,
                                          void* pDIBPixels,
                                          CRect rect,
                                          COLORREF color)
{
    CRect rectTarget;
    rectTarget.IntersectRect(CRect(0, 0, nWidth, nHeight), rect);
    if (pDIBPixels == NULL || rectTarget.IsRectEmpty())
    {
        return;
    }

    color = color | ALPHA_OPAQUE;
    uint32* pSrc = (uint32*)pDIBPixels +
                   (size_t)rectTarget.top * (size_t)nWidth + rectTarget.left;
    for (int j = 0; j < rectTarget.Height(); j++)
    {
        uint32* pLine = pSrc;
        for (int i = 0; i < rectTarget.Width(); i++)
        {
            *pLine++ = color;
        }
        pSrc += nWidth;
    }
}

/////////////////////////////////////////////////////////////////////////////////////////////
// Conversion and rotation methods
/////////////////////////////////////////////////////////////////////////////////////////////

// Rotate a block of a 32 bit DIB from source to target by 90 or 270 degrees
static void RotateBlock32bpp(const uint32* pSrc,
                             uint32* pTgt,
                             int nWidth,
                             int nHeight,
                             int nXStart,
                             int nYStart,
                             int nBlockWidth,
                             int nBlockHeight,
                             bool bCW)
{
    ptrdiff_t nIncTargetLine = nHeight;
    ptrdiff_t nIncSource = nWidth - nBlockWidth;
    const uint32* pSource = pSrc + (size_t)nWidth * (size_t)nYStart + nXStart;
    uint32* pTarget =
        bCW ? pTgt + (size_t)nHeight * (size_t)nXStart + (nHeight - 1 - nYStart)
            : pTgt + (size_t)nHeight * (size_t)(nWidth - 1 - nXStart) + nYStart;
    uint32* pStartYPtr = pTarget;
    if (!bCW)
    {
        nIncTargetLine = -nIncTargetLine;
    }
    int nIncStartYPtr = bCW ? -1 : +1;

    for (int i = 0; i < nBlockHeight; i++)
    {
        for (int j = 0; j < nBlockWidth; j++)
        {
            *pTarget = *pSource;
            pTarget += nIncTargetLine;
            pSource++;
        }
        pStartYPtr += nIncStartYPtr;
        pTarget = pStartYPtr;
        pSource += nIncSource;
    }
}

// 180 degrees rotation
static void* Rotate32bpp180(int nWidth, int nHeight, const void* pDIBPixels)
{
    size_t nPixels = 0;
    if (!CalcElementCount(nWidth, nHeight, sizeof(uint32), nPixels))
    {
        return NULL;
    }
    uint32* pTarget = new (std::nothrow) uint32[nPixels];
    if (pTarget == NULL)
    {
        return NULL;
    }
    const uint32* pSource = (const uint32*)pDIBPixels;
    for (int i = 0; i < nHeight; i++)
    {
        uint32* pTgt =
            pTarget + (size_t)nWidth * (size_t)(nHeight - 1 - i) + (nWidth - 1);
        const uint32* pSrc = pSource + (size_t)nWidth * (size_t)i;
        for (int j = 0; j < nWidth; j++)
        {
            *pTgt = *pSrc;
            pTgt -= 1;
            pSrc += 1;
        }
    }
    return pTarget;
}

void* CBasicProcessing::Rotate32bpp(int nWidth,
                                    int nHeight,
                                    const void* pDIBPixels,
                                    int nRotationAngleCW)
{
    if (pDIBPixels == NULL || nWidth <= 0 || nHeight <= 0)
    {
        return NULL;
    }
    if (nRotationAngleCW != 90 && nRotationAngleCW != 180 &&
        nRotationAngleCW != 270)
    {
        return NULL;  // not allowed
    }
    else if (nRotationAngleCW == 180)
    {
        return Rotate32bpp180(nWidth, nHeight, pDIBPixels);
    }

    size_t nPixels = 0;
    if (!CalcElementCount(nWidth, nHeight, sizeof(uint32), nPixels))
    {
        return NULL;
    }
    uint32* pTarget = new (std::nothrow) uint32[nPixels];
    if (pTarget == NULL)
    {
        return NULL;
    }
    const uint32* pSource = (const uint32*)pDIBPixels;

    const int cnBlockSize = 32;
    int nX = 0, nY = 0;
    while (nY < nHeight)
    {
        nX = 0;
        while (nX < nWidth)
        {
            RotateBlock32bpp(pSource, pTarget, nWidth, nHeight, nX, nY,
                             min(cnBlockSize, nWidth - nX),
                             min(cnBlockSize, nHeight - nY),
                             nRotationAngleCW == 90);
            nX += cnBlockSize;
        }
        nY += cnBlockSize;
    }

    return pTarget;
}

void* CBasicProcessing::Mirror32bpp(int nWidth,
                                    int nHeight,
                                    const void* pDIBPixels,
                                    bool bHorizontally)
{
    return bHorizontally
               ? CBasicProcessing::MirrorH32bpp(nWidth, nHeight, pDIBPixels)
               : CBasicProcessing::MirrorV32bpp(nWidth, nHeight, pDIBPixels);
}

void* CBasicProcessing::MirrorH32bpp(int nWidth,
                                     int nHeight,
                                     const void* pDIBPixels)
{
    size_t nPixels = 0;
    if (pDIBPixels == NULL ||
        !CalcElementCount(nWidth, nHeight, sizeof(uint32), nPixels))
    {
        return NULL;
    }
    uint32* pTarget = new (std::nothrow) uint32[nPixels];
    if (pTarget == NULL)
    {
        return NULL;
    }
    uint32* pTgt = pTarget;
    for (int j = 0; j < nHeight; j++)
    {
        const uint32* pSource =
            (const uint32*)pDIBPixels + (size_t)(j + 1) * (size_t)nWidth - 1;
        for (int i = 0; i < nWidth; i++)
        {
            *pTgt = *pSource;
            pTgt++;
            pSource--;
        }
    }
    return pTarget;
}

void* CBasicProcessing::MirrorV32bpp(int nWidth,
                                     int nHeight,
                                     const void* pDIBPixels)
{
    size_t nPixels = 0;
    if (pDIBPixels == NULL ||
        !CalcElementCount(nWidth, nHeight, sizeof(uint32), nPixels))
    {
        return NULL;
    }
    uint32* pTarget = new (std::nothrow) uint32[nPixels];
    if (pTarget == NULL)
    {
        return NULL;
    }
    uint32* pTgt = pTarget;
    for (int j = 0; j < nHeight; j++)
    {
        const uint32* pSource = (const uint32*)pDIBPixels +
                                (size_t)(nHeight - 1 - j) * (size_t)nWidth;
        for (int i = 0; i < nWidth; i++)
        {
            *pTgt = *pSource;
            pTgt++;
            pSource++;
        }
    }
    return pTarget;
}

void CBasicProcessing::MirrorVInplace(int /*nWidth*/,
                                      int nHeight,
                                      int nStride,
                                      void* pDIBPixels)
{
    if (pDIBPixels == NULL || nHeight <= 1 || nStride <= 0)
    {
        return;
    }
    for (int j = 0; j < (nHeight >> 1); j++)
    {
        if ((nStride & 3) == 0)
        {
            int nPixelsPerStride = nStride >> 2;
            uint32* pSource =
                (uint32*)pDIBPixels +
                (size_t)(nHeight - 1 - j) * (size_t)nPixelsPerStride;
            uint32* pTgt =
                (uint32*)pDIBPixels + (size_t)j * (size_t)nPixelsPerStride;
            for (int i = 0; i < nPixelsPerStride; i++)
            {
                uint32 t = *pTgt;
                *pTgt = *pSource;
                *pSource = t;
                pTgt++;
                pSource++;
            }
        }
        else
        {
            uint8* pSource = (uint8*)pDIBPixels +
                             (size_t)(nHeight - 1 - j) * (size_t)nStride;
            uint8* pTgt = (uint8*)pDIBPixels + (size_t)j * (size_t)nStride;
            for (int i = 0; i < nStride; i++)
            {
                uint8 t = *pTgt;
                *pTgt = *pSource;
                *pSource = t;
                pTgt++;
                pSource++;
            }
        }
    }
}

void* CBasicProcessing::Convert8bppTo32bppDIB(int nWidth,
                                              int nHeight,
                                              const void* pDIBPixels,
                                              const uint8* pPalette)
{
    size_t nPixels = 0;
    if (pDIBPixels == NULL || pPalette == NULL ||
        !CalcElementCount(nWidth, nHeight, sizeof(uint32), nPixels))
    {
        return NULL;
    }
    int nPaddedWidthS = Helpers::DoPadding(nWidth, 4);
    int nPadS = nPaddedWidthS - nWidth;
    uint32* pNewDIB = new (std::nothrow) uint32[nPixels];
    if (pNewDIB == NULL)
    {
        return NULL;
    }
    uint32* pTargetDIB = pNewDIB;
    const uint8* pSourceDIB = (const uint8*)pDIBPixels;
    for (int j = 0; j < nHeight; j++)
    {
        for (int i = 0; i < nWidth; i++)
        {
            *pTargetDIB++ = pPalette[4 * *pSourceDIB] +
                            pPalette[4 * *pSourceDIB + 1] * 256 +
                            pPalette[4 * *pSourceDIB + 2] * 65536 +
                            ALPHA_OPAQUE;
            pSourceDIB++;
        }
        pSourceDIB += nPadS;
    }
    return pNewDIB;
}

void CBasicProcessing::Convert32bppTo24bppDIB(int nWidth,
                                              int nHeight,
                                              void* pDIBTarget,
                                              const void* pDIBSource,
                                              bool bFlip)
{
    if (pDIBTarget == NULL || pDIBSource == NULL || nWidth <= 0 || nHeight <= 0)
    {
        return;
    }
    const size_t nPaddedWidth = (size_t)Helpers::DoPadding(nWidth * 3, 4);
    uint8* pTargetBase = (uint8*)pDIBTarget;
    const uint32* pSourceBase = (const uint32*)pDIBSource;
    for (int j = 0; j < nHeight; j++)
    {
        const uint32* __restrict pSrcRow =
            pSourceBase +
            (size_t)(bFlip ? (nHeight - 1 - j) : j) * (size_t)nWidth;
        uint8* __restrict pDstRow = pTargetBase + (size_t)j * nPaddedWidth;
        for (int i = 0; i < nWidth; i++)
        {
            uint32 px = pSrcRow[i];
            size_t d = (size_t)i * 3;
            pDstRow[d] = (uint8)(px & 0xFFu);
            pDstRow[d + 1] = (uint8)((px >> 8) & 0xFFu);
            pDstRow[d + 2] = (uint8)((px >> 16) & 0xFFu);
        }
    }
}

void* CBasicProcessing::Convert1To4Channels(int nWidth,
                                            int nHeight,
                                            const void* pPixels)
{
    size_t nPixels = 0;
    if (pPixels == NULL ||
        !CalcElementCount(nWidth, nHeight, sizeof(uint32), nPixels))
    {
        return NULL;
    }
    const size_t nSrcStride = (size_t)Helpers::DoPadding(nWidth, 4);
    uint32* pNewDIB = new (std::nothrow) uint32[nPixels];
    if (pNewDIB == NULL)
    {
        return NULL;
    }
    const uint8* pSrcBase = (const uint8*)pPixels;
    for (int j = 0; j < nHeight; j++)
    {
        const uint8* __restrict pSource = pSrcBase + (size_t)j * nSrcStride;
        uint32* __restrict pTarget = pNewDIB + (size_t)j * (size_t)nWidth;
        for (int i = 0; i < nWidth; i++)
        {
            pTarget[i] = (uint32)pSource[i] * 0x00010101u | ALPHA_OPAQUE;
        }
    }
    return pNewDIB;
}

void* CBasicProcessing::Convert16bppGrayTo32bppDIB(int nWidth,
                                                   int nHeight,
                                                   const int16* pPixels)
{
    size_t nPixels = 0;
    if (pPixels == NULL ||
        !CalcElementCount(nWidth, nHeight, sizeof(uint32), nPixels))
    {
        return NULL;
    }
    uint32* pNewDIB = new (std::nothrow) uint32[nPixels];
    if (pNewDIB == NULL)
    {
        return NULL;
    }
    uint32* __restrict pTarget = pNewDIB;
    const int16* __restrict pSource = pPixels;
    for (size_t i = 0; i < nPixels; i++)
    {
        uint32 v = (uint32)(pSource[i] >> 6) & 0xFFu;  // from 14 to 8 bits
        pTarget[i] = v * 0x00010101u | ALPHA_OPAQUE;
    }
    return pNewDIB;
}

void* CBasicProcessing::Convert3To4Channels(int nWidth,
                                            int nHeight,
                                            const void* pIJLPixels)
{
    size_t nPixels = 0;
    if (pIJLPixels == NULL ||
        !CalcElementCount(nWidth, nHeight, sizeof(uint32), nPixels))
    {
        return NULL;
    }
    const size_t nSrcStride = (size_t)Helpers::DoPadding(nWidth * 3, 4);
    uint32* pNewDIB = new (std::nothrow) uint32[nPixels];
    if (pNewDIB == NULL)
    {
        return NULL;
    }
    const uint8* pSrcBase = (const uint8*)pIJLPixels;
    for (int j = 0; j < nHeight; j++)
    {
        const uint8* __restrict pSource = pSrcBase + (size_t)j * nSrcStride;
        uint32* __restrict pTarget = pNewDIB + (size_t)j * (size_t)nWidth;
        for (int i = 0; i < nWidth; i++)
        {
            size_t s = (size_t)i * 3;
            pTarget[i] = (uint32)pSource[s] | ((uint32)pSource[s + 1] << 8) |
                         ((uint32)pSource[s + 2] << 16) | ALPHA_OPAQUE;
        }
    }
    return pNewDIB;
}

void* CBasicProcessing::ConvertGdiplus32bppRGB(int nWidth,
                                               int nHeight,
                                               int nStride,
                                               const void* pGdiplusPixels)
{
    size_t nPixels = 0;
    if (pGdiplusPixels == NULL ||
        !CalcElementCount(nWidth, nHeight, sizeof(uint32), nPixels) ||
        (long long)nWidth * 4 > llabs((long long)nStride))
    {
        return NULL;
    }
    uint32* pNewDIB = new (std::nothrow) uint32[nPixels];
    if (pNewDIB == NULL)
    {
        return NULL;
    }
    uint32* pTgt = pNewDIB;
    const uint8* pSrc = (const uint8*)pGdiplusPixels;
    for (int j = 0; j < nHeight; j++)
    {
        const uint32* __restrict pSrcRow = (const uint32*)pSrc;
        uint32* __restrict pTgtRow = pTgt;
        for (int i = 0; i < nWidth; i++)
        {
            pTgtRow[i] = pSrcRow[i] | ALPHA_OPAQUE;
        }
        pTgt += nWidth;
        pSrc += nStride;
    }
    return pNewDIB;
}

void* CBasicProcessing::CopyRect32bpp(void* pTarget,
                                      const void* pSource,
                                      CSize targetSize,
                                      CRect targetRect,
                                      CSize sourceSize,
                                      CRect sourceRect)
{
    if (pSource == NULL || sourceRect.Size() != targetRect.Size() ||
        sourceSize.cx <= 0 || sourceSize.cy <= 0 || targetSize.cx <= 0 ||
        targetSize.cy <= 0 || sourceRect.left > sourceRect.right ||
        sourceRect.top > sourceRect.bottom || sourceRect.left < 0 ||
        sourceRect.right > sourceSize.cx || sourceRect.top < 0 ||
        sourceRect.bottom > sourceSize.cy || targetRect.left < 0 ||
        targetRect.right > targetSize.cx || targetRect.top < 0 ||
        targetRect.bottom > targetSize.cy)
    {
        return NULL;
    }
    const uint32* pSourceDIB = (const uint32*)pSource;
    uint32* pTargetDIB = (uint32*)pTarget;
    if (pTargetDIB == NULL)
    {
        size_t nPixels = 0;
        if (!CalcElementCount(targetSize.cx, targetSize.cy, sizeof(uint32),
                              nPixels))
        {
            return NULL;
        }
        pTargetDIB = new (std::nothrow) uint32[nPixels];
        if (pTargetDIB == NULL)
        {
            return NULL;
        }
        pTarget = pTargetDIB;
    }

    pTargetDIB +=
        (size_t)targetRect.top * (size_t)targetSize.cx + targetRect.left;
    pSourceDIB +=
        (size_t)sourceRect.top * (size_t)sourceSize.cx + sourceRect.left;
    for (int y = 0; y < sourceRect.Height(); y++)
    {
        memcpy(pTargetDIB, pSourceDIB,
               (size_t)sourceRect.Width() * sizeof(uint32));
        pTargetDIB += targetSize.cx;
        pSourceDIB += sourceSize.cx;
    }

    return pTarget;
}

void* CBasicProcessing::Crop32bpp(int nWidth,
                                  int nHeight,
                                  const void* pDIBPixels,
                                  CRect cropRect)
{
    if (pDIBPixels == NULL || nWidth <= 0 || nHeight <= 0 ||
        cropRect.Width() <= 0 || cropRect.Height() <= 0)
    {
        return NULL;
    }

    return CopyRect32bpp(NULL, pDIBPixels, cropRect.Size(),
                         CRect(0, 0, cropRect.Width(), cropRect.Height()),
                         CSize(nWidth, nHeight), cropRect);
}

/////////////////////////////////////////////////////////////////////////////////////////////
// Simple point sampling resize and rotation methods
/////////////////////////////////////////////////////////////////////////////////////////////

void* CBasicProcessing::PointSample(CSize fullTargetSize,
                                    CPoint fullTargetOffset,
                                    CSize clippedTargetSize,
                                    CSize sourceSize,
                                    const void* pPixels,
                                    int nChannels)
{
    if (fullTargetSize.cx < 1 || fullTargetSize.cy < 1 || sourceSize.cx < 1 ||
        sourceSize.cy < 1 || clippedTargetSize.cx < 1 ||
        clippedTargetSize.cy < 1 || fullTargetOffset.x < 0 ||
        fullTargetOffset.y < 0 ||
        clippedTargetSize.cx + fullTargetOffset.x > fullTargetSize.cx ||
        clippedTargetSize.cy + fullTargetOffset.y > fullTargetSize.cy ||
        pPixels == NULL || (nChannels != 3 && nChannels != 4))
    {
        return NULL;
    }

    size_t nPixels = 0;
    if (!CalcElementCount(clippedTargetSize.cx, clippedTargetSize.cy, 4,
                          nPixels))
    {
        return NULL;
    }
    uint8* pDIB = new (std::nothrow) uint8[nPixels * 4];
    if (pDIB == NULL)
    {
        return NULL;
    }

    uint32 nIncrementX, nIncrementY;
    if (fullTargetSize.cx <= sourceSize.cx)
    {
        // Downsampling X
        nIncrementX =
            (((uint32)sourceSize.cx) << 16) / (uint32)fullTargetSize.cx + 1;
    }
    else
    {
        // Upsampling X
        nIncrementX =
            (fullTargetSize.cx == 1)
                ? 0
                : (uint32)((65536 * (uint32)(sourceSize.cx - 1) + 65535) /
                           (uint32)(fullTargetSize.cx - 1));
    }
    if (fullTargetSize.cy <= sourceSize.cy)
    {
        // Downsampling Y
        nIncrementY =
            (((uint32)sourceSize.cy) << 16) / (uint32)fullTargetSize.cy + 1;
    }
    else
    {
        // Upsampling Y
        nIncrementY =
            (fullTargetSize.cy == 1)
                ? 0
                : (uint32)((65536 * (uint32)(sourceSize.cy - 1) + 65535) /
                           (uint32)(fullTargetSize.cy - 1));
    }

    int nPaddedSourceWidth = Helpers::DoPadding(sourceSize.cx * nChannels, 4);
    const uint8* pSrc = NULL;
    uint8* pDst = pDIB;
    uint32 nCurY = (uint32)fullTargetOffset.y * nIncrementY;
    uint32 nStartX = (uint32)fullTargetOffset.x * nIncrementX;
    uint32 nMaxSrcX = (uint32)(sourceSize.cx - 1);
    uint32 nMaxSrcY = (uint32)(sourceSize.cy - 1);
    for (int j = 0; j < clippedTargetSize.cy; j++)
    {
        uint32 sy = min(nCurY >> 16, nMaxSrcY);
        pSrc = (const uint8*)pPixels + (size_t)nPaddedSourceWidth * (size_t)sy;
        uint32 nCurX = nStartX;
        if (nChannels == 3)
        {
            for (int i = 0; i < clippedTargetSize.cx; i++)
            {
                uint32 sx = min(nCurX >> 16, nMaxSrcX);
                size_t s = (size_t)sx * 3;
                size_t d = (size_t)i * 4;
                pDst[d] = pSrc[s];
                pDst[d + 1] = pSrc[s + 1];
                pDst[d + 2] = pSrc[s + 2];
                pDst[d + 3] = 0xFF;
                nCurX += nIncrementX;
            }
        }
        else
        {
            for (int i = 0; i < clippedTargetSize.cx; i++)
            {
                uint32 sx = min(nCurX >> 16, nMaxSrcX);
                ((uint32*)pDst)[i] = ((const uint32*)pSrc)[sx];
                nCurX += nIncrementX;
            }
        }
        pDst += (size_t)clippedTargetSize.cx * 4;
        nCurY += nIncrementY;
    }
    return pDIB;
}

static void RotateInplace(double& dX, double& dY, double dAngle)
{
    double dXr = cos(dAngle) * dX - sin(dAngle) * dY;
    double dYr = sin(dAngle) * dX + cos(dAngle) * dY;
    dX = dXr;
    dY = dYr;
}

void* CBasicProcessing::PointSampleWithRotation(CSize fullTargetSize,
                                                CPoint fullTargetOffset,
                                                CSize clippedTargetSize,
                                                CSize sourceSize,
                                                double dRotation,
                                                const void* pPixels,
                                                int nChannels,
                                                COLORREF backColor)
{
    if (fullTargetSize.cx < 1 || fullTargetSize.cy < 1 || sourceSize.cx < 1 ||
        sourceSize.cy < 1 || clippedTargetSize.cx < 1 ||
        clippedTargetSize.cy < 1 || fullTargetOffset.x < 0 ||
        fullTargetOffset.y < 0 ||
        clippedTargetSize.cx + fullTargetOffset.x > fullTargetSize.cx ||
        clippedTargetSize.cy + fullTargetOffset.y > fullTargetSize.cy ||
        pPixels == NULL || (nChannels != 3 && nChannels != 4))
    {
        return NULL;
    }

    size_t nPixels = 0;
    if (!CalcElementCount(clippedTargetSize.cx, clippedTargetSize.cy, 4,
                          nPixels))
    {
        return NULL;
    }
    uint8* pDIB = new (std::nothrow) uint8[nPixels * 4];
    if (pDIB == NULL)
    {
        return NULL;
    }

    uint32 nBackColor = (GetRValue(backColor) << 16) +
                        (GetGValue(backColor) << 8) + GetBValue(backColor) +
                        ALPHA_OPAQUE;
    double dFirstX = -(sourceSize.cx - 1) * 0.5;
    double dFirstY = -(sourceSize.cy - 1) * 0.5;
    double dIncX1 =
        dFirstX + ((fullTargetSize.cx == 1)
                       ? 0
                       : (double)(sourceSize.cx) / (fullTargetSize.cx - 1));
    double dIncY1 = dFirstY;
    double dIncX2 = dFirstX;
    double dIncY2 =
        dFirstY + ((fullTargetSize.cy == 1)
                       ? 0
                       : (double)(sourceSize.cy) / (fullTargetSize.cy - 1));
    RotateInplace(dFirstX, dFirstY, -dRotation);
    RotateInplace(dIncX1, dIncY1, -dRotation);
    RotateInplace(dIncX2, dIncY2, -dRotation);
    dIncX1 = dIncX1 - dFirstX;
    dIncY1 = dIncY1 - dFirstY;
    dIncX2 = dIncX2 - dFirstX;
    dIncY2 = dIncY2 - dFirstY;

    int32 nFirstX =
        Helpers::RoundToInt(65536 * (dFirstX + (sourceSize.cx - 1) * 0.5));
    int32 nFirstY =
        Helpers::RoundToInt(65536 * (dFirstY + (sourceSize.cy - 1) * 0.5));
    int32 nIncrementX1 = Helpers::RoundToInt(65536 * dIncX1);
    int32 nIncrementY1 = Helpers::RoundToInt(65536 * dIncY1);
    int32 nIncrementX2 = Helpers::RoundToInt(65536 * dIncX2);
    int32 nIncrementY2 = Helpers::RoundToInt(65536 * dIncY2);

    int nPaddedSourceWidth = Helpers::DoPadding(sourceSize.cx * nChannels, 4);
    const uint8* pSrc = NULL;
    uint8* pDst = pDIB;
    int32 nX = nFirstX + fullTargetOffset.x * nIncrementX1 +
               fullTargetOffset.y * nIncrementX2;
    int32 nY = nFirstY + fullTargetOffset.x * nIncrementY1 +
               fullTargetOffset.y * nIncrementY2;
    for (int j = 0; j < clippedTargetSize.cy; j++)
    {
        int nCurX = nX;
        int nCurY = nY;
        if (nChannels == 3)
        {
            for (int i = 0; i < clippedTargetSize.cx; i++)
            {
                int32 nCurRealX = nCurX >> 16;
                int32 nCurRealY = nCurY >> 16;
                if (nCurRealX >= 0 && nCurRealX < sourceSize.cx &&
                    nCurRealY >= 0 && nCurRealY < sourceSize.cy)
                {
                    pSrc = (const uint8*)pPixels +
                           (size_t)nPaddedSourceWidth * (size_t)nCurRealY +
                           (size_t)nCurRealX * 3;
                    size_t d = (size_t)i * 4;
                    pDst[d] = pSrc[0];
                    pDst[d + 1] = pSrc[1];
                    pDst[d + 2] = pSrc[2];
                    pDst[d + 3] = 0xFF;
                }
                else
                {
                    *((uint32*)pDst + i) = nBackColor;
                }
                nCurX += nIncrementX1;
                nCurY += nIncrementY1;
            }
        }
        else
        {
            for (int i = 0; i < clippedTargetSize.cx; i++)
            {
                int32 nCurRealX = nCurX >> 16;
                int32 nCurRealY = nCurY >> 16;
                if (nCurRealX >= 0 && nCurRealX < sourceSize.cx &&
                    nCurRealY >= 0 && nCurRealY < sourceSize.cy)
                {
                    pSrc = (const uint8*)pPixels +
                           (size_t)nPaddedSourceWidth * (size_t)nCurRealY +
                           (size_t)nCurRealX * 4;
                    *((uint32*)pDst + i) = *((const uint32*)pSrc);
                }
                else
                {
                    *((uint32*)pDst + i) = nBackColor;
                }
                nCurX += nIncrementX1;
                nCurY += nIncrementY1;
            }
        }
        pDst += (size_t)clippedTargetSize.cx * 4;
        nX += nIncrementX2;
        nY += nIncrementY2;
    }
    return pDIB;
}

// The perspective correction can be accelerated enormously by taking into
// account that the projection rectangle is aligned to the camera plane (Doom
// engine did the same, only allowing horizontal floor and vertical walls) We
// only have to precalculate a map for the intersection of the y-scanlines
// (pTableY, in 16.16 fixed point format) The caller needs to delete the
// returned map when no longer needed
static uint32* CalculateTrapezoidYIntersectionTable(const CTrapezoid& trapezoid,
                                                    int nTableSize,
                                                    int nSourceSizeY,
                                                    int nTargetSizeY,
                                                    int nOffsetInTargetSizeY)
{
    if (nTableSize <= 0 || nSourceSizeY <= 0 || nTargetSizeY <= 0)
    {
        return NULL;
    }
    uint32* pTableY = new (std::nothrow) uint32[nTableSize];
    if (pTableY == NULL)
    {
        return NULL;
    }
    int nW1 = trapezoid.x1e - trapezoid.x1s;
    int nW2 = trapezoid.x2e - trapezoid.x2s;
    int nD1 = trapezoid.x1s - trapezoid.x2s;
    int nD2 = trapezoid.x1e - trapezoid.x2e;
    int nSign = (nW1 < nW2) ? 1 : -1;
    int nW = nSign * min(nW1, nW2);
    // First step is to find out the height of the triangle that is built by
    // extending the trapezoid left and right sides until they intersect.
    // dHeightTria == 0 means no intersection (parallel projection)
    double dHeightTria;
    if (nD1 == 0)
    {
        if (nD2 == 0)
        {
            dHeightTria = 0;
        }
        else
        {
            dHeightTria = -nW * (double)trapezoid.Height() / nD2;
        }
    }
    else if (nD2 == 0)
    {
        dHeightTria = nW * (double)trapezoid.Height() / nD1;
    }
    else
    {
        double dM1 = (double)trapezoid.Height() / nD1;
        double dM2 = (double)trapezoid.Height() / nD2;
        dHeightTria =
            (fabs(dM2 - dM1) < 1e-9) ? 0.0 : nW * dM1 * dM2 / (dM2 - dM1);
    }
    uint32 nMaxValue = ((uint32)(nSourceSizeY - 1)) << 16;
    if (dHeightTria > 0 && nTargetSizeY > 1)
    {
        // Perspective correction needed, y-scanlines are not homogenous.
        // The unknowns in the projection equation are found using the following
        // conditions: pTable(y) = a/(y + c) + b The pole of the projection is
        // at position H, respectively h - H (depending on the sign of the
        // trapezoid)
        // -> This directly leads to: H + c = 0, thus c = -H, respectively c = H
        // - h a and b are found using the following two border conditions: 0 =
        // a/c + b h = a/(h + c) + b
        int h = trapezoid.Height();
        double dH = dHeightTria + h;
        double dB = (nSign > 0) ? dH : (h - dH);
        double dA = dH * (h - dH);
        double dAdd = ((nSign > 0) ? dH - h : -dH) + nOffsetInTargetSizeY;
        double dFactor = 65536.0 * (nSourceSizeY - 1) / (nTargetSizeY - 1);
        for (int j = 0; j < nTableSize; j++)
        {
            double dDenom = j + dAdd;
            double dVal = (fabs(dDenom) < 1e-9)
                              ? 0.0
                              : (dFactor * (dA / dDenom + dB) + 0.5);
            if (dVal <= 0.0)
            {
                pTableY[j] = 0;
            }
            else if (dVal >= (double)nMaxValue)
            {
                pTableY[j] = nMaxValue;
            }
            else
            {
                pTableY[j] = (uint32)dVal;
            }
        }
    }
    else
    {
        uint32 nIncrementY;
        if (nTargetSizeY <= nSourceSizeY)
        {
            // Downsampling
            nIncrementY =
                (((uint32)nSourceSizeY) << 16) / (uint32)nTargetSizeY + 1;
        }
        else
        {
            // Upsampling
            nIncrementY =
                (nTargetSizeY <= 1)
                    ? 0
                    : (uint32)((65536 * (uint32)(nSourceSizeY - 1) + 65535) /
                               (uint32)(nTargetSizeY - 1));
        }
        // only point resampling into a new rectangle, all y-scanlines have the
        // same distance
        __int64 nCurY = (__int64)nOffsetInTargetSizeY * (__int64)nIncrementY;
        for (int j = 0; j < nTableSize; j++)
        {
            if (nCurY <= 0)
            {
                pTableY[j] = 0;
            }
            else if ((unsigned __int64)nCurY > nMaxValue)
            {
                pTableY[j] = nMaxValue;
            }
            else
            {
                pTableY[j] = (uint32)nCurY;
            }
            nCurY += nIncrementY;
        }
    }
    return pTableY;
}

void* CBasicProcessing::PointSampleTrapezoid(
    CSize fullTargetSize,
    const CTrapezoid& fullTargetTrapezoid,
    CPoint fullTargetOffset,
    CSize clippedTargetSize,
    CSize sourceSize,
    const void* pPixels,
    int nChannels,
    COLORREF backColor)
{
    if (fullTargetSize.cx < 1 || fullTargetSize.cy < 1 || sourceSize.cx < 1 ||
        sourceSize.cy < 1 || fullTargetTrapezoid.Height() <= 0 ||
        (fullTargetTrapezoid.x1e - fullTargetTrapezoid.x1s) <= 0 ||
        (fullTargetTrapezoid.x2e - fullTargetTrapezoid.x2s) <= 0 ||
        clippedTargetSize.cx < 1 || clippedTargetSize.cy < 1 ||
        fullTargetOffset.x < 0 || fullTargetOffset.y < 0 ||
        clippedTargetSize.cx + fullTargetOffset.x > fullTargetSize.cx ||
        clippedTargetSize.cy + fullTargetOffset.y > fullTargetSize.cy ||
        pPixels == NULL || (nChannels != 3 && nChannels != 4))
    {
        return NULL;
    }

    size_t nPixels = 0;
    if (!CalcElementCount(clippedTargetSize.cx, clippedTargetSize.cy, 4,
                          nPixels))
    {
        return NULL;
    }
    uint8* pDIB = new (std::nothrow) uint8[nPixels * 4];
    if (pDIB == NULL)
    {
        return NULL;
    }

    uint32* pTableY = CalculateTrapezoidYIntersectionTable(
        fullTargetTrapezoid, clippedTargetSize.cy, sourceSize.cy,
        fullTargetSize.cy, fullTargetOffset.y);
    if (pTableY == NULL)
    {
        delete[] pDIB;
        return NULL;
    }

    float fTx1 = (fullTargetTrapezoid.x1s - fullTargetTrapezoid.x2s) * 0.5f;
    float fTx2 = fTx1 + fullTargetTrapezoid.x1e - fullTargetTrapezoid.x1s;
    float fIncrementTx1 =
        ((float)(fullTargetTrapezoid.x2s - fullTargetTrapezoid.x1s)) /
        fullTargetTrapezoid.Height();
    float fIncrementTx2 =
        ((float)(fullTargetTrapezoid.x2e - fullTargetTrapezoid.x1e)) /
        fullTargetTrapezoid.Height();

    uint32 nBackColor = (GetRValue(backColor) << 16) +
                        (GetGValue(backColor) << 8) + GetBValue(backColor) +
                        ALPHA_OPAQUE;
    int nPaddedSourceWidth = Helpers::DoPadding(sourceSize.cx * nChannels, 4);
    const uint8* pSrc = NULL;
    uint8* pDst = pDIB;
    fTx1 = fTx1 + fullTargetOffset.y * fIncrementTx1;
    fTx2 = fTx2 + fullTargetOffset.y * fIncrementTx2;
    double dSourceSizeXFP16 = (double)sourceSize.cx * 65536.0;
    for (int j = 0; j < clippedTargetSize.cy; j++)
    {
        double dSpan = (double)(fTx2 - fTx1) + 1.0;
        if (dSpan <= 1e-5)
        {
            uint32* pDst32 = (uint32*)pDst;
            for (int i = 0; i < clippedTargetSize.cx; i++)
            {
                pDst32[i] = nBackColor;
            }
        }
        else
        {
            pSrc = (const uint8*)pPixels +
                   (size_t)nPaddedSourceWidth * (size_t)(pTableY[j] >> 16);
            __int64 nIncrementX = (__int64)(dSourceSizeXFP16 / dSpan) + 1;
            __int64 nCurX =
                (__int64)((fullTargetOffset.x - fTx1) * (double)nIncrementX);
            if (nChannels == 3)
            {
                for (int i = 0; i < clippedTargetSize.cx; i++)
                {
                    __int64 sx = nCurX >> 16;
                    if (sx >= 0 && sx < sourceSize.cx)
                    {
                        size_t s = (size_t)sx * 3;
                        size_t d = (size_t)i * 4;
                        pDst[d] = pSrc[s];
                        pDst[d + 1] = pSrc[s + 1];
                        pDst[d + 2] = pSrc[s + 2];
                        pDst[d + 3] = 0xFF;
                    }
                    else
                    {
                        ((uint32*)pDst)[i] = nBackColor;
                    }
                    nCurX += nIncrementX;
                }
            }
            else
            {
                for (int i = 0; i < clippedTargetSize.cx; i++)
                {
                    __int64 sx = nCurX >> 16;
                    if (sx >= 0 && sx < sourceSize.cx)
                    {
                        ((uint32*)pDst)[i] = ((const uint32*)pSrc)[sx];
                    }
                    else
                    {
                        ((uint32*)pDst)[i] = nBackColor;
                    }
                    nCurX += nIncrementX;
                }
            }
        }
        pDst += (size_t)clippedTargetSize.cx * 4;
        fTx1 += fIncrementTx1;
        fTx2 += fIncrementTx2;
    }

    delete[] pTableY;
    return pDIB;
}

/////////////////////////////////////////////////////////////////////////////////////////////
// High quality rotation using bicubic sampling
/////////////////////////////////////////////////////////////////////////////////////////////

#define NUM_KERNELS_LOG2 6
#define NUM_KERNELS_BICUBIC 65
#define FP_HALF 8192

// Bicubic resampling of one pixel at pSource (in 3 or 4 channel format) into
// one destination pixel in 32 bit format The fractional part of the pixel
// position is given in .16 fixed point format pKernels contains
// NUM_KERNELS_BICUBIC precalculated bicubic filter kernels each of length 4,
// applied with offset -1 to the source pixels
static void InterpolateBicubic(const uint8* pSource,
                               uint8* pDest,
                               int16* pKernels,
                               int32 nFracX,
                               int32 nFracY,
                               int nPaddedSourceWidth,
                               int nChannels)
{
    int16* pKernelX = &(pKernels[4 * (nFracX >> (16 - NUM_KERNELS_LOG2))]);
    int16* pKernelY = &(pKernels[4 * (nFracY >> (16 - NUM_KERNELS_LOG2))]);
    int nChannels2 = nChannels * 2;
    for (int i = 0; i < nChannels; i++)
    {
        const uint8* pSrc = pSource;
        pSrc -= nPaddedSourceWidth;

        int32 nSum1 = pSrc[-nChannels] * pKernelX[0] + pSrc[0] * pKernelX[1] +
                      pSrc[nChannels] * pKernelX[2] +
                      pSrc[nChannels2] * pKernelX[3] + FP_HALF;
        pSrc += nPaddedSourceWidth;
        int32 nSum2 = pSrc[-nChannels] * pKernelX[0] + pSrc[0] * pKernelX[1] +
                      pSrc[nChannels] * pKernelX[2] +
                      pSrc[nChannels2] * pKernelX[3] + FP_HALF;
        pSrc += nPaddedSourceWidth;
        int32 nSum3 = pSrc[-nChannels] * pKernelX[0] + pSrc[0] * pKernelX[1] +
                      pSrc[nChannels] * pKernelX[2] +
                      pSrc[nChannels2] * pKernelX[3] + FP_HALF;
        pSrc += nPaddedSourceWidth;
        int32 nSum4 = pSrc[-nChannels] * pKernelX[0] + pSrc[0] * pKernelX[1] +
                      pSrc[nChannels] * pKernelX[2] +
                      pSrc[nChannels2] * pKernelX[3] + FP_HALF;

        int32 nSum = (nSum1 >> 14) * pKernelY[0] + (nSum2 >> 14) * pKernelY[1] +
                     (nSum3 >> 14) * pKernelY[2] + (nSum4 >> 14) * pKernelY[3] +
                     FP_HALF;
        nSum = nSum >> 14;
        *pDest++ = (uint8)min(255, max(0, nSum));
        pSource++;
    }
    if (nChannels == 3)
    {
        *pDest = 0xFF;
    }
}

static inline void Get4Pixels(const uint8* pSrc,
                              uint8 dest[4],
                              int nFrom,
                              int nTo,
                              int nChannels,
                              uint32 nFill)
{
    int nC = -nChannels;
    for (int i = 0; i < 4; i++)
    {
        dest[i] = (i >= nFrom + 1 && i <= nTo + 1) ? pSrc[nC] : (uint8)nFill;
        nC += nChannels;
    }
}

// Same as method above but with border handling, assuming that the filter
// kernels are only evaluated from nXFrom to nXTo and nYFrom to nYTo Pixels that
// are outside this range are assumed to have value nBackColor
static void InterpolateBicubicBorder(const uint8* pSource,
                                     uint8* pDest,
                                     int16* pKernels,
                                     int32 nFracX,
                                     int32 nFracY,
                                     int nXFrom,
                                     int nXTo,
                                     int nYFrom,
                                     int nYTo,
                                     int nPaddedSourceWidth,
                                     int nChannels,
                                     uint32 nBackColor)
{
    int16* pKernelX = &(pKernels[4 * (nFracX >> (16 - NUM_KERNELS_LOG2))]);
    int16* pKernelY = &(pKernels[4 * (nFracY >> (16 - NUM_KERNELS_LOG2))]);
    uint32 nBackColorShifted = nBackColor;
    for (int i = 0; i < nChannels; i++)
    {
        const uint8* pSrc = pSource;
        pSrc -= nPaddedSourceWidth;
        uint32 nFill = nBackColorShifted & 0xFF;
        int32 nFillShifted = nFill << 14;
        nBackColorShifted = nBackColorShifted >> 8;

        uint8 pixels[4];

        int32 nSum1 = nFillShifted;
        if (nYFrom <= -1)
        {
            Get4Pixels(pSrc, pixels, nXFrom, nXTo, nChannels, nFill);
            nSum1 = pixels[0] * pKernelX[0] + pixels[1] * pKernelX[1] +
                    pixels[2] * pKernelX[2] + pixels[3] * pKernelX[3] + FP_HALF;
        }
        pSrc += nPaddedSourceWidth;
        int nSum2 = nFillShifted;
        if (nYFrom <= 0 && nYTo >= 0)
        {
            Get4Pixels(pSrc, pixels, nXFrom, nXTo, nChannels, nFill);
            nSum2 = pixels[0] * pKernelX[0] + pixels[1] * pKernelX[1] +
                    pixels[2] * pKernelX[2] + pixels[3] * pKernelX[3] + FP_HALF;
        }
        pSrc += nPaddedSourceWidth;
        int32 nSum3 = nFillShifted;
        if (nYFrom <= 1 && nYTo >= 1)
        {
            Get4Pixels(pSrc, pixels, nXFrom, nXTo, nChannels, nFill);
            nSum3 = pixels[0] * pKernelX[0] + pixels[1] * pKernelX[1] +
                    pixels[2] * pKernelX[2] + pixels[3] * pKernelX[3] + FP_HALF;
        }
        pSrc += nPaddedSourceWidth;
        int32 nSum4 = nFillShifted;
        if (nYTo >= 2)
        {
            Get4Pixels(pSrc, pixels, nXFrom, nXTo, nChannels, nFill);
            nSum4 = pixels[0] * pKernelX[0] + pixels[1] * pKernelX[1] +
                    pixels[2] * pKernelX[2] + pixels[3] * pKernelX[3] + FP_HALF;
        }

        int32 nSum = (nSum1 >> 14) * pKernelY[0] + (nSum2 >> 14) * pKernelY[1] +
                     (nSum3 >> 14) * pKernelY[2] + (nSum4 >> 14) * pKernelY[3] +
                     FP_HALF;
        nSum = nSum >> 14;

        *pDest++ = (uint8)min(255, max(0, nSum));
        pSource++;
    }
    if (nChannels == 3)
    {
        *pDest = 0xFF;
    }
}

void* RotateHQ_Core(CPoint targetOffset,
                    CSize targetSize,
                    double dRotation,
                    CSize sourceSize,
                    const void* pSourcePixels,
                    void* pTargetPixels,
                    int nChannels,
                    COLORREF backColor)
{
    double dFirstX = -(sourceSize.cx - 1) * 0.5;
    double dFirstY = -(sourceSize.cy - 1) * 0.5;
    double dIncX1 = dFirstX + 1.0;
    double dIncY1 = dFirstY;
    double dIncX2 = dFirstX;
    double dIncY2 = dFirstY + 1.0;
    RotateInplace(dFirstX, dFirstY, -dRotation);
    RotateInplace(dIncX1, dIncY1, -dRotation);
    RotateInplace(dIncX2, dIncY2, -dRotation);
    dIncX1 = dIncX1 - dFirstX;
    dIncY1 = dIncY1 - dFirstY;
    dIncX2 = dIncX2 - dFirstX;
    dIncY2 = dIncY2 - dFirstY;

    int32 nFirstX =
        Helpers::RoundToInt(65536 * (dFirstX + (sourceSize.cx - 1) * 0.5));
    int32 nFirstY =
        Helpers::RoundToInt(65536 * (dFirstY + (sourceSize.cy - 1) * 0.5));
    int32 nIncrementX1 = Helpers::RoundToInt(65536 * dIncX1);
    int32 nIncrementY1 = Helpers::RoundToInt(65536 * dIncY1);
    int32 nIncrementX2 = Helpers::RoundToInt(65536 * dIncX2);
    int32 nIncrementY2 = Helpers::RoundToInt(65536 * dIncY2);

    int16* pKernels = new (std::nothrow) int16[NUM_KERNELS_BICUBIC * 4];
    if (pKernels == NULL)
    {
        return NULL;
    }
    CResizeFilter::GetBicubicFilterKernels(NUM_KERNELS_BICUBIC, pKernels);

    uint32 nBackColor = (GetRValue(backColor) << 16) +
                        (GetGValue(backColor) << 8) + GetBValue(backColor) +
                        ALPHA_OPAQUE;
    int nPaddedSourceWidth = Helpers::DoPadding(sourceSize.cx * nChannels, 4);
    const uint8* pSrc = NULL;
    uint8* pDst = (uint8*)pTargetPixels;
    int32 nX =
        nFirstX + targetOffset.x * nIncrementX1 + targetOffset.y * nIncrementX2;
    int32 nY =
        nFirstY + targetOffset.x * nIncrementY1 + targetOffset.y * nIncrementY2;
    for (int j = 0; j < targetSize.cy; j++)
    {
        int nCurX = nX;
        int nCurY = nY;
        for (int i = 0; i < targetSize.cx; i++)
        {
            int32 nCurRealX = nCurX >> 16;
            int32 nCurRealY = nCurY >> 16;
            int32 nFracX = nCurX & 0xFFFF;
            int32 nFracY = nCurY & 0xFFFF;
            if (nCurRealX >= -1 && nCurRealX <= sourceSize.cx &&
                nCurRealY >= -1 && nCurRealY <= sourceSize.cy)
            {
                pSrc = (const uint8*)pSourcePixels +
                       (ptrdiff_t)nPaddedSourceWidth * (ptrdiff_t)nCurRealY +
                       (ptrdiff_t)nCurRealX * nChannels;
                if (nCurRealX > 0 && nCurRealX < sourceSize.cx - 2 &&
                    nCurRealY > 0 && nCurRealY < sourceSize.cy - 2)
                {
                    InterpolateBicubic(pSrc, pDst + (size_t)i * 4, pKernels,
                                       nFracX, nFracY, nPaddedSourceWidth,
                                       nChannels);
                }
                else
                {
                    int nXFrom = (nCurRealX > 0) ? -1 : -nCurRealX;
                    int nXTo = (nCurRealX < sourceSize.cx - 2)
                                   ? 2
                                   : sourceSize.cx - nCurRealX - 1;
                    int nYFrom = (nCurRealY > 0) ? -1 : -nCurRealY;
                    int nYTo = (nCurRealY < sourceSize.cy - 2)
                                   ? 2
                                   : sourceSize.cy - nCurRealY - 1;
                    InterpolateBicubicBorder(
                        pSrc, pDst + (size_t)i * 4, pKernels, nFracX, nFracY,
                        nXFrom, nXTo, nYFrom, nYTo, nPaddedSourceWidth,
                        nChannels, nBackColor);
                }
            }
            else
            {
                *((uint32*)pDst + i) = nBackColor;
            }
            nCurX += nIncrementX1;
            nCurY += nIncrementY1;
        }
        pDst += (size_t)targetSize.cx * 4;
        nX += nIncrementX2;
        nY += nIncrementY2;
    }
    delete[] pKernels;
    return pTargetPixels;
}

void* CBasicProcessing::RotateHQ(CPoint targetOffset,
                                 CSize targetSize,
                                 double dRotation,
                                 CSize sourceSize,
                                 const void* pSourcePixels,
                                 int nChannels,
                                 COLORREF backColor)
{
    size_t nPixels = 0;
    if (pSourcePixels == NULL || (nChannels != 3 && nChannels != 4) ||
        sourceSize.cx <= 0 || sourceSize.cy <= 0 ||
        !CalcElementCount(targetSize.cx, targetSize.cy, 4, nPixels))
    {
        return NULL;
    }

    uint8* pTargetPixels = new (std::nothrow) uint8[nPixels * 4];
    if (pTargetPixels == NULL)
    {
        return NULL;
    }

    CProcessingThreadPool& threadPool = CProcessingThreadPool::This();
    CRequestRotate request(pSourcePixels, targetOffset, targetSize, dRotation,
                           sourceSize, pTargetPixels, nChannels, backColor);
    bool bSuccess = threadPool.Process(&request);

    if (!bSuccess)
    {
        delete[] pTargetPixels;
        return NULL;
    }
    return pTargetPixels;
}

/////////////////////////////////////////////////////////////////////////////////////////////
// High quality trapezoid correction using bicubic sampling
/////////////////////////////////////////////////////////////////////////////////////////////

static inline void Get4Pixels16(const uint16* pSrc,
                                uint16 dest[4],
                                int nFrom,
                                int nTo,
                                uint32 nFill)
{
    int nC = -3;
    for (int i = 0; i < 4; i++)
    {
        dest[i] = (i >= nFrom + 1 && i <= nTo + 1) ? pSrc[nC] : (uint16)nFill;
        nC += 3;
    }
}

// Bicubic resampling of one pixel at pSource (in 3 or 4 channel format) into
// one destination pixel in 32 bit format Interpolates only in x-direction The
// fractional part of the pixel position is given in .16 fixed point format
// pKernels contains NUM_KERNELS_BICUBIC precalculated bicubic filter kernels
// each of length 4, applied with offset -1 to the source pixels
static void InterpolateBicubicX(const uint16* pSource,
                                uint8* pDest,
                                int16* pKernels,
                                int32 nFracX)
{
    int16* pKernelX = &(pKernels[4 * (nFracX >> (16 - NUM_KERNELS_LOG2))]);
    for (int i = 0; i < 3; i++)
    {
        int32 nSum = pSource[-3] * pKernelX[0] + pSource[0] * pKernelX[1] +
                     pSource[3] * pKernelX[2] + pSource[6] * pKernelX[3] +
                     FP_HALF;
        nSum = nSum >> 22;
        *pDest++ = (uint8)min(255, max(0, nSum));
        pSource++;
    }
    *pDest = 0XFF;
}

// Same as method above but with border handling, assuming that the filter
// kernels are only evaluated from nXFrom to nXTo Pixels that are outside this
// range are assumed to have value nBackColor
static void InterpolateBicubicBorderX(const uint16* pSource,
                                      uint8* pDest,
                                      int16* pKernels,
                                      int32 nFracX,
                                      int nXFrom,
                                      int nXTo,
                                      uint32 nBackColor)
{
    int16* pKernelX = &(pKernels[4 * (nFracX >> (16 - NUM_KERNELS_LOG2))]);
    uint32 nBackColorShifted = nBackColor;
    for (int i = 0; i < 3; i++)
    {
        uint32 nFill = (nBackColorShifted & 0xFF) << 8;
        nBackColorShifted = nBackColorShifted >> 8;

        uint16 pixels[4];
        Get4Pixels16(pSource, pixels, nXFrom, nXTo, nFill);
        int32 nSum = pixels[0] * pKernelX[0] + pixels[1] * pKernelX[1] +
                     pixels[2] * pKernelX[2] + pixels[3] * pKernelX[3] +
                     FP_HALF;
        nSum = nSum >> 22;

        *pDest++ = (uint8)min(255, max(0, nSum));
        pSource++;
    }
    *pDest = 0xFF;
}

// Bicubic interpolation in y of one line in the image
static void InterpolateBicubicY(const uint8* pSourcePixels,
                                int nChannelsSource,
                                int nPaddedSourceWidth,
                                uint16* pTarget,
                                int nPixelsPerLine,
                                const int16* pKernels,
                                int nCurY,
                                int nCurYFrac,
                                int nSizeY)
{
    if (nCurY > 0 && nCurY < nSizeY - 2)
    {
        const int16* pKernelY =
            &(pKernels[4 * (nCurYFrac >> (16 - NUM_KERNELS_LOG2))]);
        int nPaddedSourceWidth2 = nPaddedSourceWidth * 2;
        for (int i = 0; i < nPixelsPerLine; i++)
        {
            for (int c = 0; c < 3; c++)
            {
                int32 nSum =
                    pSourcePixels[-nPaddedSourceWidth + c] * pKernelY[0] +
                    pSourcePixels[c] * pKernelY[1] +
                    pSourcePixels[nPaddedSourceWidth + c] * pKernelY[2] +
                    pSourcePixels[nPaddedSourceWidth2 + c] * pKernelY[3] +
                    FP_HALF;
                nSum = nSum >> 6;
                *pTarget++ = (uint16)min(65535, max(0, nSum));
            }
            pSourcePixels += nChannelsSource;
        }
    }
    else
    {
        // border handling...there is none ;-) just copy the line and hope that
        // nobody will realize it
        for (int i = 0; i < nPixelsPerLine; i++)
        {
            for (int c = 0; c < 3; c++)
            {
                *pTarget++ = (uint16)(pSourcePixels[c] << 8);
            }
            pSourcePixels += nChannelsSource;
        }
    }
}

void* TrapezoidHQ_Core(CPoint targetOffset,
                       CSize targetSize,
                       const CTrapezoid& trapezoid,
                       CSize sourceSize,
                       const void* pSourcePixels,
                       void* pTargetPixels,
                       int nChannels,
                       COLORREF backColor)
{
    if (trapezoid.Height() <= 0 || sourceSize.cx <= 0 || sourceSize.cy <= 0 ||
        targetSize.cx <= 0 || targetSize.cy <= 0)
    {
        return NULL;
    }

    float fTx1 = (float)trapezoid.x1s;
    float fTx2 = (float)trapezoid.x1e;
    float fIncrementTx1 =
        ((float)(trapezoid.x2s - trapezoid.x1s)) / trapezoid.Height();
    float fIncrementTx2 =
        ((float)(trapezoid.x2e - trapezoid.x1e)) / trapezoid.Height();

    uint32 nBackColor = (GetRValue(backColor) << 16) +
                        (GetGValue(backColor) << 8) + GetBValue(backColor) +
                        ALPHA_OPAQUE;
    int nPaddedSourceWidth = Helpers::DoPadding(sourceSize.cx * nChannels, 4);
    uint8* pDst = (uint8*)pTargetPixels;
    fTx1 = fTx1 + targetOffset.y * fIncrementTx1;
    fTx2 = fTx2 + targetOffset.y * fIncrementTx2;
    double dSourceSizeXFP16 = (double)(sourceSize.cx - 1) * 65536.0;

    uint32* pTableY = CalculateTrapezoidYIntersectionTable(
        trapezoid, targetSize.cy, sourceSize.cy, trapezoid.Height() + 1,
        targetOffset.y);
    uint16* pLine = new (std::nothrow) uint16[(size_t)sourceSize.cx * 3];
    int16* pKernels = new (std::nothrow) int16[NUM_KERNELS_BICUBIC * 4];
    if (pTableY == NULL || pLine == NULL || pKernels == NULL)
    {
        delete[] pTableY;
        delete[] pLine;
        delete[] pKernels;
        return NULL;
    }
    CResizeFilter::GetBicubicFilterKernels(NUM_KERNELS_BICUBIC, pKernels);

    for (int j = 0; j < targetSize.cy; j++)
    {
        double dTxDiff = (double)fTx2 - (double)fTx1;
        if (dTxDiff <= 1e-5)
        {
            uint32* pDst32 = (uint32*)pDst;
            for (int i = 0; i < targetSize.cx; i++)
            {
                pDst32[i] = nBackColor;
            }
        }
        else
        {
            double dTxDiffInv = 1.0 / dTxDiff;
            __int64 nIncrementX = (__int64)(dSourceSizeXFP16 * dTxDiffInv);
            __int64 nCurX = (__int64)(dSourceSizeXFP16 *
                                      (targetOffset.x - fTx1) * dTxDiffInv);
            int nCurY = (int)(pTableY[j] >> 16);
            int nCurYFrac = (int)(pTableY[j] & 0xFFFF);
            InterpolateBicubicY((const uint8*)pSourcePixels +
                                    (size_t)nPaddedSourceWidth * (size_t)nCurY,
                                nChannels, nPaddedSourceWidth, pLine,
                                sourceSize.cx, pKernels, nCurY, nCurYFrac,
                                sourceSize.cy);
            for (int i = 0; i < targetSize.cx; i++)
            {
                __int64 nCurXInt = nCurX >> 16;
                int nCurXFrac = (int)(nCurX & 0xFFFF);
                if (nCurXInt >= -1 && nCurXInt <= sourceSize.cx)
                {
                    const uint16* pSourceLineStart =
                        pLine + (ptrdiff_t)nCurXInt * 3;
                    if (nCurXInt > 0 && nCurXInt < sourceSize.cx - 2)
                    {
                        InterpolateBicubicX(pSourceLineStart,
                                            pDst + (size_t)i * 4, pKernels,
                                            nCurXFrac);
                    }
                    else
                    {
                        int nXInt = (int)nCurXInt;
                        int nXFrom = (nXInt > 0) ? -1 : -nXInt;
                        int nXTo = (nXInt < sourceSize.cx - 2)
                                       ? 2
                                       : sourceSize.cx - nXInt - 1;
                        InterpolateBicubicBorderX(
                            pSourceLineStart, pDst + (size_t)i * 4, pKernels,
                            nCurXFrac, nXFrom, nXTo, nBackColor);
                    }
                }
                else
                {
                    *((uint32*)pDst + i) = nBackColor;
                }

                nCurX += nIncrementX;
            }
        }

        pDst += (size_t)targetSize.cx * 4;
        fTx1 += fIncrementTx1;
        fTx2 += fIncrementTx2;
    }

    delete[] pTableY;
    delete[] pLine;
    delete[] pKernels;

    return pTargetPixels;
}

void* CBasicProcessing::TrapezoidHQ(CPoint targetOffset,
                                    CSize targetSize,
                                    const CTrapezoid& trapezoid,
                                    CSize sourceSize,
                                    const void* pSourcePixels,
                                    int nChannels,
                                    COLORREF backColor)
{
    size_t nPixels = 0;
    if (pSourcePixels == NULL || (nChannels != 3 && nChannels != 4) ||
        sourceSize.cx <= 0 || sourceSize.cy <= 0 || trapezoid.Height() <= 0 ||
        !CalcElementCount(targetSize.cx, targetSize.cy, 4, nPixels))
    {
        return NULL;
    }

    uint8* pTargetPixels = new (std::nothrow) uint8[nPixels * 4];
    if (pTargetPixels == NULL)
    {
        return NULL;
    }

    CProcessingThreadPool& threadPool = CProcessingThreadPool::This();
    CRequestTrapezoid request(pSourcePixels, targetOffset, targetSize,
                              trapezoid, sourceSize, pTargetPixels, nChannels,
                              backColor);
    bool bSuccess = threadPool.Process(&request);

    if (!bSuccess)
    {
        delete[] pTargetPixels;
        return NULL;
    }
    return pTargetPixels;
}

/////////////////////////////////////////////////////////////////////////////////////////////
// Gauss filter (row-major separable, zero-transpose implementation)
/////////////////////////////////////////////////////////////////////////////////////////////

static void GaussConvolveTile16bpp(const int16* const* pTapPtrs,
                                   const int16* pWeights,
                                   int nFilterLen,
                                   int16* __restrict pDst,
                                   int nCount)
{
#if defined(JPEGVIEW_USE_HANDWRITTEN_SIMD) && JPEGVIEW_USE_HANDWRITTEN_SIMD && \
    (defined(_M_AMD64) || defined(_M_X64))
    int x = 0;
    for (; x + 8 <= nCount; x += 8)
    {
        __m128i accLo = _mm_setzero_si128();
        __m128i accHi = _mm_setzero_si128();
        for (int t = 0; t < nFilterLen; t++)
        {
            __m128i v = _mm_loadu_si128((const __m128i*)(pTapPtrs[t] + x));
            __m128i w = _mm_set1_epi16(pWeights[t]);
            __m128i lo = _mm_mullo_epi16(v, w);
            __m128i hi = _mm_mulhi_epi16(v, w);
            accLo = _mm_add_epi32(accLo, _mm_unpacklo_epi16(lo, hi));
            accHi = _mm_add_epi32(accHi, _mm_unpackhi_epi16(lo, hi));
        }
        accLo = _mm_srai_epi32(accLo, 14);
        accHi = _mm_srai_epi32(accHi, 14);
        _mm_storeu_si128((__m128i*)(pDst + x), _mm_packs_epi32(accLo, accHi));
    }
    for (; x < nCount; x++)
    {
        int32 sum = 0;
        for (int t = 0; t < nFilterLen; t++)
        {
            sum += (int32)pTapPtrs[t][x] * (int32)pWeights[t];
        }
        pDst[x] = (int16)(sum >> 14);
    }
#else
    int32 acc[256];
    {
        const int16* __restrict s0 = pTapPtrs[0];
        const int32 w0 = (int32)pWeights[0];
        for (int x = 0; x < nCount; x++)
        {
            acc[x] = (int32)s0[x] * w0;
        }
    }
    for (int t = 1; t < nFilterLen; t++)
    {
        const int16* __restrict st = pTapPtrs[t];
        const int32 wt = (int32)pWeights[t];
        for (int x = 0; x < nCount; x++)
        {
            acc[x] += (int32)st[x] * wt;
        }
    }
    for (int x = 0; x < nCount; x++)
    {
        pDst[x] = (int16)(acc[x] >> 14);
    }
#endif
}

static void GaussFilter16bpp1ChannelX_Core(CSize fullSize,
                                           CPoint offset,
                                           CSize rect,
                                           const FilterKernelBlock& filterX,
                                           const int16* pSourcePixels,
                                           int16* pTargetPixels)
{
    const FilterKernel& mainKernel = filterX.Kernels[0];
    const int nFilterLen = mainKernel.FilterLen;
    const int nHalfLen = mainKernel.FilterOffset;
    const int nInteriorStart = max(0, nHalfLen - offset.x);
    const int nInteriorEnd = min(rect.cx, fullSize.cx - nHalfLen - offset.x);
    const int cTile = 256;

    for (int j = 0; j < rect.cy; j++)
    {
        const int16* pSrcRow = pSourcePixels +
                               (size_t)(offset.y + j) * (size_t)fullSize.cx +
                               (size_t)offset.x;
        int16* pDstRow = pTargetPixels + (size_t)j * (size_t)rect.cx;

        if (nInteriorStart < nInteriorEnd)
        {
            // Left border
            for (int i = 0; i < nInteriorStart; i++)
            {
                const FilterKernel* pKernel = filterX.Indices[i + offset.x];
                const int16* pSrc = pSrcRow + i - pKernel->FilterOffset;
                int32 sum = 0;
                for (int t = 0; t < pKernel->FilterLen; t++)
                {
                    sum += (int32)pKernel->Kernel[t] * (int32)pSrc[t];
                }
                pDstRow[i] = (int16)(sum >> 14);
            }
            // Interior (uniform symmetric kernel, contiguous tiled
            // auto-vectorization)
            for (int x = nInteriorStart; x < nInteriorEnd; x += cTile)
            {
                int count = min(cTile, nInteriorEnd - x);
                const int16* tapPtrs[MAX_FILTER_LEN];
                const int16* pBase = pSrcRow + x - nHalfLen;
                for (int t = 0; t < nFilterLen; t++)
                {
                    tapPtrs[t] = pBase + t;
                }
                GaussConvolveTile16bpp(tapPtrs, mainKernel.Kernel, nFilterLen,
                                       pDstRow + x, count);
            }
            // Right border
            for (int i = nInteriorEnd; i < rect.cx; i++)
            {
                const FilterKernel* pKernel = filterX.Indices[i + offset.x];
                const int16* pSrc = pSrcRow + i - pKernel->FilterOffset;
                int32 sum = 0;
                for (int t = 0; t < pKernel->FilterLen; t++)
                {
                    sum += (int32)pKernel->Kernel[t] * (int32)pSrc[t];
                }
                pDstRow[i] = (int16)(sum >> 14);
            }
        }
        else
        {
            for (int i = 0; i < rect.cx; i++)
            {
                const FilterKernel* pKernel = filterX.Indices[i + offset.x];
                const int16* pSrc = pSrcRow + i - pKernel->FilterOffset;
                int32 sum = 0;
                for (int t = 0; t < pKernel->FilterLen; t++)
                {
                    sum += (int32)pKernel->Kernel[t] * (int32)pSrc[t];
                }
                pDstRow[i] = (int16)(sum >> 14);
            }
        }
    }
}

static void GaussFilter16bpp1ChannelY_Core(int nWidth,
                                           int nStartY,
                                           int nSizeY,
                                           const FilterKernelBlock& filterY,
                                           const int16* pSourcePixels,
                                           int16* pTargetPixels)
{
    const int cTile = 256;
    for (int j = 0; j < nSizeY; j++)
    {
        const int y = nStartY + j;
        const FilterKernel* pKernel = filterY.Indices[y];
        const int nFilterLen = pKernel->FilterLen;
        const int nBaseRow = y - pKernel->FilterOffset;
        int16* pDstRow = pTargetPixels + (size_t)j * (size_t)nWidth;

        for (int x = 0; x < nWidth; x += cTile)
        {
            int count = min(cTile, nWidth - x);
            const int16* tapPtrs[MAX_FILTER_LEN];
            for (int t = 0; t < nFilterLen; t++)
            {
                tapPtrs[t] = pSourcePixels +
                             (size_t)(nBaseRow + t) * (size_t)nWidth +
                             (size_t)x;
            }
            GaussConvolveTile16bpp(tapPtrs, pKernel->Kernel, nFilterLen,
                                   pDstRow + x, count);
        }
    }
}

int16* CBasicProcessing::GaussFilter16bpp1Channel(CSize fullSize,
                                                  CPoint offset,
                                                  CSize rect,
                                                  double dRadius,
                                                  const int16* pPixels)
{
    size_t nPixels = 0;
    if (pPixels == NULL || fullSize.cx <= 0 || fullSize.cy <= 0 ||
        offset.x < 0 || offset.y < 0 || offset.x + rect.cx > fullSize.cx ||
        offset.y + rect.cy > fullSize.cy ||
        !CalcElementCount(rect.cx, rect.cy, sizeof(int16), nPixels))
    {
        return NULL;
    }

    CGaussFilter filterX(fullSize.cx, dRadius);
    CGaussFilter filterY(rect.cy, dRadius);
    if (filterX.GetFilterKernels().Indices == NULL ||
        filterY.GetFilterKernels().Indices == NULL)
    {
        return NULL;
    }

    // Gauss filter x-direction (row-major, no transpose)
    CProcessingThreadPool& threadPool = CProcessingThreadPool::This();
    int16* pIntermediate = new (std::nothrow) int16[nPixels];
    if (pIntermediate == NULL)
    {
        return NULL;
    }
    CRequestGaussX requestX(pPixels, fullSize, offset, rect,
                            filterX.GetFilterKernels(), pIntermediate);
    if (!threadPool.Process(&requestX))
    {
        delete[] pIntermediate;
        return NULL;
    }

    // Gauss filter y-direction (row-major, no transpose)
    int16* pTargetPixels = new (std::nothrow) int16[nPixels];
    if (pTargetPixels == NULL)
    {
        delete[] pIntermediate;
        return NULL;
    }
    CRequestGaussY requestY(pIntermediate, rect, filterY.GetFilterKernels(),
                            pTargetPixels);
    bool bSuccess = threadPool.Process(&requestY);
    delete[] pIntermediate;

    if (!bSuccess)
    {
        delete[] pTargetPixels;
        return NULL;
    }
    return pTargetPixels;
}

/////////////////////////////////////////////////////////////////////////////////////////////
// Generic auto-vectorizable separable high-quality resampling (default path)
/////////////////////////////////////////////////////////////////////////////////////////////

static void VerticalFilterRowTileToCol8(const uint8* pSrcBase,
                                        size_t nSrcStride,
                                        int nChannels,
                                        int nBaseY,
                                        int nFilterLen,
                                        const int16* __restrict pWeights,
                                        int nXTile,
                                        int nCount,
                                        int nRowLane,
                                        int16* __restrict pColB,
                                        int16* __restrict pColG,
                                        int16* __restrict pColR)
{
    const int32 cMaxVal = 16383 - 42;
    const int nCountBytes = nCount * nChannels;
    const size_t nTileByteOffset = (size_t)nXTile * (size_t)nChannels;
    int32 acc[64 * 4];

    {
        const uint8* __restrict s0 =
            pSrcBase + (size_t)nBaseY * nSrcStride + nTileByteOffset;
        const int32 w0 = (int32)pWeights[0];
        for (int k = 0; k < nCountBytes; k++)
        {
            acc[k] = (int32)s0[k] * w0;
        }
    }
    for (int t = 1; t < nFilterLen; t++)
    {
        const uint8* __restrict st =
            pSrcBase + (size_t)(nBaseY + t) * nSrcStride + nTileByteOffset;
        const int32 wt = (int32)pWeights[t];
        for (int k = 0; k < nCountBytes; k++)
        {
            acc[k] += (int32)st[k] * wt;
        }
    }

    // Shift 24-bit fixed point to 2.14 fixed point and clamp to [0, 16341]
    for (int k = 0; k < nCountBytes; k++)
    {
        int32 v = acc[k] >> 8;
        v = (v < 0) ? 0 : ((v > cMaxVal) ? cMaxVal : v);
        acc[k] = v;
    }

    int16* __restrict dstB = pColB + (size_t)nXTile * 8 + nRowLane;
    int16* __restrict dstG = pColG + (size_t)nXTile * 8 + nRowLane;
    int16* __restrict dstR = pColR + (size_t)nXTile * 8 + nRowLane;
    if (nChannels == 4)
    {
        for (int k = 0; k < nCount; k++)
        {
            dstB[(size_t)k * 8] = (int16)acc[k * 4];
            dstG[(size_t)k * 8] = (int16)acc[k * 4 + 1];
            dstR[(size_t)k * 8] = (int16)acc[k * 4 + 2];
        }
    }
    else
    {
        for (int k = 0; k < nCount; k++)
        {
            dstB[(size_t)k * 8] = (int16)acc[k * 3];
            dstG[(size_t)k * 8] = (int16)acc[k * 3 + 1];
            dstR[(size_t)k * 8] = (int16)acc[k * 3 + 2];
        }
    }
}

static void HorizontalFilterBlock8ToDIB(const int16* __restrict pColB,
                                        const int16* __restrict pColG,
                                        const int16* __restrict pColR,
                                        uint32* __restrict pTarget,
                                        int nTargetWidth,
                                        int nBlockH,
                                        uint32 nStartX_FP,
                                        uint32 nIncrementX_FP,
                                        const FilterKernelBlock& kernelsX,
                                        int nFilterOffsetX)
{
    const int32 cMaxVal = 16383 - 42;
    const int32 cRoundBias = 34;  // 0.5 LSB (32) + 2 for FP_ONE=16383/16384
    uint32 nCurX = nStartX_FP;
    const int cOutTile = 16;

    for (int xBase = 0; xBase < nTargetWidth; xBase += cOutTile)
    {
        const int nTileW = min(cOutTile, nTargetWidth - xBase);
        uint32 outTile[8][16];

        for (int tx = 0; tx < nTileW; tx++)
        {
            const FilterKernel* pKernel =
                kernelsX.Indices[xBase + tx + nFilterOffsetX];
            const int nStart = (int)(nCurX >> 16) - pKernel->FilterOffset;
            const int nLen = pKernel->FilterLen;
            const int16* __restrict kw = pKernel->Kernel;

            int32 accB[8];
            int32 accG[8];
            int32 accR[8];
            {
                const int32 w0 = (int32)kw[0];
                const int16* __restrict sb0 = pColB + (size_t)nStart * 8;
                const int16* __restrict sg0 = pColG + (size_t)nStart * 8;
                const int16* __restrict sr0 = pColR + (size_t)nStart * 8;
                for (int r = 0; r < 8; r++)
                {
                    accB[r] = (int32)sb0[r] * w0;
                }
                for (int r = 0; r < 8; r++)
                {
                    accG[r] = (int32)sg0[r] * w0;
                }
                for (int r = 0; r < 8; r++)
                {
                    accR[r] = (int32)sr0[r] * w0;
                }
            }
            for (int t = 1; t < nLen; t++)
            {
                const int32 wt = (int32)kw[t];
                const int16* __restrict sb = pColB + (size_t)(nStart + t) * 8;
                const int16* __restrict sg = pColG + (size_t)(nStart + t) * 8;
                const int16* __restrict sr = pColR + (size_t)(nStart + t) * 8;
                for (int r = 0; r < 8; r++)
                {
                    accB[r] += (int32)sb[r] * wt;
                }
                for (int r = 0; r < 8; r++)
                {
                    accG[r] += (int32)sg[r] * wt;
                }
                for (int r = 0; r < 8; r++)
                {
                    accR[r] += (int32)sr[r] * wt;
                }
            }

            for (int r = 0; r < 8; r++)
            {
                int32 b = accB[r] >> 14;
                if (b < 0)
                {
                    b = 0;
                }
                if (b > cMaxVal)
                {
                    b = cMaxVal;
                }
                accB[r] = (b + cRoundBias) >> 6;
            }
            for (int r = 0; r < 8; r++)
            {
                int32 g = accG[r] >> 14;
                if (g < 0)
                {
                    g = 0;
                }
                if (g > cMaxVal)
                {
                    g = cMaxVal;
                }
                accG[r] = (g + cRoundBias) >> 6;
            }
            for (int r = 0; r < 8; r++)
            {
                int32 rd = accR[r] >> 14;
                if (rd < 0)
                {
                    rd = 0;
                }
                if (rd > cMaxVal)
                {
                    rd = cMaxVal;
                }
                accR[r] = (rd + cRoundBias) >> 6;
            }
            uint32 colOut[8];
            for (int r = 0; r < 8; r++)
            {
                colOut[r] = (uint32)accB[r] | ((uint32)accG[r] << 8) |
                            ((uint32)accR[r] << 16) | ALPHA_OPAQUE;
            }
            for (int r = 0; r < 8; r++)
            {
                outTile[r][tx] = colOut[r];
            }
            nCurX += nIncrementX_FP;
        }

        for (int r = 0; r < nBlockH; r++)
        {
            uint32* __restrict pDstRow =
                pTarget + (size_t)r * (size_t)nTargetWidth + xBase;
            memcpy(pDstRow, outTile[r], (size_t)nTileW * sizeof(uint32));
        }
    }
}

static void* ResampleSeparable_Generic_Core(CSize clippedTargetSize,
                                            CSize sourceSize,
                                            const void* pPixels,
                                            int nChannels,
                                            const FilterKernelBlock& kernelsX,
                                            const FilterKernelBlock& kernelsY,
                                            int nFilterOffsetX,
                                            int nFilterOffsetY,
                                            int nFirstX,
                                            int nLastX,
                                            uint32 nStartX_FP,
                                            uint32 nIncrementX_FP,
                                            uint32 nStartY_FP,
                                            uint32 nIncrementY_FP,
                                            uint8* pTarget)
{
    if (pPixels == NULL || pTarget == NULL ||
        (nChannels != 3 && nChannels != 4) || nFirstX < 0 || nLastX < nFirstX ||
        nLastX >= sourceSize.cx)
    {
        return NULL;
    }

    const int nSpanX = nLastX - nFirstX + 1;
    const size_t nColPlaneElems = (size_t)nSpanX * 8;
    int16* pColBuf =
        (int16*)_aligned_malloc(nColPlaneElems * 3 * sizeof(int16), 64);
    if (pColBuf == NULL)
    {
        return NULL;
    }
    int16* pColB = pColBuf;
    int16* pColG = pColBuf + nColPlaneElems;
    int16* pColR = pColBuf + nColPlaneElems * 2;

    const size_t nSrcStride =
        (size_t)Helpers::DoPadding(sourceSize.cx * nChannels, 4);
    const uint8* pSrcBase =
        (const uint8*)pPixels + (size_t)nFirstX * (size_t)nChannels;
    const int cTileW = 64;

    uint32 nCurY = nStartY_FP;
    for (int yBase = 0; yBase < clippedTargetSize.cy; yBase += 8)
    {
        const int nBlockH = min(8, clippedTargetSize.cy - yBase);
        int baseY[8];
        int lenY[8];
        const int16* weightsY[8];
        for (int r = 0; r < nBlockH; r++)
        {
            const FilterKernel* pKernel =
                kernelsY.Indices[yBase + r + nFilterOffsetY];
            baseY[r] = (int)(nCurY >> 16) - pKernel->FilterOffset;
            lenY[r] = pKernel->FilterLen;
            weightsY[r] = pKernel->Kernel;
            nCurY += nIncrementY_FP;
        }

        // Pass 1: Vertical Y-pass directly from uint8 BGR/BGRA into L2-resident
        // column-major 8-row blocks
        for (int xTile = 0; xTile < nSpanX; xTile += cTileW)
        {
            const int nCount = min(cTileW, nSpanX - xTile);
            for (int r = 0; r < nBlockH; r++)
            {
                VerticalFilterRowTileToCol8(
                    pSrcBase, nSrcStride, nChannels, baseY[r], lenY[r],
                    weightsY[r], xTile, nCount, r, pColB, pColG, pColR);
            }
            if (nBlockH < 8)
            {
                for (int k = 0; k < nCount; k++)
                {
                    size_t off = (size_t)(xTile + k) * 8;
                    for (int r = nBlockH; r < 8; r++)
                    {
                        pColB[off + r] = 0;
                        pColG[off + r] = 0;
                        pColR[off + r] = 0;
                    }
                }
            }
        }

        // Pass 2: Horizontal X-pass over 8 contiguous row lanes -> BGRA DIB
        uint32* pDstBlock =
            (uint32*)pTarget + (size_t)yBase * (size_t)clippedTargetSize.cx;
        HorizontalFilterBlock8ToDIB(pColB, pColG, pColR, pDstBlock,
                                    clippedTargetSize.cx, nBlockH, nStartX_FP,
                                    nIncrementX_FP, kernelsX, nFilterOffsetX);
    }

    _aligned_free(pColBuf);
    return pTarget;
}

static void* SampleDown_HQ_Generic_Core(CSize fullTargetSize,
                                        CPoint fullTargetOffset,
                                        CSize clippedTargetSize,
                                        CSize sourceSize,
                                        const void* pPixels,
                                        int nChannels,
                                        double dSharpen,
                                        EFilterType eFilter,
                                        uint8* pTarget)
{
    CAutoFilter filterY(sourceSize.cy, fullTargetSize.cy, dSharpen, eFilter);
    const FilterKernelBlock& kernelsY = filterY.Kernels();
    CAutoFilter filterX(sourceSize.cx, fullTargetSize.cx, dSharpen, eFilter);
    const FilterKernelBlock& kernelsX = filterX.Kernels();
    if (kernelsY.Indices == NULL || kernelsX.Indices == NULL)
    {
        return NULL;
    }

    uint32 nIncrementX =
        (((uint32)sourceSize.cx) << 16) / (uint32)fullTargetSize.cx + 1;
    uint32 nIncrementY =
        (((uint32)sourceSize.cy) << 16) / (uint32)fullTargetSize.cy + 1;

    uint32 nIncOffsetX = (nIncrementX - 65536u) >> 1;
    uint32 nIncOffsetY = (nIncrementY - 65536u) >> 1;
    int nFirstX =
        (int)((nIncOffsetX + nIncrementX * (uint32)fullTargetOffset.x) >> 16);
    nFirstX =
        max(0, nFirstX - kernelsX.Indices[fullTargetOffset.x]->FilterOffset);
    int nLastX = (int)((nIncOffsetX +
                        nIncrementX * (uint32)(fullTargetOffset.x +
                                               clippedTargetSize.cx - 1)) >>
                       16);
    FilterKernel* pLastXFilter =
        kernelsX.Indices[fullTargetOffset.x + clippedTargetSize.cx - 1];
    nLastX = min(sourceSize.cx - 1, nLastX - pLastXFilter->FilterOffset +
                                        pLastXFilter->FilterLen - 1);
    uint32 nStartX = nIncOffsetX + nIncrementX * (uint32)fullTargetOffset.x -
                     65536u * (uint32)nFirstX;
    uint32 nStartY = nIncOffsetY + nIncrementY * (uint32)fullTargetOffset.y;

    double t1 = Helpers::GetExactTickCount();
    void* pResult = ResampleSeparable_Generic_Core(
        clippedTargetSize, sourceSize, pPixels, nChannels, kernelsX, kernelsY,
        fullTargetOffset.x, fullTargetOffset.y, nFirstX, nLastX, nStartX,
        nIncrementX, nStartY, nIncrementY, pTarget);
    double t2 = Helpers::GetExactTickCount();

    if (pResult != NULL)
    {
        std::lock_guard<std::mutex> lock(s_timingInfoMutex);
        swprintf_s(s_TimingInfo, 256, L"Generic separable: %.2f ms", t2 - t1);
    }
    return pResult;
}

static void* SampleUp_HQ_Generic_Core(CSize fullTargetSize,
                                      CPoint fullTargetOffset,
                                      CSize clippedTargetSize,
                                      CSize sourceSize,
                                      const void* pPixels,
                                      int nChannels,
                                      uint8* pTarget)
{
    CAutoFilter filterY(sourceSize.cy, fullTargetSize.cy, 0.0,
                        Filter_Upsampling_Bicubic);
    const FilterKernelBlock& kernelsY = filterY.Kernels();
    CAutoFilter filterX(sourceSize.cx, fullTargetSize.cx, 0.0,
                        Filter_Upsampling_Bicubic);
    const FilterKernelBlock& kernelsX = filterX.Kernels();
    if (kernelsY.Indices == NULL || kernelsX.Indices == NULL)
    {
        return NULL;
    }

    uint32 nIncrementX = (uint32)(65536 * (uint32)(sourceSize.cx - 1) /
                                  (uint32)(fullTargetSize.cx - 1));
    uint32 nIncrementY = (uint32)(65536 * (uint32)(sourceSize.cy - 1) /
                                  (uint32)(fullTargetSize.cy - 1));

    int nFirstX = (int)((nIncrementX * (uint32)fullTargetOffset.x) >> 16);
    nFirstX =
        max(0, nFirstX - kernelsX.Indices[fullTargetOffset.x]->FilterOffset);
    int nLastX = (int)((nIncrementX * (uint32)(fullTargetOffset.x +
                                               clippedTargetSize.cx - 1)) >>
                       16);
    FilterKernel* pLastXFilter =
        kernelsX.Indices[fullTargetOffset.x + clippedTargetSize.cx - 1];
    nLastX = min(sourceSize.cx - 1, nLastX - pLastXFilter->FilterOffset +
                                        pLastXFilter->FilterLen - 1);
    uint32 nStartX =
        nIncrementX * (uint32)fullTargetOffset.x - 65536u * (uint32)nFirstX;
    uint32 nStartY = nIncrementY * (uint32)fullTargetOffset.y;

    return ResampleSeparable_Generic_Core(
        clippedTargetSize, sourceSize, pPixels, nChannels, kernelsX, kernelsY,
        fullTargetOffset.x, fullTargetOffset.y, nFirstX, nLastX, nStartX,
        nIncrementX, nStartY, nIncrementY, pTarget);
}

/////////////////////////////////////////////////////////////////////////////////////////////
// Bicubic resize (C++ implementation)
/////////////////////////////////////////////////////////////////////////////////////////////

void* CBasicProcessing::SampleUp_HQ(CSize fullTargetSize,
                                    CPoint fullTargetOffset,
                                    CSize clippedTargetSize,
                                    CSize sourceSize,
                                    const void* pPixels,
                                    int nChannels)
{
    if (pPixels == NULL || fullTargetSize.cx < 2 || fullTargetSize.cy < 2 ||
        sourceSize.cx <= 0 || sourceSize.cy <= 0 || clippedTargetSize.cx <= 0 ||
        clippedTargetSize.cy <= 0 || fullTargetOffset.x < 0 ||
        fullTargetOffset.y < 0 ||
        fullTargetOffset.x + clippedTargetSize.cx > fullTargetSize.cx ||
        fullTargetOffset.y + clippedTargetSize.cy > fullTargetSize.cy)
    {
        return NULL;
    }
    size_t nPixels = 0;
    if (!CalcElementCount(clippedTargetSize.cx, clippedTargetSize.cy, 4,
                          nPixels))
    {
        return NULL;
    }
    uint8* pDIB = new (std::nothrow) uint8[nPixels * 4];
    if (pDIB == NULL)
    {
        return NULL;
    }

    CProcessingThreadPool& threadPool = CProcessingThreadPool::This();
    CRequestUpDownSampling request(pPixels, sourceSize, pDIB, fullTargetSize,
                                   fullTargetOffset, clippedTargetSize,
                                   nChannels, 0.0, Filter_Upsampling_Bicubic,
                                   SSE, true);
    if (!threadPool.Process(&request))
    {
        delete[] pDIB;
        return NULL;
    }
    return pDIB;
}

/////////////////////////////////////////////////////////////////////////////////////////////
// High quality downsampling (C++ implementation)
/////////////////////////////////////////////////////////////////////////////////////////////

void* CBasicProcessing::SampleDown_HQ(CSize fullTargetSize,
                                      CPoint fullTargetOffset,
                                      CSize clippedTargetSize,
                                      CSize sourceSize,
                                      const void* pPixels,
                                      int nChannels,
                                      double dSharpen,
                                      EFilterType eFilter)
{
    if (pPixels == NULL || fullTargetSize.cx <= 0 || fullTargetSize.cy <= 0 ||
        sourceSize.cx <= 0 || sourceSize.cy <= 0 || clippedTargetSize.cx <= 0 ||
        clippedTargetSize.cy <= 0 || fullTargetOffset.x < 0 ||
        fullTargetOffset.y < 0 ||
        fullTargetOffset.x + clippedTargetSize.cx > fullTargetSize.cx ||
        fullTargetOffset.y + clippedTargetSize.cy > fullTargetSize.cy)
    {
        return NULL;
    }
    size_t nPixels = 0;
    if (!CalcElementCount(clippedTargetSize.cx, clippedTargetSize.cy, 4,
                          nPixels))
    {
        return NULL;
    }
    uint8* pDIB = new (std::nothrow) uint8[nPixels * 4];
    if (pDIB == NULL)
    {
        return NULL;
    }

    CProcessingThreadPool& threadPool = CProcessingThreadPool::This();
    CRequestUpDownSampling request(pPixels, sourceSize, pDIB, fullTargetSize,
                                   fullTargetOffset, clippedTargetSize,
                                   nChannels, dSharpen, eFilter, SSE, true);
    if (!threadPool.Process(&request))
    {
        delete[] pDIB;
        return NULL;
    }
    return pDIB;
}

#if defined(JPEGVIEW_USE_HANDWRITTEN_SIMD) && JPEGVIEW_USE_HANDWRITTEN_SIMD

/////////////////////////////////////////////////////////////////////////////////////////////
// High quality downsampling (Helpers for SSE and MMX implementation)
/////////////////////////////////////////////////////////////////////////////////////////////

// Rotates a line of 'simdPixelsPerRegister' pixels from source to targt
inline static const int16* RotateLine(const int16* pSource,
                                      int16* pTarget,
                                      int nIncTargetLine,
                                      int simdPixelsPerRegister)
{
    for (int i = 0; i < simdPixelsPerRegister - 1; i++)
    {
        *pTarget = *pSource++;
        pTarget += nIncTargetLine;
    }
    *pTarget = *pSource++;

    return pSource;
}

inline static const int16* RotateLineToDIB_1(const int16* pSource,
                                             uint8* pTarget,
                                             int nIncTargetLine,
                                             int simdPixelsPerRegister)
{
    const int FP_05 =
        42;  // 0.5 (actually a bit more) in fixed point, improves rounding
    for (int i = 0; i < simdPixelsPerRegister - 1; i++)
    {
        *((uint32*)pTarget) = ALPHA_OPAQUE | ((*pSource + FP_05) >> 6);
        pSource++;
        pTarget += nIncTargetLine;
    }
    *((uint32*)pTarget) = ALPHA_OPAQUE | ((*pSource + FP_05) >> 6);
    pSource++;

    return pSource;
}

inline static const int16* RotateLineToDIB(const int16* pSource,
                                           uint8* pTarget,
                                           int nIncTargetLine,
                                           int simdPixelsPerRegister)
{
    const int FP_05 = 42;
    for (int i = 0; i < simdPixelsPerRegister - 1; i++)
    {
        *pTarget = (uint8)((*pSource++ + FP_05) >> 6);
        pTarget += nIncTargetLine;
    }
    *pTarget = (uint8)((*pSource++ + FP_05) >> 6);

    return pSource;
}

// Rotate a block in a CXMMImage. Blockwise rotation is needed because with
// normal rotation, trashing occurs, making rotation a very slow operation. The
// input format is what the ResizeYCore() method outputs:
// RRRRRRRRGGGGGGGGBBBBBBBB... (blocks of 'simdPixelsPerRegister' pixels of a
// channel). After rotation, the format is line interleaved again:
// RRRRRRRRRRR...
// GGGGGGGGGGG...
// BBBBBBBBBBB...
static void RotateBlock(const int16* pSrc,
                        int16* pTgt,
                        int nWidth,
                        int nHeight,
                        int nXStart,
                        int nYStart,
                        int nBlockWidth,
                        int nBlockHeight,
                        int simdPixelsPerRegister)
{
    int nPaddedWidth = Helpers::DoPadding(nWidth, simdPixelsPerRegister);
    int nPaddedHeight = Helpers::DoPadding(nHeight, simdPixelsPerRegister);
    int nIncTargetChannel = nPaddedHeight;
    int nIncTargetLine = nIncTargetChannel * 3;
    int nIncSource = nPaddedWidth * 3 - nBlockWidth * 3;
    const int16* pSource =
        pSrc + (size_t)nPaddedWidth * 3 * (size_t)nYStart + (size_t)nXStart * 3;
    int16* pTarget =
        pTgt + (size_t)nPaddedHeight * 3 * (size_t)nXStart + nYStart;
    int16* pStartYPtr = pTarget;
    int nLoopX = Helpers::DoPadding(nBlockWidth, simdPixelsPerRegister) /
                 simdPixelsPerRegister;
    int nTargetIncrement =
        ((simdPixelsPerRegister - 1) * nIncTargetLine) + nIncTargetChannel;

    for (int i = 0; i < nBlockHeight; i++)
    {
        for (int j = 0; j < nLoopX; j++)
        {
            pSource = RotateLine(pSource, pTarget, nIncTargetLine,
                                 simdPixelsPerRegister);
            pTarget += nIncTargetChannel;
            pSource = RotateLine(pSource, pTarget, nIncTargetLine,
                                 simdPixelsPerRegister);
            pTarget += nIncTargetChannel;
            pSource = RotateLine(pSource, pTarget, nIncTargetLine,
                                 simdPixelsPerRegister);
            pTarget += nTargetIncrement;
        }
        pStartYPtr++;
        pTarget = pStartYPtr;
        pSource += nIncSource;
    }
}

// Same as above, directly rotates into a 32 bpp DIB
static void RotateBlockToDIB(const int16* pSrc,
                             uint8* pTgt,
                             int nWidth,
                             int nHeight,
                             int nXStart,
                             int nYStart,
                             int nBlockWidth,
                             int nBlockHeight,
                             int simdPixelsPerRegister)
{
    int nPaddedWidth = Helpers::DoPadding(nWidth, simdPixelsPerRegister);
    int nIncTargetLine = nHeight * 4;
    int nIncSource = nPaddedWidth * 3 - nBlockWidth * 3;
    const int16* pSource =
        pSrc + (size_t)nPaddedWidth * 3 * (size_t)nYStart + (size_t)nXStart * 3;
    uint8* pTarget =
        pTgt + (size_t)nHeight * 4 * (size_t)nXStart + (size_t)nYStart * 4;
    uint8* pStartYPtr = pTarget;
    int nLoopX = Helpers::DoPadding(nBlockWidth, simdPixelsPerRegister) /
                 simdPixelsPerRegister;
    int nTargetIncrement = simdPixelsPerRegister * nIncTargetLine - 2;

    for (int i = 0; i < nBlockHeight; i++)
    {
        for (int j = 0; j < nLoopX; j++)
        {
            pSource = RotateLineToDIB_1(pSource, pTarget, nIncTargetLine,
                                        simdPixelsPerRegister);
            pTarget++;
            pSource = RotateLineToDIB(pSource, pTarget, nIncTargetLine,
                                      simdPixelsPerRegister);
            pTarget++;
            pSource = RotateLineToDIB(pSource, pTarget, nIncTargetLine,
                                      simdPixelsPerRegister);
            pTarget += nTargetIncrement;
        }
        pStartYPtr += 4;
        pTarget = pStartYPtr;
        pSource += nIncSource;
    }
}

// RotateFlip the source image by 90 deg and return rotated image
// RotateFlip is invertible: img = RotateFlip(RotateFlip(img))
static CXMMImage* Rotate(const CXMMImage* pSourceImg, int simdPixelsPerRegister)
{
    CXMMImage* targetImage =
        new CXMMImage(pSourceImg->GetHeight(), pSourceImg->GetWidth(), true,
                      simdPixelsPerRegister);
    if (targetImage->AlignedPtr() == NULL)
    {
        delete targetImage;
        return NULL;
    }
    const int16* pSource = (const int16*)pSourceImg->AlignedPtr();
    int16* pTarget = (int16*)targetImage->AlignedPtr();

    const int cnBlockSize = 32;
    int nX = 0, nY = 0;
    while (nY < pSourceImg->GetHeight())
    {
        nX = 0;
        while (nX < pSourceImg->GetWidth())
        {
            RotateBlock(pSource, pTarget, pSourceImg->GetWidth(),
                        pSourceImg->GetHeight(), nX, nY,
                        min(cnBlockSize,
                            pSourceImg->GetPaddedWidth() -
                                nX),  // !! here we need to use the padded width
                        min(cnBlockSize, pSourceImg->GetHeight() - nY),
                        simdPixelsPerRegister);
            nX += cnBlockSize;
        }
        nY += cnBlockSize;
    }

    return targetImage;
}

// RotateFlip the source image by 90 deg and return rotated image as 32 bpp DIB
static void* RotateToDIB(const CXMMImage* pSourceImg,
                         int simdPixelsPerRegister,
                         uint8* pTarget = NULL)
{
    const int16* pSource = (const int16*)pSourceImg->AlignedPtr();
    if (pTarget == NULL)
    {
        size_t nPixels = 0;
        if (!CalcElementCount(pSourceImg->GetHeight(),
                              Helpers::DoPadding(pSourceImg->GetWidth(),
                                                 simdPixelsPerRegister),
                              4, nPixels))
        {
            return NULL;
        }
        pTarget = new (std::nothrow) uint8[nPixels * 4];
        if (pTarget == NULL)
        {
            return NULL;
        }
    }

    const int cnBlockSize = 32;
    int nX = 0, nY = 0;
    while (nY < pSourceImg->GetHeight())
    {
        nX = 0;
        while (nX < pSourceImg->GetWidth())
        {
            RotateBlockToDIB(
                pSource, pTarget, pSourceImg->GetWidth(),
                pSourceImg->GetHeight(), nX, nY,
                min(cnBlockSize,
                    pSourceImg->GetPaddedWidth() -
                        nX),  // !! here we need to use the padded width
                min(cnBlockSize, pSourceImg->GetHeight() - nY),
                simdPixelsPerRegister);

            nX += cnBlockSize;
        }
        nY += cnBlockSize;
    }

    return pTarget;
}

/////////////////////////////////////////////////////////////////////////////////////////////
// High quality filtering (SSE implementation)
/////////////////////////////////////////////////////////////////////////////////////////////

#if defined(_M_AMD64) || defined(_M_X64)
// Apply filter in y direction in SSE
// No inline assembly is supported in 64 bit mode, thus intrinsics are used
// instead. nSourceHeight: Height of source image, only here to match interface
// of C++ implementation nTargetHeight: Height of target image after resampling
// nWidth: Width of source image
// nStartY_FP: 16.16 fixed point number, denoting the y-start subpixel
// coordinate nStartX: Start of filtering in x-direction (not an FP number)
// nIncrementY_FP: 16.16 fixed point number, denoting the increment for the y
// coordinates filter: filter to apply nFilterOffset: Offset into filter (to
// filter.Indices array) pSourceImg: Source image The filter is applied to
// 'nTargetHeight' rows of the input image at positions nStartY_FP,
// nStartY_FP+nIncrementY_FP, ... In X direction, the filter is applied starting
// from column /nStartX\ to (including) \nStartX+nWidth-1/ where the /\ symbol
// denotes padding to lower 8 pixel boundary and \/ padding to the upper 8 pixel
// boundary.
static CXMMImage* ApplyFilter_SSE(int /*nSourceHeight*/,
                                  int nTargetHeight,
                                  int nWidth,
                                  uint32 nStartY_FP,
                                  int nStartX,
                                  uint32 nIncrementY_FP,
                                  const XMMFilterKernelBlock& filter,
                                  int nFilterOffset,
                                  const CXMMImage* pSourceImg)
{
    if (pSourceImg == NULL || pSourceImg->AlignedPtr() == NULL ||
        filter.Indices == NULL || nTargetHeight <= 0 || nWidth <= 0 ||
        nStartX < 0 || nFilterOffset < 0)
    {
        return NULL;
    }

    int nStartXAligned = nStartX & ~7;
    int nEndXAligned = (nStartX + nWidth + 7) & ~7;
    CXMMImage* tempImage =
        new CXMMImage(nEndXAligned - nStartXAligned, nTargetHeight, 8);
    if (tempImage->AlignedPtr() == NULL)
    {
        delete tempImage;
        return NULL;
    }

    uint32 nCurY = nStartY_FP;
    size_t nChannelLenBytes =
        (size_t)pSourceImg->GetPaddedWidth() * sizeof(short);
    size_t nRowLenBytes = nChannelLenBytes * 3;
    int nNumberOfBlocksX = (nEndXAligned - nStartXAligned) >> 3;
    const uint8* pSourceStart = (const uint8*)pSourceImg->AlignedPtr() +
                                (size_t)nStartXAligned * sizeof(short);
    XMMFilterKernel** pKernelIndexStart = filter.Indices;

    DECLARE_ALIGNED_DQWORD(
        ONE_XMM,
        16383 - 42);  // 1.0 in fixed point notation, minus rounding correction

    __m128i xmm0 = *((__m128i*)ONE_XMM);
    __m128i xmm1 = _mm_setzero_si128();
    __m128i xmm2;
    __m128i xmm3;
    __m128i xmm4 = _mm_setzero_si128();
    __m128i xmm5 = _mm_setzero_si128();
    __m128i xmm6 = _mm_setzero_si128();
    __m128i xmm7;

    __m128i* pDestination = (__m128i*)tempImage->AlignedPtr();

    for (int y = 0; y < nTargetHeight; y++)
    {
        uint32 nCurYInt = nCurY >> 16;  // integer part of Y
        int filterIndex = y + nFilterOffset;
        XMMFilterKernel* pKernel = pKernelIndexStart[filterIndex];
        int filterLen = pKernel->FilterLen;
        int filterOffset = pKernel->FilterOffset;
        const __m128i* pFilterStart = (__m128i*)&(pKernel->Kernel);
        const __m128i* pSourceRow =
            (const __m128i*)(pSourceStart +
                             (ptrdiff_t)((int)nCurYInt - filterOffset) *
                                 (ptrdiff_t)nRowLenBytes);

        for (int x = 0; x < nNumberOfBlocksX; x++)
        {
            const __m128i* pSource = pSourceRow;
            const __m128i* pFilter = pFilterStart;
            xmm4 = _mm_setzero_si128();
            xmm5 = _mm_setzero_si128();
            xmm6 = _mm_setzero_si128();
            for (int i = 0; i < filterLen; i++)
            {
                xmm7 = *pFilter;

                // the pixel data RED channel
                xmm2 = *pSource;
                xmm2 = _mm_add_epi16(xmm2, xmm2);
                xmm2 = _mm_mulhi_epi16(xmm2, xmm7);
                xmm2 = _mm_add_epi16(xmm2, xmm2);
                xmm4 = _mm_adds_epi16(xmm4, xmm2);
                pSource = (__m128i*)((uint8*)pSource + nChannelLenBytes);

                // the pixel data GREEN channel
                xmm3 = *pSource;
                xmm3 = _mm_add_epi16(xmm3, xmm3);
                xmm3 = _mm_mulhi_epi16(xmm3, xmm7);
                xmm3 = _mm_add_epi16(xmm3, xmm3);
                xmm5 = _mm_adds_epi16(xmm5, xmm3);
                pSource = (__m128i*)((uint8*)pSource + nChannelLenBytes);

                // the pixel data BLUE channel
                xmm2 = *pSource;
                xmm2 = _mm_add_epi16(xmm2, xmm2);
                xmm2 = _mm_mulhi_epi16(xmm2, xmm7);
                xmm2 = _mm_add_epi16(xmm2, xmm2);
                xmm6 = _mm_adds_epi16(xmm6, xmm2);
                pSource = (__m128i*)((uint8*)pSource + nChannelLenBytes);

                pFilter++;
            }

            // limit to range 0 (in xmm1), 16383-42 (in xmm0)
            xmm4 = _mm_min_epi16(xmm4, xmm0);
            xmm5 = _mm_min_epi16(xmm5, xmm0);
            xmm6 = _mm_min_epi16(xmm6, xmm0);

            xmm1 = _mm_setzero_si128();

            xmm4 = _mm_max_epi16(xmm4, xmm1);
            xmm5 = _mm_max_epi16(xmm5, xmm1);
            xmm6 = _mm_max_epi16(xmm6, xmm1);

            // store result in blocks
            *pDestination++ = xmm4;
            *pDestination++ = xmm5;
            *pDestination++ = xmm6;

            pSourceRow++;
        };

        nCurY += nIncrementY_FP;
    };

    return tempImage;
}

#elif defined(_M_IX86)
// Apply filter in y direction in SSE
// nSourceHeight: Height of source image, only here to match interface of C++
// implementation nTargetHeight: Height of target image after resampling nWidth:
// Width of source image nStartY_FP: 16.16 fixed point number, denoting the
// y-start subpixel coordinate nStartX: Start of filtering in x-direction (not
// an FP number) nIncrementY_FP: 16.16 fixed point number, denoting the
// increment for the y coordinates filter: filter to apply nFilterOffset: Offset
// into filter (to filter.Indices array) pSourceImg: Source image The filter is
// applied to 'nTargetHeight' rows of the input image at positions nStartY_FP,
// nStartY_FP+nIncrementY_FP, ... In X direction, the filter is applied starting
// from column /nStartX\ to (including) \nStartX+nWidth-1/ where the /\ symbol
// denotes padding to lower 8 pixel boundary and \/ padding to the upper 8 pixel
// boundary.
static CXMMImage* ApplyFilter_SSE(int /*nSourceHeight*/,
                                  int nTargetHeight,
                                  int nWidth,
                                  uint32 nStartY_FP,
                                  int nStartX,
                                  uint32 nIncrementY_FP,
                                  const XMMFilterKernelBlock& filter,
                                  int nFilterOffset,
                                  const CXMMImage* pSourceImg)
{
    if (pSourceImg == NULL || pSourceImg->AlignedPtr() == NULL ||
        filter.Indices == NULL || nTargetHeight <= 0 || nWidth <= 0 ||
        nStartX < 0 || nFilterOffset < 0)
    {
        return NULL;
    }
    int nStartXAligned = nStartX & ~7;
    int nEndXAligned = (nStartX + nWidth + 7) & ~7;
    CXMMImage* tempImage =
        new CXMMImage(nEndXAligned - nStartXAligned, nTargetHeight, 8);
    if (tempImage->AlignedPtr() == NULL)
    {
        delete tempImage;
        return NULL;
    }
    int16* pDest = (int16*)tempImage->AlignedPtr();

    uint32 nCurY = nStartY_FP;
    int nChannelLenBytes = pSourceImg->GetPaddedWidth() * 2;
    int nRowLenBytes = nChannelLenBytes * 3;
    int nLoopY = 0;
    int nLoopXStart = (nEndXAligned - nStartXAligned) >> 3;
    int nLoopX = nLoopXStart;
    const uint8* pSourceStart =
        (const uint8*)pSourceImg->AlignedPtr() + nStartXAligned * 2;
    void* pKernelIndexStart = &(filter.Indices[0]);
    int nFilterLen;
    void* pFilterStart;
    DECLARE_ALIGNED_DQWORD(pFPONE, 16383 - 42);

    _asm {
		mov ebx, pFPONE
		movdqa xmm0, [ebx]  // this value remains in mm0, it represents 1.0 in fixed point
               // format
		mov edi, pDest
		
startYLoop:
		mov eax, nCurY
		shr eax, 16  // integer part of Y

		mov ebx, nLoopY
		add ebx, nFilterOffset
		mov ecx, pKernelIndexStart
		mov ecx, [ecx + 4*ebx]  // now the address of the XMM filter kernel to use is in ecx
		mov ebx, [ecx]  // filter length is in ebx
		mov edx, [ecx + 4]  // filter offset is in edx
		add ecx, 16  // ecx now on first filter element

		sub eax, edx  // subtract the filter offset
		mul nRowLenBytes
		add eax, pSourceStart  // source start in eax

             // For the row loop, the following register allocations are done.
             // These registers are not touched in the pixel loop.
             // EDX: Length of one row per channel, fixed
             // ESI: Source pixel ptr for row loop
             // EDI: Target pixel ptr for row loop
		mov edx, nChannelLenBytes
		mov esi, eax
		mov nFilterLen, ebx
		mov pFilterStart, ecx

startXLoop:
        // For the pixel loop, the following register allocations are done.
        // EAX: Source pixel ptr, incremented
        // EBX: Filter length, decremented
        // ECX: Filter kernel ptr, incremented

        // pixel loop init, eight pixels are calculated with SSE
		pxor   xmm4, xmm4  // filter sum R
		pxor   xmm5, xmm5  // filter sum G
		pxor   xmm6, xmm6  // filter sum B

FilterKernelLoop:
		movdqa xmm7, [ecx]  // load kernel element
		movdqa xmm2, [eax]  // the pixel data RED channel
		paddw  xmm2, xmm2
		pmulhw xmm2, xmm7
		paddw  xmm2, xmm2
		paddsw xmm4, xmm2
		add    eax, edx
		movdqa xmm3, [eax]  // the pixel data GREEN channel
		paddw  xmm3, xmm3
		pmulhw xmm3, xmm7
		paddw  xmm3, xmm3
		paddsw xmm5, xmm3
		add    eax, edx
		movdqa xmm2, [eax]  // the pixel data BLUE channel
		paddw  xmm2, xmm2
		pmulhw xmm2, xmm7
		paddw  xmm2, xmm2
		paddsw xmm6, xmm2
		add    eax, edx
		add    ecx, 16  // next kernel element
		sub    ebx, 1
		jnz    FilterKernelLoop

             // min-max to 0, 16383-42
		pminsw xmm4, xmm0
		pminsw xmm5, xmm0
		pminsw xmm6, xmm0
		pxor   xmm1, xmm1
		pmaxsw xmm4, xmm1
		pmaxsw xmm5, xmm1
		pmaxsw xmm6, xmm1

             // store result in blocks
		movdqa [edi], xmm4
		movdqa [edi + 16], xmm5
		movdqa [edi + 32], xmm6
		add   edi, 48
		add   esi, 16

		mov eax, esi  // prepare for next 8 pixels of row
		mov ebx, nFilterLen
		mov ecx, pFilterStart

		dec nLoopX
		jnz startXLoop

		mov eax, nLoopXStart
		mov nLoopX, eax
		mov eax, nCurY
		add eax, nIncrementY_FP
		mov nCurY, eax
		mov ecx, nLoopY
		inc ecx
		mov nLoopY, ecx
		cmp ecx, nTargetHeight
		jl  startYLoop
    }

    return tempImage;
}

CXMMImage* ApplyFilter_AVX(int /*nSourceHeight*/,
                           int /*nTargetHeight*/,
                           int /*nWidth*/,
                           uint32 /*nStartY_FP*/,
                           int /*nStartX*/,
                           uint32 /*nIncrementY_FP*/,
                           const AVXFilterKernelBlock& /*filter*/,
                           int /*nFilterOffset*/,
                           const CXMMImage* /*pSourceImg*/)
{
    // not supported in 32 bit
    return NULL;
}

#else
static CXMMImage* ApplyFilter_SSE(int /*nSourceHeight*/,
                                  int /*nTargetHeight*/,
                                  int /*nWidth*/,
                                  uint32 /*nStartY_FP*/,
                                  int /*nStartX*/,
                                  uint32 /*nIncrementY_FP*/,
                                  const XMMFilterKernelBlock& /*filter*/,
                                  int /*nFilterOffset*/,
                                  const CXMMImage* /*pSourceImg*/)
{
    return NULL;
}

CXMMImage* ApplyFilter_AVX(int /*nSourceHeight*/,
                           int /*nTargetHeight*/,
                           int /*nWidth*/,
                           uint32 /*nStartY_FP*/,
                           int /*nStartX*/,
                           uint32 /*nIncrementY_FP*/,
                           const AVXFilterKernelBlock& /*filter*/,
                           int /*nFilterOffset*/,
                           const CXMMImage* /*pSourceImg*/)
{
    return NULL;
}
#endif

/////////////////////////////////////////////////////////////////////////////////////////////
// High quality filtering (MMX implementation)
/////////////////////////////////////////////////////////////////////////////////////////////

#if !defined(_M_IX86)
// Not used on non-x86 or 64-bit targets
static CXMMImage* ApplyFilter_MMX(int /*nSourceHeight*/,
                                  int /*nTargetHeight*/,
                                  int /*nWidth*/,
                                  uint32 /*nStartY_FP*/,
                                  int /*nStartX*/,
                                  uint32 /*nIncrementY_FP*/,
                                  const XMMFilterKernelBlock& /*filter*/,
                                  int /*nFilterOffset*/,
                                  const CXMMImage* /*pSourceImg*/)
{
    return NULL;
}
#else
// Apply filter in y direction in MMX
static CXMMImage* ApplyFilter_MMX(int /*nSourceHeight*/,
                                  int nTargetHeight,
                                  int nWidth,
                                  uint32 nStartY_FP,
                                  int nStartX,
                                  uint32 nIncrementY_FP,
                                  const XMMFilterKernelBlock& filter,
                                  int nFilterOffset,
                                  const CXMMImage* pSourceImg)
{
    if (pSourceImg == NULL || pSourceImg->AlignedPtr() == NULL ||
        filter.Indices == NULL || nTargetHeight <= 0 || nWidth <= 0 ||
        nStartX < 0 || nFilterOffset < 0)
    {
        return NULL;
    }
    int nStartXAligned = nStartX & ~7;
    int nEndXAligned = (nStartX + nWidth + 7) & ~7;
    CXMMImage* tempImage =
        new CXMMImage(nEndXAligned - nStartXAligned, nTargetHeight, 8);
    if (tempImage->AlignedPtr() == NULL)
    {
        delete tempImage;
        return NULL;
    }
    int16* pDest = (int16*)tempImage->AlignedPtr();

    uint32 nCurY = nStartY_FP;
    int nChannelLenBytes = pSourceImg->GetPaddedWidth() * 2;
    int nRowLenBytes = nChannelLenBytes * 3;
    int nLoopY = 0;
    int nLoopXStart = (nEndXAligned - nStartXAligned) / 8;
    int nLoopX = nLoopXStart;
    const uint8* pSourceStart =
        (const uint8*)pSourceImg->AlignedPtr() + nStartXAligned * 2;
    void* pKernelIndexStart = &(filter.Indices[0]);
    int nFilterLen;
    void* pFilterStart;
    int nSaveESI;
    DECLARE_ALIGNED_DQWORD(pFPONE, 16383 - 42);

    _asm {
		mov ebx, pFPONE
		movq mm0, [ebx]  // this value remains in mm0, it represents 1.0 in fixed point
               // format
		mov edi, pDest
		
startYLoop:
		mov eax, nCurY
		shr eax, 16  // integer part of Y

		mov ebx, nLoopY
		add ebx, nFilterOffset
		mov ecx, pKernelIndexStart
		mov ecx, [ecx + 4*ebx]  // now the address of the XMM filter kernel to use is in ecx
		mov ebx, [ecx]  // filter length is in ebx
		mov edx, [ecx + 4]  // filter offset is in edx
		add ecx, 16  // ecx now on first filter element

		sub eax, edx  // subtract the filter offset
		mul nRowLenBytes
		add eax, pSourceStart  // source start in eax

             // For the row loop, the following register allocations are done.
             // These registers are not touched in the pixel loop.
             // EDX: Length of one row per channel, fixed
             // ESI: Source pixel ptr for row loop
             // EDI: Target pixel ptr for row loop
		mov edx, nChannelLenBytes
		mov esi, eax
		mov nFilterLen, ebx
		mov pFilterStart, ecx

startXLoop:
        // For the pixel loop, the following register allocations are done.
        // EAX: Source pixel ptr, incremented
        // EBX: Filter length, decremented
        // ECX: Filter kernel ptr, incremented

		mov    nSaveESI, esi
		mov    esi, 2

Loop8Pixels:
        // pixel loop init, eight pixels are calculated with SSE
		pxor   mm4, mm4  // filter sum R
		pxor   mm5, mm5  // filter sum G
		pxor   mm6, mm6  // filter sum B

FilterKernelLoop:
		movq   mm7, [ecx]  // load kernel element
		movq   mm2, [eax]  // the pixel data RED channel
		paddw  mm2, mm2
		pmulhw mm2, mm7
		paddw  mm2, mm2
		paddsw mm4, mm2
		add    eax, edx
		movq   mm3, [eax]  // the pixel data GREEN channel
		paddw  mm3, mm3
		pmulhw mm3, mm7
		paddw  mm3, mm3
		paddsw mm5, mm3
		add    eax, edx
		movq   mm2, [eax]  // the pixel data BLUE channel
		paddw  mm2, mm2
		pmulhw mm2, mm7
		paddw  mm2, mm2
		paddsw mm6, mm2
		add    eax, edx
		add    ecx, 16  // next kernel element
		sub    ebx, 1
		jnz    FilterKernelLoop

             // min-max to 0, 16383-42
		pminsw mm4, mm0
		pminsw mm5, mm0
		pminsw mm6, mm0
		pxor   mm1, mm1
		pmaxsw mm4, mm1
		pmaxsw mm5, mm1
		pmaxsw mm6, mm1

             // store result in blocks
		movq [edi], mm4
		movq [edi + 16], mm5
		movq [edi + 32], mm6
		add   edi, 8
		mov   eax, nSaveESI
		add   eax, 8
		mov   ebx, nFilterLen
		mov   ecx, pFilterStart

		dec   esi
		jnz   Loop8Pixels
		
		mov   esi, nSaveESI
		add   esi, 16
		add   edi, 32

		mov eax, esi  // prepare for next 8 pixels of row
		mov ebx, nFilterLen
		mov ecx, pFilterStart

		dec nLoopX
		jnz startXLoop

		mov eax, nLoopXStart
		mov nLoopX, eax
		mov eax, nCurY
		add eax, nIncrementY_FP
		mov nCurY, eax
		mov ecx, nLoopY
		inc ecx
		mov nLoopY, ecx
		cmp ecx, nTargetHeight
		jl  startYLoop
		emms
    }

    return tempImage;
}
#endif

/////////////////////////////////////////////////////////////////////////////////////////////
// High quality down- and up-sampling (SIMD implementation)
/////////////////////////////////////////////////////////////////////////////////////////////

void* SampleDown_HQ_MMX_SSE_Core(CSize fullTargetSize,
                                 CPoint fullTargetOffset,
                                 CSize clippedTargetSize,
                                 CSize sourceSize,
                                 const void* pPixels,
                                 int nChannels,
                                 double dSharpen,
                                 EFilterType eFilter,
                                 bool bSSE,
                                 uint8* pTarget)
{
    CAutoXMMFilter filterY(sourceSize.cy, fullTargetSize.cy, dSharpen, eFilter);
    const XMMFilterKernelBlock& kernelsY = filterY.Kernels();
    CAutoXMMFilter filterX(sourceSize.cx, fullTargetSize.cx, dSharpen, eFilter);
    const XMMFilterKernelBlock& kernelsX = filterX.Kernels();
    if (kernelsY.Indices == NULL || kernelsX.Indices == NULL)
    {
        return NULL;
    }

    uint32 nIncrementX =
        (((uint32)sourceSize.cx) << 16) / (uint32)fullTargetSize.cx + 1;
    uint32 nIncrementY =
        (((uint32)sourceSize.cy) << 16) / (uint32)fullTargetSize.cy + 1;

    uint32 nIncOffsetX = (nIncrementX - 65536u) >> 1;
    uint32 nIncOffsetY = (nIncrementY - 65536u) >> 1;
    int nFirstX =
        (int)((nIncOffsetX + nIncrementX * (uint32)fullTargetOffset.x) >> 16);
    nFirstX =
        max(0, nFirstX - kernelsX.Indices[fullTargetOffset.x]->FilterOffset);
    int nLastX = (int)((nIncOffsetX +
                        nIncrementX * (uint32)(fullTargetOffset.x +
                                               clippedTargetSize.cx - 1)) >>
                       16);
    XMMFilterKernel* pLastXFilter =
        kernelsX.Indices[fullTargetOffset.x + clippedTargetSize.cx - 1];
    nLastX = min(sourceSize.cx - 1, nLastX - pLastXFilter->FilterOffset +
                                        pLastXFilter->FilterLen - 1);
    int nFirstY =
        (int)((nIncOffsetY + nIncrementY * (uint32)fullTargetOffset.y) >> 16);
    nFirstY =
        max(0, nFirstY - kernelsY.Indices[fullTargetOffset.y]->FilterOffset);
    int nLastY = (int)((nIncOffsetY +
                        nIncrementY * (uint32)(fullTargetOffset.y +
                                               clippedTargetSize.cy - 1)) >>
                       16);
    XMMFilterKernel* pLastYFilter =
        kernelsY.Indices[fullTargetOffset.y + clippedTargetSize.cy - 1];
    nLastY = min(sourceSize.cy - 1, nLastY - pLastYFilter->FilterOffset +
                                        pLastYFilter->FilterLen - 1);
    int nFilterOffsetX = fullTargetOffset.x;
    int nFilterOffsetY = fullTargetOffset.y;
    uint32 nStartX = nIncOffsetX + nIncrementX * (uint32)fullTargetOffset.x -
                     65536u * (uint32)nFirstX;
    uint32 nStartY = nIncOffsetY + nIncrementY * (uint32)fullTargetOffset.y -
                     65536u * (uint32)nFirstY;

    // Resize Y
    double t1 = Helpers::GetExactTickCount();
    CXMMImage* pImage1 =
        new CXMMImage(sourceSize.cx, sourceSize.cy, nFirstX, nLastX, nFirstY,
                      nLastY, pPixels, nChannels, 8);
    if (pImage1->AlignedPtr() == NULL)
    {
        delete pImage1;
        return NULL;
    }
    double t2 = Helpers::GetExactTickCount();
    CXMMImage* pImage2 =
        bSSE ? ApplyFilter_SSE(pImage1->GetHeight(), clippedTargetSize.cy,
                               pImage1->GetWidth(), nStartY, 0, nIncrementY,
                               kernelsY, nFilterOffsetY, pImage1)
             : ApplyFilter_MMX(pImage1->GetHeight(), clippedTargetSize.cy,
                               pImage1->GetWidth(), nStartY, 0, nIncrementY,
                               kernelsY, nFilterOffsetY, pImage1);
    delete pImage1;
    if (pImage2 == NULL)
    {
        return NULL;
    }
    double t3 = Helpers::GetExactTickCount();
    // Rotate
    CXMMImage* pImage3 = Rotate(pImage2, 8);
    delete pImage2;
    if (pImage3 == NULL)
    {
        return NULL;
    }
    double t4 = Helpers::GetExactTickCount();
    // Resize Y again
    CXMMImage* pImage4 =
        bSSE ? ApplyFilter_SSE(pImage3->GetHeight(), clippedTargetSize.cx,
                               clippedTargetSize.cy, nStartX, 0, nIncrementX,
                               kernelsX, nFilterOffsetX, pImage3)
             : ApplyFilter_MMX(pImage3->GetHeight(), clippedTargetSize.cx,
                               clippedTargetSize.cy, nStartX, 0, nIncrementX,
                               kernelsX, nFilterOffsetX, pImage3);
    delete pImage3;
    if (pImage4 == NULL)
    {
        return NULL;
    }
    double t5 = Helpers::GetExactTickCount();
    // Rotate back
    void* pTargetDIB = RotateToDIB(pImage4, 8, pTarget);
    double t6 = Helpers::GetExactTickCount();

    delete pImage4;

    {
        std::lock_guard<std::mutex> lock(s_timingInfoMutex);
        swprintf_s(s_TimingInfo, 256,
                   L"Create: %.2f, Filter1: %.2f, Rotate: %.2f, Filter2: %.2f, "
                   L"Rotate: %.2f",
                   t2 - t1, t3 - t2, t4 - t3, t5 - t4, t6 - t5);
    }

    return pTargetDIB;
}

void* SampleDown_HQ_AVX_Core(CSize fullTargetSize,
                             CPoint fullTargetOffset,
                             CSize clippedTargetSize,
                             CSize sourceSize,
                             const void* pPixels,
                             int nChannels,
                             double dSharpen,
                             EFilterType eFilter,
                             uint8* pTarget)
{
    CAutoAVXFilter filterY(sourceSize.cy, fullTargetSize.cy, dSharpen, eFilter);
    const AVXFilterKernelBlock& kernelsY = filterY.Kernels();
    CAutoAVXFilter filterX(sourceSize.cx, fullTargetSize.cx, dSharpen, eFilter);
    const AVXFilterKernelBlock& kernelsX = filterX.Kernels();
    if (kernelsY.Indices == NULL || kernelsX.Indices == NULL)
    {
        return NULL;
    }

    uint32 nIncrementX =
        (((uint32)sourceSize.cx) << 16) / (uint32)fullTargetSize.cx + 1;
    uint32 nIncrementY =
        (((uint32)sourceSize.cy) << 16) / (uint32)fullTargetSize.cy + 1;

    uint32 nIncOffsetX = (nIncrementX - 65536u) >> 1;
    uint32 nIncOffsetY = (nIncrementY - 65536u) >> 1;
    int nFirstX =
        (int)((nIncOffsetX + nIncrementX * (uint32)fullTargetOffset.x) >> 16);
    nFirstX =
        max(0, nFirstX - kernelsX.Indices[fullTargetOffset.x]->FilterOffset);
    int nLastX = (int)((nIncOffsetX +
                        nIncrementX * (uint32)(fullTargetOffset.x +
                                               clippedTargetSize.cx - 1)) >>
                       16);
    AVXFilterKernel* pLastXFilter =
        kernelsX.Indices[fullTargetOffset.x + clippedTargetSize.cx - 1];
    nLastX = min(sourceSize.cx - 1, nLastX - pLastXFilter->FilterOffset +
                                        pLastXFilter->FilterLen - 1);
    int nFirstY =
        (int)((nIncOffsetY + nIncrementY * (uint32)fullTargetOffset.y) >> 16);
    nFirstY =
        max(0, nFirstY - kernelsY.Indices[fullTargetOffset.y]->FilterOffset);
    int nLastY = (int)((nIncOffsetY +
                        nIncrementY * (uint32)(fullTargetOffset.y +
                                               clippedTargetSize.cy - 1)) >>
                       16);
    AVXFilterKernel* pLastYFilter =
        kernelsY.Indices[fullTargetOffset.y + clippedTargetSize.cy - 1];
    nLastY = min(sourceSize.cy - 1, nLastY - pLastYFilter->FilterOffset +
                                        pLastYFilter->FilterLen - 1);
    int nFilterOffsetX = fullTargetOffset.x;
    int nFilterOffsetY = fullTargetOffset.y;
    uint32 nStartX = nIncOffsetX + nIncrementX * (uint32)fullTargetOffset.x -
                     65536u * (uint32)nFirstX;
    uint32 nStartY = nIncOffsetY + nIncrementY * (uint32)fullTargetOffset.y -
                     65536u * (uint32)nFirstY;

    // Resize Y
    double t1 = Helpers::GetExactTickCount();
    CXMMImage* pImage1 =
        new CXMMImage(sourceSize.cx, sourceSize.cy, nFirstX, nLastX, nFirstY,
                      nLastY, pPixels, nChannels, 16);
    if (pImage1->AlignedPtr() == NULL)
    {
        delete pImage1;
        return NULL;
    }
    double t2 = Helpers::GetExactTickCount();
    CXMMImage* pImage2 = ApplyFilter_AVX(
        pImage1->GetHeight(), clippedTargetSize.cy, pImage1->GetWidth(),
        nStartY, 0, nIncrementY, kernelsY, nFilterOffsetY, pImage1);
    delete pImage1;
    if (pImage2 == NULL)
    {
        return NULL;
    }
    double t3 = Helpers::GetExactTickCount();
    // Rotate
    CXMMImage* pImage3 = Rotate(pImage2, 16);
    delete pImage2;
    if (pImage3 == NULL)
    {
        return NULL;
    }
    double t4 = Helpers::GetExactTickCount();
    // Resize Y again
    CXMMImage* pImage4 = ApplyFilter_AVX(
        pImage3->GetHeight(), clippedTargetSize.cx, clippedTargetSize.cy,
        nStartX, 0, nIncrementX, kernelsX, nFilterOffsetX, pImage3);
    delete pImage3;
    if (pImage4 == NULL)
    {
        return NULL;
    }
    double t5 = Helpers::GetExactTickCount();
    // Rotate back
    void* pTargetDIB = RotateToDIB(pImage4, 16, pTarget);
    double t6 = Helpers::GetExactTickCount();

    delete pImage4;

    {
        std::lock_guard<std::mutex> lock(s_timingInfoMutex);
        swprintf_s(s_TimingInfo, 256,
                   L"Create: %.2f, Filter1: %.2f, Rotate: %.2f, Filter2: %.2f, "
                   L"Rotate: %.2f",
                   t2 - t1, t3 - t2, t4 - t3, t5 - t4, t6 - t5);
    }

    return pTargetDIB;
}

void* SampleUp_HQ_MMX_SSE_Core(CSize fullTargetSize,
                               CPoint fullTargetOffset,
                               CSize clippedTargetSize,
                               CSize sourceSize,
                               const void* pPixels,
                               int nChannels,
                               bool bSSE,
                               uint8* pTarget)
{
    int nTargetWidth = clippedTargetSize.cx;
    int nTargetHeight = clippedTargetSize.cy;
    int nSourceWidth = sourceSize.cx;
    int nSourceHeight = sourceSize.cy;

    CAutoXMMFilter filterY(nSourceHeight, fullTargetSize.cy, 0.0,
                           Filter_Upsampling_Bicubic);
    const XMMFilterKernelBlock& kernelsY = filterY.Kernels();

    CAutoXMMFilter filterX(nSourceWidth, fullTargetSize.cx, 0.0,
                           Filter_Upsampling_Bicubic);
    const XMMFilterKernelBlock& kernelsX = filterX.Kernels();
    if (kernelsY.Indices == NULL || kernelsX.Indices == NULL)
    {
        return NULL;
    }

    uint32 nIncrementX = (uint32)(65536 * (uint32)(nSourceWidth - 1) /
                                  (uint32)(fullTargetSize.cx - 1));
    uint32 nIncrementY = (uint32)(65536 * (uint32)(nSourceHeight - 1) /
                                  (uint32)(fullTargetSize.cy - 1));

    int nFirstX =
        max(0, int((nIncrementX * (uint32)fullTargetOffset.x) >> 16) - 1);
    int nLastX = min(
        sourceSize.cx - 1,
        int(((nIncrementX * (uint32)(fullTargetOffset.x + nTargetWidth - 1)) >>
             16) +
            2));
    int nFirstY =
        max(0, int((nIncrementY * (uint32)fullTargetOffset.y) >> 16) - 1);
    int nLastY = min(
        sourceSize.cy - 1,
        int(((nIncrementY * (uint32)(fullTargetOffset.y + nTargetHeight - 1)) >>
             16) +
            2));
    int nFilterOffsetX = fullTargetOffset.x;
    int nFilterOffsetY = fullTargetOffset.y;
    uint32 nStartX =
        nIncrementX * (uint32)fullTargetOffset.x - 65536u * (uint32)nFirstX;
    uint32 nStartY =
        nIncrementY * (uint32)fullTargetOffset.y - 65536u * (uint32)nFirstY;

    // Resize Y
    CXMMImage* pImage1 =
        new CXMMImage(nSourceWidth, nSourceHeight, nFirstX, nLastX, nFirstY,
                      nLastY, pPixels, nChannels, 8);
    if (pImage1->AlignedPtr() == NULL)
    {
        delete pImage1;
        return NULL;
    }
    CXMMImage* pImage2 =
        bSSE ? ApplyFilter_SSE(pImage1->GetHeight(), nTargetHeight,
                               pImage1->GetWidth(), nStartY, 0, nIncrementY,
                               kernelsY, nFilterOffsetY, pImage1)
             : ApplyFilter_MMX(pImage1->GetHeight(), nTargetHeight,
                               pImage1->GetWidth(), nStartY, 0, nIncrementY,
                               kernelsY, nFilterOffsetY, pImage1);
    delete pImage1;
    if (pImage2 == NULL)
    {
        return NULL;
    }
    CXMMImage* pImage3 = Rotate(pImage2, 8);
    delete pImage2;
    if (pImage3 == NULL)
    {
        return NULL;
    }
    CXMMImage* pImage4 =
        bSSE ? ApplyFilter_SSE(pImage3->GetHeight(), nTargetWidth,
                               nTargetHeight, nStartX, 0, nIncrementX, kernelsX,
                               nFilterOffsetX, pImage3)
             : ApplyFilter_MMX(pImage3->GetHeight(), nTargetWidth,
                               nTargetHeight, nStartX, 0, nIncrementX, kernelsX,
                               nFilterOffsetX, pImage3);
    delete pImage3;
    if (pImage4 == NULL)
    {
        return NULL;
    }
    void* pTargetDIB = RotateToDIB(pImage4, 8, pTarget);
    delete pImage4;

    return pTargetDIB;
}

void* SampleUp_HQ_AVX_Core(CSize fullTargetSize,
                           CPoint fullTargetOffset,
                           CSize clippedTargetSize,
                           CSize sourceSize,
                           const void* pPixels,
                           int nChannels,
                           uint8* pTarget)
{
    int nTargetWidth = clippedTargetSize.cx;
    int nTargetHeight = clippedTargetSize.cy;
    int nSourceWidth = sourceSize.cx;
    int nSourceHeight = sourceSize.cy;

    CAutoAVXFilter filterY(nSourceHeight, fullTargetSize.cy, 0.0,
                           Filter_Upsampling_Bicubic);
    const AVXFilterKernelBlock& kernelsY = filterY.Kernels();

    CAutoAVXFilter filterX(nSourceWidth, fullTargetSize.cx, 0.0,
                           Filter_Upsampling_Bicubic);
    const AVXFilterKernelBlock& kernelsX = filterX.Kernels();
    if (kernelsY.Indices == NULL || kernelsX.Indices == NULL)
    {
        return NULL;
    }

    uint32 nIncrementX = (uint32)(65536 * (uint32)(nSourceWidth - 1) /
                                  (uint32)(fullTargetSize.cx - 1));
    uint32 nIncrementY = (uint32)(65536 * (uint32)(nSourceHeight - 1) /
                                  (uint32)(fullTargetSize.cy - 1));

    int nFirstX =
        max(0, int((nIncrementX * (uint32)fullTargetOffset.x) >> 16) - 1);
    int nLastX = min(
        sourceSize.cx - 1,
        int(((nIncrementX * (uint32)(fullTargetOffset.x + nTargetWidth - 1)) >>
             16) +
            2));
    int nFirstY =
        max(0, int((nIncrementY * (uint32)fullTargetOffset.y) >> 16) - 1);
    int nLastY = min(
        sourceSize.cy - 1,
        int(((nIncrementY * (uint32)(fullTargetOffset.y + nTargetHeight - 1)) >>
             16) +
            2));
    int nFilterOffsetX = fullTargetOffset.x;
    int nFilterOffsetY = fullTargetOffset.y;
    uint32 nStartX =
        nIncrementX * (uint32)fullTargetOffset.x - 65536u * (uint32)nFirstX;
    uint32 nStartY =
        nIncrementY * (uint32)fullTargetOffset.y - 65536u * (uint32)nFirstY;

    // Resize Y
    CXMMImage* pImage1 =
        new CXMMImage(nSourceWidth, nSourceHeight, nFirstX, nLastX, nFirstY,
                      nLastY, pPixels, nChannels, 16);
    if (pImage1->AlignedPtr() == NULL)
    {
        delete pImage1;
        return NULL;
    }
    CXMMImage* pImage2 = ApplyFilter_AVX(
        pImage1->GetHeight(), nTargetHeight, pImage1->GetWidth(), nStartY, 0,
        nIncrementY, kernelsY, nFilterOffsetY, pImage1);
    delete pImage1;
    if (pImage2 == NULL)
    {
        return NULL;
    }
    CXMMImage* pImage3 = Rotate(pImage2, 16);
    delete pImage2;
    if (pImage3 == NULL)
    {
        return NULL;
    }
    CXMMImage* pImage4 = ApplyFilter_AVX(pImage3->GetHeight(), nTargetWidth,
                                         nTargetHeight, nStartX, 0, nIncrementX,
                                         kernelsX, nFilterOffsetX, pImage3);
    delete pImage3;
    if (pImage4 == NULL)
    {
        return NULL;
    }
    void* pTargetDIB = RotateToDIB(pImage4, 16, pTarget);
    delete pImage4;

    return pTargetDIB;
}

#endif  // JPEGVIEW_USE_HANDWRITTEN_SIMD

void* CBasicProcessing::SampleDown_HQ_SIMD(CSize fullTargetSize,
                                           CPoint fullTargetOffset,
                                           CSize clippedTargetSize,
                                           CSize sourceSize,
                                           const void* pPixels,
                                           int nChannels,
                                           double dSharpen,
                                           EFilterType eFilter,
                                           SIMDArchitecture simd)
{
    if (pPixels == NULL || fullTargetSize.cx <= 0 || fullTargetSize.cy <= 0 ||
        sourceSize.cx <= 0 || sourceSize.cy <= 0 || clippedTargetSize.cx <= 0 ||
        clippedTargetSize.cy <= 0 || fullTargetOffset.x < 0 ||
        fullTargetOffset.y < 0 ||
        fullTargetOffset.x + clippedTargetSize.cx > fullTargetSize.cx ||
        fullTargetOffset.y + clippedTargetSize.cy > fullTargetSize.cy)
    {
        return NULL;
    }
#if defined(JPEGVIEW_USE_HANDWRITTEN_SIMD) && JPEGVIEW_USE_HANDWRITTEN_SIMD
    int padding = (simd == AVX2) ? 16 : 8;
#else
    int padding = 8;
#endif
    size_t nPixels = 0;
    if (!CalcElementCount(clippedTargetSize.cx,
                          Helpers::DoPadding(clippedTargetSize.cy, padding), 4,
                          nPixels))
    {
        return NULL;
    }
    uint8* pTarget = new (std::nothrow) uint8[nPixels * 4];
    if (pTarget == NULL)
    {
        return NULL;
    }
    CProcessingThreadPool& threadPool = CProcessingThreadPool::This();
    CRequestUpDownSampling request(pPixels, sourceSize, pTarget, fullTargetSize,
                                   fullTargetOffset, clippedTargetSize,
                                   nChannels, dSharpen, eFilter, simd);
    bool bSuccess = threadPool.Process(&request);

    if (!bSuccess)
    {
        delete[] pTarget;
        return NULL;
    }
    return pTarget;
}

void* CBasicProcessing::SampleUp_HQ_SIMD(CSize fullTargetSize,
                                         CPoint fullTargetOffset,
                                         CSize clippedTargetSize,
                                         CSize sourceSize,
                                         const void* pPixels,
                                         int nChannels,
                                         SIMDArchitecture simd)
{
    if (pPixels == NULL || fullTargetSize.cx < 2 || fullTargetSize.cy < 2 ||
        sourceSize.cx <= 0 || sourceSize.cy <= 0 || clippedTargetSize.cx <= 0 ||
        clippedTargetSize.cy <= 0 || fullTargetOffset.x < 0 ||
        fullTargetOffset.y < 0 ||
        fullTargetOffset.x + clippedTargetSize.cx > fullTargetSize.cx ||
        fullTargetOffset.y + clippedTargetSize.cy > fullTargetSize.cy)
    {
        return NULL;
    }
#if defined(JPEGVIEW_USE_HANDWRITTEN_SIMD) && JPEGVIEW_USE_HANDWRITTEN_SIMD
    int padding = (simd == AVX2) ? 16 : 8;
#else
    int padding = 8;
#endif
    size_t nPixels = 0;
    if (!CalcElementCount(clippedTargetSize.cx,
                          Helpers::DoPadding(clippedTargetSize.cy, padding), 4,
                          nPixels))
    {
        return NULL;
    }
    uint8* pTarget = new (std::nothrow) uint8[nPixels * 4];
    if (pTarget == NULL)
    {
        return NULL;
    }
    CProcessingThreadPool& threadPool = CProcessingThreadPool::This();
    CRequestUpDownSampling request(
        pPixels, sourceSize, pTarget, fullTargetSize, fullTargetOffset,
        clippedTargetSize, nChannels, 0.0, Filter_Upsampling_Bicubic, simd);
    bool bSuccess = threadPool.Process(&request);

    if (!bSuccess)
    {
        delete[] pTarget;
        return NULL;
    }
    return pTarget;
}

/////////////////////////////////////////////////////////////////////////////////////////////
// Unsharp mask
/////////////////////////////////////////////////////////////////////////////////////////////

// dX must be between 0 and 1, return value is in [0, dMaxPos]
static double TransferFunc(double dX, double dThreshold, double dMaxPos)
{
    if (dX < dThreshold)
    {
        double dXScaled = dX / dThreshold;
        return dXScaled * dXScaled * dX;
    }
    else if (dX < dMaxPos)
    {
        return dX;
    }
    else
    {
        return (dX * dMaxPos - dMaxPos) / (dMaxPos - 1);
    }
}

// Calculates a threshold LUT for sharpening, nNumEntriesPerSide*2 entries.
static int16* CalculateThresholdLUT(int nNumEntriesPerSide,
                                    double dThreshold8bit,
                                    int16*& pLUTCenter)
{
    int16* pLUT = new int16[nNumEntriesPerSide * 2];
    const double dMin = -1.0 * (1 << 14);  // Minimal value of LUT
    const double dMax = 0.6 * (1 << 14);   // Maximal value of LUT
    const double cdPosXMaxValue =
        0.2;  // x-position where minimal respective maximal value is reached
              // (normalized to 0, 1)
    double dThreshold = dThreshold8bit / 255.0;
    if (dThreshold > cdPosXMaxValue)
    {
        dThreshold = cdPosXMaxValue;
    }
    double dNormFac = 1.0 / (double)nNumEntriesPerSide;
    for (int nIndex = 0; nIndex < nNumEntriesPerSide * 2; nIndex++)
    {
        if (nIndex <= nNumEntriesPerSide)
        {
            double dXNorm =
                (nNumEntriesPerSide - nIndex) * dNormFac;  // goes 1 -> 0
            pLUT[nIndex] = (int16)(dMin * TransferFunc(dXNorm, dThreshold,
                                                       cdPosXMaxValue) -
                                   0.5);
        }
        else
        {
            double dXNorm =
                (nIndex - nNumEntriesPerSide) * dNormFac;  // goes 0 -> 1
            pLUT[nIndex] = (int16)(dMax * TransferFunc(dXNorm, dThreshold,
                                                       cdPosXMaxValue) +
                                   0.5);
        }
    }
    pLUTCenter = &(pLUT[nNumEntriesPerSide]);
    return pLUT;
}

static void UnsharpApply4bppInPlace(uint32* __restrict pPixels,
                                    const int32* __restrict pSharpen,
                                    int nCount)
{
    int32 bBuf[64], gBuf[64], rBuf[64];
    for (int k = 0; k < nCount; k++)
    {
        uint32 px = pPixels[k];
        int32 s = pSharpen[k];
        int32 b = (int32)(px & 0xFFu);
        int32 g = (int32)((px >> 8) & 0xFFu);
        int32 r = (int32)((px >> 16) & 0xFFu);
        bBuf[k] = b + ((s * b) >> 8);
        gBuf[k] = g + ((s * g) >> 8);
        rBuf[k] = r + ((s * r) >> 8);
    }
    for (int k = 0; k < nCount; k++)
    {
        int32 v = bBuf[k];
        if (v < 0)
        {
            v = 0;
        }
        if (v > 255)
        {
            v = 255;
        }
        bBuf[k] = v;
    }
    for (int k = 0; k < nCount; k++)
    {
        int32 v = gBuf[k];
        if (v < 0)
        {
            v = 0;
        }
        if (v > 255)
        {
            v = 255;
        }
        gBuf[k] = v;
    }
    for (int k = 0; k < nCount; k++)
    {
        int32 v = rBuf[k];
        if (v < 0)
        {
            v = 0;
        }
        if (v > 255)
        {
            v = 255;
        }
        rBuf[k] = v;
    }
    for (int k = 0; k < nCount; k++)
    {
        pPixels[k] = (uint32)bBuf[k] | ((uint32)gBuf[k] << 8) |
                     ((uint32)rBuf[k] << 16) | ALPHA_OPAQUE;
    }
}

static void UnsharpApply4bppOutOfPlace(const uint32* __restrict pSrc,
                                       uint32* __restrict pDst,
                                       const int32* __restrict pSharpen,
                                       int nCount)
{
    int32 bBuf[64], gBuf[64], rBuf[64];
    for (int k = 0; k < nCount; k++)
    {
        uint32 px = pSrc[k];
        int32 s = pSharpen[k];
        int32 b = (int32)(px & 0xFFu);
        int32 g = (int32)((px >> 8) & 0xFFu);
        int32 r = (int32)((px >> 16) & 0xFFu);
        bBuf[k] = b + ((s * b) >> 8);
        gBuf[k] = g + ((s * g) >> 8);
        rBuf[k] = r + ((s * r) >> 8);
    }
    for (int k = 0; k < nCount; k++)
    {
        int32 v = bBuf[k];
        if (v < 0)
        {
            v = 0;
        }
        if (v > 255)
        {
            v = 255;
        }
        bBuf[k] = v;
    }
    for (int k = 0; k < nCount; k++)
    {
        int32 v = gBuf[k];
        if (v < 0)
        {
            v = 0;
        }
        if (v > 255)
        {
            v = 255;
        }
        gBuf[k] = v;
    }
    for (int k = 0; k < nCount; k++)
    {
        int32 v = rBuf[k];
        if (v < 0)
        {
            v = 0;
        }
        if (v > 255)
        {
            v = 255;
        }
        rBuf[k] = v;
    }
    for (int k = 0; k < nCount; k++)
    {
        pDst[k] = (uint32)bBuf[k] | ((uint32)gBuf[k] << 8) |
                  ((uint32)rBuf[k] << 16) | ALPHA_OPAQUE;
    }
}

#if defined(JPEGVIEW_USE_HANDWRITTEN_SIMD) && JPEGVIEW_USE_HANDWRITTEN_SIMD && \
    (defined(_M_AMD64) || defined(_M_X64))
static void UnsharpApply4bppSSE2(const uint32* pSrc,
                                 uint32* pDst,
                                 const int32* pSharpen,
                                 int nCount)
{
    const __m128i zero = _mm_setzero_si128();
    const __m128i alphaMask = _mm_set1_epi32((int)ALPHA_OPAQUE);
    int k = 0;
    for (; k + 4 <= nCount; k += 4)
    {
        __m128i px = _mm_loadu_si128((const __m128i*)(pSrc + k));
        __m128i p01 = _mm_unpacklo_epi8(px, zero);
        __m128i p23 = _mm_unpackhi_epi8(px, zero);

        int16 s0 = (int16)pSharpen[k];
        int16 s1 = (int16)pSharpen[k + 1];
        int16 s2 = (int16)pSharpen[k + 2];
        int16 s3 = (int16)pSharpen[k + 3];
        __m128i sv01 = _mm_set_epi16(0, s1, s1, s1, 0, s0, s0, s0);
        __m128i sv23 = _mm_set_epi16(0, s3, s3, s3, 0, s2, s2, s2);

        __m128i lo01 = _mm_mullo_epi16(p01, sv01);
        __m128i hi01 = _mm_mulhi_epi16(p01, sv01);
        __m128i d01 =
            _mm_or_si128(_mm_slli_epi16(hi01, 8), _mm_srli_epi16(lo01, 8));

        __m128i lo23 = _mm_mullo_epi16(p23, sv23);
        __m128i hi23 = _mm_mulhi_epi16(p23, sv23);
        __m128i d23 =
            _mm_or_si128(_mm_slli_epi16(hi23, 8), _mm_srli_epi16(lo23, 8));

        __m128i r01 = _mm_add_epi16(p01, d01);
        __m128i r23 = _mm_add_epi16(p23, d23);
        __m128i packed = _mm_or_si128(_mm_packus_epi16(r01, r23), alphaMask);
        _mm_storeu_si128((__m128i*)(pDst + k), packed);
    }
    if (k < nCount)
    {
        if (pSrc == pDst)
        {
            UnsharpApply4bppInPlace(pDst + k, pSharpen + k, nCount - k);
        }
        else
        {
            UnsharpApply4bppOutOfPlace(pSrc + k, pDst + k, pSharpen + k,
                                       nCount - k);
        }
    }
}
#endif

void* UnsharpMask_Core(CSize fullSize,
                       CPoint offset,
                       CSize rect,
                       const int32* pSharpenLUT,
                       bool bFitsInt16,
                       const int16* pGrayImage,
                       const int16* pSmoothedGrayImage,
                       const void* pSourcePixels,
                       void* pTargetPixels,
                       int nChannels)
{
    (void)bFitsInt16;
    const size_t nDIBLineLen =
        (size_t)Helpers::DoPadding(fullSize.cx * nChannels, 4);
    const bool bInPlace = (pSourcePixels == pTargetPixels);
    const int cTile = 64;
    int16 idxBuf[cTile];
    int32 sharpenBuf[cTile];

    for (int j = 0; j < rect.cy; j++)
    {
        size_t nStartOffsetGray =
            (size_t)offset.x + (size_t)(offset.y + j) * (size_t)fullSize.cx;
        const int16* __restrict pGrayRow = pGrayImage + nStartOffsetGray;
        const int16* __restrict pSmoothRow =
            pSmoothedGrayImage + nStartOffsetGray;

        size_t nStartOffsetDIB = (size_t)offset.x * (size_t)nChannels +
                                 (size_t)(offset.y + j) * nDIBLineLen;
        uint8* pTargetPixelLine = (uint8*)pTargetPixels + nStartOffsetDIB;
        const uint8* pSourcePixelLine =
            (const uint8*)pSourcePixels + nStartOffsetDIB;

        for (int x = 0; x < rect.cx; x += cTile)
        {
            const int nCount = min(cTile, rect.cx - x);
            for (int k = 0; k < nCount; k++)
            {
                int32 idx =
                    ((int32)pGrayRow[x + k] - (int32)pSmoothRow[x + k]) >> 4;
                idx = (idx < -1024) ? -1024 : ((idx > 1023) ? 1023 : idx);
                idxBuf[k] = (int16)idx;
            }
            for (int k = 0; k < nCount; k++)
            {
                sharpenBuf[k] = pSharpenLUT[idxBuf[k]];
            }

            if (nChannels == 4)
            {
                const uint32* pSrc4 = (const uint32*)pSourcePixelLine + x;
                uint32* pDst4 = (uint32*)pTargetPixelLine + x;
#if defined(JPEGVIEW_USE_HANDWRITTEN_SIMD) && JPEGVIEW_USE_HANDWRITTEN_SIMD && \
    (defined(_M_AMD64) || defined(_M_X64))
                if (bFitsInt16)
                {
                    UnsharpApply4bppSSE2(pSrc4, pDst4, sharpenBuf, nCount);
                }
                else if (bInPlace)
                {
                    UnsharpApply4bppInPlace(pDst4, sharpenBuf, nCount);
                }
                else
                {
                    UnsharpApply4bppOutOfPlace(pSrc4, pDst4, sharpenBuf,
                                               nCount);
                }
#else
                if (bInPlace)
                {
                    UnsharpApply4bppInPlace(pDst4, sharpenBuf, nCount);
                }
                else
                {
                    UnsharpApply4bppOutOfPlace(pSrc4, pDst4, sharpenBuf,
                                               nCount);
                }
#endif
            }
            else
            {
                const uint8* pSrc3 = pSourcePixelLine + (size_t)x * 3;
                uint8* pDst3 = pTargetPixelLine + (size_t)x * 3;
                for (int k = 0; k < nCount; k++)
                {
                    int32 s = sharpenBuf[k];
                    int32 b = pSrc3[k * 3];
                    int32 g = pSrc3[k * 3 + 1];
                    int32 r = pSrc3[k * 3 + 2];
                    b += (s * b) >> 8;
                    g += (s * g) >> 8;
                    r += (s * r) >> 8;
                    pDst3[k * 3] = (uint8)((b < 0) ? 0 : ((b > 255) ? 255 : b));
                    pDst3[k * 3 + 1] =
                        (uint8)((g < 0) ? 0 : ((g > 255) ? 255 : g));
                    pDst3[k * 3 + 2] =
                        (uint8)((r < 0) ? 0 : ((r > 255) ? 255 : r));
                }
            }
        }
    }

    return pTargetPixels;
}

void* CBasicProcessing::UnsharpMask(CSize fullSize,
                                    CPoint offset,
                                    CSize rect,
                                    double dAmount,
                                    double dThreshold,
                                    const int16* pGrayImage,
                                    const int16* pSmoothedGrayImage,
                                    const void* pSourcePixels,
                                    void* pTargetPixels,
                                    int nChannels)
{
    if (pSourcePixels == NULL || pTargetPixels == NULL || pGrayImage == NULL ||
        pSmoothedGrayImage == NULL || fullSize.cx <= 0 || fullSize.cy <= 0 ||
        rect.cx <= 0 || rect.cy <= 0 || offset.x < 0 || offset.y < 0 ||
        offset.x + rect.cx > fullSize.cx || offset.y + rect.cy > fullSize.cy ||
        (nChannels != 3 && nChannels != 4))
    {
        return NULL;
    }
    int16* pThresholdLUT;
    int16* pThresholdLUTBase =
        CalculateThresholdLUT(1024, dThreshold, pThresholdLUT);

    int32 sharpenLUTBase[2048];
    const int32 nAmount = (int32)(dAmount * (1 << 12) + 0.5);
    bool bFitsInt16 = true;
    for (int i = 0; i < 2048; i++)
    {
        int32 val = ((int32)pThresholdLUTBase[i] * nAmount) >> 18;
        sharpenLUTBase[i] = val;
        if (val < -32768 || val > 32767)
        {
            bFitsInt16 = false;
        }
    }
    delete[] pThresholdLUTBase;
    const int32* pSharpenLUT = &sharpenLUTBase[1024];

    CProcessingThreadPool& threadPool = CProcessingThreadPool::This();
    CRequestUnsharpMask request(pSourcePixels, fullSize, offset, rect,
                                pSharpenLUT, bFitsInt16, pGrayImage,
                                pSmoothedGrayImage, pTargetPixels, nChannels);
    bool bSuccess = threadPool.Process(&request);

    return bSuccess ? pTargetPixels : NULL;
}

CString CBasicProcessing::TimingInfo()
{
    std::lock_guard<std::mutex> lock(s_timingInfoMutex);
    return CString(s_TimingInfo);
}
