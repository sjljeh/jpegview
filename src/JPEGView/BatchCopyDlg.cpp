#include "stdafx.h"
#include "BatchCopyDlg.h"
#include "FileList.h"
#include "SettingsProvider.h"
#include "NLS.h"
#include "HelpersGUI.h"

///////////////////////////////////////////////////////////////////////////////////
// Helpers
///////////////////////////////////////////////////////////////////////////////////

// Finds a format string with format %Nx where N is a number from 2 to 9
static int FindNumberFormat(LPCWSTR strText)
{
    LPCWSTR s = strText;
    while (*s != 0 && s[1] != 0 && s[2] != 0)
    {
        if (*s == L'%' && s[1] >= L'2' && s[1] <= L'9')
        {
            return (int)(s - strText);
        }
        s++;
    }
    return -1;
}

// Converts a file time to local system time, outputs value in systemtime
static void FileTimeToLocalSystemTime(const FILETIME& fileTime,
                                      SYSTEMTIME& systemTime)
{
    memset(&systemTime, 0, sizeof(SYSTEMTIME));
    ::FileTimeToSystemTime(&fileTime, &systemTime);
    ::SystemTimeToTzSpecificLocalTime(NULL, &systemTime, &systemTime);
}

// Creates an absolute path from a relative path, relative to given directory
static CString MakeAbsolutePath(LPCWSTR strFileName, LPCWSTR strDirectory)
{
    // Check if path already absolute
    if (wcsstr(strFileName, L":\\") != NULL ||
        wcsstr(strFileName, L"\\\\") == strFileName)
    {
        return CString(strFileName);
    }
    CString strFullName = CString(strDirectory) + L'\\' + strFileName;
    int nIndexFileTitle = strFullName.ReverseFind(L'\\');
    CString strRelDirectory(strFullName, nIndexFileTitle);
    LPWSTR notUsed;
    WCHAR buffFullPathName[MAX_PATH];
    DWORD nLen = ::GetFullPathName(strRelDirectory, MAX_PATH, buffFullPathName,
                                   &notUsed);
    if (nLen == 0 || nLen >= MAX_PATH)
    {
        return strFullName;
    }
    return CString(buffFullPathName) + L'\\' +
           ((LPCWSTR)strFullName + nIndexFileTitle + 1);
}

// Finds the first number string in the given string, including leading zeros
static CString FindNumber(LPCWSTR strFileName)
{
    int nStartIdx = -1;
    int nLen = (int)wcslen(strFileName);
    for (int i = 0; i < nLen; i++)
    {
        if (strFileName[i] >= L'0' && strFileName[i] <= L'9')
        {
            if (nStartIdx < 0)
            {
                nStartIdx = i;
            }
        }
        else
        {
            if (nStartIdx >= 0)
            {
                return CString(&(strFileName[nStartIdx]), i - nStartIdx);
            }
        }
    }
    return CString("");
}

///////////////////////////////////////////////////////////////////////////////////
// Class implementation
///////////////////////////////////////////////////////////////////////////////////

CBatchCopyDlg::CBatchCopyDlg(CFileList& fileList) : m_fileList(fileList)
{
    m_nNumFiles = 0;
    m_bInOnListViewItemChanged = false;

    WCHAR buff[MAX_PATH];
    ::SHGetFolderPath(NULL, CSIDL_MYPICTURES, NULL, SHGFP_TYPE_CURRENT, buff);
    m_strMyPictures = buff;
}

CBatchCopyDlg::~CBatchCopyDlg()
{
}

