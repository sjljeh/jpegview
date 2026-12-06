#include "stdafx.h"
#include "ReaderDDS.h"
#include "JPEGImage.h"
#include "Helpers.h"
#include "MaxImageDef.h"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <new>

////////////////////////////////////////////////////////////////////////////////
// Constants & DDS specification values
////////////////////////////////////////////////////////////////////////////////

static constexpr uint32 kDdsMagic = 0x20534444u;  // "DDS "
static constexpr uint32 kDdsHeaderSize = 124u;
static constexpr uint32 kDdsPixelFormatSize = 32u;
static constexpr uint32 kDdsHeaderTotalBytes = 128u;
static constexpr uint32 kDdsDx10HeaderBytes = 20u;

// DDS_HEADER::dwFlags
static constexpr uint32 kDdsdMipMapCount = 0x00020000u;

// DDS_PIXELFORMAT::dwFlags
static constexpr uint32 kDdpfAlphaPixels = 0x00000001u;
static constexpr uint32 kDdpfAlpha = 0x00000002u;
static constexpr uint32 kDdpfFourCC = 0x00000004u;
static constexpr uint32 kDdpfRgb = 0x00000040u;
static constexpr uint32 kDdpfLuminance = 0x00020000u;
static constexpr uint32 kDdpfBumpDuDv = 0x00080000u;

// DDS_HEADER::dwCaps2
static constexpr uint32 kDdsCaps2Cubemap = 0x00000200u;
static constexpr uint32 kDdsCaps2CubemapAllFaces = 0x0000FC00u;
static constexpr uint32 kDdsCaps2Volume = 0x00200000u;

// DDS_HEADER_DXT10 constants
static constexpr uint32 kDdsDimTexture1D = 2u;
static constexpr uint32 kDdsDimTexture2D = 3u;
static constexpr uint32 kDdsDimTexture3D = 4u;
static constexpr uint32 kDdsMiscTextureCube = 0x00000004u;
static constexpr uint32 kDdsAlphaModeMask = 0x00000007u;
static constexpr uint32 kDdsAlphaModePremultiplied = 2u;
static constexpr uint32 kDdsAlphaModeOpaque = 3u;

// Safety caps
static constexpr uint32 kMaxDdsMipLevels = 32u;
static constexpr uint32 kMaxDdsFrames = 65536u;
#ifdef _WIN64
static constexpr uint64_t kMaxDdsSurfaceBytes = 512ULL * 1024ULL * 1024ULL;
#else
static constexpr uint64_t kMaxDdsSurfaceBytes = 100ULL * 1024ULL * 1024ULL;
#endif

// DXGI_FORMAT values
static constexpr uint32 kDxgiR32G32B32A32Typeless = 1u;
static constexpr uint32 kDxgiR32G32B32A32Float = 2u;
static constexpr uint32 kDxgiR32G32B32Typeless = 5u;
static constexpr uint32 kDxgiR32G32B32Float = 6u;
static constexpr uint32 kDxgiR16G16B16A16Typeless = 9u;
static constexpr uint32 kDxgiR16G16B16A16Float = 10u;
static constexpr uint32 kDxgiR16G16B16A16Unorm = 11u;
static constexpr uint32 kDxgiR16G16B16A16Snorm = 13u;
static constexpr uint32 kDxgiR32G32Typeless = 15u;
static constexpr uint32 kDxgiR32G32Float = 16u;
static constexpr uint32 kDxgiR10G10B10A2Typeless = 23u;
static constexpr uint32 kDxgiR10G10B10A2Unorm = 24u;
static constexpr uint32 kDxgiR11G11B10Float = 26u;
static constexpr uint32 kDxgiR8G8B8A8Typeless = 27u;
static constexpr uint32 kDxgiR8G8B8A8Unorm = 28u;
static constexpr uint32 kDxgiR8G8B8A8UnormSrgb = 29u;
static constexpr uint32 kDxgiR8G8B8A8Snorm = 31u;
static constexpr uint32 kDxgiR16G16Typeless = 33u;
static constexpr uint32 kDxgiR16G16Float = 34u;
static constexpr uint32 kDxgiR16G16Unorm = 35u;
static constexpr uint32 kDxgiR16G16Snorm = 37u;
static constexpr uint32 kDxgiR32Typeless = 39u;
static constexpr uint32 kDxgiR32Float = 41u;
static constexpr uint32 kDxgiR8G8Typeless = 48u;
static constexpr uint32 kDxgiR8G8Unorm = 49u;
static constexpr uint32 kDxgiR8G8Snorm = 51u;
static constexpr uint32 kDxgiR16Typeless = 53u;
static constexpr uint32 kDxgiR16Float = 54u;
static constexpr uint32 kDxgiR16Unorm = 56u;
static constexpr uint32 kDxgiR16Snorm = 58u;
static constexpr uint32 kDxgiR8Typeless = 60u;
static constexpr uint32 kDxgiR8Unorm = 61u;
static constexpr uint32 kDxgiR8Snorm = 63u;
static constexpr uint32 kDxgiA8Unorm = 65u;
static constexpr uint32 kDxgiR9G9B9E5SharedExp = 67u;
static constexpr uint32 kDxgiBc1Typeless = 70u;
static constexpr uint32 kDxgiBc1Unorm = 71u;
static constexpr uint32 kDxgiBc1UnormSrgb = 72u;
static constexpr uint32 kDxgiBc2Typeless = 73u;
static constexpr uint32 kDxgiBc2Unorm = 74u;
static constexpr uint32 kDxgiBc2UnormSrgb = 75u;
static constexpr uint32 kDxgiBc3Typeless = 76u;
static constexpr uint32 kDxgiBc3Unorm = 77u;
static constexpr uint32 kDxgiBc3UnormSrgb = 78u;
static constexpr uint32 kDxgiBc4Typeless = 79u;
static constexpr uint32 kDxgiBc4Unorm = 80u;
static constexpr uint32 kDxgiBc4Snorm = 81u;
static constexpr uint32 kDxgiBc5Typeless = 82u;
static constexpr uint32 kDxgiBc5Unorm = 83u;
static constexpr uint32 kDxgiBc5Snorm = 84u;
static constexpr uint32 kDxgiB5G6R5Unorm = 85u;
static constexpr uint32 kDxgiB5G5R5A1Unorm = 86u;
static constexpr uint32 kDxgiB8G8R8A8Unorm = 87u;
static constexpr uint32 kDxgiB8G8R8X8Unorm = 88u;
static constexpr uint32 kDxgiB8G8R8A8Typeless = 90u;
static constexpr uint32 kDxgiB8G8R8A8UnormSrgb = 91u;
static constexpr uint32 kDxgiB8G8R8X8Typeless = 92u;
static constexpr uint32 kDxgiB8G8R8X8UnormSrgb = 93u;
static constexpr uint32 kDxgiBc6hTypeless = 94u;
static constexpr uint32 kDxgiBc6hUf16 = 95u;
static constexpr uint32 kDxgiBc6hSf16 = 96u;
static constexpr uint32 kDxgiBc7Typeless = 97u;
static constexpr uint32 kDxgiBc7Unorm = 98u;
static constexpr uint32 kDxgiBc7UnormSrgb = 99u;
static constexpr uint32 kDxgiB4G4R4A4Unorm = 115u;

static constexpr uint32 MakeFourCC(char a, char b, char c, char d)
{
    return (uint32)(uint8)a | ((uint32)(uint8)b << 8) |
           ((uint32)(uint8)c << 16) | ((uint32)(uint8)d << 24);
}

////////////////////////////////////////////////////////////////////////////////
// Safe unaligned little-endian readers & numeric helpers
////////////////////////////////////////////////////////////////////////////////

static uint16 ReadU16LE(const uint8* p)
{
    uint16 v = 0;
    memcpy(&v, p, sizeof(v));
    return v;
}

static uint32 ReadU32LE(const uint8* p)
{
    uint32 v = 0;
    memcpy(&v, p, sizeof(v));
    return v;
}

static uint64_t ReadU64LE(const uint8* p)
{
    uint64_t v = 0;
    memcpy(&v, p, sizeof(v));
    return v;
}

static float ReadF32LE(const uint8* p)
{
    float v = 0.0f;
    memcpy(&v, p, sizeof(v));
    return v;
}

static uint8 ClampByte(int v)
{
    if (v <= 0)
    {
        return 0;
    }
    if (v >= 255)
    {
        return 255;
    }
    return (uint8)v;
}

static uint64_t MinU64(uint64_t a, uint64_t b)
{
    return (a < b) ? a : b;
}

static uint32 MaxU32(uint32 a, uint32 b)
{
    return (a > b) ? a : b;
}

static int SignExtend(int val, int bits)
{
    if (bits <= 0 || bits >= 32)
    {
        return val;
    }
    int signBit = 1 << (bits - 1);
    return (val ^ signBit) - signBit;
}

static uint8 Expand5To8(uint32 v)
{
    return (uint8)((v << 3) | (v >> 2));
}

static uint8 Expand6To8(uint32 v)
{
    return (uint8)((v << 2) | (v >> 4));
}

static uint8 Expand4To8(uint32 v)
{
    return (uint8)((v << 4) | v);
}

static uint8 Expand10To8(uint32 v)
{
    return (uint8)((v * 255u + 511u) / 1023u);
}

static uint8 Unorm16ToByte(uint16 v)
{
    return (uint8)(((uint32)v * 255u + 32767u) / 65535u);
}

static uint8 Snorm8ToByte(int8 v)
{
    int s = (v == -128) ? -127 : (int)v;
    return (uint8)(((s + 127) * 255 + 127) / 254);
}

static uint8 Snorm16ToByte(int16 v)
{
    int64_t s = (v == -32768) ? -32767LL : (int64_t)v;
    return (uint8)(((s + 32767LL) * 255LL + 32767LL) / 65534LL);
}

static float HalfToFloat(uint16 h)
{
    uint32 sign = ((uint32)h >> 15) & 1u;
    uint32 exp = ((uint32)h >> 10) & 0x1Fu;
    uint32 mant = (uint32)h & 0x3FFu;
    uint32 bits = 0;

    if (exp == 0u)
    {
        if (mant == 0u)
        {
            bits = sign << 31;
        }
        else
        {
            float val = (float)mant * (1.0f / 16777216.0f);
            return (sign != 0u) ? -val : val;
        }
    }
    else if (exp == 31u)
    {
        bits = (sign << 31) | 0x7F800000u | (mant << 13);
    }
    else
    {
        bits = (sign << 31) | ((exp + 112u) << 23) | (mant << 13);
    }

    float f = 0.0f;
    memcpy(&f, &bits, sizeof(f));
    return f;
}

static float UFloatToFloat(uint32 raw, uint32 mantBits)
{
    uint32 mantMask = (1u << mantBits) - 1u;
    uint32 mant = raw & mantMask;
    uint32 exp = (raw >> mantBits) & 0x1Fu;
    uint32 bits = 0;

    if (exp == 0u)
    {
        if (mant == 0u)
        {
            return 0.0f;
        }
        return (float)mant / (float)(1u << (14u + mantBits));
    }
    if (exp == 31u)
    {
        bits = 0x7F800000u | (mant << (23u - mantBits));
    }
    else
    {
        bits = ((exp + 112u) << 23) | (mant << (23u - mantBits));
    }

    float f = 0.0f;
    memcpy(&f, &bits, sizeof(f));
    return f;
}

static uint8 LinearToSrgbByte(float c)
{
    if (!(c > 0.0f))
    {
        return 0;
    }
    if (c >= 1.0f)
    {
        return 255;
    }
    float s = (c <= 0.0031308f) ? (12.92f * c)
                                : (1.055f * powf(c, 1.0f / 2.4f) - 0.055f);
    return ClampByte((int)(s * 255.0f + 0.5f));
}

static uint8 ToneMapFloatToSrgbByte(float v)
{
    if (!(v > 0.0f))
    {
        return 0;
    }
    if (std::isinf(v))
    {
        return 255;
    }
    float mapped = v / (1.0f + v);
    return LinearToSrgbByte(mapped);
}

static uint8 FloatAlphaToByte(float a)
{
    if (!(a > 0.0f))
    {
        return 0;
    }
    if (a >= 1.0f || std::isinf(a))
    {
        return 255;
    }
    return ClampByte((int)(a * 255.0f + 0.5f));
}

static uint8 ReconstructNormalZByte(float nx, float ny)
{
    float nzSq = 1.0f - nx * nx - ny * ny;
    float nz = (nzSq > 0.0f) ? sqrtf(nzSq) : 0.0f;
    return ClampByte((int)((nz * 0.5f + 0.5f) * 255.0f + 0.5f));
}

struct ChannelMaskInfo
{
    uint32 shift;
    uint32 bits;
};

static void AnalyzeMask(uint32 mask, ChannelMaskInfo& outInfo)
{
    outInfo.shift = 0u;
    outInfo.bits = 0u;
    if (mask == 0u)
    {
        return;
    }
    uint32 m = mask;
    while ((m & 1u) == 0u)
    {
        m >>= 1;
        outInfo.shift++;
    }
    while ((m & 1u) != 0u)
    {
        m >>= 1;
        outInfo.bits++;
    }
}

static uint8 ExtractMaskedChannel(uint32 pixel, const ChannelMaskInfo& ch)
{
    if (ch.bits == 0u)
    {
        return 0;
    }
    uint64_t maxVal = (1ULL << ch.bits) - 1ULL;
    uint32 val = (pixel >> ch.shift) & (uint32)maxVal;
    if (ch.bits == 8u)
    {
        return (uint8)val;
    }
    return (uint8)(((uint64_t)val * 255ULL + (maxVal >> 1)) / maxVal);
}

////////////////////////////////////////////////////////////////////////////////
// DDS format description & header parser
////////////////////////////////////////////////////////////////////////////////

