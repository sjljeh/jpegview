#include "stdafx.h"
#include "Helpers.h"
#if defined(_M_AMD64) || defined(_M_X64)
#include <immintrin.h>
#endif
#include "NLS.h"
#include "MultiMonitorSupport.h"
#include "JPEGImage.h"
#include "FileList.h"
#include "SettingsProvider.h"
#include <math.h>
#include <mutex>
#include <string>
#include <vector>

namespace Helpers
{

float ScreenScaling = -1.0f;

WCHAR CReplacePipe::sm_buffer[MAX_SIZE_REPLACE_PIPE];

CReplacePipe::CReplacePipe(LPCWSTR sText)
{
    wcsncpy_s(sm_buffer, MAX_SIZE_REPLACE_PIPE, sText, _TRUNCATE);
    sm_buffer[MAX_SIZE_REPLACE_PIPE - 1] = 0;
    WCHAR* pPtr = sm_buffer;
    while (*pPtr != 0)
    {
        if (*pPtr == L'|')
        {
            *pPtr = 0;
        }
        pPtr++;
    }
}

static std::mutex s_appPathMutex;
static bool s_appPathInitialized = false;
static WCHAR buffAppPath[MAX_PATH + 32] = L"";

LPCWSTR JPEGViewAppDataPath()
{
    std::lock_guard<std::mutex> lock(s_appPathMutex);
    if (!s_appPathInitialized)
    {
        s_appPathInitialized = true;
        if (SUCCEEDED(::SHGetFolderPath(NULL, CSIDL_APPDATA, NULL,
                                        SHGFP_TYPE_CURRENT, buffAppPath)))
        {
            wcscat_s(buffAppPath, MAX_PATH + 32, L"\\JPEGView\\");
        }
        else
        {
            buffAppPath[0] = 0;
        }
    }
    return buffAppPath;
}

void SetJPEGViewAppDataPath(LPCWSTR sPath)
{
    std::lock_guard<std::mutex> lock(s_appPathMutex);
    wcscpy_s(buffAppPath, MAX_PATH + 32, sPath);
    s_appPathInitialized = true;
}

CSize GetImageRect(int nWidth,
                   int nHeight,
                   int nScreenWidth,
                   int nScreenHeight,
                   bool bAllowZoomIn,
                   bool bFillCrop,
                   bool bLimitAR,
                   double& dZoom)
{
    double dAR1 = (double)nWidth / nScreenWidth;
    double dAR2 = (double)nHeight / nScreenHeight;
    double dARMin = min(dAR1, dAR2);
    double dARMax = max(dAR1, dAR2);
    double dAR = bFillCrop ? dARMin : dARMax;
    if (dAR <= 1.0 && !bAllowZoomIn)
    {
        if (bFillCrop)
        {
            dAR = dARMax;
        }
        if (dAR <= 1.0)
        {
            dZoom = 1.0;
            return CSize(nWidth, nHeight);
        }
    }
    if (bFillCrop && bLimitAR)
    {
        if (((nWidth / dAR * nHeight / dAR) / (nScreenWidth * nScreenHeight)) >
            1.5)
        {
            dAR = dARMax;  // use fit to screen
        }
    }
    dZoom = 1.0 / dAR;
    dZoom = min(ZoomMax, dZoom);
    CSize size((int)(nWidth / dAR + 0.5), (int)(nHeight / dAR + 0.5));
    if (abs(size.cx - nScreenWidth) <= 1 && abs(size.cy - nScreenHeight) <= 1)
    {
        // allow 1 pixel tolerance to screen size - prefer screen size in this
        // case to prevent another resize operation to fit image
        dZoom = (nScreenWidth > nScreenHeight)
                    ? (double)nScreenWidth / nWidth
                    : (double)nScreenHeight / nHeight;
        dZoom = min(ZoomMax, dZoom);
        return CSize(nScreenWidth, nScreenHeight);
    }
    return size;
}

CString SystemTimeToString(const SYSTEMTIME& time)
{
    WCHAR sBufferDate[64] = {};
    WCHAR sBufferDay[8] = {};
    WCHAR sBufferTime[64] = {};
    if (::GetDateFormat(LOCALE_USER_DEFAULT, 0, &time, L"ddd", sBufferDay,
                        _countof(sBufferDay)) == 0)
    {
        sBufferDay[0] = 0;
    }
    if (::GetDateFormat(LOCALE_USER_DEFAULT, DATE_SHORTDATE, &time, NULL,
                        sBufferDate, _countof(sBufferDate)) == 0)
    {
        sBufferDate[0] = 0;
    }
    if (::GetTimeFormat(LOCALE_USER_DEFAULT, TIME_NOSECONDS, &time, NULL,
                        sBufferTime, _countof(sBufferTime)) == 0)
    {
        sBufferTime[0] = 0;
    }
    return CString(sBufferDay) + L" " + sBufferDate + L" " + sBufferTime;
}

CSize GetImageRect(int nWidth,
                   int nHeight,
                   int nScreenWidth,
                   int nScreenHeight,
                   EAutoZoomMode eAutoZoomMode,
                   double& dZoom)
{
    GetImageRect(
        nWidth, nHeight, nScreenWidth, nScreenHeight,
        eAutoZoomMode == ZM_FitToScreen || eAutoZoomMode == ZM_FillScreen,
        eAutoZoomMode == ZM_FillScreenNoZoom || eAutoZoomMode == ZM_FillScreen,
        eAutoZoomMode == ZM_FillScreenNoZoom, dZoom);
    return CSize((int)(nWidth * dZoom + 0.5), (int)(nHeight * dZoom + 0.5));
}

CSize GetVirtualImageSize(CSize originalImageSize,
                          CSize screenSize,
                          EAutoZoomMode eAutoZoomMode,
                          double& dZoom,
                          int nMaxDimension)
{
    int nLimit = max(1, nMaxDimension);
    CSize newSize;
    if (dZoom < 0.0)
    {
        // zoom not set, interpret as 'fit to screen'
        // ---------------------------------------------
        newSize = Helpers::GetImageRect(originalImageSize.cx,
                                        originalImageSize.cy, screenSize.cx,
                                        screenSize.cy, eAutoZoomMode, dZoom);
    }
    else
    {
        // zoom set, use this value for the new size
        // ---------------------------------------------
        double dW = min((double)nLimit,
                        max(1.0, (double)originalImageSize.cx * dZoom + 0.5));
        double dH = min((double)nLimit,
                        max(1.0, (double)originalImageSize.cy * dZoom + 0.5));
        newSize = CSize((int)dW, (int)dH);
    }
    newSize.cx = max(1, min(nLimit, newSize.cx));
    newSize.cy = max(1, min(nLimit, newSize.cy));
    return newSize;
}

CPoint LimitOffsets(const CPoint& offsets,
                    const CSize& rectSize,
                    const CSize& outerRect)
{
    int nMaxOffsetX = (outerRect.cx - rectSize.cx) / 2;
    nMaxOffsetX = max(0, nMaxOffsetX);
    int nMaxOffsetY = (outerRect.cy - rectSize.cy) / 2;
    nMaxOffsetY = max(0, nMaxOffsetY);
    return CPoint(max(-nMaxOffsetX, min(+nMaxOffsetX, offsets.x)),
                  max(-nMaxOffsetY, min(+nMaxOffsetY, offsets.y)));
}

CRect InflateRect(const CRect& rect, float fAmount)
{
    CRect r(rect);
    int nAmount = (int)(fAmount * r.Width());
    r.InflateRect(-nAmount, -nAmount);
    return ((r.Height() & 1) == 1) ? CRect(r.left, r.top, r.right, r.bottom - 1)
                                   : r;
}

CRect FitRectIntoRect(CSize size, CRect fitRect)
{
    double ratioSource = (double)size.cx / size.cy;
    double ratioTarget = (double)fitRect.Width() / fitRect.Height();
    if (ratioSource > ratioTarget)
    {
        // fit x
        int targetHeight = Helpers::RoundToInt(fitRect.Width() / ratioSource);
        int startY = fitRect.top + (fitRect.Height() - targetHeight) / 2;
        return CRect(fitRect.left, startY, fitRect.right,
                     startY + targetHeight);
    }
    else
    {
        // fit y
        int targetWidth = Helpers::RoundToInt(fitRect.Height() * ratioSource);
        int startX = fitRect.left + (fitRect.Width() - targetWidth) / 2;
        return CRect(startX, fitRect.top, startX + targetWidth, fitRect.bottom);
    }
}

CRect FillRectAroundRect(CSize size, CRect fillRect)
{
    double ratioSource = (double)size.cx / size.cy;
    double ratioTarget = (double)fillRect.Width() / fillRect.Height();
    if (ratioSource > ratioTarget)
    {
        // fill height
        int targetWidth = Helpers::RoundToInt(fillRect.Height() * ratioSource);
        int startX = fillRect.left + (fillRect.Width() - targetWidth) / 2;
        return CRect(startX, fillRect.top, startX + targetWidth,
                     fillRect.bottom);
    }
    else
    {
        // fill width
        int targetHeight = Helpers::RoundToInt(fillRect.Width() / ratioSource);
        int startY = fillRect.top + (fillRect.Height() - targetHeight) / 2;
        return CRect(fillRect.left, startY, fillRect.right,
                     startY + targetHeight);
    }
}

void GetZoomParameters(float& fZoom,
                       CPoint& offsets,
                       CSize imageSize,
                       CSize windowSize,
                       CRect zoomRect)
{
    int nZoomWidth = zoomRect.Width();
    int nZoomHeight = zoomRect.Height();

    bool bTakeW = ((float)windowSize.cx / windowSize.cy <
                   (float)nZoomWidth / nZoomHeight);
    if (bTakeW)
    {
        // Width is dominating
        fZoom = (float)windowSize.cx / nZoomWidth;
    }
    else
    {
        // Height is dominating
        fZoom = (float)windowSize.cy / nZoomHeight;
    }
    if (fZoom < 0.0001 || fZoom > Helpers::ZoomMax)
    {
        fZoom = -1.0f;
        return;
    }

    int nZoomRectMiddleX = (zoomRect.right + zoomRect.left) / 2;
    int nOffsetX = Helpers::RoundToInt(fZoom * imageSize.cx * 0.5 -
                                       fZoom * nZoomRectMiddleX);

    int nZoomRectMiddleY = (zoomRect.bottom + zoomRect.top) / 2;
    int nOffsetY = Helpers::RoundToInt(fZoom * imageSize.cy * 0.5 -
                                       fZoom * nZoomRectMiddleY);

    offsets = CPoint(nOffsetX, nOffsetY);
}

#if defined(_M_AMD64) || defined(_M_X64)
static CPUType ProbeSSEorAVX2()
{
    __try
    {
        // check max supported basic CPUID leaf first
        int abcd[4];
        __cpuid(abcd, 0);
        int maxLeaf = abcd[0];
        if (maxLeaf < 1)
        {
            return CPU_SSE;
        }

        // check if CPU supports AVX and the xgetbv instruction
        __cpuid(abcd, 1);
        if ((abcd[2] & 0x18000000) != 0x18000000)  // AVX and OSXSAVE bits
        {
            return CPU_SSE;
        }
        if ((abcd[2] & 0x04000000) == 0)  // XSAVE bit, support for xgetbv
        {
            return CPU_SSE;
        }

        // check if operating system supports AVX(2)
        unsigned long long xcr0 = _xgetbv(0);
        if ((xcr0 & 6) != 6)
        {
            return CPU_SSE;  // nope, only use SSE
        }

        // check if AVX2 instructions are supported
        if (maxLeaf < 7)
        {
            return CPU_SSE;
        }
        const int AVX2BITMASK = 1 << 5;
        __cpuidex(abcd, 7, 0);
        return (abcd[1] & AVX2BITMASK) ? CPU_AVX2 : CPU_SSE;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return CPU_SSE;
    }
}
#endif

CPUType ProbeCPU(void)
{
#if defined(_M_AMD64) || defined(_M_X64)
    static const CPUType cpuType =
        ProbeSSEorAVX2();  // 64 bit x86 always supports at least SSE2
    return cpuType;
#elif defined(_M_IX86)
    static CPUType cpuType = CPU_Unknown;
    if (cpuType != CPU_Unknown)
    {
        return cpuType;
    }

    // Structured exception handling is mandatory, try/catch(...) does not catch
    // such severe stuff.
    cpuType = CPU_Generic;
    __try
    {
        uint32 FeatureMask;
        _asm {
			mov eax, 1
			cpuid
			mov FeatureMask, edx
        }
        if ((FeatureMask & (1 << 26)) != 0)
        {
            cpuType = CPU_SSE;  // this means SSE2
        }
        else if ((FeatureMask & (1 << 25)) != 0)
        {
            cpuType = CPU_MMX;  // yes, we need SSE as the pmax/pmin stuff was
                                // coming with the PIII and SSE
        }
        else
        {
            // last chance - check if AMD and if yes, test for AMD MMX
            // extensions that also implement pmax/pmin
            _asm {
				mov eax, 0
				cpuid
				cmp ebx, 0x68747541  // is AMD processor?
				jne GiveUp
				mov eax, 0x80000001
				cpuid
				mov FeatureMask, edx
				jmp Done
GiveUp:
				mov FeatureMask, 0
Done:
            }
            if ((FeatureMask & (1 << 22)) != 0)
            {
                cpuType = CPU_MMX;  // extended AMD MMX instructions
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        // even CPUID is not supported, use generic code
        return cpuType;
    }
    return cpuType;
#else
    // Non-x86 architectures (ARM32, ARM64) use the compiler-optimizable
    // generic C++ processing paths.
    return CPU_Generic;
#endif
}

int NumCoresPerPhysicalProc(void)
{
    DWORD dwReturnLength = 0;
    ::GetLogicalProcessorInformation(NULL, &dwReturnLength);
    if (dwReturnLength >= sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION) &&
        ::GetLastError() == ERROR_INSUFFICIENT_BUFFER)
    {
        size_t nElems = (dwReturnLength +
                         sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION) - 1) /
                        sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION);
        std::vector<SYSTEM_LOGICAL_PROCESSOR_INFORMATION> buffer(nElems);
        SYSTEM_LOGICAL_PROCESSOR_INFORMATION* pInfo = buffer.data();
        if (::GetLogicalProcessorInformation(pInfo, &dwReturnLength))
        {
            DWORD nCount = dwReturnLength /
                           (DWORD)sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION);
            int nCores = 0;
            for (DWORD i = 0; i < nCount; i++)
            {
                if (pInfo[i].Relationship == RelationProcessorCore)
                {
                    nCores++;
                }
            }
            if (nCores > 0)
            {
                return nCores;
            }
        }
    }

    SYSTEM_INFO sysInfo{};
    ::GetSystemInfo(&sysInfo);
    return (sysInfo.dwNumberOfProcessors > 0)
               ? (int)sysInfo.dwNumberOfProcessors
               : 1;
}

