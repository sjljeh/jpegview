/*  This file uses code adapted from SAIL
   (https://github.com/HappySeaFox/sail/blob/master/src/sail-codecs/psd/psd.c)
    See the original copyright notice below:

    Copyright (c) 2022 Dmitry Baryshev

    The MIT License

    Permission is hereby granted, free of charge, to any person obtaining a copy
    of this software and associated documentation files (the "Software"), to
   deal in the Software without restriction, including without limitation the
   rights to use, copy, modify, merge, publish, distribute, sublicense, and/or
   sell copies of the Software, and to permit persons to whom the Software is
    furnished to do so, subject to the following conditions:

    The above copyright notice and this permission notice shall be included in
   all copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
    FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
    AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
    LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
   FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
   IN THE SOFTWARE.
*/

/* Documentation of the PSD file format can be found here:
   https://www.adobe.com/devnet-apps/photoshop/fileformatashtml/ Tags can also
   be found here: https://exiftool.org/TagNames/Photoshop.html

    Useful image resources:
    0x0409 1033 (Photoshop 4.0) Thumbnail resource for Photoshop 4.0 only.See
   See Thumbnail resource format. 0x040C 1036 (Photoshop 5.0) Thumbnail
   resource(supersedes resource 1033).See See Thumbnail resource format. 0x040F
   1039 (Photoshop 5.0) ICC Profile.The raw bytes of an ICC(International Color
   Consortium) format profile.See ICC1v42_2006 - 05.pdf in the Documentation
   folder and icProfileHeader.h in Sample Code\Common\Includes . 0x0411 1041
   (Photoshop 5.0) ICC Untagged Profile. 1 byte that disables any assumed
   profile handling when opening the file. 1 = intentionally untagged. 0x0417
   1047 (Photoshop 6.0) Transparency Index. 2 bytes for the index of transparent
   color, if any. 0x0419 1049 (Photoshop 6.0) Global Altitude. 4 byte entry for
   altitude 0x041D 1053 (Photoshop 6.0) Alpha Identifiers. 4 bytes of length,
   followed by 4 bytes each for every alpha identifier. Get alpha identifier and
   look at its index number, if not 0 abort 0x0421 1057 (Photoshop 6.0) Version
   Info. 4 bytes version, 1 byte hasRealMergedData, Unicode string : writer
   name, Unicode string : reader name, 4 bytes file version. 0x0422 1058
   (Photoshop 7.0) EXIF data 1. See
   http://www.kodak.com/global/plugins/acrobat/en/service/digCam/exifStandard2.pdf
    0x0423 1059 (Photoshop 7.0) EXIF data 3. See
   http://www.kodak.com/global/plugins/acrobat/en/service/digCam/exifStandard2.pdf
    Not sure what 0x0423 is.
*/

#include "stdafx.h"
#include "PSDWrapper.h"
#include "MaxImageDef.h"
#include "Helpers.h"
#include "TJPEGWrapper.h"
#include "ICCProfileTransform.h"
#include "SettingsProvider.h"

#define PSD_HEADER_SIZE 26

// Throw exception if bShouldThrow is true. Setting a breakpoint in here is
// useful for debugging
static inline void ThrowIf(bool bShouldThrow)
{
    if (bShouldThrow)
    {
        throw 1;
    }
}

// Read exactly sz bytes of the file into p
static inline void ReadFromFile(void* dst, HANDLE file, DWORD sz)
{
    unsigned int nNumBytesRead;
    ThrowIf(!::ReadFile(file, dst, sz, (LPDWORD)&nNumBytesRead, NULL) ||
            nNumBytesRead != sz);
}

// Read and return an unsigned 64-bit int from file
static inline unsigned long long ReadUInt64FromFile(HANDLE file)
{
    unsigned long long val;
    ReadFromFile(&val, file, 8);
    return _byteswap_uint64(val);
}

// Read and return an unsigned int from file
static inline unsigned int ReadUIntFromFile(HANDLE file)
{
    unsigned int val;
    ReadFromFile(&val, file, 4);
    return _byteswap_ulong(val);
}

// Read and return an unsigned short from file
static inline unsigned short ReadUShortFromFile(HANDLE file)
{
    unsigned short val;
    ReadFromFile(&val, file, 2);
    return _byteswap_ushort(val);
}

