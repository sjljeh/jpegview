#pragma once

class CJPEGImage;

// Reader for Windows icon (.ico) and cursor (.cur) container files.
// Supports multi-frame containers with PNG-compressed and BMP DIB
// (1/4/8/16/24/32 bpp) entries, alpha channels, and 1-bit AND masks.
class CReaderICO
{
public:
    // Reads frame nFrameIndex (0-based, ordered largest/highest-bpp first)
    // from an .ico or .cur file. backgroundColor is used for blending
    // transparent regions. Returns NULL on error.
    static CJPEGImage* ReadIcoImage(LPCWSTR strFileName,
                                    int nFrameIndex,
                                    COLORREF backgroundColor,
                                    bool& bOutOfMemory);

private:
    CReaderICO(void);
};
