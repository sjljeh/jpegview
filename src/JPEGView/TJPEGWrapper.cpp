
#include "stdafx.h"
#include "TJPEGWrapper.h"
#include <turbojpeg.h>
#include "MaxImageDef.h"
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstring>

// Standard ITU-T T.81 Annex K / IJG luminance quantization table (natural 8x8
// order).
static const uint16_t kStdLuminanceQuantTable[64] = {
    16, 11, 10, 16, 24,  40,  51,  61,  12, 12, 14, 19, 26,  58,  60,  55,
    14, 13, 16, 24, 40,  57,  69,  56,  14, 17, 22, 29, 51,  87,  80,  62,
    18, 22, 37, 56, 68,  109, 103, 77,  24, 35, 55, 64, 81,  104, 113, 92,
    49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99};

// Standard ITU-T T.81 Annex K / IJG chrominance quantization table (natural 8x8
// order).
static const uint16_t kStdChrominanceQuantTable[64] = {
    17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99,
    24, 26, 56, 99, 99, 99, 99, 99, 47, 66, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99};

// Mapping from JPEG DQT zigzag scan index (0..63) to natural 8x8 index (0..63).
static const uint8_t kZigZagToNatural[64] = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6,  7,  14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

struct JPEGQuantTables
{
    uint16_t values[4][64];
    bool present[4];
    bool hasSOF;
    int lumaTableId;
    int chromaTableId1;
    int chromaTableId2;
};

static bool IsSOFMarker(unsigned char marker)
{
    return (marker >= 0xC0u && marker <= 0xC3u) ||
           (marker >= 0xC5u && marker <= 0xC7u) ||
           (marker >= 0xC9u && marker <= 0xCBu) ||
           (marker >= 0xCDu && marker <= 0xCFu);
}

static void ParseDQTSegment(const unsigned char* payload,
                            size_t payloadLen,
                            JPEGQuantTables& qt)
{
    size_t offset = 0;
    while (offset < payloadLen)
    {
        unsigned char pqTq = payload[offset++];
        unsigned int precision = (unsigned int)(pqTq >> 4) & 0x0Fu;
        unsigned int tableId = (unsigned int)(pqTq & 0x0Fu);
        if (precision > 1u || tableId > 3u)
        {
            return;
        }

        size_t entrySize = (precision == 0u) ? 1u : 2u;
        size_t tableBytes = 64u * entrySize;
        if (payloadLen - offset < tableBytes)
        {
            return;
        }

        uint16_t parsed[64];
        bool valid = true;
        if (precision == 0u)
        {
            unsigned char raw8[64];
            memcpy(raw8, payload + offset, 64u);
            for (size_t i = 0u; i < 64u; ++i)
            {
                if (raw8[i] == 0u)
                {
                    valid = false;
                    break;
                }
                parsed[kZigZagToNatural[i]] = (uint16_t)raw8[i];
            }
        }
        else
        {
            unsigned char raw16[128];
            memcpy(raw16, payload + offset, 128u);
            for (size_t i = 0u; i < 64u; ++i)
            {
                uint16_t val = (uint16_t)(((uint16_t)raw16[i * 2u] << 8) |
                                          (uint16_t)raw16[i * 2u + 1u]);
                if (val == 0u)
                {
                    valid = false;
                    break;
                }
                parsed[kZigZagToNatural[i]] = val;
            }
        }

        offset += tableBytes;
        if (valid)
        {
            memcpy(qt.values[tableId], parsed, sizeof(parsed));
            qt.present[tableId] = true;
        }
    }
}

static void ParseSOFSegment(const unsigned char* payload,
                            size_t payloadLen,
                            JPEGQuantTables& qt)
{
    if (payloadLen < 6u)
    {
        return;
    }
    unsigned int numComponents = (unsigned int)payload[5];
    if (numComponents == 0u || numComponents > 4u)
    {
        return;
    }
    if (payloadLen < 6u + (size_t)numComponents * 3u)
    {
        return;
    }

    unsigned int tq[4] = {0u, 0u, 0u, 0u};
    for (unsigned int i = 0u; i < numComponents; ++i)
    {
        unsigned int tableId = (unsigned int)payload[6u + (size_t)i * 3u + 2u];
        if (tableId > 3u)
        {
            return;
        }
        tq[i] = tableId;
    }

    qt.hasSOF = true;
    qt.lumaTableId = (int)tq[0];
    qt.chromaTableId1 = -1;
    qt.chromaTableId2 = -1;
    if (numComponents >= 3u)
    {
        if ((int)tq[1] != qt.lumaTableId)
        {
            qt.chromaTableId1 = (int)tq[1];
        }
        if ((int)tq[2] != qt.lumaTableId && (int)tq[2] != qt.chromaTableId1)
        {
            if (qt.chromaTableId1 < 0)
            {
                qt.chromaTableId1 = (int)tq[2];
            }
            else
            {
                qt.chromaTableId2 = (int)tq[2];
            }
        }
    }
}