LRESULT CBatchCopyDlg::OnInitDialog(UINT /*uMsg*/,
                                    WPARAM /*wParam*/,
                                    LPARAM /*lParam*/,
                                    BOOL& /*bHandled*/)
{
    m_lblFiles.Attach(GetDlgItem(IDC_FILES_IN_FOLDER));
    m_lblTitlePlaceHolders.Attach(GetDlgItem(IDC_LBL_PLACEHOLDERS));
    m_lblPlaceHolders1.Attach(GetDlgItem(IDC_PLACEHOLDERS1));
    m_lblPlaceHolders2.Attach(GetDlgItem(IDC_PLACEHOLDERS2));
    m_lblRemark.Attach(GetDlgItem(IDC_REMARK));
    m_lblCopy.Attach(GetDlgItem(IDC_LBL_COPY));
    m_lblResult.Attach(GetDlgItem(IDC_RESULT));
    m_btnRename.Attach(GetDlgItem(IDC_RENAME));
    m_btnPreview.Attach(GetDlgItem(IDC_PREVIEW));
    m_btnSelectAll.Attach(GetDlgItem(IDC_SELECTALL));
    m_btnSelectNone.Attach(GetDlgItem(IDC_SELECTNONE));
    m_btnSavePattern.Attach(GetDlgItem(IDC_SAVE_PATTERN));
    m_btnCancel.Attach(GetDlgItem(IDC_CANCEL));
    m_edtPattern.Attach(GetDlgItem(IDC_PATTERN));
    m_lvFiles.Attach(GetDlgItem(IDC_LIST_FILES));

    CenterWindow(GetParent());

    HICON hIconSmall = (HICON)::LoadImage(
        _Module.GetResourceInstance(), MAKEINTRESOURCE(IDR_MAINFRAME),
        IMAGE_ICON, ::GetSystemMetrics(SM_CXSMICON),
        ::GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR | LR_SHARED);
    SetIcon(hIconSmall, FALSE);

    this->SetWindowText(CNLS::GetString(L"Batch rename/copy of files"));

    CString s;
    s.Format(L"%s '%s'", CNLS::GetString(L"Image files in folder"),
             m_fileList.CurrentDirectory());
    m_lblFiles.SetWindowText(s);
    m_lblTitlePlaceHolders.SetWindowText(CNLS::GetString(L"Placeholders:"));
    m_lblPlaceHolders1.SetWindowText(
        CString(L"%x : ") +
        CNLS::GetString(L"Number (consecutively numbered)") + L"\n" +
        CString(L"%Nx : ") + CNLS::GetString(L"Number with N digits") + L"\n" +
        CString(L"%n : ") +
        CNLS::GetString(L"Extracted number from original file name") + L"\n" +
        CString(L"%f : ") +
        CNLS::GetString(L"Original file name (with extension)") + L"\n" +
        CString(L"%F : ") +
        CNLS::GetString(L"Original file name (without extension)") + L"\n" +
        CString(L"%e : ") + CNLS::GetString(L"Original file extension") +
        L"\n" + CString(L"%pictures% : ") +
        CNLS::GetString(L"'My Pictures' folder"));

    m_lblPlaceHolders2.SetWindowText(
        CString(L"%d %m %y : ") +
        CNLS::GetString(L"Day / Month / Year (as numbers)") + L"\n" +
        CString(L"%h %min : ") +
        CNLS::GetString(L"Hour / Minute (as numbers)") + L"\n" +
        CString(L"%2y : ") + CNLS::GetString(L"Year short form (2 digits)") +
        L"\n" + CString(L"%M %3M : ") +
        CNLS::GetString(L"Month / Short form (text)"));
    m_lblRemark.SetWindowText(
        CString(CNLS::GetString(
            L"Target folders that do not yet exist are created as needed.")) +
        L"\n" +
        CNLS::GetString(
            L"Date placeholders use the modification date of the image."));
    m_lblCopy.SetWindowText(CNLS::GetString(L"Rename/copy images to:"));

    m_btnSelectAll.SetWindowText(CNLS::GetString(L"Select all"));
    m_btnSelectNone.SetWindowText(CNLS::GetString(L"Select none"));
    m_btnRename.SetWindowText(CNLS::GetString(L"Rename"));
    m_btnPreview.SetWindowText(CNLS::GetString(L"Preview"));
    m_btnSavePattern.SetWindowText(CNLS::GetString(L"Save as template"));
    m_btnCancel.SetWindowText(CNLS::GetString(L"Close"));

    m_edtPattern.LimitText(MAX_PATH);
    m_edtPattern.SetWindowText(CSettingsProvider::This().CopyRenamePattern());
    DWORD nNewStyle =
        LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_CHECKBOXES;
    m_lvFiles.SetExtendedListViewStyle(nNewStyle, nNewStyle);
    m_lvFiles.InsertColumn(0, CNLS::GetString(L"Old name"), LVCFMT_LEFT,
                           HelpersGUI::ScaleToScreen(160));
    m_lvFiles.InsertColumn(1, CNLS::GetString(L"Date"), LVCFMT_LEFT,
                           HelpersGUI::ScaleToScreen(130));
    m_lvFiles.InsertColumn(2,
                           CNLS::GetString(L"New name (>> : file gets copied)"),
                           LVCFMT_LEFT, HelpersGUI::ScaleToScreen(600));

    m_nNumFiles = CreateItemList();

    DarkMode::ApplyToDialog(m_hWnd);

    return TRUE;
}