bool PatternMatch(LPCWSTR& sMatchingPattern, LPCWSTR sString, LPCWSTR sPattern)
{
    sMatchingPattern = NULL;
    if (sString == NULL || sPattern == NULL || *sPattern == 0)
    {
        return false;
    }
    LPCWSTR pInStr = sString;
    LPCWSTR pInPat = sPattern;
    while (*pInPat != 0)
    {
        bool bThisPatternFails = false;
        while (*pInPat == L';')
        {
            pInPat++;  // skip sequences of separators
        }
        sMatchingPattern = pInPat;
        while (*pInPat != 0 && *pInPat != L';')
        {
            bool bAsterix = false;
            if (*pInPat == L'*')
            {
                pInPat++;
                bAsterix = true;
            }
            LPCWSTR pPatStart = pInPat;
            while (*pPatStart != 0 && *pPatStart != L'*' && *pPatStart != L';')
            {
                pPatStart++;
            }
            int nPatLen = (int)(pPatStart - pInPat);
            if (nPatLen > 0)
            {
                if (bAsterix)
                {
                    while (*pInStr != 0 &&
                           _wcsnicmp(pInPat, pInStr, nPatLen) != 0)
                    {
                        pInStr++;
                    }
                    if (*pInStr == 0)
                    {
                        bThisPatternFails = true;
                        while (*pInPat != 0 && *pInPat != L';')
                        {
                            pInPat++;
                        }
                    }
                    else
                    {
                        pInStr += nPatLen;
                        pInPat += nPatLen;
                    }
                }
                else
                {
                    if (_wcsnicmp(pInPat, pInStr, nPatLen) != 0)
                    {
                        bThisPatternFails = true;
                        while (*pInPat != 0 && *pInPat != L';')
                        {
                            pInPat++;
                        }
                    }
                    else
                    {
                        pInStr += nPatLen;
                        pInPat += nPatLen;
                    }
                }
            }
        }
        if (!bThisPatternFails)
        {
            return true;
        }
        pInStr = sString;
        if (*pInPat != 0)
        {
            pInPat++;
        }
    }
    return false;
}

