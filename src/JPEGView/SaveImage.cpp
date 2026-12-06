#include "stdafx.h"
#include "SaveImage.h"
#include "JPEGImage.h"
#include "BasicProcessing.h"
#include "Helpers.h"
#include "SettingsProvider.h"
#include "ParameterDB.h"
#include "EXIFReader.h"
#include "TJPEGWrapper.h"
#include "WEBPWrapper.h"
#include "PNGWrapper.h"
#include "QOIWrapper.h"
#include "JXLWrapper.h"
#include "SVGWrapper.h"
#include "MaxImageDef.h"
#include "png.h"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <new>
#include <vector>
#include <gdiplus.h>
#include <objbase.h>

//////////////////////////////////////////////////////////////////////////////////////////////
// CExportOptions
//////////////////////////////////////////////////////////////////////////////////////////////

CExportOptions::CExportOptions()
{
    Format = EF_JPEG;
    Scope = ES_FullSize;
    CustomWidth = 0;
    CustomHeight = 0;
    LockAspectRatio = true;
    ResizeFilter = Resize_NoAliasing;
    ApplyProcessing = true;
    PreserveAlpha = true;
    FlattenBgMode = 0;
    FlattenBgColor = RGB(0, 0, 0);
    KeepEXIF = true;
    StripGPS = false;
    UpdateEXIFThumbnail = true;
    KeepComment = true;
    CreateParamDBEntry = false;

    JpegQuality = 85;
    JpegMatchInputQuality = true;
    JpegSubsampling = TJSAMP_420;
    JpegProgressive = false;
    JpegOptimizeHuffman = false;
    JpegArithmetic = false;
    JpegFastDCT = false;
    JpegKeepJFIFDensity = true;

    PngCompressionLevel = 6;
    PngFilterMode = 0;
    PngZlibStrategy = 0;
    PngInterlaced = false;

    WebpMode = 0;
    WebpQuality = 85;
    WebpNearLossless = 60;
    WebpMethod = 4;
    WebpPreset = 0;
    WebpAlphaQuality = 100;
    WebpSnsStrength = 50;
    WebpFilterStrength = 60;
    WebpAutofilter = false;
    WebpPasses = 1;
    WebpSharpYUV = false;
    WebpExact = false;

    JxlLossless = false;
    JxlQuality = 90;
    JxlEffort = 7;
    JxlDecodingSpeed = 0;
    JxlModularMode = -1;
    JxlProgressiveAC = false;
    JxlEpf = -1;
    JxlGaborish = -1;
    JxlBrotliEffort = 9;
    JxlKeepInvisible = false;

    TiffCompression = 0;
    BmpBitDepthMode = 0;
    QoiLinearColorspace = false;
}

void CExportOptions::InitDefaults(CJPEGImage* pImage, EExportFormat eFormat)
{
    *this = CExportOptions();
    Format = eFormat;
    Scope = ES_FullSize;
    if (pImage != NULL)
    {
        CustomWidth = pImage->OrigWidth();
        CustomHeight = pImage->OrigHeight();
    }
    LockAspectRatio = true;
    ResizeFilter = Resize_NoAliasing;
    ApplyProcessing = true;
    PreserveAlpha = true;
    FlattenBgMode = 0;
    FlattenBgColor = CSettingsProvider::This().ColorTransparency();
    KeepEXIF = true;
    StripGPS = false;
    UpdateEXIFThumbnail = true;
    KeepComment = true;
    CreateParamDBEntry = CSettingsProvider::This().CreateParamDBEntryOnSave();

    JpegQuality = CSettingsProvider::This().JPEGSaveQuality();
    JpegMatchInputQuality = CSettingsProvider::This().PreserveJPEGQuality();
    JpegSubsampling = TJSAMP_420;
    if (JpegMatchInputQuality && pImage != NULL &&
        pImage->InputJPEGQuality() > 0)
    {
        JpegQuality = pImage->InputJPEGQuality();
        JpegSubsampling = pImage->GetJPEGChromoSampling();
    }
    JpegProgressive = false;
    JpegOptimizeHuffman = false;
    JpegArithmetic = false;
    JpegFastDCT = false;
    JpegKeepJFIFDensity = true;

    PngCompressionLevel = 6;
    PngFilterMode = 0;
    PngZlibStrategy = 0;
    PngInterlaced = false;

    WebpMode = 0;
    WebpQuality = CSettingsProvider::This().WEBPSaveQuality();
    WebpNearLossless = 60;
    WebpMethod = 4;
    WebpPreset = 0;
    WebpAlphaQuality = 100;
    WebpSnsStrength = 50;
    WebpFilterStrength = 60;
    WebpAutofilter = false;
    WebpPasses = 1;
    WebpSharpYUV = false;
    WebpExact = false;

    JxlLossless = false;
    JxlQuality = CSettingsProvider::This().JXLQuality();
    JxlEffort = CSettingsProvider::This().JXLEffort();
    JxlDecodingSpeed = 0;
    JxlModularMode = -1;
    JxlProgressiveAC = false;
    JxlEpf = -1;
    JxlGaborish = -1;
    JxlBrotliEffort = 9;
    JxlKeepInvisible = false;

    TiffCompression = 0;
    BmpBitDepthMode = 0;
    QoiLinearColorspace = false;
}

EExportFormat CExportOptions::FormatFromExtension(LPCWSTR sExtOrPath)
{
    if (sExtOrPath == NULL || sExtOrPath[0] == 0)
    {
        return EF_JPEG;
    }
    LPCWSTR pDot = wcsrchr(sExtOrPath, L'.');
    LPCWSTR sExt = (pDot != NULL) ? (pDot + 1) : sExtOrPath;
    if (_wcsicmp(sExt, L"png") == 0)
    {
        return EF_PNG;
    }
    if (_wcsicmp(sExt, L"webp") == 0)
    {
        return EF_WEBP;
    }
    if (_wcsicmp(sExt, L"jxl") == 0)
    {
        return EF_JXL;
    }
    if (_wcsicmp(sExt, L"tif") == 0 || _wcsicmp(sExt, L"tiff") == 0)
    {
        return EF_TIFF;
    }
    if (_wcsicmp(sExt, L"bmp") == 0)
    {
        return EF_BMP;
    }
    if (_wcsicmp(sExt, L"qoi") == 0)
    {
        return EF_QOI;
    }
    return EF_JPEG;
}

LPCWSTR CExportOptions::DefaultExtension(EExportFormat eFormat)
{
    switch (eFormat)
    {
        case EF_PNG:
            return L"png";
        case EF_WEBP:
            return L"webp";
        case EF_JXL:
            return L"jxl";
        case EF_TIFF:
            return L"tiff";
        case EF_BMP:
            return L"bmp";
        case EF_QOI:
            return L"qoi";
        case EF_JPEG:
        default:
            return L"jpg";
    }
}

LPCWSTR CExportOptions::FormatDisplayName(EExportFormat eFormat)
{
    switch (eFormat)
    {
        case EF_PNG:
            return L"PNG";
        case EF_WEBP:
            return L"WebP";
        case EF_JXL:
            return L"JXL";
        case EF_TIFF:
            return L"TIFF";
        case EF_BMP:
            return L"BMP";
        case EF_QOI:
            return L"QOI";
        case EF_JPEG:
        default:
            return L"JPEG";
    }
}

bool CExportOptions::FormatSupportsAlpha(EExportFormat eFormat)
{
    switch (eFormat)
    {
        case EF_PNG:
        case EF_WEBP:
        case EF_JXL:
        case EF_TIFF:
        case EF_BMP:
        case EF_QOI:
            return true;
        case EF_JPEG:
        default:
            return false;
    }
}

bool CExportOptions::IsLossy() const
{
    switch (Format)
    {
        case EF_JPEG:
            return true;
        case EF_WEBP:
            return WebpMode != 1;
        case EF_JXL:
            return !JxlLossless && JxlQuality < 100;
        case EF_PNG:
        case EF_TIFF:
        case EF_BMP:
        case EF_QOI:
        default:
            return false;
    }
}

bool CExportOptions::IsSlowEffort() const
{
    if (Format == EF_JXL && JxlEffort >= 9)
    {
        return true;
    }
    return false;
}

COLORREF CExportOptions::ResolvedFlattenBgColor() const
{
    if (FlattenBgMode == 1)
    {
        return RGB(0, 0, 0);
    }
    if (FlattenBgMode == 2)
    {
        return RGB(255, 255, 255);
    }
    return FlattenBgColor;
}

