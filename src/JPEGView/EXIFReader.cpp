#include "stdafx.h"
#include "EXIFReader.h"
#include "ImageProcessingTypes.h"
#include "Helpers.h"

double CEXIFReader::UNKNOWN_DOUBLE_VALUE = 283740261.192864;

static uint32 ReadUInt(const void* ptr, bool bLittleEndian)
{
    uint32 nValue = 0;
    memcpy(&nValue, ptr, sizeof(nValue));
    if (!bLittleEndian)
    {
        return _byteswap_ulong(nValue);
    }
    else
    {
        return nValue;
    }
}

static void WriteUInt(void* ptr, uint32 nValue, bool bLittleEndian)
{
    uint32 nVal = nValue;
    if (!bLittleEndian)
    {
        nVal = _byteswap_ulong(nVal);
    }
    memcpy(ptr, &nVal, sizeof(nVal));
}

static uint16 ReadUShort(const void* ptr, bool bLittleEndian)
{
    uint16 nValue = 0;
    memcpy(&nValue, ptr, sizeof(nValue));
    if (!bLittleEndian)
    {
        return _byteswap_ushort(nValue);
    }
    else
    {
        return nValue;
    }
}

static void WriteUShort(void* ptr, uint16 nValue, bool bLittleEndian)
{
    uint16 nVal = nValue;
    if (!bLittleEndian)
    {
        nVal = _byteswap_ushort(nVal);
    }
    memcpy(ptr, &nVal, sizeof(nVal));
}

static bool IsTIFFRangeValid(uint64_t nOffset,
                             uint64_t nLength,
                             size_t nTIFFSize)
{
    return nOffset <= nTIFFSize && nLength <= nTIFFSize - nOffset;
}

static bool ReadIFDHeader(uint8* pTIFFHeader,
                          size_t nTIFFSize,
                          uint32 nOffsetIFD,
                          bool bLittleEndian,
                          bool bHasNextIFDPtr,
                          uint8*& pEntries,
                          uint8*& pEntriesEnd)
{
    if (!IsTIFFRangeValid(nOffsetIFD, 2, nTIFFSize))
    {
        return false;
    }
    uint16 nNumTags = ReadUShort(pTIFFHeader + nOffsetIFD, bLittleEndian);
    uint64_t nEntriesOffset = (uint64_t)nOffsetIFD + 2ULL;
    uint64_t nRequired =
        (uint64_t)nNumTags * 12ULL + (bHasNextIFDPtr ? 4ULL : 0ULL);
    if (!IsTIFFRangeValid(nEntriesOffset, nRequired, nTIFFSize))
    {
        return false;
    }
    pEntries = pTIFFHeader + nEntriesOffset;
    pEntriesEnd = pEntries + (size_t)nNumTags * 12;
    return true;
}

static uint8* FindTag(uint8* ptr,
                      uint8* ptrLast,
                      uint16 nTag,
                      bool bLittleEndian)
{
    while (ptr != NULL && ptr + 12 <= ptrLast)
    {
        if (ReadUShort(ptr, bLittleEndian) == nTag)
        {
            return ptr;
        }
        ptr += 12;
    }
    return NULL;
}

static uint8* FindTagWithFallback(uint8* pPrimaryIFD,
                                  uint8* pLastPrimary,
                                  uint8* pFallbackIFD,
                                  uint8* pLastFallback,
                                  uint16 nTag,
                                  bool bLittleEndian)
{
    uint8* pTag = (pPrimaryIFD != NULL)
                      ? FindTag(pPrimaryIFD, pLastPrimary, nTag, bLittleEndian)
                      : NULL;
    if (pTag == NULL && pFallbackIFD != NULL)
    {
        pTag = FindTag(pFallbackIFD, pLastFallback, nTag, bLittleEndian);
    }
    return pTag;
}

static void ReadStringTag(CString& strOut,
                          uint8* ptr,
                          uint8* pTIFFHeader,
                          size_t nTIFFSize,
                          bool bLittleEndian,
                          bool bTryReadAsUTF8 = false,
                          uint32 maxLength = 65536)
{
    try
    {
        if (ptr != NULL && ReadUShort(ptr + 2, bLittleEndian) == 2)
        {
            uint32 nSize = ReadUInt(ptr + 4, bLittleEndian);
            if (nSize == 0 || nSize > maxLength)
            {
                strOut.Empty();
                return;
            }
            LPCSTR pString;
            if (nSize <= 4)
            {
                pString = (LPCSTR)(ptr + 8);
            }
            else
            {
                uint32 nOffset = ReadUInt(ptr + 8, bLittleEndian);
                if (!IsTIFFRangeValid(nOffset, nSize, nTIFFSize))
                {
                    strOut.Empty();
                    return;
                }
                pString = (LPCSTR)(pTIFFHeader + nOffset);
            }
            int nMaxChars = (int)strnlen(pString, nSize);
            if (bTryReadAsUTF8)
            {
                CString strUTF8 =
                    Helpers::TryConvertFromUTF8((uint8*)pString, nMaxChars);
                if (!strUTF8.IsEmpty())
                {
                    strOut = strUTF8;
                    return;
                }
            }
            strOut = CString(pString, nMaxChars);
        }
        else
        {
            strOut.Empty();
        }
    }
    catch (...)
    {
        // EXIF corrupt?
        strOut.Empty();
    }
}