int FindMoreSpecificPattern(LPCWSTR sPattern1, LPCWSTR sPattern2)
{
    if (sPattern1 == NULL)
    {
        return (sPattern2 == NULL) ? 0 : -1;
    }
    else if (sPattern2 == NULL)
    {
        return 1;
    }
    while (*sPattern1 != 0 && *sPattern1 != L';' && *sPattern2 != 0 &&
           *sPattern2 != L';' && _totlower(*sPattern1) == _totlower(*sPattern2))
    {
        sPattern1++;
        sPattern2++;
    }
    if (*sPattern1 == 0 || *sPattern1 == L';')
    {
        if (*sPattern2 == 0 || *sPattern2 == L';')
        {
            return 0;  // no one is more specific
        }
        else
        {
            return -1;  // sPattern2 is more specific
        }
    }
    else if (*sPattern2 == 0 || *sPattern2 == L';')
    {
        return 1;  // sPattern1 is more specific
    }
    else
    {
        if (*sPattern1 == L'*')
        {
            return -1;  // pattern 1 accepts any char, thus sPattern2 is more
                        // specific
        }
        else if (*sPattern2 == L'*')
        {
            return 1;  // sPattern1 is more specific
        }
        return 0;
    }
}

// calculate CRT table
void CalcCRCTable(unsigned int crc_table[256])
{
    for (int n = 0; n < 256; n++)
    {
        unsigned int c = (unsigned int)n;
        for (int k = 0; k < 8; k++)
        {
            if (c & 1)
            {
                c = 0xedb88320L ^ (c >> 1);
            }
            else
            {
                c = c >> 1;
            }
        }
        crc_table[n] = c;
    }
}

void* FindJPEGMarker(void* pJPEGStream,
                     int nStreamLength,
                     unsigned char nMarker)
{
    uint8* pStream = (uint8*)pJPEGStream;
    if (pStream == NULL || nStreamLength < 3 || pStream[0] != 0xFF ||
        pStream[1] != 0xD8)
    {
        return NULL;  // not a JPEG
    }
    int nIndex = 2;
    do
    {
        if (pStream[nIndex] == 0xFF)
        {
            // block header found, skip padding bytes
            while (nIndex < nStreamLength && pStream[nIndex] == 0xFF)
            {
                nIndex++;
            }
            if (nIndex >= nStreamLength)
            {
                return NULL;
            }
            if (pStream[nIndex] == 0 || pStream[nIndex] == nMarker)
            {
                break;  // 0xFF 0x00 is part of pixel block, break
            }
            else
            {
                // it's a block marker, read length of block and skip the block
                nIndex++;
                if (nIndex + 1 < nStreamLength)
                {
                    int nBlockLen = pStream[nIndex] * 256 + pStream[nIndex + 1];
                    if (nBlockLen < 2 || nIndex > nStreamLength - nBlockLen)
                    {
                        return NULL;
                    }
                    nIndex += nBlockLen;
                }
                else
                {
                    return NULL;
                }
            }
        }
        else
        {
            break;  // block with pixel data found, start hashing from here
        }
    } while (nIndex < nStreamLength);

    if (nIndex < nStreamLength &&
        (nMarker == 0 ||
         (pStream[nIndex] == nMarker && pStream[nIndex - 1] == 0xFF)))
    {
        return &(pStream[nIndex - 1]);  // place on marker start
    }
    else
    {
        return NULL;
    }
}

