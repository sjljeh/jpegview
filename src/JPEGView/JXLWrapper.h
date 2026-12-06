
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

struct JxlEncodeOptions
{
    int quality = 90;            // 0..100 (100 implies mathematically lossless)
    int effort = 7;              // 1..10 (libjxl effort level, default 7)
    bool lossless = false;       // force mathematically lossless encoding
    int decodingSpeed = 0;       // 0..4 (0=slowest/best density, 4=fastest)
    int modularMode = -1;        // -1=auto, 0=VarDCT, 1=Modular
    bool progressiveAC = false;  // progressive AC encoding
    int epf = -1;                // -1=auto, 0..3 edge-preserving filter
    int gaborish = -1;           // -1=auto, 0=off, 1=on
    int brotliEffort = 9;        // 0..11 metadata box compression effort
    bool keepInvisible = false;  // preserve RGB under alpha == 0
    bool flipVertical = false;   // true for bottom-up DIB, false for top-down
    size_t strideBytes =
        0;  // 0 = default (4-byte padded for 3ch, width*4 for 4ch)
    const uint8_t* exifData =
        NULL;  // raw TIFF EXIF bytes (without APP1/offset)
    size_t exifSize = 0;
    const uint8_t* iccProfile =
        NULL;  // optional ICC profile bytes (NULL = sRGB)
    size_t iccProfileSize = 0;
};

class JxlReader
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
        void*& exif,           // Pointer to Exif data (must be freed by caller)
        bool& outOfMemory,     // set to true when no memory to read image
        const void* buffer,    // memory address containing jxl compressed data.
        int sizebytes,         // size of jxl compressed data
        int frame_index = 0);  // zero-based frame index for animated jxl

    static void DeleteCache();

    // Encodes a 24bpp BGR (nChannels == 3) or 32bpp BGRA (nChannels == 4) DIB
    // into a JPEG XL byte stream.
    static bool EncodeImage(const void* pPixels,
                            int width,
                            int height,
                            int nChannels,
                            const JxlEncodeOptions& options,
                            std::vector<uint8_t>& outEncoded);

    // Maps quality (0..100) to libjxl Butteraugli distance.
    static float DistanceFromQuality(int quality);

private:
    struct jxl_cache;
    static jxl_cache cache;
    static bool DecodeJpegXlOneShot(const uint8_t* jxl,
                                    size_t size,
                                    std::vector<uint8_t>* pixels,
                                    int& xsize,
                                    int& ysize,
                                    bool& have_animation,
                                    int& frame_count,
                                    int& frame_time,
                                    std::vector<uint8_t>* icc_profile,
                                    bool& outOfMemory);
    static bool InitDecoder(const uint8_t* jxl, size_t size, bool& outOfMemory);
    static int CountAnimationFrames(const uint8_t* jxl, size_t size);
    static bool HandleBasicInfo(bool& outOfMemory);
    static void HandleColorEncoding(std::vector<uint8_t>* icc_profile);
    static void HandleFrameHeader(int& frame_time);
    static bool HandleNeedImageOutBuffer(std::vector<uint8_t>* pixels);
    static void FinishExifBox(bool& reading_exif);
    static bool HandleBoxStart(bool& reading_exif, bool& exif_too_large);
    static bool HandleBoxNeedMoreOutput(bool& reading_exif,
                                        bool& exif_too_large);
    static void HandleFullImage(bool& reading_exif,
                                int& xsize,
                                int& ysize,
                                bool& have_animation,
                                int& frame_count);
    static bool HandleDecodeSuccess(bool& reading_exif, bool& loop_check);
};
