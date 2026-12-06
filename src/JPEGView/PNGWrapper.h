
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

struct PngEncodeOptions
{
    int compressionLevel = 6;  // 0..9 (zlib compression level)
    int filterMask = -1;       // -1 = PNG_ALL_FILTERS, or PNG_FILTER_* bitmask
    int zlibStrategy = 0;  // 0=Default, 1=Filtered, 2=Huffman, 3=RLE, 4=Fixed
    bool interlaced = false;  // true = Adam7 interlacing
    size_t strideBytes = 0;   // 0 = default (4-byte padded 3ch, width*4 4ch)
    const uint8_t* exifData = NULL;  // raw TIFF EXIF bytes (no APP1/Exif\0\0)
    size_t exifSize = 0;
};

class PngReader
{
public:
    // Returns data in 4 byte BGRA
    static void* ReadImage(
        int& width,            // width of the image loaded.
        int& height,           // height of the image loaded.
        int& bpp,              // BYTES (not bits) PER PIXEL.
        bool& has_animation,   // if the image is animated
        int& frame_count,      // number of frames
        int& frame_time,       // frame duration in milliseconds
        void*& exif_chunk,     // Pointer to Exif data (must be freed by caller)
        bool& outOfMemory,     // set to true when no memory to read image
        void* buffer,          // memory address containing png compressed data.
        size_t sizebytes,      // size of png compressed data
        int frame_index = 0);  // zero-based frame index for APNG

    static void DeleteCache();

    // Returns true if PNG is unsupported by GDI+
    static bool MustUseLibpng(const void* buffer, size_t sizebytes);

    // Get EXIF Block
    static void* GetEXIFBlock(void* buffer, size_t sizebytes);

    // Encodes a top-down 24bpp BGR (nChannels == 3) or 32bpp BGRA
    // (nChannels == 4) pixel buffer into a PNG byte stream via libpng.
    static bool EncodeImage(const void* pPixels,
                            int width,
                            int height,
                            int nChannels,
                            const PngEncodeOptions& options,
                            std::vector<uint8_t>& outEncoded);

private:
    struct png_cache;
    static png_cache cache;
    static bool BeginReading(void* buffer, size_t sizebytes, bool& outOfMemory);
    static bool ReadNextFrame(void** exif_chunk,
                              unsigned int* exif_size,
                              unsigned char** out_pixels);
    static void DeleteCacheInternal(bool free_buffer);
};