// Read and return an unsigned char from file
static inline unsigned char ReadUCharFromFile(HANDLE file)
{
    unsigned char val;
    ReadFromFile(&val, file, 1);
    return val;
}

// Move file pointer by offset from current position
static inline void SeekFile(HANDLE file, long long offset)
{
    LARGE_INTEGER li;
    li.QuadPart = offset;
    ThrowIf(!::SetFilePointerEx(file, li, NULL, FILE_CURRENT));
}

// Move file pointer to offset from beginning of file
static inline void SeekFileFromStart(HANDLE file, long long offset)
{
    ThrowIf(offset < 0);
    LARGE_INTEGER li;
    li.QuadPart = offset;
    ThrowIf(!::SetFilePointerEx(file, li, NULL, FILE_BEGIN));
}

// Get current position in the file
static inline long long TellFile(HANDLE file)
{
    LARGE_INTEGER zero = {};
    LARGE_INTEGER pos = {};
    ThrowIf(!::SetFilePointerEx(file, zero, &pos, FILE_CURRENT));
    return pos.QuadPart;
}

struct PsdReader::PsdHeader
{
    unsigned short nVersion;
    unsigned short nRealChannels;
    unsigned int nWidth;
    unsigned int nHeight;
    unsigned short nColorMode;
    unsigned short nChannels;
};

struct PsdReader::PsdResources
{
    void* pEXIFData;
    char* pICCProfile;
    unsigned int nICCProfileSize;
    bool bUseAlpha;
};

static bool ReadPsdResourceHeader(HANDLE hFile,
                                  long long nSectionEnd,
                                  unsigned short& nResourceID,
                                  unsigned int& nResourceSize,
                                  long long& nNextResourcePos)
{
    if (TellFile(hFile) + 4 > nSectionEnd)
    {
        return false;
    }
    // Resource block signature
    if (ReadUIntFromFile(hFile) != 0x3842494D)
    {  // "8BIM"
        return false;
    }
    ThrowIf(TellFile(hFile) + 3 > nSectionEnd);

    nResourceID = ReadUShortFromFile(hFile);

    // Skip Pascal string (padded to be even length)
    unsigned char nStringSize = ReadUCharFromFile(hFile);
    long long nPaddedStrLen = (long long)(nStringSize | 1);
    ThrowIf(nPaddedStrLen + 4 > nSectionEnd - TellFile(hFile));
    SeekFile(hFile, nPaddedStrLen);

    nResourceSize = ReadUIntFromFile(hFile);
    long long nResourceDataStart = TellFile(hFile);
    ThrowIf((long long)nResourceSize > nSectionEnd - nResourceDataStart);
    nNextResourcePos =
        nResourceDataStart + (((long long)nResourceSize + 1LL) & ~1LL);
    return true;
}

static void ReadPsdExifResource(HANDLE hFile,
                                unsigned int nResourceSize,
                                void*& pEXIFData)
{
    if (pEXIFData == NULL && nResourceSize >= 8 && nResourceSize < 65526)
    {
        pEXIFData = new (std::nothrow) char[(size_t)nResourceSize + 10];
        if (pEXIFData != NULL)
        {
            memcpy(pEXIFData, "\xFF\xE1\0\0Exif\0\0", 10);
            *((unsigned short*)pEXIFData + 1) =
                _byteswap_ushort((unsigned short)(nResourceSize + 8));
            ReadFromFile((char*)pEXIFData + 10, hFile, nResourceSize);
        }
    }
}