void* FindEXIFBlock(void* pJPEGStream, int nStreamLength)
{
    uint8* pEXIFBlock =
        (uint8*)Helpers::FindJPEGMarker(pJPEGStream, nStreamLength, 0xE1);
    if (pEXIFBlock == NULL)
    {
        return NULL;
    }
    uint8* pEnd = (uint8*)pJPEGStream + nStreamLength;
    if (pEnd - pEXIFBlock < 8 ||
        strncmp((const char*)(pEXIFBlock + 4), "Exif", 4) != 0)
    {
        return NULL;
    }
    int nSegLen = pEXIFBlock[2] * 256 + pEXIFBlock[3];
    if (nSegLen < 6 || pEnd - pEXIFBlock < 2 + nSegLen)
    {
        return NULL;
    }
    return pEXIFBlock;
}

__int64 CalculateJPEGFileHash(void* pJPEGStream, int nStreamLength)
{
    uint8* pStream = (uint8*)pJPEGStream;
    void* pPixelStart = FindJPEGMarker(pJPEGStream, nStreamLength, 0);
    if (pPixelStart == NULL)
    {
        return 0;
    }
    int nIndex = (int)((uint8*)pPixelStart - (uint8*)pJPEGStream + 1);

    // take whole stream in case of inconsistency or if remaining part is too
    // small
    if (nStreamLength - nIndex < 4)
    {
        nIndex = 0;
        assert(false);
    }

    // now we can calculate the hash over the compressed pixel data
    // do not look at every byte due to performance reasons
    const int nTotalLookups = 10000;
    int nIncrement = (nStreamLength - nIndex) / nTotalLookups;
    nIncrement = max(1, nIncrement);

    unsigned int crc_table[256];
    CalcCRCTable(crc_table);
    uint32 crcValue = 0xffffffff;
    unsigned int sumValue = 0;
    while (nIndex < nStreamLength)
    {
        sumValue += pStream[nIndex];
        crcValue =
            crc_table[(crcValue ^ pStream[nIndex]) & 0xff] ^ (crcValue >> 8);
        nIndex += nIncrement;
    }

    return ((__int64)crcValue << 32) + sumValue;
}

CString TryConvertFromUTF8(uint8* pComment, int nLengthInBytes)
{
    wchar_t* pCommentUnicode = new wchar_t[nLengthInBytes + 1];
    char* pCommentBack = new char[nLengthInBytes + 1];
    CString result;
    int nCharsConverted =
        ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (LPCSTR)pComment,
                              nLengthInBytes, pCommentUnicode, nLengthInBytes);
    if (nCharsConverted > 0)
    {
        pCommentUnicode[nCharsConverted] = 0;
        if (::WideCharToMultiByte(CP_UTF8, 0, pCommentUnicode, -1, pCommentBack,
                                  nLengthInBytes + 1, NULL, NULL) > 0)
        {
            if (memcmp(pComment, pCommentBack, nLengthInBytes) == 0)
            {
                result = CString((LPCWSTR)pCommentUnicode);
            }
        }
    }
    delete[] pCommentUnicode;
    delete[] pCommentBack;
    return result;
}

CString GetJPEGComment(void* pJPEGStream, int nStreamLength)
{
    uint8* pCommentSeg =
        (uint8*)FindJPEGMarker(pJPEGStream, nStreamLength, 0xFE);
    if (pCommentSeg == NULL)
    {
        return CString("");
    }
    uint8* pEnd = (uint8*)pJPEGStream + nStreamLength;
    if (pEnd - pCommentSeg < 4)
    {
        return CString("");
    }
    pCommentSeg += 2;
    int nCommentLen = pCommentSeg[0] * 256 + pCommentSeg[1] - 2;
    if (nCommentLen <= 0)
    {
        return CString("");
    }

    uint8* pComment = &(pCommentSeg[2]);
    if (pEnd - pComment < nCommentLen)
    {
        return CString("");
    }
    if (nCommentLen > 2 && (nCommentLen & 1) == 0)
    {
        if (pComment[0] == 0xFF && pComment[1] == 0xFE)
        {
            // UTF16 little endian (copy into aligned WCHAR buffer)
            int nChars = (nCommentLen - 2) / 2;
            CString sResult;
            if (nChars > 0)
            {
                WCHAR* pBuf = sResult.GetBuffer(nChars);
                if (pBuf != NULL)
                {
                    memcpy(pBuf, &(pComment[2]),
                           (size_t)nChars * sizeof(WCHAR));
                    sResult.ReleaseBuffer(nChars);
                }
            }
            return sResult;
        }
        else if (pComment[0] == 0xFE && pComment[1] == 0xFF)
        {
            // UTF16 big endian -> cannot read
            return CString("");
        }
    }

    CString sConvertedFromUTF8 = TryConvertFromUTF8(pComment, nCommentLen);
    if (!sConvertedFromUTF8.IsEmpty())
    {
        return (sConvertedFromUTF8.Find(L"Intel(R) JPEG Library") != -1)
                   ? CString("")
                   : sConvertedFromUTF8;
    }

    // check if this is a reasonable string - it must contain enough characters
    // between a and z and A and Z
    if (nCommentLen < 7)
    {
        return CString("");  // cannot check for such short strings, do not use
    }
    int nGoodChars = 0;
    for (int i = 0; i < nCommentLen; i++)
    {
        uint8 ch = pComment[i];
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == ' ' ||
            ch == ',' || ch == '.' || (ch >= '0' && ch <= '9'))
        {
            nGoodChars++;
        }
    }
    // The Intel lib puts this useless comment into each JPEG it writes - filter
    // this out as nobody is interested in that...
    if (nCommentLen > 20)
    {
        std::string sCommentA((const char*)pComment, (size_t)nCommentLen);
        if (sCommentA.find("Intel(R) JPEG Library") != std::string::npos)
        {
            return CString("");
        }
    }

    return (nGoodChars > nCommentLen * 8 / 10)
               ? CString((LPCSTR)pComment, nCommentLen)
               : CString("");
}

