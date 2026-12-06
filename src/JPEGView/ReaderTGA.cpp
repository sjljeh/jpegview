#include "stdafx.h"
#include "ReaderTGA.h"
#include "JPEGImage.h"
#include "Helpers.h"
#include "BasicProcessing.h"
#include "MaxImageDef.h"

// The TGA reader has been adapted and extended from the TGA reader used in an
// example of the BOINC project
// http://www.filewatcher.com/p/boinc-server-maker_7.0.27+dfsg-5_armhf.deb.5191030/usr/share/doc/boinc-server-maker/examples/tgalib.h.html
// The reader supports 8, 16, 24 and 32 bit TGAs

// The following types are supported
#define TGA_INDEXED 1  // This tells us it's a indexed 8 bit file
#define TGA_RGB 2      // This tells us it's a normal RGB (really BGR) file
#define TGA_MONO 3     // This tells us it's a monochrome file
#define TGA_RLE_INDEXED \
    9  // This tells us it's a indexed 8 bit Run-Length Encoded (RLE) file
#define TGA_RLE_RGB \
    10  // This tells us that the targa is Run-Length Encoded (RLE) RGB file
#define TGA_RLE_MONO \
    11  // This tells us that the targa is Run-Length Encoded (RLE) monochrome
        // file

#define ALPHA_OPAQUE \
    0xFF000000  // Used for masking out the alpha channel from a 32 bit RGBA
                // pixel

// Checks if all alpha values in a 32 bit image are zero. If yes the alpha
// channel should be ignored as the image would just be black.
static bool IsAlphaChannelValid(int width, int height, uint32* pImageData)
{
    uint32 pixel = 0;
    size_t numPixels = (size_t)width * (size_t)height;
    for (size_t i = 0; i < numPixels; i++)
    {
        pixel = pixel | (*pImageData & ALPHA_OPAQUE);
        pImageData++;
    }
    return pixel != 0;
}

struct TgaHeader
{
    WORD width;
    WORD height;
    WORD colormapStart;
    WORD colormapLen;
    byte colormapBits;
    byte idLength;
    byte imageType;
    byte bits;
    byte attributes;
    bool isIndexed;
    bool flipVertically;
    int targetChannels;
    int targetStride;
};

static bool ValidateTgaHeader(const TgaHeader& h)
{
    if (h.width == 0 || h.height == 0 ||
        (unsigned int)h.width > MAX_IMAGE_DIMENSION ||
        (unsigned int)h.height > MAX_IMAGE_DIMENSION)
    {
        return false;
    }
    switch (h.imageType)
    {
        case TGA_MONO:
        case TGA_RLE_MONO:
            return h.bits == 8;
        case TGA_INDEXED:
        case TGA_RLE_INDEXED:
            return h.bits == 8 && h.colormapStart == 0 &&
                   h.colormapLen == 256 && h.colormapBits == 24;
        case TGA_RGB:
        case TGA_RLE_RGB:
            return h.bits == 15 || h.bits == 16 || h.bits == 24 || h.bits == 32;
        default:
            return false;
    }
}

static bool ReadTgaHeader(FILE* pFile, TgaHeader& header)
{
    byte raw[18] = {};
    if (fread(raw, 1, sizeof(raw), pFile) != sizeof(raw))
    {
        return false;
    }

    header.idLength = raw[0];
    header.imageType = raw[2];
    header.colormapStart = (WORD)(raw[3] | ((WORD)raw[4] << 8));
    header.colormapLen = (WORD)(raw[5] | ((WORD)raw[6] << 8));
    header.colormapBits = raw[7];
    header.width = (WORD)(raw[12] | ((WORD)raw[13] << 8));
    header.height = (WORD)(raw[14] | ((WORD)raw[15] << 8));
    header.bits = raw[16];
    header.attributes = raw[17];
    header.isIndexed = (header.imageType == TGA_INDEXED ||
                        header.imageType == TGA_RLE_INDEXED);
    header.flipVertically = ((header.attributes >> 5) & 1) == 0;
    header.targetChannels = (header.bits == 32) ? 4 : 3;
    header.targetStride =
        Helpers::DoPadding((int)header.width * header.targetChannels, 4);

    return ValidateTgaHeader(header);
}

static bool ReadTgaPalette(FILE* pFile,
                           const TgaHeader& header,
                           byte palette[768])
{
    if (fseek(pFile, header.idLength, SEEK_CUR) != 0)
    {
        return false;
    }
    if (header.isIndexed)
    {
        return fread(palette, 768, 1, pFile) == 1;
    }
    return true;
}

static void UnpackTgaPixel(uint8* pDst,
                           const byte* pSrc,
                           const TgaHeader& header,
                           const byte palette[768])
{
    if (header.bits == 32)
    {
        memcpy(pDst, pSrc, 4);
    }
    else if (header.bits == 8)
    {
        if (header.isIndexed)
        {
            int index = pSrc[0] * 3;
            pDst[0] = palette[index];
            pDst[1] = palette[index + 1];
            pDst[2] = palette[index + 2];
        }
        else
        {
            pDst[0] = pSrc[0];
            pDst[1] = pSrc[0];
            pDst[2] = pSrc[0];
        }
    }
    else if (header.bits == 15 || header.bits == 16)
    {
        unsigned short pixel =
            (unsigned short)(pSrc[0] | ((unsigned short)pSrc[1] << 8));
        pDst[0] = (uint8)((pixel & 0x1f) << 3);
        pDst[1] = (uint8)(((pixel >> 5) & 0x1f) << 3);
        pDst[2] = (uint8)(((pixel >> 10) & 0x1f) << 3);
    }
    else
    {
        pDst[0] = pSrc[0];
        pDst[1] = pSrc[1];
        pDst[2] = pSrc[2];
    }
}

