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
#include "QOIWrapper.h"
#include "JXLWrapper.h"
#include <cstdint>
#include <vector>
#include <gdiplus.h>

//////////////////////////////////////////////////////////////////////////////////////////////
// Helpers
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

// Removes an existing comment segment (if any) and returns the new JPEG stream,
// NULL if no comment was found in stream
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
        int nTotalSegLen = nLenSegment + 2;  // +2 for 0xFF 0xFE marker bytes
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

// Finds first JPEG marker, returns NULL if none found (invalid JPEG stream?)
static uint8* FindFirstJPEGMarker(void* pJPEGStream, int nStreamLength)
{
    uint8* pStream = (uint8*)pJPEGStream;
    if (pStream == NULL || nStreamLength < 3 || pStream[0] != 0xFF ||
        pStream[1] != 0xD8)
    {
        return NULL;  // not a JPEG
    }
    int nIndex = 2;
    if (pStream[nIndex] == 0xFF)
    {
        // block header found, skip padding bytes
        while (nIndex < nStreamLength && pStream[nIndex] == 0xFF)
        {
            nIndex++;
        }
    }

    if (nIndex < nStreamLength && pStream[nIndex] != 0)
    {
        return &(pStream[nIndex - 1]);  // place on marker start
    }
    else
    {
        return NULL;
    }
}

// Inserts the specified string as a JPEG comment into the JPEG stream. Returns
// NULL in case of errors, a new JPEG stream otherwise The string is written as
// UTF-8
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

    uint8* pNewStream =
        new uint8[nStreamLength + utf8Length +
                  4];  // +4: two bytes marker, two bytes segment length

    memcpy(pNewStream, pJPEGStream, nSizeToMarker);

    // Comment segment marker
    pNewStream[nSizeToMarker] = 0xFF;
    pNewStream[nSizeToMarker + 1] = 0xFE;

    // Segment length
    int nCommentSegLen = 2 + utf8Length;
    pNewStream[nSizeToMarker + 2] = (uint8)(nCommentSegLen >> 8);
    pNewStream[nSizeToMarker + 3] = (uint8)(nCommentSegLen & 0xFF);

    // Comment and the rest of the JPEG stream
    memcpy(&(pNewStream[nSizeToMarker + 4]), pBuffer, utf8Length);
    memcpy(&(pNewStream[nSizeToMarker + 2 + nCommentSegLen]),
           &(((uint8*)pJPEGStream)[nSizeToMarker]),
           nStreamLength - nSizeToMarker);

    nStreamLength += nCommentSegLen + 2;

    delete[] pBuffer;

    return pNewStream;
}

