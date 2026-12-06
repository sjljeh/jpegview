#include "stdafx.h"
#include "FileExtensionsDlg.h"
#include "NLS.h"
#include "HelpersGUI.h"
#include "SettingsProvider.h"
#include "FileExtensionsRegistry.h"

///////////////////////////////////////////////////////////////////////////////////
// Helpers
///////////////////////////////////////////////////////////////////////////////////

static CString FormatHint(LPCWSTR format, LPCWSTR argument)
{
    CString sHint;
    sHint.Format(format, argument);
    return sHint;
}

static bool ShowRegistryError(HWND hWnd,
                              LPCWSTR registryKey,
                              LPCWSTR fileEndings)
{
    CString sError =
        CNLS::GetString(L"Error while writing the following registry key");
    sError += L":\n";
    sError += registryKey;
    if (fileEndings != NULL)
    {
        sError += fileEndings;
    }
    return MessageBox(hWnd, sError, CNLS::GetString(L"Error"),
                      MB_OKCANCEL | MB_ICONERROR) == IDOK;
}

///////////////////////////////////////////////////////////////////////////////////
// Class implementation
///////////////////////////////////////////////////////////////////////////////////

CFileExtensionsDlg::CFileExtensionsDlg()
{
    m_bInOnListViewItemChanged = false;
    m_pRegistry = new CFileExtensionsRegistry();
}

CFileExtensionsDlg::~CFileExtensionsDlg()
{
    delete m_pRegistry;
}

LRESULT CFileExtensionsDlg::OnInitDialog(UINT /*uMsg*/,
                                         WPARAM /*wParam*/,
                                         LPARAM /*lParam*/,
                                         BOOL& /*bHandled*/)
{
    m_lblMessage.Attach(GetDlgItem(IDC_HINT_FILE_EXT));
    m_lvFileExtensions.Attach(GetDlgItem(IDC_FILEEXTENSIONS));
    m_btnOk.Attach(GetDlgItem(IDC_FE_OK));
    m_btnCancel.Attach(GetDlgItem(IDC_FE_CANCEL));

    CenterWindow(GetParent());

    HICON hIconSmall = (HICON)::LoadImage(
        _Module.GetResourceInstance(), MAKEINTRESOURCE(IDR_MAINFRAME),
        IMAGE_ICON, ::GetSystemMetrics(SM_CXSMICON),
        ::GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR | LR_SHARED);
    SetIcon(hIconSmall, FALSE);

    this->SetWindowText(
        CNLS::GetString(L"Set JPEGView as default image viewer"));

    CString s1 = CNLS::GetString(
        L"JPEGView is registered as default viewer for the selected file "
        L"formats.");
    CString s2 =
        CNLS::GetString(L"Registration applies to the current user only.");
    m_lblMessage.SetWindowText(s1 + L"\n" + s2);
    m_btnOk.SetWindowText(CNLS::GetString(L"OK"));
    m_btnCancel.SetWindowText(CNLS::GetString(L"Cancel"));

    DWORD nNewStyle =
        LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_CHECKBOXES;
    m_lvFileExtensions.SetExtendedListViewStyle(nNewStyle, nNewStyle);
    m_lvFileExtensions.InsertColumn(0, CNLS::GetString(L"Extension"),
                                    LVCFMT_LEFT,
                                    HelpersGUI::ScaleToScreen(120));
    m_lvFileExtensions.InsertColumn(1, CNLS::GetString(L"File type"),
                                    LVCFMT_LEFT,
                                    HelpersGUI::ScaleToScreen(365));

    FillFileExtensionsList();

    DarkMode::ApplyToDialog(m_hWnd);

    return TRUE;
}

LRESULT CFileExtensionsDlg::OnCancelDialog(WORD /*wNotifyCode*/,
                                           WORD /*wID*/,
                                           HWND /*hWndCtl*/,
                                           BOOL& /*bHandled*/)
{
    EndDialog(IDCANCEL);
    return 0;
}