static uint16_t ScaleIJGQuantEntry(uint16_t baseVal,
                                   int scaleFactor,
                                   bool forceBaseline)
{
    long val = ((long)baseVal * (long)scaleFactor + 50L) / 100L;
    if (val <= 0L)
    {
        val = 1L;
    }
    if (forceBaseline && val > 255L)
    {
        val = 255L;
    }
    else if (val > 32767L)
    {
        val = 32767L;
    }
    return (uint16_t)val;
}

static double ComputeQuantTableError(const uint16_t actual[64],
                                     const uint16_t baseTable[64],
                                     int scaleFactor,
                                     bool forceBaseline)
{
    double err = 0.0;
    for (int i = 0; i < 64; ++i)
    {
        uint16_t refVal =
            ScaleIJGQuantEntry(baseTable[i], scaleFactor, forceBaseline);
        double diff = fabs((double)actual[i] - (double)refVal);
        err += diff / (double)baseTable[i];
    }
    return err;
}

static int EstimateQualityFromTables(const JPEGQuantTables& qt)
{
    int lumaId = -1;
    if (qt.lumaTableId >= 0 && qt.lumaTableId < 4 && qt.present[qt.lumaTableId])
    {
        lumaId = qt.lumaTableId;
    }
    else
    {
        for (int i = 0; i < 4; ++i)
        {
            if (qt.present[i])
            {
                lumaId = i;
                break;
            }
        }
    }
    if (lumaId < 0)
    {
        return -1;
    }

    int chromaId1 = -1;
    if (qt.chromaTableId1 >= 0 && qt.chromaTableId1 < 4 &&
        qt.chromaTableId1 != lumaId && qt.present[qt.chromaTableId1])
    {
        chromaId1 = qt.chromaTableId1;
    }
    int chromaId2 = -1;
    if (qt.chromaTableId2 >= 0 && qt.chromaTableId2 < 4 &&
        qt.chromaTableId2 != lumaId && qt.chromaTableId2 != chromaId1 &&
        qt.present[qt.chromaTableId2])
    {
        chromaId2 = qt.chromaTableId2;
    }

    bool has16BitValues = false;
    const int activeTables[3] = {lumaId, chromaId1, chromaId2};
    for (int t = 0; t < 3 && !has16BitValues; ++t)
    {
        int id = activeTables[t];
        if (id >= 0)
        {
            for (int i = 0; i < 64; ++i)
            {
                if (qt.values[id][i] > 255u)
                {
                    has16BitValues = true;
                    break;
                }
            }
        }
    }

    bool forceBaseline = !has16BitValues;
    int bestQuality = -1;
    double bestError = DBL_MAX;

    for (int q = 1; q <= 100; ++q)
    {
        int scaleFactor = (q < 50) ? (5000 / q) : (200 - q * 2);
        double totalErr =
            ComputeQuantTableError(qt.values[lumaId], kStdLuminanceQuantTable,
                                   scaleFactor, forceBaseline);
        if (chromaId1 >= 0 && chromaId2 >= 0)
        {
            totalErr +=
                0.5 * ComputeQuantTableError(qt.values[chromaId1],
                                             kStdChrominanceQuantTable,
                                             scaleFactor, forceBaseline);
            totalErr +=
                0.5 * ComputeQuantTableError(qt.values[chromaId2],
                                             kStdChrominanceQuantTable,
                                             scaleFactor, forceBaseline);
        }
        else if (chromaId1 >= 0)
        {
            totalErr += ComputeQuantTableError(qt.values[chromaId1],
                                               kStdChrominanceQuantTable,
                                               scaleFactor, forceBaseline);
        }

        // Prefer the higher quality on an exact tie to avoid unnecessary
        // degradation when preserving quality.
        if (totalErr <= bestError)
        {
            bestError = totalErr;
            bestQuality = q;
        }
    }

    return bestQuality;
}