LRESULT CBatchCopyDlg::OnCancelDialog(WORD /*wNotifyCode*/,
                                      WORD /*wID*/,
                                      HWND /*hWndCtl*/,
                                      BOOL& /*bHandled*/)
{
    EndDialog(IDCANCEL);
    return 0;
}

LRESULT CBatchCopyDlg::OnSelectAll(WORD /*wNotifyCode*/,
                                   WORD /*wID*/,
                                   HWND /*hWndCtl*/,
                                   BOOL& /*bHandled*/)
{
    for (int i = 0; i < m_nNumFiles; i++)
    {
        m_lvFiles.SetCheckState(i, TRUE);
    }
    return 0;
}

LRESULT CBatchCopyDlg::OnSelectNone(WORD /*wNotifyCode*/,
                                    WORD /*wID*/,
                                    HWND /*hWndCtl*/,
                                    BOOL& /*bHandled*/)
{
    for (int i = 0; i < m_nNumFiles; i++)
    {
        m_lvFiles.SetCheckState(i, FALSE);
    }
    return 0;
}

LRESULT CBatchCopyDlg::OnSavePattern(WORD /*wNotifyCode*/,
                                     WORD /*wID*/,
                                     HWND /*hWndCtl*/,
                                     BOOL& /*bHandled*/)
{
    CString strPattern = GetPatternText();
    if (strPattern.IsEmpty())
    {
        return 0;
    }
    CSettingsProvider::This().SaveCopyRenamePattern(strPattern);
    return 0;
}

LRESULT CBatchCopyDlg::OnPreview(WORD /*wNotifyCode*/,
                                 WORD /*wID*/,
                                 HWND /*hWndCtl*/,
                                 BOOL& /*bHandled*/)
{
    CString strPattern = GetPatternText();
    if (strPattern.IsEmpty())
    {
        return 0;
    }

    std::list<CFileDesc>::const_iterator iter;
    const std::list<CFileDesc>& fileList = m_fileList.GetFileList();
    int nIndex = 0, nSelectedIndex = 0;
    for (iter = fileList.begin(); iter != fileList.end(); iter++)
    {
        if (m_lvFiles.GetCheckState(nIndex) && iter->GetTitle() != NULL)
        {
            CString strNewName =
                ReplacePlaceholders(strPattern, nSelectedIndex, *iter, false);
            bool bCopyNeeded =
                IsCopyNeeded(strNewName, m_fileList.CurrentDirectory());
            m_lvFiles.SetItemText(
                nIndex, 2, bCopyNeeded ? L">> " + strNewName : strNewName);
            nSelectedIndex++;
        }
        else
        {
            m_lvFiles.SetItemText(nIndex, 2, L"");
        }
        nIndex++;
    }
    return 0;
}

