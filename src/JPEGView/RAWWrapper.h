#pragma once

#include "JPEGImage.h"

class RawReader
{
public:
    static CJPEGImage* ReadImage(LPCWSTR strFileName,
                                 bool& bOutOfMemory,
                                 bool bGetThumb);
};