static int SplitExtensionList(WCHAR* buff,
                              WCHAR* extensions[],
                              int nMaxExtensions)
{
    extensions[0] = buff;
    int nNumExtensions = 1;
    int index = 0;
    while (buff[index] != 0 && nNumExtensions < nMaxExtensions)
    {
        if (buff[index] == L';')
        {
            buff[index] = 0;
            extensions[nNumExtensions++] = &(buff[index + 1]);
        }
        index++;
    }
    return nNumExtensions;
}

void CFileExtensionsDlg::ClassifyRowExtensions(
    WCHAR* const extensions[],
    int nNumExtensions,
    bool bIsSelected,
    int oldSelectionState,
    std::list<CString>& endingsToRegister,
    std::list<CString>& endingsToUnregister,
    std::list<CString>& endingsCantUnregister)
{
    if (!bIsSelected && oldSelectionState == 2)
    {
        for (int j = 0; j < nNumExtensions; j++)
        {
            bool bRegisteredInHKLM = false;
            m_pRegistry->CheckIfOpenedByJPEGView(extensions[j],
                                                 bRegisteredInHKLM);
            if (bRegisteredInHKLM)
            {
                endingsCantUnregister.push_back(CString(extensions[j]));
            }
            else
            {
                endingsToUnregister.push_back(CString(extensions[j]));
            }
        }
    }
    else if (!bIsSelected && oldSelectionState != 0)
    {
        for (int j = 0; j < nNumExtensions; j++)
        {
            bool bRegisteredInHKLM = false;
            if (m_pRegistry->CheckIfOpenedByJPEGView(extensions[j],
                                                     bRegisteredInHKLM))
            {
                endingsToUnregister.push_back(CString(extensions[j]));
            }
        }
    }
    else if (bIsSelected && oldSelectionState == 0)
    {
        for (int j = 0; j < nNumExtensions; j++)
        {
            bool bRegisteredInHKLM = false;
            if (!m_pRegistry->CheckIfOpenedByJPEGView(extensions[j],
                                                      bRegisteredInHKLM))
            {
                endingsToRegister.push_back(CString(extensions[j]));
            }
        }
    }
}

void CFileExtensionsDlg::CollectExtensionChanges(
    std::list<CString>& endingsToRegister,
    std::list<CString>& endingsToUnregister,
    std::list<CString>& endingsCantUnregister)
{
    int numItems = m_lvFileExtensions.GetItemCount();
    for (int i = 0; i < numItems; i++)
    {
        WCHAR buff[48];
        m_lvFileExtensions.GetItemText(i, 0, buff, 48);

        WCHAR* extensions[4];
        int nNumExtensions = SplitExtensionList(buff, extensions, 4);
        bool bIsSelected = (m_lvFileExtensions.GetCheckState(i) != FALSE);
        int oldSelectionState = (int)m_lvFileExtensions.GetItemData(i);
        ClassifyRowExtensions(extensions, nNumExtensions, bIsSelected,
                              oldSelectionState, endingsToRegister,
                              endingsToUnregister, endingsCantUnregister);
    }
}

bool CFileExtensionsDlg::ConfirmCantUnregisterHKLM(
    const std::list<CString>& endingsCantUnregister)
{
    if (endingsCantUnregister.empty())
    {
        return true;
    }
    CString sText = CNLS::GetString(
        L"The following file extensions cannot be unregistered because they "
        L"have been registered in the 'local machine' registry area.");
    sText += L"\n";
    sText += CNLS::GetString(
        L"Registering or unregistering file extensions in this registry area "
        L"requires administrator privileges and cannot be done in JPEGView.");
    for (std::list<CString>::const_iterator it = endingsCantUnregister.begin();
         it != endingsCantUnregister.end(); ++it)
    {
        sText += L"\n";
        sText += *it;
    }
    sText += L"\n";
    sText += CNLS::GetString(
        L"Press 'OK' to continue with registration or 'Cancel' to abort all "
        L"registrations.");
    return MessageBox(sText, CNLS::GetString(L"Unregistering not possible"),
                      MB_OKCANCEL | MB_ICONINFORMATION) != IDCANCEL;
}

