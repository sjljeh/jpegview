#pragma once

class CJPEGImage;

// Native reader for DirectDraw Surface (.dds) texture files
class CReaderDDS
{
public:
    // Returns NULL in case of errors. backgroundColor is used for blending
    // transparent parts of the image. Multi-frame DDS files (cubemaps,
    // texture arrays, 3D volume textures) expose each face/slice at mip 0
    // via nFrameIndex.
    static CJPEGImage* ReadDdsImage(LPCWSTR strFileName,
                                    int nFrameIndex,
                                    COLORREF backgroundColor,
                                    bool& bOutOfMemory);

private:
    CReaderDDS(void);
};