enum EDdsFormat
{
    DDS_FMT_UNKNOWN = 0,
    DDS_FMT_RGBA8,
    DDS_FMT_BGRA8,
    DDS_FMT_BGRX8,
    DDS_FMT_RGB8_24,
    DDS_FMT_BGR8_24,
    DDS_FMT_B5G6R5,
    DDS_FMT_B5G5R5A1,
    DDS_FMT_B4G4R4A4,
    DDS_FMT_R10G10B10A2,
    DDS_FMT_R8,
    DDS_FMT_R8_SNORM,
    DDS_FMT_A8,
    DDS_FMT_R8G8,
    DDS_FMT_R8G8_SNORM,
    DDS_FMT_A8L8,
    DDS_FMT_R16,
    DDS_FMT_R16_SNORM,
    DDS_FMT_R16G16,
    DDS_FMT_R16G16_SNORM,
    DDS_FMT_RGBA8_SNORM,
    DDS_FMT_RGBA16,
    DDS_FMT_RGBA16_SNORM,
    DDS_FMT_BITMASK,
    DDS_FMT_R16F,
    DDS_FMT_R16G16F,
    DDS_FMT_RGBA16F,
    DDS_FMT_R32F,
    DDS_FMT_R32G32F,
    DDS_FMT_RGB32F,
    DDS_FMT_RGBA32F,
    DDS_FMT_R11G11B10F,
    DDS_FMT_R9G9B9E5,
    DDS_FMT_BC1,
    DDS_FMT_BC2,
    DDS_FMT_BC3,
    DDS_FMT_BC4U,
    DDS_FMT_BC4S,
    DDS_FMT_BC5U,
    DDS_FMT_BC5S,
    DDS_FMT_BC6H_UF16,
    DDS_FMT_BC6H_SF16,
    DDS_FMT_BC7
};

struct DdsHeaderInfo
{
    uint32 width;
    uint32 height;
    uint32 depth;
    uint32 mipCount;
    uint32 frameCount;
    uint64_t dataOffset;
    uint64_t mip0Bytes;
    uint64_t frameStride;
    EDdsFormat format;
    uint32 bytesPerPixel;
    uint32 blockBytes;
    bool bHasAlpha;
    bool bPremultiplied;
    bool bIsLuminanceMask;
    ChannelMaskInfo rMask;
    ChannelMaskInfo gMask;
    ChannelMaskInfo bMask;
    ChannelMaskInfo aMask;
};

static void SetUncompressedFormat(DdsHeaderInfo& info,
                                  EDdsFormat fmt,
                                  uint32 bpp,
                                  bool hasAlpha)
{
    info.format = fmt;
    info.bytesPerPixel = bpp;
    info.blockBytes = 0u;
    info.bHasAlpha = hasAlpha;
}

static void SetBlockFormat(DdsHeaderInfo& info,
                           EDdsFormat fmt,
                           uint32 blockSize,
                           bool hasAlpha,
                           bool premultiplied)
{
    info.format = fmt;
    info.bytesPerPixel = 0u;
    info.blockBytes = blockSize;
    info.bHasAlpha = hasAlpha;
    info.bPremultiplied = premultiplied;
}

static bool ClassifyDxgiFormat(uint32 dxgi, DdsHeaderInfo& info)
{
    switch (dxgi)
    {
        case kDxgiR32G32B32A32Typeless:
        case kDxgiR32G32B32A32Float:
            SetUncompressedFormat(info, DDS_FMT_RGBA32F, 16u, true);
            return true;
        case kDxgiR32G32B32Typeless:
        case kDxgiR32G32B32Float:
            SetUncompressedFormat(info, DDS_FMT_RGB32F, 12u, false);
            return true;
        case kDxgiR16G16B16A16Typeless:
        case kDxgiR16G16B16A16Float:
            SetUncompressedFormat(info, DDS_FMT_RGBA16F, 8u, true);
            return true;
        case kDxgiR16G16B16A16Unorm:
            SetUncompressedFormat(info, DDS_FMT_RGBA16, 8u, true);
            return true;
        case kDxgiR16G16B16A16Snorm:
            SetUncompressedFormat(info, DDS_FMT_RGBA16_SNORM, 8u, true);
            return true;
        case kDxgiR32G32Typeless:
        case kDxgiR32G32Float:
            SetUncompressedFormat(info, DDS_FMT_R32G32F, 8u, false);
            return true;
        case kDxgiR10G10B10A2Typeless:
        case kDxgiR10G10B10A2Unorm:
            SetUncompressedFormat(info, DDS_FMT_R10G10B10A2, 4u, true);
            return true;
        case kDxgiR11G11B10Float:
            SetUncompressedFormat(info, DDS_FMT_R11G11B10F, 4u, false);
            return true;
        case kDxgiR8G8B8A8Typeless:
        case kDxgiR8G8B8A8Unorm:
        case kDxgiR8G8B8A8UnormSrgb:
            SetUncompressedFormat(info, DDS_FMT_RGBA8, 4u, true);
            return true;
        case kDxgiR8G8B8A8Snorm:
            SetUncompressedFormat(info, DDS_FMT_RGBA8_SNORM, 4u, true);
            return true;
        case kDxgiR16G16Typeless:
        case kDxgiR16G16Float:
            SetUncompressedFormat(info, DDS_FMT_R16G16F, 4u, false);
            return true;
        case kDxgiR16G16Unorm:
            SetUncompressedFormat(info, DDS_FMT_R16G16, 4u, false);
            return true;
        case kDxgiR16G16Snorm:
            SetUncompressedFormat(info, DDS_FMT_R16G16_SNORM, 4u, false);
            return true;
        case kDxgiR32Typeless:
        case kDxgiR32Float:
            SetUncompressedFormat(info, DDS_FMT_R32F, 4u, false);
            return true;
        case kDxgiR8G8Typeless:
        case kDxgiR8G8Unorm:
            SetUncompressedFormat(info, DDS_FMT_R8G8, 2u, false);
            return true;
        case kDxgiR8G8Snorm:
            SetUncompressedFormat(info, DDS_FMT_R8G8_SNORM, 2u, false);
            return true;
        case kDxgiR16Typeless:
        case kDxgiR16Float:
            SetUncompressedFormat(info, DDS_FMT_R16F, 2u, false);
            return true;
        case kDxgiR16Unorm:
            SetUncompressedFormat(info, DDS_FMT_R16, 2u, false);
            return true;
        case kDxgiR16Snorm:
            SetUncompressedFormat(info, DDS_FMT_R16_SNORM, 2u, false);
            return true;
        case kDxgiR8Typeless:
        case kDxgiR8Unorm:
            SetUncompressedFormat(info, DDS_FMT_R8, 1u, false);
            return true;
        case kDxgiR8Snorm:
            SetUncompressedFormat(info, DDS_FMT_R8_SNORM, 1u, false);
            return true;
        case kDxgiA8Unorm:
            SetUncompressedFormat(info, DDS_FMT_A8, 1u, false);
            return true;
        case kDxgiR9G9B9E5SharedExp:
            SetUncompressedFormat(info, DDS_FMT_R9G9B9E5, 4u, false);
            return true;
        case kDxgiBc1Typeless:
        case kDxgiBc1Unorm:
        case kDxgiBc1UnormSrgb:
            SetBlockFormat(info, DDS_FMT_BC1, 8u, true, false);
            return true;
        case kDxgiBc2Typeless:
        case kDxgiBc2Unorm:
        case kDxgiBc2UnormSrgb:
            SetBlockFormat(info, DDS_FMT_BC2, 16u, true, false);
            return true;
        case kDxgiBc3Typeless:
        case kDxgiBc3Unorm:
        case kDxgiBc3UnormSrgb:
            SetBlockFormat(info, DDS_FMT_BC3, 16u, true, false);
            return true;
        case kDxgiBc4Typeless:
        case kDxgiBc4Unorm:
            SetBlockFormat(info, DDS_FMT_BC4U, 8u, false, false);
            return true;
        case kDxgiBc4Snorm:
            SetBlockFormat(info, DDS_FMT_BC4S, 8u, false, false);
            return true;
        case kDxgiBc5Typeless:
        case kDxgiBc5Unorm:
            SetBlockFormat(info, DDS_FMT_BC5U, 16u, false, false);
            return true;
        case kDxgiBc5Snorm:
            SetBlockFormat(info, DDS_FMT_BC5S, 16u, false, false);
            return true;
        case kDxgiB5G6R5Unorm:
            SetUncompressedFormat(info, DDS_FMT_B5G6R5, 2u, false);
            return true;
        case kDxgiB5G5R5A1Unorm:
            SetUncompressedFormat(info, DDS_FMT_B5G5R5A1, 2u, true);
            return true;
        case kDxgiB8G8R8A8Unorm:
        case kDxgiB8G8R8A8Typeless:
        case kDxgiB8G8R8A8UnormSrgb:
            SetUncompressedFormat(info, DDS_FMT_BGRA8, 4u, true);
            return true;
        case kDxgiB8G8R8X8Unorm:
        case kDxgiB8G8R8X8Typeless:
        case kDxgiB8G8R8X8UnormSrgb:
            SetUncompressedFormat(info, DDS_FMT_BGRX8, 4u, false);
            return true;
        case kDxgiBc6hTypeless:
        case kDxgiBc6hUf16:
            SetBlockFormat(info, DDS_FMT_BC6H_UF16, 16u, false, false);
            return true;
        case kDxgiBc6hSf16:
            SetBlockFormat(info, DDS_FMT_BC6H_SF16, 16u, false, false);
            return true;
        case kDxgiBc7Typeless:
        case kDxgiBc7Unorm:
        case kDxgiBc7UnormSrgb:
            SetBlockFormat(info, DDS_FMT_BC7, 16u, true, false);
            return true;
        case kDxgiB4G4R4A4Unorm:
            SetUncompressedFormat(info, DDS_FMT_B4G4R4A4, 2u, true);
            return true;
        default:
            return false;
    }
}

static bool ClassifyFourCCFormat(uint32 fourCC, DdsHeaderInfo& info)
{
    switch (fourCC)
    {
        case MakeFourCC('D', 'X', 'T', '1'):
            SetBlockFormat(info, DDS_FMT_BC1, 8u, true, false);
            return true;
        case MakeFourCC('D', 'X', 'T', '2'):
            SetBlockFormat(info, DDS_FMT_BC2, 16u, true, true);
            return true;
        case MakeFourCC('D', 'X', 'T', '3'):
            SetBlockFormat(info, DDS_FMT_BC2, 16u, true, false);
            return true;
        case MakeFourCC('D', 'X', 'T', '4'):
            SetBlockFormat(info, DDS_FMT_BC3, 16u, true, true);
            return true;
        case MakeFourCC('D', 'X', 'T', '5'):
            SetBlockFormat(info, DDS_FMT_BC3, 16u, true, false);
            return true;
        case MakeFourCC('A', 'T', 'I', '1'):
        case MakeFourCC('B', 'C', '4', 'U'):
            SetBlockFormat(info, DDS_FMT_BC4U, 8u, false, false);
            return true;
        case MakeFourCC('B', 'C', '4', 'S'):
            SetBlockFormat(info, DDS_FMT_BC4S, 8u, false, false);
            return true;
        case MakeFourCC('A', 'T', 'I', '2'):
        case MakeFourCC('B', 'C', '5', 'U'):
            SetBlockFormat(info, DDS_FMT_BC5U, 16u, false, false);
            return true;
        case MakeFourCC('B', 'C', '5', 'S'):
            SetBlockFormat(info, DDS_FMT_BC5S, 16u, false, false);
            return true;
        case 36u:  // D3DFMT_A16B16G16R16
            SetUncompressedFormat(info, DDS_FMT_RGBA16, 8u, true);
            return true;
        case 110u:  // D3DFMT_Q16W16V16U16
            SetUncompressedFormat(info, DDS_FMT_RGBA16_SNORM, 8u, true);
            return true;
        case 111u:  // D3DFMT_R16F
            SetUncompressedFormat(info, DDS_FMT_R16F, 2u, false);
            return true;
        case 112u:  // D3DFMT_G16R16F
            SetUncompressedFormat(info, DDS_FMT_R16G16F, 4u, false);
            return true;
        case 113u:  // D3DFMT_A16B16G16R16F
            SetUncompressedFormat(info, DDS_FMT_RGBA16F, 8u, true);
            return true;
        case 114u:  // D3DFMT_R32F
            SetUncompressedFormat(info, DDS_FMT_R32F, 4u, false);
            return true;
        case 115u:  // D3DFMT_G32R32F
            SetUncompressedFormat(info, DDS_FMT_R32G32F, 8u, false);
            return true;
        case 116u:  // D3DFMT_A32B32G32R32F
            SetUncompressedFormat(info, DDS_FMT_RGBA32F, 16u, true);
            return true;
        default:
            return false;
    }
}

