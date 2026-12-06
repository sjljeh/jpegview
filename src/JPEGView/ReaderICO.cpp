#include "stdafx.h"
#include "ReaderICO.h"
#include "JPEGImage.h"
#include "Helpers.h"
#include "MaxImageDef.h"
#include "ICCProfileTransform.h"
#include "SettingsProvider.h"
#include "png.h"

#include <algorithm>
#include <limits.h>
#include <memory>
#include <new>
#include <stdint.h>
#include <string.h>
#include <vector>

#ifdef _WIN64
static const unsigned int MAX_ICO_FILE_SIZE = 1024u * 1024u * 100u;
#else
static const unsigned int MAX_ICO_FILE_SIZE = 1024u * 1024u * 50u;
#endif

static const uint8 kPngSignature[8] = {0x89, 0x50, 0x4E, 0x47,
                                       0x0D, 0x0A, 0x1A, 0x0A};

static const uint16 kIconTypeIco = 1u;
static const uint16 kIconTypeCur = 2u;

static uint16 ReadLE16(const uint8* p)
{
    uint16 val = 0;
    memcpy(&val, p, sizeof(val));
    return val;
}

static uint32 ReadLE32(const uint8* p)
{
    uint32 val = 0;
    memcpy(&val, p, sizeof(val));
    return val;
}

static int32 ReadLE32Signed(const uint8* p)
{
    int32 val = 0;
    memcpy(&val, p, sizeof(val));
    return val;
}

static uint32 ReadBE32(const uint8* p)
{
    return ((uint32)p[0] << 24) | ((uint32)p[1] << 16) | ((uint32)p[2] << 8) |
           (uint32)p[3];
}

struct IcoFrameEntry
{
    uint32 originalIndex;
    uint32 dataOffset;
    uint32 dataSize;
    uint32 width;
    uint32 height;
    uint32 bpp;
    uint8 dirHeight;
    bool isPng;
};

struct IcoDibInfo
{
    uint32 width;
    uint32 height;
    uint16 bitCount;
    bool topDown;
    size_t paletteOffset;
    uint32 paletteCount;
    size_t xorOffset;
    size_t xorStride;
    size_t andOffset;
    size_t andStride;
    bool hasAndMask;
};

struct IcoPngBufferView
{
    const uint8* data;
    size_t size;
    size_t offset;
};

struct IcoPngDecodeState
{
    png_structp pngPtr;
    png_infop infoPtr;
    IcoPngBufferView view;
    uint8* pPixels;
    png_bytepp pRowPtrs;
    png_uint_32 width;
    png_uint_32 height;
    bool outOfMemory;
};

static bool IsSupportedDibBitCount(uint16 bitCount)
{
    return bitCount == 1u || bitCount == 4u || bitCount == 8u ||
           bitCount == 16u || bitCount == 24u || bitCount == 32u;
}