static void DecodePsdRleRow(const unsigned char*& p,
                            const unsigned char* pBufferEnd,
                            unsigned char* pRowDst,
                            const unsigned char* pPixelDataEnd,
                            unsigned int nWidth,
                            unsigned short nChannels,
                            unsigned rchannel)
{
    for (unsigned count = 0; count < nWidth;)
    {
        ThrowIf(p >= pBufferEnd);
        unsigned char c = *p++;

        if (c == 128)
        {
            continue;
        }
        if (c > 128)
        {
            unsigned runLen = 257u - c;
            ThrowIf(runLen > nWidth - count || p >= pBufferEnd);
            unsigned char value = *p++;

            for (unsigned i = count; i < count + runLen; i++)
            {
                unsigned char* pixel =
                    pRowDst + (size_t)i * nChannels + rchannel;
                ThrowIf(pixel >= pPixelDataEnd);
                *pixel = value;
            }
            count += runLen;
        }
        else
        {
            unsigned runLen = (unsigned)c + 1u;
            ThrowIf(runLen > nWidth - count);

            for (unsigned i = count; i < count + runLen; i++)
            {
                ThrowIf(p >= pBufferEnd);
                unsigned char value = *p++;
                unsigned char* pixel =
                    pRowDst + (size_t)i * nChannels + rchannel;
                ThrowIf(pixel >= pPixelDataEnd);
                *pixel = value;
            }
            count += runLen;
        }
    }
}

void PsdReader::ReadPsdHeader(HANDLE hFile,
                              long long nFileSize,
                              PsdHeader& header,
                              bool& bOutOfMemory)
{
    ThrowIf(nFileSize < PSD_HEADER_SIZE || nFileSize > MAX_PSD_FILE_SIZE);

    // Skip file signature
    SeekFile(hFile, 4);

    // Read version: 1 for PSD, 2 for PSB
    header.nVersion = ReadUShortFromFile(hFile);
    ThrowIf(header.nVersion != 1 && header.nVersion != 2);

    // Check reserved bytes
    char pReserved[6];
    ReadFromFile(pReserved, hFile, 6);
    ThrowIf(memcmp(pReserved, "\0\0\0\0\0\0", 6) != 0);

    header.nRealChannels = ReadUShortFromFile(hFile);
    header.nHeight = ReadUIntFromFile(hFile);
    header.nWidth = ReadUIntFromFile(hFile);
    if ((double)header.nHeight * header.nWidth > MAX_IMAGE_PIXELS)
    {
        bOutOfMemory = true;
    }
    ThrowIf(bOutOfMemory ||
            max(header.nHeight, header.nWidth) > MAX_IMAGE_DIMENSION ||
            !min(header.nHeight, header.nWidth));

    // PSD can have bit depths of 1, 2, 4, 8, 16, 32; only 8-bit is supported
    // for now
    unsigned short nBitDepth = ReadUShortFromFile(hFile);
    ThrowIf(nBitDepth != 8);

    // Bitmap = 0; Grayscale = 1; Indexed = 2; RGB = 3; CMYK = 4; Multichannel =
    // 7; Duotone = 8; Lab = 9.
    // TODO: NegateCMYK
    header.nChannels = 0;
    header.nColorMode = ReadUShortFromFile(hFile);
    switch (header.nColorMode)
    {
        case MODE_Grayscale:
        case MODE_Duotone:
            header.nChannels = min(header.nRealChannels, (unsigned short)1);
            break;
        case MODE_Multichannel:
            header.nChannels = min(header.nRealChannels, (unsigned short)3);
            break;
        case MODE_Lab:
        case MODE_RGB:
        case MODE_CMYK:
            header.nChannels = min(header.nRealChannels, (unsigned short)4);
            break;
    }
    if (header.nChannels == 2)
    {
        header.nChannels = 1;
    }
    ThrowIf(header.nChannels != 1 && header.nChannels != 3 &&
            header.nChannels != 4);

    // Skip color mode data
    unsigned int nColorDataSize = ReadUIntFromFile(hFile);
    ThrowIf((long long)nColorDataSize > nFileSize - TellFile(hFile));
    SeekFile(hFile, (long long)nColorDataSize);
}