void ClearJPEGComment(void* pJPEGStream, int nStreamLength)
{
    uint8* pCommentSeg =
        (uint8*)FindJPEGMarker(pJPEGStream, nStreamLength, 0xFE);
    if (pCommentSeg == NULL)
    {
        return;
    }
    uint8* pEnd = (uint8*)pJPEGStream + nStreamLength;
    if (pEnd - pCommentSeg < 4)
    {
        return;
    }
    pCommentSeg += 2;
    int nCommentLen = pCommentSeg[0] * 256 + pCommentSeg[1] - 2;
    if (nCommentLen <= 0)
    {
        return;
    }
    pCommentSeg += 2;
    if (pEnd - pCommentSeg >= nCommentLen)
    {
        memset(pCommentSeg, 0, nCommentLen);
    }
}

static __int64 QueryPerfFrequencyOnce()
{
    LARGE_INTEGER li{};
    return ::QueryPerformanceFrequency(&li) ? li.QuadPart : 0;
}

double GetExactTickCount()
{
    static const __int64 nFrequency = QueryPerfFrequencyOnce();
    if (nFrequency == 0)
    {
        return ::GetTickCount();
    }
    else
    {
        LARGE_INTEGER nCounter{};
        ::QueryPerformanceCounter(&nCounter);
        return (1000.0 * (double)nCounter.QuadPart) / (double)nFrequency;
    }
}

int GetWindowCaptionSize()
{
    return ::GetSystemMetrics(SM_CYCAPTION);
}

CSize GetTotalBorderSize()
{
    const int SM_CXP_ADDEDBORDER =
        92;  // in MSDN this is SM_CXPADDEDBORDER, but for some reason it's not
             // always available depending on configuration
    int nBorderWidth = (::GetSystemMetrics(SM_CXSIZEFRAME) +
                        ::GetSystemMetrics(SM_CXP_ADDEDBORDER)) *
                       2;
    int nBorderHeight = (::GetSystemMetrics(SM_CYSIZEFRAME) +
                         ::GetSystemMetrics(SM_CXP_ADDEDBORDER)) *
                            2 +
                        ::GetSystemMetrics(SM_CYCAPTION);
    return CSize(nBorderWidth, nBorderHeight);
}

CRect GetWindowRectMatchingImageSize(HWND hWnd,
                                     CSize minSize,
                                     CSize maxSize,
                                     double& dZoom,
                                     CJPEGImage* pImage,
                                     bool bForceCenterWindow,
                                     bool bKeepAspectRatio,
                                     bool bWindowBorderless)
{
    int nOrigWidth = (pImage == NULL) ? ::GetSystemMetrics(SM_CXSCREEN) / 2
                                      : pImage->OrigWidth();
    int nOrigWidthUnzoomed = nOrigWidth;
    int nOrigHeight = (pImage == NULL) ? ::GetSystemMetrics(SM_CYSCREEN) / 2
                                       : pImage->OrigHeight();
    if (dZoom == ZoomMax)
    {
        // NOTE: somewhat hacky, but the original code did not account for
        // ZoomMax == DBL_MAX, causing overflows
        //       This workaround artificially calculates an image that is == the
        //       maximum allowed dimensions, so as to not overflow int or double
        //
        // when dZoom was unbounded to DBL_MAX in 1.1.44, doing any arithmetic
        // would cause the nOrig* to overflow So just set to scaled maximum
        // allowed image dimension on one side the math below will not overflow,
        // and it stays within the bounds of an integer
        if (nOrigWidth == nOrigHeight)
        {
            // ratio is 1:1
            nOrigWidth = nOrigHeight = MAX_IMAGE_DIMENSION;
        }
        else if (nOrigWidth > nOrigHeight)
        {
            // wider than high
            nOrigHeight =
                (int)((double)nOrigHeight / nOrigWidth *
                      MAX_IMAGE_DIMENSION);  // max * height/width ratio
            nOrigWidth = MAX_IMAGE_DIMENSION;
        }
        else
        {
            // higher than wide
            nOrigWidth =
                (int)((double)nOrigWidth / nOrigHeight *
                      MAX_IMAGE_DIMENSION);  // max * width/height ratio
            nOrigHeight = MAX_IMAGE_DIMENSION;
        }
    }
    else if (dZoom > 0)
    {
        double dW =
            min((double)INT_MAX, max(1.0, (double)nOrigWidth * dZoom + 0.5));
        double dH =
            min((double)INT_MAX, max(1.0, (double)nOrigHeight * dZoom + 0.5));
        nOrigWidth = (int)dW;
        nOrigHeight = (int)dH;
    }

    CSize borderSize;
    if (!bWindowBorderless)
    {
        borderSize = GetTotalBorderSize();
    }
    else
    {
        borderSize = {0, 0};
    }

    int nRequiredWidth = borderSize.cx + nOrigWidth;
    int nRequiredHeight = borderSize.cy + nOrigHeight;
    CRect workingArea = CMultiMonitorSupport::GetWorkingRect(hWnd);
    if (bKeepAspectRatio && (nRequiredWidth > workingArea.Width() ||
                             nRequiredHeight > workingArea.Height()))
    {
        double dFitZoom;
        CSize imageRect = Helpers::GetImageRect(
            nOrigWidth, nOrigHeight,
            min(maxSize.cx, workingArea.Width() - borderSize.cx),
            min(maxSize.cy, workingArea.Height() - borderSize.cy), false, false,
            false, dFitZoom);
        nRequiredWidth = imageRect.cx + borderSize.cx;
        nRequiredHeight = imageRect.cy + borderSize.cy;
    }
    else
    {
        nRequiredWidth =
            min(maxSize.cx, min(workingArea.Width(), nRequiredWidth));
        nRequiredHeight =
            min(maxSize.cy, min(workingArea.Height(), nRequiredHeight));
    }
    nRequiredWidth = max(minSize.cx, nRequiredWidth);
    nRequiredHeight = max(minSize.cy, nRequiredHeight);
    dZoom = ((double)(nRequiredWidth - borderSize.cx)) / nOrigWidthUnzoomed;
    CRect wndRect;
    ::GetWindowRect(hWnd, &wndRect);
    int nNewLeft = (wndRect.left + wndRect.right - nRequiredWidth) / 2;
    int nNewTop = (wndRect.top + wndRect.bottom - nRequiredHeight) / 2;
    nNewLeft = max(workingArea.left,
                   min(workingArea.right - nRequiredWidth, nNewLeft));
    nNewTop = max(workingArea.top,
                  min(workingArea.bottom - nRequiredHeight, nNewTop));

    if (!bForceCenterWindow)
    {
        return CRect(CPoint(nNewLeft, nNewTop),
                     CSize(nRequiredWidth, nRequiredHeight));
    }
    else
    {
        return CRect(
            CPoint(
                workingArea.left + (workingArea.Width() - nRequiredWidth) / 2,
                workingArea.top + (workingArea.Height() - nRequiredHeight) / 2),
            CSize(nRequiredWidth, nRequiredHeight));
    }
}