static void ReadUserCommentTag(CString& strOut,
                               uint8* ptr,
                               uint8* pTIFFHeader,
                               size_t nTIFFSize,
                               bool bLittleEndian)
{
    try
    {
        if (ptr != NULL && ReadUShort(ptr + 2, bLittleEndian) == 7)
        {
            uint32 nSizeU = ReadUInt(ptr + 4, bLittleEndian);
            if (nSizeU > 10 && nSizeU <= 4096)
            {
                uint32 nOffset = ReadUInt(ptr + 8, bLittleEndian);
                if (!IsTIFFRangeValid(nOffset, nSizeU, nTIFFSize))
                {
                    strOut.Empty();
                    return;
                }
                int nSize = (int)nSizeU;
                LPCSTR sCodeDesc = (LPCSTR)(pTIFFHeader + nOffset);
                if (memcmp(sCodeDesc, "ASCII\0", 6) == 0)
                {
                    int nTextLen =
                        (int)strnlen(sCodeDesc + 8, (size_t)(nSize - 8));
                    strOut = CString((LPCSTR)(sCodeDesc + 8), nTextLen);
                }
                else if (memcmp(sCodeDesc, "UNICODE\0", 8) == 0)
                {
                    bool bLE = bLittleEndian;
                    nSize -= 8;
                    sCodeDesc += 8;
                    if ((unsigned char)sCodeDesc[0] == 0xFF &&
                        (unsigned char)sCodeDesc[1] == 0xFE)
                    {
                        bLE = true;
                        nSize -= 2;
                        sCodeDesc += 2;
                    }
                    else if ((unsigned char)sCodeDesc[0] == 0xFE &&
                             (unsigned char)sCodeDesc[1] == 0xFF)
                    {
                        bLE = false;
                        nSize -= 2;
                        sCodeDesc += 2;
                    }
                    int nChars = nSize / 2;
                    if (nChars > 0)
                    {
                        WCHAR* pBuf = strOut.GetBuffer(nChars);
                        if (pBuf != NULL)
                        {
                            memcpy(pBuf, sCodeDesc,
                                   (size_t)nChars * sizeof(WCHAR));
                            if (!bLE)
                            {
                                // swap 16 bit characters to little endian
                                for (int i = 0; i < nChars; i++)
                                {
                                    pBuf[i] = _byteswap_ushort(pBuf[i]);
                                }
                            }
                            strOut.ReleaseBuffer(nChars);
                        }
                    }
                }
            }  // else comment is corrupt or too big
        }
    }
    catch (...)
    {
        // EXIF corrupt?
        strOut.Empty();
    }
}

static void TrimString(CString& str)
{
    str.TrimLeft();
    str.TrimRight();
}

static void ReadXPStringTag(CString& strOut,
                            uint8* ptr,
                            uint8* pTIFFHeader,
                            size_t nTIFFSize,
                            bool bLittleEndian,
                            uint32 maxBytes = 65536)
{
    strOut.Empty();
    try
    {
        if (ptr == NULL)
        {
            return;
        }
        uint16 nType = ReadUShort(ptr + 2, bLittleEndian);
        // Windows Explorer XP* tags are BYTE (1), occasionally UNDEFINED (7)
        if (nType != 1 && nType != 7)
        {
            return;
        }
        uint32 nByteCount = ReadUInt(ptr + 4, bLittleEndian);
        if (nByteCount < 2 || nByteCount > maxBytes)
        {
            return;
        }
        const uint8* pData = NULL;
        if (nByteCount <= 4)
        {
            pData = ptr + 8;
        }
        else
        {
            uint32 nOffset = ReadUInt(ptr + 8, bLittleEndian);
            if (!IsTIFFRangeValid(nOffset, nByteCount, nTIFFSize))
            {
                return;
            }
            pData = pTIFFHeader + nOffset;
        }
        int nMaxChars = (int)(nByteCount / 2);
        if (nMaxChars <= 0)
        {
            return;
        }
        WCHAR* pBuf = strOut.GetBuffer(nMaxChars);
        if (pBuf == NULL)
        {
            return;
        }
        // Always UTF-16LE regardless of TIFF header endianness; memcpy keeps
        // unaligned source pointers ARM32-safe.
        memcpy(pBuf, pData, (size_t)nMaxChars * sizeof(WCHAR));
        int nActualLen = (int)wcsnlen(pBuf, (size_t)nMaxChars);
        strOut.ReleaseBuffer(nActualLen);
        TrimString(strOut);
    }
    catch (...)
    {
        strOut.Empty();
    }
}

static bool TryReadShortTag(uint8* ptr, bool bLittleEndian, uint16& nValueOut)
{
    if (ptr != NULL && ReadUShort(ptr + 2, bLittleEndian) == 3)
    {
        nValueOut = ReadUShort(ptr + 8, bLittleEndian);
        return true;
    }
    return false;
}

static uint32 ReadLongTag(uint8* ptr, bool bLittleEndian)
{
    if (ptr != NULL && ReadUShort(ptr + 2, bLittleEndian) == 4)
    {
        return ReadUInt(ptr + 8, bLittleEndian);
    }
    else
    {
        return 0;
    }
}

