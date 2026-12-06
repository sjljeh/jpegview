#include "stdafx.h"
#include "ReaderBMP.h"
#include "JPEGImage.h"
#include "Helpers.h"
#include "BasicProcessing.h"
#include "MaxImageDef.h"

//////////////////////////////////////////////////////////////////////////////////
// BITMAP reading

struct BMHEADER
{
    unsigned short int type; /* Magic identifier            */
    unsigned int size;       /* File size in bytes          */
    unsigned short int reserved1, reserved2;
    unsigned int offset; /* Offset to image data, bytes */
};

struct BMINFOHEADER
{
    unsigned int size;            /* Header size in bytes      */
    int width, height;            /* Width and height of image */
    unsigned short int planes;    /* Number of color planes    */
    unsigned short int bits;      /* Bits per pixel            */
    unsigned int compression;     /* Compression type          */
    unsigned int imagesize;       /* Image size in bytes       */
    int xresolution, yresolution; /* Pixels per meter          */
    unsigned int ncolors;         /* Number of colors          */
    unsigned int importantcolors; /* Important colors          */
};

static bool ValidateBmpInfoHeader(const BMINFOHEADER& infoheader,
                                  bool& bOutOfMemory)
{
    /* Only uncompressed BI_RGB 8, 24 and 32 bpp */
    if (infoheader.compression != BI_RGB ||
        (infoheader.bits != 8 && infoheader.bits != 24 &&
         infoheader.bits != 32))
    {
        return false;
    }
    /* Not too big files */
    if (infoheader.width <= 0 ||
        (unsigned int)infoheader.width > MAX_IMAGE_DIMENSION ||
        infoheader.height == 0 || infoheader.height == INT_MIN ||
        (unsigned int)abs(infoheader.height) > MAX_IMAGE_DIMENSION)
    {
        return false;
    }
    if ((double)infoheader.width * abs(infoheader.height) > MAX_IMAGE_PIXELS)
    {
        bOutOfMemory = true;
        return false;
    }
    return true;
}

static bool ReadBmpHeaders(FILE* fptr,
                           BMHEADER& header,
                           BMINFOHEADER& infoheader,
                           bool& bOutOfMemory)
{
    uint8 rawFileHeader[14] = {};
    if (fread(rawFileHeader, 1, sizeof(rawFileHeader), fptr) !=
        sizeof(rawFileHeader))
    {
        return false;
    }
    memcpy(&header.type, rawFileHeader + 0, sizeof(uint16));
    memcpy(&header.size, rawFileHeader + 2, sizeof(uint32));
    memcpy(&header.reserved1, rawFileHeader + 6, sizeof(uint16));
    memcpy(&header.reserved2, rawFileHeader + 8, sizeof(uint16));
    memcpy(&header.offset, rawFileHeader + 10, sizeof(uint32));
    if (header.type != 0x4D42)
    {
        return false;
    }
    if (fread(&infoheader, sizeof(BMINFOHEADER), 1, fptr) != 1 ||
        infoheader.size < sizeof(BMINFOHEADER))
    {
        return false;
    }
    return ValidateBmpInfoHeader(infoheader, bOutOfMemory);
}

static bool ReadBmpPalette(FILE* fptr,
                           const BMINFOHEADER& infoheader,
                           uint8 palette[4 * 256])
{
    if (infoheader.bits != 8)
    {
        return true;
    }
    if (_fseeki64(fptr, (long long)infoheader.size + 14LL, SEEK_SET) != 0)
    {
        return false;
    }
    unsigned int nPaletteColors =
        (infoheader.ncolors == 0 || infoheader.ncolors > 256)
            ? 256
            : infoheader.ncolors;
    return fread(palette, 4, nPaletteColors, fptr) == nPaletteColors;
}

static bool DecodeBmpRows(FILE* fptr,
                          const BMHEADER& header,
                          int height,
                          int paddedWidth,
                          bool bFlipped,
                          uint8* pDest)
{
    if (_fseeki64(fptr, (long long)header.offset, SEEK_SET) != 0)
    {
        return false;
    }
    uint8* pLine =
        bFlipped ? pDest + (size_t)paddedWidth * (size_t)(height - 1) : pDest;
    ptrdiff_t rowStep =
        bFlipped ? -(ptrdiff_t)paddedWidth : (ptrdiff_t)paddedWidth;
    for (int nLine = 0; nLine < height; nLine++)
    {
        if ((size_t)paddedWidth != fread(pLine, 1, (size_t)paddedWidth, fptr))
        {
            return false;
        }
        pLine += rowStep;
    }
    return true;
}

CJPEGImage* CReaderBMP::ReadBmpImage(LPCWSTR strFileName, bool& bOutOfMemory)
{
    BMHEADER header = {};
    BMINFOHEADER infoheader = {};
    bOutOfMemory = false;

    FILE* fptr = _wfopen(strFileName, L"rb");
    if (fptr == NULL)
    {
        return NULL;
    }

    uint8 palette[4 * 256] = {};
    if (!ReadBmpHeaders(fptr, header, infoheader, bOutOfMemory) ||
        !ReadBmpPalette(fptr, infoheader, palette))
    {
        fclose(fptr);
        return NULL;
    }

    // DIBs are normally stored flipped vertically (meaning they are stored
    // bottom-up)
    bool bFlipped = (infoheader.height >= 0);
    int height = abs(infoheader.height);
    int bytesPerPixel = infoheader.bits / 8;
    int paddedWidth = Helpers::DoPadding(infoheader.width * bytesPerPixel, 4);
    long long fileSizeBytes = (long long)height * paddedWidth;
    if (fileSizeBytes <= 0 || fileSizeBytes > (long long)MAX_BMP_FILE_SIZE)
    {
        fclose(fptr);
        bOutOfMemory = fileSizeBytes > (long long)MAX_BMP_FILE_SIZE;
        return NULL;  // corrupt or manipulated header
    }

    uint8* pDest = new (std::nothrow) uint8[(size_t)fileSizeBytes];
    if (pDest == NULL)
    {
        fclose(fptr);
        bOutOfMemory = true;
        return NULL;
    }

    bool bDecoded =
        DecodeBmpRows(fptr, header, height, paddedWidth, bFlipped, pDest);
    fclose(fptr);
    if (!bDecoded)
    {
        delete[] pDest;
        return NULL;
    }

    // Convert 8 bpp DIBs
    if (infoheader.bits == 8)
    {
        uint8* pTemp = (uint8*)CBasicProcessing::Convert8bppTo32bppDIB(
            infoheader.width, height, pDest, palette);
        delete[] pDest;
        pDest = pTemp;
        bytesPerPixel = 4;
    }

    // The CJPEGImage object gets ownership of the memory in pDest
    CJPEGImage* pImage =
        (pDest == NULL)
            ? NULL
            : new CJPEGImage(infoheader.width, height, pDest, NULL,
                             bytesPerPixel, 0, IF_WindowsBMP, false, 0, 1, 0);

    bOutOfMemory = (pImage == NULL);
    return pImage;
}