bool CanDisplayImageWithoutResize(HWND hWnd, CJPEGImage* pImage)
{
    if (pImage == NULL)
    {
        return true;
    }
    CRect workingArea = CMultiMonitorSupport::GetWorkingRect(hWnd);
    CSize borderSize = GetTotalBorderSize();
    return pImage->OrigWidth() + borderSize.cx <= workingArea.Width() &&
           pImage->OrigHeight() + borderSize.cy <= workingArea.Height();
}

CRect CalculateMaxIncludedRectKeepAR(const CTrapezoid& trapezoid,
                                     double dAspectRatio)
{
    int w1 = trapezoid.x1e - trapezoid.x1s;
    int w2 = trapezoid.x2e - trapezoid.x2s;
    if ((trapezoid.x1s >= trapezoid.x2s && trapezoid.x1e <= trapezoid.x2e) ||
        (trapezoid.x1s <= trapezoid.x2s && trapezoid.x1e >= trapezoid.x2e))
    {
        int h = trapezoid.y2 - trapezoid.y1;
        double dTerm = (double)(w2 - w1) / h;
        bool bPyramid = w1 < w2;
        double dY = bPyramid ? (dAspectRatio * h - w1) / (dAspectRatio + dTerm)
                             : w1 / (dAspectRatio - dTerm);
        double dAlpha = dY / h;
        double dX = (trapezoid.x2s - trapezoid.x1s) * dAlpha;
        dX += trapezoid.x1s;
        dY += trapezoid.y1;
        return CRect((int)(dX + 0.5), bPyramid ? (int)(dY + 0.5) : trapezoid.y1,
                     (int)(trapezoid.x1e +
                           (trapezoid.x2e - trapezoid.x1e) * dAlpha + 0.5),
                     bPyramid ? trapezoid.y2 : (int)(dY + 0.5));
    }
    if (trapezoid.x1s < trapezoid.x2s)
    {
        if (w1 < w2)
        {
            return CalculateMaxIncludedRectKeepAR(
                CTrapezoid(trapezoid.x2s, trapezoid.x1e, trapezoid.y1,
                           trapezoid.x2s, trapezoid.x2e, trapezoid.y2),
                dAspectRatio);
        }
        else
        {
            return CalculateMaxIncludedRectKeepAR(
                CTrapezoid(trapezoid.x1s, trapezoid.x1e, trapezoid.y1,
                           trapezoid.x2s, trapezoid.x1e, trapezoid.y2),
                dAspectRatio);
        }
    }
    else
    {
        if (w1 < w2)
        {
            return CalculateMaxIncludedRectKeepAR(
                CTrapezoid(trapezoid.x1s, trapezoid.x2e, trapezoid.y1,
                           trapezoid.x2s, trapezoid.x2e, trapezoid.y2),
                dAspectRatio);
        }
        else
        {
            return CalculateMaxIncludedRectKeepAR(
                CTrapezoid(trapezoid.x1s, trapezoid.x1e, trapezoid.y1,
                           trapezoid.x1s, trapezoid.x2e, trapezoid.y2),
                dAspectRatio);
        }
    }
}

CSize GetMaxClientSize(HWND hWnd)
{
    CRect workingArea = CMultiMonitorSupport::GetWorkingRect(hWnd);
    CSize borderSize = GetTotalBorderSize();
    return CSize(workingArea.Width() - borderSize.cx,
                 workingArea.Height() - borderSize.cy);
}

ETransitionEffect ConvertTransitionEffectFromString(LPCWSTR str)
{
    if (_wcsicmp(str, L"Blend") == 0)
    {
        return TE_Blend;
    }
    else if (_wcsicmp(str, L"SlideRL") == 0)
    {
        return TE_SlideRL;
    }
    else if (_wcsicmp(str, L"SlideLR") == 0)
    {
        return TE_SlideLR;
    }
    else if (_wcsicmp(str, L"SlideTB") == 0)
    {
        return TE_SlideTB;
    }
    else if (_wcsicmp(str, L"SlideBT") == 0)
    {
        return TE_SlideBT;
    }
    else if (_wcsicmp(str, L"RollRL") == 0)
    {
        return TE_RollRL;
    }
    else if (_wcsicmp(str, L"RollLR") == 0)
    {
        return TE_RollLR;
    }
    else if (_wcsicmp(str, L"RollTB") == 0)
    {
        return TE_RollTB;
    }
    else if (_wcsicmp(str, L"RollBT") == 0)
    {
        return TE_RollBT;
    }
    else if (_wcsicmp(str, L"ScrollRL") == 0)
    {
        return TE_ScrollRL;
    }
    else if (_wcsicmp(str, L"ScrollLR") == 0)
    {
        return TE_ScrollLR;
    }
    else if (_wcsicmp(str, L"ScrollTB") == 0)
    {
        return TE_ScrollTB;
    }
    else if (_wcsicmp(str, L"ScrollBT") == 0)
    {
        return TE_ScrollBT;
    }
    return TE_None;
}

LPCWSTR ConvertTransitionEffectToString(ETransitionEffect effect)
{
    switch (effect)
    {
        case Helpers::TE_None:
            return L"None";
        case Helpers::TE_Blend:
            return L"Blend";
        case Helpers::TE_SlideRL:
            return L"SlideRL";
        case Helpers::TE_SlideLR:
            return L"SlideLR";
        case Helpers::TE_SlideTB:
            return L"SlideTB";
        case Helpers::TE_SlideBT:
            return L"SlideBT";
        case Helpers::TE_RollRL:
            return L"RollRL";
        case Helpers::TE_RollLR:
            return L"RollLR";
        case Helpers::TE_RollTB:
            return L"RollTB";
        case Helpers::TE_RollBT:
            return L"RollBT";
        case Helpers::TE_ScrollRL:
            return L"ScrollRL";
        case Helpers::TE_ScrollLR:
            return L"ScrollLR";
        case Helpers::TE_ScrollTB:
            return L"ScrollTB";
        case Helpers::TE_ScrollBT:
            return L"ScrollBT";
        default:
            return L"None";
    }
}