static uint16 ReadShortTag(uint8* ptr, bool bLittleEndian)
{
    if (ptr != NULL && ReadUShort(ptr + 2, bLittleEndian) == 3)
    {
        return ReadUShort(ptr + 8, bLittleEndian);
    }
    else
    {
        return 0;
    }
}

static uint32 ReadShortOrLongTag(uint8* ptr, bool bLittleEndian)
{
    if (ptr != NULL)
    {
        uint16 nType = ReadUShort(ptr + 2, bLittleEndian);
        if (nType == 3)
        {
            return ReadUShort(ptr + 8, bLittleEndian);
        }
        else if (nType == 4)
        {
            return ReadUInt(ptr + 8, bLittleEndian);
        }
    }
    return 0;
}

static void WriteShortTag(uint8* ptr, uint16 nValue, bool bLittleEndian)
{
    if (ptr != NULL && ReadUShort(ptr + 2, bLittleEndian) == 3)
    {
        WriteUShort(ptr + 8, nValue, bLittleEndian);
    }
}

static void WriteLongTag(uint8* ptr, uint32 nValue, bool bLittleEndian)
{
    if (ptr != NULL && ReadUShort(ptr + 2, bLittleEndian) == 4)
    {
        WriteUInt(ptr + 8, nValue, bLittleEndian);
    }
}

static int ReadRationalTag(Rational& rational,
                           uint8* ptr,
                           uint8* pTIFFHeader,
                           size_t nTIFFSize,
                           int index,
                           bool bLittleEndian)
{
    rational.Numerator = 0;
    rational.Denominator = 0;
    if (ptr != NULL)
    {
        uint16 nType = ReadUShort(ptr + 2, bLittleEndian);
        uint32 nCount = ReadUInt(ptr + 4, bLittleEndian);
        if (index >= 0 && (uint32)index < nCount)
        {
            if (nType == 5 || nType == 10)
            {
                uint64_t nOffset = (uint64_t)ReadUInt(ptr + 8, bLittleEndian) +
                                   (uint64_t)index * 8ULL;
                if (!IsTIFFRangeValid(nOffset, 8, nTIFFSize))
                {
                    return nType;
                }
                rational.Numerator =
                    ReadUInt(pTIFFHeader + nOffset, bLittleEndian);
                rational.Denominator =
                    ReadUInt(pTIFFHeader + nOffset + 4, bLittleEndian);
                if (rational.Numerator != 0 && rational.Denominator != 0)
                {
                    // Calculate the ggT
                    int64_t num64 = (int)rational.Numerator;
                    int64_t den64 = (int)rational.Denominator;
                    uint64_t nA = (nType == 10)
                                      ? (uint64_t)(num64 < 0 ? -num64 : num64)
                                      : (uint64_t)rational.Numerator;
                    uint64_t nB = (nType == 10)
                                      ? (uint64_t)(den64 < 0 ? -den64 : den64)
                                      : (uint64_t)rational.Denominator;
                    do
                    {
                        uint64_t nModulo = nA % nB;
                        nA = nB;
                        nB = nModulo;
                    } while (nB != 0);
                    // normalize
                    if (nType == 10)
                    {
                        rational.Numerator = (uint32)(num64 / (int64_t)nA);
                        rational.Denominator = (uint32)(den64 / (int64_t)nA);
                    }
                    else
                    {
                        rational.Numerator = (uint32)(rational.Numerator / nA);
                        rational.Denominator =
                            (uint32)(rational.Denominator / nA);
                    }
                }
            }
        }
        return nType;
    }
    return 0;
}

static int ReadRationalTag(Rational& rational,
                           uint8* ptr,
                           uint8* pTIFFHeader,
                           size_t nTIFFSize,
                           bool bLittleEndian)
{
    return ReadRationalTag(rational, ptr, pTIFFHeader, nTIFFSize, 0,
                           bLittleEndian);
}

static double ReadDoubleTag(uint8* ptr,
                            uint8* pTIFFHeader,
                            size_t nTIFFSize,
                            int index,
                            bool bLittleEndian)
{
    Rational rational(0, 0);
    int nType = ReadRationalTag(rational, ptr, pTIFFHeader, nTIFFSize, index,
                                bLittleEndian);
    if (rational.Denominator != 0)
    {
        if (nType == 5)
        {
            return (double)rational.Numerator / rational.Denominator;
        }
        else
        {
            int nNum = (int)rational.Numerator;
            int nDenum = (int)rational.Denominator;
            return (double)nNum / nDenum;
        }
    }
    return CEXIFReader::UNKNOWN_DOUBLE_VALUE;
}

static double ReadDoubleTag(uint8* ptr,
                            uint8* pTIFFHeader,
                            size_t nTIFFSize,
                            bool bLittleEndian)
{
    return ReadDoubleTag(ptr, pTIFFHeader, nTIFFSize, 0, bLittleEndian);
}