static bool ParseDibHeader(const uint8* pPayload,
                           size_t nPayloadSize,
                           uint8 dirHeight,
                           IcoDibInfo& info)
{
    memset(&info, 0, sizeof(info));
    if (pPayload == NULL || nPayloadSize < 40u)
    {
        return false;
    }

    uint32 biSize = ReadLE32(pPayload + 0);
    if (biSize < 40u || (size_t)biSize > nPayloadSize)
    {
        return false;
    }

    int32 biWidth = ReadLE32Signed(pPayload + 4);
    int32 biHeight = ReadLE32Signed(pPayload + 8);
    uint16 biBitCount = ReadLE16(pPayload + 14);
    uint32 biCompression = ReadLE32(pPayload + 16);
    uint32 biClrUsed = ReadLE32(pPayload + 32);

    if (biCompression != (uint32)BI_RGB || !IsSupportedDibBitCount(biBitCount))
    {
        return false;
    }
    if (biWidth <= 0 || biHeight == 0 || biHeight == INT_MIN)
    {
        return false;
    }

    bool topDown = (biHeight < 0);
    uint32 absBiH = (uint32)(topDown ? -biHeight : biHeight);
    uint32 width = (uint32)biWidth;

    uint32 height = 0u;
    bool expectAndMask = true;
    if (dirHeight != 0u && absBiH == (uint32)dirHeight)
    {
        // Rare non-standard DIB where biHeight was not doubled for AND mask.
        height = absBiH;
        expectAndMask = false;
    }
    else if (absBiH >= 2u && (absBiH & 1u) == 0u)
    {
        height = absBiH / 2u;
        expectAndMask = true;
    }
    else
    {
        return false;
    }

    if (width == 0u || height == 0u || width > MAX_IMAGE_DIMENSION ||
        height > MAX_IMAGE_DIMENSION)
    {
        return false;
    }
    if ((uint64_t)width * (uint64_t)height > (uint64_t)MAX_IMAGE_PIXELS)
    {
        return false;
    }

    size_t xorBitsPerRow = (size_t)width * (size_t)biBitCount;
    size_t xorStride = ((xorBitsPerRow + 31u) / 32u) * 4u;
    if (xorStride == 0u || (size_t)height > SIZE_MAX / xorStride)
    {
        return false;
    }
    size_t xorBytes = xorStride * (size_t)height;

    size_t paletteOffset = (size_t)biSize;
    uint32 paletteCount = 0u;
    if (biBitCount <= 8u)
    {
        uint32 maxColors = 1u << biBitCount;
        paletteCount = (biClrUsed == 0u) ? maxColors : biClrUsed;
        if (paletteCount > 256u)
        {
            return false;
        }
    }
    else if (biClrUsed > 0u)
    {
        if (biClrUsed <= 256u &&
            (size_t)biClrUsed * 4u <= nPayloadSize - paletteOffset &&
            xorBytes <= nPayloadSize - paletteOffset - (size_t)biClrUsed * 4u)
        {
            paletteCount = biClrUsed;
        }
    }

    size_t paletteBytes = (size_t)paletteCount * 4u;
    if (paletteBytes > nPayloadSize - paletteOffset)
    {
        return false;
    }

    size_t xorOffset = paletteOffset + paletteBytes;
    if (xorBytes > nPayloadSize - xorOffset)
    {
        return false;
    }

    size_t andOffset = xorOffset + xorBytes;
    size_t andStride = (((size_t)width + 31u) / 32u) * 4u;
    bool hasAndMask = false;
    if (expectAndMask && andStride > 0u &&
        (size_t)height <= SIZE_MAX / andStride)
    {
        size_t andBytes = andStride * (size_t)height;
        if (andOffset <= nPayloadSize && andBytes <= nPayloadSize - andOffset)
        {
            hasAndMask = true;
        }
    }

    info.width = width;
    info.height = height;
    info.bitCount = biBitCount;
    info.topDown = topDown;
    info.paletteOffset = paletteOffset;
    info.paletteCount = paletteCount;
    info.xorOffset = xorOffset;
    info.xorStride = xorStride;
    info.andOffset = andOffset;
    info.andStride = andStride;
    info.hasAndMask = hasAndMask;
    return true;
}

static bool PeekPngInfo(const uint8* pPayload,
                        size_t nPayloadSize,
                        uint32& outWidth,
                        uint32& outHeight,
                        uint32& outBpp)
{
    // Minimum PNG with signature (8) + IHDR length (4) + "IHDR" (4) +
    // IHDR data (13) + CRC (4) = 33 bytes.
    if (pPayload == NULL || nPayloadSize < 33u)
    {
        return false;
    }
    if (memcmp(pPayload, kPngSignature, sizeof(kPngSignature)) != 0)
    {
        return false;
    }
    uint32 ihdrLen = ReadBE32(pPayload + 8);
    if (ihdrLen < 13u || memcmp(pPayload + 12, "IHDR", 4u) != 0)
    {
        return false;
    }
    uint32 width = ReadBE32(pPayload + 16);
    uint32 height = ReadBE32(pPayload + 20);
    if (width == 0u || height == 0u || width > MAX_IMAGE_DIMENSION ||
        height > MAX_IMAGE_DIMENSION)
    {
        return false;
    }
    if ((uint64_t)width * (uint64_t)height > (uint64_t)MAX_IMAGE_PIXELS)
    {
        return false;
    }

    uint8 bitDepth = pPayload[24];
    uint8 colorType = pPayload[25];
    uint32 bpp = 32u;
    switch (colorType)
    {
        case 0u:  // Grayscale
        case 3u:  // Indexed
            bpp = (uint32)bitDepth;
            break;
        case 2u:  // RGB
            bpp = (uint32)bitDepth * 3u;
            break;
        case 4u:  // Grayscale + Alpha
            bpp = (uint32)bitDepth * 2u;
            break;
        case 6u:  // RGBA
            bpp = (uint32)bitDepth * 4u;
            break;
        default:
            bpp = 32u;
            break;
    }
    if (bpp == 0u)
    {
        bpp = 32u;
    }

    outWidth = width;
    outHeight = height;
    outBpp = bpp;
    return true;
}

