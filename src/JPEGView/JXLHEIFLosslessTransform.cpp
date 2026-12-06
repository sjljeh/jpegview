#include "stdafx.h"
#include "JXLHEIFLosslessTransform.h"
#include "Helpers.h"
#include "MaxImageDef.h"
#include "jxl/decode.h"
#include "jxl/decode_cxx.h"
#include "libheif/heif.h"
#include "libheif/heif_properties.h"
#include <stdint.h>
#include <string.h>
#include <vector>

namespace
{

static const uint64_t kMaxTransformFileSize = 256ULL * 1024ULL * 1024ULL;
static const size_t kMaxIsoBoxNesting = 16;

// ============================================================================
// Common endian-safe / ARM-safe binary helpers
// ============================================================================

static constexpr uint32_t MakeFourCC(char a, char b, char c, char d)
{
    return ((uint32_t)(uint8_t)a << 24) | ((uint32_t)(uint8_t)b << 16) |
           ((uint32_t)(uint8_t)c << 8) | (uint32_t)(uint8_t)d;
}

static uint16_t ReadBE16(const uint8_t* p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint32_t ReadBE32(const uint8_t* p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint64_t ReadBE64(const uint8_t* p)
{
    return ((uint64_t)ReadBE32(p) << 32) | (uint64_t)ReadBE32(p + 4);
}

static void WriteBE16(uint8_t* p, uint16_t nVal)
{
    p[0] = (uint8_t)((nVal >> 8) & 0xFFU);
    p[1] = (uint8_t)(nVal & 0xFFU);
}

static void WriteBE32(uint8_t* p, uint32_t nVal)
{
    p[0] = (uint8_t)((nVal >> 24) & 0xFFU);
    p[1] = (uint8_t)((nVal >> 16) & 0xFFU);
    p[2] = (uint8_t)((nVal >> 8) & 0xFFU);
    p[3] = (uint8_t)(nVal & 0xFFU);
}

static void WriteBE64(uint8_t* p, uint64_t nVal)
{
    WriteBE32(p, (uint32_t)((nVal >> 32) & 0xFFFFFFFFULL));
    WriteBE32(p + 4, (uint32_t)(nVal & 0xFFFFFFFFULL));
}

static uint16_t ReadTIFF16(const uint8_t* p, bool bLittleEndian)
{
    if (bLittleEndian)
    {
        return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
    }
    return ReadBE16(p);
}

static uint32_t ReadTIFF32(const uint8_t* p, bool bLittleEndian)
{
    if (bLittleEndian)
    {
        return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
               ((uint32_t)p[3] << 24);
    }
    return ReadBE32(p);
}

static void WriteTIFF16(uint8_t* p, uint16_t nVal, bool bLittleEndian)
{
    if (bLittleEndian)
    {
        p[0] = (uint8_t)(nVal & 0xFFU);
        p[1] = (uint8_t)((nVal >> 8) & 0xFFU);
    }
    else
    {
        WriteBE16(p, nVal);
    }
}

static bool AdjustFileOffset(uint64_t nOldOffset,
                             int64_t nDelta,
                             int nFieldBytes,
                             uint64_t& nNewOffset)
{
    if (nDelta >= 0)
    {
        uint64_t uDelta = (uint64_t)nDelta;
        if (uDelta > UINT64_MAX - nOldOffset)
        {
            return false;
        }
        nNewOffset = nOldOffset + uDelta;
    }
    else
    {
        uint64_t uNegDelta = (uint64_t)(-(nDelta + 1)) + 1ULL;
        if (uNegDelta > nOldOffset)
        {
            return false;
        }
        nNewOffset = nOldOffset - uNegDelta;
    }
    if (nFieldBytes == 4 && nNewOffset > 0xFFFFFFFFULL)
    {
        return false;
    }
    return true;
}

// ============================================================================
// Dihedral group D4 orientation composition (EXIF / JXL / HEIF 1..8)
// ============================================================================
// 1 = Identity
// 2 = Flip horizontal (left <-> right)
// 3 = Rotate 180
// 4 = Flip vertical (top <-> bottom)
// 5 = Transpose (Rotate 90 CW then Flip horizontal)
// 6 = Rotate 90 CW
// 7 = Anti-transpose (Rotate 90 CW then Flip vertical)
// 8 = Rotate 270 CW (90 CCW)
//
// ComposeOrientation(first, second) returns the single orientation equivalent
// to applying `first` followed by `second`.

static int ComposeOrientation(int nFirst, int nSecond)
{
    static const int kConcat[8][8] = {
        {1, 2, 3, 4, 5, 6, 7, 8}, {2, 1, 4, 3, 8, 7, 6, 5},
        {3, 4, 1, 2, 7, 8, 5, 6}, {4, 3, 2, 1, 6, 5, 8, 7},
        {5, 6, 7, 8, 1, 2, 3, 4}, {6, 5, 8, 7, 4, 3, 2, 1},
        {7, 8, 5, 6, 3, 4, 1, 2}, {8, 7, 6, 5, 2, 1, 4, 3},
    };
    if (nFirst < 1 || nFirst > 8 || nSecond < 1 || nSecond > 8)
    {
        return 1;
    }
    return kConcat[nFirst - 1][nSecond - 1];
}

static int TransformationToOrientationOp(
    CJPEGLosslessTransform::ETransformation eTransform)
{
    switch (eTransform)
    {
        case CJPEGLosslessTransform::Rotate90:
            return 6;
        case CJPEGLosslessTransform::Rotate180:
            return 3;
        case CJPEGLosslessTransform::Rotate270:
            return 8;
        case CJPEGLosslessTransform::MirrorH:
            return 2;
        case CJPEGLosslessTransform::MirrorV:
            return 4;
        default:
            return 0;
    }
}

// ============================================================================
// Atomic file I/O (matches JPEGLosslessTransform.cpp)
// ============================================================================

static bool ReadEntireFile(LPCWSTR sFileName, std::vector<uint8_t>& outData)
{
    outData.clear();
    if (sFileName == NULL || sFileName[0] == 0)
    {
        return false;
    }

    HANDLE hFile =
        ::CreateFileW(sFileName, GENERIC_READ, FILE_SHARE_READ, NULL,
                      OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        return false;
    }

    long long nFileSize = Helpers::GetFileSize(hFile);
    if (nFileSize <= 0 || (uint64_t)nFileSize > kMaxTransformFileSize ||
        (uint64_t)nFileSize > (uint64_t)SIZE_MAX)
    {
        ::CloseHandle(hFile);
        return false;
    }

    size_t nSize = (size_t)nFileSize;
    try
    {
        outData.resize(nSize);
    }
    catch (...)
    {
        ::CloseHandle(hFile);
        outData.clear();
        return false;
    }

    size_t nTotalRead = 0;
    while (nTotalRead < nSize)
    {
        size_t nRemaining = nSize - nTotalRead;
        DWORD nChunk =
            (nRemaining > 0x40000000U) ? 0x40000000U : (DWORD)nRemaining;
        DWORD nBytesRead = 0;
        if (!::ReadFile(hFile, outData.data() + nTotalRead, nChunk, &nBytesRead,
                        NULL) ||
            nBytesRead == 0)
        {
            ::CloseHandle(hFile);
            outData.clear();
            return false;
        }
        nTotalRead += (size_t)nBytesRead;
    }

    ::CloseHandle(hFile);
    return true;
}

static HANDLE CreateSiblingTempFile(LPCWSTR sTargetFileName,
                                    CString& sTempFileName)
{
    DWORD nPid = ::GetCurrentProcessId();
    DWORD nTick = ::GetTickCount();
    for (unsigned int nAttempt = 0; nAttempt < 100; ++nAttempt)
    {
        sTempFileName.Format(L"%s.%x.%u.tmp", sTargetFileName,
                             (unsigned int)(nPid ^ nTick), nAttempt);
        HANDLE hFile = ::CreateFileW(sTempFileName, GENERIC_WRITE, 0, NULL,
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

static bool WriteFileAtomically(LPCWSTR sOutputFile,
                                LPCWSTR sTimestampSourceFile,
                                const std::vector<uint8_t>& data)
{
    if (sOutputFile == NULL || sOutputFile[0] == 0 || data.empty())
    {
        return false;
    }

    FILETIME lastWriteTime{};
    bool bRestoreWriteTime = false;
    LPCWSTR sTimeSrc = sOutputFile;
    HANDLE hExisting = ::CreateFileW(sTimeSrc, GENERIC_READ,
                                     FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                     OPEN_EXISTING, 0, NULL);
    if (hExisting == INVALID_HANDLE_VALUE && sTimestampSourceFile != NULL &&
        sTimestampSourceFile != sOutputFile)
    {
        hExisting = ::CreateFileW(sTimestampSourceFile, GENERIC_READ,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                  OPEN_EXISTING, 0, NULL);
    }
    if (hExisting != INVALID_HANDLE_VALUE)
    {
        bRestoreWriteTime =
            (::GetFileTime(hExisting, NULL, NULL, &lastWriteTime) != FALSE);
        ::CloseHandle(hExisting);
    }

    CString sTempFileName;
    HANDLE hFile = CreateSiblingTempFile(sOutputFile, sTempFileName);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        return false;
    }

    bool bOk = true;
    size_t nTotalWritten = 0;
    while (nTotalWritten < data.size())
    {
        size_t nRemaining = data.size() - nTotalWritten;
        DWORD nChunk =
            (nRemaining > 0x40000000U) ? 0x40000000U : (DWORD)nRemaining;
        DWORD nBytesWritten = 0;
        if (!::WriteFile(hFile, data.data() + nTotalWritten, nChunk,
                         &nBytesWritten, NULL) ||
            nBytesWritten != nChunk)
        {
            bOk = false;
            break;
        }
        nTotalWritten += (size_t)nBytesWritten;
    }

    if (bOk && bRestoreWriteTime)
    {
        ::SetFileTime(hFile, NULL, NULL, &lastWriteTime);
    }

    ::CloseHandle(hFile);

    if (bOk)
    {
        if (!::MoveFileExW(sTempFileName, sOutputFile,
                           MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        {
            bOk = false;
        }
    }

    if (!bOk)
    {
        ::DeleteFileW(sTempFileName);
    }

    return bOk;
}

// ============================================================================
// ISO BMFF box parsing and serialization helpers
// ============================================================================

struct IsoBoxInfo
{
    uint64_t nOffset;
    uint64_t nHeaderSize;
    uint64_t nTotalSize;
    uint32_t nType;
    bool bSizeZero;
    bool bLargeSize;
};

static bool ParseIsoBoxHeader(const uint8_t* pData,
                              uint64_t nOffset,
                              uint64_t nContainerEnd,
                              IsoBoxInfo& outBox)
{
    outBox = {};
    if (nContainerEnd > (uint64_t)SIZE_MAX || nOffset > nContainerEnd ||
        nContainerEnd - nOffset < 8ULL)
    {
        return false;
    }

    uint32_t nRawSize = ReadBE32(pData + (size_t)nOffset);
    uint32_t nType = ReadBE32(pData + (size_t)nOffset + 4);
    uint64_t nHeaderSize = 8ULL;
    uint64_t nTotalSize = 0;
    bool bSizeZero = false;
    bool bLargeSize = false;

    if (nRawSize == 1U)
    {
        if (nContainerEnd - nOffset < 16ULL)
        {
            return false;
        }
        nHeaderSize = 16ULL;
        nTotalSize = ReadBE64(pData + (size_t)nOffset + 8);
        bLargeSize = true;
        if (nTotalSize < nHeaderSize)
        {
            return false;
        }
    }
    else if (nRawSize == 0U)
    {
        nTotalSize = nContainerEnd - nOffset;
        bSizeZero = true;
    }
    else
    {
        nTotalSize = (uint64_t)nRawSize;
        if (nTotalSize < nHeaderSize)
        {
            return false;
        }
    }

    if (nType == MakeFourCC('u', 'u', 'i', 'd'))
    {
        if (nTotalSize < nHeaderSize + 16ULL)
        {
            return false;
        }
        nHeaderSize += 16ULL;
    }

    if (nTotalSize > nContainerEnd - nOffset)
    {
        return false;
    }

    outBox.nOffset = nOffset;
    outBox.nHeaderSize = nHeaderSize;
    outBox.nTotalSize = nTotalSize;
    outBox.nType = nType;
    outBox.bSizeZero = bSizeZero;
    outBox.bLargeSize = bLargeSize;
    return true;
}

static bool AppendIsoBoxWithHeader(const uint8_t* pOrigData,
                                   const IsoBoxInfo& origBox,
                                   const uint8_t* pPayload,
                                   size_t nPayloadSize,
                                   std::vector<uint8_t>& outBuf)
{
    uint64_t nNewTotalSize = origBox.nHeaderSize + (uint64_t)nPayloadSize;
    if (nNewTotalSize < origBox.nHeaderSize)
    {
        return false;
    }

    size_t nHeaderStart = outBuf.size();
    outBuf.insert(outBuf.end(), pOrigData + (size_t)origBox.nOffset,
                  pOrigData + (size_t)(origBox.nOffset + origBox.nHeaderSize));

    if (origBox.bSizeZero)
    {
        WriteBE32(outBuf.data() + nHeaderStart, 0U);
    }
    else if (origBox.bLargeSize)
    {
        WriteBE32(outBuf.data() + nHeaderStart, 1U);
        WriteBE64(outBuf.data() + nHeaderStart + 8, nNewTotalSize);
    }
    else
    {
        if (nNewTotalSize > 0xFFFFFFFFULL)
        {
            return false;
        }
        WriteBE32(outBuf.data() + nHeaderStart, (uint32_t)nNewTotalSize);
    }

    if (nPayloadSize > 0)
    {
        outBuf.insert(outBuf.end(), pPayload, pPayload + nPayloadSize);
    }
    return true;
}

// Updates TIFF IFD0 orientation tag (0x0112) in-place if present.
static void TryPatchTiffOrientationInPlace(uint8_t* pTiff,
                                           size_t nTiffSize,
                                           int nNewOrientation)
{
    if (pTiff == NULL || nTiffSize < 14 || nNewOrientation < 1 ||
        nNewOrientation > 8)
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

    if (ReadTIFF16(pTiff + 2, bLittleEndian) != 42U)
    {
        return;
    }

    uint32_t nIfdOffset = ReadTIFF32(pTiff + 4, bLittleEndian);
    if ((uint64_t)nIfdOffset > nTiffSize || nTiffSize - nIfdOffset < 2)
    {
        return;
    }

    uint16_t nNumEntries = ReadTIFF16(pTiff + nIfdOffset, bLittleEndian);
    uint64_t nEntriesStart = (uint64_t)nIfdOffset + 2ULL;
    uint64_t nEntriesBytes = (uint64_t)nNumEntries * 12ULL;
    if (nEntriesStart > nTiffSize || nEntriesBytes > nTiffSize - nEntriesStart)
    {
        return;
    }

    for (uint16_t i = 0; i < nNumEntries; ++i)
    {
        uint8_t* pEntry = pTiff + (size_t)nEntriesStart + (size_t)i * 12;
        uint16_t nTag = ReadTIFF16(pEntry, bLittleEndian);
        if (nTag == 0x0112U)
        {
            uint16_t nType = ReadTIFF16(pEntry + 2, bLittleEndian);
            uint32_t nCount = ReadTIFF32(pEntry + 4, bLittleEndian);
            if (nType == 3U && nCount == 1U)
            {
                WriteTIFF16(pEntry + 8, (uint16_t)nNewOrientation,
                            bLittleEndian);
            }
            return;
        }
    }
}

// ============================================================================
// JXL codestream bit reader/writer & orientation editor (ISO/IEC 18181-1/-2)
// ============================================================================

struct JxlBitReader
{
    const uint8_t* pData;
    size_t nTotalBits;
    size_t nBitPos;

    bool ReadBits(size_t nCount, uint32_t& nOut)
    {
        if (nCount == 0)
        {
            nOut = 0;
            return true;
        }
        if (nCount > 32 || nCount > nTotalBits - nBitPos)
        {
            return false;
        }
        uint32_t nVal = 0;
        for (size_t i = 0; i < nCount; ++i)
        {
            size_t nPos = nBitPos + i;
            uint32_t nBit = (uint32_t)((pData[nPos >> 3] >> (nPos & 7)) & 1U);
            nVal |= (nBit << i);
        }
        nBitPos += nCount;
        nOut = nVal;
        return true;
    }

    bool ReadBool(bool& bOut)
    {
        uint32_t nVal = 0;
        if (!ReadBits(1, nVal))
        {
            return false;
        }
        bOut = (nVal != 0);
        return true;
    }

    bool SkipBits(size_t nCount)
    {
        if (nCount > nTotalBits - nBitPos)
        {
            return false;
        }
        nBitPos += nCount;
        return true;
    }
};

struct JxlBitWriter
{
    std::vector<uint8_t> bytes;
    size_t nBitCount;

    void WriteBits(size_t nCount, uint32_t nVal)
    {
        for (size_t i = 0; i < nCount; ++i)
        {
            if ((nBitCount & 7) == 0)
            {
                bytes.push_back(0);
            }
            if (((nVal >> i) & 1U) != 0)
            {
                bytes[nBitCount >> 3] |= (uint8_t)(1U << (nBitCount & 7));
            }
            ++nBitCount;
        }
    }

    void CopyBits(const uint8_t* pSrc, size_t nSrcStartBit, size_t nCount)
    {
        for (size_t i = 0; i < nCount; ++i)
        {
            size_t nPos = nSrcStartBit + i;
            uint32_t nBit = (uint32_t)((pSrc[nPos >> 3] >> (nPos & 7)) & 1U);
            WriteBits(1, nBit);
        }
    }

    bool AppendAlignedTail(const uint8_t* pSrc,
                           size_t nSrcBytes,
                           size_t nSrcBitPos)
    {
        if ((nBitCount & 7) != (nSrcBitPos & 7))
        {
            return false;
        }
        size_t nTotalSrcBits = nSrcBytes * 8;
        if (nSrcBitPos > nTotalSrcBits)
        {
            return false;
        }
        if ((nSrcBitPos & 7) != 0)
        {
            size_t nRemBits = 8 - (nSrcBitPos & 7);
            if (nRemBits > nTotalSrcBits - nSrcBitPos)
            {
                return false;
            }
            CopyBits(pSrc, nSrcBitPos, nRemBits);
            nSrcBitPos += nRemBits;
        }
        size_t nSrcBytePos = nSrcBitPos >> 3;
        if (nSrcBytePos < nSrcBytes)
        {
            bytes.insert(bytes.end(), pSrc + nSrcBytePos, pSrc + nSrcBytes);
            nBitCount += (nSrcBytes - nSrcBytePos) * 8;
        }
        return true;
    }
};

struct JxlU32Spec
{
    bool bDirect;
    uint32_t nValOrBits;
    uint32_t nOffset;
};

static bool JxlReadU32(JxlBitReader& br,
                       const JxlU32Spec aSpecs[4],
                       uint32_t& nOut)
{
    uint32_t nSelector = 0;
    if (!br.ReadBits(2, nSelector))
    {
        return false;
    }
    const JxlU32Spec& spec = aSpecs[nSelector];
    if (spec.bDirect)
    {
        nOut = spec.nValOrBits;
        return true;
    }
    uint32_t nExtra = 0;
    if (!br.ReadBits(spec.nValOrBits, nExtra))
    {
        return false;
    }
    nOut = nExtra + spec.nOffset;
    return true;
}

static bool JxlReadEnum(JxlBitReader& br, uint32_t& nOut)
{
    static const JxlU32Spec kEnumSpecs[4] = {
        {true, 0, 0}, {true, 1, 0}, {false, 4, 2}, {false, 6, 18}};
    return JxlReadU32(br, kEnumSpecs, nOut);
}

static bool JxlSkipSizeHeader(JxlBitReader& br)
{
    static const JxlU32Spec kDimSpecs[4] = {
        {false, 9, 1}, {false, 13, 1}, {false, 18, 1}, {false, 30, 1}};
    bool bSmall = false;
    if (!br.ReadBool(bSmall))
    {
        return false;
    }
    if (bSmall)
    {
        if (!br.SkipBits(5))
        {
            return false;
        }
    }
    else
    {
        uint32_t nY = 0;
        if (!JxlReadU32(br, kDimSpecs, nY))
        {
            return false;
        }
    }

    uint32_t nRatio = 0;
    if (!br.ReadBits(3, nRatio))
    {
        return false;
    }
    if (nRatio == 0)
    {
        if (bSmall)
        {
            if (!br.SkipBits(5))
            {
                return false;
            }
        }
        else
        {
            uint32_t nX = 0;
            if (!JxlReadU32(br, kDimSpecs, nX))
            {
                return false;
            }
        }
    }
    return true;
}

static bool JxlSkipBitDepth(JxlBitReader& br)
{
    static const JxlU32Spec kIntBitsSpecs[4] = {
        {true, 8, 0}, {true, 10, 0}, {true, 12, 0}, {false, 6, 1}};
    static const JxlU32Spec kFloatBitsSpecs[4] = {
        {true, 32, 0}, {true, 16, 0}, {true, 24, 0}, {false, 6, 1}};
    bool bFloat = false;
    if (!br.ReadBool(bFloat))
    {
        return false;
    }
    uint32_t nBits = 0;
    if (!bFloat)
    {
        return JxlReadU32(br, kIntBitsSpecs, nBits);
    }
    if (!JxlReadU32(br, kFloatBitsSpecs, nBits))
    {
        return false;
    }
    return br.SkipBits(4);
}

static bool JxlSkipExtraChannelInfo(JxlBitReader& br)
{
    static const JxlU32Spec kDimShiftSpecs[4] = {
        {true, 0, 0}, {true, 3, 0}, {true, 4, 0}, {false, 3, 1}};
    static const JxlU32Spec kNameLenSpecs[4] = {
        {true, 0, 0}, {false, 4, 0}, {false, 5, 16}, {false, 10, 48}};
    static const JxlU32Spec kCfaSpecs[4] = {
        {true, 1, 0}, {false, 2, 0}, {false, 4, 3}, {false, 8, 19}};

    bool bAllDefault = false;
    if (!br.ReadBool(bAllDefault))
    {
        return false;
    }
    if (bAllDefault)
    {
        return true;
    }

    uint32_t nType = 0;
    if (!JxlReadEnum(br, nType))
    {
        return false;
    }
    if (!JxlSkipBitDepth(br))
    {
        return false;
    }
    uint32_t nDimShift = 0;
    if (!JxlReadU32(br, kDimShiftSpecs, nDimShift))
    {
        return false;
    }
    uint32_t nNameLen = 0;
    if (!JxlReadU32(br, kNameLenSpecs, nNameLen))
    {
        return false;
    }
    if (!br.SkipBits((size_t)nNameLen * 8))
    {
        return false;
    }
    if (nType == (uint32_t)JXL_CHANNEL_ALPHA)
    {
        bool bAssoc = false;
        if (!br.ReadBool(bAssoc))
        {
            return false;
        }
    }
    if (nType == (uint32_t)JXL_CHANNEL_SPOT_COLOR)
    {
        if (!br.SkipBits(4 * 16))
        {
            return false;
        }
    }
    if (nType == (uint32_t)JXL_CHANNEL_CFA)
    {
        uint32_t nCfa = 0;
        if (!JxlReadU32(br, kCfaSpecs, nCfa))
        {
            return false;
        }
    }
    return true;
}

static bool JxlSkipCustomXY(JxlBitReader& br)
{
    static const JxlU32Spec kXYSpecs[4] = {{false, 19, 0},
                                           {false, 19, 524288},
                                           {false, 20, 1048576},
                                           {false, 21, 2097152}};
    uint32_t nX = 0;
    uint32_t nY = 0;
    return JxlReadU32(br, kXYSpecs, nX) && JxlReadU32(br, kXYSpecs, nY);
}

static bool JxlSkipColorEncoding(JxlBitReader& br)
{
    bool bAllDefault = false;
    if (!br.ReadBool(bAllDefault))
    {
        return false;
    }
    if (bAllDefault)
    {
        return true;
    }

    bool bWantIcc = false;
    if (!br.ReadBool(bWantIcc))
    {
        return false;
    }
    uint32_t nColorSpace = 0;
    if (!JxlReadEnum(br, nColorSpace))
    {
        return false;
    }
    if (bWantIcc)
    {
        return true;
    }

    // White point is implicit only for XYB.
    if (nColorSpace != (uint32_t)JXL_COLOR_SPACE_XYB)
    {
        uint32_t nWhitePoint = 0;
        if (!JxlReadEnum(br, nWhitePoint))
        {
            return false;
        }
        if (nWhitePoint == (uint32_t)JXL_WHITE_POINT_CUSTOM)
        {
            if (!JxlSkipCustomXY(br))
            {
                return false;
            }
        }
    }

    // Primaries are present unless Gray or XYB.
    if (nColorSpace != (uint32_t)JXL_COLOR_SPACE_GRAY &&
        nColorSpace != (uint32_t)JXL_COLOR_SPACE_XYB)
    {
        uint32_t nPrimaries = 0;
        if (!JxlReadEnum(br, nPrimaries))
        {
            return false;
        }
        if (nPrimaries == (uint32_t)JXL_PRIMARIES_CUSTOM)
        {
            if (!JxlSkipCustomXY(br) || !JxlSkipCustomXY(br) ||
                !JxlSkipCustomXY(br))
            {
                return false;
            }
        }
    }

    // CustomTransferFunction is implicit for XYB.
    if (nColorSpace != (uint32_t)JXL_COLOR_SPACE_XYB)
    {
        bool bHaveGamma = false;
        if (!br.ReadBool(bHaveGamma))
        {
            return false;
        }
        if (bHaveGamma)
        {
            if (!br.SkipBits(24))
            {
                return false;
            }
        }
        else
        {
            uint32_t nTf = 0;
            if (!JxlReadEnum(br, nTf))
            {
                return false;
            }
        }
    }

    uint32_t nIntent = 0;
    return JxlReadEnum(br, nIntent);
}

// Rewrites only the orientation field in a naked JXL codestream.
// Guarantees byte-aligned shift delta of 0, +3, or +7 bytes so extensions,
// CustomTransformData, compressed ICC profile, zero-padding, and all frames
// remain bit-for-bit intact without re-encoding or bit-shifting the tail.
static bool TransformJXLCodestream(const uint8_t* pCodestream,
                                   size_t nSize,
                                   int nOp,
                                   std::vector<uint8_t>& outCodestream,
                                   int& nOutNewOrientation)
{
    outCodestream.clear();
    nOutNewOrientation = 0;
    if (pCodestream == NULL || nSize < 4 || pCodestream[0] != 0xFF ||
        pCodestream[1] != 0x0A)
    {
        return false;
    }

    const uint8_t* pBits = pCodestream + 2;
    size_t nBitBytes = nSize - 2;
    if (nBitBytes > SIZE_MAX / 8)
    {
        return false;
    }

    JxlBitReader br{};
    br.pData = pBits;
    br.nTotalBits = nBitBytes * 8;
    br.nBitPos = 0;

    if (!JxlSkipSizeHeader(br))
    {
        return false;
    }

    size_t nMetaStartBit = br.nBitPos;
    bool bAllDefault = false;
    if (!br.ReadBool(bAllDefault))
    {
        return false;
    }

    if (bAllDefault)
    {
        // Case A: ImageMetadata was a single 1-bit `all_default = true`.
        // Expand to explicit 25-bit ImageMetadata (+24 bits = +3 bytes exact)
        // by encoding bits_per_sample=8 via selector 3 (BitsOffset(6,1): 7+1).
        int nNewOrient = ComposeOrientation(1, nOp);
        nOutNewOrientation = nNewOrient;

        JxlBitWriter bw{};
        bw.bytes.reserve(nBitBytes + 3);
        bw.nBitCount = 0;
        bw.CopyBits(pBits, 0, nMetaStartBit);
        bw.WriteBits(1, 0U);                          // all_default = false
        bw.WriteBits(1, 1U);                          // extra_fields = true
        bw.WriteBits(3, (uint32_t)(nNewOrient - 1));  // orientation - 1
        bw.WriteBits(1, 0U);                          // have_intrinsic_size = 0
        bw.WriteBits(1, 0U);                          // have_preview = 0
        bw.WriteBits(1, 0U);                          // have_animation = 0
        bw.WriteBits(1, 0U);                          // floating_point = 0
        bw.WriteBits(2, 3U);                          // bits_per_sample sel 3
        bw.WriteBits(6, 7U);                          // 7 + 1 = 8 bits/sample
        bw.WriteBits(1, 1U);                          // modular_16bit_suff = 1
        bw.WriteBits(2, 0U);                          // num_extra_channels = 0
        bw.WriteBits(1, 1U);                          // xyb_encoded = true
        bw.WriteBits(1, 1U);                          // color_encoding default
        bw.WriteBits(1, 1U);                          // tone_mapping default
        bw.WriteBits(2, 0U);                          // extensions = U64(0)

        if (!bw.AppendAlignedTail(pBits, nBitBytes, nMetaStartBit + 1))
        {
            return false;
        }

        outCodestream.reserve(2 + bw.bytes.size());
        outCodestream.push_back(0xFF);
        outCodestream.push_back(0x0A);
        outCodestream.insert(outCodestream.end(), bw.bytes.begin(),
                             bw.bytes.end());
        return true;
    }

    size_t nExtraFieldsBit = br.nBitPos;
    bool bExtraFields = false;
    if (!br.ReadBool(bExtraFields))
    {
        return false;
    }

    if (bExtraFields)
    {
        // Case B: orientation bits already exist; patch 3 bits in place.
        size_t nOrientBitPos = br.nBitPos;
        uint32_t nOldOrientMinus1 = 0;
        if (!br.ReadBits(3, nOldOrientMinus1))
        {
            return false;
        }
        int nOldOrient = (int)nOldOrientMinus1 + 1;
        int nNewOrient = ComposeOrientation(nOldOrient, nOp);
        nOutNewOrientation = nNewOrient;

        outCodestream.assign(pCodestream, pCodestream + nSize);
        uint32_t nEncoded = (uint32_t)(nNewOrient - 1);
        for (size_t i = 0; i < 3; ++i)
        {
            size_t nPos = nOrientBitPos + i;
            uint8_t nMask = (uint8_t)(1U << (nPos & 7));
            if (((nEncoded >> i) & 1U) != 0)
            {
                outCodestream[2 + (nPos >> 3)] |= nMask;
            }
            else
            {
                outCodestream[2 + (nPos >> 3)] &= (uint8_t)(~nMask);
            }
        }
        return true;
    }

    // Case C: all_default == false, extra_fields == false.
    // Flip extra_fields to 1, insert 6 bits (orientation + 3 false flags),
    // and after color_encoding insert explicit 50-bit default ToneMapping
    // (total +56 bits = +7 bytes exact, preserving byte alignment for
    // extensions, CustomTransformData, ICC stream, padding, and all frames).
    if (!JxlSkipBitDepth(br))
    {
        return false;
    }
    bool bMod16 = false;
    if (!br.ReadBool(bMod16))
    {
        return false;
    }
    static const JxlU32Spec kExtraChanSpecs[4] = {
        {true, 0, 0}, {true, 1, 0}, {false, 4, 2}, {false, 12, 1}};
    uint32_t nNumExtraChannels = 0;
    if (!JxlReadU32(br, kExtraChanSpecs, nNumExtraChannels))
    {
        return false;
    }
    for (uint32_t i = 0; i < nNumExtraChannels; ++i)
    {
        if (!JxlSkipExtraChannelInfo(br))
        {
            return false;
        }
    }
    bool bXybEncoded = false;
    if (!br.ReadBool(bXybEncoded))
    {
        return false;
    }
    if (!JxlSkipColorEncoding(br))
    {
        return false;
    }

    size_t nAfterColorBit = br.nBitPos;
    int nNewOrient = ComposeOrientation(1, nOp);
    nOutNewOrientation = nNewOrient;

    JxlBitWriter bw{};
    bw.bytes.reserve(nBitBytes + 7);
    bw.nBitCount = 0;
    bw.CopyBits(pBits, 0, nExtraFieldsBit);
    bw.WriteBits(1, 1U);                          // extra_fields = true
    bw.WriteBits(3, (uint32_t)(nNewOrient - 1));  // orientation - 1
    bw.WriteBits(1, 0U);                          // have_intrinsic_size = 0
    bw.WriteBits(1, 0U);                          // have_preview = 0
    bw.WriteBits(1, 0U);                          // have_animation = 0
    bw.CopyBits(pBits, nExtraFieldsBit + 1,
                nAfterColorBit - (nExtraFieldsBit + 1));

    // Explicit default ToneMapping bundle (50 bits):
    // all_default=0, intensity_target=255.0 (F16 0x5BF8), min_nits=0.0,
    // relative_to_max_display=0, linear_below=0.0.
    bw.WriteBits(1, 0U);
    bw.WriteBits(16, 0x5BF8U);
    bw.WriteBits(16, 0x0000U);
    bw.WriteBits(1, 0U);
    bw.WriteBits(16, 0x0000U);

    if (!bw.AppendAlignedTail(pBits, nBitBytes, nAfterColorBit))
    {
        return false;
    }

    outCodestream.reserve(2 + bw.bytes.size());
    outCodestream.push_back(0xFF);
    outCodestream.push_back(0x0A);
    outCodestream.insert(outCodestream.end(), bw.bytes.begin(), bw.bytes.end());
    return true;
}

static bool ValidateJXLBuffer(const uint8_t* pData,
                              size_t nSize,
                              int nExpectedOrientation)
{
    JxlDecoderPtr dec = JxlDecoderMake(nullptr);
    if (dec.get() == nullptr)
    {
        return false;
    }
    if (JXL_DEC_SUCCESS != JxlDecoderSetKeepOrientation(dec.get(), JXL_TRUE))
    {
        return false;
    }
    if (JXL_DEC_SUCCESS !=
        JxlDecoderSubscribeEvents(dec.get(), JXL_DEC_BASIC_INFO |
                                                 JXL_DEC_COLOR_ENCODING |
                                                 JXL_DEC_FRAME))
    {
        return false;
    }
    if (JXL_DEC_SUCCESS != JxlDecoderSetInput(dec.get(), pData, nSize))
    {
        return false;
    }
    JxlDecoderCloseInput(dec.get());

    bool bGotBasicInfo = false;
    bool bGotColorEncoding = false;
    bool bGotFrame = false;

    for (;;)
    {
        JxlDecoderStatus status = JxlDecoderProcessInput(dec.get());
        if (status == JXL_DEC_BASIC_INFO)
        {
            JxlBasicInfo info{};
            if (JXL_DEC_SUCCESS != JxlDecoderGetBasicInfo(dec.get(), &info))
            {
                return false;
            }
            if ((int)info.orientation != nExpectedOrientation ||
                info.xsize == 0 || info.ysize == 0 ||
                info.xsize > MAX_IMAGE_DIMENSION ||
                info.ysize > MAX_IMAGE_DIMENSION ||
                (double)info.xsize * (double)info.ysize > MAX_IMAGE_PIXELS)
            {
                return false;
            }
            bGotBasicInfo = true;
        }
        else if (status == JXL_DEC_COLOR_ENCODING)
        {
            bGotColorEncoding = true;
        }
        else if (status == JXL_DEC_FRAME)
        {
            bGotFrame = true;
            break;
        }
        else if (status == JXL_DEC_SUCCESS)
        {
            break;
        }
        else
        {
            return false;
        }
    }

    return bGotBasicInfo && bGotColorEncoding && bGotFrame;
}

static bool TransformJXLContainer(const std::vector<uint8_t>& input,
                                  int nOp,
                                  std::vector<uint8_t>& output,
                                  int& nOutNewOrientation)
{
    output.clear();
    nOutNewOrientation = 0;

    std::vector<IsoBoxInfo> topBoxes;
    uint64_t nPos = 0;
    uint64_t nEnd = (uint64_t)input.size();
    while (nPos < nEnd)
    {
        IsoBoxInfo box{};
        if (!ParseIsoBoxHeader(input.data(), nPos, nEnd, box))
        {
            return false;
        }
        topBoxes.push_back(box);
        nPos += box.nTotalSize;
    }

    std::vector<size_t> jxlcIndices;
    std::vector<size_t> jxlpIndices;
    for (size_t i = 0; i < topBoxes.size(); ++i)
    {
        if (topBoxes[i].nType == MakeFourCC('j', 'x', 'l', 'c'))
        {
            jxlcIndices.push_back(i);
        }
        else if (topBoxes[i].nType == MakeFourCC('j', 'x', 'l', 'p'))
        {
            jxlpIndices.push_back(i);
        }
    }

    if (jxlcIndices.size() == 1 && jxlpIndices.empty())
    {
        const IsoBoxInfo& jxlcBox = topBoxes[jxlcIndices[0]];
        uint64_t nPayloadStart = jxlcBox.nOffset + jxlcBox.nHeaderSize;
        size_t nPayloadSize =
            (size_t)(jxlcBox.nTotalSize - jxlcBox.nHeaderSize);

        std::vector<uint8_t> newCodestream;
        if (!TransformJXLCodestream(input.data() + (size_t)nPayloadStart,
                                    nPayloadSize, nOp, newCodestream,
                                    nOutNewOrientation))
        {
            return false;
        }

        output.reserve(input.size() + 8);
        output.insert(output.end(), input.begin(),
                      input.begin() + (ptrdiff_t)jxlcBox.nOffset);
        if (!AppendIsoBoxWithHeader(input.data(), jxlcBox, newCodestream.data(),
                                    newCodestream.size(), output))
        {
            return false;
        }
        output.insert(
            output.end(),
            input.begin() + (ptrdiff_t)(jxlcBox.nOffset + jxlcBox.nTotalSize),
            input.end());
    }
    else if (jxlcIndices.empty() && !jxlpIndices.empty())
    {
        // Assemble the minimum prefix of jxlp boxes needed to cover the JXL
        // header (almost always just jxlp[0]).
        std::vector<uint8_t> prefixCodestream;
        std::vector<uint8_t> transformedPrefix;
        size_t nMergedCount = 0;
        bool bMergedIsLast = false;

        for (size_t k = 0; k < jxlpIndices.size(); ++k)
        {
            const IsoBoxInfo& jb = topBoxes[jxlpIndices[k]];
            uint64_t nPayloadSize = jb.nTotalSize - jb.nHeaderSize;
            if (nPayloadSize < 4ULL)
            {
                return false;
            }
            uint64_t nPayloadStart = jb.nOffset + jb.nHeaderSize;
            uint32_t nIdxField = ReadBE32(input.data() + (size_t)nPayloadStart);
            if ((nIdxField & 0x7FFFFFFFU) != (uint32_t)k)
            {
                return false;
            }
            bMergedIsLast = ((nIdxField & 0x80000000U) != 0);
            prefixCodestream.insert(
                prefixCodestream.end(),
                input.begin() + (ptrdiff_t)(nPayloadStart + 4),
                input.begin() + (ptrdiff_t)(jb.nOffset + jb.nTotalSize));

            if (TransformJXLCodestream(prefixCodestream.data(),
                                       prefixCodestream.size(), nOp,
                                       transformedPrefix, nOutNewOrientation))
            {
                nMergedCount = k + 1;
                break;
            }
        }

        if (nMergedCount == 0)
        {
            return false;
        }

        output.reserve(input.size() + 8);
        size_t nJxlpCursor = 0;
        uint32_t nNextOutIndex = 0;
        for (size_t i = 0; i < topBoxes.size(); ++i)
        {
            const IsoBoxInfo& box = topBoxes[i];
            if (nJxlpCursor < jxlpIndices.size() &&
                i == jxlpIndices[nJxlpCursor])
            {
                if (nJxlpCursor == 0)
                {
                    std::vector<uint8_t> payload;
                    payload.resize(4 + transformedPrefix.size());
                    uint32_t nHeaderIdx =
                        bMergedIsLast ? 0x80000000U : 0x00000000U;
                    WriteBE32(payload.data(), nHeaderIdx);
                    if (!transformedPrefix.empty())
                    {
                        memcpy(payload.data() + 4, transformedPrefix.data(),
                               transformedPrefix.size());
                    }
                    if (!AppendIsoBoxWithHeader(input.data(), box,
                                                payload.data(), payload.size(),
                                                output))
                    {
                        return false;
                    }
                    nNextOutIndex = 1;
                }
                else if (nJxlpCursor >= nMergedCount)
                {
                    if (box.nTotalSize - box.nHeaderSize < 4ULL)
                    {
                        return false;
                    }
                    uint64_t nPayloadStart = box.nOffset + box.nHeaderSize;
                    uint32_t nOrigIdx =
                        ReadBE32(input.data() + (size_t)nPayloadStart);
                    uint32_t nNewIdx = (nOrigIdx & 0x80000000U) |
                                       (nNextOutIndex & 0x7FFFFFFFU);
                    size_t nBoxOutStart = output.size();
                    output.insert(
                        output.end(), input.begin() + (ptrdiff_t)box.nOffset,
                        input.begin() +
                            (ptrdiff_t)(box.nOffset + box.nTotalSize));
                    WriteBE32(
                        output.data() + nBoxOutStart + (size_t)box.nHeaderSize,
                        nNewIdx);
                    ++nNextOutIndex;
                }
                ++nJxlpCursor;
            }
            else
            {
                output.insert(
                    output.end(), input.begin() + (ptrdiff_t)box.nOffset,
                    input.begin() + (ptrdiff_t)(box.nOffset + box.nTotalSize));
            }
        }
    }
    else
    {
        return false;
    }

    // Keep any uncompressed container 'Exif' box orientation tag in sync.
    uint64_t nOutPos = 0;
    uint64_t nOutEnd = (uint64_t)output.size();
    while (nOutPos < nOutEnd)
    {
        IsoBoxInfo box{};
        if (!ParseIsoBoxHeader(output.data(), nOutPos, nOutEnd, box))
        {
            break;
        }
        if (box.nType == MakeFourCC('E', 'x', 'i', 'f') &&
            box.nTotalSize - box.nHeaderSize > 12ULL)
        {
            uint64_t nPayloadStart = box.nOffset + box.nHeaderSize;
            uint64_t nPayloadSize = box.nTotalSize - box.nHeaderSize;
            uint32_t nTiffOffset =
                ReadBE32(output.data() + (size_t)nPayloadStart);
            if ((uint64_t)nTiffOffset + 4ULL < nPayloadSize)
            {
                TryPatchTiffOrientationInPlace(
                    output.data() +
                        (size_t)(nPayloadStart + 4ULL + (uint64_t)nTiffOffset),
                    (size_t)(nPayloadSize - 4ULL - (uint64_t)nTiffOffset),
                    nOutNewOrientation);
            }
        }
        nOutPos += box.nTotalSize;
    }

    return true;
}

static bool TransformJXLBuffer(
    const std::vector<uint8_t>& input,
    CJPEGLosslessTransform::ETransformation eTransform,
    std::vector<uint8_t>& output)
{
    int nOp = TransformationToOrientationOp(eTransform);
    if (nOp == 0 || input.size() < 4)
    {
        return false;
    }

    static const uint8_t kJxlContainerSig[12] = {
        0x00, 0x00, 0x00, 0x0C, 'J', 'X', 'L', ' ', 0x0D, 0x0A, 0x87, 0x0A};

    int nNewOrientation = 0;
    if (input[0] == 0xFF && input[1] == 0x0A)
    {
        if (!TransformJXLCodestream(input.data(), input.size(), nOp, output,
                                    nNewOrientation))
        {
            return false;
        }
    }
    else if (input.size() >= 12 &&
             memcmp(input.data(), kJxlContainerSig, 12) == 0)
    {
        if (!TransformJXLContainer(input, nOp, output, nNewOrientation))
        {
            return false;
        }
    }
    else
    {
        return false;
    }

    return ValidateJXLBuffer(output.data(), output.size(), nNewOrientation);
}

// ============================================================================
// HEIC / HEIF lossless ISO BMFF orientation editor (ISO/IEC 23008-12)
// ============================================================================

struct HeifTargetInfo
{
    heif_item_id nPrimaryId;
    int nPrimaryWidth;
    int nPrimaryHeight;
    int nPrimaryOrientation;
    std::vector<heif_item_id> targetItemIds;
};

static void AppendUniqueItemId(std::vector<heif_item_id>& ids, heif_item_id nId)
{
    for (size_t i = 0; i < ids.size(); ++i)
    {
        if (ids[i] == nId)
        {
            return;
        }
    }
    ids.push_back(nId);
}

static int IrotAngleCcwToOrientation(int nAngleCcw)
{
    switch (nAngleCcw)
    {
        case 90:
            return 8;  // 90 CCW = 270 CW
        case 180:
            return 3;
        case 270:
            return 6;  // 270 CCW = 90 CW
        default:
            return 1;
    }
}

static int IrotCodeToOrientation(uint8_t nCode)
{
    return IrotAngleCcwToOrientation((int)(nCode & 0x03U) * 90);
}

static int ImirAxisToOrientation(uint8_t nAxis)
{
    return ((nAxis & 0x01U) != 0) ? 2 : 4;
}

static void DecomposeOrientationToIrotImir(int nOrientation,
                                           uint8_t& nOutIrotCode,
                                           bool& bOutHasMirror,
                                           uint8_t& nOutImirAxis)
{
    nOutIrotCode = 0;
    bOutHasMirror = false;
    nOutImirAxis = 0;

    switch (nOrientation)
    {
        case 1:
            break;
        case 2:
            bOutHasMirror = true;
            nOutImirAxis = 1;  // horizontal
            break;
        case 3:
            nOutIrotCode = 2;  // 180
            break;
        case 4:
            bOutHasMirror = true;
            nOutImirAxis = 0;  // vertical
            break;
        case 5:
            nOutIrotCode = 3;  // 270 CCW (= 90 CW)
            bOutHasMirror = true;
            nOutImirAxis = 1;  // horizontal
            break;
        case 6:
            nOutIrotCode = 3;  // 270 CCW (= 90 CW)
            break;
        case 7:
            nOutIrotCode = 3;  // 270 CCW (= 90 CW)
            bOutHasMirror = true;
            nOutImirAxis = 0;  // vertical
            break;
        case 8:
            nOutIrotCode = 1;  // 90 CCW (= 270 CW)
            break;
        default:
            break;
    }
}

static int ComputeHeifItemOrientation(const heif_context* pCtx,
                                      heif_item_id nItemId)
{
    int nCount =
        heif_item_get_transformation_properties(pCtx, nItemId, nullptr, 0);
    if (nCount <= 0)
    {
        return 1;
    }
    std::vector<heif_property_id> props((size_t)nCount);
    int nGot = heif_item_get_transformation_properties(pCtx, nItemId,
                                                       props.data(), nCount);
    int nOrientation = 1;
    for (int i = 0; i < nGot; ++i)
    {
        heif_item_property_type eType =
            heif_item_get_property_type(pCtx, nItemId, props[(size_t)i]);
        if (eType == heif_item_property_type_transform_rotation)
        {
            int nAngle = heif_item_get_property_transform_rotation_ccw(
                pCtx, nItemId, props[(size_t)i]);
            if (nAngle >= 0)
            {
                nOrientation = ComposeOrientation(
                    nOrientation, IrotAngleCcwToOrientation(nAngle));
            }
        }
        else if (eType == heif_item_property_type_transform_mirror)
        {
            heif_transform_mirror_direction eDir =
                heif_item_get_property_transform_mirror(pCtx, nItemId,
                                                        props[(size_t)i]);
            if (eDir == heif_transform_mirror_direction_horizontal)
            {
                nOrientation = ComposeOrientation(nOrientation, 2);
            }
            else if (eDir == heif_transform_mirror_direction_vertical)
            {
                nOrientation = ComposeOrientation(nOrientation, 4);
            }
        }
    }
    return nOrientation;
}

static bool QueryHeifInputInfo(const std::vector<uint8_t>& input,
                               HeifTargetInfo& outInfo)
{
    outInfo = {};
    heif_context* pCtx = heif_context_alloc();
    if (pCtx == nullptr)
    {
        return false;
    }

    heif_error err = heif_context_read_from_memory_without_copy(
        pCtx, input.data(), input.size(), nullptr);
    if (err.code != heif_error_Ok)
    {
        heif_context_free(pCtx);
        return false;
    }

    int nTopCount = heif_context_get_number_of_top_level_images(pCtx);
    if (nTopCount <= 0)
    {
        heif_context_free(pCtx);
        return false;
    }

    std::vector<heif_item_id> topIds((size_t)nTopCount);
    int nFilled = heif_context_get_list_of_top_level_image_IDs(
        pCtx, topIds.data(), nTopCount);
    if (nFilled <= 0)
    {
        heif_context_free(pCtx);
        return false;
    }
    topIds.resize((size_t)nFilled);

    heif_item_id nPrimaryId = topIds[0];
    if (heif_context_get_primary_image_ID(pCtx, &nPrimaryId).code !=
        heif_error_Ok)
    {
        nPrimaryId = topIds[0];
    }

    heif_image_handle* pPrimaryHandle = nullptr;
    if (heif_context_get_image_handle(pCtx, nPrimaryId, &pPrimaryHandle).code !=
            heif_error_Ok ||
        pPrimaryHandle == nullptr)
    {
        heif_context_free(pCtx);
        return false;
    }

    outInfo.nPrimaryId = nPrimaryId;
    outInfo.nPrimaryWidth = heif_image_handle_get_width(pPrimaryHandle);
    outInfo.nPrimaryHeight = heif_image_handle_get_height(pPrimaryHandle);
    outInfo.nPrimaryOrientation = ComputeHeifItemOrientation(pCtx, nPrimaryId);
    heif_image_handle_release(pPrimaryHandle);

    if (outInfo.nPrimaryWidth < 1 || outInfo.nPrimaryHeight < 1 ||
        (unsigned int)outInfo.nPrimaryWidth > MAX_IMAGE_DIMENSION ||
        (unsigned int)outInfo.nPrimaryHeight > MAX_IMAGE_DIMENSION)
    {
        heif_context_free(pCtx);
        return false;
    }

    // Collect every top-level image along with its thumbnails, alpha planes,
    // depth maps, and other auxiliary images so all stay geometrically synced.
    for (size_t i = 0; i < topIds.size(); ++i)
    {
        heif_item_id nId = topIds[i];
        AppendUniqueItemId(outInfo.targetItemIds, nId);

        heif_image_handle* pHandle = nullptr;
        if (heif_context_get_image_handle(pCtx, nId, &pHandle).code !=
                heif_error_Ok ||
            pHandle == nullptr)
        {
            continue;
        }

        int nThumbs = heif_image_handle_get_number_of_thumbnails(pHandle);
        if (nThumbs > 0)
        {
            std::vector<heif_item_id> thumbIds((size_t)nThumbs);
            int nGot = heif_image_handle_get_list_of_thumbnail_IDs(
                pHandle, thumbIds.data(), nThumbs);
            for (int t = 0; t < nGot; ++t)
            {
                AppendUniqueItemId(outInfo.targetItemIds, thumbIds[(size_t)t]);
            }
        }

        int nAux = heif_image_handle_get_number_of_auxiliary_images(pHandle, 0);
        if (nAux > 0)
        {
            std::vector<heif_item_id> auxIds((size_t)nAux);
            int nGot = heif_image_handle_get_list_of_auxiliary_image_IDs(
                pHandle, 0, auxIds.data(), nAux);
            for (int a = 0; a < nGot; ++a)
            {
                AppendUniqueItemId(outInfo.targetItemIds, auxIds[(size_t)a]);
            }
        }

        int nDepth = heif_image_handle_get_number_of_depth_images(pHandle);
        if (nDepth > 0)
        {
            std::vector<heif_item_id> depthIds((size_t)nDepth);
            int nGot = heif_image_handle_get_list_of_depth_image_IDs(
                pHandle, depthIds.data(), nDepth);
            for (int d = 0; d < nGot; ++d)
            {
                AppendUniqueItemId(outInfo.targetItemIds, depthIds[(size_t)d]);
            }
        }

        heif_image_handle_release(pHandle);
    }

    heif_context_free(pCtx);
    return !outInfo.targetItemIds.empty();
}

static bool ValidateHEIFBuffer(
    const std::vector<uint8_t>& output,
    const HeifTargetInfo& origInfo,
    CJPEGLosslessTransform::ETransformation eTransform,
    int nExpectedPrimaryOrient)
{
    heif_context* pCtx = heif_context_alloc();
    if (pCtx == nullptr)
    {
        return false;
    }

    heif_error err = heif_context_read_from_memory_without_copy(
        pCtx, output.data(), output.size(), nullptr);
    if (err.code != heif_error_Ok)
    {
        heif_context_free(pCtx);
        return false;
    }

    heif_image_handle* pHandle = nullptr;
    if (heif_context_get_image_handle(pCtx, origInfo.nPrimaryId, &pHandle)
                .code != heif_error_Ok ||
        pHandle == nullptr)
    {
        heif_context_free(pCtx);
        return false;
    }

    int nNewWidth = heif_image_handle_get_width(pHandle);
    int nNewHeight = heif_image_handle_get_height(pHandle);
    int nActualOrient = ComputeHeifItemOrientation(pCtx, origInfo.nPrimaryId);
    heif_image_handle_release(pHandle);
    heif_context_free(pCtx);

    bool bSwapsDims = (eTransform == CJPEGLosslessTransform::Rotate90 ||
                       eTransform == CJPEGLosslessTransform::Rotate270);
    int nExpectedWidth =
        bSwapsDims ? origInfo.nPrimaryHeight : origInfo.nPrimaryWidth;
    int nExpectedHeight =
        bSwapsDims ? origInfo.nPrimaryWidth : origInfo.nPrimaryHeight;

    return (nActualOrient == nExpectedPrimaryOrient) &&
           (nNewWidth == nExpectedWidth) && (nNewHeight == nExpectedHeight);
}

struct IpcoPropEntry
{
    uint32_t nType;
    uint8_t nValue;  // irot code (0..3) or imir axis (0..1)
    bool bHasValue;
};

struct IpmaAssoc
{
    bool bEssential;
    uint16_t nPropertyIndex;
};

struct IpmaEntry
{
    uint32_t nItemId;
    std::vector<IpmaAssoc> associations;
};

struct IpmaBoxData
{
    IsoBoxInfo origBox;
    uint8_t nVersion;
    uint32_t nFlags;
    std::vector<IpmaEntry> entries;
};

static bool ParseIpcoProperties(const uint8_t* pData,
                                const IsoBoxInfo& ipcoBox,
                                std::vector<IpcoPropEntry>& outProps)
{
    outProps.clear();
    uint64_t nPos = ipcoBox.nOffset + ipcoBox.nHeaderSize;
    uint64_t nEnd = ipcoBox.nOffset + ipcoBox.nTotalSize;
    while (nPos < nEnd)
    {
        IsoBoxInfo child{};
        if (!ParseIsoBoxHeader(pData, nPos, nEnd, child))
        {
            return false;
        }
        IpcoPropEntry entry{};
        entry.nType = child.nType;
        entry.nValue = 0;
        entry.bHasValue = false;
        uint64_t nPayloadSize = child.nTotalSize - child.nHeaderSize;
        if (child.nType == MakeFourCC('i', 'r', 'o', 't') &&
            nPayloadSize >= 1ULL)
        {
            entry.nValue =
                (uint8_t)(pData[(size_t)(child.nOffset + child.nHeaderSize)] &
                          0x03U);
            entry.bHasValue = true;
        }
        else if (child.nType == MakeFourCC('i', 'm', 'i', 'r') &&
                 nPayloadSize >= 1ULL)
        {
            entry.nValue =
                (uint8_t)(pData[(size_t)(child.nOffset + child.nHeaderSize)] &
                          0x01U);
            entry.bHasValue = true;
        }
        outProps.push_back(entry);
        nPos += child.nTotalSize;
    }
    return true;
}

static bool ParseIpmaBox(const uint8_t* pData,
                         const IsoBoxInfo& ipmaBox,
                         IpmaBoxData& outData)
{
    outData = {};
    outData.origBox = ipmaBox;
    uint64_t nPos = ipmaBox.nOffset + ipmaBox.nHeaderSize;
    uint64_t nEnd = ipmaBox.nOffset + ipmaBox.nTotalSize;
    if (nEnd - nPos < 8ULL)
    {
        return false;
    }

    uint32_t nVerFlags = ReadBE32(pData + (size_t)nPos);
    nPos += 4ULL;
    outData.nVersion = (uint8_t)((nVerFlags >> 24) & 0xFFU);
    outData.nFlags = nVerFlags & 0x00FFFFFFU;
    if (outData.nVersion > 1U)
    {
        return false;
    }

    uint32_t nEntryCount = ReadBE32(pData + (size_t)nPos);
    nPos += 4ULL;
    if (nEntryCount > 65536U)
    {
        return false;
    }

    outData.entries.reserve(nEntryCount);
    bool bLargeIndex = ((outData.nFlags & 1U) != 0);
    for (uint32_t i = 0; i < nEntryCount; ++i)
    {
        IpmaEntry entry{};
        uint64_t nIdBytes = (outData.nVersion < 1U) ? 2ULL : 4ULL;
        if (nEnd - nPos < nIdBytes + 1ULL)
        {
            return false;
        }
        if (outData.nVersion < 1U)
        {
            entry.nItemId = (uint32_t)ReadBE16(pData + (size_t)nPos);
        }
        else
        {
            entry.nItemId = ReadBE32(pData + (size_t)nPos);
        }
        nPos += nIdBytes;

        uint8_t nAssocCount = pData[(size_t)nPos];
        ++nPos;
        uint64_t nAssocBytes =
            (uint64_t)nAssocCount * (bLargeIndex ? 2ULL : 1ULL);
        if (nEnd - nPos < nAssocBytes)
        {
            return false;
        }

        entry.associations.reserve(nAssocCount);
        for (uint8_t k = 0; k < nAssocCount; ++k)
        {
            IpmaAssoc assoc{};
            if (bLargeIndex)
            {
                uint16_t nRaw = ReadBE16(pData + (size_t)nPos);
                nPos += 2ULL;
                assoc.bEssential = ((nRaw & 0x8000U) != 0);
                assoc.nPropertyIndex = (uint16_t)(nRaw & 0x7FFFU);
            }
            else
            {
                uint8_t nRaw = pData[(size_t)nPos];
                ++nPos;
                assoc.bEssential = ((nRaw & 0x80U) != 0);
                assoc.nPropertyIndex = (uint16_t)(nRaw & 0x7FU);
            }
            entry.associations.push_back(assoc);
        }
        outData.entries.push_back(std::move(entry));
    }
    return nPos == nEnd;
}

static bool SerializeIpmaBox(const uint8_t* pOrigData,
                             const IpmaBoxData& ipma,
                             std::vector<uint8_t>& outBuf)
{
    uint8_t nVersion = ipma.nVersion;
    uint32_t nFlags = ipma.nFlags;
    for (size_t i = 0; i < ipma.entries.size(); ++i)
    {
        const IpmaEntry& entry = ipma.entries[i];
        if (entry.nItemId > 0xFFFFU)
        {
            nVersion = 1U;
        }
        if (entry.associations.size() > 255)
        {
            return false;
        }
        for (size_t k = 0; k < entry.associations.size(); ++k)
        {
            if (entry.associations[k].nPropertyIndex > 0x7FFFU)
            {
                return false;
            }
            if (entry.associations[k].nPropertyIndex > 0x7FU)
            {
                nFlags |= 1U;
            }
        }
    }

    bool bLargeIndex = ((nFlags & 1U) != 0);
    std::vector<uint8_t> payload;
    payload.reserve(8 + ipma.entries.size() * 16);

    uint8_t aFullHdr[8] = {};
    WriteBE32(aFullHdr, ((uint32_t)nVersion << 24) | (nFlags & 0x00FFFFFFU));
    WriteBE32(aFullHdr + 4, (uint32_t)ipma.entries.size());
    payload.insert(payload.end(), aFullHdr, aFullHdr + 8);

    for (size_t i = 0; i < ipma.entries.size(); ++i)
    {
        const IpmaEntry& entry = ipma.entries[i];
        if (nVersion < 1U)
        {
            uint8_t aId[2] = {};
            WriteBE16(aId, (uint16_t)entry.nItemId);
            payload.insert(payload.end(), aId, aId + 2);
        }
        else
        {
            uint8_t aId[4] = {};
            WriteBE32(aId, entry.nItemId);
            payload.insert(payload.end(), aId, aId + 4);
        }
        payload.push_back((uint8_t)entry.associations.size());
        for (size_t k = 0; k < entry.associations.size(); ++k)
        {
            const IpmaAssoc& assoc = entry.associations[k];
            if (bLargeIndex)
            {
                uint16_t nVal = (uint16_t)((assoc.bEssential ? 0x8000U : 0U) |
                                           (assoc.nPropertyIndex & 0x7FFFU));
                uint8_t aIdx[2] = {};
                WriteBE16(aIdx, nVal);
                payload.insert(payload.end(), aIdx, aIdx + 2);
            }
            else
            {
                uint8_t nVal = (uint8_t)((assoc.bEssential ? 0x80U : 0U) |
                                         (assoc.nPropertyIndex & 0x7FU));
                payload.push_back(nVal);
            }
        }
    }

    return AppendIsoBoxWithHeader(pOrigData, ipma.origBox, payload.data(),
                                  payload.size(), outBuf);
}

static bool FindOrAppendTransformProp(uint32_t nType,
                                      uint8_t nValue,
                                      std::vector<IpcoPropEntry>& props,
                                      std::vector<uint8_t>& appendedIpcoBytes,
                                      uint16_t& nOutPropIndex)
{
    for (size_t i = 0; i < props.size(); ++i)
    {
        if (props[i].nType == nType && props[i].bHasValue &&
            props[i].nValue == nValue)
        {
            if (i + 1 > 0x7FFFU)
            {
                return false;
            }
            nOutPropIndex = (uint16_t)(i + 1);
            return true;
        }
    }

    if (props.size() + 1 > 0x7FFFU)
    {
        return false;
    }

    uint8_t aBox[9] = {};
    WriteBE32(aBox, 9U);
    WriteBE32(aBox + 4, nType);
    aBox[8] = nValue;
    appendedIpcoBytes.insert(appendedIpcoBytes.end(), aBox, aBox + 9);

    IpcoPropEntry entry{};
    entry.nType = nType;
    entry.nValue = nValue;
    entry.bHasValue = true;
    props.push_back(entry);
    nOutPropIndex = (uint16_t)props.size();
    return true;
}

static bool PatchIlocBoxOffsets(uint8_t* pMetaData,
                                size_t nMetaSize,
                                const IsoBoxInfo& ilocBox,
                                uint64_t nOldMetaEnd,
                                int64_t nDelta)
{
    if (nDelta == 0)
    {
        return true;
    }

    uint64_t nPos = ilocBox.nOffset + ilocBox.nHeaderSize;
    uint64_t nEnd = ilocBox.nOffset + ilocBox.nTotalSize;
    if (nEnd > nMetaSize || nEnd - nPos < 6ULL)
    {
        return false;
    }

    uint8_t nVersion = pMetaData[(size_t)nPos];
    nPos += 4ULL;  // version + flags
    if (nVersion > 2U)
    {
        return false;
    }

    uint16_t nSizes = ReadBE16(pMetaData + (size_t)nPos);
    nPos += 2ULL;
    int nOffsetSize = (int)((nSizes >> 12) & 0x0FU);
    int nLengthSize = (int)((nSizes >> 8) & 0x0FU);
    int nBaseOffsetSize = (int)((nSizes >> 4) & 0x0FU);
    int nIndexSize =
        (nVersion == 1U || nVersion == 2U) ? (int)(nSizes & 0x0FU) : 0;

    if ((nOffsetSize != 0 && nOffsetSize != 4 && nOffsetSize != 8) ||
        (nLengthSize != 0 && nLengthSize != 4 && nLengthSize != 8) ||
        (nBaseOffsetSize != 0 && nBaseOffsetSize != 4 &&
         nBaseOffsetSize != 8) ||
        (nIndexSize != 0 && nIndexSize != 4 && nIndexSize != 8))
    {
        return false;
    }

    uint32_t nItemCount = 0;
    if (nVersion < 2U)
    {
        if (nEnd - nPos < 2ULL)
        {
            return false;
        }
        nItemCount = ReadBE16(pMetaData + (size_t)nPos);
        nPos += 2ULL;
    }
    else
    {
        if (nEnd - nPos < 4ULL)
        {
            return false;
        }
        nItemCount = ReadBE32(pMetaData + (size_t)nPos);
        nPos += 4ULL;
    }

    for (uint32_t i = 0; i < nItemCount; ++i)
    {
        uint64_t nIdBytes = (nVersion < 2U) ? 2ULL : 4ULL;
        uint64_t nMethodBytes = (nVersion >= 1U) ? 2ULL : 0ULL;
        uint64_t nItemHeaderBytes =
            nIdBytes + nMethodBytes + 2ULL + (uint64_t)nBaseOffsetSize + 2ULL;
        if (nEnd - nPos < nItemHeaderBytes)
        {
            return false;
        }

        nPos += nIdBytes;
        uint8_t nConstructionMethod = 0;
        if (nVersion >= 1U)
        {
            nConstructionMethod =
                (uint8_t)(ReadBE16(pMetaData + (size_t)nPos) & 0x000FU);
            nPos += 2ULL;
        }

        uint16_t nDataRefIndex = ReadBE16(pMetaData + (size_t)nPos);
        nPos += 2ULL;

        uint64_t nBaseOffsetPos = nPos;
        uint64_t nBaseOffset = 0;
        if (nBaseOffsetSize == 4)
        {
            nBaseOffset = ReadBE32(pMetaData + (size_t)nPos);
            nPos += 4ULL;
        }
        else if (nBaseOffsetSize == 8)
        {
            nBaseOffset = ReadBE64(pMetaData + (size_t)nPos);
            nPos += 8ULL;
        }

        uint16_t nExtentCount = ReadBE16(pMetaData + (size_t)nPos);
        nPos += 2ULL;

        bool bFileOffsets = (nConstructionMethod == 0U && nDataRefIndex == 0U);
        bool bAdjustedBase = false;
        if (bFileOffsets && nBaseOffsetSize > 0 && nBaseOffset >= nOldMetaEnd)
        {
            uint64_t nNewBase = 0;
            if (!AdjustFileOffset(nBaseOffset, nDelta, nBaseOffsetSize,
                                  nNewBase))
            {
                return false;
            }
            if (nBaseOffsetSize == 4)
            {
                WriteBE32(pMetaData + (size_t)nBaseOffsetPos,
                          (uint32_t)nNewBase);
            }
            else
            {
                WriteBE64(pMetaData + (size_t)nBaseOffsetPos, nNewBase);
            }
            bAdjustedBase = true;
        }

        uint64_t nPerExtentBytes = (uint64_t)nIndexSize +
                                   (uint64_t)nOffsetSize +
                                   (uint64_t)nLengthSize;
        if ((uint64_t)nExtentCount > 0 &&
            nPerExtentBytes > (nEnd - nPos) / (uint64_t)nExtentCount)
        {
            return false;
        }

        for (uint16_t e = 0; e < nExtentCount; ++e)
        {
            nPos += (uint64_t)nIndexSize;
            uint64_t nExtOffsetPos = nPos;
            uint64_t nExtOffset = 0;
            if (nOffsetSize == 4)
            {
                nExtOffset = ReadBE32(pMetaData + (size_t)nPos);
                nPos += 4ULL;
            }
            else if (nOffsetSize == 8)
            {
                nExtOffset = ReadBE64(pMetaData + (size_t)nPos);
                nPos += 8ULL;
            }
            nPos += (uint64_t)nLengthSize;

            if (bFileOffsets && !bAdjustedBase)
            {
                if (nExtOffset <= UINT64_MAX - nBaseOffset &&
                    nBaseOffset + nExtOffset >= nOldMetaEnd)
                {
                    if (nOffsetSize == 0)
                    {
                        return false;
                    }
                    uint64_t nNewExt = 0;
                    if (!AdjustFileOffset(nExtOffset, nDelta, nOffsetSize,
                                          nNewExt))
                    {
                        return false;
                    }
                    if (nOffsetSize == 4)
                    {
                        WriteBE32(pMetaData + (size_t)nExtOffsetPos,
                                  (uint32_t)nNewExt);
                    }
                    else
                    {
                        WriteBE64(pMetaData + (size_t)nExtOffsetPos, nNewExt);
                    }
                }
            }
        }
    }

    return true;
}

static bool PatchMoovChunkOffsets(uint8_t* pData,
                                  uint64_t nRangeStart,
                                  uint64_t nRangeEnd,
                                  uint64_t nOldMetaEnd,
                                  int64_t nDelta,
                                  size_t nDepth)
{
    if (nDepth >= kMaxIsoBoxNesting)
    {
        return true;
    }

    uint64_t nPos = nRangeStart;
    while (nPos < nRangeEnd)
    {
        IsoBoxInfo box{};
        if (!ParseIsoBoxHeader(pData, nPos, nRangeEnd, box))
        {
            return false;
        }
        uint64_t nPayloadStart = box.nOffset + box.nHeaderSize;
        uint64_t nBoxEnd = box.nOffset + box.nTotalSize;

        if (box.nType == MakeFourCC('m', 'o', 'o', 'v') ||
            box.nType == MakeFourCC('t', 'r', 'a', 'k') ||
            box.nType == MakeFourCC('m', 'd', 'i', 'a') ||
            box.nType == MakeFourCC('m', 'i', 'n', 'f') ||
            box.nType == MakeFourCC('s', 't', 'b', 'l'))
        {
            if (!PatchMoovChunkOffsets(pData, nPayloadStart, nBoxEnd,
                                       nOldMetaEnd, nDelta, nDepth + 1))
            {
                return false;
            }
        }
        else if (box.nType == MakeFourCC('s', 't', 'c', 'o'))
        {
            if (nBoxEnd - nPayloadStart < 8ULL)
            {
                return false;
            }
            uint32_t nCount = ReadBE32(pData + (size_t)(nPayloadStart + 4ULL));
            uint64_t nTableStart = nPayloadStart + 8ULL;
            if ((uint64_t)nCount > (nBoxEnd - nTableStart) / 4ULL)
            {
                return false;
            }
            for (uint32_t i = 0; i < nCount; ++i)
            {
                uint64_t nEntryPos = nTableStart + (uint64_t)i * 4ULL;
                uint64_t nOff = ReadBE32(pData + (size_t)nEntryPos);
                if (nOff >= nOldMetaEnd)
                {
                    uint64_t nNewOff = 0;
                    if (!AdjustFileOffset(nOff, nDelta, 4, nNewOff))
                    {
                        return false;
                    }
                    WriteBE32(pData + (size_t)nEntryPos, (uint32_t)nNewOff);
                }
            }
        }
        else if (box.nType == MakeFourCC('c', 'o', '6', '4'))
        {
            if (nBoxEnd - nPayloadStart < 8ULL)
            {
                return false;
            }
            uint32_t nCount = ReadBE32(pData + (size_t)(nPayloadStart + 4ULL));
            uint64_t nTableStart = nPayloadStart + 8ULL;
            if ((uint64_t)nCount > (nBoxEnd - nTableStart) / 8ULL)
            {
                return false;
            }
            for (uint32_t i = 0; i < nCount; ++i)
            {
                uint64_t nEntryPos = nTableStart + (uint64_t)i * 8ULL;
                uint64_t nOff = ReadBE64(pData + (size_t)nEntryPos);
                if (nOff >= nOldMetaEnd)
                {
                    uint64_t nNewOff = 0;
                    if (!AdjustFileOffset(nOff, nDelta, 8, nNewOff))
                    {
                        return false;
                    }
                    WriteBE64(pData + (size_t)nEntryPos, nNewOff);
                }
            }
        }

        nPos += box.nTotalSize;
    }
    return true;
}

static bool TransformHEIFBuffer(
    const std::vector<uint8_t>& input,
    CJPEGLosslessTransform::ETransformation eTransform,
    std::vector<uint8_t>& output)
{
    output.clear();
    int nOp = TransformationToOrientationOp(eTransform);
    if (nOp == 0 || input.size() < 12)
    {
        return false;
    }

    HeifTargetInfo targetInfo{};
    if (!QueryHeifInputInfo(input, targetInfo))
    {
        return false;
    }
    int nExpectedPrimaryOrient =
        ComposeOrientation(targetInfo.nPrimaryOrientation, nOp);

    // Scan top-level ISO BMFF boxes.
    IsoBoxInfo metaBox{};
    bool bHasMeta = false;
    IsoBoxInfo miniBox{};
    bool bHasMini = false;

    uint64_t nTopPos = 0;
    uint64_t nFileEnd = (uint64_t)input.size();
    while (nTopPos < nFileEnd)
    {
        IsoBoxInfo box{};
        if (!ParseIsoBoxHeader(input.data(), nTopPos, nFileEnd, box))
        {
            return false;
        }
        if (box.nType == MakeFourCC('m', 'e', 't', 'a') && !bHasMeta)
        {
            metaBox = box;
            bHasMeta = true;
        }
        else if (box.nType == MakeFourCC('m', 'i', 'n', 'i') && !bHasMini)
        {
            miniBox = box;
            bHasMini = true;
        }
        nTopPos += box.nTotalSize;
    }

    // Layout 1: Compact 'mini' box (ISO/IEC 23008-12 DAmd2).
    if (!bHasMeta && bHasMini)
    {
        uint64_t nPayloadStart = miniBox.nOffset + miniBox.nHeaderSize;
        if (miniBox.nTotalSize - miniBox.nHeaderSize < 2ULL)
        {
            return false;
        }
        uint8_t nMiniVersion =
            (uint8_t)((input[(size_t)nPayloadStart] >> 6) & 0x03U);
        if (nMiniVersion != 0U)
        {
            return false;
        }
        int nOldOrient = (int)(input[(size_t)nPayloadStart + 1] & 0x07U) + 1;
        int nNewOrient = ComposeOrientation(nOldOrient, nOp);

        output = input;
        output[(size_t)nPayloadStart + 1] =
            (uint8_t)((output[(size_t)nPayloadStart + 1] & 0xF8U) |
                      ((uint8_t)(nNewOrient - 1) & 0x07U));

        return ValidateHEIFBuffer(output, targetInfo, eTransform,
                                  nExpectedPrimaryOrient);
    }

    // Layout 2: Standard ISO BMFF 'meta' container box.
    if (!bHasMeta || metaBox.nTotalSize - metaBox.nHeaderSize < 4ULL)
    {
        return false;
    }

    uint64_t nMetaChildrenStart = metaBox.nOffset + metaBox.nHeaderSize + 4ULL;
    uint64_t nMetaEnd = metaBox.nOffset + metaBox.nTotalSize;

    std::vector<IsoBoxInfo> metaChildren;
    size_t nIprpChildIdx = (size_t)-1;
    uint64_t nMetaPos = nMetaChildrenStart;
    while (nMetaPos < nMetaEnd)
    {
        IsoBoxInfo child{};
        if (!ParseIsoBoxHeader(input.data(), nMetaPos, nMetaEnd, child))
        {
            return false;
        }
        if (child.nType == MakeFourCC('i', 'p', 'r', 'p') &&
            nIprpChildIdx == (size_t)-1)
        {
            nIprpChildIdx = metaChildren.size();
        }
        metaChildren.push_back(child);
        nMetaPos += child.nTotalSize;
    }

    if (nIprpChildIdx == (size_t)-1)
    {
        return false;
    }

    const IsoBoxInfo& iprpBox = metaChildren[nIprpChildIdx];
    uint64_t nIprpChildrenStart = iprpBox.nOffset + iprpBox.nHeaderSize;
    uint64_t nIprpEnd = iprpBox.nOffset + iprpBox.nTotalSize;

    std::vector<IsoBoxInfo> iprpChildren;
    size_t nIpcoChildIdx = (size_t)-1;
    std::vector<size_t> ipmaChildIndices;
    uint64_t nIprpPos = nIprpChildrenStart;
    while (nIprpPos < nIprpEnd)
    {
        IsoBoxInfo child{};
        if (!ParseIsoBoxHeader(input.data(), nIprpPos, nIprpEnd, child))
        {
            return false;
        }
        if (child.nType == MakeFourCC('i', 'p', 'c', 'o') &&
            nIpcoChildIdx == (size_t)-1)
        {
            nIpcoChildIdx = iprpChildren.size();
        }
        else if (child.nType == MakeFourCC('i', 'p', 'm', 'a'))
        {
            ipmaChildIndices.push_back(iprpChildren.size());
        }
        iprpChildren.push_back(child);
        nIprpPos += child.nTotalSize;
    }

    if (nIpcoChildIdx == (size_t)-1 || ipmaChildIndices.empty())
    {
        return false;
    }

    const IsoBoxInfo& ipcoBox = iprpChildren[nIpcoChildIdx];
    std::vector<IpcoPropEntry> ipcoProps;
    if (!ParseIpcoProperties(input.data(), ipcoBox, ipcoProps))
    {
        return false;
    }

    std::vector<IpmaBoxData> ipmaBoxes(ipmaChildIndices.size());
    for (size_t i = 0; i < ipmaChildIndices.size(); ++i)
    {
        if (!ParseIpmaBox(input.data(), iprpChildren[ipmaChildIndices[i]],
                          ipmaBoxes[i]))
        {
            return false;
        }
    }

    // Update irot/imir associations for every target item while preserving all
    // existing ipco property indices (append-only ipco, reusing matching
    // boxes).
    std::vector<uint8_t> appendedIpcoBytes;
    for (size_t t = 0; t < targetInfo.targetItemIds.size(); ++t)
    {
        uint32_t nItemId = (uint32_t)targetInfo.targetItemIds[t];
        int nCurOrient = 1;
        bool bSeenOrientTransform = false;

        // First pass: compose existing irot/imir in association order and check
        // for any non-standard clap placed after irot/imir.
        for (size_t m = 0; m < ipmaBoxes.size(); ++m)
        {
            const std::vector<IpmaEntry>& entries = ipmaBoxes[m].entries;
            for (size_t e = 0; e < entries.size(); ++e)
            {
                if (entries[e].nItemId != nItemId)
                {
                    continue;
                }
                const std::vector<IpmaAssoc>& assocs = entries[e].associations;
                for (size_t a = 0; a < assocs.size(); ++a)
                {
                    uint16_t nIdx = assocs[a].nPropertyIndex;
                    if (nIdx == 0)
                    {
                        continue;
                    }
                    if ((size_t)nIdx > ipcoProps.size())
                    {
                        return false;
                    }
                    const IpcoPropEntry& prop = ipcoProps[(size_t)nIdx - 1];
                    if (prop.nType == MakeFourCC('i', 'r', 'o', 't') &&
                        prop.bHasValue)
                    {
                        nCurOrient = ComposeOrientation(
                            nCurOrient, IrotCodeToOrientation(prop.nValue));
                        bSeenOrientTransform = true;
                    }
                    else if (prop.nType == MakeFourCC('i', 'm', 'i', 'r') &&
                             prop.bHasValue)
                    {
                        nCurOrient = ComposeOrientation(
                            nCurOrient, ImirAxisToOrientation(prop.nValue));
                        bSeenOrientTransform = true;
                    }
                    else if (prop.nType == MakeFourCC('c', 'l', 'a', 'p'))
                    {
                        if (bSeenOrientTransform)
                        {
                            // A crop box after rotation/mirror cannot be safely
                            // reordered without recomputing clap coordinates.
                            return false;
                        }
                    }
                }
            }
        }

        int nNewOrient = ComposeOrientation(nCurOrient, nOp);
        uint8_t nIrotCode = 0;
        bool bHasMirror = false;
        uint8_t nImirAxis = 0;
        DecomposeOrientationToIrotImir(nNewOrient, nIrotCode, bHasMirror,
                                       nImirAxis);

        // Strip old irot/imir associations for this item across all ipma boxes.
        IpmaEntry* pTargetEntry = nullptr;
        for (size_t m = 0; m < ipmaBoxes.size(); ++m)
        {
            std::vector<IpmaEntry>& entries = ipmaBoxes[m].entries;
            for (size_t e = 0; e < entries.size(); ++e)
            {
                if (entries[e].nItemId != nItemId)
                {
                    continue;
                }
                std::vector<IpmaAssoc> kept;
                kept.reserve(entries[e].associations.size() + 2);
                for (size_t a = 0; a < entries[e].associations.size(); ++a)
                {
                    uint16_t nIdx = entries[e].associations[a].nPropertyIndex;
                    bool bRemove = false;
                    if (nIdx > 0 && (size_t)nIdx <= ipcoProps.size())
                    {
                        uint32_t nType = ipcoProps[(size_t)nIdx - 1].nType;
                        if (nType == MakeFourCC('i', 'r', 'o', 't') ||
                            nType == MakeFourCC('i', 'm', 'i', 'r'))
                        {
                            bRemove = true;
                        }
                    }
                    if (!bRemove)
                    {
                        kept.push_back(entries[e].associations[a]);
                    }
                }
                entries[e].associations.swap(kept);
                pTargetEntry = &entries[e];
            }
        }

        // Append canonical irot (first) then imir (second), marked essential.
        if (nIrotCode != 0 || bHasMirror)
        {
            if (pTargetEntry == nullptr)
            {
                IpmaEntry newEntry{};
                newEntry.nItemId = nItemId;
                ipmaBoxes.back().entries.push_back(std::move(newEntry));
                pTargetEntry = &ipmaBoxes.back().entries.back();
            }
            if (nIrotCode != 0)
            {
                uint16_t nIrotIdx = 0;
                if (!FindOrAppendTransformProp(MakeFourCC('i', 'r', 'o', 't'),
                                               nIrotCode, ipcoProps,
                                               appendedIpcoBytes, nIrotIdx))
                {
                    return false;
                }
                IpmaAssoc assoc{};
                assoc.bEssential = true;
                assoc.nPropertyIndex = nIrotIdx;
                pTargetEntry->associations.push_back(assoc);
            }
            if (bHasMirror)
            {
                uint16_t nImirIdx = 0;
                if (!FindOrAppendTransformProp(MakeFourCC('i', 'm', 'i', 'r'),
                                               nImirAxis, ipcoProps,
                                               appendedIpcoBytes, nImirIdx))
                {
                    return false;
                }
                IpmaAssoc assoc{};
                assoc.bEssential = true;
                assoc.nPropertyIndex = nImirIdx;
                pTargetEntry->associations.push_back(assoc);
            }
        }
    }

    // Rebuild iprp payload (updated ipco + ipma boxes, other children
    // verbatim).
    std::vector<uint8_t> newIprpPayload;
    newIprpPayload.reserve((size_t)(iprpBox.nTotalSize - iprpBox.nHeaderSize) +
                           appendedIpcoBytes.size() + 64);
    size_t nIpmaCursor = 0;
    for (size_t i = 0; i < iprpChildren.size(); ++i)
    {
        if (i == nIpcoChildIdx)
        {
            std::vector<uint8_t> newIpcoPayload;
            size_t nOrigIpcoPayload =
                (size_t)(ipcoBox.nTotalSize - ipcoBox.nHeaderSize);
            newIpcoPayload.reserve(nOrigIpcoPayload + appendedIpcoBytes.size());
            newIpcoPayload.insert(
                newIpcoPayload.end(),
                input.begin() +
                    (ptrdiff_t)(ipcoBox.nOffset + ipcoBox.nHeaderSize),
                input.begin() +
                    (ptrdiff_t)(ipcoBox.nOffset + ipcoBox.nTotalSize));
            newIpcoPayload.insert(newIpcoPayload.end(),
                                  appendedIpcoBytes.begin(),
                                  appendedIpcoBytes.end());
            if (!AppendIsoBoxWithHeader(input.data(), ipcoBox,
                                        newIpcoPayload.data(),
                                        newIpcoPayload.size(), newIprpPayload))
            {
                return false;
            }
        }
        else if (nIpmaCursor < ipmaChildIndices.size() &&
                 i == ipmaChildIndices[nIpmaCursor])
        {
            if (!SerializeIpmaBox(input.data(), ipmaBoxes[nIpmaCursor],
                                  newIprpPayload))
            {
                return false;
            }
            ++nIpmaCursor;
        }
        else
        {
            const IsoBoxInfo& child = iprpChildren[i];
            newIprpPayload.insert(
                newIprpPayload.end(), input.begin() + (ptrdiff_t)child.nOffset,
                input.begin() + (ptrdiff_t)(child.nOffset + child.nTotalSize));
        }
    }

    std::vector<uint8_t> newIprpBox;
    if (!AppendIsoBoxWithHeader(input.data(), iprpBox, newIprpPayload.data(),
                                newIprpPayload.size(), newIprpBox))
    {
        return false;
    }

    // Rebuild meta box (4-byte FullBox version/flags + children).
    std::vector<uint8_t> newMetaPayload;
    newMetaPayload.reserve((size_t)(metaBox.nTotalSize - metaBox.nHeaderSize) +
                           appendedIpcoBytes.size() + 64);
    newMetaPayload.insert(
        newMetaPayload.end(),
        input.begin() + (ptrdiff_t)(metaBox.nOffset + metaBox.nHeaderSize),
        input.begin() +
            (ptrdiff_t)(metaBox.nOffset + metaBox.nHeaderSize + 4ULL));

    for (size_t i = 0; i < metaChildren.size(); ++i)
    {
        if (i == nIprpChildIdx)
        {
            newMetaPayload.insert(newMetaPayload.end(), newIprpBox.begin(),
                                  newIprpBox.end());
        }
        else
        {
            const IsoBoxInfo& child = metaChildren[i];
            newMetaPayload.insert(
                newMetaPayload.end(), input.begin() + (ptrdiff_t)child.nOffset,
                input.begin() + (ptrdiff_t)(child.nOffset + child.nTotalSize));
        }
    }

    std::vector<uint8_t> newMetaBox;
    if (!AppendIsoBoxWithHeader(input.data(), metaBox, newMetaPayload.data(),
                                newMetaPayload.size(), newMetaBox))
    {
        return false;
    }

    int64_t nMetaDelta =
        (int64_t)newMetaBox.size() - (int64_t)metaBox.nTotalSize;
    uint64_t nOldMetaEnd = metaBox.nOffset + metaBox.nTotalSize;
    uint64_t nShiftThreshold = iprpBox.nOffset + iprpBox.nTotalSize;

    // Adjust iloc file offsets inside the rebuilt meta box if meta changed
    // size.
    if (nMetaDelta != 0)
    {
        IsoBoxInfo rebuiltMeta{};
        if (!ParseIsoBoxHeader(newMetaBox.data(), 0,
                               (uint64_t)newMetaBox.size(), rebuiltMeta))
        {
            return false;
        }
        uint64_t nScanPos = rebuiltMeta.nHeaderSize + 4ULL;
        uint64_t nScanEnd = (uint64_t)newMetaBox.size();
        while (nScanPos < nScanEnd)
        {
            IsoBoxInfo child{};
            if (!ParseIsoBoxHeader(newMetaBox.data(), nScanPos, nScanEnd,
                                   child))
            {
                return false;
            }
            if (child.nType == MakeFourCC('i', 'l', 'o', 'c'))
            {
                if (!PatchIlocBoxOffsets(newMetaBox.data(), newMetaBox.size(),
                                         child, nShiftThreshold, nMetaDelta))
                {
                    return false;
                }
            }
            nScanPos += child.nTotalSize;
        }
    }

    // Assemble final file preserving mdat and all other top-level boxes
    // byte-for-byte.
    size_t nOutSize =
        input.size() - (size_t)metaBox.nTotalSize + newMetaBox.size();
    output.reserve(nOutSize);
    output.insert(output.end(), input.begin(),
                  input.begin() + (ptrdiff_t)metaBox.nOffset);
    output.insert(output.end(), newMetaBox.begin(), newMetaBox.end());
    output.insert(output.end(), input.begin() + (ptrdiff_t)nOldMetaEnd,
                  input.end());

    // If a moov track box exists (e.g., HEIF image sequence / Live Photo),
    // adjust its stco/co64 chunk offsets that point past the old iprp box.
    if (nMetaDelta != 0)
    {
        if (!PatchMoovChunkOffsets(output.data(), 0, (uint64_t)output.size(),
                                   nShiftThreshold, nMetaDelta, 0))
        {
            return false;
        }
    }

    return ValidateHEIFBuffer(output, targetInfo, eTransform,
                              nExpectedPrimaryOrient);
}

}  // namespace

CJPEGLosslessTransform::EResult
CJXLHEIFLosslessTransform::PerformJXLTransformation(
    LPCWSTR sInputFile,
    LPCWSTR sOutputFile,
    CJPEGLosslessTransform::ETransformation transformation)
{
    std::vector<uint8_t> inputBytes;
    if (!ReadEntireFile(sInputFile, inputBytes))
    {
        return CJPEGLosslessTransform::ReadFileFailed;
    }

    std::vector<uint8_t> outputBytes;
    if (!TransformJXLBuffer(inputBytes, transformation, outputBytes))
    {
        return CJPEGLosslessTransform::TransformationFailed;
    }

    if (!WriteFileAtomically(sOutputFile, sInputFile, outputBytes))
    {
        return CJPEGLosslessTransform::WriteFileFailed;
    }

    return CJPEGLosslessTransform::Success;
}

CJPEGLosslessTransform::EResult
CJXLHEIFLosslessTransform::PerformHEIFTransformation(
    LPCWSTR sInputFile,
    LPCWSTR sOutputFile,
    CJPEGLosslessTransform::ETransformation transformation)
{
    std::vector<uint8_t> inputBytes;
    if (!ReadEntireFile(sInputFile, inputBytes))
    {
        return CJPEGLosslessTransform::ReadFileFailed;
    }

    std::vector<uint8_t> outputBytes;
    if (!TransformHEIFBuffer(inputBytes, transformation, outputBytes))
    {
        return CJPEGLosslessTransform::TransformationFailed;
    }

    if (!WriteFileAtomically(sOutputFile, sInputFile, outputBytes))
    {
        return CJPEGLosslessTransform::WriteFileFailed;
    }

    return CJPEGLosslessTransform::Success;
}