static bool DecodeTgaUncompressed(FILE* pFile,
                                  const TgaHeader& header,
                                  const byte palette[768],
                                  byte* pImageData)
{
    byte* pImage = pImageData;
    if (header.imageType == TGA_RGB && (header.bits == 24 || header.bits == 32))
    {
        size_t srcStride = (size_t)(header.bits / 8) * (size_t)header.width;
        for (int y = 0; y < header.height; y++)
        {
            if (fread(pImage, srcStride, 1, pFile) != 1)
            {
                return false;
            }
            pImage += header.targetStride;
        }
        return true;
    }

    size_t srcBytes = (header.bits == 15) ? 2 : (size_t)(header.bits / 8);
    for (int y = 0; y < header.height; y++)
    {
        uint8* pLine = pImage;
        for (int x = 0; x < header.width; x++)
        {
            byte src[4] = {};
            if (fread(src, srcBytes, 1, pFile) != 1)
            {
                return false;
            }
            UnpackTgaPixel(pLine, src, header, palette);
            pLine += header.targetChannels;
        }
        pImage += header.targetStride;
    }
    return true;
}

static bool DecodeTgaRle(FILE* pFile,
                         const TgaHeader& header,
                         const byte palette[768],
                         byte* pImageData)
{
    size_t srcBytes = (header.bits == 15) ? 2 : (size_t)(header.bits / 8);
    int padding =
        header.targetStride - header.targetChannels * (int)header.width;
    size_t numPixels = (size_t)header.width * (size_t)header.height;
    size_t colorsRead = 0;
    int x = 0;
    byte colors[4] = {};

    size_t i = 0;
    while (i < numPixels)
    {
        byte rleID = 0;
        if (fread(&rleID, sizeof(byte), 1, pFile) != 1)
        {
            return false;
        }

        bool useSameColor = (rleID >= 128);
        unsigned int runCount = useSameColor ? (unsigned int)(rleID - 127)
                                             : (unsigned int)(rleID + 1);
        if (useSameColor && fread(colors, srcBytes, 1, pFile) != 1)
        {
            return false;
        }

        while (runCount > 0 && i < numPixels)
        {
            if (!useSameColor && fread(colors, srcBytes, 1, pFile) != 1)
            {
                return false;
            }
            UnpackTgaPixel(pImageData + colorsRead, colors, header, palette);
            colorsRead += (size_t)header.targetChannels;

            if (header.bits != 32)
            {
                x++;
                if (x == header.width)
                {
                    x = 0;
                    colorsRead += (size_t)padding;
                }
            }

            i++;
            runCount--;
        }
    }
    return true;
}

static uint8* FinalizeTgaAlpha(const TgaHeader& header,
                               COLORREF backgroundColor,
                               byte* pImageData)
{
    if (header.targetChannels != 4)
    {
        return NULL;
    }
    uint32* pImage32 = (uint32*)pImageData;
    size_t numPixels = (size_t)header.width * (size_t)header.height;
    if (IsAlphaChannelValid(header.width, header.height, pImage32))
    {
        COLORREF opaqueBg = backgroundColor | ALPHA_OPAQUE;
        return CJPEGImage::ExtractStraightAlphaAndBlend(
            pImageData, header.width, header.height, opaqueBg);
    }
    else
    {
        // no valid alpha channel - set all A to 255
        for (size_t i = 0; i < numPixels; i++)
        {
            pImage32[i] |= ALPHA_OPAQUE;
        }
        return NULL;
    }
}

CJPEGImage* CReaderTGA::ReadTgaImage(LPCWSTR strFileName,
                                     COLORREF backgroundColor,
                                     bool& bOutOfMemory)
{
    bOutOfMemory = false;

    FILE* pFile = _wfopen(strFileName, L"rb");
    if (pFile == NULL)
    {
        return NULL;
    }

    TgaHeader header = {};
    if (!ReadTgaHeader(pFile, header))
    {
        fclose(pFile);
        return NULL;
    }

    if ((double)header.width * header.height > MAX_IMAGE_PIXELS)
    {
        bOutOfMemory = true;
        fclose(pFile);
        return NULL;
    }

    size_t numberOfBytesRequired =
        (size_t)header.targetStride * (size_t)header.height;
    byte* pImageData = new (std::nothrow) byte[numberOfBytesRequired];
    if (pImageData == NULL)
    {
        bOutOfMemory = true;
        fclose(pFile);
        return NULL;
    }

    byte palette[768] = {};
    bool isRle =
        (header.imageType == TGA_RLE_INDEXED ||
         header.imageType == TGA_RLE_RGB || header.imageType == TGA_RLE_MONO);
    bool decoded =
        ReadTgaPalette(pFile, header, palette) &&
        (isRle ? DecodeTgaRle(pFile, header, palette, pImageData)
               : DecodeTgaUncompressed(pFile, header, palette, pImageData));
    fclose(pFile);

    if (!decoded)
    {
        delete[] pImageData;
        return NULL;
    }

    if (header.flipVertically)
    {
        CBasicProcessing::MirrorVInplace(header.width, header.height,
                                         header.targetStride, pImageData);
    }

    uint8* pStraightBGRA =
        FinalizeTgaAlpha(header, backgroundColor, pImageData);

    CJPEGImage* pImg =
        new CJPEGImage(header.width, header.height, pImageData, NULL,
                       header.targetChannels, 0, IF_TGA, false, 0, 1, 0);
    pImg->SetOrigStraightBGRA(pStraightBGRA);
    return pImg;
}