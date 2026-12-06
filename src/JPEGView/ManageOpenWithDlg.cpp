#include "stdafx.h"
#include "ManageOpenWithDlg.h"
#include "NLS.h"
#include "UserCommand.h"
#include "SettingsProvider.h"
#include "HelpersGUI.h"
#include "KeyMap.h"

///////////////////////////////////////////////////////////////////////////////////
// Class implementation
///////////////////////////////////////////////////////////////////////////////////

CManageOpenWithDlg::CManageOpenWithDlg()
{
    m_editMode = false;
}

LRESULT CManageOpenWithDlg::OnInitDialog(UINT /*uMsg*/,
                                         WPARAM /*wParam*/,
                                         LPARAM /*lParam*/,
                                         BOOL& /*bHandled*/)
{
    m_lblMenuEntries.Attach(GetDlgItem(IDC_OPENWITHMENULABEL));
    m_lblTitle.Attach(GetDlgItem(IDC_OW_TITLE_LABEL));
    m_lblApplication.Attach(GetDlgItem(IDC_OW_APP_LABEL));
    m_lblShortcut.Attach(GetDlgItem(IDC_OW_SHORTCUT_LABEL));
    m_btnClose.Attach(GetDlgItem(IDC_OW_CLOSE));
    m_btnBrowse.Attach(GetDlgItem(IDC_OW_BROWSE));
    m_btnNew.Attach(GetDlgItem(IDC_OW_NEW));
    m_btnEdit.Attach(GetDlgItem(IDC_OW_EDIT));
    m_btnDelete.Attach(GetDlgItem(IDC_OW_DELETE));
    m_btnShortcutHelp.Attach(GetDlgItem(IDC_OW_SHORTCUT_HELP));
    m_edtTitle.Attach(GetDlgItem(IDC_OW_TITLE));
    m_edtApplication.Attach(GetDlgItem(IDC_OW_APP));
    m_edtShortcut.Attach(GetDlgItem(IDC_OW_SHORTCUT));
    m_lbMenuEntries.Attach(GetDlgItem(IDC_OPENWITHENTRIES));

    CenterWindow(GetParent());

    HICON hIconSmall = (HICON)::LoadImage(
        _Module.GetResourceInstance(), MAKEINTRESOURCE(IDR_MAINFRAME),
        IMAGE_ICON, ::GetSystemMetrics(SM_CXSMICON),
        ::GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR | LR_SHARED);
    SetIcon(hIconSmall, FALSE);

    CString title(CNLS::GetString(L"Manage 'Open image with' menu..."));
    title.Replace(L"...", L"");
    this->SetWindowText(title);

    m_lblMenuEntries.SetWindowText(CNLS::GetString(L"Menu entries:"));
    m_lblTitle.SetWindowText(CNLS::GetString(L"Title:"));
    m_lblApplication.SetWindowText(CNLS::GetString(L"Application:"));
    m_lblShortcut.SetWindowText(CNLS::GetString(L"Shortcut key:"));
    m_btnClose.SetWindowText(CNLS::GetString(L"Close"));
    m_btnBrowse.SetWindowText(CNLS::GetString(L"Browse..."));
    m_btnNew.SetWindowText(CNLS::GetString(L"New"));
    m_btnEdit.SetWindowText(CNLS::GetString(L"Edit"));
    m_btnDelete.SetWindowText(CNLS::GetString(L"Delete"));

    m_edtTitle.SetLimitText(128);
    m_edtShortcut.SetLimitText(64);

    const std::list<CUserCommand*>& openWithEntries =
        CSettingsProvider::This().OpenWithCommandList();
    std::list<CUserCommand*>::const_iterator iter;
    for (iter = openWithEntries.begin(); iter != openWithEntries.end(); iter++)
    {
        LPCWSTR menuItemText = (*iter)->MenuItemText();
        m_lbMenuEntries.AddString(menuItemText);
    }

    EnableControls(FALSE);

    DarkMode::ApplyToDialog(m_hWnd);

    return TRUE;
}

LRESULT CManageOpenWithDlg::OnClose(UINT /*uMsg*/,
                                    WPARAM /*wParam*/,
                                    LPARAM /*lParam*/,
                                    BOOL& /*bHandled*/)
{
    EndDialog(IDCANCEL);
    return 0;
}

