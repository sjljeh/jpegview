
#pragma once

#include <vector>

class JxlReader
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
        const void* buffer,   // memory address containing jxl compressed data.
        int sizebytes);       // size of jxl compressed data

    static void DeleteCache();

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