static bool CompareIcoEntriesBestFirst(const IcoFrameEntry& a,
                                       const IcoFrameEntry& b)
{
    uint64_t areaA = (uint64_t)a.width * (uint64_t)a.height;
    uint64_t areaB = (uint64_t)b.width * (uint64_t)b.height;
    if (areaA != areaB)
    {
        return areaA > areaB;
    }
    uint32 maxDimA = (a.width > a.height) ? a.width : a.height;
    uint32 maxDimB = (b.width > b.height) ? b.width : b.height;
    if (maxDimA != maxDimB)
    {
        return maxDimA > maxDimB;
    }
    if (a.bpp != b.bpp)
    {
        return a.bpp > b.bpp;
    }
    if (a.isPng != b.isPng)
    {
        return a.isPng;
    }
    return a.originalIndex < b.originalIndex;
}

static bool ParseIcoDirectory(const uint8* pFileData,
                              size_t nFileSize,
                              uint16& outIdType,
                              std::vector<IcoFrameEntry>& outEntries)
{
    outEntries.clear();
    outIdType = 0u;
    if (pFileData == NULL || nFileSize < 6u)
    {
        return false;
    }

    uint16 idReserved = ReadLE16(pFileData + 0);
    uint16 idType = ReadLE16(pFileData + 2);
    uint16 idCount = ReadLE16(pFileData + 4);
    if (idReserved != 0u ||
        (idType != kIconTypeIco && idType != kIconTypeCur) || idCount == 0u)
    {
        return false;
    }

    size_t dirTableBytes = (size_t)idCount * 16u;
    if (dirTableBytes > nFileSize - 6u)
    {
        return false;
    }

    outIdType = idType;
    outEntries.reserve((size_t)idCount);

    for (uint32 i = 0u; i < (uint32)idCount; i++)
    {
        const uint8* pDir = pFileData + 6u + (size_t)i * 16u;
        uint8 bHeight = pDir[1];
        uint32 dwBytesInRes = ReadLE32(pDir + 8);
        uint32 dwImageOffset = ReadLE32(pDir + 12);

        if (dwBytesInRes == 0u || (size_t)dwImageOffset >= nFileSize ||
            (size_t)dwBytesInRes > nFileSize - (size_t)dwImageOffset)
        {
            continue;
        }

        const uint8* pPayload = pFileData + (size_t)dwImageOffset;
        size_t nPayloadSize = (size_t)dwBytesInRes;

        IcoFrameEntry entry = {};
        entry.originalIndex = i;
        entry.dataOffset = dwImageOffset;
        entry.dataSize = dwBytesInRes;
        entry.dirHeight = bHeight;

        if (nPayloadSize >= sizeof(kPngSignature) &&
            memcmp(pPayload, kPngSignature, sizeof(kPngSignature)) == 0)
        {
            uint32 pngW = 0u;
            uint32 pngH = 0u;
            uint32 pngBpp = 0u;
            if (!PeekPngInfo(pPayload, nPayloadSize, pngW, pngH, pngBpp))
            {
                continue;
            }
            entry.width = pngW;
            entry.height = pngH;
            entry.bpp = pngBpp;
            entry.isPng = true;
            outEntries.push_back(entry);
        }
        else
        {
            IcoDibInfo dibInfo = {};
            if (!ParseDibHeader(pPayload, nPayloadSize, bHeight, dibInfo))
            {
                continue;
            }
            entry.width = dibInfo.width;
            entry.height = dibInfo.height;
            entry.bpp = (uint32)dibInfo.bitCount;
            entry.isPng = false;
            outEntries.push_back(entry);
        }
    }

    if (outEntries.empty())
    {
        return false;
    }

    std::sort(outEntries.begin(), outEntries.end(), CompareIcoEntriesBestFirst);
    return true;
}