void PsdReader::ParsePsdResources(HANDLE hFile,
                                  long long nFileSize,
                                  const PsdHeader& header,
                                  PsdResources& resources)
{
    unsigned int nResourceSectionSize = ReadUIntFromFile(hFile);
    long long nResourceSectionStart = TellFile(hFile);
    ThrowIf((long long)nResourceSectionSize >
            nFileSize - nResourceSectionStart);
    long long nResourceSectionEnd =
        nResourceSectionStart + (long long)nResourceSectionSize;

    // This default value should detect alpha channels for PSDs created by
    // programs which don't save alpha identifiers (e.g. Krita, GIMP)
    resources.bUseAlpha = (header.nChannels == 4);

    unsigned short nResourceID = 0;
    unsigned int nResourceSize = 0;
    long long nNextResourcePos = 0;
    while (ReadPsdResourceHeader(hFile, nResourceSectionEnd, nResourceID,
                                 nResourceSize, nNextResourcePos))
    {
        switch (nResourceID)
        {
            case 0x040F:  // ICC Profile
                if (resources.pICCProfile == NULL &&
                    header.nColorMode == MODE_RGB && nResourceSize > 0)
                {
                    resources.pICCProfile =
                        new (std::nothrow) char[nResourceSize];
                    if (resources.pICCProfile != NULL)
                    {
                        ReadFromFile(resources.pICCProfile, hFile,
                                     nResourceSize);
                        resources.nICCProfileSize = nResourceSize;
                    }
                }
                break;
            case 0x041D:  // Alpha Identifiers
                if (resources.bUseAlpha)
                {
                    resources.bUseAlpha = false;
                    for (unsigned int i = 0; i < nResourceSize / 4; i++)
                    {
                        if (ReadUIntFromFile(hFile) == 0)
                        {
                            resources.bUseAlpha = true;
                            break;
                        }
                    }
                }
                break;
            case 0x0421:  // Version Info
                if (nResourceSize >= 5)
                {
                    ReadUIntFromFile(hFile);
                    // See https://exiftool.org/forum/index.php?topic=12897.0
                    ThrowIf(!ReadUCharFromFile(hFile));
                }
                break;
            case 0x0422:  // EXIF data 1
            case 0x0423:  // EXIF data 3
                ReadPsdExifResource(hFile, nResourceSize, resources.pEXIFData);
                break;
        }

        if (nNextResourcePos >= nResourceSectionEnd)
        {
            break;
        }
        SeekFileFromStart(hFile, nNextResourcePos);
    }

    // Jump to end of resource section
    SeekFileFromStart(hFile, nResourceSectionEnd);
}

void PsdReader::SkipPsdLayersAndMasks(HANDLE hFile,
                                      long long nFileSize,
                                      unsigned short nVersion,
                                      bool& bUseAlpha)
{
    unsigned long long nLayerSize =
        (nVersion == 2) ? ReadUInt64FromFile(hFile)
                        : (unsigned long long)ReadUIntFromFile(hFile);
    long long nLayerStart = TellFile(hFile);
    ThrowIf(nLayerSize > (unsigned long long)(nFileSize - nLayerStart));

    unsigned long long nLayerSizeBytes = (unsigned long long)(4 * nVersion);
    if (nLayerSize >= nLayerSizeBytes + 2)
    {
        SeekFile(hFile, (long long)nLayerSizeBytes);
        short nLayerCount = (short)ReadUShortFromFile(hFile);
        bUseAlpha = bUseAlpha && (nLayerCount <= 0);
    }
    SeekFileFromStart(hFile, nLayerStart + (long long)nLayerSize);
}

void* PsdReader::PreparePsdColorTransform(PsdHeader& header,
                                          const PsdResources& resources)
{
    if (!resources.bUseAlpha && header.nColorMode != MODE_CMYK)
    {
        header.nChannels = min(header.nChannels, (unsigned short)3);
    }
    if (header.nChannels != 3 && header.nChannels != 4)
    {
        return NULL;
    }
    if (header.nColorMode == MODE_Lab)
    {
        void* transform = ICCProfileTransform::CreateLabTransform(
            header.nChannels == 4 ? ICCProfileTransform::FORMAT_LabA
                                  : ICCProfileTransform::FORMAT_Lab);
        if (transform == NULL)
        {
            // If we can't convert Lab to sRGB then just use the Lightness
            // channel as grayscale
            header.nChannels = min(header.nChannels, (unsigned short)1);
        }
        return transform;
    }
    if (header.nColorMode == MODE_RGB)
    {
        return ICCProfileTransform::CreateTransform(
            resources.pICCProfile, resources.nICCProfileSize,
            header.nChannels == 4 ? ICCProfileTransform::FORMAT_BGRA
                                  : ICCProfileTransform::FORMAT_BGR);
    }
    return NULL;
}