int TurboJpeg::EstimateQuality(const void* buffer, int sizebytes)
{
    if (buffer == NULL || sizebytes < 4)
    {
        return -1;
    }

    const unsigned char* pData = (const unsigned char*)buffer;
    size_t nSize = (size_t)sizebytes;
    if (pData[0] != 0xFFu || pData[1] != 0xD8u)
    {
        return -1;
    }

    JPEGQuantTables qt = {};
    qt.lumaTableId = 0;
    qt.chromaTableId1 = 1;
    qt.chromaTableId2 = -1;

    size_t pos = 2u;
    while (pos < nSize)
    {
        if (pData[pos] != 0xFFu)
        {
            break;
        }
        while (pos < nSize && pData[pos] == 0xFFu)
        {
            ++pos;
        }
        if (pos >= nSize)
        {
            break;
        }

        unsigned char marker = pData[pos++];
        if (marker == 0xDAu || marker == 0xD9u)
        {
            break;
        }
        if (marker == 0x00u || marker == 0x01u ||
            (marker >= 0xD0u && marker <= 0xD8u))
        {
            continue;
        }
        if (nSize - pos < 2u)
        {
            break;
        }

        unsigned char lenBytes[2];
        memcpy(lenBytes, pData + pos, 2u);
        size_t segLen = ((size_t)lenBytes[0] << 8) | (size_t)lenBytes[1];
        if (segLen < 2u || segLen > nSize - pos)
        {
            break;
        }

        const unsigned char* segPayload = pData + pos + 2u;
        size_t segPayloadLen = segLen - 2u;
        if (marker == 0xDBu)
        {
            ParseDQTSegment(segPayload, segPayloadLen, qt);
        }
        else if (!qt.hasSOF && IsSOFMarker(marker))
        {
            ParseSOFSegment(segPayload, segPayloadLen, qt);
        }

        pos += segLen;
    }

    return EstimateQualityFromTables(qt);
}

void* TurboJpeg::ReadImage(int& width,
                           int& height,
                           int& nchannels,
                           TJSAMP& chromoSubsampling,
                           bool& outOfMemory,
                           const void* buffer,
                           int sizebytes,
                           int* pDensityUnits,
                           int* pXDensity,
                           int* pYDensity,
                           int* pQuality)
{
    outOfMemory = false;
    width = height = 0;
    nchannels = 3;
    chromoSubsampling = TJSAMP_420;
    if (pDensityUnits != NULL)
    {
        *pDensityUnits = 0;
    }
    if (pXDensity != NULL)
    {
        *pXDensity = 1;
    }
    if (pYDensity != NULL)
    {
        *pYDensity = 1;
    }
    if (pQuality != NULL)
    {
        *pQuality = -1;
    }

    if (buffer == NULL || sizebytes <= 0)
    {
        return NULL;
    }

    tjhandle hDecoder = tj3Init(TJINIT_DECOMPRESS);
    if (hDecoder == NULL)
    {
        return NULL;
    }

    unsigned char* pPixelData = NULL;
    int nResult = tj3DecompressHeader(hDecoder, (const unsigned char*)buffer,
                                      (size_t)sizebytes);
    if (nResult == 0)
    {
        width = tj3Get(hDecoder, TJPARAM_JPEGWIDTH);
        height = tj3Get(hDecoder, TJPARAM_JPEGHEIGHT);
        chromoSubsampling = (TJSAMP)tj3Get(hDecoder, TJPARAM_SUBSAMP);
        if (pDensityUnits != NULL)
        {
            int units = tj3Get(hDecoder, TJPARAM_DENSITYUNITS);
            *pDensityUnits = (units >= 0 && units <= 2) ? units : 0;
        }
        if (pXDensity != NULL)
        {
            int xDens = tj3Get(hDecoder, TJPARAM_XDENSITY);
            *pXDensity = (xDens >= 1 && xDens <= 65535) ? xDens : 1;
        }
        if (pYDensity != NULL)
        {
            int yDens = tj3Get(hDecoder, TJPARAM_YDENSITY);
            *pYDensity = (yDens >= 1 && yDens <= 65535) ? yDens : 1;
        }
        if (abs((double)width * height) > MAX_IMAGE_PIXELS)
        {
            outOfMemory = true;
        }
        else if (width > 0 && height > 0 &&
                 (unsigned int)width <= MAX_IMAGE_DIMENSION &&
                 (unsigned int)height <= MAX_IMAGE_DIMENSION &&
                 chromoSubsampling != TJSAMP_UNKNOWN)
        {
            pPixelData =
                new (std::nothrow) unsigned char[(size_t)TJPAD(width * 3) *
                                                 (size_t)height];
            if (pPixelData != NULL)
            {
                nResult = tj3Decompress8(hDecoder, (const unsigned char*)buffer,
                                         (size_t)sizebytes, pPixelData,
                                         TJPAD(width * 3), TJPF_BGR);
                if (nResult != 0)
                {
                    delete[] pPixelData;
                    pPixelData = NULL;
                }
                else if (pQuality != NULL)
                {
                    *pQuality = EstimateQuality(buffer, sizebytes);
                }
            }
            else
            {
                outOfMemory = true;
            }
        }
    }

    tj3Destroy(hDecoder);

    return pPixelData;
}