bool CExportOptions::operator==(const CExportOptions& o) const
{
    return Format == o.Format && Scope == o.Scope &&
           CustomWidth == o.CustomWidth && CustomHeight == o.CustomHeight &&
           LockAspectRatio == o.LockAspectRatio &&
           ResizeFilter == o.ResizeFilter &&
           ApplyProcessing == o.ApplyProcessing &&
           PreserveAlpha == o.PreserveAlpha &&
           FlattenBgMode == o.FlattenBgMode &&
           FlattenBgColor == o.FlattenBgColor && KeepEXIF == o.KeepEXIF &&
           StripGPS == o.StripGPS &&
           UpdateEXIFThumbnail == o.UpdateEXIFThumbnail &&
           KeepComment == o.KeepComment &&
           CreateParamDBEntry == o.CreateParamDBEntry &&
           JpegQuality == o.JpegQuality &&
           JpegMatchInputQuality == o.JpegMatchInputQuality &&
           JpegSubsampling == o.JpegSubsampling &&
           JpegProgressive == o.JpegProgressive &&
           JpegOptimizeHuffman == o.JpegOptimizeHuffman &&
           JpegArithmetic == o.JpegArithmetic && JpegFastDCT == o.JpegFastDCT &&
           JpegKeepJFIFDensity == o.JpegKeepJFIFDensity &&
           PngCompressionLevel == o.PngCompressionLevel &&
           PngFilterMode == o.PngFilterMode &&
           PngZlibStrategy == o.PngZlibStrategy &&
           PngInterlaced == o.PngInterlaced && WebpMode == o.WebpMode &&
           WebpQuality == o.WebpQuality &&
           WebpNearLossless == o.WebpNearLossless &&
           WebpMethod == o.WebpMethod && WebpPreset == o.WebpPreset &&
           WebpAlphaQuality == o.WebpAlphaQuality &&
           WebpSnsStrength == o.WebpSnsStrength &&
           WebpFilterStrength == o.WebpFilterStrength &&
           WebpAutofilter == o.WebpAutofilter && WebpPasses == o.WebpPasses &&
           WebpSharpYUV == o.WebpSharpYUV && WebpExact == o.WebpExact &&
           JxlLossless == o.JxlLossless && JxlQuality == o.JxlQuality &&
           JxlEffort == o.JxlEffort && JxlDecodingSpeed == o.JxlDecodingSpeed &&
           JxlModularMode == o.JxlModularMode &&
           JxlProgressiveAC == o.JxlProgressiveAC && JxlEpf == o.JxlEpf &&
           JxlGaborish == o.JxlGaborish &&
           JxlBrotliEffort == o.JxlBrotliEffort &&
           JxlKeepInvisible == o.JxlKeepInvisible &&
           TiffCompression == o.TiffCompression &&
           BmpBitDepthMode == o.BmpBitDepthMode &&
           QoiLinearColorspace == o.QoiLinearColorspace;
}

bool CExportOptions::operator!=(const CExportOptions& o) const
{
    return !(*this == o);
}

//////////////////////////////////////////////////////////////////////////////////////////////
// File I/O & EXIF Helpers
//////////////////////////////////////////////////////////////////////////////////////////////

static HANDLE CreateSiblingTempFile(LPCWSTR sTargetFileName,
                                    CString& sTempFileName)
{
    DWORD pid = ::GetCurrentProcessId();
    DWORD tick = ::GetTickCount();
    for (unsigned int attempt = 0; attempt < 100; ++attempt)
    {
        sTempFileName.Format(L"%s.%x.%u.tmp", sTargetFileName,
                             (unsigned int)(pid ^ tick), attempt);
        HANDLE hFile = ::CreateFile(sTempFileName, GENERIC_WRITE, 0, NULL,
                                    CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile != INVALID_HANDLE_VALUE)
        {
            return hFile;
        }
        if (::GetLastError() != ERROR_FILE_EXISTS)
        {
            break;
        }
    }
    sTempFileName.Empty();
    return INVALID_HANDLE_VALUE;
}