static bool ClassifyLegacyBitmaskFormat(uint32 pfFlags,
                                        uint32 bitCount,
                                        uint32 rMask,
                                        uint32 gMask,
                                        uint32 bMask,
                                        uint32 aMask,
                                        DdsHeaderInfo& info)
{
    if (bitCount != 8u && bitCount != 16u && bitCount != 24u && bitCount != 32u)
    {
        return false;
    }
    uint32 bpp = bitCount / 8u;
    bool hasAlphaFlag = (pfFlags & kDdpfAlphaPixels) != 0u;

    if ((pfFlags & kDdpfBumpDuDv) != 0u)
    {
        if (bitCount == 16u && rMask == 0x00FFu && gMask == 0xFF00u)
        {
            SetUncompressedFormat(info, DDS_FMT_R8G8_SNORM, 2u, false);
            return true;
        }
        if (bitCount == 32u && rMask == 0x0000FFFFu && gMask == 0xFFFF0000u)
        {
            SetUncompressedFormat(info, DDS_FMT_R16G16_SNORM, 4u, false);
            return true;
        }
        if (bitCount == 32u && rMask == 0x000000FFu && gMask == 0x0000FF00u &&
            bMask == 0x00FF0000u && aMask == 0xFF000000u)
        {
            SetUncompressedFormat(info, DDS_FMT_RGBA8_SNORM, 4u, true);
            return true;
        }
        return false;
    }

    if ((pfFlags & kDdpfAlpha) != 0u && (pfFlags & kDdpfRgb) == 0u &&
        (pfFlags & kDdpfLuminance) == 0u)
    {
        if (bitCount == 8u)
        {
            SetUncompressedFormat(info, DDS_FMT_A8, 1u, false);
            return true;
        }
        return false;
    }

    if ((pfFlags & kDdpfLuminance) != 0u)
    {
        if (bitCount == 8u && rMask == 0xFFu && !hasAlphaFlag)
        {
            SetUncompressedFormat(info, DDS_FMT_R8, 1u, false);
            return true;
        }
        if (bitCount == 16u && rMask == 0xFFFFu && !hasAlphaFlag)
        {
            SetUncompressedFormat(info, DDS_FMT_R16, 2u, false);
            return true;
        }
        if (bitCount == 16u && rMask == 0x00FFu && aMask == 0xFF00u &&
            hasAlphaFlag)
        {
            SetUncompressedFormat(info, DDS_FMT_A8L8, 2u, true);
            return true;
        }
        if (rMask == 0u)
        {
            return false;
        }
        SetUncompressedFormat(info, DDS_FMT_BITMASK, bpp,
                              hasAlphaFlag && aMask != 0u);
        info.bIsLuminanceMask = true;
        AnalyzeMask(rMask, info.rMask);
        AnalyzeMask(hasAlphaFlag ? aMask : 0u, info.aMask);
        return true;
    }

    if ((pfFlags & kDdpfRgb) != 0u)
    {
        if (bitCount == 32u)
        {
            if (rMask == 0x00FF0000u && gMask == 0x0000FF00u &&
                bMask == 0x000000FFu)
            {
                if (hasAlphaFlag && aMask == 0xFF000000u)
                {
                    SetUncompressedFormat(info, DDS_FMT_BGRA8, 4u, true);
                }
                else
                {
                    SetUncompressedFormat(info, DDS_FMT_BGRX8, 4u, false);
                }
                return true;
            }
            if (rMask == 0x000000FFu && gMask == 0x0000FF00u &&
                bMask == 0x00FF0000u && hasAlphaFlag && aMask == 0xFF000000u)
            {
                SetUncompressedFormat(info, DDS_FMT_RGBA8, 4u, true);
                return true;
            }
            if (rMask == 0x0000FFFFu && gMask == 0xFFFF0000u && bMask == 0u)
            {
                SetUncompressedFormat(info, DDS_FMT_R16G16, 4u, false);
                return true;
            }
        }
        else if (bitCount == 24u)
        {
            if (rMask == 0x00FF0000u && gMask == 0x0000FF00u &&
                bMask == 0x000000FFu)
            {
                SetUncompressedFormat(info, DDS_FMT_BGR8_24, 3u, false);
                return true;
            }
            if (rMask == 0x000000FFu && gMask == 0x0000FF00u &&
                bMask == 0x00FF0000u)
            {
                SetUncompressedFormat(info, DDS_FMT_RGB8_24, 3u, false);
                return true;
            }
        }
        else if (bitCount == 16u)
        {
            if (rMask == 0xF800u && gMask == 0x07E0u && bMask == 0x001Fu &&
                !hasAlphaFlag)
            {
                SetUncompressedFormat(info, DDS_FMT_B5G6R5, 2u, false);
                return true;
            }
            if (rMask == 0x7C00u && gMask == 0x03E0u && bMask == 0x001Fu &&
                hasAlphaFlag && aMask == 0x8000u)
            {
                SetUncompressedFormat(info, DDS_FMT_B5G5R5A1, 2u, true);
                return true;
            }
            if (rMask == 0x0F00u && gMask == 0x00F0u && bMask == 0x000Fu &&
                hasAlphaFlag && aMask == 0xF000u)
            {
                SetUncompressedFormat(info, DDS_FMT_B4G4R4A4, 2u, true);
                return true;
            }
            if (rMask == 0x00FFu && gMask == 0xFF00u && bMask == 0u &&
                !hasAlphaFlag)
            {
                SetUncompressedFormat(info, DDS_FMT_R8G8, 2u, false);
                return true;
            }
        }

        if (rMask == 0u && gMask == 0u && bMask == 0u && aMask == 0u)
        {
            return false;
        }
        SetUncompressedFormat(info, DDS_FMT_BITMASK, bpp,
                              hasAlphaFlag && aMask != 0u);
        AnalyzeMask(rMask, info.rMask);
        AnalyzeMask(gMask, info.gMask);
        AnalyzeMask(bMask, info.bMask);
        AnalyzeMask(hasAlphaFlag ? aMask : 0u, info.aMask);
        return true;
    }

    return false;
}

static bool CalcMipSurfaceBytes(uint32 w,
                                uint32 h,
                                const DdsHeaderInfo& info,
                                uint64_t& outBytes)
{
    uint64_t bytes = 0;
    if (info.blockBytes > 0u)
    {
        uint64_t bw = ((uint64_t)w + 3ULL) / 4ULL;
        uint64_t bh = ((uint64_t)h + 3ULL) / 4ULL;
        if (bw > UINT64_MAX / bh)
        {
            return false;
        }
        uint64_t blocks = bw * bh;
        if (blocks > UINT64_MAX / (uint64_t)info.blockBytes)
        {
            return false;
        }
        bytes = blocks * (uint64_t)info.blockBytes;
    }
    else
    {
        uint64_t pixels = (uint64_t)w * (uint64_t)h;
        if (info.bytesPerPixel == 0u ||
            pixels > UINT64_MAX / (uint64_t)info.bytesPerPixel)
        {
            return false;
        }
        bytes = pixels * (uint64_t)info.bytesPerPixel;
    }
    outBytes = bytes;
    return true;
}

static bool ComputeSliceLayout(uint64_t fileSize,
                               bool hasDx10,
                               uint32 dx10Dim,
                               uint32 dx10MiscFlag,
                               uint32 dx10ArraySize,
                               uint32 dwCaps2,
                               DdsHeaderInfo& info,
                               bool& bOutOfMemory)
{
    if (fileSize < info.dataOffset)
    {
        return false;
    }
    uint64_t availBytes = fileSize - info.dataOffset;

    if (!CalcMipSurfaceBytes(info.width, info.height, info, info.mip0Bytes) ||
        info.mip0Bytes == 0ULL)
    {
        return false;
    }
    if (info.mip0Bytes > kMaxDdsSurfaceBytes ||
        info.mip0Bytes > (uint64_t)SIZE_MAX)
    {
        bOutOfMemory = true;
        return false;
    }
    if (availBytes < info.mip0Bytes)
    {
        return false;
    }

    // Compute total bytes of one slice's mipmap chain
    uint64_t mipChainBytes = 0ULL;
    uint32 mw = info.width;
    uint32 mh = info.height;
    for (uint32 m = 0u; m < info.mipCount; m++)
    {
        uint64_t levelBytes = 0ULL;
        if (!CalcMipSurfaceBytes(mw, mh, info, levelBytes) ||
            levelBytes > UINT64_MAX - mipChainBytes)
        {
            return false;
        }
        mipChainBytes += levelBytes;
        mw = MaxU32(1u, mw >> 1);
        mh = MaxU32(1u, mh >> 1);
    }

    bool isVolume =
        (hasDx10 && dx10Dim == kDdsDimTexture3D) ||
        (!hasDx10 && (dwCaps2 & kDdsCaps2Volume) != 0u && info.depth > 1u);

    uint64_t declaredFrames = 1ULL;
    if (isVolume)
    {
        declaredFrames = (uint64_t)MaxU32(1u, info.depth);
        info.frameStride = info.mip0Bytes;
    }
    else
    {
        bool isCube = (hasDx10 && (dx10MiscFlag & kDdsMiscTextureCube) != 0u) ||
                      (!hasDx10 && (dwCaps2 & kDdsCaps2Cubemap) != 0u);
        uint64_t faces = 1ULL;
        if (isCube)
        {
            if (hasDx10)
            {
                faces = 6ULL;
            }
            else
            {
                uint32 faceBits = dwCaps2 & kDdsCaps2CubemapAllFaces;
                uint32 count = 0u;
                for (uint32 b = 0u; b < 6u; b++)
                {
                    if ((faceBits & (1u << (10u + b))) != 0u)
                    {
                        count++;
                    }
                }
                faces = (count > 0u) ? (uint64_t)count : 6ULL;
            }
        }
        uint64_t arrayCount =
            hasDx10 ? (uint64_t)MaxU32(1u, dx10ArraySize) : 1ULL;
        if (arrayCount > kMaxDdsFrames)
        {
            arrayCount = kMaxDdsFrames;
        }
        declaredFrames = arrayCount * faces;
        info.frameStride = mipChainBytes;
    }

    if (declaredFrames > 1ULL && info.frameStride > 0ULL)
    {
        uint64_t maxFit =
            1ULL + (availBytes - info.mip0Bytes) / info.frameStride;
        info.frameCount =
            (uint32)MinU64(declaredFrames, MinU64(maxFit, kMaxDdsFrames));
    }
    else
    {
        info.frameCount = 1u;
    }
    if (info.frameCount == 0u)
    {
        info.frameCount = 1u;
    }
    return true;
}

static bool ParseDdsHeaders(FILE* pFile,
                            uint64_t fileSize,
                            DdsHeaderInfo& info,
                            bool& bOutOfMemory)
{
    if (fileSize < kDdsHeaderTotalBytes)
    {
        return false;
    }

    uint8 rawHeader[kDdsHeaderTotalBytes] = {};
    if (fread(rawHeader, 1, sizeof(rawHeader), pFile) != sizeof(rawHeader))
    {
        return false;
    }

    uint32 magic = ReadU32LE(rawHeader + 0);
    uint32 dwSize = ReadU32LE(rawHeader + 4);
    uint32 dwFlags = ReadU32LE(rawHeader + 8);
    uint32 dwHeight = ReadU32LE(rawHeader + 12);
    uint32 dwWidth = ReadU32LE(rawHeader + 16);
    uint32 dwDepth = ReadU32LE(rawHeader + 24);
    uint32 dwMipMapCount = ReadU32LE(rawHeader + 28);

    uint32 pfSize = ReadU32LE(rawHeader + 76);
    uint32 pfFlags = ReadU32LE(rawHeader + 80);
    uint32 pfFourCC = ReadU32LE(rawHeader + 84);
    uint32 pfBitCount = ReadU32LE(rawHeader + 88);
    uint32 pfRMask = ReadU32LE(rawHeader + 92);
    uint32 pfGMask = ReadU32LE(rawHeader + 96);
    uint32 pfBMask = ReadU32LE(rawHeader + 100);
    uint32 pfAMask = ReadU32LE(rawHeader + 104);
    uint32 dwCaps2 = ReadU32LE(rawHeader + 112);

    if (magic != kDdsMagic || dwSize != kDdsHeaderSize ||
        pfSize != kDdsPixelFormatSize)
    {
        return false;
    }

    bool hasDx10 = ((pfFlags & kDdpfFourCC) != 0u &&
                    pfFourCC == MakeFourCC('D', 'X', '1', '0'));
    uint32 dx10Dim = kDdsDimTexture2D;
    uint32 dx10MiscFlag = 0u;
    uint32 dx10ArraySize = 1u;

    if (hasDx10)
    {
        if (fileSize < kDdsHeaderTotalBytes + kDdsDx10HeaderBytes)
        {
            return false;
        }
        uint8 rawDx10[kDdsDx10HeaderBytes] = {};
        if (fread(rawDx10, 1, sizeof(rawDx10), pFile) != sizeof(rawDx10))
        {
            return false;
        }
        uint32 dxgiFormat = ReadU32LE(rawDx10 + 0);
        dx10Dim = ReadU32LE(rawDx10 + 4);
        dx10MiscFlag = ReadU32LE(rawDx10 + 8);
        dx10ArraySize = ReadU32LE(rawDx10 + 12);
        uint32 dx10MiscFlags2 = ReadU32LE(rawDx10 + 16);

        if (dx10Dim != 0u && dx10Dim != kDdsDimTexture1D &&
            dx10Dim != kDdsDimTexture2D && dx10Dim != kDdsDimTexture3D)
        {
            return false;
        }
        if (!ClassifyDxgiFormat(dxgiFormat, info))
        {
            return false;
        }

        uint32 alphaMode = dx10MiscFlags2 & kDdsAlphaModeMask;
        if (alphaMode == kDdsAlphaModePremultiplied)
        {
            info.bPremultiplied = true;
        }
        else if (alphaMode == kDdsAlphaModeOpaque)
        {
            info.bHasAlpha = false;
        }
        info.dataOffset = kDdsHeaderTotalBytes + kDdsDx10HeaderBytes;
    }
    else
    {
        info.dataOffset = kDdsHeaderTotalBytes;
        if ((pfFlags & kDdpfFourCC) != 0u)
        {
            if (!ClassifyFourCCFormat(pfFourCC, info))
            {
                return false;
            }
        }
        else
        {
            if (!ClassifyLegacyBitmaskFormat(pfFlags, pfBitCount, pfRMask,
                                             pfGMask, pfBMask, pfAMask, info))
            {
                return false;
            }
        }
    }

    if (hasDx10 && dx10Dim == kDdsDimTexture1D && dwHeight == 0u)
    {
        dwHeight = 1u;
    }

    if (dwWidth == 0u || dwHeight == 0u || dwWidth > MAX_IMAGE_DIMENSION ||
        dwHeight > MAX_IMAGE_DIMENSION)
    {
        return false;
    }
    if ((uint64_t)dwWidth * (uint64_t)dwHeight > (uint64_t)MAX_IMAGE_PIXELS)
    {
        bOutOfMemory = true;
        return false;
    }

    info.width = dwWidth;
    info.height = dwHeight;
    info.depth = (dwDepth > 0u) ? dwDepth : 1u;
    if ((dwFlags & kDdsdMipMapCount) != 0u && dwMipMapCount > 1u)
    {
        if (dwMipMapCount > kMaxDdsMipLevels)
        {
            return false;
        }
        info.mipCount = dwMipMapCount;
    }
    else
    {
        info.mipCount = 1u;
    }

    return ComputeSliceLayout(fileSize, hasDx10, dx10Dim, dx10MiscFlag,
                              dx10ArraySize, dwCaps2, info, bOutOfMemory);
}