static bool IsInFileEndingList(LPCWSTR sFileEndings, LPCWSTR sEnding)
{
    const int BUFFER_SIZE = 256;
    WCHAR buffer[BUFFER_SIZE];
    wcsncpy_s(buffer, BUFFER_SIZE, sFileEndings, _TRUNCATE);
    LPWSTR sStart = buffer, sCurrent = buffer;
    while (*sCurrent != 0)
    {
        while (*sCurrent != 0 && *sCurrent != L';')
        {
            sCurrent++;
        }
        if (*sCurrent == L';')
        {
            *sCurrent = 0;
            sCurrent++;
        }
        if (*sStart != 0 && _wcsicmp(sStart + 1, sEnding - 1) == 0)
        {
            return true;
        }
        sStart = sCurrent;
    }
    return false;
}

EImageFormat GetImageFormat(LPCWSTR sFileName)
{
    LPCWSTR sEnding = wcsrchr(sFileName, L'.');
    if (sEnding != NULL)
    {
        sEnding += 1;
        if (_wcsicmp(sEnding, L"JPG") == 0 || _wcsicmp(sEnding, L"JPEG") == 0 ||
            _wcsicmp(sEnding, L"JFIF") == 0)
        {
            return IF_JPEG;
        }
        else if (_wcsicmp(sEnding, L"BMP") == 0)
        {
            return IF_WindowsBMP;
        }
        else if (_wcsicmp(sEnding, L"PNG") == 0)
        {
            return IF_PNG;
        }
        else if (_wcsicmp(sEnding, L"TIF") == 0 ||
                 _wcsicmp(sEnding, L"TIFF") == 0)
        {
            return IF_TIFF;
        }
        else if (_wcsicmp(sEnding, L"WEBP") == 0)
        {
            return IF_WEBP;
        }
        else if (_wcsicmp(sEnding, L"JXL") == 0)
        {
            return IF_JXL;
        }
        else if (_wcsicmp(sEnding, L"AVIF") == 0)
        {
            return IF_AVIF;
        }
        else if (_wcsicmp(sEnding, L"HEIF") == 0 ||
                 _wcsicmp(sEnding, L"HEIC") == 0 ||
                 _wcsicmp(sEnding, L"HIF") == 0)
        {
            return IF_HEIF;
        }
        else if (_wcsicmp(sEnding, L"TGA") == 0)
        {
            return IF_TGA;
        }
        else if (_wcsicmp(sEnding, L"QOI") == 0)
        {
            return IF_QOI;
        }
        else if (_wcsicmp(sEnding, L"PSD") == 0 ||
                 _wcsicmp(sEnding, L"PSB") == 0)
        {
            return IF_PSD;
        }
        else if (_wcsicmp(sEnding, L"DDS") == 0)
        {
            return IF_DDS;
        }
        else if (_wcsicmp(sEnding, L"ICO") == 0 ||
                 _wcsicmp(sEnding, L"CUR") == 0)
        {
            return IF_ICO;
        }
        else if (_wcsicmp(sEnding, L"SVG") == 0 ||
                 _wcsicmp(sEnding, L"SVGZ") == 0)
        {
            return IF_SVG;
        }
        else if (_wcsicmp(sEnding, L"JP2") == 0 ||
                 _wcsicmp(sEnding, L"J2K") == 0 ||
                 _wcsicmp(sEnding, L"J2C") == 0 ||
                 _wcsicmp(sEnding, L"JPC") == 0 ||
                 _wcsicmp(sEnding, L"JPF") == 0 ||
                 _wcsicmp(sEnding, L"JPX") == 0)
        {
            return IF_JP2;
        }
        else if (IsInFileEndingList(
                     CSettingsProvider::This().FilesProcessedByWIC(), sEnding))
        {
            return IF_WIC;
        }
        else if (IsInFileEndingList(CSettingsProvider::This().FileEndingsRAW(),
                                    sEnding))
        {
            return IF_CameraRAW;
        }
    }
    return IF_Unknown;
}

// Returns the short form of the path (including the file name)
CString GetShortFilePath(LPCWSTR sPath)
{
    WCHAR shortPath[MAX_PATH];
    DWORD nLen = ::GetShortPathName(sPath, shortPath, _countof(shortPath));
    if (nLen > 0 && nLen < _countof(shortPath))
    {
        return CString(shortPath);
    }
    else if (nLen >= _countof(shortPath))
    {
        CString sShortPath;
        LPWSTR pBuf = sShortPath.GetBuffer(nLen);
        DWORD nCopied = ::GetShortPathName(sPath, pBuf, nLen);
        if (nCopied > 0 && nCopied < nLen)
        {
            sShortPath.ReleaseBuffer();
            return sShortPath;
        }
        sShortPath.ReleaseBuffer(0);
    }
    return CString(sPath);
}

// Returns the short form of the path but the file name remains untouched
CString ReplacePathByShortForm(LPCWSTR sPath)
{
    LPCWSTR sLast = wcsrchr(sPath, L'\\');
    if (sLast != NULL)
    {
        CString sShortPath =
            GetShortFilePath(CString(sPath).Left((int)(sLast - sPath)));
        return sShortPath + sLast;
    }
    return CString(sPath);
}

// strstr() ignoring case
LPWSTR stristr(LPCWSTR szStringToBeSearched, LPCWSTR szSubstringToSearchFor)
{
    LPCWSTR pPos = NULL;
    LPCWSTR szCopy1 = NULL;
    LPCWSTR szCopy2 = NULL;

    // verify parameters
    if (szStringToBeSearched == NULL || szSubstringToSearchFor == NULL)
    {
        return (LPWSTR)szStringToBeSearched;
    }

    // empty substring - return input (consistent with strstr)
    if (wcslen(szSubstringToSearchFor) == 0)
    {
        return (LPWSTR)szStringToBeSearched;
    }

    LPWSTR szDup1 = _wcsdup(szStringToBeSearched);
    LPWSTR szDup2 = _wcsdup(szSubstringToSearchFor);
    if (szDup1 == NULL || szDup2 == NULL)
    {
        free(szDup1);
        free(szDup2);
        return NULL;
    }
    szCopy1 = _wcslwr(szDup1);
    szCopy2 = _wcslwr(szDup2);

    pPos = wcsstr(szCopy1, szCopy2);

    if (pPos != NULL)
    {
        // map to the original string
        pPos = szStringToBeSearched + (pPos - szCopy1);
    }

    free((void*)szCopy1);
    free((void*)szCopy2);

    return (LPWSTR)pPos;
}  // stristr(...)

__int64 GetFileSize(LPCWSTR sPath)
{
    HANDLE hFile = ::CreateFile(sPath, GENERIC_READ, FILE_SHARE_READ, NULL,
                                OPEN_EXISTING, 0, NULL);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        return 0;
    }
    __int64 fileSize = 0;
    ::GetFileSizeEx(hFile, (PLARGE_INTEGER)&fileSize);
    ::CloseHandle(hFile);
    return fileSize;
}