void* TurboJpeg::Compress(const void* source,
                          int width,
                          int height,
                          int& len,
                          bool& outOfMemory,
                          int quality,
                          int densityUnits,
                          int xDensity,
                          int yDensity,
                          TJSAMP chromoSubsampling)
{
    JpegEncodeOptions opts;
    opts.quality = quality;
    opts.chromoSubsampling = chromoSubsampling;
    opts.densityUnits = densityUnits;
    opts.xDensity = xDensity;
    opts.yDensity = yDensity;
    return Compress(source, width, height, len, outOfMemory, opts);
}

void* TurboJpeg::Compress(const void* source,
                          int width,
                          int height,
                          int& len,
                          bool& outOfMemory,
                          const JpegEncodeOptions& options)
{
    outOfMemory = false;
    len = 0;
    if (source == NULL || width <= 0 || height <= 0)
    {
        return NULL;
    }
    tjhandle hEncoder = tj3Init(TJINIT_COMPRESS);
    if (hEncoder == NULL)
    {
        return NULL;
    }

    unsigned char* pJPEGCompressed = NULL;
    size_t nCompressedLen = 0;
    TJSAMP eSubsamp = TJSAMP_420;
    switch (options.chromoSubsampling)
    {
        case TJSAMP_444:
        case TJSAMP_422:
        case TJSAMP_420:
        case TJSAMP_440:
        case TJSAMP_411:
        case TJSAMP_GRAY:
            eSubsamp = options.chromoSubsampling;
            break;
        default:
            eSubsamp = TJSAMP_420;
            break;
    }
    int quality = options.quality;
    if (quality < 1)
    {
        quality = 1;
    }
    else if (quality > 100)
    {
        quality = 100;
    }
    tj3Set(hEncoder, TJPARAM_SUBSAMP, eSubsamp);
    tj3Set(hEncoder, TJPARAM_QUALITY, quality);
    tj3Set(hEncoder, TJPARAM_PROGRESSIVE, options.progressive ? 1 : 0);
    if (options.arithmetic)
    {
        tj3Set(hEncoder, TJPARAM_ARITHMETIC, 1);
    }
    else
    {
        tj3Set(hEncoder, TJPARAM_OPTIMIZE, options.optimizeHuffman ? 1 : 0);
    }
    tj3Set(hEncoder, TJPARAM_FASTDCT, options.fastDCT ? 1 : 0);
    if (options.densityUnits >= 0 && options.densityUnits <= 2)
    {
        tj3Set(hEncoder, TJPARAM_DENSITYUNITS, options.densityUnits);
    }
    if (options.xDensity >= 1 && options.xDensity <= 65535)
    {
        tj3Set(hEncoder, TJPARAM_XDENSITY, options.xDensity);
    }
    if (options.yDensity >= 1 && options.yDensity <= 65535)
    {
        tj3Set(hEncoder, TJPARAM_YDENSITY, options.yDensity);
    }
    int nResult =
        tj3Compress8(hEncoder, (unsigned char*)source, width, TJPAD(width * 3),
                     height, TJPF_BGR, &pJPEGCompressed, &nCompressedLen);
    if (nResult != 0 || nCompressedLen > INT_MAX)
    {
        if (pJPEGCompressed == NULL)
        {
            outOfMemory = true;
        }
        Free(pJPEGCompressed);
        pJPEGCompressed = NULL;
    }
    else
    {
        len = (int)nCompressedLen;
    }

    tj3Destroy(hEncoder);

    return pJPEGCompressed;
}

void TurboJpeg::Free(void* buffer)
{
    tj3Free(buffer);
}
