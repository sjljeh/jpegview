
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

struct WebpEncodeOptions
{
    int mode = 0;           // 0 = lossy, 1 = lossless, 2 = near-lossless
    int quality = 85;       // 0..100
    int nearLossless = 60;  // 0..100 (only used when mode == 2)
    int method = 4;         // 0..6 (compression effort)
    int preset = 0;  // 0=Default,1=Picture,2=Photo,3=Drawing,4=Icon,5=Text
    int alphaQuality = 100;   // 0..100 (lossy mode with alpha)
    int snsStrength = 50;     // 0..100
    int filterStrength = 60;  // 0..100
    bool autofilter = false;
    int passes = 1;  // 1..10
    bool sharpYUV = false;
    bool exact = false;  // preserve RGB under alpha == 0
};

class WebpReaderWriter
{
public:
    // Returns data in 4 byte BGRA
    static void* ReadImage(
        int& width,           // width of the image loaded.
        int& height,          // height of the image loaded.
        int& bpp,             // BYTES (not bits) PER PIXEL.
        bool& has_animation,  // if the image is animated
        int& frame_count,     // number of frames
        int& frame_time,      // frame duration in milliseconds
        void*& exif,          // Pointer to Exif data (must be freed by caller)
        bool& outOfMemory,    // set to true when no memory to read image
        const void* buffer,   // memory address containing webp compressed data.
        int sizebytes,        // size of webp compressed data
        int frame_index = 0);  // zero-based frame index for animated webp

    static void DeleteCache();

    // Compress image data into WEBP stream, returns compressed data.
    static void* Compress(
        const void*
            buffer,   // address of image in memory, format must be 3 bytes per
                      // pixel BRGBGR with padding to 4 byte boundary
        int width,    // width of image in pixels
        int height,   // height of image in pixels.
        size_t& len,  // returns length of compressed data
        int quality,  // image quality as a percentage (ignored if lossless)
        bool lossless);  // use lossless compression if true

    // Full-featured WebP encoder supporting 3ch BGR and 4ch BGRA + WebPConfig.
    static bool EncodeImage(const void* buffer,
                            int width,
                            int height,
                            int nChannels,
                            size_t strideBytes,
                            const WebpEncodeOptions& options,
                            std::vector<uint8_t>& outEncoded);

    static void FreeMemory(void* pointer);

private:
    struct webp_cache;
    static webp_cache cache;
};