////////////////////////////////////////////////////////////////////////////////
// Uncompressed surface decoder
////////////////////////////////////////////////////////////////////////////////

static void DecodeUncompressedPixel(const uint8* pSrc,
                                    const DdsHeaderInfo& info,
                                    uint8 dstBgra[4])
{
    uint8 r = 0;
    uint8 g = 0;
    uint8 b = 0;
    uint8 a = 255;

    switch (info.format)
    {
        case DDS_FMT_RGBA8:
            r = pSrc[0];
            g = pSrc[1];
            b = pSrc[2];
            a = pSrc[3];
            break;
        case DDS_FMT_BGRA8:
            b = pSrc[0];
            g = pSrc[1];
            r = pSrc[2];
            a = pSrc[3];
            break;
        case DDS_FMT_BGRX8:
            b = pSrc[0];
            g = pSrc[1];
            r = pSrc[2];
            break;
        case DDS_FMT_RGB8_24:
            r = pSrc[0];
            g = pSrc[1];
            b = pSrc[2];
            break;
        case DDS_FMT_BGR8_24:
            b = pSrc[0];
            g = pSrc[1];
            r = pSrc[2];
            break;
        case DDS_FMT_B5G6R5:
        {
            uint16 p = ReadU16LE(pSrc);
            r = Expand5To8(((uint32)p >> 11) & 0x1Fu);
            g = Expand6To8(((uint32)p >> 5) & 0x3Fu);
            b = Expand5To8((uint32)p & 0x1Fu);
            break;
        }
        case DDS_FMT_B5G5R5A1:
        {
            uint16 p = ReadU16LE(pSrc);
            r = Expand5To8(((uint32)p >> 10) & 0x1Fu);
            g = Expand5To8(((uint32)p >> 5) & 0x1Fu);
            b = Expand5To8((uint32)p & 0x1Fu);
            a = ((p & 0x8000u) != 0u) ? 255 : 0;
            break;
        }
        case DDS_FMT_B4G4R4A4:
        {
            uint16 p = ReadU16LE(pSrc);
            a = Expand4To8(((uint32)p >> 12) & 0xFu);
            r = Expand4To8(((uint32)p >> 8) & 0xFu);
            g = Expand4To8(((uint32)p >> 4) & 0xFu);
            b = Expand4To8((uint32)p & 0xFu);
            break;
        }
        case DDS_FMT_R10G10B10A2:
        {
            uint32 p = ReadU32LE(pSrc);
            r = Expand10To8(p & 0x3FFu);
            g = Expand10To8((p >> 10) & 0x3FFu);
            b = Expand10To8((p >> 20) & 0x3FFu);
            a = (uint8)(((p >> 30) & 0x3u) * 85u);
            break;
        }
        case DDS_FMT_R8:
        case DDS_FMT_A8:
            r = g = b = pSrc[0];
            break;
        case DDS_FMT_R8_SNORM:
            r = g = b = Snorm8ToByte((int8)pSrc[0]);
            break;
        case DDS_FMT_R8G8:
            r = pSrc[0];
            g = pSrc[1];
            b = 0;
            break;
        case DDS_FMT_R8G8_SNORM:
        {
            int8 sx = (int8)pSrc[0];
            int8 sy = (int8)pSrc[1];
            float nx = (sx == -128) ? -1.0f : (float)sx / 127.0f;
            float ny = (sy == -128) ? -1.0f : (float)sy / 127.0f;
            r = Snorm8ToByte(sx);
            g = Snorm8ToByte(sy);
            b = ReconstructNormalZByte(nx, ny);
            break;
        }
        case DDS_FMT_A8L8:
            r = g = b = pSrc[0];
            a = pSrc[1];
            break;
        case DDS_FMT_R16:
            r = g = b = Unorm16ToByte(ReadU16LE(pSrc));
            break;
        case DDS_FMT_R16_SNORM:
            r = g = b = Snorm16ToByte((int16)ReadU16LE(pSrc));
            break;
        case DDS_FMT_R16G16:
            r = Unorm16ToByte(ReadU16LE(pSrc + 0));
            g = Unorm16ToByte(ReadU16LE(pSrc + 2));
            b = 0;
            break;
        case DDS_FMT_R16G16_SNORM:
        {
            int16 sx = (int16)ReadU16LE(pSrc + 0);
            int16 sy = (int16)ReadU16LE(pSrc + 2);
            float nx = (sx == -32768) ? -1.0f : (float)sx / 32767.0f;
            float ny = (sy == -32768) ? -1.0f : (float)sy / 32767.0f;
            r = Snorm16ToByte(sx);
            g = Snorm16ToByte(sy);
            b = ReconstructNormalZByte(nx, ny);
            break;
        }
        case DDS_FMT_RGBA8_SNORM:
            r = Snorm8ToByte((int8)pSrc[0]);
            g = Snorm8ToByte((int8)pSrc[1]);
            b = Snorm8ToByte((int8)pSrc[2]);
            a = Snorm8ToByte((int8)pSrc[3]);
            break;
        case DDS_FMT_RGBA16:
            r = Unorm16ToByte(ReadU16LE(pSrc + 0));
            g = Unorm16ToByte(ReadU16LE(pSrc + 2));
            b = Unorm16ToByte(ReadU16LE(pSrc + 4));
            a = Unorm16ToByte(ReadU16LE(pSrc + 6));
            break;
        case DDS_FMT_RGBA16_SNORM:
            r = Snorm16ToByte((int16)ReadU16LE(pSrc + 0));
            g = Snorm16ToByte((int16)ReadU16LE(pSrc + 2));
            b = Snorm16ToByte((int16)ReadU16LE(pSrc + 4));
            a = Snorm16ToByte((int16)ReadU16LE(pSrc + 6));
            break;
        case DDS_FMT_R16F:
            r = g = b = ToneMapFloatToSrgbByte(HalfToFloat(ReadU16LE(pSrc)));
            break;
        case DDS_FMT_R16G16F:
            r = ToneMapFloatToSrgbByte(HalfToFloat(ReadU16LE(pSrc + 0)));
            g = ToneMapFloatToSrgbByte(HalfToFloat(ReadU16LE(pSrc + 2)));
            b = 0;
            break;
        case DDS_FMT_RGBA16F:
            r = ToneMapFloatToSrgbByte(HalfToFloat(ReadU16LE(pSrc + 0)));
            g = ToneMapFloatToSrgbByte(HalfToFloat(ReadU16LE(pSrc + 2)));
            b = ToneMapFloatToSrgbByte(HalfToFloat(ReadU16LE(pSrc + 4)));
            a = FloatAlphaToByte(HalfToFloat(ReadU16LE(pSrc + 6)));
            break;
        case DDS_FMT_R32F:
            r = g = b = ToneMapFloatToSrgbByte(ReadF32LE(pSrc));
            break;
        case DDS_FMT_R32G32F:
            r = ToneMapFloatToSrgbByte(ReadF32LE(pSrc + 0));
            g = ToneMapFloatToSrgbByte(ReadF32LE(pSrc + 4));
            b = 0;
            break;
        case DDS_FMT_RGB32F:
            r = ToneMapFloatToSrgbByte(ReadF32LE(pSrc + 0));
            g = ToneMapFloatToSrgbByte(ReadF32LE(pSrc + 4));
            b = ToneMapFloatToSrgbByte(ReadF32LE(pSrc + 8));
            break;
        case DDS_FMT_RGBA32F:
            r = ToneMapFloatToSrgbByte(ReadF32LE(pSrc + 0));
            g = ToneMapFloatToSrgbByte(ReadF32LE(pSrc + 4));
            b = ToneMapFloatToSrgbByte(ReadF32LE(pSrc + 8));
            a = FloatAlphaToByte(ReadF32LE(pSrc + 12));
            break;
        case DDS_FMT_R11G11B10F:
        {
            uint32 p = ReadU32LE(pSrc);
            r = ToneMapFloatToSrgbByte(UFloatToFloat(p & 0x7FFu, 6u));
            g = ToneMapFloatToSrgbByte(UFloatToFloat((p >> 11) & 0x7FFu, 6u));
            b = ToneMapFloatToSrgbByte(UFloatToFloat((p >> 22) & 0x3FFu, 5u));
            break;
        }
        case DDS_FMT_R9G9B9E5:
        {
            uint32 p = ReadU32LE(pSrc);
            int exp = (int)((p >> 27) & 0x1Fu) - 24;
            float scale = ldexpf(1.0f, exp);
            r = ToneMapFloatToSrgbByte((float)(p & 0x1FFu) * scale);
            g = ToneMapFloatToSrgbByte((float)((p >> 9) & 0x1FFu) * scale);
            b = ToneMapFloatToSrgbByte((float)((p >> 18) & 0x1FFu) * scale);
            break;
        }
        case DDS_FMT_BITMASK:
        {
            uint32 raw = 0u;
            for (uint32 i = 0u; i < info.bytesPerPixel; i++)
            {
                raw |= (uint32)pSrc[i] << (i * 8u);
            }
            if (info.bIsLuminanceMask)
            {
                r = g = b = ExtractMaskedChannel(raw, info.rMask);
            }
            else
            {
                r = ExtractMaskedChannel(raw, info.rMask);
                g = ExtractMaskedChannel(raw, info.gMask);
                b = ExtractMaskedChannel(raw, info.bMask);
            }
            if (info.aMask.bits > 0u)
            {
                a = ExtractMaskedChannel(raw, info.aMask);
            }
            break;
        }
        default:
            break;
    }

    dstBgra[0] = b;
    dstBgra[1] = g;
    dstBgra[2] = r;
    dstBgra[3] = info.bHasAlpha ? a : 255;
}

static bool DecodeUncompressedSurface(const uint8* pSrc,
                                      size_t srcSize,
                                      const DdsHeaderInfo& info,
                                      uint8* pDst)
{
    size_t pixelCount = (size_t)info.width * (size_t)info.height;
    size_t bpp = (size_t)info.bytesPerPixel;
    if (bpp == 0 || srcSize < pixelCount * bpp)
    {
        return false;
    }

    for (size_t i = 0; i < pixelCount; i++)
    {
        DecodeUncompressedPixel(pSrc + i * bpp, info, pDst + i * 4);
    }
    return true;
}

////////////////////////////////////////////////////////////////////////////////
// BC1 / BC2 / BC3 / BC4 / BC5 block decoders
////////////////////////////////////////////////////////////////////////////////

static void DecodeBc1ColorBlock(const uint8 block[8],
                                bool bAllowPunchThrough,
                                uint8 outRgba[16][4])
{
    uint16 c0 = ReadU16LE(block + 0);
    uint16 c1 = ReadU16LE(block + 2);
    uint32 indices = ReadU32LE(block + 4);

    uint8 pal[4][4] = {};
    pal[0][0] = Expand5To8(((uint32)c0 >> 11) & 0x1Fu);
    pal[0][1] = Expand6To8(((uint32)c0 >> 5) & 0x3Fu);
    pal[0][2] = Expand5To8((uint32)c0 & 0x1Fu);
    pal[0][3] = 255;

    pal[1][0] = Expand5To8(((uint32)c1 >> 11) & 0x1Fu);
    pal[1][1] = Expand6To8(((uint32)c1 >> 5) & 0x3Fu);
    pal[1][2] = Expand5To8((uint32)c1 & 0x1Fu);
    pal[1][3] = 255;

    if (!bAllowPunchThrough || c0 > c1)
    {
        pal[2][0] = (uint8)((2u * pal[0][0] + pal[1][0] + 1u) / 3u);
        pal[2][1] = (uint8)((2u * pal[0][1] + pal[1][1] + 1u) / 3u);
        pal[2][2] = (uint8)((2u * pal[0][2] + pal[1][2] + 1u) / 3u);
        pal[2][3] = 255;

        pal[3][0] = (uint8)((pal[0][0] + 2u * pal[1][0] + 1u) / 3u);
        pal[3][1] = (uint8)((pal[0][1] + 2u * pal[1][1] + 1u) / 3u);
        pal[3][2] = (uint8)((pal[0][2] + 2u * pal[1][2] + 1u) / 3u);
        pal[3][3] = 255;
    }
    else
    {
        pal[2][0] = (uint8)(((uint32)pal[0][0] + pal[1][0]) / 2u);
        pal[2][1] = (uint8)(((uint32)pal[0][1] + pal[1][1]) / 2u);
        pal[2][2] = (uint8)(((uint32)pal[0][2] + pal[1][2]) / 2u);
        pal[2][3] = 255;

        pal[3][0] = 0;
        pal[3][1] = 0;
        pal[3][2] = 0;
        pal[3][3] = 0;
    }

    for (uint32 i = 0u; i < 16u; i++)
    {
        uint32 idx = (indices >> (i * 2u)) & 3u;
        outRgba[i][0] = pal[idx][0];
        outRgba[i][1] = pal[idx][1];
        outRgba[i][2] = pal[idx][2];
        outRgba[i][3] = pal[idx][3];
    }
}

static void DecodeBc4UChannel(const uint8 block[8], uint8 outVals[16])
{
    uint32 a0 = block[0];
    uint32 a1 = block[1];
    uint8 pal[8] = {};
    pal[0] = (uint8)a0;
    pal[1] = (uint8)a1;

    if (a0 > a1)
    {
        for (uint32 k = 1u; k <= 6u; k++)
        {
            pal[1u + k] = (uint8)(((7u - k) * a0 + k * a1 + 3u) / 7u);
        }
    }
    else
    {
        for (uint32 k = 1u; k <= 4u; k++)
        {
            pal[1u + k] = (uint8)(((5u - k) * a0 + k * a1 + 2u) / 5u);
        }
        pal[6] = 0;
        pal[7] = 255;
    }

    uint64_t idxBits = 0ULL;
    for (uint32 i = 0u; i < 6u; i++)
    {
        idxBits |= (uint64_t)block[2u + i] << (i * 8u);
    }

    for (uint32 i = 0u; i < 16u; i++)
    {
        uint32 idx = (uint32)((idxBits >> (i * 3u)) & 7ULL);
        outVals[i] = pal[idx];
    }
}