static void BlendBgraWithBackground(uint8* pPixels,
                                    uint32 width,
                                    uint32 height,
                                    COLORREF backgroundColor)
{
    size_t totalPixels = (size_t)width * (size_t)height;
    for (size_t i = 0u; i < totalPixels; i++)
    {
        uint8* px = pPixels + i * 4u;
        uint32 pixel = 0u;
        memcpy(&pixel, px, sizeof(pixel));
        pixel =
            Helpers::AlphaBlendBackground(pixel, backgroundColor) | 0xFF000000u;
        memcpy(px, &pixel, sizeof(pixel));
    }
}

static void PNGCBAPI IcoPngReadCallback(png_structp pngPtr,
                                        png_bytep outBuffer,
                                        size_t sizeBytes)
{
    IcoPngBufferView* pView = (IcoPngBufferView*)png_get_io_ptr(pngPtr);
    if (pView == NULL || pView->data == NULL)
    {
        png_error(pngPtr, "ICO PNG read context is NULL");
    }
    else if (sizeBytes > pView->size || pView->offset > pView->size - sizeBytes)
    {
        png_error(pngPtr, "ICO PNG read out of bounds");
    }
    else
    {
        memcpy(outBuffer, pView->data + pView->offset, sizeBytes);
        pView->offset += sizeBytes;
    }
}

static void PNGCBAPI IcoPngWarningCallback(png_structp /*pngPtr*/,
                                           png_const_charp /*msg*/)
{
}

static bool DecodePngWithSetjmp(IcoPngDecodeState* pState)
{
    // All locals here are POD types; state lives in caller's frame so longjmp
    // never clobbers heap pointers that need cleanup.
#pragma warning(push)
#pragma warning(disable : 4611)
    if (setjmp(png_jmpbuf(pState->pngPtr)))
#pragma warning(pop)
    {
        return false;
    }

    png_set_read_fn(pState->pngPtr, &pState->view, IcoPngReadCallback);
    png_read_info(pState->pngPtr, pState->infoPtr);

    png_set_expand(pState->pngPtr);
    png_set_strip_16(pState->pngPtr);
    png_set_gray_to_rgb(pState->pngPtr);
    png_set_add_alpha(pState->pngPtr, 0xFF, PNG_FILLER_AFTER);
    png_set_bgr(pState->pngPtr);
    (void)png_set_interlace_handling(pState->pngPtr);
    png_read_update_info(pState->pngPtr, pState->infoPtr);

    png_uint_32 width = png_get_image_width(pState->pngPtr, pState->infoPtr);
    png_uint_32 height = png_get_image_height(pState->pngPtr, pState->infoPtr);
    if (width == 0u || height == 0u || width > MAX_IMAGE_DIMENSION ||
        height > MAX_IMAGE_DIMENSION)
    {
        return false;
    }
    if ((uint64_t)width * (uint64_t)height > (uint64_t)MAX_IMAGE_PIXELS)
    {
        pState->outOfMemory = true;
        return false;
    }

    unsigned int channels = png_get_channels(pState->pngPtr, pState->infoPtr);
    if (channels != 4u)
    {
        return false;
    }

    size_t rowBytes = png_get_rowbytes(pState->pngPtr, pState->infoPtr);
    if (rowBytes != (size_t)width * 4u || (size_t)height > SIZE_MAX / rowBytes)
    {
        pState->outOfMemory = true;
        return false;
    }

    size_t totalBytes = (size_t)height * rowBytes;
    pState->pPixels = new (std::nothrow) uint8[totalBytes];
    pState->pRowPtrs = new (std::nothrow) png_bytep[(size_t)height];
    if (pState->pPixels == NULL || pState->pRowPtrs == NULL)
    {
        pState->outOfMemory = true;
        return false;
    }

    for (png_uint_32 y = 0u; y < height; y++)
    {
        pState->pRowPtrs[y] = pState->pPixels + (size_t)y * rowBytes;
    }

    png_read_image(pState->pngPtr, pState->pRowPtrs);

    pState->width = width;
    pState->height = height;
    return true;
}