void PsdReader::DecodePsdRleChannel(const char* pBuffer,
                                    const unsigned char* pBufferEnd,
                                    size_t nTableBytes,
                                    const PsdHeader& header,
                                    unsigned channel,
                                    unsigned rchannel,
                                    const unsigned char*& pOffset,
                                    unsigned char* pPixelData,
                                    const unsigned char* pPixelDataEnd,
                                    size_t nRowSize)
{
    size_t nEntrySize = (header.nVersion == 2) ? 4 : 2;
    for (unsigned row = 0; row < header.nHeight; row++)
    {
        const unsigned char* p = pOffset;
        unsigned char* pRowDst = pPixelData + (size_t)row * nRowSize;
        DecodePsdRleRow(p, pBufferEnd, pRowDst, pPixelDataEnd, header.nWidth,
                        header.nChannels, rchannel);

        size_t nTableEntryOffset =
            ((size_t)channel * (size_t)header.nHeight + (size_t)row) *
            nEntrySize;
        ThrowIf(nTableEntryOffset + nEntrySize > nTableBytes);
        size_t nLineBytes =
            (header.nVersion == 2)
                ? (size_t)_byteswap_ulong(
                      *(const unsigned int*)(pBuffer + nTableEntryOffset))
                : (size_t)_byteswap_ushort(
                      *(const unsigned short*)(pBuffer + nTableEntryOffset));
        ThrowIf(nLineBytes > (size_t)(pBufferEnd - pOffset));
        pOffset += nLineBytes;
#ifdef DEBUG
        if (p != pOffset)
        {
            WCHAR buf[100];
            swprintf(
                buf, _countof(buf),
                L"Misaligned scan line bytes (%+td) for channel %u row %u\n",
                p - pOffset, channel, row);
            ::OutputDebugString(buf);
        }
#endif
    }
}

void PsdReader::DecodePsdImageData(const char* pBuffer,
                                   unsigned int nImageDataSize,
                                   unsigned short nCompressionMethod,
                                   const PsdHeader& header,
                                   unsigned char* pPixelData,
                                   size_t nPixelDataSize,
                                   size_t nRowSize)
{
    // TODO: non-8bit, better non-RGB support
    // non-8bit must first be decompressed as arbitrary data
    // TODO: continue next row at end of row bytes (to support corrupt images)
    const unsigned char* p = (const unsigned char*)pBuffer;
    const unsigned char* pBufferEnd =
        (const unsigned char*)pBuffer + nImageDataSize;
    const unsigned char* pPixelDataEnd = pPixelData + nPixelDataSize;

    if (nCompressionMethod == COMPRESSION_RLE)
    {
        unsigned long long nTableBytes64 =
            (unsigned long long)header.nHeight *
            (unsigned long long)header.nRealChannels * 2ULL *
            (unsigned long long)header.nVersion;
        ThrowIf(nTableBytes64 > nImageDataSize);
        size_t nTableBytes = (size_t)nTableBytes64;
        const unsigned char* pOffset = p + nTableBytes;
        for (unsigned channel = 0; channel < header.nChannels; channel++)
        {
            unsigned rchannel =
                (header.nColorMode == MODE_Lab)
                    ? channel
                    : ((header.nChannels == 1)
                           ? 0u
                           : (channel < 3 ? 2u - channel : channel));
            DecodePsdRleChannel(pBuffer, pBufferEnd, nTableBytes, header,
                                channel, rchannel, pOffset, pPixelData,
                                pPixelDataEnd, nRowSize);
        }
        return;
    }

    for (unsigned channel = 0; channel < header.nChannels; channel++)
    {
        unsigned rchannel =
            (header.nColorMode == MODE_Lab)
                ? channel
                : ((header.nChannels == 1)
                       ? 0u
                       : (channel < 3 ? 2u - channel : channel));
        for (unsigned row = 0; row < header.nHeight; row++)
        {
            unsigned char* pRowDst = pPixelData + (size_t)row * nRowSize;
            for (unsigned count = 0; count < header.nWidth; count++)
            {
                ThrowIf(p >= pBufferEnd);
                unsigned char* pixel =
                    pRowDst + (size_t)count * header.nChannels + rchannel;
                ThrowIf(pixel >= pPixelDataEnd);
                *pixel = *p++;
            }
        }
    }
}

