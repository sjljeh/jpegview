#pragma once

#include "HashCompareLPCWSTR.h"
#include <unordered_map>

// Supports translation of texts from English to a target language using text
// files with (key, value) pairs and English text as key and translated text as
// value.
class CNLS
{
public:
    // Gets a localized name of a file located in the EXE folder with given
    // prefix and extension, e.g. GetLocalizedFileName("", "readme", "html",
    // "ru") returns "readme_ru.html"
    static CString GetLocalizedFileName(LPCWSTR sPath,
                                        LPCWSTR sPrefixName,
                                        LPCWSTR sExtension,
                                        LPCWSTR sLanguageCode);

    // Gets the file name of the string table to use for the given ISO 639
    // language code
    static CString GetStringTableFileName(LPCWSTR sLanguageCode);

    // Reads the string table mapping strings from English to target language
    static void ReadStringTable(LPCWSTR sFileName);

    // Translates a string, key is the English string, output the translated
    // string
    static LPCWSTR GetString(LPCWSTR sString);

private:
    CNLS(void);
    ~CNLS(void);

    static std::
        unordered_map<LPCWSTR, LPCWSTR, CHashCompareLPCWSTR, CEqualLPCWSTR>
            sm_texts;
    static bool sm_bTableRead;
};
