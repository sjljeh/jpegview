#pragma once

#include "ProcessParams.h"
#include "ResizeFilter.h"
#include <turbojpeg.h>
#include <cstdint>
#include <vector>

class CJPEGImage;

enum EExportFormat
{
    EF_JPEG = 0,
    EF_PNG = 1,
    EF_WEBP = 2,
    EF_JXL = 3,
    EF_TIFF = 4,
    EF_BMP = 5,
    EF_QOI = 6,
    EF_Count = 7
};

enum EExportScope
{
    ES_FullSize = 0,
    ES_ScreenView = 1,
    ES_CustomSize = 2
};

// Complete set of generic and codec-specific export parameters shared by both
// Quick Export and the Export Wizard.
struct CExportOptions
{
    // --- Generic options ---
    EExportFormat Format;
    EExportScope Scope;
    int CustomWidth;
    int CustomHeight;
    bool LockAspectRatio;
    EResizeFilter ResizeFilter;
    bool ApplyProcessing;
    bool PreserveAlpha;
    int FlattenBgMode;        // 0 = Viewer BG, 1 = Black, 2 = White
    COLORREF FlattenBgColor;  // Resolved RGB color when flattening alpha
    bool KeepEXIF;
    bool StripGPS;
    bool UpdateEXIFThumbnail;
    bool KeepComment;
    bool CreateParamDBEntry;

    // --- JPEG (libjpeg-turbo) ---
    int JpegQuality;             // 1..100
    bool JpegMatchInputQuality;  // Match estimated input JPEG
                                 // quality/subsampling
    TJSAMP JpegSubsampling;      // 420, 422, 444, 440, 411, GRAY
    bool JpegProgressive;        // Progressive scan
    bool JpegOptimizeHuffman;    // Optimize Huffman tables
    bool JpegArithmetic;         // Arithmetic coding
    bool JpegFastDCT;            // Fast (less accurate) DCT
    bool JpegKeepJFIFDensity;    // Preserve JFIF DPI/density header

    // --- PNG (libpng) ---
    int PngCompressionLevel;  // 0..9 (default 6)
    int PngFilterMode;        // 0=All, 1=None, 2=Sub, 3=Up, 4=Avg, 5=Paeth
    int PngZlibStrategy;  // 0=Default, 1=Filtered, 2=Huffman, 3=RLE, 4=Fixed
    bool PngInterlaced;   // Adam7 interlacing

    // --- WebP (libwebp) ---
    int WebpMode;            // 0=Lossy, 1=Lossless, 2=Near-Lossless
    int WebpQuality;         // 0..100
    int WebpNearLossless;    // 0..100 (used when WebpMode == 2)
    int WebpMethod;          // 0..6
    int WebpPreset;          // 0=Default..5=Text
    int WebpAlphaQuality;    // 0..100
    int WebpSnsStrength;     // 0..100
    int WebpFilterStrength;  // 0..100
    bool WebpAutofilter;
    int WebpPasses;  // 1..10
    bool WebpSharpYUV;
    bool WebpExact;  // Preserve RGB under transparent pixels

    // --- JPEG XL (libjxl) ---
    bool JxlLossless;
    int JxlQuality;        // 0..100
    int JxlEffort;         // 1..10
    int JxlDecodingSpeed;  // 0..4
    int JxlModularMode;    // -1=Auto, 0=VarDCT, 1=Modular
    bool JxlProgressiveAC;
    int JxlEpf;             // -1=Auto, 0..3
    int JxlGaborish;        // -1=Auto, 0=Off, 1=On
    int JxlBrotliEffort;    // 0..11
    bool JxlKeepInvisible;  // Preserve RGB under alpha == 0

    // --- TIFF (GDI+) ---
    int TiffCompression;  // 0=LZW, 1=None, 2=RLE

    // --- BMP ---
    int BmpBitDepthMode;  // 0=Auto (32 if alpha else 24), 1=24bpp, 2=32bpp

    // --- QOI ---
    bool QoiLinearColorspace;  // false=sRGB, true=Linear

    CExportOptions();

    // Populates current JPEGView defaults (with PreserveAlpha = true).
    void InitDefaults(CJPEGImage* pImage, EExportFormat eFormat);

    // Maps extension/EImageFormat to EExportFormat and back.
    static EExportFormat FormatFromExtension(LPCWSTR sExtOrPath);
    static LPCWSTR DefaultExtension(EExportFormat eFormat);
    static LPCWSTR FormatDisplayName(EExportFormat eFormat);
    static bool FormatSupportsAlpha(EExportFormat eFormat);
    bool IsLossy() const;
    bool IsSlowEffort() const;
    COLORREF ResolvedFlattenBgColor() const;
    bool operator==(const CExportOptions& other) const;
    bool operator!=(const CExportOptions& other) const;
};

// Thread-safe immutable snapshot of prepared export pixels + metadata.
// Produced on the UI thread and consumed by either synchronous SaveImage or
// the async ExportEstimatorThread without touching CJPEGImage.
struct CPreparedExportImage
{
    int Width;
    int Height;
    int Channels;  // 3 (BGR padded to 4B) or 4 (BGRA)
    size_t StrideBytes;
    bool HasAlpha;
    bool SourceHasAlpha;
    std::vector<uint8_t> Pixels;       // Top-down BGR (padded) or BGRA
    std::vector<uint8_t> ExifSegment;  // Raw APP1 FF E1 ... Exif\0\0 ...
    std::vector<uint8_t> ThumbDIB24;   // Optional 24bpp thumbnail DIB
    int ThumbWidth;
    int ThumbHeight;
    CString JpegComment;
    int JfifDensityUnits;
    int JfifXDensity;
    int JfifYDensity;
    int InputJpegQuality;
    TJSAMP InputJpegSubsampling;
    __int64 UncompressedPixelHash;

    CPreparedExportImage()
        : Width(0),
          Height(0),
          Channels(0),
          StrideBytes(0),
          HasAlpha(false),
          SourceHasAlpha(false),
          ThumbWidth(0),
          ThumbHeight(0),
          JfifDensityUnits(0),
          JfifXDensity(1),
          JfifYDensity(1),
          InputJpegQuality(-1),
          InputJpegSubsampling(TJSAMP_420),
          UncompressedPixelHash(0)
    {
    }
};