uint8* PsdReader::ComposePsdPixels(const PsdHeader& header,
                                   void* pPixelData,
                                   size_t nRowSize,
                                   void* transform)
{
    ICCProfileTransform::DoTransform(transform, pPixelData, pPixelData,
                                     header.nWidth, header.nHeight,
                                     (unsigned int)nRowSize);

    if (header.nChannels == 4)
    {
        if (header.nColorMode == MODE_CMYK)
        {
            uint32* pImage32 = (uint32*)pPixelData;
            size_t nTotalPixels =
                (size_t)header.nWidth * (size_t)header.nHeight;
            for (size_t i = 0; i < nTotalPixels; i++)
            {
                pImage32[i] = Helpers::AlphaBlendBackground(pImage32[i], 0);
            }
            return NULL;
        }
        return CJPEGImage::ExtractStraightAlphaAndBlend(
            pPixelData, header.nWidth, header.nHeight,
            CSettingsProvider::This().ColorTransparency());
    }
    return NULL;
}

CJPEGImage* PsdReader::ReadImage(LPCWSTR strFileName, bool& bOutOfMemory)
{
    HANDLE hFile = ::CreateFile(strFileName, GENERIC_READ, FILE_SHARE_READ,
                                NULL, OPEN_EXISTING, 0, NULL);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        return NULL;
    }
    char* pBuffer = NULL;
    void* pPixelData = NULL;
    PsdResources resources = {};
    void* transform = NULL;
    CJPEGImage* Image = NULL;
    try
    {
        long long nFileSize = Helpers::GetFileSize(hFile);
        PsdHeader header = {};
        ReadPsdHeader(hFile, nFileSize, header, bOutOfMemory);
        ParsePsdResources(hFile, nFileSize, header, resources);
        SkipPsdLayersAndMasks(hFile, nFileSize, header.nVersion,
                              resources.bUseAlpha);

        // Compression. 0 = Raw Data, 1 = RLE compressed, 2 = ZIP without
        // prediction, 3 = ZIP with prediction.
        unsigned short nCompressionMethod = ReadUShortFromFile(hFile);
        ThrowIf(nCompressionMethod != COMPRESSION_RLE &&
                nCompressionMethod != COMPRESSION_None);

        long long nRemaining = nFileSize - TellFile(hFile);
        ThrowIf(nRemaining < 0);
        unsigned int nImageDataSize = (unsigned int)nRemaining;
        pBuffer = new (std::nothrow) char[nImageDataSize];
        if (pBuffer == NULL)
        {
            bOutOfMemory = true;
            ThrowIf(true);
        }
        ReadFromFile(pBuffer, hFile, nImageDataSize);

        transform = PreparePsdColorTransform(header, resources);

        size_t nRowSize =
            (size_t)Helpers::DoPadding(header.nWidth * header.nChannels, 4);
        size_t nPixelDataSize = nRowSize * (size_t)header.nHeight;
        pPixelData = new (std::nothrow) char[nPixelDataSize];
        if (pPixelData == NULL)
        {
            bOutOfMemory = true;
            ThrowIf(true);
        }

        DecodePsdImageData(pBuffer, nImageDataSize, nCompressionMethod, header,
                           (unsigned char*)pPixelData, nPixelDataSize,
                           nRowSize);
        uint8* pStraightBGRA =
            ComposePsdPixels(header, pPixelData, nRowSize, transform);

        Image = new CJPEGImage(header.nWidth, header.nHeight, pPixelData,
                               resources.pEXIFData, header.nChannels, 0, IF_PSD,
                               false, 0, 1, 0);
        Image->SetOrigStraightBGRA(pStraightBGRA);
    }
    catch (...)
    {
        delete Image;
        Image = NULL;
    }
    ::CloseHandle(hFile);
    if (Image == NULL)
    {
        delete[] (char*)pPixelData;
    }
    delete[] pBuffer;
    delete[] (char*)resources.pEXIFData;
    delete[] resources.pICCProfile;
    ICCProfileTransform::DeleteTransform(transform);
    return Image;
};

