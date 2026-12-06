#include "stdafx.h"
#include "UserCommand.h"
#include "NLS.h"
#include "Helpers.h"
#include "SettingsProvider.h"
#include "KeyMap.h"
#include <shlobj.h>
#include <shellapi.h>

//////////////////////////////////////////////////////////////////////////////////////
// Helpers
//////////////////////////////////////////////////////////////////////////////////////

// Extracts from a string the part that is between two apostrophes e.g. "text"
// from "command:'text'"
static CString ParseString(const CString& sSource, int nStartIdx)
{
    int nStart = sSource.Find(L'\'', nStartIdx);
    if (nStart < 0)
    {
        return CString();
    }
    int nEnd = sSource.Find(L'\'', nStart + 1);
    if (nEnd < 0)
    {
        return CString();
    }
    return sSource.Mid(nStart + 1, nEnd - nStart - 1);
}

// Parses the key code from the command line (keycode: code). Returns virtual
// key code with modifier keys.
static int ParseKeyCode(const CString& sCmdLineLower, LPCWSTR lpCmdLine)
{
    int nIdxKeyCode = sCmdLineLower.Find(L"keycode:");
    if (nIdxKeyCode < 0)
    {
        return -1;
    }
    WCHAR key[32];
    if (swscanf(&(lpCmdLine[nIdxKeyCode + 8]), L"%31s", &key) != 1)
    {
        return -1;
    }
    int nKeyCode = CKeyMap::GetVirtualKeyCode(key);
    if (nKeyCode == -1)
    {
        if (swscanf(&(lpCmdLine[nIdxKeyCode + 8]), L"%d", &nKeyCode) != 1)
        {
            return -1;
        }
        if (nKeyCode < 0 || nKeyCode > 255)
        {
            return -1;
        }
    }
    return nKeyCode;
}

// Replaces file name and adds quotes if needed (if there is no \ before or
// after)
static void SmartNameReplace(CString& strSource,
                             LPCWSTR sOldText,
                             LPCWSTR sNewText)
{
    int nIndex = strSource.Find(sOldText);
    if (nIndex >= 0)
    {
        int nOldTextLen = (int)wcslen(sOldText);
        bool bBackSlashBefore =
            (nIndex > 0 && strSource.GetAt(nIndex - 1) == L'\\');
        bool bBackSlashAfter = (nIndex + nOldTextLen < strSource.GetLength()) &&
                               (strSource.GetAt(nIndex + nOldTextLen) == L'\\');
        if (!bBackSlashBefore && !bBackSlashAfter)
        {
            strSource.Replace(sOldText, CString(L"\"") + sNewText + L"\"");
        }
        else
        {
            strSource.Replace(sOldText, sNewText);
        }
    }
}