LRESULT CBatchCopyDlg::OnRename(WORD /*wNotifyCode*/,
                                WORD /*wID*/,
                                HWND /*hWndCtl*/,
                                BOOL& /*bHandled*/)
{
    m_lblResult.SetWindowText(L"");
    CString strPattern = GetPatternText();
    if (strPattern.IsEmpty())
    {
        return 0;
    }

    HCURSOR hOldCursor = ::SetCursor(::LoadCursor(NULL, IDC_WAIT));

    int nFilesCopied = 0;
    int nFilesRenamed = 0;
    int nDirsCreated = 0;
    std::list<CFileDesc>::iterator iter;
    std::list<CFileDesc>& fileList = m_fileList.GetFileList();
    int nIndex = 0, nSelectedIndex = 0;
    for (iter = fileList.begin(); iter != fileList.end(); iter++)
    {
        if (m_lvFiles.GetCheckState(nIndex) && iter->GetTitle() != NULL)
        {
            m_lblResult.SetWindowText(iter->GetTitle());
            m_lblResult.UpdateWindow();

            CString strNewName =
                ReplacePlaceholders(strPattern, nSelectedIndex++, *iter, true);
            bool bCopyNeeded = IsCopyNeeded(
                strNewName,
                m_fileList.CurrentDirectory());  // enables to force copy by
                                                 // giving .\ path
            strNewName =
                MakeAbsolutePath(strNewName, m_fileList.CurrentDirectory());
            bool bSuccess = true;
            DWORD lastError = 0;
            if (bCopyNeeded)
            {
                CString strNewPath(
                    strNewName, (int)(wcsrchr(strNewName, L'\\') - strNewName));
                // First create directory if it does not yet exist
                if (::GetFileAttributes(strNewPath) == INVALID_FILE_ATTRIBUTES)
                {
                    int nErrorCode =
                        ::SHCreateDirectoryEx(NULL, strNewPath, NULL);
                    bSuccess = (nErrorCode == ERROR_SUCCESS);
                    if (bSuccess)
                    {
                        nDirsCreated++;
                    }
                    else
                    {
                        lastError = nErrorCode;
                    }
                }
                if (bSuccess)
                {
                    bSuccess =
                        ::CopyFile(iter->GetName(), strNewName, TRUE) != 0;
                    if (bSuccess)
                    {
                        nFilesCopied++;
                    }
                }
            }
            else
            {
                bSuccess = ::MoveFile(iter->GetName(), strNewName) != 0;
                if (bSuccess)
                {
                    nFilesRenamed++;
                    iter->SetName(strNewName);
                }
            }
            if (!bSuccess)
            {
                // Failure, ask user if to continue
                if (lastError == 0)
                {
                    lastError = ::GetLastError();
                }
                CString strError;
                // to make translation easier, the code has been "expanded"
                // previously: GetString(L"The file '%s' could not be %s."),
                // iter->GetTitle(), bCopyNeeded ? GetString(L"copied") :
                // GetString(L"renamed"));
                strError.Format(
                    bCopyNeeded
                        ? CNLS::GetString(L"The file '%s' could not be copied!")
                        : CNLS::GetString(
                              L"The file '%s' could not be renamed!"),
                    iter->GetTitle());
                strError += L"\n";
                strError += CNLS::GetString(L"Reason:");
                strError += L" ";
                LPWSTR lpMsgBuf = NULL;
                ::FormatMessage(FORMAT_MESSAGE_ALLOCATE_BUFFER |
                                    FORMAT_MESSAGE_FROM_SYSTEM |
                                    FORMAT_MESSAGE_IGNORE_INSERTS,
                                NULL, lastError,
                                MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                                (LPWSTR)&lpMsgBuf, 0, NULL);
                if (lpMsgBuf != NULL)
                {
                    strError += lpMsgBuf;
                    LocalFree(lpMsgBuf);
                }
                strError += L"\n";
                strError += CNLS::GetString(L"Continue rename/copy?");
                if (IDNO ==
                    ::MessageBox(NULL, strError,
                                 CNLS::GetString(L"Error during rename/copy"),
                                 MB_YESNO | MB_ICONSTOP))
                {
                    break;
                }
            }
        }
        nIndex++;
    }

    ::SetCursor(hOldCursor);

    CString strResult;
    strResult.Format(
        CNLS::GetString(
            L"%d file(s) renamed, %d file(s) copied, %d folder(s) created"),
        nFilesRenamed, nFilesCopied, nDirsCreated);
    m_lblResult.SetWindowText(strResult);

    // if files were copied, maybe more files are now in the folders, reload
    // file list
    if (nFilesCopied > 0)
    {
        m_fileList.Reload();
    }
    m_lvFiles.DeleteAllItems();
    m_nNumFiles = CreateItemList();

    return 0;
}

