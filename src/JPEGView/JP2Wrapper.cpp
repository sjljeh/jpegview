#include "stdafx.h"

#include "JP2Wrapper.h"

#include <climits>
#include <cstdint>
#include <cstring>
#include <new>

#pragma warning(push, 0)
#include <openjpeg.h>
#pragma warning(pop)

#include "Helpers.h"
#include "ICCProfileTransform.h"
#include "MaxImageDef.h"
#include "SettingsProvider.h"

namespace
{
struct Jp2MemoryStream
{
    const unsigned char* pData;
    size_t nSize;
    size_t nOffset;
};

static void SilentMessageCallback(const char* /*pMsg*/, void* /*pClientData*/)
{
}

static OPJ_SIZE_T MemoryStreamRead(void* pBuffer,
                                   OPJ_SIZE_T nBytes,
                                   void* pUserData)
{
    Jp2MemoryStream* pStream = static_cast<Jp2MemoryStream*>(pUserData);
    if (pStream == NULL || pBuffer == NULL || nBytes == 0 ||
        pStream->nOffset >= pStream->nSize)
    {
        return (OPJ_SIZE_T)-1;
    }

    size_t nRemaining = pStream->nSize - pStream->nOffset;
    size_t nToRead =
        ((size_t)nBytes < nRemaining) ? (size_t)nBytes : nRemaining;
    if (nToRead == 0)
    {
        return (OPJ_SIZE_T)-1;
    }

    std::memcpy(pBuffer, pStream->pData + pStream->nOffset, nToRead);
    pStream->nOffset += nToRead;
    return (OPJ_SIZE_T)nToRead;
}

static OPJ_OFF_T MemoryStreamSkip(OPJ_OFF_T nBytes, void* pUserData)
{
    Jp2MemoryStream* pStream = static_cast<Jp2MemoryStream*>(pUserData);
    if (pStream == NULL || nBytes < 0)
    {
        return (OPJ_OFF_T)-1;
    }
    if (nBytes == 0)
    {
        return 0;
    }
    if (pStream->nOffset >= pStream->nSize)
    {
        return (OPJ_OFF_T)-1;
    }

    size_t nRemaining = pStream->nSize - pStream->nOffset;
    OPJ_UINT64 nReq = (OPJ_UINT64)nBytes;
    size_t nSkip = (nReq < (OPJ_UINT64)nRemaining) ? (size_t)nReq : nRemaining;
    pStream->nOffset += nSkip;
    return (OPJ_OFF_T)nSkip;
}

static OPJ_BOOL MemoryStreamSeek(OPJ_OFF_T nBytes, void* pUserData)
{
    Jp2MemoryStream* pStream = static_cast<Jp2MemoryStream*>(pUserData);
    if (pStream == NULL || nBytes < 0)
    {
        return OPJ_FALSE;
    }
    OPJ_UINT64 nTarget = (OPJ_UINT64)nBytes;
    if (nTarget > (OPJ_UINT64)pStream->nSize)
    {
        return OPJ_FALSE;
    }
    pStream->nOffset = (size_t)nTarget;
    return OPJ_TRUE;
}

static bool HasJ2kCodestreamMagic(const unsigned char* pBytes, size_t nSize)
{
    return nSize >= 4 && pBytes[0] == 0xFF && pBytes[1] == 0x4F &&
           pBytes[2] == 0xFF && pBytes[3] == 0x51;
}

static bool HasJp2ContainerMagic(const unsigned char* pBytes, size_t nSize)
{
    return nSize >= 8 && pBytes[0] == 0x00 && pBytes[1] == 0x00 &&
           pBytes[2] == 0x00 && pBytes[3] == 0x0C && pBytes[4] == 0x6A &&
           pBytes[5] == 0x50 && pBytes[6] == 0x20 && pBytes[7] == 0x20;
}

static uint8 ClampDoubleToU8(double dVal)
{
    if (dVal <= 0.0)
    {
        return 0;
    }
    if (dVal >= 255.0)
    {
        return 255;
    }
    return (uint8)(dVal + 0.5);
}

static uint8 ScaleSampleToU8(OPJ_INT32 nSample,
                             OPJ_UINT32 nPrec,
                             OPJ_UINT32 nSgnd)
{
    if (nPrec == 0)
    {
        return 0;
    }

    OPJ_UINT32 nEffPrec = (nPrec > 31) ? 31 : nPrec;
    int64_t nMaxVal = ((int64_t)1 << nEffPrec) - 1;
    int64_t nVal = (int64_t)nSample;

    if (nSgnd != 0)
    {
        nVal += ((int64_t)1 << (nEffPrec - 1));
    }

    if (nVal <= 0)
    {
        return 0;
    }
    if (nVal >= nMaxVal)
    {
        return 255;
    }

    if (nEffPrec == 8)
    {
        return (uint8)nVal;
    }

    return (uint8)((nVal * 255 + (nMaxVal / 2)) / nMaxVal);
}

static uint8 SampleComponentU8(const opj_image_comp_t& comp,
                               uint32_t x,
                               uint32_t y,
                               uint32_t outW,
                               uint32_t outH)
{
    if (comp.data == NULL || comp.w == 0 || comp.h == 0)
    {
        return 0;
    }

    uint32_t sx = (comp.w == outW)
                      ? x
                      : (uint32_t)(((uint64_t)x * (uint64_t)comp.w) / outW);
    uint32_t sy = (comp.h == outH)
                      ? y
                      : (uint32_t)(((uint64_t)y * (uint64_t)comp.h) / outH);
    if (sx >= comp.w)
    {
        sx = comp.w - 1;
    }
    if (sy >= comp.h)
    {
        sy = comp.h - 1;
    }

    size_t nIdx = (size_t)sy * (size_t)comp.w + (size_t)sx;
    return ScaleSampleToU8(comp.data[nIdx], comp.prec, comp.sgnd);
}

static void SyccToRgb(uint8 yVal,
                      uint8 cbVal,
                      uint8 crVal,
                      uint8& outR,
                      uint8& outG,
                      uint8& outB)
{
    double dY = (double)yVal;
    double dCb = (double)cbVal - 128.0;
    double dCr = (double)crVal - 128.0;

    outR = ClampDoubleToU8(dY + 1.402 * dCr);
    outG = ClampDoubleToU8(dY - 0.344136 * dCb - 0.714136 * dCr);
    outB = ClampDoubleToU8(dY + 1.772 * dCb);
}

static void CmykToRgb(uint8 cVal,
                      uint8 mVal,
                      uint8 yVal,
                      uint8 kVal,
                      uint8& outR,
                      uint8& outG,
                      uint8& outB)
{
    uint32_t invK = (uint32_t)(255 - kVal);
    outR = (uint8)(((uint32_t)(255 - cVal) * invK + 127U) / 255U);
    outG = (uint8)(((uint32_t)(255 - mVal) * invK + 127U) / 255U);
    outB = (uint8)(((uint32_t)(255 - yVal) * invK + 127U) / 255U);
}

static bool ValidateHeaderDimensions(const opj_image_t* pImage,
                                     bool& bOutOfMemory)
{
    if (pImage == NULL || pImage->numcomps == 0 || pImage->comps == NULL)
    {
        return false;
    }
    if (pImage->x1 <= pImage->x0 || pImage->y1 <= pImage->y0)
    {
        return false;
    }

    uint64_t nWidth64 = (uint64_t)pImage->x1 - (uint64_t)pImage->x0;
    uint64_t nHeight64 = (uint64_t)pImage->y1 - (uint64_t)pImage->y0;
    if (nWidth64 == 0 || nHeight64 == 0 || nWidth64 > MAX_IMAGE_DIMENSION ||
        nHeight64 > MAX_IMAGE_DIMENSION)
    {
        bOutOfMemory = true;
        return false;
    }
    if (nWidth64 * nHeight64 > (uint64_t)MAX_IMAGE_PIXELS)
    {
        bOutOfMemory = true;
        return false;
    }

    for (OPJ_UINT32 c = 0; c < pImage->numcomps; ++c)
    {
        const opj_image_comp_t& comp = pImage->comps[c];
        if (comp.dx == 0 || comp.dy == 0 || comp.prec == 0 || comp.prec > 32)
        {
            return false;
        }
    }
    return true;
}

static opj_image_t* DecodeWithFormat(const unsigned char* pBytes,
                                     size_t nSize,
                                     OPJ_CODEC_FORMAT eFormat,
                                     bool& bOutOfMemory)
{
    Jp2MemoryStream memStream;
    memStream.pData = pBytes;
    memStream.nSize = nSize;
    memStream.nOffset = 0;

    size_t nChunkSize = (nSize < 65536) ? nSize : 65536;
    opj_stream_t* pStream = opj_stream_create((OPJ_SIZE_T)nChunkSize, OPJ_TRUE);
    if (pStream == NULL)
    {
        bOutOfMemory = true;
        return NULL;
    }

    opj_stream_set_user_data(pStream, &memStream, NULL);
    opj_stream_set_user_data_length(pStream, (OPJ_UINT64)nSize);
    opj_stream_set_read_function(pStream, MemoryStreamRead);
    opj_stream_set_skip_function(pStream, MemoryStreamSkip);
    opj_stream_set_seek_function(pStream, MemoryStreamSeek);

    opj_codec_t* pCodec = opj_create_decompress(eFormat);
    if (pCodec == NULL)
    {
        opj_stream_destroy(pStream);
        bOutOfMemory = true;
        return NULL;
    }

    opj_set_info_handler(pCodec, SilentMessageCallback, NULL);
    opj_set_warning_handler(pCodec, SilentMessageCallback, NULL);
    opj_set_error_handler(pCodec, SilentMessageCallback, NULL);

    opj_dparameters_t params;
    std::memset(&params, 0, sizeof(params));
    opj_set_default_decoder_parameters(&params);

    opj_image_t* pImage = NULL;
    bool bSuccess = false;
    if (opj_setup_decoder(pCodec, &params) != OPJ_FALSE &&
        opj_read_header(pStream, pCodec, &pImage) != OPJ_FALSE)
    {
        if (ValidateHeaderDimensions(pImage, bOutOfMemory))
        {
            if (opj_decode(pCodec, pStream, pImage) != OPJ_FALSE)
            {
                opj_end_decompress(pCodec, pStream);
                bSuccess = true;
            }
        }
    }

    opj_destroy_codec(pCodec);
    opj_stream_destroy(pStream);

    if (!bSuccess)
    {
        if (pImage != NULL)
        {
            opj_image_destroy(pImage);
        }
        return NULL;
    }
    return pImage;
}

static bool ComputeDecodedDimensions(const opj_image_t* pImage,
                                     uint32_t& outW,
                                     uint32_t& outH,
                                     bool& bOutOfMemory)
{
    if (pImage == NULL || pImage->numcomps == 0 || pImage->comps == NULL)
    {
        return false;
    }

    uint32_t maxW = 0;
    uint32_t maxH = 0;
    for (OPJ_UINT32 c = 0; c < pImage->numcomps; ++c)
    {
        const opj_image_comp_t& comp = pImage->comps[c];
        if (comp.data == NULL || comp.w == 0 || comp.h == 0 || comp.prec == 0)
        {
            return false;
        }
        if (comp.w > maxW)
        {
            maxW = comp.w;
        }
        if (comp.h > maxH)
        {
            maxH = comp.h;
        }
    }

    if (maxW == 0 || maxH == 0 || maxW > MAX_IMAGE_DIMENSION ||
        maxH > MAX_IMAGE_DIMENSION ||
        (uint64_t)maxW * (uint64_t)maxH > (uint64_t)MAX_IMAGE_PIXELS)
    {
        bOutOfMemory = true;
        return false;
    }

    outW = maxW;
    outH = maxH;
    return true;
}

static void ApplyIccProfileIfEnabled(const opj_image_t* pImage,
                                     uint8* pPixels,
                                     uint32_t outW,
                                     uint32_t outH,
                                     int nChannels,
                                     size_t nStride)
{
    if (pImage == NULL || pImage->icc_profile_buf == NULL ||
        pImage->icc_profile_len == 0 ||
        !CSettingsProvider::This().UseEmbeddedColorProfiles())
    {
        return;
    }
    if (nStride > UINT32_MAX)
    {
        return;
    }

    ICCProfileTransform::PixelFormat eFmt =
        (nChannels == 4) ? ICCProfileTransform::FORMAT_BGRA
                         : ICCProfileTransform::FORMAT_BGR;
    void* pTransform = ICCProfileTransform::CreateTransform(
        pImage->icc_profile_buf, pImage->icc_profile_len, eFmt);
    if (pTransform != NULL)
    {
        ICCProfileTransform::DoTransform(pTransform, pPixels, pPixels, outW,
                                         outH, (unsigned int)nStride);
        ICCProfileTransform::DeleteTransform(pTransform);
    }
}

static void BlendAlphaChannel(uint8* pPixels, uint32_t outW, uint32_t outH)
{
    COLORREF bgColor = CSettingsProvider::This().ColorTransparency();
    size_t nTotalPixels = (size_t)outW * (size_t)outH;
    for (size_t i = 0; i < nTotalPixels; ++i)
    {
        uint32 nPixel = 0;
        std::memcpy(&nPixel, pPixels + i * 4, sizeof(uint32));
        nPixel = Helpers::AlphaBlendBackground(nPixel, bgColor);
        std::memcpy(pPixels + i * 4, &nPixel, sizeof(uint32));
    }
}

}  // namespace