static void DecodeBc4SChannel(const uint8 block[8], float outVals[16])
{
    int8 r0 = (int8)block[0];
    int8 r1 = (int8)block[1];
    float f0 = (r0 == -128) ? -1.0f : (float)r0 / 127.0f;
    float f1 = (r1 == -128) ? -1.0f : (float)r1 / 127.0f;

    float pal[8] = {};
    pal[0] = f0;
    pal[1] = f1;

    if (r0 > r1)
    {
        for (int k = 1; k <= 6; k++)
        {
            pal[1 + k] = ((float)(7 - k) * f0 + (float)k * f1) / 7.0f;
        }
    }
    else
    {
        for (int k = 1; k <= 4; k++)
        {
            pal[1 + k] = ((float)(5 - k) * f0 + (float)k * f1) / 5.0f;
        }
        pal[6] = -1.0f;
        pal[7] = 1.0f;
    }

    uint64_t idxBits = 0ULL;
    for (uint32 i = 0u; i < 6u; i++)
    {
        idxBits |= (uint64_t)block[2u + i] << (i * 8u);
    }

    for (uint32 i = 0u; i < 16u; i++)
    {
        uint32 idx = (uint32)((idxBits >> (i * 3u)) & 7ULL);
        outVals[i] = pal[idx];
    }
}

static void DecodeBc2Block(const uint8 block[16], uint8 outRgba[16][4])
{
    uint64_t alphaBits = ReadU64LE(block + 0);
    DecodeBc1ColorBlock(block + 8, false, outRgba);
    for (uint32 i = 0u; i < 16u; i++)
    {
        uint32 a4 = (uint32)((alphaBits >> (i * 4u)) & 0xFULL);
        outRgba[i][3] = Expand4To8(a4);
    }
}

static void DecodeBc3Block(const uint8 block[16], uint8 outRgba[16][4])
{
    uint8 alphas[16] = {};
    DecodeBc4UChannel(block + 0, alphas);
    DecodeBc1ColorBlock(block + 8, false, outRgba);
    for (uint32 i = 0u; i < 16u; i++)
    {
        outRgba[i][3] = alphas[i];
    }
}

static void DecodeBc4UBlock(const uint8 block[8], uint8 outRgba[16][4])
{
    uint8 vals[16] = {};
    DecodeBc4UChannel(block, vals);
    for (uint32 i = 0u; i < 16u; i++)
    {
        outRgba[i][0] = vals[i];
        outRgba[i][1] = vals[i];
        outRgba[i][2] = vals[i];
        outRgba[i][3] = 255;
    }
}

static void DecodeBc4SBlock(const uint8 block[8], uint8 outRgba[16][4])
{
    float vals[16] = {};
    DecodeBc4SChannel(block, vals);
    for (uint32 i = 0u; i < 16u; i++)
    {
        uint8 g = ClampByte((int)((vals[i] * 0.5f + 0.5f) * 255.0f + 0.5f));
        outRgba[i][0] = g;
        outRgba[i][1] = g;
        outRgba[i][2] = g;
        outRgba[i][3] = 255;
    }
}

static void DecodeBc5UBlock(const uint8 block[16], uint8 outRgba[16][4])
{
    uint8 xVals[16] = {};
    uint8 yVals[16] = {};
    DecodeBc4UChannel(block + 0, xVals);
    DecodeBc4UChannel(block + 8, yVals);
    for (uint32 i = 0u; i < 16u; i++)
    {
        float nx = ((float)xVals[i] / 255.0f) * 2.0f - 1.0f;
        float ny = ((float)yVals[i] / 255.0f) * 2.0f - 1.0f;
        outRgba[i][0] = xVals[i];
        outRgba[i][1] = yVals[i];
        outRgba[i][2] = ReconstructNormalZByte(nx, ny);
        outRgba[i][3] = 255;
    }
}

static void DecodeBc5SBlock(const uint8 block[16], uint8 outRgba[16][4])
{
    float xVals[16] = {};
    float yVals[16] = {};
    DecodeBc4SChannel(block + 0, xVals);
    DecodeBc4SChannel(block + 8, yVals);
    for (uint32 i = 0u; i < 16u; i++)
    {
        outRgba[i][0] =
            ClampByte((int)((xVals[i] * 0.5f + 0.5f) * 255.0f + 0.5f));
        outRgba[i][1] =
            ClampByte((int)((yVals[i] * 0.5f + 0.5f) * 255.0f + 0.5f));
        outRgba[i][2] = ReconstructNormalZByte(xVals[i], yVals[i]);
        outRgba[i][3] = 255;
    }
}

////////////////////////////////////////////////////////////////////////////////
// BC6H & BC7 shared specification tables & 128-bit reader
////////////////////////////////////////////////////////////////////////////////

struct BlockBitReader
{
    uint64_t lo;
    uint64_t hi;
    uint32 pos;

    void Init(const uint8 block[16])
    {
        lo = ReadU64LE(block + 0);
        hi = ReadU64LE(block + 8);
        pos = 0u;
    }

    uint32 ReadBits(uint32 count)
    {
        if (count == 0u || count > 31u || pos + count > 128u)
        {
            pos = 128u;
            return 0u;
        }
        uint32 result = 0u;
        if (pos < 64u)
        {
            uint32 inLo = 64u - pos;
            if (count <= inLo)
            {
                result = (uint32)((lo >> pos) & ((1ULL << count) - 1ULL));
            }
            else
            {
                uint32 inHi = count - inLo;
                uint64_t loPart = lo >> pos;
                uint64_t hiPart = hi & ((1ULL << inHi) - 1ULL);
                result = (uint32)(loPart | (hiPart << inLo));
            }
        }
        else
        {
            uint32 shift = pos - 64u;
            result = (uint32)((hi >> shift) & ((1ULL << count) - 1ULL));
        }
        pos += count;
        return result;
    }
};

// Direct3D 11 specification 2-subset partition table (1 bit per texel, 64
// shapes) First 32 shapes are shared between BC6H and BC7.
static const uint16 kBcPartition2[64] = {
    0xCCCCu, 0x8888u, 0xEEEEu, 0xECC8u, 0xC880u, 0xFEECu, 0xFEC8u, 0xEC80u,
    0xC800u, 0xFFECu, 0xFE80u, 0xE800u, 0xFFE8u, 0xFF00u, 0xFFF0u, 0xF000u,
    0xF710u, 0x008Eu, 0x7100u, 0x08CEu, 0x008Cu, 0x7310u, 0x3100u, 0x8CCEu,
    0x088Cu, 0x3110u, 0x6666u, 0x366Cu, 0x17E8u, 0x0FF0u, 0x718Eu, 0x399Cu,
    0xAAAAu, 0xF0F0u, 0x5A5Au, 0x33CCu, 0x3C3Cu, 0x55AAu, 0x9696u, 0xA55Au,
    0x73CEu, 0x13C8u, 0x324Cu, 0x3BDCu, 0x6996u, 0xC33Cu, 0x9966u, 0x0660u,
    0x0272u, 0x04E4u, 0x4E40u, 0x2720u, 0xC936u, 0x936Cu, 0x39C6u, 0x639Cu,
    0x9336u, 0x9CC6u, 0x817Eu, 0xE718u, 0xCCF0u, 0x0FCCu, 0x7744u, 0xEE22u};

// Direct3D 11 specification 3-subset partition table (2 bits per texel, 64
// shapes)
static const uint32 kBcPartition3[64] = {
    0xAA685050u, 0x6A5A5040u, 0x5A5A4200u, 0x5450A0A8u, 0xA5A50000u,
    0xA0A05050u, 0x5555A0A0u, 0x5A5A5050u, 0xAA550000u, 0xAA555500u,
    0xAAAA5500u, 0x90909090u, 0x94949494u, 0xA4A4A4A4u, 0xA9A59450u,
    0x2A0A4250u, 0xA5945040u, 0x0A425054u, 0xA5A5A500u, 0x55A0A0A0u,
    0xA8A85454u, 0x6A6A4040u, 0xA4A45000u, 0x1A1A0500u, 0x0050A4A4u,
    0xAAA59090u, 0x14696914u, 0x69691400u, 0xA08585A0u, 0xAA821414u,
    0x50A4A450u, 0x6A5A0200u, 0xA9A58000u, 0x5090A0A8u, 0xA8A09050u,
    0x24242424u, 0x00AA5500u, 0x24924924u, 0x24499224u, 0x50A50A50u,
    0x500AA550u, 0xAAAA4444u, 0x66660000u, 0xA5A0A5A0u, 0x50A050A0u,
    0x69286928u, 0x44AAAA44u, 0x66666600u, 0xAA444444u, 0x54A854A8u,
    0x95809580u, 0x96969600u, 0xA85454A8u, 0x80959580u, 0xAA141414u,
    0x96960000u, 0xAAAA1414u, 0xA05050A0u, 0xA0A5A5A0u, 0x96000000u,
    0x40804080u, 0xA9A8A9A8u, 0xAAAAAA44u, 0x2A4A5254u};

// Anchor (fix-up) texel indices for subset 1 (2-subset partitions)
static const uint8 kBcAnchor2[64] = {
    15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15,
    15, 2,  8,  2,  2,  8,  8,  15, 2,  8,  2,  2,  8,  8,  2,  2,
    15, 15, 6,  8,  2,  8,  15, 15, 2,  8,  2,  2,  2,  15, 15, 6,
    6,  2,  6,  8,  15, 15, 2,  2,  15, 15, 15, 15, 15, 2,  2,  15};

// Anchor (fix-up) texel indices for subset 1 (3-subset partitions)
static const uint8 kBcAnchor3a[64] = {
    3, 3,  15, 15, 8, 3,  15, 15, 8,  8,  6,  6,  6,  5,  3,  3,
    3, 3,  8,  15, 3, 3,  6,  10, 5,  8,  8,  6,  8,  5,  15, 15,
    8, 15, 3,  5,  6, 10, 8,  15, 15, 3,  15, 5,  15, 15, 15, 15,
    3, 15, 5,  5,  5, 8,  5,  10, 5,  10, 8,  13, 15, 12, 3,  3};

// Anchor (fix-up) texel indices for subset 2 (3-subset partitions)
static const uint8 kBcAnchor3b[64] = {
    15, 8, 8,  3,  15, 15, 3,  8,  15, 15, 15, 15, 15, 15, 15, 8,
    15, 8, 15, 3,  15, 8,  15, 8,  3,  15, 6,  10, 15, 15, 10, 8,
    15, 3, 15, 10, 10, 8,  9,  10, 6,  15, 8,  15, 3,  6,  6,  8,
    15, 3, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 3,  15, 15, 8};

static const int kBcWeights2[4] = {0, 21, 43, 64};
static const int kBcWeights3[8] = {0, 9, 18, 27, 37, 46, 55, 64};
static const int kBcWeights4[16] = {0,  4,  9,  13, 17, 21, 26, 30,
                                    34, 38, 43, 47, 51, 55, 60, 64};

static bool IsBcFixUpIndex(uint32 numSubsets, uint32 shape, uint32 texel)
{
    if (texel == 0u)
    {
        return true;
    }
    if (numSubsets == 2u)
    {
        return texel == (uint32)kBcAnchor2[shape];
    }
    if (numSubsets == 3u)
    {
        return texel == (uint32)kBcAnchor3a[shape] ||
               texel == (uint32)kBcAnchor3b[shape];
    }
    return false;
}

static uint32 GetBcSubset(uint32 numSubsets, uint32 shape, uint32 texel)
{
    if (numSubsets == 2u)
    {
        return ((uint32)kBcPartition2[shape] >> texel) & 1u;
    }
    if (numSubsets == 3u)
    {
        return (kBcPartition3[shape] >> (texel * 2u)) & 3u;
    }
    return 0u;
}

////////////////////////////////////////////////////////////////////////////////
// BC6H block decoder (full Direct3D 11 spec: all 14 modes, UF16 & SF16)
////////////////////////////////////////////////////////////////////////////////