void CFileExtensionsDlg::ApplyExtensionOperations(
    const std::list<CString>& endings,
    bool bRegister,
    std::list<CString>& secondTry,
    CString& sChangeDACLRequiredEndings,
    CString& sProtectedByWindowsEndings,
    CString& sFailedEndings)
{
    for (std::list<CString>::const_iterator it = endings.begin();
         it != endings.end(); ++it)
    {
        RegResult result =
            bRegister ? m_pRegistry->RegisterFileExtension(*it, false)
                      : m_pRegistry->UnregisterFileExtension(*it, false);
        if (result == Reg_WarningNeedsChangeDACL)
        {
            sChangeDACLRequiredEndings += L"\n";
            sChangeDACLRequiredEndings += *it;
            secondTry.push_back(*it);
        }
        else if (result == Reg_ErrorProtectedByHash)
        {
            sProtectedByWindowsEndings += L"\n";
            sProtectedByWindowsEndings += *it;
        }
        else if (result != Reg_Success)
        {
            sFailedEndings += L"\n";
            sFailedEndings += *it;
        }
    }
}

bool CFileExtensionsDlg::RetryWithChangeDACL(const std::list<CString>& endings,
                                             bool bRegister,
                                             CString& sFailedEndings)
{
    for (std::list<CString>::const_iterator it = endings.begin();
         it != endings.end(); ++it)
    {
        RegResult result =
            bRegister ? m_pRegistry->RegisterFileExtension(*it, true)
                      : m_pRegistry->UnregisterFileExtension(*it, true);
        if (result == Reg_ErrorNeedsWriteDACLRights)
        {
            if (::MessageBox(m_hWnd,
                             CNLS::GetString(
                                 L"Insufficient rights to change the privilege "
                                 L"(DACL) on the registry entry. Continue?"),
                             CNLS::GetString(L"Error"),
                             MB_YESNO | MB_ICONERROR) == IDNO)
            {
                return false;
            }
        }
        else if (result != Reg_Success)
        {
            sFailedEndings += L"\n";
            sFailedEndings += *it;
        }
    }
    return true;
}

void CFileExtensionsDlg::ShowProtectedExtensionsWarning(
    const CString& sProtectedByWindowsEndings)
{
    if (sProtectedByWindowsEndings.GetLength() <= 0)
    {
        return;
    }
    CString msg(
        CNLS::GetString(L"The following image extensions are protected by the "
                        L"operating system."));
    msg += L"\n";
    msg += sProtectedByWindowsEndings;
    msg += L"\n\n";
    msg += CNLS::GetString(
        L"Windows 8 (and above) blocks JPEGView from changing the default "
        L"program for these file extensions.");
    msg += L"\n";
    msg += CNLS::GetString(
        L"Use the 'Default Programs' configuration dialog from the operating "
        L"system instead.");
    msg += L"\n";
    msg += CNLS::GetString(
        L"Alternatively, right-click an image file of the given type in "
        L"Windows Explorer and select 'Open with... > Choose default program'");
    ::MessageBox(m_hWnd, msg, CNLS::GetString(L"Warning"),
                 MB_OK | MB_ICONWARNING);
}