// replaces the defined placeholder strings in the input string
static CString ReplacePlaceholders(const CString& sMsg,
                                   LPCWSTR sFileName,
                                   const CRect& selectionRect,
                                   bool bUseShortFileName,
                                   bool bExpandEnvironmentVariables)
{
    CString sNewMsg = sMsg;
    CString sShortFileName;

    if (bUseShortFileName)
    {
        DWORD nShortLen = ::GetShortPathName(sFileName, NULL, 0);
        if (nShortLen > 0)
        {
            LPWSTR pShortBuf = sShortFileName.GetBuffer(nShortLen);
            DWORD nCopied = ::GetShortPathName(sFileName, pShortBuf, nShortLen);
            if (nCopied > 0 && nCopied < nShortLen)
            {
                sShortFileName.ReleaseBuffer();
                sFileName = sShortFileName;
            }
            else
            {
                sShortFileName.ReleaseBuffer(0);
            }
        }
    }

    if (!selectionRect.IsRectNull())
    {
        CString s;
        s.Format(L"%d", selectionRect.Width());
        sNewMsg.Replace(L"%w%", s);
        s.Format(L"%d", selectionRect.Height());
        sNewMsg.Replace(L"%h%", s);
        s.Format(L"%d", selectionRect.left);
        sNewMsg.Replace(L"%x%", s);
        s.Format(L"%d", selectionRect.top);
        sNewMsg.Replace(L"%y%", s);
    }

    sNewMsg.Replace(L"%filename%", CString(L"\"") + sFileName + L"\"");
    LPCWSTR sFileTitle = wcsrchr(sFileName, L'\\');
    if (sFileTitle == NULL)
    {
        sFileTitle = sFileName;
    }
    else
    {
        sFileTitle++;
    }
    SmartNameReplace(sNewMsg, L"%filetitle%", sFileTitle);
    if (sMsg.Find(L"%directory%") >= 0)
    {
        CString sDirectory = sFileName;
        sDirectory = sDirectory.Mid(0, (int)(sFileTitle - sFileName - 1));
        if (sDirectory.IsEmpty())
        {
            sDirectory = L".";  // current dir
        }
        SmartNameReplace(sNewMsg, L"%directory%", sDirectory);
    }
    if (sMsg.Find(L"%mydocuments%") >= 0)
    {
        WCHAR buff[MAX_PATH] = {};
        if (SUCCEEDED(::SHGetFolderPath(NULL, CSIDL_PERSONAL, NULL,
                                        SHGFP_TYPE_CURRENT, buff)))
        {
            SmartNameReplace(sNewMsg, L"%mydocuments%", buff);
        }
    }
    if (sMsg.Find(L"%mypictures%") >= 0)
    {
        WCHAR buff[MAX_PATH] = {};
        if (SUCCEEDED(::SHGetFolderPath(NULL, CSIDL_MYPICTURES, NULL,
                                        SHGFP_TYPE_CURRENT, buff)))
        {
            SmartNameReplace(sNewMsg, L"%mypictures%", buff);
        }
    }

    sNewMsg.Replace(L"%exepath%", CSettingsProvider::This().GetEXEPath());

    if (sNewMsg.Find(L"%exedrive%") >= 0)
    {
        LPCWSTR exePath = CSettingsProvider::This().GetEXEPath();
        LPCWSTR driveLetter = wcschr(exePath, L':');
        if (driveLetter != NULL && driveLetter > exePath)
        {
            WCHAR letter[3];
            letter[0] = driveLetter[-1];
            letter[1] = *driveLetter;
            letter[2] = 0;
            sNewMsg.Replace(L"%exedrive%", letter);
        }
    }

    if (bExpandEnvironmentVariables)
    {
        DWORD nRequired = ::ExpandEnvironmentStrings(sNewMsg, NULL, 0);
        if (nRequired > 0)
        {
            CString sExpanded;
            LPWSTR pBuf = sExpanded.GetBuffer(nRequired);
            DWORD nWritten =
                ::ExpandEnvironmentStrings(sNewMsg, pBuf, nRequired);
            if (nWritten > 0 && nWritten <= nRequired)
            {
                sExpanded.ReleaseBuffer();
                sNewMsg = sExpanded;
            }
            else
            {
                sExpanded.ReleaseBuffer(0);
            }
        }
    }

    return sNewMsg;
}

//////////////////////////////////////////////////////////////////////////////////////
// CUserCommand
//////////////////////////////////////////////////////////////////////////////////////

