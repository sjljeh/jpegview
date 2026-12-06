#include "stdafx.h"
#include "KeyMap.h"
#include "NLS.h"
#include "resource.h"
#include "Helpers.h"
#include "SettingsProvider.h"

#define M_SHIFT 0x10000
#define M_ALT 0x20000
#define M_CTRL 0x40000

// KeyMap filename constants
static const WCHAR* KEYMAP_USER_FILE_NAME = L"KeyMap.txt";
static const WCHAR* KEYMAP_DEFAULT_FILE_NAME = L"KeyMap.txt.default";
static const WCHAR* KEYMAP_SYMBOLS_FILE_NAME = L"symbols.km";

struct SKey
{
    LPCWSTR Name;
    int KeyCode;
};

#define NUM_KEYS 30

static SKey KeyTable[NUM_KEYS] = {{L"Alt", M_ALT},
                                  {L"Ctrl", M_CTRL},
                                  {L"Shift", M_SHIFT},
                                  {L"Esc", VK_ESCAPE},
                                  {L"Return", VK_RETURN},
                                  {L"Space", VK_SPACE},
                                  {L"End", VK_END},
                                  {L"Home", VK_HOME},
                                  {L"Back", VK_BACK},
                                  {L"Tab", VK_TAB},
                                  {L"PgDn", VK_PAGE_DOWN},
                                  {L"PgUp", VK_PAGE_UP},
                                  {L"Left", VK_LEFT},
                                  {L"Right", VK_RIGHT},
                                  {L"Up", VK_UP},
                                  {L"Down", VK_DOWN},
                                  {L"Insert", VK_INSERT},
                                  {L"Del", VK_DELETE},
                                  {L"Plus", VK_PLUS},
                                  {L"Minus", VK_MINUS},
                                  {L"Mul", VK_MULTIPLY},
                                  {L"Div", VK_DIVIDE},
                                  {L"Comma", VK_OEM_COMMA},
                                  {L"Period", VK_OEM_PERIOD},
                                  {L"MouseL", VK_LBUTTON},
                                  {L"MouseR", VK_RBUTTON},
                                  {L"MouseM", VK_MBUTTON},
                                  {L"MouseX1", VK_XBUTTON1},
                                  {L"MouseX2", VK_XBUTTON2},
                                  {L"MouseDblClk", VK_LBUTTONDBLCLK}};

static LPWSTR _SkipWhiteSpace(LPWSTR sText)
{
    while (_istspace(*sText) && *sText != 0)
    {
        sText++;
    }
    return sText;
}

static bool _IsComment(LPWSTR sText)
{
    return sText[0] != 0 && (sText[0] == L'/' && sText[1] == L'/');
}

static LPWSTR _Parse(LPWSTR sText)
{
    while (!_istspace(*sText) && *sText != 0)
    {
        sText++;
    }
    if (*sText == 0)
    {
        return NULL;
    }
    *sText++ = 0;
    sText = _SkipWhiteSpace(sText);
    if (*sText == 0)
    {
        return NULL;
    }
    LPWSTR sRight = sText;
    while (!_istspace(*sText) && *sText != 0)
    {
        sText++;
    }
    *sText = 0;
    return sRight;
}

static int _GetKeyCode(LPWSTR sKey)
{
    for (int i = 0; i < NUM_KEYS; i++)
    {
        if (_wcsicmp(sKey, KeyTable[i].Name) == 0)
        {
            return KeyTable[i].KeyCode;
        }
    }

    int nFNumber;
    if (swscanf(sKey, L"F%d", &nFNumber) == 1 && nFNumber >= 1 &&
        nFNumber <= 24)
    {
        return VK_F1 + nFNumber - 1;
    }

    if (wcslen(sKey) == 1)
    {
        int nChar = _totupper(sKey[0]);
        if ((nChar >= L'0' && nChar <= L'9') ||
            (nChar >= L'A' && nChar <= L'Z'))
        {
            return nChar;
        }
    }

    return 0;
}