bool CEXIFReader::ParseDateString(SYSTEMTIME& date, const CString& str)
{
    int nYear, nMonth, nDay, nHour, nMin, nSec;
    if (swscanf(str, L"%d:%d:%d %d:%d:%d", &nYear, &nMonth, &nDay, &nHour,
                &nMin, &nSec) == 6)
    {
        date.wYear = (WORD)nYear;
        date.wMonth = (WORD)nMonth;
        date.wDay = (WORD)nDay;
        date.wHour = (WORD)nHour;
        date.wMinute = (WORD)nMin;
        date.wSecond = (WORD)nSec;
        date.wMilliseconds = 0;
        date.wDayOfWeek = 0;
        return true;
    }
    return false;
}

CEXIFReader::CEXIFReader(void* pApp1Block,
                         int nBufferSize,
                         EImageFormat eImageFormat)
    : m_acqDate{}, m_dateTime{}, m_exposureTime{0, 0}
{
    m_bFlashFired = false;
    m_bFlashFlagPresent = false;
    m_dFocalLength = m_dExposureBias = m_dFNumber = UNKNOWN_DOUBLE_VALUE;
    m_nFocalLength35mm = 0;
    m_nMeteringMode = -1;
    m_nWhiteBalance = -1;
    m_nExposureProgram = -1;
    m_nColorSpace = -1;
    m_nISOSpeed = 0;
    m_nImageOrientation = 0;
    m_pApp1 = NULL;
    m_nApp1Size = 0;
    m_pTagOrientation = NULL;
    m_bLittleEndian = true;
    m_nThumbWidth = -1;
    m_nThumbHeight = -1;
    m_pLastIFD0 = NULL;
    m_pIFD1 = NULL;
    m_pLastIFD1 = NULL;
    m_bHasJPEGCompressedThumbnail = false;
    m_nJPEGThumbStreamLen = 0;
    m_pLatitude = NULL;
    m_pLongitude = NULL;
    m_dAltitude = UNKNOWN_DOUBLE_VALUE;

    if (pApp1Block == NULL || nBufferSize < 18)
    {
        return;
    }
    m_pApp1 = (uint8*)pApp1Block;
    // APP1 marker
    if (m_pApp1[0] != 0xFF || m_pApp1[1] != 0xE1)
    {
        return;
    }
    int nApp1Size = m_pApp1[2] * 256 + m_pApp1[3] + 2;
    if (nApp1Size < 18 || nApp1Size > nBufferSize)
    {
        return;
    }
    m_nApp1Size = nApp1Size;

    // Read TIFF header
    uint8* pTIFFHeader = m_pApp1 + 10;
    size_t nTIFFSize = (size_t)(nApp1Size - 10);
    uint16 nByteOrder = 0;
    memcpy(&nByteOrder, pTIFFHeader, sizeof(nByteOrder));
    bool bLittleEndian;
    if (nByteOrder == 0x4949)
    {
        bLittleEndian = true;
    }
    else if (nByteOrder == 0x4D4D)
    {
        bLittleEndian = false;
    }
    else
    {
        return;
    }
    m_bLittleEndian = bLittleEndian;

    uint32 nOffsetIFD0 = ReadUInt(pTIFFHeader + 4, bLittleEndian);
    uint8* pIFD0 = NULL;
    uint8* pLastIFD0 = NULL;
    if (!ReadIFDHeader(pTIFFHeader, nTIFFSize, nOffsetIFD0, bLittleEndian, true,
                       pIFD0, pLastIFD0))
    {
        return;
    }
    uint32 nOffsetIFD1 = ReadUInt(pLastIFD0, bLittleEndian);
    m_pLastIFD0 = pLastIFD0;

    ParseIFD0Tags(pTIFFHeader, nTIFFSize, pIFD0, pLastIFD0, eImageFormat);
    ParseGPSSubIFD(pTIFFHeader, nTIFFSize, pIFD0, pLastIFD0);
    ParseExifSubIFD(pTIFFHeader, nTIFFSize, pIFD0, pLastIFD0);
    ParseIFD1Thumbnail(pTIFFHeader, nTIFFSize, nOffsetIFD1);
}