// Packed BC6H header bit descriptors: high nibble = field, low nibble = bit
// Field encoding: 0=NA, 1=M, 2=D, 3=RW, 4=RX, 5=RY, 6=RZ,
//                 7=GW, 8=GX, 9=GY, 10=GZ, 11=BW, 12=BX, 13=BY, 14=BZ
static const uint8 kBc6hDesc[14][82] = {
    // Mode 1 (0x00): 10 5 5 5
    {0x10u, 0x11u, 0x94u, 0xD4u, 0xE4u, 0x30u, 0x31u, 0x32u, 0x33u, 0x34u,
     0x35u, 0x36u, 0x37u, 0x38u, 0x39u, 0x70u, 0x71u, 0x72u, 0x73u, 0x74u,
     0x75u, 0x76u, 0x77u, 0x78u, 0x79u, 0xB0u, 0xB1u, 0xB2u, 0xB3u, 0xB4u,
     0xB5u, 0xB6u, 0xB7u, 0xB8u, 0xB9u, 0x40u, 0x41u, 0x42u, 0x43u, 0x44u,
     0xA4u, 0x90u, 0x91u, 0x92u, 0x93u, 0x80u, 0x81u, 0x82u, 0x83u, 0x84u,
     0xE0u, 0xA0u, 0xA1u, 0xA2u, 0xA3u, 0xC0u, 0xC1u, 0xC2u, 0xC3u, 0xC4u,
     0xE1u, 0xD0u, 0xD1u, 0xD2u, 0xD3u, 0x50u, 0x51u, 0x52u, 0x53u, 0x54u,
     0xE2u, 0x60u, 0x61u, 0x62u, 0x63u, 0x64u, 0xE3u, 0x20u, 0x21u, 0x22u,
     0x23u, 0x24u},
    // Mode 2 (0x01): 7 6 6 6
    {0x10u, 0x11u, 0x95u, 0xA4u, 0xA5u, 0x30u, 0x31u, 0x32u, 0x33u, 0x34u,
     0x35u, 0x36u, 0xE0u, 0xE1u, 0xD4u, 0x70u, 0x71u, 0x72u, 0x73u, 0x74u,
     0x75u, 0x76u, 0xD5u, 0xE2u, 0x94u, 0xB0u, 0xB1u, 0xB2u, 0xB3u, 0xB4u,
     0xB5u, 0xB6u, 0xE3u, 0xE5u, 0xE4u, 0x40u, 0x41u, 0x42u, 0x43u, 0x44u,
     0x45u, 0x90u, 0x91u, 0x92u, 0x93u, 0x80u, 0x81u, 0x82u, 0x83u, 0x84u,
     0x85u, 0xA0u, 0xA1u, 0xA2u, 0xA3u, 0xC0u, 0xC1u, 0xC2u, 0xC3u, 0xC4u,
     0xC5u, 0xD0u, 0xD1u, 0xD2u, 0xD3u, 0x50u, 0x51u, 0x52u, 0x53u, 0x54u,
     0x55u, 0x60u, 0x61u, 0x62u, 0x63u, 0x64u, 0x65u, 0x20u, 0x21u, 0x22u,
     0x23u, 0x24u},
    // Mode 3 (0x02): 11 5 4 4
    {0x10u, 0x11u, 0x12u, 0x13u, 0x14u, 0x30u, 0x31u, 0x32u, 0x33u, 0x34u,
     0x35u, 0x36u, 0x37u, 0x38u, 0x39u, 0x70u, 0x71u, 0x72u, 0x73u, 0x74u,
     0x75u, 0x76u, 0x77u, 0x78u, 0x79u, 0xB0u, 0xB1u, 0xB2u, 0xB3u, 0xB4u,
     0xB5u, 0xB6u, 0xB7u, 0xB8u, 0xB9u, 0x40u, 0x41u, 0x42u, 0x43u, 0x44u,
     0x3Au, 0x90u, 0x91u, 0x92u, 0x93u, 0x80u, 0x81u, 0x82u, 0x83u, 0x7Au,
     0xE0u, 0xA0u, 0xA1u, 0xA2u, 0xA3u, 0xC0u, 0xC1u, 0xC2u, 0xC3u, 0xBAu,
     0xE1u, 0xD0u, 0xD1u, 0xD2u, 0xD3u, 0x50u, 0x51u, 0x52u, 0x53u, 0x54u,
     0xE2u, 0x60u, 0x61u, 0x62u, 0x63u, 0x64u, 0xE3u, 0x20u, 0x21u, 0x22u,
     0x23u, 0x24u},
    // Mode 4 (0x06): 11 4 5 4
    {0x10u, 0x11u, 0x12u, 0x13u, 0x14u, 0x30u, 0x31u, 0x32u, 0x33u, 0x34u,
     0x35u, 0x36u, 0x37u, 0x38u, 0x39u, 0x70u, 0x71u, 0x72u, 0x73u, 0x74u,
     0x75u, 0x76u, 0x77u, 0x78u, 0x79u, 0xB0u, 0xB1u, 0xB2u, 0xB3u, 0xB4u,
     0xB5u, 0xB6u, 0xB7u, 0xB8u, 0xB9u, 0x40u, 0x41u, 0x42u, 0x43u, 0x3Au,
     0xA4u, 0x90u, 0x91u, 0x92u, 0x93u, 0x80u, 0x81u, 0x82u, 0x83u, 0x84u,
     0x7Au, 0xA0u, 0xA1u, 0xA2u, 0xA3u, 0xC0u, 0xC1u, 0xC2u, 0xC3u, 0xBAu,
     0xE1u, 0xD0u, 0xD1u, 0xD2u, 0xD3u, 0x50u, 0x51u, 0x52u, 0x53u, 0xE0u,
     0xE2u, 0x60u, 0x61u, 0x62u, 0x63u, 0x94u, 0xE3u, 0x20u, 0x21u, 0x22u,
     0x23u, 0x24u},
    // Mode 5 (0x0A): 11 4 4 5
    {0x10u, 0x11u, 0x12u, 0x13u, 0x14u, 0x30u, 0x31u, 0x32u, 0x33u, 0x34u,
     0x35u, 0x36u, 0x37u, 0x38u, 0x39u, 0x70u, 0x71u, 0x72u, 0x73u, 0x74u,
     0x75u, 0x76u, 0x77u, 0x78u, 0x79u, 0xB0u, 0xB1u, 0xB2u, 0xB3u, 0xB4u,
     0xB5u, 0xB6u, 0xB7u, 0xB8u, 0xB9u, 0x40u, 0x41u, 0x42u, 0x43u, 0x3Au,
     0xD4u, 0x90u, 0x91u, 0x92u, 0x93u, 0x80u, 0x81u, 0x82u, 0x83u, 0x7Au,
     0xE0u, 0xA0u, 0xA1u, 0xA2u, 0xA3u, 0xC0u, 0xC1u, 0xC2u, 0xC3u, 0xC4u,
     0xBAu, 0xD0u, 0xD1u, 0xD2u, 0xD3u, 0x50u, 0x51u, 0x52u, 0x53u, 0xE1u,
     0xE2u, 0x60u, 0x61u, 0x62u, 0x63u, 0xE4u, 0xE3u, 0x20u, 0x21u, 0x22u,
     0x23u, 0x24u},
    // Mode 6 (0x0E): 9 5 5 5
    {0x10u, 0x11u, 0x12u, 0x13u, 0x14u, 0x30u, 0x31u, 0x32u, 0x33u, 0x34u,
     0x35u, 0x36u, 0x37u, 0x38u, 0xD4u, 0x70u, 0x71u, 0x72u, 0x73u, 0x74u,
     0x75u, 0x76u, 0x77u, 0x78u, 0x94u, 0xB0u, 0xB1u, 0xB2u, 0xB3u, 0xB4u,
     0xB5u, 0xB6u, 0xB7u, 0xB8u, 0xE4u, 0x40u, 0x41u, 0x42u, 0x43u, 0x44u,
     0xA4u, 0x90u, 0x91u, 0x92u, 0x93u, 0x80u, 0x81u, 0x82u, 0x83u, 0x84u,
     0xE0u, 0xA0u, 0xA1u, 0xA2u, 0xA3u, 0xC0u, 0xC1u, 0xC2u, 0xC3u, 0xC4u,
     0xE1u, 0xD0u, 0xD1u, 0xD2u, 0xD3u, 0x50u, 0x51u, 0x52u, 0x53u, 0x54u,
     0xE2u, 0x60u, 0x61u, 0x62u, 0x63u, 0x64u, 0xE3u, 0x20u, 0x21u, 0x22u,
     0x23u, 0x24u},
    // Mode 7 (0x12): 8 6 5 5
    {0x10u, 0x11u, 0x12u, 0x13u, 0x14u, 0x30u, 0x31u, 0x32u, 0x33u, 0x34u,
     0x35u, 0x36u, 0x37u, 0xA4u, 0xD4u, 0x70u, 0x71u, 0x72u, 0x73u, 0x74u,
     0x75u, 0x76u, 0x77u, 0xE2u, 0x94u, 0xB0u, 0xB1u, 0xB2u, 0xB3u, 0xB4u,
     0xB5u, 0xB6u, 0xB7u, 0xE3u, 0xE4u, 0x40u, 0x41u, 0x42u, 0x43u, 0x44u,
     0x45u, 0x90u, 0x91u, 0x92u, 0x93u, 0x80u, 0x81u, 0x82u, 0x83u, 0x84u,
     0xE0u, 0xA0u, 0xA1u, 0xA2u, 0xA3u, 0xC0u, 0xC1u, 0xC2u, 0xC3u, 0xC4u,
     0xE1u, 0xD0u, 0xD1u, 0xD2u, 0xD3u, 0x50u, 0x51u, 0x52u, 0x53u, 0x54u,
     0x55u, 0x60u, 0x61u, 0x62u, 0x63u, 0x64u, 0x65u, 0x20u, 0x21u, 0x22u,
     0x23u, 0x24u},
    // Mode 8 (0x16): 8 5 6 5
    {0x10u, 0x11u, 0x12u, 0x13u, 0x14u, 0x30u, 0x31u, 0x32u, 0x33u, 0x34u,
     0x35u, 0x36u, 0x37u, 0xE0u, 0xD4u, 0x70u, 0x71u, 0x72u, 0x73u, 0x74u,
     0x75u, 0x76u, 0x77u, 0x95u, 0x94u, 0xB0u, 0xB1u, 0xB2u, 0xB3u, 0xB4u,
     0xB5u, 0xB6u, 0xB7u, 0xA5u, 0xE4u, 0x40u, 0x41u, 0x42u, 0x43u, 0x44u,
     0xA4u, 0x90u, 0x91u, 0x92u, 0x93u, 0x80u, 0x81u, 0x82u, 0x83u, 0x84u,
     0x85u, 0xA0u, 0xA1u, 0xA2u, 0xA3u, 0xC0u, 0xC1u, 0xC2u, 0xC3u, 0xC4u,
     0xE1u, 0xD0u, 0xD1u, 0xD2u, 0xD3u, 0x50u, 0x51u, 0x52u, 0x53u, 0x54u,
     0xE2u, 0x60u, 0x61u, 0x62u, 0x63u, 0x64u, 0xE3u, 0x20u, 0x21u, 0x22u,
     0x23u, 0x24u},
    // Mode 9 (0x1A): 8 5 5 6
    {0x10u, 0x11u, 0x12u, 0x13u, 0x14u, 0x30u, 0x31u, 0x32u, 0x33u, 0x34u,
     0x35u, 0x36u, 0x37u, 0xE1u, 0xD4u, 0x70u, 0x71u, 0x72u, 0x73u, 0x74u,
     0x75u, 0x76u, 0x77u, 0xD5u, 0x94u, 0xB0u, 0xB1u, 0xB2u, 0xB3u, 0xB4u,
     0xB5u, 0xB6u, 0xB7u, 0xE5u, 0xE4u, 0x40u, 0x41u, 0x42u, 0x43u, 0x44u,
     0xA4u, 0x90u, 0x91u, 0x92u, 0x93u, 0x80u, 0x81u, 0x82u, 0x83u, 0x84u,
     0xE0u, 0xA0u, 0xA1u, 0xA2u, 0xA3u, 0xC0u, 0xC1u, 0xC2u, 0xC3u, 0xC4u,
     0xC5u, 0xD0u, 0xD1u, 0xD2u, 0xD3u, 0x50u, 0x51u, 0x52u, 0x53u, 0x54u,
     0xE2u, 0x60u, 0x61u, 0x62u, 0x63u, 0x64u, 0xE3u, 0x20u, 0x21u, 0x22u,
     0x23u, 0x24u},
    // Mode 10 (0x1E): 6 6 6 6 (no delta)
    {0x10u, 0x11u, 0x12u, 0x13u, 0x14u, 0x30u, 0x31u, 0x32u, 0x33u, 0x34u,
     0x35u, 0xA4u, 0xE0u, 0xE1u, 0xD4u, 0x70u, 0x71u, 0x72u, 0x73u, 0x74u,
     0x75u, 0x95u, 0xD5u, 0xE2u, 0x94u, 0xB0u, 0xB1u, 0xB2u, 0xB3u, 0xB4u,
     0xB5u, 0xA5u, 0xE3u, 0xE5u, 0xE4u, 0x40u, 0x41u, 0x42u, 0x43u, 0x44u,
     0x45u, 0x90u, 0x91u, 0x92u, 0x93u, 0x80u, 0x81u, 0x82u, 0x83u, 0x84u,
     0x85u, 0xA0u, 0xA1u, 0xA2u, 0xA3u, 0xC0u, 0xC1u, 0xC2u, 0xC3u, 0xC4u,
     0xC5u, 0xD0u, 0xD1u, 0xD2u, 0xD3u, 0x50u, 0x51u, 0x52u, 0x53u, 0x54u,
     0x55u, 0x60u, 0x61u, 0x62u, 0x63u, 0x64u, 0x65u, 0x20u, 0x21u, 0x22u,
     0x23u, 0x24u},
    // Mode 11 (0x03): 10 10 (1 subset, no delta)
    {0x10u, 0x11u, 0x12u, 0x13u, 0x14u, 0x30u, 0x31u, 0x32u, 0x33u, 0x34u,
     0x35u, 0x36u, 0x37u, 0x38u, 0x39u, 0x70u, 0x71u, 0x72u, 0x73u, 0x74u,
     0x75u, 0x76u, 0x77u, 0x78u, 0x79u, 0xB0u, 0xB1u, 0xB2u, 0xB3u, 0xB4u,
     0xB5u, 0xB6u, 0xB7u, 0xB8u, 0xB9u, 0x40u, 0x41u, 0x42u, 0x43u, 0x44u,
     0x45u, 0x46u, 0x47u, 0x48u, 0x49u, 0x80u, 0x81u, 0x82u, 0x83u, 0x84u,
     0x85u, 0x86u, 0x87u, 0x88u, 0x89u, 0xC0u, 0xC1u, 0xC2u, 0xC3u, 0xC4u,
     0xC5u, 0xC6u, 0xC7u, 0xC8u, 0xC9u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
     0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
     0x00u, 0x00u},
    // Mode 12 (0x07): 11 9 (1 subset)
    {0x10u, 0x11u, 0x12u, 0x13u, 0x14u, 0x30u, 0x31u, 0x32u, 0x33u, 0x34u,
     0x35u, 0x36u, 0x37u, 0x38u, 0x39u, 0x70u, 0x71u, 0x72u, 0x73u, 0x74u,
     0x75u, 0x76u, 0x77u, 0x78u, 0x79u, 0xB0u, 0xB1u, 0xB2u, 0xB3u, 0xB4u,
     0xB5u, 0xB6u, 0xB7u, 0xB8u, 0xB9u, 0x40u, 0x41u, 0x42u, 0x43u, 0x44u,
     0x45u, 0x46u, 0x47u, 0x48u, 0x3Au, 0x80u, 0x81u, 0x82u, 0x83u, 0x84u,
     0x85u, 0x86u, 0x87u, 0x88u, 0x7Au, 0xC0u, 0xC1u, 0xC2u, 0xC3u, 0xC4u,
     0xC5u, 0xC6u, 0xC7u, 0xC8u, 0xBAu, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
     0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
     0x00u, 0x00u},
    // Mode 13 (0x0B): 12 8 (1 subset)
    {0x10u, 0x11u, 0x12u, 0x13u, 0x14u, 0x30u, 0x31u, 0x32u, 0x33u, 0x34u,
     0x35u, 0x36u, 0x37u, 0x38u, 0x39u, 0x70u, 0x71u, 0x72u, 0x73u, 0x74u,
     0x75u, 0x76u, 0x77u, 0x78u, 0x79u, 0xB0u, 0xB1u, 0xB2u, 0xB3u, 0xB4u,
     0xB5u, 0xB6u, 0xB7u, 0xB8u, 0xB9u, 0x40u, 0x41u, 0x42u, 0x43u, 0x44u,
     0x45u, 0x46u, 0x47u, 0x3Bu, 0x3Au, 0x80u, 0x81u, 0x82u, 0x83u, 0x84u,
     0x85u, 0x86u, 0x87u, 0x7Bu, 0x7Au, 0xC0u, 0xC1u, 0xC2u, 0xC3u, 0xC4u,
     0xC5u, 0xC6u, 0xC7u, 0xBBu, 0xBAu, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
     0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
     0x00u, 0x00u},
    // Mode 14 (0x0F): 16 4 (1 subset)
    {0x10u, 0x11u, 0x12u, 0x13u, 0x14u, 0x30u, 0x31u, 0x32u, 0x33u, 0x34u,
     0x35u, 0x36u, 0x37u, 0x38u, 0x39u, 0x70u, 0x71u, 0x72u, 0x73u, 0x74u,
     0x75u, 0x76u, 0x77u, 0x78u, 0x79u, 0xB0u, 0xB1u, 0xB2u, 0xB3u, 0xB4u,
     0xB5u, 0xB6u, 0xB7u, 0xB8u, 0xB9u, 0x40u, 0x41u, 0x42u, 0x43u, 0x3Fu,
     0x3Eu, 0x3Du, 0x3Cu, 0x3Bu, 0x3Au, 0x80u, 0x81u, 0x82u, 0x83u, 0x7Fu,
     0x7Eu, 0x7Du, 0x7Cu, 0x7Bu, 0x7Au, 0xC0u, 0xC1u, 0xC2u, 0xC3u, 0xBFu,
     0xBEu, 0xBDu, 0xBCu, 0xBBu, 0xBAu, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
     0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
     0x00u, 0x00u}};