static int _ParseKeys(LPWSTR sKeys)
{
    int nKeyCode = 0;
    bool bContinue = true;
    while (bContinue)
    {
        LPWSTR sStart = sKeys;
        while (*sKeys != L'+' && *sKeys != 0)
        {
            sKeys++;
        }
        if (*sKeys == 0)
        {
            bContinue = false;
        }
        *sKeys = 0;
        nKeyCode += _GetKeyCode(sStart);
        sKeys++;
    }
    return nKeyCode;
}

static int _FindCommandId(
    const std::unordered_map<LPCWSTR, int, CHashCompareLPCWSTR, CEqualLPCWSTR>&
        symbolMap,
    LPCWSTR sSymbolName)
{
    auto iter = symbolMap.find(sSymbolName);
    if (iter == symbolMap.end())
    {
        return -1;
    }
    else
    {
        return iter->second;
    }
}

static CString _GetKeyShortcutName(int nShortcut)
{
    CString sKeyDesc;
    if ((nShortcut & M_ALT) != 0)
    {
        sKeyDesc += L"Alt+";
    }
    if ((nShortcut & M_CTRL) != 0)
    {
        sKeyDesc += L"Ctrl+";
    }
    if ((nShortcut & M_SHIFT) != 0)
    {
        sKeyDesc += L"Shift+";
    }
    int nRealShortcut = nShortcut & 0xFF;
    for (int i = 0; i < NUM_KEYS; i++)
    {
        if (KeyTable[i].KeyCode == nRealShortcut)
        {
            if (wcscmp(KeyTable[i].Name, L"Plus") == 0)
            {
                sKeyDesc += L"+";
            }
            else if (wcscmp(KeyTable[i].Name, L"Minus") == 0)
            {
                sKeyDesc += L"-";
            }
            else
            {
                sKeyDesc += KeyTable[i].Name;
            }
        }
    }
    if (nRealShortcut >= VK_F1 && nRealShortcut <= VK_F24)
    {
        WCHAR buff[8];
        _snwprintf(buff, 8, L"F%d", nRealShortcut - VK_F1 + 1);
        sKeyDesc += buff;
    }
    if ((nRealShortcut >= L'0' && nRealShortcut <= L'9') ||
        (nRealShortcut >= L'A' && nRealShortcut <= L'Z'))
    {
        sKeyDesc += CString((WCHAR)nRealShortcut);
    }
    return sKeyDesc;
}