__int64 GetFileSize(HANDLE hFile)
{
    __int64 fileSize = 0;
    ::GetFileSizeEx(hFile, (PLARGE_INTEGER)&fileSize);
    return fileSize;
}

// Gets the frame index of the next frame, depending on the index of the last
// image (relevant if the image is a multiframe image)
int GetFrameIndex(CJPEGImage* pImage,
                  bool bNext,
                  bool bPlayAnimation,
                  bool& switchImage)
{
    bool isMultiFrame = pImage != NULL && pImage->NumberOfFrames() > 1;
    bool isAnimation = pImage != NULL && pImage->IsAnimation();
    int nFrameIndex = 0;
    switchImage = true;
    if (isMultiFrame)
    {
        switchImage = false;
        nFrameIndex = pImage->FrameIndex() + (bNext ? 1 : -1);
        if (isAnimation)
        {
            if (bPlayAnimation)
            {
                if (nFrameIndex < 0)
                {
                    nFrameIndex = pImage->NumberOfFrames() - 1;
                }
                else if (nFrameIndex > pImage->NumberOfFrames() - 1)
                {
                    nFrameIndex = 0;
                }
            }
            else
            {
                switchImage = true;
                nFrameIndex = 0;
            }
        }
        else
        {
            if (nFrameIndex < 0 || nFrameIndex >= pImage->NumberOfFrames())
            {
                nFrameIndex = 0;
                switchImage = true;
            }
        }
    }
    if (bPlayAnimation && pImage == NULL)
    {
        switchImage =
            false;  // never switch image when error during animation playing
    }

    return nFrameIndex;
}

// Gets an index string of the form [a/b] for multiframe images, empty string
// for single frame images
CString GetMultiframeIndex(CJPEGImage* pImage)
{
    bool isMultiFrame = pImage != NULL && pImage->NumberOfFrames() > 1;
    if (isMultiFrame && !pImage->IsAnimation())
    {
        CString s;
        s.Format(L" [%d/%d]", pImage->FrameIndex() + 1,
                 pImage->NumberOfFrames());
        return s;
    }
    return CString(L"");
}

CString GetFileInfoString(LPCWSTR sFormat,
                          CJPEGImage* pImage,
                          CFileList* pFilelist,
                          double dZoom)
{
    if (pImage == NULL)
    {
        return CString(L"");
    }
    bool isClipboardImage = pImage->IsClipboardImage();
    if (wcscmp(sFormat, L"<i>  <p>") == 0)
    {
        if (isClipboardImage)
        {
            return CString(CNLS::GetString(L"Clipboard Image"));
        }
        LPCWSTR sCurrent = (pFilelist != NULL) ? pFilelist->Current() : NULL;
        CString sFileInfo;
        sFileInfo.Format(
            L"[%d/%d]  %s",
            (pFilelist != NULL) ? pFilelist->CurrentIndex() + 1 : 0,
            (pFilelist != NULL) ? pFilelist->Size() : 0,
            (LPCWSTR)(CString(sCurrent != NULL ? sCurrent : L"") +
                      GetMultiframeIndex(pImage)));
        return sFileInfo;
    }

    CString sFileInfo(sFormat);
    sFileInfo.Replace(L"\\t", L"        ");
    if (wcsstr(sFormat, L"<f>") != NULL)
    {
        LPCWSTR sTitle =
            (pFilelist != NULL) ? pFilelist->CurrentFileTitle() : NULL;
        CString sFileName = isClipboardImage
                                ? CString(CNLS::GetString(L"Clipboard Image"))
                                : (CString(sTitle != NULL ? sTitle : L"") +
                                   GetMultiframeIndex(pImage));
        sFileInfo.Replace(L"<f>", sFileName);
    }
    if (wcsstr(sFormat, L"<p>") != NULL)
    {
        LPCWSTR sCurrent = (pFilelist != NULL) ? pFilelist->Current() : NULL;
        CString sFilePath = isClipboardImage
                                ? CString(CNLS::GetString(L"Clipboard Image"))
                                : (CString(sCurrent != NULL ? sCurrent : L"") +
                                   GetMultiframeIndex(pImage));
        sFileInfo.Replace(L"<p>", sFilePath);
    }
    if (wcsstr(sFormat, L"<i>") != NULL)
    {
        CString sIndex;
        if (!isClipboardImage && pFilelist != NULL)
        {
            sIndex.Format(L"[%d/%d]", pFilelist->CurrentIndex() + 1,
                          pFilelist->Size());
        }
        sFileInfo.Replace(L"<i>", sIndex);
    }
    if (wcsstr(sFormat, L"<z>") != NULL)
    {
        WCHAR buff[32];
        double dPercent = min((double)INT_MAX, max(0.0, dZoom * 100.0 + 0.5));
        swprintf_s(buff, 32, L"%d %%", (int)dPercent);
        sFileInfo.Replace(L"<z>", buff);
    }
    if (wcsstr(sFormat, L"<s>") != NULL)
    {
        WCHAR buff[48];
        swprintf_s(buff, 48, L"%d x %d", pImage->OrigWidth(),
                   pImage->OrigHeight());
        sFileInfo.Replace(L"<s>", buff);
    }
    if (wcsstr(sFormat, L"<l>") != NULL)
    {
        LPCWSTR sCurrent = (pFilelist != NULL) ? pFilelist->Current() : NULL;
        __int64 fileSize =
            (isClipboardImage || sCurrent == NULL) ? 0 : GetFileSize(sCurrent);
        CString sFileSize;
        if (fileSize >= 1024 * 1024)
        {
            sFileSize.Format(L"%d MB", (int)(fileSize >> 20));
        }
        else if (fileSize >= 1024)
        {
            sFileSize.Format(L"%d KB", (int)(fileSize >> 10));
        }
        else if (fileSize > 0)
        {
            sFileSize.Format(L"%d b", (int)fileSize);
        }
        sFileInfo.Replace(L"<l>", sFileSize);
    }
    sFileInfo.TrimLeft();
    sFileInfo.TrimRight();
    return sFileInfo;
}

int GetWindowsVersion()
{
#pragma warning(push)
#pragma warning(disable : 4996)
    OSVERSIONINFO osvi;
    ZeroMemory(&osvi, sizeof(OSVERSIONINFO));
    osvi.dwOSVersionInfoSize = sizeof(OSVERSIONINFO);
    GetVersionEx(&osvi);
#pragma warning(pop)
    return osvi.dwMajorVersion * 100 + osvi.dwMinorVersion;
}

}  // namespace Helpers