void CEXIFReader::ParseIFD0Tags(uint8* pTIFFHeader,
                                size_t nTIFFSize,
                                uint8* pIFD0,
                                uint8* pLastIFD0,
                                EImageFormat eImageFormat)
{
    // orientation tags must be ignored for JXL and HEIF/AVIF
    uint8* pTagOrientation = NULL;
    if (eImageFormat != IF_JXL && eImageFormat != IF_HEIF &&
        eImageFormat != IF_AVIF)
    {
        pTagOrientation = FindTag(pIFD0, pLastIFD0, 0x112, m_bLittleEndian);
    }
    if (pTagOrientation != NULL)
    {
        m_nImageOrientation = ReadShortTag(pTagOrientation, m_bLittleEndian);
    }
    m_pTagOrientation = pTagOrientation;

    uint8* pTagModel = FindTag(pIFD0, pLastIFD0, 0x110, m_bLittleEndian);
    ReadStringTag(m_sModel, pTagModel, pTIFFHeader, nTIFFSize, m_bLittleEndian);

    uint8* pTagImageDesc = FindTag(pIFD0, pLastIFD0, 0x10E, m_bLittleEndian);
    ReadStringTag(m_sImageDescription, pTagImageDesc, pTIFFHeader, nTIFFSize,
                  m_bLittleEndian, true);

    // Add the manufacturer name if not contained in model name
    if (!m_sModel.IsEmpty())
    {
        CString sMake;
        uint8* pTagMake = FindTag(pIFD0, pLastIFD0, 0x10F, m_bLittleEndian);
        ReadStringTag(sMake, pTagMake, pTIFFHeader, nTIFFSize, m_bLittleEndian);
        if (!sMake.IsEmpty())
        {
            int nSpace = sMake.Find(L' ');
            CString sMakeL(nSpace > 0 ? sMake.Left(nSpace) : sMake);
            if (m_sModel.Find(sMakeL) == -1)
            {
                m_sModel = sMakeL + L" " + m_sModel;
            }
        }
    }

    uint8* pTagSoftware = FindTag(pIFD0, pLastIFD0, 0x0131, m_bLittleEndian);
    ReadStringTag(m_sSoftware, pTagSoftware, pTIFFHeader, nTIFFSize,
                  m_bLittleEndian, true);
    TrimString(m_sSoftware);

    uint8* pTagArtist = FindTag(pIFD0, pLastIFD0, 0x013B, m_bLittleEndian);
    ReadStringTag(m_sArtist, pTagArtist, pTIFFHeader, nTIFFSize,
                  m_bLittleEndian, true);
    TrimString(m_sArtist);

    uint8* pTagCopyright = FindTag(pIFD0, pLastIFD0, 0x8298, m_bLittleEndian);
    ReadStringTag(m_sCopyright, pTagCopyright, pTIFFHeader, nTIFFSize,
                  m_bLittleEndian, true);
    TrimString(m_sCopyright);

    uint8* pTagXPTitle = FindTag(pIFD0, pLastIFD0, 0x9C9B, m_bLittleEndian);
    ReadXPStringTag(m_sXPTitle, pTagXPTitle, pTIFFHeader, nTIFFSize,
                    m_bLittleEndian);

    uint8* pTagXPComment = FindTag(pIFD0, pLastIFD0, 0x9C9C, m_bLittleEndian);
    ReadXPStringTag(m_sXPComment, pTagXPComment, pTIFFHeader, nTIFFSize,
                    m_bLittleEndian);

    uint8* pTagXPAuthor = FindTag(pIFD0, pLastIFD0, 0x9C9D, m_bLittleEndian);
    ReadXPStringTag(m_sXPAuthor, pTagXPAuthor, pTIFFHeader, nTIFFSize,
                    m_bLittleEndian);

    uint8* pTagXPKeywords = FindTag(pIFD0, pLastIFD0, 0x9C9E, m_bLittleEndian);
    ReadXPStringTag(m_sXPKeywords, pTagXPKeywords, pTIFFHeader, nTIFFSize,
                    m_bLittleEndian);

    uint8* pTagXPSubject = FindTag(pIFD0, pLastIFD0, 0x9C9F, m_bLittleEndian);
    ReadXPStringTag(m_sXPSubject, pTagXPSubject, pTIFFHeader, nTIFFSize,
                    m_bLittleEndian);

    uint8* pTagModDate = FindTag(pIFD0, pLastIFD0, 0x0132, m_bLittleEndian);
    CString sModDate;
    ReadStringTag(sModDate, pTagModDate, pTIFFHeader, nTIFFSize,
                  m_bLittleEndian);
    ParseDateString(m_dateTime, sModDate);
}