LRESULT CManageOpenWithDlg::OnCloseDialog(WORD /*wNotifyCode*/,
                                          WORD /*wID*/,
                                          HWND /*hWndCtl*/,
                                          BOOL& /*bHandled*/)
{
    if (m_editMode)
    {
        m_btnClose.SetWindowText(CNLS::GetString(L"Close"));
        EnableControls(FALSE);
        m_btnNew.EnableWindow(TRUE);
        m_btnEdit.EnableWindow(TRUE);
        m_btnDelete.EnableWindow(TRUE);
        m_lbMenuEntries.EnableWindow(TRUE);

        WCHAR title[129];
        int numChars = m_edtTitle.GetLine(0, (LPWSTR)title, 128);
        title[numChars] = 0;

        WCHAR application[MAX_PATH + 1];
        numChars = m_edtApplication.GetLine(0, (LPWSTR)application, MAX_PATH);
        application[numChars] = 0;

        WCHAR shortcut[65];
        numChars = m_edtShortcut.GetLine(0, (LPWSTR)shortcut, 64);
        shortcut[numChars] = 0;

        CString keyCode;
        if (shortcut[0] != 0)
        {
            keyCode.Format(L"KeyCode: %s ", shortcut);
        }

        CString sCommandLine;
        sCommandLine.Format(
            L"\"Cmd: '\"%s\" %%filename%%' %s Menuitem: '%s' Flags: "
            L"'ShellExecute'\"",
            application, (LPCWSTR)keyCode, title);

        CUserCommand* pSelectedCommand = GetSelectedCommand();
        if (pSelectedCommand == NULL)
        {
            // add new command
            CSettingsProvider::This().AddOpenWithCommand(sCommandLine);

            int index = m_lbMenuEntries.AddString(title);
            m_lbMenuEntries.DeleteString(index - 1);
            m_lbMenuEntries.SetCurSel(index - 1);
        }
        else
        {
            // change existing command
            CSettingsProvider::This().ChangeOpenWithCommand(pSelectedCommand,
                                                            sCommandLine);

            int index = m_lbMenuEntries.GetCurSel();
            m_lbMenuEntries.DeleteString(index);
            m_lbMenuEntries.InsertString(index, title);
            m_lbMenuEntries.SetCurSel(index);
        }

        m_editMode = false;
    }
    else
    {
        EndDialog(IDOK);
    }
    return 0;
}

LRESULT CManageOpenWithDlg::OnListBoxSelectionChanged(WORD /*wNotifyCode*/,
                                                      WORD /*wID*/,
                                                      HWND /*hWndCtl*/,
                                                      BOOL& /*bHandled*/)
{
    CUserCommand* pUserCommand = GetSelectedCommand();
    m_btnDelete.EnableWindow(pUserCommand != NULL);
    m_btnEdit.EnableWindow(pUserCommand != NULL);
    if (pUserCommand != NULL)
    {
        m_edtTitle.SetWindowText(pUserCommand->MenuItemText());
        m_edtApplication.SetWindowText(pUserCommand->GetExecutable());
        CString shortcutKey =
            CKeyMap::GetShortcutKey(pUserCommand->GetKeyCode());
        m_edtShortcut.SetWindowText(shortcutKey);
    }
    else
    {
        ClearControls();
    }

    return 0;
}

LRESULT CManageOpenWithDlg::OnShortcutHelp(WORD /*wNotifyCode*/,
                                           WORD /*wID*/,
                                           HWND /*hWndCtl*/,
                                           BOOL& /*bHandled*/)
{
    ::MessageBox(m_hWnd, CString(CNLS::GetString(L"Modifier keys:")) + L" Alt, Ctrl, Shift\n\n" + 
		CNLS::GetString(L"Known keys:") + + L" Esc, Return, Space, End, Home, Back, Tab, PgDn, PgUp, Left, Right, Up, Down, Insert, Del, Plus, Minus, Mul, Div, Comma, Period, A .. Z, F1 .. F12\n\n" +
		CNLS::GetString(L"Combine keys with '+'") + L"\n\n" +
		CNLS::GetString(L"Example:") + L"'Ctrl+Alt+F7'",
		CNLS::GetString(L"Shortcut Help"), MB_OK | MB_ICONINFORMATION);
    return 0;
}

LRESULT CManageOpenWithDlg::OnDeleteEntry(WORD /*wNotifyCode*/,
                                          WORD /*wID*/,
                                          HWND /*hWndCtl*/,
                                          BOOL& /*bHandled*/)
{
    CUserCommand* pUserCommand = GetSelectedCommand();
    if (pUserCommand != NULL)
    {
        int index =
            CSettingsProvider::This().DeleteOpenWithCommand(pUserCommand);
        if (index >= 0)
        {
            m_lbMenuEntries.DeleteString(index);
            EnableControls(FALSE);
            ClearControls();
        }
    }
    return 0;
}

LRESULT CManageOpenWithDlg::OnNewEntry(WORD /*wNotifyCode*/,
                                       WORD /*wID*/,
                                       HWND /*hWndCtl*/,
                                       BOOL& /*bHandled*/)
{
    ClearControls();
    EnterEditMode(true);
    return 0;
}