// Gets the thumbnail as a 24 bpp BGR DIB, returns size of thumbnail in
// sizeThumb
static void* GetThumbnailDIB(CJPEGImage* pImage, CSize& sizeThumb)
{
    EProcessingFlags eFlags = pImage->GetLastProcessFlags();
    eFlags = (EProcessingFlags)(eFlags | PFLAG_HighQualityResampling);
    eFlags = (EProcessingFlags)(eFlags & ~PFLAG_AutoContrastSection);
    eFlags = (EProcessingFlags)(eFlags & ~PFLAG_KeepParams);
    CImageProcessingParams params = pImage->GetLastProcessParams();
    params.Sharpen = 0.0;
    double dZoom;
    sizeThumb =
        Helpers::GetImageRect(pImage->OrigWidth(), pImage->OrigHeight(), 160,
                              160, Helpers::ZM_FitToScreenNoZoom, dZoom);
    void* pDIB32bpp = pImage->GetThumbnailDIB(sizeThumb, params, eFlags);
    if (pDIB32bpp == NULL)
    {
        return NULL;
    }
    uint32 nSizeLinePadded = Helpers::DoPadding(sizeThumb.cx * 3, 4);
    uint32 nSizeBytes = nSizeLinePadded * sizeThumb.cy;
    char* pDIB24bpp = new char[nSizeBytes];
    CBasicProcessing::Convert32bppTo24bppDIB(sizeThumb.cx, sizeThumb.cy,
                                             pDIB24bpp, pDIB32bpp, false);
    return pDIB24bpp;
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

// Returns the compressed JPEG stream that must be freed by the caller. NULL in
// case of error.
static void* CompressAndSave(LPCWSTR sFileName,
                             CJPEGImage* pImage,
                             void* pData,
                             int nWidth,
                             int nHeight,
                             int nQuality,
                             TJSAMP eChromoSubsampling,
                             int& nJPEGStreamLen,
                             bool& tjFreeNeeded,
                             bool bCopyEXIF,
                             bool bDeleteThumbnail)
{
    nJPEGStreamLen = 0;
    tjFreeNeeded = true;
    bool bOutOfMemory;
    unsigned char* pTargetStream = (unsigned char*)TurboJpeg::Compress(
        pData, nWidth, nHeight, nJPEGStreamLen, bOutOfMemory, nQuality,
        pImage->GetJFIFDensityUnits(), pImage->GetJFIFXDensity(),
        pImage->GetJFIFYDensity(), eChromoSubsampling);
    if (pTargetStream == NULL || nJPEGStreamLen < 2)
    {
        if (pTargetStream != NULL)
        {
            TurboJpeg::Free(pTargetStream);
        }
        return NULL;
    }

    // If EXIF data is present, insert EXIF block (preserving JFIF header if
    // original image had explicit JFIF density)
    if (pImage->GetEXIFData() != NULL && bCopyEXIF)
    {
        const int cnAdditionalThumbBytes = 32000;
        int nEXIFBlockLenCorrection = 0;
        int nJFIFLength = GetJFIFBlockLength(pTargetStream, nJPEGStreamLen);
        bool bKeepJFIF =
            (nJFIFLength > 0) &&
            (pImage->GetJFIFDensityUnits() != 0 ||
             pImage->GetJFIFXDensity() != 1 || pImage->GetJFIFYDensity() != 1);
        int nPrefixLen = bKeepJFIF ? (2 + nJFIFLength) : 2;
        unsigned char* pNewStream =
            new unsigned char[nJPEGStreamLen + pImage->GetEXIFDataLength() +
                              cnAdditionalThumbBytes];
        memcpy(pNewStream, pTargetStream,
               nPrefixLen);  // copy SOI (and JFIF block if keeping explicit
                             // JFIF density)
        memcpy(pNewStream + nPrefixLen, pImage->GetEXIFData(),
               pImage->GetEXIFDataLength());  // copy EXIF block

        // Set image orientation back to normal orientation, we save the pixels
        // as displayed
        CEXIFReader exifReader(pNewStream + nPrefixLen,
                               pImage->GetEXIFDataLength(), IF_JPEG);
        exifReader.WriteImageOrientation(
            1);  // 1 means default orientation (unrotated)
        if (bDeleteThumbnail)
        {
            exifReader.DeleteThumbnail();
        }
        else if (exifReader.HasJPEGCompressedThumbnail())
        {
            // recreate EXIF thumbnail image
            CSize sizeThumb;
            void* pDIBThumb = GetThumbnailDIB(pImage, sizeThumb);
            if (pDIBThumb != NULL)
            {
                int nJPEGThumbStreamLen = 0;
                unsigned char* pJPEGThumb = (unsigned char*)TurboJpeg::Compress(
                    pDIBThumb, sizeThumb.cx, sizeThumb.cy, nJPEGThumbStreamLen,
                    bOutOfMemory, 70);
                if (pJPEGThumb != NULL)
                {
                    int nThumbJFIFLen =
                        GetJFIFBlockLength(pJPEGThumb, nJPEGThumbStreamLen);
                    nEXIFBlockLenCorrection =
                        nJPEGThumbStreamLen - nThumbJFIFLen -
                        exifReader.GetJPEGThumbStreamLen();
                    if (nEXIFBlockLenCorrection <= cnAdditionalThumbBytes &&
                        pImage->GetEXIFDataLength() + nEXIFBlockLenCorrection <
                            65536)
                    {
                        exifReader.UpdateJPEGThumbnail(
                            pJPEGThumb + 2 + nThumbJFIFLen,
                            nJPEGThumbStreamLen - 2 - nThumbJFIFLen,
                            nEXIFBlockLenCorrection, sizeThumb);
                    }
                    else
                    {
                        nEXIFBlockLenCorrection = 0;
                    }
                    TurboJpeg::Free(pJPEGThumb);
                }
                delete[] (char*)pDIBThumb;
            }
        }

        memcpy(pNewStream + nPrefixLen + pImage->GetEXIFDataLength() +
                   nEXIFBlockLenCorrection,
               pTargetStream + 2 + nJFIFLength,
               nJPEGStreamLen - 2 - nJFIFLength);
        TurboJpeg::Free(pTargetStream);
        pTargetStream = pNewStream;
        tjFreeNeeded = false;
        nJPEGStreamLen = nPrefixLen + pImage->GetEXIFDataLength() +
                         nEXIFBlockLenCorrection +
                         (nJPEGStreamLen - 2 - nJFIFLength);
    }

    // Take over existing JPEG comment from the old image
    LPCWSTR sComment = pImage->GetJPEGComment();
    if (sComment != NULL && sComment[0] != 0)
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
        pNewStream =
            InsertCommentBlock(pTargetStream, nJPEGStreamLen, sComment);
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

    bool bSuccess =
        (nJPEGStreamLen > 0) &&
        WriteBufferAtomically(sFileName, pTargetStream, (size_t)nJPEGStreamLen);
    if (!bSuccess)
    {
        if (tjFreeNeeded)
        {
            TurboJpeg::Free(pTargetStream);
        }
        else
        {
            delete[] pTargetStream;
        }
        return NULL;
    }

    // Success, return compressed JPEG stream
    return pTargetStream;
}

// pData must point to 24 bit BGR DIB
static bool SaveWebP(LPCWSTR sFileName,
                     void* pData,
                     int nWidth,
                     int nHeight,
                     bool bUseLosslessWEBP)
{
    bool bSuccess = false;
    uint8* pOutput = NULL;
    try
    {
        size_t nSize = 0;
        int nQuality = CSettingsProvider::This().WEBPSaveQuality();
        pOutput = (uint8*)WebpReaderWriter::Compress(
            (uint8*)pData, nWidth, nHeight, nSize, nQuality, bUseLosslessWEBP);
        if (pOutput != NULL && nSize > 0)
        {
            bSuccess = WriteBufferAtomically(sFileName, pOutput, nSize);
        }
    }
    catch (...)
    {
        bSuccess = false;
    }
    if (pOutput != NULL)
    {
        WebpReaderWriter::FreeMemory(pOutput);
    }
    return bSuccess;
}

// pData must point to top-down 24 bit BGR DIB
static bool SaveJXL(LPCWSTR sFileName,
                    CJPEGImage* pImage,
                    void* pData,
                    int nWidth,
                    int nHeight,
                    bool bUseLosslessJXL)
{
    bool bSuccess = false;
    try
    {
        JxlEncodeOptions options;
        options.quality = CSettingsProvider::This().JXLQuality();
        options.effort = CSettingsProvider::This().JXLEffort();
        options.lossless = bUseLosslessJXL;
        options.flipVertical = false;
        options.strideBytes = (size_t)Helpers::DoPadding(nWidth * 3, 4);

        std::vector<uint8_t> exifCopy;
        if (pImage != NULL && pImage->GetEXIFData() != NULL &&
            pImage->GetEXIFDataLength() > 10)
        {
            const uint8_t* pExifSrc =
                static_cast<const uint8_t*>(pImage->GetEXIFData());
            const size_t nExifLen = (size_t)pImage->GetEXIFDataLength();
            if (pExifSrc[0] == 0xFF && pExifSrc[1] == 0xE1 &&
                memcmp(pExifSrc + 4, "Exif\0\0", 6) == 0)
            {
                exifCopy.assign(pExifSrc, pExifSrc + nExifLen);
                // Reset orientation to normal (1) to match the saved pixels
                // and remove any embedded EXIF thumbnail that may be stale.
                CEXIFReader exifReader(exifCopy.data(), (int)exifCopy.size(),
                                       IF_JPEG);
                exifReader.WriteImageOrientation(1);
                exifReader.DeleteThumbnail();
                options.exifData = exifCopy.data() + 10;
                options.exifSize = exifCopy.size() - 10;
            }
        }

        std::vector<uint8_t> encoded;
        if (JxlReader::EncodeImage(pData, nWidth, nHeight, 3, options,
                                   encoded) &&
            !encoded.empty())
        {
            bSuccess = WriteBufferAtomically(sFileName, encoded.data(),
                                             encoded.size());
        }
    }
    catch (...)
    {
        bSuccess = false;
    }
    return bSuccess;
}

// pData must point to 24 bit BGR DIB
static bool SaveQOI(LPCWSTR sFileName, void* pData, int nWidth, int nHeight)
{
    bool bSuccess = false;
    uint8* pOutput = NULL;
    try
    {
        int nSize = 0;
        pOutput = (uint8*)QoiReaderWriter::Compress((uint8*)pData, nWidth,
                                                    nHeight, nSize);
        if (pOutput != NULL && nSize > 0)
        {
            bSuccess = WriteBufferAtomically(sFileName, pOutput, (size_t)nSize);
        }
    }
    catch (...)
    {
        bSuccess = false;
    }
    if (pOutput != NULL)
    {
        QoiReaderWriter::FreeMemory(pOutput);
    }
    return bSuccess;
}

// Copied from MS sample
static int GetEncoderClsid(const WCHAR* format, CLSID* pClsid)
{
    UINT num = 0;   // number of image encoders
    UINT size = 0;  // size of the image encoder array in bytes

    Gdiplus::GetImageEncodersSize(&num, &size);
    if (size == 0)
    {
        return -1;  // Failure
    }

    Gdiplus::ImageCodecInfo* pImageCodecInfo =
        (Gdiplus::ImageCodecInfo*)(malloc(size));
    if (pImageCodecInfo == NULL)
    {
        return -1;  // Failure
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
            return j;  // Success
        }
    }

    free(pImageCodecInfo);
    return -1;  // Failure
}