void CEXIFReader::ParseExifSubIFD(uint8* pTIFFHeader,
                                  size_t nTIFFSize,
                                  uint8* pIFD0,
                                  uint8* pLastIFD0)
{
    uint8* pEXIFIFD = NULL;
    uint8* pLastEXIF = NULL;
    uint8* pTagEXIFIFD = FindTag(pIFD0, pLastIFD0, 0x8769, m_bLittleEndian);
    if (pTagEXIFIFD != NULL)
    {
        uint32 nOffsetEXIF = ReadLongTag(pTagEXIFIFD, m_bLittleEndian);
        if (nOffsetEXIF != 0 &&
            !ReadIFDHeader(pTIFFHeader, nTIFFSize, nOffsetEXIF, m_bLittleEndian,
                           false, pEXIFIFD, pLastEXIF))
        {
            pEXIFIFD = NULL;
            pLastEXIF = NULL;
        }
    }

    uint8* pTagAcquisitionDate = FindTagWithFallback(
        pEXIFIFD, pLastEXIF, pIFD0, pLastIFD0, 0x9003, m_bLittleEndian);
    CString sAcqDate;
    ReadStringTag(sAcqDate, pTagAcquisitionDate, pTIFFHeader, nTIFFSize,
                  m_bLittleEndian);
    ParseDateString(m_acqDate, sAcqDate);

    uint8* pTagExposureTime = FindTagWithFallback(
        pEXIFIFD, pLastEXIF, pIFD0, pLastIFD0, 0x829A, m_bLittleEndian);
    ReadRationalTag(m_exposureTime, pTagExposureTime, pTIFFHeader, nTIFFSize,
                    m_bLittleEndian);

    uint8* pTagExposureBias = FindTagWithFallback(
        pEXIFIFD, pLastEXIF, pIFD0, pLastIFD0, 0x9204, m_bLittleEndian);
    m_dExposureBias = ReadDoubleTag(pTagExposureBias, pTIFFHeader, nTIFFSize,
                                    m_bLittleEndian);

    uint8* pTagFlash = FindTagWithFallback(pEXIFIFD, pLastEXIF, pIFD0,
                                           pLastIFD0, 0x9209, m_bLittleEndian);
    uint16 nFlash = ReadShortTag(pTagFlash, m_bLittleEndian);
    m_bFlashFired = (nFlash & 1) != 0;
    m_bFlashFlagPresent = (pTagFlash != NULL);

    uint8* pTagFocalLength = FindTagWithFallback(
        pEXIFIFD, pLastEXIF, pIFD0, pLastIFD0, 0x920A, m_bLittleEndian);
    m_dFocalLength =
        ReadDoubleTag(pTagFocalLength, pTIFFHeader, nTIFFSize, m_bLittleEndian);

    uint16 nShortVal = 0;
    uint8* pTagFocalLength35 = FindTagWithFallback(
        pEXIFIFD, pLastEXIF, pIFD0, pLastIFD0, 0xA405, m_bLittleEndian);
    if (TryReadShortTag(pTagFocalLength35, m_bLittleEndian, nShortVal))
    {
        m_nFocalLength35mm = (int)nShortVal;
    }

    uint8* pTagMeteringMode = FindTagWithFallback(
        pEXIFIFD, pLastEXIF, pIFD0, pLastIFD0, 0x9207, m_bLittleEndian);
    if (TryReadShortTag(pTagMeteringMode, m_bLittleEndian, nShortVal))
    {
        m_nMeteringMode = (int)nShortVal;
    }

    uint8* pTagWhiteBalance = FindTagWithFallback(
        pEXIFIFD, pLastEXIF, pIFD0, pLastIFD0, 0xA403, m_bLittleEndian);
    if (TryReadShortTag(pTagWhiteBalance, m_bLittleEndian, nShortVal))
    {
        m_nWhiteBalance = (int)nShortVal;
    }

    uint8* pTagExposureProgram = FindTagWithFallback(
        pEXIFIFD, pLastEXIF, pIFD0, pLastIFD0, 0x8822, m_bLittleEndian);
    if (TryReadShortTag(pTagExposureProgram, m_bLittleEndian, nShortVal))
    {
        m_nExposureProgram = (int)nShortVal;
    }

    uint8* pTagColorSpace = FindTagWithFallback(
        pEXIFIFD, pLastEXIF, pIFD0, pLastIFD0, 0xA001, m_bLittleEndian);
    if (TryReadShortTag(pTagColorSpace, m_bLittleEndian, nShortVal))
    {
        m_nColorSpace = (int)nShortVal;
    }

    uint8* pTagLensMake = FindTagWithFallback(
        pEXIFIFD, pLastEXIF, pIFD0, pLastIFD0, 0xA433, m_bLittleEndian);
    ReadStringTag(m_sLensMake, pTagLensMake, pTIFFHeader, nTIFFSize,
                  m_bLittleEndian, true);
    TrimString(m_sLensMake);

    uint8* pTagLensModel = FindTagWithFallback(
        pEXIFIFD, pLastEXIF, pIFD0, pLastIFD0, 0xA434, m_bLittleEndian);
    ReadStringTag(m_sLensModel, pTagLensModel, pTIFFHeader, nTIFFSize,
                  m_bLittleEndian, true);
    TrimString(m_sLensModel);

    uint8* pTagFNumber = FindTagWithFallback(
        pEXIFIFD, pLastEXIF, pIFD0, pLastIFD0, 0x829D, m_bLittleEndian);
    m_dFNumber =
        ReadDoubleTag(pTagFNumber, pTIFFHeader, nTIFFSize, m_bLittleEndian);

    uint8* pTagISOSpeed = FindTagWithFallback(
        pEXIFIFD, pLastEXIF, pIFD0, pLastIFD0, 0x8827, m_bLittleEndian);
    uint8* pTagISOSpeed2 = FindTagWithFallback(
        pEXIFIFD, pLastEXIF, pIFD0, pLastIFD0, 0x8833, m_bLittleEndian);
    m_nISOSpeed = (pTagISOSpeed != NULL)
                      ? ReadShortTag(pTagISOSpeed, m_bLittleEndian)
                      : ReadLongTag(pTagISOSpeed2, m_bLittleEndian);

    uint8* pTagUserComment = FindTagWithFallback(
        pEXIFIFD, pLastEXIF, pIFD0, pLastIFD0, 0x9286, m_bLittleEndian);
    ReadUserCommentTag(m_sUserComment, pTagUserComment, pTIFFHeader, nTIFFSize,
                       m_bLittleEndian);
    // Samsung Galaxy puts this useless comment into each JPEG, just ignore
    if (m_sUserComment == L"User comments")
    {
        m_sUserComment.Empty();
    }
}