CJPEGImage* PsdReader::ReadThumb(LPCWSTR strFileName, bool& bOutOfMemory)
{
    HANDLE hFile = ::CreateFile(strFileName, GENERIC_READ, FILE_SHARE_READ,
                                NULL, OPEN_EXISTING, 0, NULL);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        return NULL;
    }
    char* pBuffer = NULL;
    void* pPixelData = NULL;
    void* pEXIFData = NULL;
    CJPEGImage* Image = NULL;
    int nWidth = 0, nHeight = 0, nChannels = 0;
    int nJpegSize = 0;
    TJSAMP eChromoSubSampling = (TJSAMP)0;

    try
    {
        long long nFileSize = Helpers::GetFileSize(hFile);
        ThrowIf(nFileSize < PSD_HEADER_SIZE || nFileSize > MAX_PSD_FILE_SIZE);

        // Skip file header
        SeekFile(hFile, PSD_HEADER_SIZE);

        // Skip color mode data
        unsigned int nColorDataSize = ReadUIntFromFile(hFile);
        ThrowIf((long long)nColorDataSize > nFileSize - TellFile(hFile));
        SeekFile(hFile, (long long)nColorDataSize);

        // Read resource section size
        unsigned int nResourceSectionSize = ReadUIntFromFile(hFile);
        long long nResourceSectionStart = TellFile(hFile);
        ThrowIf((long long)nResourceSectionSize >
                nFileSize - nResourceSectionStart);
        long long nResourceSectionEnd =
            nResourceSectionStart + (long long)nResourceSectionSize;

        unsigned short nResourceID = 0;
        unsigned int nResourceSize = 0;
        long long nNextResourcePos = 0;
        while (ReadPsdResourceHeader(hFile, nResourceSectionEnd, nResourceID,
                                     nResourceSize, nNextResourcePos))
        {
            switch (nResourceID)
            {
                case 0x0409:  // Thumbnail resource (Photoshop 4.0)
                case 0x040C:  // Thumbnail resource (Photoshop 5.0, supersedes
                              // 0x0409)
                    if (nResourceSize <= 28 ||
                        (nResourceSize - 28) > MAX_JPEG_FILE_SIZE)
                    {
                        bOutOfMemory =
                            (nResourceSize > 28 &&
                             (nResourceSize - 28) > MAX_JPEG_FILE_SIZE);
                        ThrowIf(true);
                    }

                    // Free any previously decoded thumbnail resource (e.g.
                    // 0x040C superseding 0x0409 or duplicate block)
                    delete[] (unsigned char*)pPixelData;
                    pPixelData = NULL;
                    delete[] pBuffer;
                    pBuffer = NULL;

                    // Skip thumbnail resource header
                    SeekFile(hFile, 28);

                    // Read embedded JPEG thumbnail
                    nJpegSize = (int)(nResourceSize - 28);
                    pBuffer = new (std::nothrow) char[nJpegSize];
                    if (pBuffer == NULL)
                    {
                        bOutOfMemory = true;
                        ThrowIf(true);
                    }
                    ReadFromFile(pBuffer, hFile, (DWORD)nJpegSize);
                    pPixelData = TurboJpeg::ReadImage(
                        nWidth, nHeight, nChannels, eChromoSubSampling,
                        bOutOfMemory, pBuffer, nJpegSize);
                    break;

                case 0x0422:  // EXIF data 1
                case 0x0423:  // EXIF data 3
                    ReadPsdExifResource(hFile, nResourceSize, pEXIFData);
                    break;
            }

            if (nNextResourcePos >= nResourceSectionEnd)
            {
                break;
            }
            SeekFileFromStart(hFile, nNextResourcePos);
        }

        if (pPixelData != NULL)
        {
            Image = new CJPEGImage(
                nWidth, nHeight, pPixelData, pEXIFData, nChannels,
                Helpers::CalculateJPEGFileHash(pBuffer, nJpegSize),
                IF_JPEG_Embedded, false, 0, 1, 0);
            Image->SetJPEGComment(Helpers::GetJPEGComment(pBuffer, nJpegSize));
            Image->SetJPEGChromoSampling(eChromoSubSampling);
        }
    }
    catch (...)
    {
        delete Image;
        Image = NULL;
    }
    ::CloseHandle(hFile);
    if (Image == NULL)
    {
        delete[] (unsigned char*)pPixelData;
    }
    delete[] (char*)pEXIFData;
    delete[] pBuffer;
    return Image;
}
