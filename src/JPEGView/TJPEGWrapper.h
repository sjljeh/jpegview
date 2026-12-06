
#pragma once

#include <turbojpeg.h>

struct JpegEncodeOptions
{
    int quality = 75;  // 1..100
    TJSAMP chromoSubsampling = TJSAMP_420;
    bool progressive = false;
    bool optimizeHuffman = false;
    bool arithmetic = false;
    bool fastDCT = false;
    int densityUnits = 0;  // 0=none, 1=dpi, 2=dpcm
    int xDensity = 1;
    int yDensity = 1;
};

class TurboJpeg
{
public:
    // Estimates the equivalent IJG/libjpeg quality (1..100) from the JPEG
    // bitstream's DQT quantization tables. Returns -1 if unavailable or
    // invalid.
    static int EstimateQuality(const void* buffer, int sizebytes);

    // Returns data in the form BGRBGR**********BGR000 where the zeros are
    // padding to 4 byte boundary
    static void* ReadImage(
        int& width,                 // width of the image loaded.
        int& height,                // height of the image loaded.
        int& bpp,                   // BYTES (not bits) PER PIXEL.
        TJSAMP& chromoSubsampling,  // chromo subsampling of image
        bool& outOfMemory,          // set to true when no memory to read image
        const void* buffer,  // memory address containing jpeg compressed data.
        int sizebytes,       // size of jpeg compressed data.
        int* pDensityUnits =
            NULL,  // optional JFIF density units (0=none, 1=dpi, 2=dpcm)
        int* pXDensity = NULL,  // optional JFIF horizontal density
        int* pYDensity = NULL,  // optional JFIF vertical density
        int* pQuality = NULL);  // optional estimated input JPEG quality
                                // (1..100, -1 if unknown)

    // Compress image data into JPEG stream, returns compressed data.
    // The returned buffer must be freed with Free()!
    static void* Compress(
        const void*
            buffer,  // address of image in memory, format must be 3 bytes per
                     // pixel BRGBGR with padding to 4 byte boundary
        int width,   // width of image in pixels
        int height,  // height of image in pixels.
        int& len,    // returns length of compressed data
        bool& outOfMemory,     // returns if out of memory
        int quality = 75,      // image quality as a percentage
        int densityUnits = 0,  // JFIF density units (0=none, 1=dpi, 2=dpcm)
        int xDensity = 1,      // JFIF horizontal density
        int yDensity = 1,      // JFIF vertical density
        TJSAMP chromoSubsampling = TJSAMP_420);  // chroma subsampling

    static void* Compress(const void* buffer,
                          int width,
                          int height,
                          int& len,
                          bool& outOfMemory,
                          const JpegEncodeOptions& options);

    // Free buffer allocated by Compress
    static void Free(void* buffer);
};