LRESULT CFileExtensionsDlg::OnOK(WORD /*wNotifyCode*/,
                                 WORD /*wID*/,
                                 HWND /*hWndCtl*/,
                                 BOOL& /*bHandled*/)
{
    std::list<CString> endingsToRegister;
    std::list<CString> endingsToUnregister;
    std::list<CString> endingsCantUnregister;

    CollectExtensionChanges(endingsToRegister, endingsToUnregister,
                            endingsCantUnregister);

    // Warn for file extensions that cannot be unregistered because they are
    // written in HKLM registry area
    if (!ConfirmCantUnregisterHKLM(endingsCantUnregister))
    {
        return 0;
    }

    // make sure JPEGView is registered in
    // HKEY_CURRENT_USER\Software\Classes\Applications
    if (!m_pRegistry->RegisterJPEGView())
    {
        if (!ShowRegistryError(m_hWnd,
                               L"HKCU\\Software\\Classes\\Applications\\JPEGVie"
                               L"w.exe\\shell\\open\\command",
                               NULL))
        {
            return 0;
        }
    }

    CString sFailedEndings;
    CString sChangeDACLRequiredEndings;
    CString sProtectedByWindowsEndings;
    std::list<CString> endingsToRegisterSecondTry;
    std::list<CString> endingsToUnregisterSecondTry;

    ApplyExtensionOperations(
        endingsToRegister, true, endingsToRegisterSecondTry,
        sChangeDACLRequiredEndings, sProtectedByWindowsEndings, sFailedEndings);
    ApplyExtensionOperations(
        endingsToUnregister, false, endingsToUnregisterSecondTry,
        sChangeDACLRequiredEndings, sProtectedByWindowsEndings, sFailedEndings);

    if (sChangeDACLRequiredEndings.GetLength() > 0)
    {
        if (!RetryWithChangeDACL(endingsToRegisterSecondTry, true,
                                 sFailedEndings) ||
            !RetryWithChangeDACL(endingsToUnregisterSecondTry, false,
                                 sFailedEndings))
        {
            return 0;
        }
    }

    ShowProtectedExtensionsWarning(sProtectedByWindowsEndings);

    if (sFailedEndings.GetLength() > 0)
    {
        if (!ShowRegistryError(m_hWnd,
                               L"HKCU\\Software\\Microsoft\\Windows\\CurrentVer"
                               L"sion\\Explorer\\FileExts\\",
                               sFailedEndings))
        {
            return 0;
        }
    }

    EndDialog(IDOK);
    return 0;
}

LRESULT CFileExtensionsDlg::OnClose(UINT /*uMsg*/,
                                    WPARAM /*wParam*/,
                                    LPARAM /*lParam*/,
                                    BOOL& /*bHandled*/)
{
    EndDialog(IDCANCEL);
    return 0;
}

LRESULT CFileExtensionsDlg::OnListViewItemChanged(WPARAM /*wParam*/,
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
        int numItems = m_lvFileExtensions.GetItemCount();
        BOOL bNewState = (nNewState >> 12) - 1;
        for (int i = 0; i < numItems; i++)
        {
            if (m_lvFileExtensions.GetItemState(i, LVIS_SELECTED))
            {
                m_lvFileExtensions.SetCheckState(i, bNewState);
            }
        }
    }
    m_bInOnListViewItemChanged = false;

    return 0;
}

LRESULT CFileExtensionsDlg::OnListViewKeyDown(WPARAM /*wParam*/,
                                              LPNMHDR lpnmhdr,
                                              BOOL& /*bHandled*/)
{
    // Select all items if CTRL-A is pressed
    LPNMLVKEYDOWN lpKeyDown = (LPNMLVKEYDOWN)lpnmhdr;
    if (lpKeyDown->wVKey == L'A')
    {
        if (::GetKeyState(VK_CONTROL) & 0xF000)
        {
            int numItems = m_lvFileExtensions.GetItemCount();
            for (int i = 0; i < numItems; i++)
            {
                m_lvFileExtensions.SetCheckState(i, TRUE);
            }
        }
    }
    return 0;
}

