#include "stdafx.h"
#include "NLS.h"
#include "SettingsProvider.h"

std::unordered_map<LPCWSTR, LPCWSTR, CHashCompareLPCWSTR, CEqualLPCWSTR>
    CNLS::sm_texts;
bool CNLS::sm_bTableRead = false;

CString CNLS::GetLocalizedFileName(LPCWSTR sPath,
                                   LPCWSTR sPrefixName,
                                   LPCWSTR sExtension,
                                   LPCWSTR sLanguageCode)
{
    CString sNLSFile;
    WCHAR buff[16] = {}, buff2[16] = {};
    if (wcscmp(sLanguageCode, L"auto") == 0)
    {
        LCID threadLocale = ::GetThreadLocale();
        if (::GetLocaleInfo(threadLocale, LOCALE_SISO639LANGNAME, buff,
                            _countof(buff)) > 0)
        {
            sLanguageCode = buff;
            if (::GetLocaleInfo(threadLocale, LOCALE_SISO3166CTRYNAME, buff2,
                                _countof(buff2)) > 0)
            {
                sNLSFile = CString(sPath) + sPrefixName + L"_" + sLanguageCode +
                           L"-" + buff2 + L"." + sExtension;
                if (::GetFileAttributes(sNLSFile) == INVALID_FILE_ATTRIBUTES)
                {
                    sNLSFile.Empty();
                }
            }
        }
    }
    if (sNLSFile.IsEmpty())
    {
        sNLSFile = CString(sPath) + sPrefixName + L"_" + sLanguageCode + L"." +
                   sExtension;
    }
    return sNLSFile;
}

CString CNLS::GetStringTableFileName(LPCWSTR sLanguageCode)
{
    return GetLocalizedFileName(CSettingsProvider::This().GetEXEPath(),
                                L"strings", L"txt", sLanguageCode);
}

// ignores newlines, ignores invalid lines
void CNLS::ReadStringTable(LPCWSTR sFileName)
{
    FILE* fptr = _wfopen(sFileName, L"r, ccs=UTF-8");
    if (fptr == NULL)
    {
        return;
    }

    const size_t FILE_BUFF_SIZE = 32000;
    WCHAR* pLineBuff = new WCHAR[FILE_BUFF_SIZE + 1];
    size_t bytesRead =
        fread(pLineBuff, 1, FILE_BUFF_SIZE * sizeof(WCHAR), fptr);
    size_t charsRead = bytesRead / sizeof(WCHAR);
    pLineBuff[charsRead] = 0;

    WCHAR* pRunning = pLineBuff;
    while (*pRunning != 0)
    {
        if (pRunning[0] == L'/' && pRunning[1] == L'/')
        {
            // comment line, ignore
            while (*pRunning != 0 && *pRunning != L'\n' && *pRunning != L'\r')
            {
                pRunning++;
            }
        }
        else
        {
            WCHAR* pStartLine = pRunning;
            while (*pRunning != L'\t' && *pRunning != L'\n' && *pRunning != 0)
            {
                pRunning++;
            }
            if (*pRunning == L'\t')
            {
                *pRunning = 0;
                pRunning++;
                WCHAR* pStartTranslated = pRunning;
                while (*pRunning != L'\r' && *pRunning != L'\n' &&
                       *pRunning != 0)
                {
                    pRunning++;
                }
                bool bIncrement = (*pRunning != 0);
                *pRunning = 0;
                if (*pStartTranslated != 0)
                {
                    // copy strings to permanent buffer
                    int nTargetBuffSize = (int)(pRunning - pStartLine + 1);
                    WCHAR* pTargetBuff = new WCHAR[nTargetBuffSize];
                    memcpy(pTargetBuff, pStartLine,
                           nTargetBuffSize * sizeof(WCHAR));
                    WCHAR* pTranslated =
                        pTargetBuff + (pStartTranslated - pStartLine);
                    sm_texts[pTargetBuff] = pTranslated;
                }
                if (bIncrement)
                {
                    pRunning++;
                }
            }
        }
        // go past newline, ingores empty lines
        while (*pRunning != 0 && (*pRunning == L'\n' || *pRunning == L'\r'))
        {
            pRunning++;
        }
    }
    fclose(fptr);

    delete[] pLineBuff;

    sm_bTableRead = true;
}

LPCWSTR CNLS::GetString(LPCWSTR sString)
{
    if (!sm_bTableRead)
    {
        return sString;  // no translation available, use English
    }
    auto iter = sm_texts.find(sString);
    if (iter == sm_texts.end())
    {
        return sString;  // not found
    }
    else
    {
        return iter->second;
    }
}