CUserCommand::CUserCommand(int index,
                           const CString& sCommandLine,
                           bool allowNoMenuAssignment)
{
    CString sCmdLineLower = sCommandLine;
    sCmdLineLower.MakeLower();
    LPCWSTR lpCmdLine = (LPCWSTR)sCommandLine;

    m_nIndex = index;
    m_bValid = false;
    m_bWaitForProcess = false;
    m_bReloadFileList = false;
    m_bReloadAll = false;
    m_bReloadCurrent = false;
    m_bUseShortFileName = false;
    m_bMoveToNextAfterCommand = false;
    m_bNoWindow = false;
    m_bKeepModDate = false;
    m_bUseShellExecute = false;
    m_nKeyCode = -1;

    // Command to execute (mandatory)
    int nIdxCmd = sCmdLineLower.Find(L"cmd:");
    if (nIdxCmd < 0)
    {
        return;
    }
    m_sCommand = ParseString(sCommandLine, nIdxCmd + 4);
    if (m_sCommand.GetLength() == 0)
    {
        return;
    }

    m_bIsDeleteCommand = m_sCommand.Find(L"cmd /c del ") == 0;

    // Keycode (virtual keycode)
    m_nKeyCode = ParseKeyCode(sCmdLineLower, lpCmdLine);

    // Menu item text (optional)
    int nIdxMenuText = sCmdLineLower.Find(L"menuitem:");
    if (nIdxMenuText >= 0)
    {
        m_sMenuItemText = ParseString(sCommandLine, nIdxMenuText + 9);
    }

    if (!allowNoMenuAssignment && m_sMenuItemText.IsEmpty())
    {
        return;
    }

    // Either key code or menu item must be set
    if (m_nKeyCode <= 0 && m_sMenuItemText.IsEmpty())
    {
        return;
    }

    // Confirm message (optional)
    int nIdxConfirm = sCmdLineLower.Find(L"confirm:");
    if (nIdxConfirm >= 0)
    {
        m_sConfirmMsg = ParseString(sCommandLine, nIdxConfirm + 8);
    }

    // Help text (optional)
    int nIdxHelpText = sCmdLineLower.Find(L"helptext:");
    if (nIdxHelpText >= 0)
    {
        CString sHelp = ParseString(sCommandLine, nIdxHelpText + 9);
        sHelp.Replace(L"\\t", L"\t");
        int nIndex = sHelp.Find(L'\t');
        int nIndex2 = sHelp.ReverseFind(L'\t');
        m_sHelpKey = sHelp.Left(max(0, nIndex));
        m_sHelpText = sHelp.Right(sHelp.GetLength() - nIndex2 - 1);
    }

    // Flags (optional)
    int nIdxFlags = sCmdLineLower.Find(L"flags:");
    if (nIdxFlags >= 0)
    {
        CString sFlags = ParseString(sCommandLine, nIdxFlags + 6);
        sFlags.MakeLower();
        if (sFlags.Find(L"waitforterminate") >= 0)
        {
            m_bWaitForProcess = true;
        }
        if (sFlags.Find(L"reloadfilelist") >= 0)
        {
            m_bReloadFileList = true;
        }
        if (sFlags.Find(L"reloadcurrent") >= 0)
        {
            m_bReloadCurrent = true;
        }
        if (sFlags.Find(L"reloadall") >= 0)
        {
            m_bReloadAll = true;
        }
        if (sFlags.Find(L"shortfilename") >= 0)
        {
            m_bUseShortFileName = true;
        }
        if (sFlags.Find(L"movetonext") >= 0)
        {
            m_bMoveToNextAfterCommand = true;
        }
        if (sFlags.Find(L"nowindow") >= 0)
        {
            m_bNoWindow = true;
        }
        if (sFlags.Find(L"keepmoddate") >= 0)
        {
            m_bKeepModDate = true;
        }
        if (sFlags.Find(L"shellexecute") >= 0)
        {
            m_bUseShellExecute = true;
        }
    }

    m_bValid = true;
}

CUserCommand::~CUserCommand(void)
{
}

CString CUserCommand::GetExecutable() const
{
    CString sEXE, sParameters, sStartupPath;
    _ParseCommandline(m_sCommand, true, sEXE, sParameters, sStartupPath);
    return sEXE;
}

bool CUserCommand::CanExecute(HWND hWnd, LPCWSTR sFileName) const
{
    if (!m_bValid || sFileName == NULL)
    {
        return false;
    }
    if (m_bIsDeleteCommand && !CSettingsProvider::This().AllowFileDeletion())
    {
        return false;
    }
    if (m_sConfirmMsg.GetLength() > 0)
    {
        CString sMsg = CNLS::GetString(m_sConfirmMsg);
        sMsg.Replace(L"\\n", L"\n");
        sMsg = ReplacePlaceholders(sMsg, sFileName, CRect(0, 0, 0, 0), false,
                                   false);
        if (IDYES != ::MessageBox(hWnd, sMsg, CNLS::GetString(L"Confirm"),
                                  MB_YESNOCANCEL | MB_ICONWARNING))
        {
            return false;
        }
    }
    return true;
}

bool CUserCommand::Execute(HWND hWnd, LPCWSTR sFileName) const
{
    return Execute(hWnd, sFileName, CRect(0, 0, 0, 0));
}