void CFileExtensionsDlg::FillFileExtensionsList()
{
    InsertExtension(L"*.jpg;*.jpeg;*.jfif",
                    FormatHint(CNLS::GetString(L"%s images"), L"JPEG"));
    InsertExtension(L"*.png",
                    FormatHint(CNLS::GetString(L"%s images"), L"PNG"));
    InsertExtension(L"*.tif;*.tiff",
                    FormatHint(CNLS::GetString(L"%s images"), L"TIFF"));
    InsertExtension(
        L"*.bmp", FormatHint(CNLS::GetString(L"%s images"), L"Windows bitmap"));
    InsertExtension(L"*.gif",
                    FormatHint(CNLS::GetString(L"%s images"), L"GIF"));
    InsertExtension(L"*.tga",
                    FormatHint(CNLS::GetString(L"%s images"), L"TGA"));
    InsertExtension(L"*.webp",
                    FormatHint(CNLS::GetString(L"%s images"), L"Google WEBP"));
    InsertExtension(L"*.jxl",
                    FormatHint(CNLS::GetString(L"%s images"), L"JPEG XL"));
    InsertExtension(L"*.avif", FormatHint(CNLS::GetString(L"%s images"),
                                          L"AV1 Image File"));
    InsertExtension(L"*.heif", FormatHint(CNLS::GetString(L"%s images"),
                                          L"High Efficiency Image File"));
    InsertExtension(L"*.heic", FormatHint(CNLS::GetString(L"%s images"),
                                          L"High Efficiency Image Container"));
    InsertExtension(L"*.hif", FormatHint(CNLS::GetString(L"%s images"),
                                         L"High Efficiency Image File"));
    InsertExtension(
        L"*.qoi", FormatHint(CNLS::GetString(L"%s images"), L"Quite OK Image"));
    InsertExtension(L"*.psd", FormatHint(CNLS::GetString(L"%s images"),
                                         L"Photoshop Document"));
    InsertExtension(L"*.psb", FormatHint(CNLS::GetString(L"%s images"),
                                         L"Photoshop Big Document"));
    InsertExtension(L"*.dds", FormatHint(CNLS::GetString(L"%s images"),
                                         L"DirectDraw Surface"));
    InsertExtension(L"*.ico",
                    FormatHint(CNLS::GetString(L"%s images"), L"Windows Icon"));
    InsertExtension(
        L"*.cur", FormatHint(CNLS::GetString(L"%s images"), L"Windows Cursor"));
    InsertExtension(L"*.svg;*.svgz", FormatHint(CNLS::GetString(L"%s images"),
                                                L"Scalable Vector Graphics"));
    InsertExtension(L"*.jp2;*.j2k;*.j2c;*.jpc;*.jpf;*.jpx",
                    FormatHint(CNLS::GetString(L"%s images"), L"JPEG 2000"));
    InsertExtensions(
        CSettingsProvider::This().FilesProcessedByWIC(),
        CNLS::GetString(
            L"%s images (processed by Window Imaging Component - WIC)"));
    InsertExtensions(
        CSettingsProvider::This().FileEndingsRAW(),
        CNLS::GetString(L"%s camera raw images (embedded JPEGs only)"));
}

void CFileExtensionsDlg::InsertExtensions(LPCWSTR sExtensionList, LPCWSTR sHint)
{
    int nNumChars = (int)wcslen(sExtensionList);
    int nStart = 0;
    for (int i = 0; i <= nNumChars; i++)
    {
        if (sExtensionList[i] == L';' || sExtensionList[i] == 0)
        {
            CString sExtension(&sExtensionList[nStart], i - nStart);
            if (sExtension.GetLength() >= 3)
            {
                CString sExtensionUpper(&((LPCWSTR)sExtension)[2]);
                sExtensionUpper.MakeUpper();
                InsertExtension(sExtension, FormatHint(sHint, sExtensionUpper));
            }
            nStart = i + 1;
        }
    }
}

void CFileExtensionsDlg::InsertExtension(LPCWSTR sExtension, LPCWSTR sHint)
{
    int numItems = m_lvFileExtensions.GetItemCount();
    m_lvFileExtensions.InsertItem(numItems, sExtension);
    m_lvFileExtensions.SetItemText(numItems, 1, sHint);

    bool bIsRegisteredInHKLM = false;
    bool bIsRegistered =
        m_pRegistry->IsJPEGViewRegistered() &&
        m_pRegistry->CheckIfOpenedByJPEGView(sExtension, bIsRegisteredInHKLM);
    m_lvFileExtensions.SetCheckState(numItems, bIsRegistered);

    int originalCheckState = (bIsRegisteredInHKLM && bIsRegistered) ? 2
                             : bIsRegistered                        ? 1
                                                                    : 0;
    m_lvFileExtensions.SetItemData(numItems, (DWORD_PTR)originalCheckState);
}