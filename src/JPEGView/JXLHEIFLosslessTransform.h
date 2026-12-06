#pragma once

#include "JPEGLosslessTransform.h"

// Performs lossless orientation transformations (rotate 90/180/270 and
// mirror H/V) for JPEG XL (.jxl) and HEIC/HEIF (.heic/.heif/.hif) files
// without re-encoding image pixel data.
class CJXLHEIFLosslessTransform
{
public:
    // Performs a lossless JXL transformation by updating the codestream
    // orientation metadata (and uncompressed Exif box orientation if present),
    // preserving all frames, color profiles, animations, and container boxes.
    // Input and output paths may be identical; writes atomically via a sibling
    // temp file and preserves the file's last-write timestamp.
    static CJPEGLosslessTransform::EResult PerformJXLTransformation(
        LPCWSTR sInputFile,
        LPCWSTR sOutputFile,
        CJPEGLosslessTransform::ETransformation transformation);

    // Performs a lossless HEIC/HEIF transformation by composing and updating
    // ISO BMFF 'irot'/'imir' item properties (or compact 'mini' box
    // orientation) while preserving 'mdat' and all other boxes byte-for-byte.
    // Input and output paths may be identical; writes atomically via a sibling
    // temp file and preserves the file's last-write timestamp.
    static CJPEGLosslessTransform::EResult PerformHEIFTransformation(
        LPCWSTR sInputFile,
        LPCWSTR sOutputFile,
        CJPEGLosslessTransform::ETransformation transformation);
};