LRESULT CBatchCopyDlg::OnClose(UINT /*uMsg*/,
                               WPARAM /*wParam*/,
                               LPARAM /*lParam*/,
                               BOOL& /*bHandled*/)
{
    EndDialog(IDCANCEL);
    return 0;
}

LRESULT CBatchCopyDlg::OnListViewItemChanged(WPARAM /*wParam*/,
                                             LPNMHDR lpnmhdr,
                                             BOOL& /*bHandled*/)
{
    if (m_bInOnListViewItemChanged)
    {
        return 0;
    }

    m_bInOnListViewItemChanged = true;
    LPNMLISTVIEW lpnmListView = (LPNMLISTVIEW)lpnmhdr;
    UINT nOldState = lpnmListView->uOldState & LVIS_STATEIMAGEMASK;
    UINT nNewState = lpnmListView->uNewState & LVIS_STATEIMAGEMASK;
    if (nOldState != 0 && nOldState != nNewState)
    {
        BOOL bNewState = (nNewState >> 12) - 1;
        for (int i = 0; i < m_nNumFiles; i++)
        {
            if (m_lvFiles.GetItemState(i, LVIS_SELECTED))
            {
                m_lvFiles.SetCheckState(i, bNewState);
            }
        }
    }
    m_bInOnListViewItemChanged = false;
    return 0;
}

LRESULT CBatchCopyDlg::OnListViewKeyDown(WPARAM /*wParam*/,
                                         LPNMHDR lpnmhdr,
                                         BOOL& /*bHandled*/)
{
    // Select all items if CTRL-A is pressed
    LPNMLVKEYDOWN lpKeyDown = (LPNMLVKEYDOWN)lpnmhdr;
    if (lpKeyDown->wVKey == L'A')
    {
        if (::GetKeyState(VK_CONTROL) & 0xF000)
        {
            for (int i = 0; i < m_nNumFiles; i++)
            {
                m_lvFiles.SetCheckState(i, TRUE);
            }
        }
    }
    return 0;
}

int CBatchCopyDlg::CreateItemList()
{
    std::list<CFileDesc>::const_iterator iter;
    const std::list<CFileDesc>& fileList = m_fileList.GetFileList();
    int nIndex = 0;
    for (iter = fileList.begin(); iter != fileList.end(); iter++)
    {
        m_lvFiles.InsertItem(nIndex, iter->GetTitle());
        SYSTEMTIME systemTime{};
        FileTimeToLocalSystemTime(iter->GetLastModTime(), systemTime);
        WCHAR dateBuff[64];
        ::GetDateFormat(LOCALE_USER_DEFAULT, DATE_SHORTDATE, &systemTime, NULL,
                        dateBuff, 64);
        WCHAR timeBuff[64];
        ::GetTimeFormat(LOCALE_USER_DEFAULT, 0, &systemTime, NULL, timeBuff,
                        64);
        m_lvFiles.SetItemText(nIndex, 1, CString(dateBuff) + L" " + timeBuff);

        nIndex++;
    }

    return nIndex;
}

CString CBatchCopyDlg::GetPatternText()
{
    WCHAR strPattern[MAX_PATH + 1];
    int numChars = m_edtPattern.GetLine(0, strPattern, MAX_PATH);
    strPattern[numChars] = 0;
    return CString(strPattern);
}

bool CBatchCopyDlg::IsCopyNeeded(LPCWSTR strName, LPCWSTR strDirectory)
{
    CString strNewName(strName);
    strNewName.Replace(L"%pictures%", m_strMyPictures);
    if (wcschr(strNewName, L'\\') == NULL)
    {
        // no path given, file is in same directory thus rename
        return false;
    }
    LPWSTR notUsed;
    WCHAR buffFullPathName[MAX_PATH];
    DWORD nLen =
        ::GetFullPathName(strDirectory, MAX_PATH, buffFullPathName, &notUsed);
    if (nLen == 0 || nLen >= MAX_PATH)
    {
        return true;
    }
    int nPathLen = (int)(wcsrchr(strNewName, L'\\') - strNewName);
    return _wcsnicmp(strNewName, buffFullPathName, nPathLen) != 0;
}