void CEXIFReader::ParseIFD1Thumbnail(uint8* pTIFFHeader,
                                     size_t nTIFFSize,
                                     uint32 nOffsetIFD1)
{
    if (nOffsetIFD1 == 0)
    {
        return;
    }
    uint8* pIFD1 = NULL;
    uint8* pLastIFD1 = NULL;
    if (!ReadIFDHeader(pTIFFHeader, nTIFFSize, nOffsetIFD1, m_bLittleEndian,
                       false, pIFD1, pLastIFD1))
    {
        return;
    }
    m_pIFD1 = pIFD1;
    m_pLastIFD1 = pLastIFD1;
    uint8* pTagCompression =
        FindTag(m_pIFD1, pLastIFD1, 0x103, m_bLittleEndian);
    if (pTagCompression == NULL)
    {
        return;
    }
    if (ReadShortTag(pTagCompression, m_bLittleEndian) == 6)
    {
        // compressed
        uint8* pTagOffsetSOI =
            FindTag(m_pIFD1, pLastIFD1, 0x0201, m_bLittleEndian);
        uint8* pTagJPEGLen =
            FindTag(m_pIFD1, pLastIFD1, 0x0202, m_bLittleEndian);
        if (pTagOffsetSOI != NULL && pTagJPEGLen != NULL)
        {
            uint32 nOffsetSOI = ReadLongTag(pTagOffsetSOI, m_bLittleEndian);
            uint32 nJPEGBytes = ReadLongTag(pTagJPEGLen, m_bLittleEndian);
            if (nJPEGBytes >= 2 &&
                IsTIFFRangeValid(nOffsetSOI, nJPEGBytes, nTIFFSize))
            {
                uint8* pSOI = pTIFFHeader + nOffsetSOI;
                uint8* pSOF = (uint8*)Helpers::FindJPEGMarker(
                    pSOI, (int)nJPEGBytes, 0xC0);
                if (pSOF != NULL && (size_t)(pSOI + nJPEGBytes - pSOF) >= 9)
                {
                    m_nThumbWidth = pSOF[7] * 256 + pSOF[8];
                    m_nThumbHeight = pSOF[5] * 256 + pSOF[6];
                    m_nJPEGThumbStreamLen = (int)nJPEGBytes;
                    m_bHasJPEGCompressedThumbnail = true;
                }
            }
        }
    }
    else
    {
        // uncompressed
        uint8* pTagThumbWidth =
            FindTag(m_pIFD1, pLastIFD1, 0x0100, m_bLittleEndian);
        uint8* pTagThumbHeight =
            FindTag(m_pIFD1, pLastIFD1, 0x0101, m_bLittleEndian);
        if (pTagThumbWidth != NULL && pTagThumbHeight != NULL)
        {
            m_nThumbWidth = ReadShortOrLongTag(pTagThumbWidth, m_bLittleEndian);
            m_nThumbHeight =
                ReadShortOrLongTag(pTagThumbHeight, m_bLittleEndian);
        }
    }
}

CEXIFReader::~CEXIFReader(void)
{
    delete m_pLatitude;
    delete m_pLongitude;
}

void CEXIFReader::WriteImageOrientation(int nOrientation)
{
    if (m_pTagOrientation != NULL && ImageOrientationPresent())
    {
        WriteShortTag(m_pTagOrientation, (uint16)nOrientation, m_bLittleEndian);
    }
}

void CEXIFReader::DeleteThumbnail()
{
    if (m_pLastIFD0 != NULL)
    {
        WriteUInt(m_pLastIFD0, 0, m_bLittleEndian);
    }
}

void CEXIFReader::UpdateJPEGThumbnail(unsigned char* pJPEGStream,
                                      int nStreamLen,
                                      int nEXIFBlockLenCorrection,
                                      CSize)
{
    if (!m_bHasJPEGCompressedThumbnail || pJPEGStream == NULL ||
        nStreamLen < 0 || m_pApp1 == NULL || m_nApp1Size < 18 ||
        m_pIFD1 == NULL || m_pLastIFD1 == NULL)
    {
        return;
    }
    uint8* pTagOffsetSOI =
        FindTag(m_pIFD1, m_pLastIFD1, 0x0201, m_bLittleEndian);
    uint8* pTagJPEGBytes =
        FindTag(m_pIFD1, m_pLastIFD1, 0x0202, m_bLittleEndian);
    if (pTagOffsetSOI == NULL || pTagJPEGBytes == NULL)
    {
        return;
    }
    int nNewApp1Size = m_pApp1[2] * 256 + m_pApp1[3] + nEXIFBlockLenCorrection;
    if (nNewApp1Size < 2 || nNewApp1Size > 65535)
    {
        return;
    }
    uint32 nOffsetSOI = ReadLongTag(pTagOffsetSOI, m_bLittleEndian);
    if ((uint64_t)10 + (uint64_t)nOffsetSOI + 2ULL + (uint64_t)nStreamLen >
        (uint64_t)nNewApp1Size + 2ULL)
    {
        return;
    }
    uint8* pTIFFHeader = m_pApp1 + 10;
    uint8* pSOI = pTIFFHeader + nOffsetSOI;
    memcpy(pSOI + 2, pJPEGStream, (size_t)nStreamLen);

    WriteLongTag(pTagJPEGBytes, (uint32)nStreamLen + 2, m_bLittleEndian);
    m_pApp1[2] = (uint8)(nNewApp1Size >> 8);
    m_pApp1[3] = (uint8)(nNewApp1Size & 0xFF);
}