struct Bc6hModeInfo
{
    uint8 numSubsets;
    bool bTransformed;
    uint8 indexPrec;
    uint8 baseBits;
    uint8 deltaBits[3];  // R, G, B delta precision
};

static const Bc6hModeInfo kBc6hModeInfo[14] = {
    {2, true, 3, 10, {5, 5, 5}},      // Mode 1
    {2, true, 3, 7, {6, 6, 6}},       // Mode 2
    {2, true, 3, 11, {5, 4, 4}},      // Mode 3
    {2, true, 3, 11, {4, 5, 4}},      // Mode 4
    {2, true, 3, 11, {4, 4, 5}},      // Mode 5
    {2, true, 3, 9, {5, 5, 5}},       // Mode 6
    {2, true, 3, 8, {6, 5, 5}},       // Mode 7
    {2, true, 3, 8, {5, 6, 5}},       // Mode 8
    {2, true, 3, 8, {5, 5, 6}},       // Mode 9
    {2, false, 3, 6, {6, 6, 6}},      // Mode 10
    {1, false, 4, 10, {10, 10, 10}},  // Mode 11
    {1, true, 4, 11, {9, 9, 9}},      // Mode 12
    {1, true, 4, 12, {8, 8, 8}},      // Mode 13
    {1, true, 4, 16, {4, 4, 4}}       // Mode 14
};

static const int8 kBc6hModeToInfo[32] = {
    0,  1,  2, 10, -1, -1, 3, 11, -1, -1, 4, 12, -1, -1, 5, 13,
    -1, -1, 6, -1, -1, -1, 7, -1, -1, -1, 8, -1, -1, -1, 9, -1};

static int Bc6hUnquantize(int comp, int bitsPerComp, bool bSigned)
{
    if (bSigned)
    {
        if (bitsPerComp >= 16)
        {
            return comp;
        }
        bool neg = (comp < 0);
        if (neg)
        {
            comp = -comp;
        }
        int unq = 0;
        if (comp == 0)
        {
            unq = 0;
        }
        else if (comp >= ((1 << (bitsPerComp - 1)) - 1))
        {
            unq = 0x7FFF;
        }
        else
        {
            unq = ((comp << 15) + 0x4000) >> (bitsPerComp - 1);
        }
        return neg ? -unq : unq;
    }

    if (bitsPerComp >= 15)
    {
        return comp;
    }
    if (comp <= 0)
    {
        return 0;
    }
    if (comp >= ((1 << bitsPerComp) - 1))
    {
        return 0xFFFF;
    }
    return ((comp << 16) + 0x8000) >> bitsPerComp;
}

static uint16 Bc6hFinishToHalf(int comp, bool bSigned)
{
    if (bSigned)
    {
        uint16 sign = 0u;
        if (comp < 0)
        {
            sign = 0x8000u;
            comp = -comp;
        }
        int mag = (comp * 31) >> 5;
        if (mag > 0x7BFF)
        {
            mag = 0x7BFF;
        }
        return (uint16)(sign | (uint16)mag);
    }

    if (comp < 0)
    {
        comp = 0;
    }
    int mag = (comp * 31) >> 6;
    if (mag > 0x7BFF)
    {
        mag = 0x7BFF;
    }
    return (uint16)mag;
}

static void FillBlockOpaqueBlack(uint8 outRgba[16][4])
{
    for (uint32 i = 0u; i < 16u; i++)
    {
        outRgba[i][0] = 0;
        outRgba[i][1] = 0;
        outRgba[i][2] = 0;
        outRgba[i][3] = 255;
    }
}

static void DecodeBc6hBlock(const uint8 block[16],
                            bool bSigned,
                            uint8 outRgba[16][4])
{
    BlockBitReader br = {};
    br.Init(block);

    uint32 modeCode = br.ReadBits(2u);
    if (modeCode != 0u && modeCode != 1u)
    {
        modeCode |= br.ReadBits(3u) << 2;
    }
    int modeIdx = (modeCode < 32u) ? (int)kBc6hModeToInfo[modeCode] : -1;
    if (modeIdx < 0)
    {
        FillBlockOpaqueBlack(outRgba);
        return;
    }

    const Bc6hModeInfo& info = kBc6hModeInfo[modeIdx];
    const uint8* desc = kBc6hDesc[modeIdx];

    int ep[2][2][3] = {};
    uint32 shape = 0u;
    uint32 headerBits = (info.numSubsets > 1u) ? 82u : 65u;
    while (br.pos < headerBits)
    {
        uint32 curBit = br.pos;
        if (br.ReadBits(1u) != 0u)
        {
            uint32 field = (uint32)(desc[curBit] >> 4);
            uint32 dstBit = (uint32)(desc[curBit] & 0xFu);
            if (field == 2u)
            {
                shape |= 1u << dstBit;
            }
            else if (field >= 3u && field <= 14u)
            {
                uint32 rel = field - 3u;
                uint32 ch = rel / 4u;
                uint32 epSlot = rel % 4u;
                ep[epSlot >> 1][epSlot & 1u][ch] |= 1 << dstBit;
            }
        }
    }

    if (info.numSubsets > 1u && shape >= 32u)
    {
        FillBlockOpaqueBlack(outRgba);
        return;
    }

    int basePrec = (int)info.baseBits;
    if (bSigned)
    {
        for (int c = 0; c < 3; c++)
        {
            ep[0][0][c] = SignExtend(ep[0][0][c], basePrec);
        }
    }
    if (bSigned || info.bTransformed)
    {
        for (int c = 0; c < 3; c++)
        {
            int dPrec = (int)info.deltaBits[c];
            ep[0][1][c] = SignExtend(ep[0][1][c], dPrec);
            if (info.numSubsets > 1u)
            {
                ep[1][0][c] = SignExtend(ep[1][0][c], dPrec);
                ep[1][1][c] = SignExtend(ep[1][1][c], dPrec);
            }
        }
    }
    if (info.bTransformed)
    {
        int wrapMask = (1 << basePrec) - 1;
        for (int c = 0; c < 3; c++)
        {
            ep[0][1][c] = (ep[0][1][c] + ep[0][0][c]) & wrapMask;
            if (info.numSubsets > 1u)
            {
                ep[1][0][c] = (ep[1][0][c] + ep[0][0][c]) & wrapMask;
                ep[1][1][c] = (ep[1][1][c] + ep[0][0][c]) & wrapMask;
            }
            if (bSigned)
            {
                ep[0][1][c] = SignExtend(ep[0][1][c], basePrec);
                if (info.numSubsets > 1u)
                {
                    ep[1][0][c] = SignExtend(ep[1][0][c], basePrec);
                    ep[1][1][c] = SignExtend(ep[1][1][c], basePrec);
                }
            }
        }
    }

    int unq[2][2][3] = {};
    for (uint32 s = 0u; s < info.numSubsets; s++)
    {
        for (int ab = 0; ab < 2; ab++)
        {
            for (int c = 0; c < 3; c++)
            {
                unq[s][ab][c] = Bc6hUnquantize(ep[s][ab][c], basePrec, bSigned);
            }
        }
    }

    const int* weights = (info.numSubsets > 1u) ? kBcWeights3 : kBcWeights4;
    for (uint32 i = 0u; i < 16u; i++)
    {
        uint32 bits = IsBcFixUpIndex(info.numSubsets, shape, i)
                          ? (uint32)(info.indexPrec - 1u)
                          : (uint32)info.indexPrec;
        uint32 idx = br.ReadBits(bits);
        uint32 subset = GetBcSubset(info.numSubsets, shape, i);
        int w = weights[idx];
        for (int c = 0; c < 3; c++)
        {
            int interp =
                (unq[subset][0][c] * (64 - w) + unq[subset][1][c] * w + 32) >>
                6;
            uint16 halfBits = Bc6hFinishToHalf(interp, bSigned);
            outRgba[i][c] = ToneMapFloatToSrgbByte(HalfToFloat(halfBits));
        }
        outRgba[i][3] = 255;
    }
}

////////////////////////////////////////////////////////////////////////////////
// BC7 block decoder (full Direct3D 11 spec: all 8 modes 0..7)
////////////////////////////////////////////////////////////////////////////////

struct Bc7ModeInfo
{
    uint8 numSubsets;
    uint8 partBits;
    uint8 rotBits;
    uint8 idxSelBits;
    uint8 colorBits;
    uint8 alphaBits;
    uint8 epPBits;
    uint8 sharedPBits;
    uint8 idxBits;
    uint8 idxBits2;
};

static const Bc7ModeInfo kBc7ModeInfo[8] = {
    {3, 4, 0, 0, 4, 0, 1, 0, 3, 0},  // Mode 0
    {2, 6, 0, 0, 6, 0, 0, 1, 3, 0},  // Mode 1
    {3, 6, 0, 0, 5, 0, 0, 0, 2, 0},  // Mode 2
    {2, 6, 0, 0, 7, 0, 1, 0, 2, 0},  // Mode 3
    {1, 0, 2, 1, 5, 6, 0, 0, 2, 3},  // Mode 4
    {1, 0, 2, 0, 7, 8, 0, 0, 2, 2},  // Mode 5
    {1, 0, 0, 0, 7, 7, 1, 0, 4, 0},  // Mode 6
    {2, 6, 0, 0, 5, 5, 1, 0, 2, 0}   // Mode 7
};

static uint8 Bc7Unquantize(uint32 val, uint32 bits)
{
    uint32 shifted = val << (8u - bits);
    return (uint8)(shifted | (shifted >> bits));
}

static uint8 Bc7Interpolate(uint8 c0, uint8 c1, uint32 idx, uint32 idxBits)
{
    int w = 0;
    if (idxBits == 2u)
    {
        w = kBcWeights2[idx & 3u];
    }
    else if (idxBits == 3u)
    {
        w = kBcWeights3[idx & 7u];
    }
    else
    {
        w = kBcWeights4[idx & 15u];
    }
    return (uint8)(((int)c0 * (64 - w) + (int)c1 * w + 32) >> 6);
}