CString CBatchCopyDlg::ReplacePlaceholders(LPCWSTR strPattern,
                                           int nIndex,
                                           const CFileDesc& fileDesc,
                                           bool bReplaceMyPictures)
{
    CString strNewName(strPattern);
    if (strNewName.Find(L"%x") != -1)
    {
        CString strNumber;
        strNumber.Format(L"%d", nIndex + 1);
        strNewName.Replace(L"%x", strNumber);
    }
    if (strNewName.Find(L"%n") != -1)
    {
        strNewName.Replace(L"%n", FindNumber(fileDesc.GetTitle()));
    }
    int nIndexPrc = FindNumberFormat(strNewName);
    if (nIndexPrc != -1)
    {
        WCHAR chNumDigits = strNewName.GetAt(nIndexPrc + 1);
        CString strNumber;
        CString sFormat;
        sFormat.Format(L"%%0%cd", chNumDigits);
        strNumber.Format(sFormat, nIndex + 1);
        sFormat.Format(L"%%%cx", chNumDigits);
        strNewName.Replace(sFormat, strNumber);
    }
    if (strNewName.Find(L"%f") != -1)
    {
        strNewName.Replace(L"%f", fileDesc.GetTitle());
    }
    LPCWSTR pStartExt = wcsrchr(fileDesc.GetTitle(), L'.');
    if (strNewName.Find(L"%F") != -1)
    {
        CString sTitle(
            fileDesc.GetTitle(),
            (int)((pStartExt == NULL) ? wcslen(fileDesc.GetTitle())
                                      : pStartExt - fileDesc.GetTitle()));
        strNewName.Replace(L"%F", sTitle);
    }
    if (strNewName.Find(L"%e") != -1 && pStartExt != NULL)
    {
        CString sExtension(pStartExt + 1);
        strNewName.Replace(L"%e", sExtension);
    }
    SYSTEMTIME systemTime{};
    FileTimeToLocalSystemTime(fileDesc.GetLastModTime(), systemTime);
    if (strNewName.Find(L"%h") != -1)
    {
        CString sHour;
        sHour.Format(L"%02d", systemTime.wHour);
        strNewName.Replace(L"%h", sHour);
    }
    if (strNewName.Find(L"%min") != -1)
    {
        CString sMinute;
        sMinute.Format(L"%02d", systemTime.wMinute);
        strNewName.Replace(L"%min", sMinute);
    }
    if (strNewName.Find(L"%d") != -1)
    {
        CString sDay;
        sDay.Format(L"%02d", systemTime.wDay);
        strNewName.Replace(L"%d", sDay);
    }
    if (strNewName.Find(L"%m") != -1)
    {
        CString sMonth;
        sMonth.Format(L"%02d", systemTime.wMonth);
        strNewName.Replace(L"%m", sMonth);
    }
    if (strNewName.Find(L"%y") != -1)
    {
        CString sYear;
        sYear.Format(L"%04d", systemTime.wYear);
        strNewName.Replace(L"%y", sYear);
    }
    if (strNewName.Find(L"%2y") != -1)
    {
        CString sYear;
        sYear.Format(L"%02d", systemTime.wYear % 100);
        strNewName.Replace(L"%2y", sYear);
    }
    if (strNewName.Find(L"%M") != -1)
    {
        CString sMonth;
        LPWSTR sBuffer = sMonth.GetBuffer(32);
        ::GetDateFormat(LOCALE_USER_DEFAULT, 0, &systemTime, L"MMMM", sBuffer,
                        32);
        sMonth.ReleaseBuffer();
        strNewName.Replace(L"%M", sMonth);
    }
    if (strNewName.Find(L"%3M") != -1)
    {
        CString sMonth;
        LPWSTR sBuffer = sMonth.GetBuffer(8);
        ::GetDateFormat(LOCALE_USER_DEFAULT, 0, &systemTime, L"MMM", sBuffer,
                        8);
        sMonth.ReleaseBuffer();
        strNewName.Replace(L"%3M", sMonth);
    }
    if (bReplaceMyPictures)
    {
        strNewName.Replace(L"%pictures%", m_strMyPictures);
    }
    return strNewName;
}