void* Jp2Reader::ReadImage(int& width,
                           int& height,
                           int& nchannels,
                           bool& outOfMemory,
                           const void* buffer,
                           size_t sizebytes)
{
    width = 0;
    height = 0;
    nchannels = 0;
    outOfMemory = false;

    if (buffer == NULL || sizebytes < 4)
    {
        return NULL;
    }

    const unsigned char* pBytes = static_cast<const unsigned char*>(buffer);
    opj_image_t* pImage = NULL;

    if (HasJ2kCodestreamMagic(pBytes, sizebytes))
    {
        pImage =
            DecodeWithFormat(pBytes, sizebytes, OPJ_CODEC_J2K, outOfMemory);
    }
    else if (HasJp2ContainerMagic(pBytes, sizebytes))
    {
        pImage =
            DecodeWithFormat(pBytes, sizebytes, OPJ_CODEC_JP2, outOfMemory);
    }
    else
    {
        pImage =
            DecodeWithFormat(pBytes, sizebytes, OPJ_CODEC_JP2, outOfMemory);
        if (pImage == NULL && !outOfMemory)
        {
            pImage =
                DecodeWithFormat(pBytes, sizebytes, OPJ_CODEC_J2K, outOfMemory);
        }
    }

    if (pImage == NULL)
    {
        return NULL;
    }

    uint32_t outW = 0;
    uint32_t outH = 0;
    if (!ComputeDecodedDimensions(pImage, outW, outH, outOfMemory))
    {
        opj_image_destroy(pImage);
        return NULL;
    }

    const OPJ_UINT32 nComps = pImage->numcomps;
    const OPJ_COLOR_SPACE eColorSpace = pImage->color_space;
    const bool bIsSycc =
        (eColorSpace == OPJ_CLRSPC_SYCC || eColorSpace == OPJ_CLRSPC_EYCC);
    const bool bIsCmyk = (eColorSpace == OPJ_CLRSPC_CMYK && nComps >= 4 &&
                          (nComps == 4 ? (pImage->comps[3].alpha == 0) : true));

    bool bHasAlpha = false;
    if (nComps == 2)
    {
        bHasAlpha = true;
    }
    else if (nComps == 4 && !bIsCmyk)
    {
        bHasAlpha = true;
    }
    else if (nComps >= 5 && (bIsCmyk || pImage->comps[3].alpha != 0))
    {
        bHasAlpha = true;
    }

    int nOutChannels = bHasAlpha ? 4 : 3;
    size_t nRowBytesRaw = (size_t)outW * (size_t)nOutChannels;
    if (nRowBytesRaw > (size_t)(INT_MAX - 3))
    {
        outOfMemory = true;
        opj_image_destroy(pImage);
        return NULL;
    }

    size_t nPaddedStride = (size_t)Helpers::DoPadding((int)nRowBytesRaw, 4);
    if (outH > 0 && nPaddedStride > SIZE_MAX / (size_t)outH)
    {
        outOfMemory = true;
        opj_image_destroy(pImage);
        return NULL;
    }

    size_t nTotalBytes = nPaddedStride * (size_t)outH;
    uint8* pPixelData = new (std::nothrow) uint8[nTotalBytes];
    if (pPixelData == NULL)
    {
        outOfMemory = true;
        opj_image_destroy(pImage);
        return NULL;
    }

    for (uint32_t y = 0; y < outH; ++y)
    {
        uint8* pRow = pPixelData + (size_t)y * nPaddedStride;
        for (uint32_t x = 0; x < outW; ++x)
        {
            uint8 r = 0;
            uint8 g = 0;
            uint8 b = 0;
            uint8 a = 255;

            if (nComps == 1)
            {
                uint8 gray =
                    SampleComponentU8(pImage->comps[0], x, y, outW, outH);
                r = gray;
                g = gray;
                b = gray;
            }
            else if (nComps == 2)
            {
                uint8 gray =
                    SampleComponentU8(pImage->comps[0], x, y, outW, outH);
                a = SampleComponentU8(pImage->comps[1], x, y, outW, outH);
                r = gray;
                g = gray;
                b = gray;
            }
            else if (bIsCmyk)
            {
                uint8 c = SampleComponentU8(pImage->comps[0], x, y, outW, outH);
                uint8 m = SampleComponentU8(pImage->comps[1], x, y, outW, outH);
                uint8 yv =
                    SampleComponentU8(pImage->comps[2], x, y, outW, outH);
                uint8 k = SampleComponentU8(pImage->comps[3], x, y, outW, outH);
                CmykToRgb(c, m, yv, k, r, g, b);
                if (bHasAlpha && nComps >= 5)
                {
                    a = SampleComponentU8(pImage->comps[4], x, y, outW, outH);
                }
            }
            else if (bIsSycc)
            {
                uint8 yv =
                    SampleComponentU8(pImage->comps[0], x, y, outW, outH);
                uint8 cb =
                    SampleComponentU8(pImage->comps[1], x, y, outW, outH);
                uint8 cr =
                    SampleComponentU8(pImage->comps[2], x, y, outW, outH);
                SyccToRgb(yv, cb, cr, r, g, b);
                if (bHasAlpha && nComps >= 4)
                {
                    a = SampleComponentU8(pImage->comps[3], x, y, outW, outH);
                }
            }
            else
            {
                r = SampleComponentU8(pImage->comps[0], x, y, outW, outH);
                g = SampleComponentU8(pImage->comps[1], x, y, outW, outH);
                b = SampleComponentU8(pImage->comps[2], x, y, outW, outH);
                if (bHasAlpha && nComps >= 4)
                {
                    a = SampleComponentU8(pImage->comps[3], x, y, outW, outH);
                }
            }

            if (nOutChannels == 4)
            {
                size_t nOff = (size_t)x * 4;
                pRow[nOff + 0] = b;
                pRow[nOff + 1] = g;
                pRow[nOff + 2] = r;
                pRow[nOff + 3] = a;
            }
            else
            {
                size_t nOff = (size_t)x * 3;
                pRow[nOff + 0] = b;
                pRow[nOff + 1] = g;
                pRow[nOff + 2] = r;
            }
        }

        if (nPaddedStride > nRowBytesRaw)
        {
            std::memset(pRow + nRowBytesRaw, 0, nPaddedStride - nRowBytesRaw);
        }
    }

    ApplyIccProfileIfEnabled(pImage, pPixelData, outW, outH, nOutChannels,
                             nPaddedStride);

    if (nOutChannels == 4)
    {
        BlendAlphaChannel(pPixelData, outW, outH);
    }

    opj_image_destroy(pImage);

    width = (int)outW;
    height = (int)outH;
    nchannels = nOutChannels;
    return pPixelData;
}