bool CUserCommand::Execute(HWND hWnd,
                           LPCWSTR sFileName,
                           const CRect& selectionRect) const
{
    if (!m_bValid || sFileName == NULL)
    {
        return false;
    }

    // Get last write time if we need to restore it
    BOOL bRestoreWriteTime = FALSE;
    FILETIME lastWriteTime;
    if (m_bKeepModDate)
    {
        HANDLE hFile = ::CreateFile(sFileName, GENERIC_READ, FILE_SHARE_READ,
                                    NULL, OPEN_EXISTING, 0, NULL);
        if (hFile != INVALID_HANDLE_VALUE)
        {
            bRestoreWriteTime =
                ::GetFileTime(hFile, NULL, NULL, &lastWriteTime);
            ::CloseHandle(hFile);
        }
    }

    CString sFileNameInCommandLine = sFileName;
    bool hasSpaces = sFileNameInCommandLine.Find(L' ') != -1;

    CString sCommandLine =
        ReplacePlaceholders(m_sCommand, sFileNameInCommandLine, selectionRect,
                            m_bUseShortFileName, true);
    bool bSuccess = true;
    if (m_bUseShellExecute)
    {
        CString sEXE, sParameters, sStartupPath;
        _ParseCommandline(sCommandLine, !hasSpaces, sEXE, sParameters,
                          sStartupPath);
        UINT_PTR nRetVal = (UINT_PTR)::ShellExecute(
            hWnd, L"open", sEXE, sParameters, sStartupPath, SW_SHOW);
        bSuccess = nRetVal > 32;
    }
    else
    {
        STARTUPINFO startupInfo{};
        startupInfo.cb = sizeof(STARTUPINFO);
        PROCESS_INFORMATION processInfo{};

        bool bIsCmdProcess = (_wcsnicmp(m_sCommand, L"cmd ", 4) == 0) ||
                             (_wcsnicmp(m_sCommand, L"cmd.exe", 7) == 0);
        if (::CreateProcess(
                NULL, sCommandLine.GetBuffer(512), NULL, NULL, FALSE,
                (bIsCmdProcess || m_bNoWindow) ? CREATE_NO_WINDOW : 0, NULL,
                NULL, &startupInfo, &processInfo))
        {
            sCommandLine.ReleaseBuffer();
            if (m_bWaitForProcess)
            {
                ::WaitForSingleObject(processInfo.hProcess, INFINITE);
            }
            ::CloseHandle(processInfo.hProcess);
            ::CloseHandle(processInfo.hThread);
        }
        else
        {
            sCommandLine.ReleaseBuffer();
            bSuccess = false;
        }
    }

    // Restore last write time if we need to restore it
    if (m_bKeepModDate && bRestoreWriteTime)
    {
        HANDLE hFile = ::CreateFile(sFileName, GENERIC_WRITE, FILE_SHARE_READ,
                                    NULL, OPEN_EXISTING, 0, NULL);
        if (hFile != INVALID_HANDLE_VALUE)
        {
            ::SetFileTime(hFile, NULL, NULL, &lastWriteTime);
            ::CloseHandle(hFile);
        }
    }

    return bSuccess;
}

void CUserCommand::_ParseCommandline(const CString& sCommandLine,
                                     bool removeHypen,
                                     CString& sEXE,
                                     CString& sParameters,
                                     CString& sStartupPath) const
{
    if (sCommandLine.GetLength() == 0)
    {
        return;
    }
    int nIndex = 0;
    if (sCommandLine[0] == L'"')
    {
        nIndex = sCommandLine.Find(L'"', 1);
        if (nIndex < 0)
        {
            nIndex = sCommandLine.GetLength();
        }
        sEXE = CString((LPCWSTR)sCommandLine + 1, nIndex - 1);
    }
    else
    {
        nIndex = sCommandLine.Find(L' ');
        if (nIndex < 0)
        {
            nIndex = sCommandLine.GetLength();
        }
        sEXE = CString((LPCWSTR)sCommandLine, nIndex);
    }
    nIndex++;
    if (nIndex < sCommandLine.GetLength())
    {
        sParameters = CString((LPCWSTR)sCommandLine + nIndex);
        // remove enclosing hyphens, some programs do not like this for
        // parameters
        if (removeHypen && sParameters[0] == L'"' &&
            sParameters[sParameters.GetLength() - 1] == L'"')
        {
            sParameters = sParameters.Mid(1, sParameters.GetLength() - 2);
        }
    }
    else
    {
        sParameters = L"";
    }
    nIndex = sEXE.ReverseFind(L'\\');
    if (nIndex < 0)
    {
        sStartupPath = L"";
    }
    else
    {
        sStartupPath = CString((LPCWSTR)sEXE, nIndex + 1);
    }
}