// Saves the given 24 bpp DIB data to the file name given using GDI+
static bool SaveGDIPlus(LPCWSTR sFileName,
                        EImageFormat eFileFormat,
                        void* pData,
                        int nWidth,
                        int nHeight)
{
    Gdiplus::Bitmap* pBitmap =
        new Gdiplus::Bitmap(nWidth, nHeight, Helpers::DoPadding(nWidth * 3, 4),
                            PixelFormat24bppRGB, (BYTE*)pData);
    if (pBitmap->GetLastStatus() != Gdiplus::Ok)
    {
        delete pBitmap;
        return false;
    }

    const wchar_t* sMIMEType = NULL;
    switch (eFileFormat)
    {
        case IF_WindowsBMP:
            sMIMEType = L"image/bmp";
            break;
        case IF_PNG:
            sMIMEType = L"image/png";
            break;
        case IF_TIFF:
            sMIMEType = L"image/tiff";
            break;
        default:
            break;
    }

    CLSID encoderClsid;
    int result =
        (sMIMEType == NULL) ? -1 : GetEncoderClsid(sMIMEType, &encoderClsid);
    if (result < 0)
    {
        delete pBitmap;
        return false;
    }

    // Reserve a unique sibling temp file, let GDI+ write into it, then
    // atomically replace target
    CString sTempFileName;
    HANDLE hTemp = CreateSiblingTempFile(sFileName, sTempFileName);
    if (hTemp == INVALID_HANDLE_VALUE)
    {
        delete pBitmap;
        return false;
    }
    ::CloseHandle(hTemp);

    bool bOk = pBitmap->Save((const wchar_t*)sTempFileName, &encoderClsid,
                             NULL) == Gdiplus::Ok;
    delete pBitmap;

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

//////////////////////////////////////////////////////////////////////////////////////////////
// CSaveImage
//////////////////////////////////////////////////////////////////////////////////////////////

bool CSaveImage::SaveImage(LPCWSTR sFileName,
                           CJPEGImage* pImage,
                           const CImageProcessingParams& procParams,
                           EProcessingFlags eFlags,
                           bool bFullSize,
                           bool bUseLosslessWEBP,
                           bool bCreateParameterDBEntry,
                           bool bUseLosslessJXL)
{
    pImage->EnableDimming(false);

    CSize imageSize;
    void* pDIB32bpp;

    if (bFullSize)
    {
        imageSize = pImage->OrigSize();
        pDIB32bpp = pImage->GetDIB(imageSize, imageSize, CPoint(0, 0),
                                   procParams, eFlags);
    }
    else
    {
        imageSize = CSize(pImage->DIBWidth(), pImage->DIBHeight());
        pDIB32bpp = pImage->DIBPixelsLastProcessed(true);
    }

    if (pDIB32bpp == NULL || imageSize.cx <= 0 || imageSize.cy <= 0)
    {
        pImage->EnableDimming(true);
        return false;
    }

    size_t nSizeLinePadded = (size_t)Helpers::DoPadding(imageSize.cx * 3, 4);
    if ((uint64_t)nSizeLinePadded * (uint64_t)imageSize.cy > (uint64_t)SIZE_MAX)
    {
        pImage->EnableDimming(true);
        return false;
    }
    size_t nSizeBytes = nSizeLinePadded * (size_t)imageSize.cy;
    char* pDIB24bpp = new (std::nothrow) char[nSizeBytes];
    if (pDIB24bpp == NULL)
    {
        pImage->EnableDimming(true);
        return false;
    }
    CBasicProcessing::Convert32bppTo24bppDIB(imageSize.cx, imageSize.cy,
                                             pDIB24bpp, pDIB32bpp, false);

    EImageFormat eFileFormat = Helpers::GetImageFormat(sFileName);
    bool bSuccess = false;
    __int64 nPixelHash = 0;
    if (eFileFormat == IF_JPEG || eFileFormat == IF_JPEG_Embedded)
    {
        // Save JPEG not over GDI+ - we want to keep the meta-data if there is
        // meta-data
        int nJPEGStreamLen;
        bool tjFreeNeeded;
        int nSaveQuality = CSettingsProvider::This().JPEGSaveQuality();
        TJSAMP eSaveSubsampling = TJSAMP_420;
        if (CSettingsProvider::This().PreserveJPEGQuality() &&
            pImage->InputJPEGQuality() > 0)
        {
            nSaveQuality = pImage->InputJPEGQuality();
            eSaveSubsampling = pImage->GetJPEGChromoSampling();
        }
        void* pCompressedJPEG =
            CompressAndSave(sFileName, pImage, pDIB24bpp, imageSize.cx,
                            imageSize.cy, nSaveQuality, eSaveSubsampling,
                            nJPEGStreamLen, tjFreeNeeded, true, !bFullSize);
        bSuccess = pCompressedJPEG != NULL;
        if (bSuccess)
        {
            nPixelHash =
                Helpers::CalculateJPEGFileHash(pCompressedJPEG, nJPEGStreamLen);
            if (tjFreeNeeded)
            {
                TurboJpeg::Free((unsigned char*)pCompressedJPEG);
            }
            else
            {
                delete[] (unsigned char*)pCompressedJPEG;
            }
        }
    }
    else
    {
        if (eFileFormat == IF_WEBP)
        {
            bSuccess = SaveWebP(sFileName, pDIB24bpp, imageSize.cx,
                                imageSize.cy, bUseLosslessWEBP);
        }
        else if (eFileFormat == IF_JXL)
        {
            bSuccess = SaveJXL(sFileName, pImage, pDIB24bpp, imageSize.cx,
                               imageSize.cy, bUseLosslessJXL);
        }
        else if (eFileFormat == IF_QOI)
        {
            bSuccess =
                SaveQOI(sFileName, pDIB24bpp, imageSize.cx, imageSize.cy);
        }
        else
        {
            bSuccess = SaveGDIPlus(sFileName, eFileFormat, pDIB24bpp,
                                   imageSize.cx, imageSize.cy);
        }
        if (bSuccess)
        {
            CJPEGImage tempImage(imageSize.cx, imageSize.cy, pDIB32bpp, NULL, 4,
                                 0, IF_Unknown, false, 0, 1, 0);
            nPixelHash = tempImage.GetUncompressedPixelHash();
            tempImage.DetachOriginalPixels();
        }
    }

    delete[] pDIB24bpp;
    pDIB24bpp = NULL;

    // Create database entry to avoid processing image again
    if (bSuccess && bCreateParameterDBEntry &&
        CSettingsProvider::This().CreateParamDBEntryOnSave())
    {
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
    pImage->EnableDimming(true);

    return bSuccess;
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