static bool WriteBufferAtomically(LPCWSTR sFileName,
                                  const void* pBuffer,
                                  size_t nLengthBytes)
{
    if (pBuffer == NULL || nLengthBytes == 0)
    {
        return false;
    }
    CString sTempFileName;
    HANDLE hFile = CreateSiblingTempFile(sFileName, sTempFileName);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        return false;
    }

    bool bOk = true;
    const uint8* pCur = (const uint8*)pBuffer;
    size_t remaining = nLengthBytes;
    while (remaining > 0)
    {
        DWORD chunk =
            (remaining > 0x40000000u) ? 0x40000000u : (DWORD)remaining;
        DWORD written = 0;
        if (!::WriteFile(hFile, pCur, chunk, &written, NULL) ||
            written != chunk)
        {
            bOk = false;
            break;
        }
        pCur += written;
        remaining -= written;
    }

    ::CloseHandle(hFile);

    if (bOk)
    {
        if (!::MoveFileEx(sTempFileName, sFileName,
                          MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        {
            bOk = false;
        }
    }

    if (!bOk)
    {
        ::DeleteFile(sTempFileName);
    }
    return bOk;
}

static uint16_t ReadU16Endian(const uint8_t* p, bool bLittleEndian)
{
    if (bLittleEndian)
    {
        return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
    }
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint32_t ReadU32Endian(const uint8_t* p, bool bLittleEndian)
{
    if (bLittleEndian)
    {
        return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
               ((uint32_t)p[3] << 24);
    }
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static void WriteU16Endian(uint8_t* p, uint16_t v, bool bLittleEndian)
{
    if (bLittleEndian)
    {
        p[0] = (uint8_t)(v & 0xFFu);
        p[1] = (uint8_t)((v >> 8) & 0xFFu);
    }
    else
    {
        p[0] = (uint8_t)((v >> 8) & 0xFFu);
        p[1] = (uint8_t)(v & 0xFFu);
    }
}

// Removes the GPSInfoIFDPointer tag (0x8825) from IFD0 in a raw TIFF header
// buffer and zeroes out the GPS sub-IFD directory entries and inline values.
static void StripGPSFromTiffHeader(uint8_t* pTiff, size_t nTiffLen)
{
    if (pTiff == NULL || nTiffLen < 16)
    {
        return;
    }
    bool bLittleEndian = false;
    if (pTiff[0] == 'I' && pTiff[1] == 'I')
    {
        bLittleEndian = true;
    }
    else if (pTiff[0] == 'M' && pTiff[1] == 'M')
    {
        bLittleEndian = false;
    }
    else
    {
        return;
    }

    uint32_t ifd0Off = ReadU32Endian(pTiff + 4, bLittleEndian);
    if (ifd0Off < 8 || (size_t)ifd0Off + 2u > nTiffLen)
    {
        return;
    }
    uint16_t numEntries = ReadU16Endian(pTiff + ifd0Off, bLittleEndian);
    size_t entriesStart = (size_t)ifd0Off + 2u;
    size_t entriesBytes = (size_t)numEntries * 12u;
    if (entriesStart + entriesBytes + 4u > nTiffLen)
    {
        return;
    }

    for (uint16_t i = 0; i < numEntries; ++i)
    {
        uint8_t* pEntry = pTiff + entriesStart + (size_t)i * 12u;
        uint16_t tag = ReadU16Endian(pEntry, bLittleEndian);
        if (tag == 0x8825u)
        {
            uint32_t gpsOff = ReadU32Endian(pEntry + 8, bLittleEndian);
            if (gpsOff >= 8 && (size_t)gpsOff + 2u <= nTiffLen)
            {
                uint16_t gpsEntries =
                    ReadU16Endian(pTiff + gpsOff, bLittleEndian);
                size_t gpsDirEnd =
                    (size_t)gpsOff + 2u + (size_t)gpsEntries * 12u;
                if (gpsDirEnd <= nTiffLen)
                {
                    for (uint16_t g = 0; g < gpsEntries; ++g)
                    {
                        uint8_t* pGE = pTiff + gpsOff + 2u + (size_t)g * 12u;
                        uint16_t gType = ReadU16Endian(pGE + 2, bLittleEndian);
                        uint32_t gCount = ReadU32Endian(pGE + 4, bLittleEndian);
                        uint32_t typeSize = 1u;
                        if (gType == 3u)
                        {
                            typeSize = 2u;
                        }
                        else if (gType == 4u || gType == 9u)
                        {
                            typeSize = 4u;
                        }
                        else if (gType == 5u || gType == 10u)
                        {
                            typeSize = 8u;
                        }
                        uint64_t valBytes =
                            (uint64_t)gCount * (uint64_t)typeSize;
                        if (valBytes > 4u && valBytes <= nTiffLen)
                        {
                            uint32_t valOff =
                                ReadU32Endian(pGE + 8, bLittleEndian);
                            if ((uint64_t)valOff + valBytes <= nTiffLen)
                            {
                                memset(pTiff + valOff, 0, (size_t)valBytes);
                            }
                        }
                    }
                    size_t clearLen = min(nTiffLen - (size_t)gpsOff,
                                          2u + (size_t)gpsEntries * 12u + 4u);
                    memset(pTiff + gpsOff, 0, clearLen);
                }
            }
            // Shift subsequent IFD0 entries + next-IFD pointer left by 12 bytes
            size_t tailBytes = (size_t)(numEntries - 1u - i) * 12u + 4u;
            memmove(pEntry, pEntry + 12, tailBytes);
            memset(pEntry + tailBytes, 0, 12);
            numEntries--;
            WriteU16Endian(pTiff + ifd0Off, numEntries, bLittleEndian);
            break;
        }
    }
}

static uint8* RemoveExistingCommentSegment(void* pJPEGStream,
                                           int& nStreamLength)
{
    uint8* pCommentSeg =
        (uint8*)Helpers::FindJPEGMarker(pJPEGStream, nStreamLength, 0xFE);
    if (pCommentSeg != NULL)
    {
        int nHeader = (int)(pCommentSeg - (uint8*)pJPEGStream);
        if (nHeader + 4 > nStreamLength)
        {
            return NULL;
        }
        int nLenSegment = pCommentSeg[2] * 256 + pCommentSeg[3];
        int nTotalSegLen = nLenSegment + 2;
        if (nLenSegment < 2 || nHeader + nTotalSegLen > nStreamLength)
        {
            return NULL;
        }
        uint8* pNewBuffer = new uint8[nStreamLength - nTotalSegLen];
        memcpy(pNewBuffer, pJPEGStream, nHeader);
        memcpy(&(pNewBuffer[nHeader]), pCommentSeg + nTotalSegLen,
               nStreamLength - nHeader - nTotalSegLen);
        nStreamLength -= nTotalSegLen;
        return pNewBuffer;
    }
    return NULL;
}

static uint8* FindFirstJPEGMarker(void* pJPEGStream, int nStreamLength)
{
    uint8* pStream = (uint8*)pJPEGStream;
    if (pStream == NULL || nStreamLength < 3 || pStream[0] != 0xFF ||
        pStream[1] != 0xD8)
    {
        return NULL;
    }
    int nIndex = 2;
    if (pStream[nIndex] == 0xFF)
    {
        while (nIndex < nStreamLength && pStream[nIndex] == 0xFF)
        {
            nIndex++;
        }
    }

    if (nIndex < nStreamLength && pStream[nIndex] != 0)
    {
        return &(pStream[nIndex - 1]);
    }
    return NULL;
}

static uint8* InsertCommentBlock(void* pJPEGStream,
                                 int& nStreamLength,
                                 LPCWSTR comment)
{
    const int MAX_COMMENT_LEN = 4096;
    uint8* pFirstJPGMarker = FindFirstJPEGMarker(pJPEGStream, nStreamLength);
    if (pFirstJPGMarker == NULL)
    {
        return NULL;
    }

    int numberOfCharsToConvert = min(MAX_COMMENT_LEN, (int)wcslen(comment));
    int utf8Length = ::WideCharToMultiByte(
        CP_UTF8, 0, comment, numberOfCharsToConvert, NULL, 0, NULL, NULL);
    if (utf8Length <= 0 || utf8Length > 65533)
    {
        return NULL;
    }

    uint8* pStreamEnd = (uint8*)pJPEGStream + nStreamLength;
    if (pFirstJPGMarker + 4 <= pStreamEnd && pFirstJPGMarker[1] == 0xE0)
    {
        int nApp0Len = pFirstJPGMarker[2] * 256 + pFirstJPGMarker[3];
        if (nApp0Len < 2 || pFirstJPGMarker + 2 + nApp0Len > pStreamEnd)
        {
            return NULL;
        }
        pFirstJPGMarker += 2 + nApp0Len;
    }

    int nSizeToMarker = (int)(pFirstJPGMarker - (uint8*)pJPEGStream);
    if (nSizeToMarker < 0 || nSizeToMarker > nStreamLength)
    {
        return NULL;
    }

    char* pBuffer = new char[utf8Length];
    ::WideCharToMultiByte(CP_UTF8, 0, comment, numberOfCharsToConvert, pBuffer,
                          utf8Length, 0, 0);

    uint8* pNewStream = new uint8[nStreamLength + utf8Length + 4];
    memcpy(pNewStream, pJPEGStream, nSizeToMarker);
    pNewStream[nSizeToMarker] = 0xFF;
    pNewStream[nSizeToMarker + 1] = 0xFE;
    int nCommentSegLen = 2 + utf8Length;
    pNewStream[nSizeToMarker + 2] = (uint8)(nCommentSegLen >> 8);
    pNewStream[nSizeToMarker + 3] = (uint8)(nCommentSegLen & 0xFF);
    memcpy(&(pNewStream[nSizeToMarker + 4]), pBuffer, utf8Length);
    memcpy(&(pNewStream[nSizeToMarker + 2 + nCommentSegLen]),
           &(((uint8*)pJPEGStream)[nSizeToMarker]),
           nStreamLength - nSizeToMarker);

    nStreamLength += nCommentSegLen + 2;
    delete[] pBuffer;
    return pNewStream;
}

static int GetJFIFBlockLength(unsigned char* pJPEGStream, int nStreamLength)
{
    int nJFIFLength = 0;
    if (nStreamLength >= 6 && pJPEGStream[2] == 0xFF && pJPEGStream[3] == 0xE0)
    {
        int len = pJPEGStream[4] * 256 + pJPEGStream[5] + 2;
        if (len >= 4 && 2 + len <= nStreamLength)
        {
            nJFIFLength = len;
        }
    }
    return nJFIFLength;
}

static bool CaptureThumbnailDIB24(CJPEGImage* pImage,
                                  std::vector<uint8_t>& outThumb,
                                  int& outW,
                                  int& outH)
{
    outThumb.clear();
    outW = 0;
    outH = 0;
    if (pImage == NULL)
    {
        return false;
    }
    EProcessingFlags eFlags = pImage->GetLastProcessFlags();
    eFlags = (EProcessingFlags)(eFlags | PFLAG_HighQualityResampling);
    eFlags = (EProcessingFlags)(eFlags & ~PFLAG_AutoContrastSection);
    eFlags = (EProcessingFlags)(eFlags & ~PFLAG_KeepParams);
    CImageProcessingParams params = pImage->GetLastProcessParams();
    params.Sharpen = 0.0;
    double dZoom = 1.0;
    CSize sizeThumb =
        Helpers::GetImageRect(pImage->OrigWidth(), pImage->OrigHeight(), 160,
                              160, Helpers::ZM_FitToScreenNoZoom, dZoom);
    if (sizeThumb.cx <= 0 || sizeThumb.cy <= 0)
    {
        return false;
    }
    void* pDIB32bpp = pImage->GetThumbnailDIB(sizeThumb, params, eFlags);
    if (pDIB32bpp == NULL)
    {
        return false;
    }
    size_t nLinePadded = (size_t)Helpers::DoPadding(sizeThumb.cx * 3, 4);
    try
    {
        outThumb.resize(nLinePadded * (size_t)sizeThumb.cy);
    }
    catch (...)
    {
        outThumb.clear();
        return false;
    }
    CBasicProcessing::Convert32bppTo24bppDIB(sizeThumb.cx, sizeThumb.cy,
                                             outThumb.data(), pDIB32bpp, false);
    outW = sizeThumb.cx;
    outH = sizeThumb.cy;
    return true;
}

//////////////////////////////////////////////////////////////////////////////////////////////
// Pixel Preparation Helpers
//////////////////////////////////////////////////////////////////////////////////////////////

static bool IsProcessingNeutral(const CImageProcessingParams& p,
                                EProcessingFlags eFlags)
{
    if (GetProcessingFlag(eFlags, PFLAG_AutoContrast) ||
        GetProcessingFlag(eFlags, PFLAG_LDC))
    {
        return false;
    }
    const double eps = 1e-4;
    if (fabs(p.Contrast) > eps || fabs(p.Gamma - 1.0) > eps ||
        fabs(p.Saturation - 1.0) > eps || fabs(p.Sharpen) > eps ||
        fabs(p.CyanRed) > eps || fabs(p.MagentaGreen) > eps ||
        fabs(p.YellowBlue) > eps)
    {
        return false;
    }
    return true;
}

static bool ExtractScreenRegionStraightBGRA(CJPEGImage* pImage,
                                            std::vector<uint8_t>& outBGRA,
                                            int& outW,
                                            int& outH)
{
    outBGRA.clear();
    outW = pImage->DIBWidth();
    outH = pImage->DIBHeight();
    if (outW <= 0 || outH <= 0)
    {
        return false;
    }
    CSize fullTarget = pImage->GetLastFullTargetSize();
    CPoint offset = pImage->GetLastTargetOffset();
    if (fullTarget.cx <= 0 || fullTarget.cy <= 0)
    {
        fullTarget = CSize(outW, outH);
        offset = CPoint(0, 0);
    }

    if (pImage->GetSvgDocument() != NULL)
    {
        void* pVec = pImage->GetSvgDocument()->RenderRegionWithAlpha(
            fullTarget, CSize(outW, outH), offset);
        if (pVec != NULL)
        {
            size_t nBytes = (size_t)outW * (size_t)outH * 4u;
            try
            {
                outBGRA.assign((const uint8_t*)pVec,
                               (const uint8_t*)pVec + nBytes);
            }
            catch (...)
            {
                delete[] (uint8*)pVec;
                return false;
            }
            delete[] (uint8*)pVec;
            return true;
        }
    }

    const uint8* pSrc = pImage->OrigStraightBGRA();
    if (pSrc == NULL)
    {
        return false;
    }
    int origW = pImage->OrigWidth();
    int origH = pImage->OrigHeight();
    double scaleX = (double)origW / (double)fullTarget.cx;
    double scaleY = (double)origH / (double)fullTarget.cy;
    int srcX0 = max(0, min(origW - 1, (int)floor((double)offset.x * scaleX)));
    int srcY0 = max(0, min(origH - 1, (int)floor((double)offset.y * scaleY)));
    int srcX1 = max(srcX0 + 1,
                    min(origW, (int)ceil((double)(offset.x + outW) * scaleX)));
    int srcY1 = max(srcY0 + 1,
                    min(origH, (int)ceil((double)(offset.y + outH) * scaleY)));
    int cropW = srcX1 - srcX0;
    int cropH = srcY1 - srcY0;

    std::vector<uint8_t> cropped;
    try
    {
        cropped.resize((size_t)cropW * (size_t)cropH * 4u);
    }
    catch (...)
    {
        return false;
    }
    for (int y = 0; y < cropH; ++y)
    {
        memcpy(
            cropped.data() + (size_t)y * (size_t)cropW * 4u,
            pSrc + ((size_t)(srcY0 + y) * (size_t)origW + (size_t)srcX0) * 4u,
            (size_t)cropW * 4u);
    }

    uint8* pResized = CJPEGImage::ResizeStraightBGRA(
        cropped.data(), CSize(cropW, cropH), CSize(outW, outH));
    if (pResized == NULL)
    {
        return false;
    }
    size_t nBytes = (size_t)outW * (size_t)outH * 4u;
    try
    {
        outBGRA.assign(pResized, pResized + nBytes);
    }
    catch (...)
    {
        delete[] pResized;
        return false;
    }
    delete[] pResized;
    return true;
}

static bool ApplyProcessingToStraightBGRA(std::vector<uint8_t>& bgra,
                                          int width,
                                          int height,
                                          const CImageProcessingParams& params,
                                          EProcessingFlags eFlags)
{
    if (bgra.empty() || width <= 0 || height <= 0 ||
        IsProcessingNeutral(params, eFlags))
    {
        return true;
    }
    size_t nPixels = (size_t)width * (size_t)height;
    if (bgra.size() < nPixels * 4u)
    {
        return false;
    }

    std::vector<uint8_t> savedAlpha;
    try
    {
        savedAlpha.resize(nPixels);
    }
    catch (...)
    {
        return false;
    }
    uint8* pTempCopy = new (std::nothrow) uint8[nPixels * 4u];
    if (pTempCopy == NULL)
    {
        return false;
    }
    for (size_t i = 0; i < nPixels; ++i)
    {
        pTempCopy[i * 4u + 0u] = bgra[i * 4u + 0u];
        pTempCopy[i * 4u + 1u] = bgra[i * 4u + 1u];
        pTempCopy[i * 4u + 2u] = bgra[i * 4u + 2u];
        pTempCopy[i * 4u + 3u] = 0xFFu;
        savedAlpha[i] = bgra[i * 4u + 3u];
    }

    CJPEGImage tempImg(width, height, pTempCopy, NULL, 4, 0, IF_Unknown, false,
                       0, 1, 0);
    EProcessingFlags cleanFlags =
        SetProcessingFlag(eFlags, PFLAG_AutoContrastSection, false);
    void* pProcessed =
        tempImg.GetDIB(CSize(width, height), CSize(width, height), CPoint(0, 0),
                       params, cleanFlags);
    if (pProcessed == NULL)
    {
        return false;
    }
    const uint8_t* pProcBytes = (const uint8_t*)pProcessed;
    for (size_t i = 0; i < nPixels; ++i)
    {
        bgra[i * 4u + 0u] = pProcBytes[i * 4u + 0u];
        bgra[i * 4u + 1u] = pProcBytes[i * 4u + 1u];
        bgra[i * 4u + 2u] = pProcBytes[i * 4u + 2u];
        bgra[i * 4u + 3u] = savedAlpha[i];
    }
    return true;
}

static bool ExtractStraightBGRAForScope(CJPEGImage* pImage,
                                        const CExportOptions& options,
                                        std::vector<uint8_t>& outBGRA,
                                        int& outW,
                                        int& outH)
{
    outBGRA.clear();
    outW = 0;
    outH = 0;
    if (pImage == NULL || !pImage->HasAlpha())
    {
        return false;
    }

    if (options.Scope == ES_ScreenView && pImage->DIBWidth() > 0 &&
        pImage->DIBHeight() > 0)
    {
        return ExtractScreenRegionStraightBGRA(pImage, outBGRA, outW, outH);
    }

    int targetW = pImage->OrigWidth();
    int targetH = pImage->OrigHeight();
    if (options.Scope == ES_CustomSize && options.CustomWidth > 0 &&
        options.CustomHeight > 0)
    {
        targetW = max(1, min((int)MAX_IMAGE_DIMENSION, options.CustomWidth));
        targetH = max(1, min((int)MAX_IMAGE_DIMENSION, options.CustomHeight));
    }

    if ((double)targetW * (double)targetH > MAX_IMAGE_PIXELS)
    {
        return false;
    }

    if (pImage->GetSvgDocument() != NULL &&
        (targetW != pImage->OrigWidth() || targetH != pImage->OrigHeight()))
    {
        void* pVec = pImage->GetSvgDocument()->RenderScaledWithAlpha(
            CSize(targetW, targetH));
        if (pVec != NULL)
        {
            size_t nBytes = (size_t)targetW * (size_t)targetH * 4u;
            try
            {
                outBGRA.assign((const uint8_t*)pVec,
                               (const uint8_t*)pVec + nBytes);
            }
            catch (...)
            {
                delete[] (uint8*)pVec;
                return false;
            }
            delete[] (uint8*)pVec;
            outW = targetW;
            outH = targetH;
            return true;
        }
    }

    if (targetW == pImage->OrigWidth() && targetH == pImage->OrigHeight())
    {
        size_t nBytes = (size_t)targetW * (size_t)targetH * 4u;
        try
        {
            outBGRA.assign(pImage->OrigStraightBGRA(),
                           pImage->OrigStraightBGRA() + nBytes);
        }
        catch (...)
        {
            return false;
        }
        outW = targetW;
        outH = targetH;
        return true;
    }

    uint8* pResized = CJPEGImage::ResizeStraightBGRA(pImage->OrigStraightBGRA(),
                                                     pImage->OrigSize(),
                                                     CSize(targetW, targetH));
    if (pResized == NULL)
    {
        return false;
    }
    size_t nBytes = (size_t)targetW * (size_t)targetH * 4u;
    try
    {
        outBGRA.assign(pResized, pResized + nBytes);
    }
    catch (...)
    {
        delete[] pResized;
        return false;
    }
    delete[] pResized;
    outW = targetW;
    outH = targetH;
    return true;
}

//////////////////////////////////////////////////////////////////////////////////////////////
// Codec Encoders (all encode to std::vector<uint8_t>)
//////////////////////////////////////////////////////////////////////////////////////////////

static bool EncodeJPEGToBuffer(const CPreparedExportImage& prepared,
                               const CExportOptions& options,
                               std::vector<uint8_t>& outEncoded)
{
    outEncoded.clear();
    if (prepared.Pixels.empty() || prepared.Width <= 0 ||
        prepared.Height <= 0 || prepared.Channels != 3)
    {
        return false;
    }

    JpegEncodeOptions jopts;
    jopts.quality = options.JpegQuality;
    jopts.chromoSubsampling = options.JpegSubsampling;
    if (options.JpegMatchInputQuality && prepared.InputJpegQuality > 0)
    {
        jopts.quality = prepared.InputJpegQuality;
        jopts.chromoSubsampling = prepared.InputJpegSubsampling;
    }
    jopts.progressive = options.JpegProgressive;
    jopts.optimizeHuffman = options.JpegOptimizeHuffman;
    jopts.arithmetic = options.JpegArithmetic;
    jopts.fastDCT = options.JpegFastDCT;
    if (options.JpegKeepJFIFDensity)
    {
        jopts.densityUnits = prepared.JfifDensityUnits;
        jopts.xDensity = prepared.JfifXDensity;
        jopts.yDensity = prepared.JfifYDensity;
    }

    int nJPEGStreamLen = 0;
    bool bOutOfMemory = false;
    bool tjFreeNeeded = true;
    unsigned char* pTargetStream = (unsigned char*)TurboJpeg::Compress(
        prepared.Pixels.data(), prepared.Width, prepared.Height, nJPEGStreamLen,
        bOutOfMemory, jopts);
    if (pTargetStream == NULL || nJPEGStreamLen < 2)
    {
        if (pTargetStream != NULL)
        {
            TurboJpeg::Free(pTargetStream);
        }
        return false;
    }

    if (options.KeepEXIF && prepared.ExifSegment.size() > 10)
    {
        const int cnAdditionalThumbBytes = 32000;
        int nEXIFBlockLenCorrection = 0;
        int nJFIFLength = GetJFIFBlockLength(pTargetStream, nJPEGStreamLen);
        bool bKeepJFIF =
            options.JpegKeepJFIFDensity && (nJFIFLength > 0) &&
            (prepared.JfifDensityUnits != 0 || prepared.JfifXDensity != 1 ||
             prepared.JfifYDensity != 1);
        int nPrefixLen = bKeepJFIF ? (2 + nJFIFLength) : 2;
        int nExifLen = (int)prepared.ExifSegment.size();
        unsigned char* pNewStream =
            new (std::nothrow) unsigned char[(size_t)nJPEGStreamLen +
                                             (size_t)nExifLen +
                                             (size_t)cnAdditionalThumbBytes];
        if (pNewStream != NULL)
        {
            memcpy(pNewStream, pTargetStream, nPrefixLen);
            memcpy(pNewStream + nPrefixLen, prepared.ExifSegment.data(),
                   (size_t)nExifLen);

            if (options.StripGPS && nExifLen > 10 &&
                pNewStream[nPrefixLen] == 0xFF &&
                pNewStream[nPrefixLen + 1] == 0xE1 &&
                memcmp(pNewStream + nPrefixLen + 4, "Exif\0\0", 6) == 0)
            {
                StripGPSFromTiffHeader(pNewStream + nPrefixLen + 10,
                                       (size_t)(nExifLen - 10));
            }

            CEXIFReader exifReader(pNewStream + nPrefixLen, nExifLen, IF_JPEG);
            exifReader.WriteImageOrientation(1);
            bool bDeleteThumb =
                !options.UpdateEXIFThumbnail || options.Scope == ES_ScreenView;
            if (bDeleteThumb)
            {
                exifReader.DeleteThumbnail();
            }
            else if (exifReader.HasJPEGCompressedThumbnail() &&
                     !prepared.ThumbDIB24.empty() && prepared.ThumbWidth > 0 &&
                     prepared.ThumbHeight > 0)
            {
                int nJPEGThumbStreamLen = 0;
                bool bThumbOom = false;
                unsigned char* pJPEGThumb = (unsigned char*)TurboJpeg::Compress(
                    prepared.ThumbDIB24.data(), prepared.ThumbWidth,
                    prepared.ThumbHeight, nJPEGThumbStreamLen, bThumbOom, 70);
                if (pJPEGThumb != NULL)
                {
                    int nThumbJFIFLen =
                        GetJFIFBlockLength(pJPEGThumb, nJPEGThumbStreamLen);
                    nEXIFBlockLenCorrection =
                        nJPEGThumbStreamLen - nThumbJFIFLen -
                        exifReader.GetJPEGThumbStreamLen();
                    if (nEXIFBlockLenCorrection <= cnAdditionalThumbBytes &&
                        nExifLen + nEXIFBlockLenCorrection < 65536)
                    {
                        exifReader.UpdateJPEGThumbnail(
                            pJPEGThumb + 2 + nThumbJFIFLen,
                            nJPEGThumbStreamLen - 2 - nThumbJFIFLen,
                            nEXIFBlockLenCorrection,
                            CSize(prepared.ThumbWidth, prepared.ThumbHeight));
                    }
                    else
                    {
                        nEXIFBlockLenCorrection = 0;
                    }
                    TurboJpeg::Free(pJPEGThumb);
                }
            }

            memcpy(pNewStream + nPrefixLen + nExifLen + nEXIFBlockLenCorrection,
                   pTargetStream + 2 + nJFIFLength,
                   (size_t)(nJPEGStreamLen - 2 - nJFIFLength));
            TurboJpeg::Free(pTargetStream);
            pTargetStream = pNewStream;
            tjFreeNeeded = false;
            nJPEGStreamLen = nPrefixLen + nExifLen + nEXIFBlockLenCorrection +
                             (nJPEGStreamLen - 2 - nJFIFLength);
        }
    }

    if (options.KeepComment && !prepared.JpegComment.IsEmpty())
    {
        uint8* pNewStream =
            RemoveExistingCommentSegment(pTargetStream, nJPEGStreamLen);
        if (pNewStream != NULL)
        {
            if (tjFreeNeeded)
            {
                TurboJpeg::Free(pTargetStream);
            }
            else
            {
                delete[] pTargetStream;
            }
            pTargetStream = pNewStream;
            tjFreeNeeded = false;
        }
        pNewStream = InsertCommentBlock(pTargetStream, nJPEGStreamLen,
                                        prepared.JpegComment);
        if (pNewStream != NULL)
        {
            if (tjFreeNeeded)
            {
                TurboJpeg::Free(pTargetStream);
            }
            else
            {
                delete[] pTargetStream;
            }
            pTargetStream = pNewStream;
            tjFreeNeeded = false;
        }
    }

    bool bSuccess = false;
    if (pTargetStream != NULL && nJPEGStreamLen > 0)
    {
        try
        {
            outEncoded.assign(pTargetStream, pTargetStream + nJPEGStreamLen);
            bSuccess = true;
        }
        catch (...)
        {
            outEncoded.clear();
            bSuccess = false;
        }
    }

    if (tjFreeNeeded)
    {
        TurboJpeg::Free(pTargetStream);
    }
    else
    {
        delete[] pTargetStream;
    }
    return bSuccess;
}

static bool PrepareRawTiffExifPayload(const CPreparedExportImage& prepared,
                                      const CExportOptions& options,
                                      std::vector<uint8_t>& outTiffPayload)
{
    outTiffPayload.clear();
    if (!options.KeepEXIF || prepared.ExifSegment.size() <= 10)
    {
        return false;
    }
    const uint8_t* pSrc = prepared.ExifSegment.data();
    size_t nLen = prepared.ExifSegment.size();
    if (pSrc[0] != 0xFF || pSrc[1] != 0xE1 ||
        memcmp(pSrc + 4, "Exif\0\0", 6) != 0)
    {
        return false;
    }
    std::vector<uint8_t> exifCopy;
    try
    {
        exifCopy.assign(pSrc, pSrc + nLen);
    }
    catch (...)
    {
        return false;
    }
    if (options.StripGPS)
    {
        StripGPSFromTiffHeader(exifCopy.data() + 10, exifCopy.size() - 10);
    }
    CEXIFReader exifReader(exifCopy.data(), (int)exifCopy.size(), IF_JPEG);
    exifReader.WriteImageOrientation(1);
    exifReader.DeleteThumbnail();
    try
    {
        outTiffPayload.assign(exifCopy.data() + 10,
                              exifCopy.data() + exifCopy.size());
    }
    catch (...)
    {
        outTiffPayload.clear();
        return false;
    }
    return !outTiffPayload.empty();
}

static bool EncodePNGToBuffer(const CPreparedExportImage& prepared,
                              const CExportOptions& options,
                              std::vector<uint8_t>& outEncoded)
{
    PngEncodeOptions popts;
    popts.compressionLevel = options.PngCompressionLevel;
    switch (options.PngFilterMode)
    {
        case 1:
            popts.filterMask = PNG_FILTER_NONE;
            break;
        case 2:
            popts.filterMask = PNG_FILTER_SUB;
            break;
        case 3:
            popts.filterMask = PNG_FILTER_UP;
            break;
        case 4:
            popts.filterMask = PNG_FILTER_AVG;
            break;
        case 5:
            popts.filterMask = PNG_FILTER_PAETH;
            break;
        default:
            popts.filterMask = PNG_ALL_FILTERS;
            break;
    }
    popts.zlibStrategy = options.PngZlibStrategy;
    popts.interlaced = options.PngInterlaced;
    popts.strideBytes = prepared.StrideBytes;

    std::vector<uint8_t> tiffExif;
    if (PrepareRawTiffExifPayload(prepared, options, tiffExif))
    {
        popts.exifData = tiffExif.data();
        popts.exifSize = tiffExif.size();
    }

    return PngReader::EncodeImage(prepared.Pixels.data(), prepared.Width,
                                  prepared.Height, prepared.Channels, popts,
                                  outEncoded);
}

static bool EncodeWebPToBuffer(const CPreparedExportImage& prepared,
                               const CExportOptions& options,
                               std::vector<uint8_t>& outEncoded)
{
    WebpEncodeOptions wopts;
    wopts.mode = options.WebpMode;
    wopts.quality = options.WebpQuality;
    wopts.nearLossless = options.WebpNearLossless;
    wopts.method = options.WebpMethod;
    wopts.preset = options.WebpPreset;
    wopts.alphaQuality = options.WebpAlphaQuality;
    wopts.snsStrength = options.WebpSnsStrength;
    wopts.filterStrength = options.WebpFilterStrength;
    wopts.autofilter = options.WebpAutofilter;
    wopts.passes = options.WebpPasses;
    wopts.sharpYUV = options.WebpSharpYUV;
    wopts.exact = options.WebpExact;

    return WebpReaderWriter::EncodeImage(
        prepared.Pixels.data(), prepared.Width, prepared.Height,
        prepared.Channels, prepared.StrideBytes, wopts, outEncoded);
}

static bool EncodeJXLToBuffer(const CPreparedExportImage& prepared,
                              const CExportOptions& options,
                              std::vector<uint8_t>& outEncoded)
{
    JxlEncodeOptions jopts;
    jopts.quality = options.JxlQuality;
    jopts.effort = options.JxlEffort;
    jopts.lossless = options.JxlLossless;
    jopts.decodingSpeed = options.JxlDecodingSpeed;
    jopts.modularMode = options.JxlModularMode;
    jopts.progressiveAC = options.JxlProgressiveAC;
    jopts.epf = options.JxlEpf;
    jopts.gaborish = options.JxlGaborish;
    jopts.brotliEffort = options.JxlBrotliEffort;
    jopts.keepInvisible = options.JxlKeepInvisible;
    jopts.flipVertical = false;
    jopts.strideBytes = prepared.StrideBytes;

    std::vector<uint8_t> tiffExif;
    if (PrepareRawTiffExifPayload(prepared, options, tiffExif))
    {
        jopts.exifData = tiffExif.data();
        jopts.exifSize = tiffExif.size();
    }

    return JxlReader::EncodeImage(prepared.Pixels.data(), prepared.Width,
                                  prepared.Height, prepared.Channels, jopts,
                                  outEncoded);
}

static bool EncodeQOIToBuffer(const CPreparedExportImage& prepared,
                              const CExportOptions& options,
                              std::vector<uint8_t>& outEncoded)
{
    outEncoded.clear();
    int nSize = 0;
    void* pOut = QoiReaderWriter::Compress(
        prepared.Pixels.data(), prepared.Width, prepared.Height,
        prepared.Channels, prepared.StrideBytes, options.QoiLinearColorspace,
        nSize);
    if (pOut == NULL || nSize <= 0)
    {
        if (pOut != NULL)
        {
            QoiReaderWriter::FreeMemory(pOut);
        }
        return false;
    }
    bool bOk = false;
    try
    {
        outEncoded.assign((const uint8_t*)pOut, (const uint8_t*)pOut + nSize);
        bOk = true;
    }
    catch (...)
    {
        outEncoded.clear();
        bOk = false;
    }
    QoiReaderWriter::FreeMemory(pOut);
    return bOk;
}

static bool EncodeBMPToBuffer(const CPreparedExportImage& prepared,
                              const CExportOptions& options,
                              std::vector<uint8_t>& outEncoded)
{
    outEncoded.clear();
    if (prepared.Pixels.empty() || prepared.Width <= 0 || prepared.Height <= 0)
    {
        return false;
    }
    bool bWrite32 = (options.BmpBitDepthMode == 2) ||
                    (options.BmpBitDepthMode == 0 && prepared.Channels == 4);
    int outBpp = bWrite32 ? 32 : 24;
    size_t dstRowBytes =
        bWrite32 ? ((size_t)prepared.Width * 4u)
                 : (size_t)Helpers::DoPadding(prepared.Width * 3, 4);
    uint64_t imageBytes64 = (uint64_t)dstRowBytes * (uint64_t)prepared.Height;
    if (imageBytes64 > 0x7FFFFFF0ULL)
    {
        return false;
    }
    uint32_t imageBytes = (uint32_t)imageBytes64;
    uint32_t fileBytes = 54u + imageBytes;

    try
    {
        outEncoded.assign((size_t)fileBytes, 0);
    }
    catch (...)
    {
        outEncoded.clear();
        return false;
    }

    BITMAPFILEHEADER bfh = {};
    bfh.bfType = 0x4D42;  // 'BM'
    bfh.bfSize = fileBytes;
    bfh.bfOffBits = 54;

    BITMAPINFOHEADER bih = {};
    bih.biSize = sizeof(BITMAPINFOHEADER);
    bih.biWidth = prepared.Width;
    bih.biHeight = prepared.Height;  // bottom-up
    bih.biPlanes = 1;
    bih.biBitCount = (WORD)outBpp;
    bih.biCompression = BI_RGB;
    bih.biSizeImage = imageBytes;

    memcpy(outEncoded.data(), &bfh, sizeof(bfh));
    memcpy(outEncoded.data() + sizeof(bfh), &bih, sizeof(bih));

    uint8_t* pDstBase = outEncoded.data() + 54;
    const uint8_t* pSrcBase = prepared.Pixels.data();
    for (int y = 0; y < prepared.Height; ++y)
    {
        const uint8_t* pSrcRow = pSrcBase + (size_t)y * prepared.StrideBytes;
        uint8_t* pDstRow =
            pDstBase + (size_t)(prepared.Height - 1 - y) * dstRowBytes;
        if (bWrite32)
        {
            if (prepared.Channels == 4)
            {
                memcpy(pDstRow, pSrcRow, (size_t)prepared.Width * 4u);
            }
            else
            {
                for (int x = 0; x < prepared.Width; ++x)
                {
                    pDstRow[x * 4 + 0] = pSrcRow[x * 3 + 0];
                    pDstRow[x * 4 + 1] = pSrcRow[x * 3 + 1];
                    pDstRow[x * 4 + 2] = pSrcRow[x * 3 + 2];
                    pDstRow[x * 4 + 3] = 0xFFu;
                }
            }
        }
        else
        {
            if (prepared.Channels == 3)
            {
                memcpy(pDstRow, pSrcRow, (size_t)prepared.Width * 3u);
            }
            else
            {
                for (int x = 0; x < prepared.Width; ++x)
                {
                    pDstRow[x * 3 + 0] = pSrcRow[x * 4 + 0];
                    pDstRow[x * 3 + 1] = pSrcRow[x * 4 + 1];
                    pDstRow[x * 3 + 2] = pSrcRow[x * 4 + 2];
                }
            }
        }
    }
    return true;
}

static int GetEncoderClsid(const WCHAR* format, CLSID* pClsid)
{
    UINT num = 0;
    UINT size = 0;
    Gdiplus::GetImageEncodersSize(&num, &size);
    if (size == 0)
    {
        return -1;
    }
    Gdiplus::ImageCodecInfo* pImageCodecInfo =
        (Gdiplus::ImageCodecInfo*)(malloc(size));
    if (pImageCodecInfo == NULL)
    {
        return -1;
    }
    if (Gdiplus::GetImageEncoders(num, size, pImageCodecInfo) != Gdiplus::Ok)
    {
        free(pImageCodecInfo);
        return -1;
    }
    for (UINT j = 0; j < num; ++j)
    {
        if (wcscmp(pImageCodecInfo[j].MimeType, format) == 0)
        {
            *pClsid = pImageCodecInfo[j].Clsid;
            free(pImageCodecInfo);
            return (int)j;
        }
    }
    free(pImageCodecInfo);
    return -1;
}

static bool EncodeTIFFToBuffer(const CPreparedExportImage& prepared,
                               const CExportOptions& options,
                               std::vector<uint8_t>& outEncoded)
{
    outEncoded.clear();
    if (prepared.Pixels.empty() || prepared.Width <= 0 || prepared.Height <= 0)
    {
        return false;
    }
    Gdiplus::PixelFormat pf =
        (prepared.Channels == 4) ? PixelFormat32bppARGB : PixelFormat24bppRGB;
    Gdiplus::Bitmap* pBitmap = new Gdiplus::Bitmap(
        prepared.Width, prepared.Height, (INT)prepared.StrideBytes, pf,
        const_cast<BYTE*>(prepared.Pixels.data()));
    if (pBitmap == NULL || pBitmap->GetLastStatus() != Gdiplus::Ok)
    {
        delete pBitmap;
        return false;
    }

    CLSID encoderClsid;
    if (GetEncoderClsid(L"image/tiff", &encoderClsid) < 0)
    {
        delete pBitmap;
        return false;
    }

    Gdiplus::EncoderParameters encParams;
    encParams.Count = 1;
    encParams.Parameter[0].Guid = Gdiplus::EncoderCompression;
    encParams.Parameter[0].Type = Gdiplus::EncoderParameterValueTypeLong;
    encParams.Parameter[0].NumberOfValues = 1;
    ULONG compVal = Gdiplus::EncoderValueCompressionLZW;
    if (options.TiffCompression == 1)
    {
        compVal = Gdiplus::EncoderValueCompressionNone;
    }
    else if (options.TiffCompression == 2)
    {
        compVal = Gdiplus::EncoderValueCompressionRle;
    }
    encParams.Parameter[0].Value = &compVal;

    IStream* pStream = NULL;
    if (FAILED(::CreateStreamOnHGlobal(NULL, TRUE, &pStream)) ||
        pStream == NULL)
    {
        delete pBitmap;
        return false;
    }

    Gdiplus::Status st = pBitmap->Save(pStream, &encoderClsid, &encParams);
    delete pBitmap;

    bool bOk = false;
    if (st == Gdiplus::Ok)
    {
        HGLOBAL hMem = NULL;
        if (SUCCEEDED(::GetHGlobalFromStream(pStream, &hMem)) && hMem != NULL)
        {
            STATSTG stat = {};
            if (SUCCEEDED(pStream->Stat(&stat, STATFLAG_NONAME)) &&
                stat.cbSize.QuadPart > 0 &&
                stat.cbSize.QuadPart <= (ULONGLONG)SIZE_MAX)
            {
                void* pLocked = ::GlobalLock(hMem);
                if (pLocked != NULL)
                {
                    size_t nBytes = (size_t)stat.cbSize.QuadPart;
                    try
                    {
                        outEncoded.assign((const uint8_t*)pLocked,
                                          (const uint8_t*)pLocked + nBytes);
                        bOk = true;
                    }
                    catch (...)
                    {
                        outEncoded.clear();
                        bOk = false;
                    }
                    ::GlobalUnlock(hMem);
                }
            }
        }
    }
    pStream->Release();
    return bOk;
}

//////////////////////////////////////////////////////////////////////////////////////////////
// CSaveImage Public API
//////////////////////////////////////////////////////////////////////////////////////////////

bool CSaveImage::PrepareExportImage(CJPEGImage* pImage,
                                    const CImageProcessingParams& procParams,
                                    EProcessingFlags eFlags,
                                    const CExportOptions& options,
                                    CPreparedExportImage& outPrepared)
{
    outPrepared = CPreparedExportImage();
    if (pImage == NULL)
    {
        return false;
    }

    pImage->EnableDimming(false);

    outPrepared.SourceHasAlpha = pImage->HasAlpha();
    outPrepared.JfifDensityUnits = pImage->GetJFIFDensityUnits();
    outPrepared.JfifXDensity = pImage->GetJFIFXDensity();
    outPrepared.JfifYDensity = pImage->GetJFIFYDensity();
    outPrepared.InputJpegQuality = pImage->InputJPEGQuality();
    outPrepared.InputJpegSubsampling = pImage->GetJPEGChromoSampling();
    if (pImage->GetJPEGComment() != NULL)
    {
        outPrepared.JpegComment = pImage->GetJPEGComment();
    }
    if (pImage->GetEXIFData() != NULL && pImage->GetEXIFDataLength() > 0)
    {
        const uint8_t* pExif = (const uint8_t*)pImage->GetEXIFData();
        try
        {
            outPrepared.ExifSegment.assign(
                pExif, pExif + (size_t)pImage->GetEXIFDataLength());
        }
        catch (...)
        {
            outPrepared.ExifSegment.clear();
        }
    }
    if (options.Scope != ES_ScreenView && pImage->GetEXIFReader() != NULL &&
        pImage->GetEXIFReader()->HasJPEGCompressedThumbnail())
    {
        CaptureThumbnailDIB24(pImage, outPrepared.ThumbDIB24,
                              outPrepared.ThumbWidth, outPrepared.ThumbHeight);
    }

    const bool bFormatAllowsAlpha =
        CExportOptions::FormatSupportsAlpha(options.Format) &&
        !(options.Format == EF_BMP && options.BmpBitDepthMode == 1);
    const bool bExportAlpha =
        pImage->HasAlpha() && options.PreserveAlpha && bFormatAllowsAlpha;

    if (bExportAlpha)
    {
        std::vector<uint8_t> straightBGRA;
        int w = 0, h = 0;
        if (!ExtractStraightBGRAForScope(pImage, options, straightBGRA, w, h))
        {
            pImage->EnableDimming(true);
            return false;
        }
        if (options.ApplyProcessing &&
            !ApplyProcessingToStraightBGRA(straightBGRA, w, h, procParams,
                                           eFlags))
        {
            pImage->EnableDimming(true);
            return false;
        }
        outPrepared.Width = w;
        outPrepared.Height = h;
        outPrepared.Channels = 4;
        outPrepared.StrideBytes = (size_t)w * 4u;
        outPrepared.HasAlpha = true;
        outPrepared.Pixels.swap(straightBGRA);

        CJPEGImage tempImg(w, h, outPrepared.Pixels.data(), NULL, 4, 0,
                           IF_Unknown, false, 0, 1, 0);
        outPrepared.UncompressedPixelHash = tempImg.GetUncompressedPixelHash();
        tempImg.DetachOriginalPixels();

        pImage->EnableDimming(true);
        return true;
    }

    // Opaque / Flattened path
    COLORREF viewerBg = CSettingsProvider::This().ColorTransparency();
    COLORREF flattenBg = options.ResolvedFlattenBgColor();
    const bool bNeedCustomFlatten =
        pImage->HasAlpha() && (flattenBg != viewerBg);

    CSize imageSize(0, 0);
    std::vector<uint8_t> ownedDIB32;
    void* pDIB32bpp = NULL;

    if (bNeedCustomFlatten)
    {
        std::vector<uint8_t> straightBGRA;
        int w = 0, h = 0;
        if (!ExtractStraightBGRAForScope(pImage, options, straightBGRA, w, h))
        {
            pImage->EnableDimming(true);
            return false;
        }
        if (options.ApplyProcessing &&
            !ApplyProcessingToStraightBGRA(straightBGRA, w, h, procParams,
                                           eFlags))
        {
            pImage->EnableDimming(true);
            return false;
        }
        try
        {
            ownedDIB32.resize((size_t)w * (size_t)h * 4u);
        }
        catch (...)
        {
            pImage->EnableDimming(true);
            return false;
        }
        CJPEGImage::CompositeStraightBGRA(straightBGRA.data(), w, h, flattenBg,
                                          ownedDIB32.data());
        imageSize = CSize(w, h);
        pDIB32bpp = ownedDIB32.data();
    }
    else
    {
        CImageProcessingParams effectiveParams = procParams;
        EProcessingFlags effectiveFlags = eFlags;
        if (!options.ApplyProcessing)
        {
            effectiveParams = CImageProcessingParams(
                0.0, 1.0, 1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0);
            effectiveFlags = PFLAG_HighQualityResampling;
        }

        if (options.Scope == ES_ScreenView && pImage->DIBWidth() > 0 &&
            pImage->DIBHeight() > 0)
        {
            imageSize = CSize(pImage->DIBWidth(), pImage->DIBHeight());
            if (options.ApplyProcessing)
            {
                pDIB32bpp = pImage->DIBPixelsLastProcessed(true);
            }
            else
            {
                CSize fullTgt = pImage->GetLastFullTargetSize();
                CPoint off = pImage->GetLastTargetOffset();
                if (fullTgt.cx <= 0 || fullTgt.cy <= 0)
                {
                    fullTgt = imageSize;
                    off = CPoint(0, 0);
                }
                pDIB32bpp = pImage->GetDIB(fullTgt, imageSize, off,
                                           effectiveParams, effectiveFlags);
            }
        }
        else if (options.Scope == ES_CustomSize && options.CustomWidth > 0 &&
                 options.CustomHeight > 0)
        {
            int targetW =
                max(1, min((int)MAX_IMAGE_DIMENSION, options.CustomWidth));
            int targetH =
                max(1, min((int)MAX_IMAGE_DIMENSION, options.CustomHeight));
            if ((double)targetW * (double)targetH > MAX_IMAGE_PIXELS)
            {
                pImage->EnableDimming(true);
                return false;
            }
            imageSize = CSize(targetW, targetH);
            EProcessingFlags resizeFlags =
                SetProcessingFlag(effectiveFlags, PFLAG_HighQualityResampling,
                                  options.ResizeFilter != Resize_PointFilter);
            pDIB32bpp = pImage->GetDIB(imageSize, imageSize, CPoint(0, 0),
                                       effectiveParams, resizeFlags);
        }
        else
        {
            imageSize = pImage->OrigSize();
            pDIB32bpp = pImage->GetDIB(imageSize, imageSize, CPoint(0, 0),
                                       effectiveParams, effectiveFlags);
        }
    }

    if (pDIB32bpp == NULL || imageSize.cx <= 0 || imageSize.cy <= 0)
    {
        pImage->EnableDimming(true);
        return false;
    }

    CJPEGImage hashImg(imageSize.cx, imageSize.cy, pDIB32bpp, NULL, 4, 0,
                       IF_Unknown, false, 0, 1, 0);
    outPrepared.UncompressedPixelHash = hashImg.GetUncompressedPixelHash();
    hashImg.DetachOriginalPixels();

    size_t nLinePadded = (size_t)Helpers::DoPadding(imageSize.cx * 3, 4);
    if ((uint64_t)nLinePadded * (uint64_t)imageSize.cy > (uint64_t)SIZE_MAX)
    {
        pImage->EnableDimming(true);
        return false;
    }
    try
    {
        outPrepared.Pixels.resize(nLinePadded * (size_t)imageSize.cy);
    }
    catch (...)
    {
        pImage->EnableDimming(true);
        return false;
    }
    CBasicProcessing::Convert32bppTo24bppDIB(imageSize.cx, imageSize.cy,
                                             outPrepared.Pixels.data(),
                                             pDIB32bpp, false);

    outPrepared.Width = imageSize.cx;
    outPrepared.Height = imageSize.cy;
    outPrepared.Channels = 3;
    outPrepared.StrideBytes = nLinePadded;
    outPrepared.HasAlpha = false;

    pImage->EnableDimming(true);
    return true;
}

bool CSaveImage::EncodePreparedToBuffer(const CPreparedExportImage& prepared,
                                        const CExportOptions& options,
                                        std::vector<uint8_t>& outEncoded)
{
    outEncoded.clear();
    if (prepared.Pixels.empty() || prepared.Width <= 0 || prepared.Height <= 0)
    {
        return false;
    }
    try
    {
        switch (options.Format)
        {
            case EF_JPEG:
                return EncodeJPEGToBuffer(prepared, options, outEncoded);
            case EF_PNG:
                return EncodePNGToBuffer(prepared, options, outEncoded);
            case EF_WEBP:
                return EncodeWebPToBuffer(prepared, options, outEncoded);
            case EF_JXL:
                return EncodeJXLToBuffer(prepared, options, outEncoded);
            case EF_TIFF:
                return EncodeTIFFToBuffer(prepared, options, outEncoded);
            case EF_BMP:
                return EncodeBMPToBuffer(prepared, options, outEncoded);
            case EF_QOI:
                return EncodeQOIToBuffer(prepared, options, outEncoded);
            default:
                return false;
        }
    }
    catch (...)
    {
        outEncoded.clear();
        return false;
    }
}

bool CSaveImage::WriteEncodedToFile(LPCWSTR sFileName,
                                    const std::vector<uint8_t>& encoded,
                                    const CPreparedExportImage& prepared,
                                    EProcessingFlags eFlags,
                                    const CExportOptions& options)
{
    if (sFileName == NULL || sFileName[0] == 0 || encoded.empty())
    {
        return false;
    }
    if (!WriteBufferAtomically(sFileName, encoded.data(), encoded.size()))
    {
        return false;
    }

    if (options.CreateParamDBEntry)
    {
        __int64 nPixelHash = 0;
        if (options.Format == EF_JPEG)
        {
            nPixelHash = Helpers::CalculateJPEGFileHash(
                const_cast<uint8_t*>(encoded.data()), (int)encoded.size());
        }
        else
        {
            nPixelHash = prepared.UncompressedPixelHash;
        }
        if (nPixelHash != 0)
        {
            CParameterDBEntry newEntry;
            CImageProcessingParams ippNone(
                0.0, 1.0, 1.0, CSettingsProvider::This().Sharpen(), 0.0, 0.5,
                0.5, 0.25, 0.5, 0.0, 0.0, 0.0);
            EProcessingFlags procFlagsNone =
                GetProcessingFlag(eFlags, PFLAG_HighQualityResampling)
                    ? PFLAG_HighQualityResampling
                    : PFLAG_None;
            newEntry.InitFromProcessParams(ippNone, procFlagsNone,
                                           CRotationParams(0));
            newEntry.SetHash(nPixelHash);
            CParameterDB::This().AddEntry(newEntry);
        }
    }
    return true;
}

bool CSaveImage::SaveImage(LPCWSTR sFileName,
                           CJPEGImage* pImage,
                           const CImageProcessingParams& procParams,
                           EProcessingFlags eFlags,
                           const CExportOptions& options)
{
    if (sFileName == NULL || pImage == NULL)
    {
        return false;
    }
    CPreparedExportImage prepared;
    if (!PrepareExportImage(pImage, procParams, eFlags, options, prepared))
    {
        return false;
    }
    std::vector<uint8_t> encoded;
    if (!EncodePreparedToBuffer(prepared, options, encoded))
    {
        return false;
    }
    return WriteEncodedToFile(sFileName, encoded, prepared, eFlags, options);
}

bool CSaveImage::SaveImage(LPCWSTR sFileName,
                           CJPEGImage* pImage,
                           const CImageProcessingParams& procParams,
                           EProcessingFlags eFlags,
                           bool bFullSize,
                           bool bUseLosslessWEBP,
                           bool bCreateParameterDBEntry,
                           bool bUseLosslessJXL)
{
    if (sFileName == NULL || pImage == NULL)
    {
        return false;
    }
    EExportFormat eFormat = CExportOptions::FormatFromExtension(sFileName);
    CExportOptions options;
    options.InitDefaults(pImage, eFormat);
    options.Scope = bFullSize ? ES_FullSize : ES_ScreenView;
    options.UpdateEXIFThumbnail = bFullSize;
    options.CreateParamDBEntry =
        bCreateParameterDBEntry &&
        CSettingsProvider::This().CreateParamDBEntryOnSave();
    if (eFormat == EF_WEBP)
    {
        options.WebpMode = bUseLosslessWEBP ? 1 : 0;
    }
    if (eFormat == EF_JXL)
    {
        options.JxlLossless = bUseLosslessJXL;
    }
    return SaveImage(sFileName, pImage, procParams, eFlags, options);
}

bool CSaveImage::SaveImage(LPCWSTR sFileName,
                           CJPEGImage* pImage,
                           bool bUseLosslessWEBP,
                           bool bUseLosslessJXL)
{
    CImageProcessingParams paramsNotUsed;
    return SaveImage(sFileName, pImage, paramsNotUsed, PFLAG_None, false,
                     bUseLosslessWEBP, false, bUseLosslessJXL);
}
