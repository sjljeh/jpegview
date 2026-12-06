#pragma once

class Jp2Reader
{
public:
    // Decode JPEG 2000 image (.jp2, .j2k, .j2c, .jpc, .jpf, .jpx) from memory
    // buffer into 4-byte-row-aligned BGR (nchannels == 3) or BGRA
    // (nchannels == 4, alpha pre-blended onto ColorTransparency) pixel buffer.
    // Returns pixel buffer allocated with new[] uint8 (caller owns it) or NULL.
    static void* ReadImage(int& width,
                           int& height,
                           int& nchannels,
                           bool& outOfMemory,
                           const void* buffer,
                           size_t sizebytes);
};