static uint8* DecodePngEntry(const uint8* pPayload,
                             size_t nPayloadSize,
                             COLORREF backgroundColor,
                             int& outWidth,
                             int& outHeight,
                             bool& bOutOfMemory)
{
    IcoPngDecodeState state = {};
    state.view.data = pPayload;
    state.view.size = nPayloadSize;
    state.view.offset = 0u;

    state.pngPtr = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL,
                                          IcoPngWarningCallback);
    if (state.pngPtr == NULL)
    {
        bOutOfMemory = true;
        return NULL;
    }
    state.infoPtr = png_create_info_struct(state.pngPtr);
    if (state.infoPtr == NULL)
    {
        png_destroy_read_struct(&state.pngPtr, NULL, NULL);
        bOutOfMemory = true;
        return NULL;
    }

    bool ok = DecodePngWithSetjmp(&state);

    void* pTransform = NULL;
    if (ok && CSettingsProvider::This().UseEmbeddedColorProfiles())
    {
        png_charp iccName = NULL;
        int iccCompression = 0;
        png_bytep iccProfile = NULL;
        png_uint_32 iccProfLen = 0u;
        if (png_get_iCCP(state.pngPtr, state.infoPtr, &iccName, &iccCompression,
                         &iccProfile, &iccProfLen) == PNG_INFO_iCCP)
        {
            if (iccProfile != NULL && iccProfLen > 0u)
            {
                pTransform = ICCProfileTransform::CreateTransform(
                    iccProfile, (unsigned int)iccProfLen,
                    ICCProfileTransform::FORMAT_BGRA);
            }
        }
    }

    delete[] state.pRowPtrs;
    state.pRowPtrs = NULL;
    png_destroy_read_struct(&state.pngPtr, &state.infoPtr, NULL);

    if (!ok)
    {
        ICCProfileTransform::DeleteTransform(pTransform);
        delete[] state.pPixels;
        bOutOfMemory = state.outOfMemory;
        return NULL;
    }

    if (pTransform != NULL)
    {
        ICCProfileTransform::DoTransform(pTransform, state.pPixels,
                                         state.pPixels, state.width,
                                         state.height);
        ICCProfileTransform::DeleteTransform(pTransform);
    }

    BlendBgraWithBackground(state.pPixels, state.width, state.height,
                            backgroundColor);

    outWidth = (int)state.width;
    outHeight = (int)state.height;
    return state.pPixels;
}

static void DecodeDibXorRow(const uint8* pSrcRow,
                            uint8* pDstRow,
                            uint32 width,
                            uint16 bitCount,
                            const uint8 palette[256 * 4],
                            bool& bHasNonZeroAlpha)
{
    switch (bitCount)
    {
        case 1u:
            for (uint32 x = 0u; x < width; x++)
            {
                uint32 idx =
                    (uint32)((pSrcRow[x >> 3] >> (7u - (x & 7u))) & 1u);
                const uint8* c = palette + (size_t)idx * 4u;
                uint8* px = pDstRow + (size_t)x * 4u;
                px[0] = c[0];
                px[1] = c[1];
                px[2] = c[2];
                px[3] = 0xFF;
            }
            break;
        case 4u:
            for (uint32 x = 0u; x < width; x++)
            {
                uint8 byteVal = pSrcRow[x >> 1];
                uint32 idx = ((x & 1u) == 0u) ? (uint32)((byteVal >> 4) & 0x0Fu)
                                              : (uint32)(byteVal & 0x0Fu);
                const uint8* c = palette + (size_t)idx * 4u;
                uint8* px = pDstRow + (size_t)x * 4u;
                px[0] = c[0];
                px[1] = c[1];
                px[2] = c[2];
                px[3] = 0xFF;
            }
            break;
        case 8u:
            for (uint32 x = 0u; x < width; x++)
            {
                uint32 idx = (uint32)pSrcRow[x];
                const uint8* c = palette + (size_t)idx * 4u;
                uint8* px = pDstRow + (size_t)x * 4u;
                px[0] = c[0];
                px[1] = c[1];
                px[2] = c[2];
                px[3] = 0xFF;
            }
            break;
        case 16u:
            for (uint32 x = 0u; x < width; x++)
            {
                uint16 val = ReadLE16(pSrcRow + (size_t)x * 2u);
                uint8 b5 = (uint8)(val & 0x1Fu);
                uint8 g5 = (uint8)((val >> 5) & 0x1Fu);
                uint8 r5 = (uint8)((val >> 10) & 0x1Fu);
                uint8* px = pDstRow + (size_t)x * 4u;
                px[0] = (uint8)((b5 << 3) | (b5 >> 2));
                px[1] = (uint8)((g5 << 3) | (g5 >> 2));
                px[2] = (uint8)((r5 << 3) | (r5 >> 2));
                px[3] = 0xFF;
            }
            break;
        case 24u:
            for (uint32 x = 0u; x < width; x++)
            {
                const uint8* s = pSrcRow + (size_t)x * 3u;
                uint8* px = pDstRow + (size_t)x * 4u;
                px[0] = s[0];
                px[1] = s[1];
                px[2] = s[2];
                px[3] = 0xFF;
            }
            break;
        case 32u:
            for (uint32 x = 0u; x < width; x++)
            {
                const uint8* s = pSrcRow + (size_t)x * 4u;
                uint8* px = pDstRow + (size_t)x * 4u;
                px[0] = s[0];
                px[1] = s[1];
                px[2] = s[2];
                px[3] = s[3];
                if (s[3] != 0u)
                {
                    bHasNonZeroAlpha = true;
                }
            }
            break;
        default:
            break;
    }
}

