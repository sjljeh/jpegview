#pragma once

#include "ExportOptions.h"
#include "ProcessParams.h"
#include <cstdint>
#include <vector>

class CJPEGImage;

// Class that enables to save / export a processed image to one of the supported
// file formats.
class CSaveImage
{
public:
    // Save processed image to file using legacy Quick Export parameters.
    static bool SaveImage(LPCWSTR sFileName,
                          CJPEGImage* pImage,
                          const CImageProcessingParams& procParams,
                          EProcessingFlags eFlags,
                          bool bFullSize,
                          bool bUseLosslessWEBP,
                          bool bCreateParameterDBEntry = true,
                          bool bUseLosslessJXL = false);

    // Saves processed image in current window size as displayed on screen.
    static bool SaveImage(LPCWSTR sFileName,
                          CJPEGImage* pImage,
                          bool bUseLosslessWEBP,
                          bool bUseLosslessJXL = false);

    // Save processed image to file using full CExportOptions.
    static bool SaveImage(LPCWSTR sFileName,
                          CJPEGImage* pImage,
                          const CImageProcessingParams& procParams,
                          EProcessingFlags eFlags,
                          const CExportOptions& options);

    // Prepares an immutable pixel + metadata snapshot from pImage according to
    // the generic export options (scope, resize, processing, alpha).
    static bool PrepareExportImage(CJPEGImage* pImage,
                                   const CImageProcessingParams& procParams,
                                   EProcessingFlags eFlags,
                                   const CExportOptions& options,
                                   CPreparedExportImage& outPrepared);

    // Encodes a prepared export image into an in-memory file buffer according
    // to options. Completely thread-safe (does not touch CJPEGImage).
    static bool EncodePreparedToBuffer(const CPreparedExportImage& prepared,
                                       const CExportOptions& options,
                                       std::vector<uint8_t>& outEncoded);

    // Writes an already-encoded image buffer atomically to disk and optionally
    // creates a ParameterDB entry.
    static bool WriteEncodedToFile(LPCWSTR sFileName,
                                   const std::vector<uint8_t>& encoded,
                                   const CPreparedExportImage& prepared,
                                   EProcessingFlags eFlags,
                                   const CExportOptions& options);

private:
    CSaveImage(void);
};