// Similar to SettingsProvider, attemps to load the keymap from various
// locations before settling for the default
//
// First tries to see if /keymap parameter was passed on command line
// Then tries %AppData%\JPEGView\KeyMap.txt
// Then tries (JPEGView root)\KeyMap.txt
// if none of those, then (JPEGView root)\KeyMap.txt.default
CKeyMap::CKeyMap()
{
    FILE* fkm_ptr;
    CString exe_path = CString(CSettingsProvider::This().GetEXEPath());

    // TODO: ParseCommandLineForKeyMapFile or something... where you can specify
    // a custom full file path name for a keymap you'd like to use instead of
    // the default search order

    // check if the use directory keymap.txt exists
    fkm_ptr = _wfopen(
        CString(Helpers::JPEGViewAppDataPath()) + KEYMAP_USER_FILE_NAME, L"r");
    if (fkm_ptr == NULL)
    {
        // the appdata one doesn't exist, try the local directory
        fkm_ptr = _wfopen(exe_path + KEYMAP_USER_FILE_NAME, L"r");
        if (fkm_ptr == NULL)
        {
            // the user one doesn't exist either, load the default file (if that
            // doesn't exist either someone messed up)
            fkm_ptr = _wfopen(exe_path + KEYMAP_DEFAULT_FILE_NAME, L"r");
        }
    }

    // no keymap file found from above
    if (fkm_ptr == NULL)
    {
        // default handling
        AddDefaultEscapeHandling();
        AddDefaultAnimationBindings();
        return;
    }

    // no symbols file
    FILE* fsym_ptr = _wfopen(exe_path + KEYMAP_SYMBOLS_FILE_NAME, L"r");
    if (fsym_ptr == NULL)
    {
        fclose(fkm_ptr);
        AddDefaultEscapeHandling();
        AddDefaultAnimationBindings();
        return;
    }

    const int BUFF_LEN = 256;
    WCHAR lineBuff[BUFF_LEN];

    const int SYMBOL_TABLE_LEN = 4096;
    WCHAR symbolTable[SYMBOL_TABLE_LEN];
    WCHAR* pSymbolTableEnd = &(symbolTable[SYMBOL_TABLE_LEN - 1]);
    WCHAR* pSymbolTable = &(symbolTable[0]);

    std::unordered_map<LPCWSTR, int, CHashCompareLPCWSTR, CEqualLPCWSTR>
        m_symbolMap;

    // read the symbols file first to get all valid symbols
    while (_fgetts(lineBuff, BUFF_LEN, fsym_ptr) != NULL)
    {
        LPWSTR sLine = _SkipWhiteSpace(lineBuff);
        if (*sLine == 0)
        {
            continue;
        }
        if (_IsComment(sLine))
        {
            continue;
        }

        if (wcsncmp(sLine, L"#define", 7) == 0)
        {
            LPWSTR sSymbol = sLine + 7;
            sSymbol = _SkipWhiteSpace(sSymbol);
            LPWSTR sValue = _Parse(sSymbol);
            if (sValue == NULL)
            {
                continue;
            }
            int nValue = _wtoi(sValue);
            if (nValue == 0)
            {
                continue;
            }
            int nSymbolLen = (int)wcslen(sSymbol);
            if (pSymbolTable + nSymbolLen + 1 <= pSymbolTableEnd)
            {
                wcscpy(pSymbolTable, sSymbol);
                m_symbolMap[pSymbolTable] = nValue;
                pSymbolTable += nSymbolLen + 1;
            }  // else the symbol table is full
        }  // the symbols file is standalone, all other definitions are ignored
    }

    fclose(fsym_ptr);

    // read just the keymap file
    while (_fgetts(lineBuff, BUFF_LEN, fkm_ptr) != NULL)
    {
        LPWSTR sLine = _SkipWhiteSpace(lineBuff);
        if (*sLine == 0)
        {
            continue;
        }
        if (_IsComment(sLine))
        {
            continue;
        }
        if (wcsncmp(sLine, L"#define", 7) == 0)
        {
            continue;  // the symbols in the KeyMap are ignored (in case you
                       // have an old keymap file which defined the symbols and
                       // keybindings together)
        }

        LPWSTR sCommandId = _Parse(sLine);
        if (sCommandId == NULL || *sCommandId == 0)
        {
            continue;
        }
        int nCommandId = _FindCommandId(m_symbolMap, sCommandId);
        if (nCommandId < 0)
        {
            continue;
        }
        int nKeyCode = _ParseKeys(sLine);
        if (nKeyCode == 0)
        {
            continue;
        }
        m_keyMap[nKeyCode] = nCommandId;
    }

    AddDefaultEscapeHandling();
    AddDefaultAnimationBindings();

    fclose(fkm_ptr);
}

int CKeyMap::GetVirtualKeyCode(LPCWSTR keyName)
{
    CString sBuffer(keyName);
    sBuffer.TrimLeft();
    sBuffer.TrimRight();
    if (sBuffer.IsEmpty())
    {
        return -1;
    }
    LPWSTR buffer = sBuffer.GetBuffer(sBuffer.GetLength());
    int key = _ParseKeys(buffer);
    return (key == 0) ? -1 : key;
}