static void ApplyAndMaskToBgra(const uint8* pAndBase,
                               const IcoDibInfo& info,
                               uint16 idType,
                               COLORREF backgroundColor,
                               uint8* pPixels)
{
    uint8 bgR = GetRValue(backgroundColor);
    uint8 bgG = GetGValue(backgroundColor);
    uint8 bgB = GetBValue(backgroundColor);
    // Preserve classic XOR-invert cursor/1bpp icon semantics (e.g. I-beam
    // cursor where AND=1 and XOR=white).
    bool bAllowInvert = (info.bitCount == 1u || idType == kIconTypeCur);

    for (uint32 dstY = 0u; dstY < info.height; dstY++)
    {
        uint32 srcY = info.topDown ? dstY : (info.height - 1u - dstY);
        const uint8* pAndRow = pAndBase + (size_t)srcY * info.andStride;
        uint8* pDstRow = pPixels + (size_t)dstY * (size_t)info.width * 4u;
        for (uint32 x = 0u; x < info.width; x++)
        {
            uint8 andBit = (uint8)((pAndRow[x >> 3] >> (7u - (x & 7u))) & 1u);
            uint8* px = pDstRow + (size_t)x * 4u;
            if (andBit != 0u)
            {
                if (bAllowInvert)
                {
                    px[0] = (uint8)(bgB ^ px[0]);
                    px[1] = (uint8)(bgG ^ px[1]);
                    px[2] = (uint8)(bgR ^ px[2]);
                }
                else
                {
                    px[0] = bgB;
                    px[1] = bgG;
                    px[2] = bgR;
                }
            }
            px[3] = 0xFF;
        }
    }
}

static uint8* DecodeDibEntry(const uint8* pPayload,
                             size_t nPayloadSize,
                             const IcoFrameEntry& entry,
                             uint16 idType,
                             COLORREF backgroundColor,
                             int& outWidth,
                             int& outHeight,
                             bool& bOutOfMemory)
{
    IcoDibInfo info = {};
    if (!ParseDibHeader(pPayload, nPayloadSize, entry.dirHeight, info))
    {
        return NULL;
    }

    size_t totalPixels = (size_t)info.width * (size_t)info.height;
    if (totalPixels == 0u || totalPixels > SIZE_MAX / 4u)
    {
        bOutOfMemory = true;
        return NULL;
    }

    uint8* pPixels = new (std::nothrow) uint8[totalPixels * 4u];
    if (pPixels == NULL)
    {
        bOutOfMemory = true;
        return NULL;
    }

    uint8 palette[256 * 4] = {};
    if (info.bitCount <= 8u && info.paletteCount > 0u)
    {
        memcpy(palette, pPayload + info.paletteOffset,
               (size_t)info.paletteCount * 4u);
    }

    bool bHasNonZeroAlpha = false;
    const uint8* pXorBase = pPayload + info.xorOffset;
    for (uint32 dstY = 0u; dstY < info.height; dstY++)
    {
        uint32 srcY = info.topDown ? dstY : (info.height - 1u - dstY);
        const uint8* pSrcRow = pXorBase + (size_t)srcY * info.xorStride;
        uint8* pDstRow = pPixels + (size_t)dstY * (size_t)info.width * 4u;
        DecodeDibXorRow(pSrcRow, pDstRow, info.width, info.bitCount, palette,
                        bHasNonZeroAlpha);
    }

    if (info.bitCount == 32u && bHasNonZeroAlpha)
    {
        BlendBgraWithBackground(pPixels, info.width, info.height,
                                backgroundColor);
    }
    else if (info.hasAndMask)
    {
        ApplyAndMaskToBgra(pPayload + info.andOffset, info, idType,
                           backgroundColor, pPixels);
    }
    else
    {
        for (size_t i = 0u; i < totalPixels; i++)
        {
            pPixels[i * 4u + 3u] = 0xFF;
        }
    }

    outWidth = (int)info.width;
    outHeight = (int)info.height;
    return pPixels;
}