LRESULT CManageOpenWithDlg::OnEditEntry(WORD /*wNotifyCode*/,
                                        WORD /*wID*/,
                                        HWND /*hWndCtl*/,
                                        BOOL& /*bHandled*/)
{
    EnterEditMode(false);
    return 0;
}

LRESULT CManageOpenWithDlg::OnBrowse(WORD /*wNotifyCode*/,
                                     WORD /*wID*/,
                                     HWND /*hWndCtl*/,
                                     BOOL& /*bHandled*/)
{
    CFileDialog fileDlg(
        TRUE, L".exe", L"",
        OFN_EXPLORER | OFN_ENABLESIZING | OFN_HIDEREADONLY |
            OFN_DONTADDTORECENT,
        Helpers::CReplacePipe(CString(CNLS::GetString(L"Applications")) +
                              L" (*.exe)|*.exe|" +
                              CNLS::GetString(L"All Files") + L"|*.*|"),
        m_hWnd);

    wchar_t buffer[MAX_PATH + 1];
    ::SHGetSpecialFolderPath(m_hWnd, (LPWSTR)buffer, CSIDL_PROGRAM_FILES,
                             FALSE);
    fileDlg.m_ofn.lpstrInitialDir = buffer;
    fileDlg.m_ofn.lpstrTitle = CNLS::GetString(L"Select application");
    if (IDOK == fileDlg.DoModal(m_hWnd))
    {
        m_edtApplication.SetWindowText(fileDlg.m_szFileName);
        EnableDisableSaveButton();
    }
    return 0;
}

LRESULT CManageOpenWithDlg::OnTitleChanged(WORD /*wNotifyCode*/,
                                           WORD /*wID*/,
                                           HWND /*hWndCtl*/,
                                           BOOL& /*bHandled*/)
{
    if (m_editMode)
    {
        EnableDisableSaveButton();
    }
    return 0;
}

LRESULT CManageOpenWithDlg::OnShortcutChanged(WORD /*wNotifyCode*/,
                                              WORD /*wID*/,
                                              HWND /*hWndCtl*/,
                                              BOOL& /*bHandled*/)
{
    if (m_editMode)
    {
        EnableDisableSaveButton();
    }
    return 0;
}

void CManageOpenWithDlg::EnterEditMode(bool addNewEntry)
{
    m_btnBrowse.EnableWindow(TRUE);
    m_edtTitle.EnableWindow(TRUE);
    m_edtShortcut.EnableWindow(TRUE);
    m_btnNew.EnableWindow(FALSE);
    m_btnEdit.EnableWindow(FALSE);
    m_btnDelete.EnableWindow(FALSE);
    if (addNewEntry)
    {
        m_lbMenuEntries.AddString(
            L"[" + CString(CNLS::GetString(L"new menu entry")) + L"]");
        m_lbMenuEntries.SetCurSel(m_lbMenuEntries.GetCount() - 1);
        m_btnClose.EnableWindow(FALSE);
    }
    m_lbMenuEntries.EnableWindow(FALSE);
    m_btnClose.SetWindowText(CNLS::GetString(L"Save"));
    m_edtTitle.SetFocus();
    m_editMode = true;
}

void CManageOpenWithDlg::EnableControls(BOOL enable)
{
    m_btnBrowse.EnableWindow(enable);
    m_btnDelete.EnableWindow(enable);
    m_btnEdit.EnableWindow(enable);
    m_edtTitle.EnableWindow(enable);
    m_edtShortcut.EnableWindow(enable);
}

void CManageOpenWithDlg::ClearControls()
{
    m_edtTitle.SetWindowText(L"");
    m_edtApplication.SetWindowText(L"");
    m_edtShortcut.SetWindowText(L"");
}

CUserCommand* CManageOpenWithDlg::GetSelectedCommand()
{
    int selectedItem = m_lbMenuEntries.GetCurSel();
    if (selectedItem != LB_ERR)
    {
        return HelpersGUI::FindOpenWithCommand(selectedItem);
    }
    return NULL;
}

void CManageOpenWithDlg::EnableDisableSaveButton()
{
    WCHAR buffer[65];
    bool isValid = m_edtTitle.GetLine(0, (LPWSTR)buffer, 16) > 0 &&
                   m_edtApplication.GetLine(0, (LPWSTR)buffer, 16) > 0;
    if (isValid)
    {
        int nLen = m_edtShortcut.GetLine(0, (LPWSTR)buffer, 64);
        if (nLen > 0)
        {
            buffer[nLen] = 0;
            isValid = CKeyMap::GetVirtualKeyCode(buffer) > 0;
        }
    }
    m_btnClose.EnableWindow(isValid);
}