int CKeyMap::GetCombinedKeyCode(int keyCode, bool alt, bool control, bool shift)
{
    int nKeyCode = keyCode;
    if (alt)
    {
        nKeyCode += M_ALT;
    }
    if (control)
    {
        nKeyCode += M_CTRL;
    }
    if (shift)
    {
        nKeyCode += M_SHIFT;
    }
    return nKeyCode;
}

CString CKeyMap::GetShortcutKey(int combinedKeyCode)
{
    if (combinedKeyCode == -1)
    {
        return CString(L"");
    }
    return _GetKeyShortcutName(combinedKeyCode);
}

void CKeyMap::AddDefaultEscapeHandling()
{
    if (m_keyMap.find(VK_ESCAPE) == m_keyMap.end())
    {
        // ESC key not in keymap - map to default command for ESC
        m_keyMap[VK_ESCAPE] = IDM_DEFAULT_ESC;
    }
}

void CKeyMap::AddDefaultAnimationBindings()
{
    struct SDefaultBinding
    {
        int KeyCode;
        int CommandId;
    };
    static const SDefaultBinding kDefaults[] = {
        {'P', IDM_ANIM_PLAY_PAUSE},
        {VK_OEM_COMMA, IDM_ANIM_PREV_FRAME},
        {VK_OEM_PERIOD, IDM_ANIM_NEXT_FRAME},
        {M_SHIFT + VK_OEM_COMMA, IDM_ANIM_SPEED_DEC},
        {M_SHIFT + VK_OEM_PERIOD, IDM_ANIM_SPEED_INC},
        {VK_BACK, IDM_ANIM_SPEED_RESET},
        {M_CTRL + 'K', IDM_COMPARE_SET_REFERENCE},
        {M_CTRL + M_SHIFT + 'K', IDM_COMPARE_WITH_FILE},
        {'K', IDM_COMPARE_TOGGLE_MODE},
        {M_CTRL + 'E', IDM_EXPORT_WIZARD}};

    for (size_t i = 0; i < _countof(kDefaults); i++)
    {
        if (m_keyMap.find(kDefaults[i].KeyCode) != m_keyMap.end())
        {
            continue;
        }
        bool bCommandAlreadyBound = false;
        for (std::unordered_map<int, int>::const_iterator iter =
                 m_keyMap.begin();
             iter != m_keyMap.end(); ++iter)
        {
            if (iter->second == kDefaults[i].CommandId)
            {
                bCommandAlreadyBound = true;
                break;
            }
        }
        if (!bCommandAlreadyBound)
        {
            m_keyMap[kDefaults[i].KeyCode] = kDefaults[i].CommandId;
        }
    }
}

int CKeyMap::GetCommandIdForKey(int nVirtualKeyCode,
                                bool bAlt,
                                bool bCtrl,
                                bool bShift)
{
    int nKeyCode = GetCombinedKeyCode(nVirtualKeyCode, bAlt, bCtrl, bShift);
    auto iter = m_keyMap.find(nKeyCode);
    if (iter == m_keyMap.end())
    {
        return -1;
    }
    else
    {
        return iter->second;
    }
}

CString CKeyMap::GetKeyStringForCommand(int nCommandId)
{
    auto iter = m_keyMap.begin();
    std::list<CString> keys;
    while (iter != m_keyMap.end())
    {
        if (nCommandId == iter->second)
        {
            CString sShortCutName = _GetKeyShortcutName(iter->first);
            if (!sShortCutName.IsEmpty())
            {
                if (sShortCutName[0] == L'P')
                {
                    keys.push_front(sShortCutName);
                }
                else
                {
                    keys.push_back(sShortCutName);
                }
            }
        }
        iter++;
    }

    CString sKeyDesc;
    for (std::list<CString>::iterator keyIter = keys.begin();
         keyIter != keys.end(); keyIter++)
    {
        if (!sKeyDesc.IsEmpty())
        {
            sKeyDesc += L"/";
        }
        sKeyDesc += *keyIter;
    }

    return sKeyDesc;
}