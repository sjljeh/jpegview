#pragma once

#include "JPEGImage.h"

class PsdReader
{
public:
    // Returns image from PSD file
    static CJPEGImage* ReadImage(LPCWSTR strFileName, bool& bOutOfMemory);

    // Returns embedded JPEG thumbnail from PSD file
    static CJPEGImage* ReadThumb(LPCWSTR strFileName, bool& bOutOfMemory);

private:
    enum ColorMode
    {
        MODE_Bitmap = 0,
        MODE_Grayscale = 1,
        MODE_Indexed = 2,
        MODE_RGB = 3,
        MODE_CMYK = 4,
        MODE_Multichannel = 7,
        MODE_Duotone = 8,
        MODE_Lab = 9,
    };

    enum CompressionMode
    {
        COMPRESSION_None = 0,
        COMPRESSION_RLE = 1,
        COMPRESSION_ZipWithoutPrediction = 2,
        COMPRESSION_ZipWithPrediction = 3,
    };

    struct PsdHeader;
    struct PsdResources;

    static void ReadPsdHeader(HANDLE hFile,
                              long long nFileSize,
                              PsdHeader& header,
                              bool& bOutOfMemory);
    static void ParsePsdResources(HANDLE hFile,
                                  long long nFileSize,
                                  const PsdHeader& header,
                                  PsdResources& resources);
    static void SkipPsdLayersAndMasks(HANDLE hFile,
                                      long long nFileSize,
                                      unsigned short nVersion,
                                      bool& bUseAlpha);
    static void* PreparePsdColorTransform(PsdHeader& header,
                                          const PsdResources& resources);
    static void DecodePsdRleChannel(const char* pBuffer,
                                    const unsigned char* pBufferEnd,
                                    size_t nTableBytes,
                                    const PsdHeader& header,
                                    unsigned channel,
                                    unsigned rchannel,
                                    const unsigned char*& pOffset,
                                    unsigned char* pPixelData,
                                    const unsigned char* pPixelDataEnd,
                                    size_t nRowSize);
    static void DecodePsdImageData(const char* pBuffer,
                                   unsigned int nImageDataSize,
                                   unsigned short nCompressionMethod,
                                   const PsdHeader& header,
                                   unsigned char* pPixelData,
                                   size_t nPixelDataSize,
                                   size_t nRowSize);
    static uint8* ComposePsdPixels(const PsdHeader& header,
                                   void* pPixelData,
                                   size_t nRowSize,
                                   void* transform);
};