static void DecodeBc7Block(const uint8 block[16], uint8 outRgba[16][4])
{
    if (block[0] == 0u)
    {
        memset(outRgba, 0, 64);
        return;
    }

    uint32 mode = 0u;
    while (mode < 8u && ((block[0] >> mode) & 1u) == 0u)
    {
        mode++;
    }
    if (mode >= 8u)
    {
        memset(outRgba, 0, 64);
        return;
    }

    BlockBitReader br = {};
    br.Init(block);
    br.ReadBits(mode + 1u);

    const Bc7ModeInfo& info = kBc7ModeInfo[mode];
    uint32 shape = br.ReadBits(info.partBits);
    uint32 rot = br.ReadBits(info.rotBits);
    uint32 idxSel = br.ReadBits(info.idxSelBits);

    uint32 numEps = (uint32)info.numSubsets * 2u;
    uint32 epRaw[6][4] = {};

    for (uint32 ch = 0u; ch < 3u; ch++)
    {
        for (uint32 e = 0u; e < numEps; e++)
        {
            epRaw[e][ch] = br.ReadBits(info.colorBits);
        }
    }
    if (info.alphaBits > 0u)
    {
        for (uint32 e = 0u; e < numEps; e++)
        {
            epRaw[e][3] = br.ReadBits(info.alphaBits);
        }
    }

    uint32 pBits[6] = {};
    if (info.epPBits != 0u)
    {
        for (uint32 e = 0u; e < numEps; e++)
        {
            pBits[e] = br.ReadBits(1u);
        }
    }
    else if (info.sharedPBits != 0u)
    {
        for (uint32 s = 0u; s < info.numSubsets; s++)
        {
            uint32 pb = br.ReadBits(1u);
            pBits[s * 2u] = pb;
            pBits[s * 2u + 1u] = pb;
        }
    }

    bool hasP = (info.epPBits != 0u || info.sharedPBits != 0u);
    uint32 cBits = (uint32)info.colorBits + (hasP ? 1u : 0u);
    uint32 aBits = (info.alphaBits > 0u)
                       ? ((uint32)info.alphaBits + (hasP ? 1u : 0u))
                       : 0u;

    uint8 ep[6][4] = {};
    for (uint32 e = 0u; e < numEps; e++)
    {
        for (uint32 ch = 0u; ch < 3u; ch++)
        {
            uint32 v = hasP ? ((epRaw[e][ch] << 1) | pBits[e]) : epRaw[e][ch];
            ep[e][ch] = Bc7Unquantize(v, cBits);
        }
        if (aBits > 0u)
        {
            uint32 v = hasP ? ((epRaw[e][3] << 1) | pBits[e]) : epRaw[e][3];
            ep[e][3] = Bc7Unquantize(v, aBits);
        }
        else
        {
            ep[e][3] = 255;
        }
    }

    uint8 idx1[16] = {};
    uint8 idx2[16] = {};
    for (uint32 i = 0u; i < 16u; i++)
    {
        uint32 bits = IsBcFixUpIndex(info.numSubsets, shape, i)
                          ? (uint32)(info.idxBits - 1u)
                          : (uint32)info.idxBits;
        idx1[i] = (uint8)br.ReadBits(bits);
    }
    if (info.idxBits2 > 0u)
    {
        for (uint32 i = 0u; i < 16u; i++)
        {
            uint32 bits = (i == 0u) ? (uint32)(info.idxBits2 - 1u)
                                    : (uint32)info.idxBits2;
            idx2[i] = (uint8)br.ReadBits(bits);
        }
    }

    for (uint32 i = 0u; i < 16u; i++)
    {
        uint32 subset = GetBcSubset(info.numSubsets, shape, i);
        const uint8* e0 = ep[subset * 2u];
        const uint8* e1 = ep[subset * 2u + 1u];

        uint32 cIdx = idx1[i];
        uint32 aIdx = idx1[i];
        uint32 cPrec = info.idxBits;
        uint32 aPrec = info.idxBits;
        if (info.idxBits2 > 0u)
        {
            if (idxSel == 0u)
            {
                aIdx = idx2[i];
                aPrec = info.idxBits2;
            }
            else
            {
                cIdx = idx2[i];
                cPrec = info.idxBits2;
                aIdx = idx1[i];
                aPrec = info.idxBits;
            }
        }

        uint8 r = Bc7Interpolate(e0[0], e1[0], cIdx, cPrec);
        uint8 g = Bc7Interpolate(e0[1], e1[1], cIdx, cPrec);
        uint8 b = Bc7Interpolate(e0[2], e1[2], cIdx, cPrec);
        uint8 a = Bc7Interpolate(e0[3], e1[3], aIdx, aPrec);

        if (rot == 1u)
        {
            uint8 tmp = a;
            a = r;
            r = tmp;
        }
        else if (rot == 2u)
        {
            uint8 tmp = a;
            a = g;
            g = tmp;
        }
        else if (rot == 3u)
        {
            uint8 tmp = a;
            a = b;
            b = tmp;
        }

        outRgba[i][0] = r;
        outRgba[i][1] = g;
        outRgba[i][2] = b;
        outRgba[i][3] = a;
    }
}

////////////////////////////////////////////////////////////////////////////////
// Block surface decoder & alpha compositing
////////////////////////////////////////////////////////////////////////////////

static void DecodeSingleBlock(const uint8* pBlock,
                              EDdsFormat format,
                              uint8 outRgba[16][4])
{
    switch (format)
    {
        case DDS_FMT_BC1:
            DecodeBc1ColorBlock(pBlock, true, outRgba);
            break;
        case DDS_FMT_BC2:
            DecodeBc2Block(pBlock, outRgba);
            break;
        case DDS_FMT_BC3:
            DecodeBc3Block(pBlock, outRgba);
            break;
        case DDS_FMT_BC4U:
            DecodeBc4UBlock(pBlock, outRgba);
            break;
        case DDS_FMT_BC4S:
            DecodeBc4SBlock(pBlock, outRgba);
            break;
        case DDS_FMT_BC5U:
            DecodeBc5UBlock(pBlock, outRgba);
            break;
        case DDS_FMT_BC5S:
            DecodeBc5SBlock(pBlock, outRgba);
            break;
        case DDS_FMT_BC6H_UF16:
            DecodeBc6hBlock(pBlock, false, outRgba);
            break;
        case DDS_FMT_BC6H_SF16:
            DecodeBc6hBlock(pBlock, true, outRgba);
            break;
        case DDS_FMT_BC7:
            DecodeBc7Block(pBlock, outRgba);
            break;
        default:
            FillBlockOpaqueBlack(outRgba);
            break;
    }
}

static bool DecodeBlockSurface(const uint8* pSrc,
                               size_t srcSize,
                               const DdsHeaderInfo& info,
                               uint8* pDst)
{
    uint32 blocksX = (info.width + 3u) / 4u;
    uint32 blocksY = (info.height + 3u) / 4u;
    size_t blockBytes = (size_t)info.blockBytes;
    size_t totalBlocks = (size_t)blocksX * (size_t)blocksY;
    if (blockBytes == 0 || srcSize < totalBlocks * blockBytes)
    {
        return false;
    }

    size_t dstStride = (size_t)info.width * 4;
    uint8 blockRgba[16][4] = {};

    for (uint32 by = 0u; by < blocksY; by++)
    {
        uint32 baseY = by * 4u;
        for (uint32 bx = 0u; bx < blocksX; bx++)
        {
            size_t blockOffset =
                ((size_t)by * (size_t)blocksX + (size_t)bx) * blockBytes;
            DecodeSingleBlock(pSrc + blockOffset, info.format, blockRgba);

            uint32 baseX = bx * 4u;
            for (uint32 py = 0u; py < 4u; py++)
            {
                uint32 y = baseY + py;
                if (y >= info.height)
                {
                    break;
                }
                uint8* pRow = pDst + (size_t)y * dstStride;
                for (uint32 px = 0u; px < 4u; px++)
                {
                    uint32 x = baseX + px;
                    if (x >= info.width)
                    {
                        break;
                    }
                    const uint8* pxRgba = blockRgba[py * 4u + px];
                    uint8* pOut = pRow + (size_t)x * 4;
                    pOut[0] = pxRgba[2];
                    pOut[1] = pxRgba[1];
                    pOut[2] = pxRgba[0];
                    pOut[3] = info.bHasAlpha ? pxRgba[3] : 255;
                }
            }
        }
    }
    return true;
}

static uint32 BlendPremultipliedPixel(uint32 pixel, COLORREF backgroundColor)
{
    uint32 a = (pixel >> 24) & 0xFFu;
    if (a == 255u)
    {
        return pixel;
    }
    uint32 bgR = GetRValue(backgroundColor);
    uint32 bgG = GetGValue(backgroundColor);
    uint32 bgB = GetBValue(backgroundColor);
    uint32 invA = 255u - a;

    uint32 r = ((pixel >> 16) & 0xFFu) + ((bgR * invA + 127u) / 255u);
    uint32 g = ((pixel >> 8) & 0xFFu) + ((bgG * invA + 127u) / 255u);
    uint32 b = (pixel & 0xFFu) + ((bgB * invA + 127u) / 255u);

    return 0xFF000000u | ((uint32)ClampByte((int)r) << 16) |
           ((uint32)ClampByte((int)g) << 8) | (uint32)ClampByte((int)b);
}

static uint8* FinalizeDdsAlpha(const DdsHeaderInfo& info,
                               COLORREF backgroundColor,
                               uint8* pDst)
{
    if (!info.bHasAlpha)
    {
        return NULL;
    }

    size_t numPixels = (size_t)info.width * (size_t)info.height;
    bool bHasTransparency = false;
    for (size_t i = 0; i < numPixels; i++)
    {
        if (pDst[i * 4u + 3u] < 255u)
        {
            bHasTransparency = true;
            break;
        }
    }

    uint8* pStraightBGRA = NULL;
    if (bHasTransparency && numPixels <= SIZE_MAX / 4u)
    {
        pStraightBGRA = new (std::nothrow) uint8[numPixels * 4u];
        if (pStraightBGRA != NULL)
        {
            if (info.bPremultiplied)
            {
                for (size_t i = 0; i < numPixels; i++)
                {
                    const uint8* s = pDst + i * 4u;
                    uint8* d = pStraightBGRA + i * 4u;
                    uint32 a = s[3];
                    if (a == 0u)
                    {
                        d[0] = d[1] = d[2] = d[3] = 0u;
                    }
                    else if (a == 255u)
                    {
                        d[0] = s[0];
                        d[1] = s[1];
                        d[2] = s[2];
                        d[3] = 255u;
                    }
                    else
                    {
                        d[0] = ClampByte((int)((s[0] * 255u + (a >> 1)) / a));
                        d[1] = ClampByte((int)((s[1] * 255u + (a >> 1)) / a));
                        d[2] = ClampByte((int)((s[2] * 255u + (a >> 1)) / a));
                        d[3] = (uint8)a;
                    }
                }
            }
            else
            {
                memcpy(pStraightBGRA, pDst, numPixels * 4u);
            }
        }
    }

    for (size_t i = 0; i < numPixels; i++)
    {
        uint32 pixel = 0u;
        memcpy(&pixel, pDst + i * 4, sizeof(pixel));
        if (info.bPremultiplied)
        {
            pixel = BlendPremultipliedPixel(pixel, backgroundColor);
        }
        else
        {
            pixel = Helpers::AlphaBlendBackground(pixel, backgroundColor);
        }
        memcpy(pDst + i * 4, &pixel, sizeof(pixel));
    }
    return pStraightBGRA;
}

////////////////////////////////////////////////////////////////////////////////
// Public API
////////////////////////////////////////////////////////////////////////////////

CJPEGImage* CReaderDDS::ReadDdsImage(LPCWSTR strFileName,
                                     int nFrameIndex,
                                     COLORREF backgroundColor,
                                     bool& bOutOfMemory)
{
    bOutOfMemory = false;

    FILE* pFile = _wfopen(strFileName, L"rb");
    if (pFile == NULL)
    {
        return NULL;
    }

    if (_fseeki64(pFile, 0, SEEK_END) != 0)
    {
        fclose(pFile);
        return NULL;
    }
    long long fileSize64 = _ftelli64(pFile);
    if (fileSize64 < (long long)kDdsHeaderTotalBytes ||
        _fseeki64(pFile, 0, SEEK_SET) != 0)
    {
        fclose(pFile);
        return NULL;
    }

    DdsHeaderInfo info = {};
    if (!ParseDdsHeaders(pFile, (uint64_t)fileSize64, info, bOutOfMemory))
    {
        fclose(pFile);
        return NULL;
    }

    int clampedFrame = nFrameIndex;
    if (clampedFrame < 0)
    {
        clampedFrame = 0;
    }
    if (clampedFrame >= (int)info.frameCount)
    {
        clampedFrame = (int)info.frameCount - 1;
    }

    uint64_t sliceOffset =
        info.dataOffset + (uint64_t)clampedFrame * info.frameStride;
    if (sliceOffset > (uint64_t)fileSize64 ||
        info.mip0Bytes > (uint64_t)fileSize64 - sliceOffset)
    {
        fclose(pFile);
        return NULL;
    }

    if (_fseeki64(pFile, (long long)sliceOffset, SEEK_SET) != 0)
    {
        fclose(pFile);
        return NULL;
    }

    size_t surfaceBytes = (size_t)info.mip0Bytes;
    uint8* pSurface = new (std::nothrow) uint8[surfaceBytes];
    if (pSurface == NULL)
    {
        bOutOfMemory = true;
        fclose(pFile);
        return NULL;
    }

    bool bReadOk = (fread(pSurface, 1, surfaceBytes, pFile) == surfaceBytes);
    fclose(pFile);
    if (!bReadOk)
    {
        delete[] pSurface;
        return NULL;
    }

    uint64_t outBytes64 = (uint64_t)info.width * (uint64_t)info.height * 4ULL;
    if (outBytes64 == 0ULL || outBytes64 > (uint64_t)SIZE_MAX)
    {
        delete[] pSurface;
        bOutOfMemory = true;
        return NULL;
    }

    uint8* pOutPixels = new (std::nothrow) uint8[(size_t)outBytes64];
    if (pOutPixels == NULL)
    {
        delete[] pSurface;
        bOutOfMemory = true;
        return NULL;
    }

    bool bDecoded =
        (info.blockBytes > 0u)
            ? DecodeBlockSurface(pSurface, surfaceBytes, info, pOutPixels)
            : DecodeUncompressedSurface(pSurface, surfaceBytes, info,
                                        pOutPixels);
    delete[] pSurface;

    if (!bDecoded)
    {
        delete[] pOutPixels;
        return NULL;
    }

    uint8* pStraightBGRA = FinalizeDdsAlpha(info, backgroundColor, pOutPixels);

    CJPEGImage* pImg =
        new CJPEGImage((int)info.width, (int)info.height, pOutPixels, NULL, 4,
                       0, IF_DDS, false, clampedFrame, (int)info.frameCount, 0);
    pImg->SetOrigStraightBGRA(pStraightBGRA);
    return pImg;
}