static bool ReadEntireFile(LPCWSTR strFileName,
                           std::unique_ptr<uint8[]>& outBuffer,
                           size_t& outSize,
                           bool& bOutOfMemory)
{
    outBuffer.reset();
    outSize = 0u;

    HANDLE hFile =
        ::CreateFile(strFileName, GENERIC_READ, FILE_SHARE_READ, NULL,
                     OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        return false;
    }

    long long nFileSize64 = Helpers::GetFileSize(hFile);
    if (nFileSize64 < 6LL || nFileSize64 > (long long)MAX_ICO_FILE_SIZE)
    {
        bOutOfMemory = (nFileSize64 > (long long)MAX_ICO_FILE_SIZE);
        ::CloseHandle(hFile);
        return false;
    }

    size_t nFileSize = (size_t)nFileSize64;
    std::unique_ptr<uint8[]> pBuf(new (std::nothrow) uint8[nFileSize]);
    if (!pBuf)
    {
        bOutOfMemory = true;
        ::CloseHandle(hFile);
        return false;
    }

    DWORD nBytesRead = 0;
    BOOL bOk =
        ::ReadFile(hFile, pBuf.get(), (DWORD)nFileSize, &nBytesRead, NULL);
    ::CloseHandle(hFile);
    if (!bOk || nBytesRead != (DWORD)nFileSize)
    {
        return false;
    }

    outBuffer = std::move(pBuf);
    outSize = nFileSize;
    return true;
}

CJPEGImage* CReaderICO::ReadIcoImage(LPCWSTR strFileName,
                                     int nFrameIndex,
                                     COLORREF backgroundColor,
                                     bool& bOutOfMemory)
{
    bOutOfMemory = false;
    if (strFileName == NULL)
    {
        return NULL;
    }

    std::unique_ptr<uint8[]> pFileData;
    size_t nFileSize = 0u;
    if (!ReadEntireFile(strFileName, pFileData, nFileSize, bOutOfMemory))
    {
        return NULL;
    }

    uint16 idType = 0u;
    std::vector<IcoFrameEntry> entries;
    if (!ParseIcoDirectory(pFileData.get(), nFileSize, idType, entries))
    {
        return NULL;
    }

    int nFrameCount = (int)entries.size();
    int nActualFrame = nFrameIndex;
    if (nActualFrame < 0)
    {
        nActualFrame = 0;
    }
    else if (nActualFrame >= nFrameCount)
    {
        nActualFrame = nFrameCount - 1;
    }

    const IcoFrameEntry& entry = entries[(size_t)nActualFrame];
    const uint8* pPayload = pFileData.get() + (size_t)entry.dataOffset;
    size_t nPayloadSize = (size_t)entry.dataSize;

    int nWidth = 0;
    int nHeight = 0;
    uint8* pPixels = NULL;
    if (entry.isPng)
    {
        pPixels = DecodePngEntry(pPayload, nPayloadSize, backgroundColor,
                                 nWidth, nHeight, bOutOfMemory);
    }
    else
    {
        pPixels =
            DecodeDibEntry(pPayload, nPayloadSize, entry, idType,
                           backgroundColor, nWidth, nHeight, bOutOfMemory);
    }

    if (pPixels == NULL)
    {
        return NULL;
    }

    CJPEGImage* pImage = new (std::nothrow)
        CJPEGImage(nWidth, nHeight, pPixels, NULL, 4, 0, IF_ICO, false,
                   nActualFrame, nFrameCount, 0);
    if (pImage == NULL)
    {
        delete[] pPixels;
        bOutOfMemory = true;
        return NULL;
    }
    return pImage;
}