void CEXIFReader::ParseGPSSubIFD(uint8* pTIFFHeader,
                                 size_t nTIFFSize,
                                 uint8* pIFD0,
                                 uint8* pLastIFD0)
{
    uint8* pTagGPSIFD = FindTag(pIFD0, pLastIFD0, 0x8825, m_bLittleEndian);
    if (pTagGPSIFD == NULL)
    {
        return;
    }
    uint32 nOffsetGPS = ReadLongTag(pTagGPSIFD, m_bLittleEndian);
    if (nOffsetGPS == 0)
    {
        return;
    }
    uint8* pGPSIFD = NULL;
    uint8* pLastGPS = NULL;
    if (!ReadIFDHeader(pTIFFHeader, nTIFFSize, nOffsetGPS, m_bLittleEndian,
                       false, pGPSIFD, pLastGPS))
    {
        return;
    }

    uint8* pTagLatitudeRef = FindTag(pGPSIFD, pLastGPS, 0x1, m_bLittleEndian);
    if (pTagLatitudeRef == NULL)
    {
        return;
    }
    CString latitudeRef;
    ReadStringTag(latitudeRef, pTagLatitudeRef, pTIFFHeader, nTIFFSize,
                  m_bLittleEndian, false, 2);

    uint8* pTagLatitude = FindTag(pGPSIFD, pLastGPS, 0x2, m_bLittleEndian);
    m_pLatitude = ReadGPSCoordinate(pTIFFHeader, pTagLatitude, nTIFFSize,
                                    latitudeRef, m_bLittleEndian);

    uint8* pTagLongitudeRef = FindTag(pGPSIFD, pLastGPS, 0x3, m_bLittleEndian);
    if (pTagLongitudeRef == NULL)
    {
        return;
    }
    CString longitudeRef;
    ReadStringTag(longitudeRef, pTagLongitudeRef, pTIFFHeader, nTIFFSize,
                  m_bLittleEndian, false, 2);

    uint8* pTagLongitude = FindTag(pGPSIFD, pLastGPS, 0x4, m_bLittleEndian);
    m_pLongitude = ReadGPSCoordinate(pTIFFHeader, pTagLongitude, nTIFFSize,
                                     longitudeRef, m_bLittleEndian);

    uint8* pTagAltitude = FindTag(pGPSIFD, pLastGPS, 0x6, m_bLittleEndian);
    if (pTagAltitude != NULL)
    {
        m_dAltitude = ReadDoubleTag(pTagAltitude, pTIFFHeader, nTIFFSize,
                                    m_bLittleEndian);
        uint8* pTagAltitudeRef =
            FindTag(pGPSIFD, pLastGPS, 0x5, m_bLittleEndian);
        if (pTagAltitudeRef != NULL && *(pTagAltitudeRef + 8) == 1)
        {
            m_dAltitude *= -1;
        }
    }
}

GPSCoordinate* CEXIFReader::ReadGPSCoordinate(uint8* pTIFFHeader,
                                              uint8* pTagLatOrLong,
                                              size_t nTIFFSize,
                                              LPCWSTR reference,
                                              bool bLittleEndian)
{
    if (pTagLatOrLong == NULL)
    {
        return NULL;
    }
    double dDeg =
        ReadDoubleTag(pTagLatOrLong, pTIFFHeader, nTIFFSize, 0, bLittleEndian);
    double dMin =
        ReadDoubleTag(pTagLatOrLong, pTIFFHeader, nTIFFSize, 1, bLittleEndian);
    double dSec =
        ReadDoubleTag(pTagLatOrLong, pTIFFHeader, nTIFFSize, 2, bLittleEndian);
    if (dDeg == UNKNOWN_DOUBLE_VALUE || dMin == UNKNOWN_DOUBLE_VALUE ||
        dSec == UNKNOWN_DOUBLE_VALUE)
    {
        return NULL;
    }

    return new GPSCoordinate(reference, dDeg, dMin, dSec);
}

LPCWSTR CEXIFReader::GetMeteringModeString(int nMeteringMode)
{
    switch (nMeteringMode)
    {
        case 1:
            return L"Average";
        case 2:
            return L"Center-weighted";
        case 3:
            return L"Spot";
        case 4:
            return L"Multi-spot";
        case 5:
            return L"Pattern";
        case 6:
            return L"Partial";
        default:
            return NULL;
    }
}

LPCWSTR CEXIFReader::GetWhiteBalanceString(int nWhiteBalance)
{
    switch (nWhiteBalance)
    {
        case 0:
            return L"Auto";
        case 1:
            return L"Manual";
        default:
            return NULL;
    }
}

LPCWSTR CEXIFReader::GetExposureProgramString(int nExposureProgram)
{
    switch (nExposureProgram)
    {
        case 1:
            return L"Manual";
        case 2:
            return L"Normal";
        case 3:
            return L"Aperture Priority";
        case 4:
            return L"Shutter Priority";
        case 5:
            return L"Creative";
        case 6:
            return L"Action";
        case 7:
            return L"Portrait";
        case 8:
            return L"Landscape";
        default:
            return NULL;
    }
}
