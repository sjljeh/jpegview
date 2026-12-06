// Set file extensions dialog
/////////////////////////////////////////////////////////////////////////////

#pragma once

#include "resource.h"
#include "DarkMode.h"

class CFileExtensionsRegistry;

// Dialog to define the file extensions that are bound to JPEGView.
// This dialog is used for Windows XP, Vista and Windows 7 but not for Windows 8
// and later.
class CFileExtensionsDlg : public CDialogImpl<CFileExtensionsDlg>
{
public:
    enum
    {
        IDD = IDD_SETFILEEXTENSIONS
    };

    BEGIN_MSG_MAP(CFileExtensionsDlg)
    MESSAGE_HANDLER(WM_INITDIALOG, OnInitDialog)
    MESSAGE_HANDLER(WM_CLOSE, OnClose)
    COMMAND_ID_HANDLER(IDC_FE_OK, OnOK)
    COMMAND_ID_HANDLER(IDC_FE_CANCEL, OnCancelDialog)
    NOTIFY_HANDLER(IDC_LIST_FILES, LVN_ITEMCHANGED, OnListViewItemChanged)
    NOTIFY_HANDLER(IDC_LIST_FILES, LVN_KEYDOWN, OnListViewKeyDown)
    CHAIN_MSG_MAP_MEMBER(m_darkMode)
    END_MSG_MAP()

    LRESULT OnInitDialog(UINT /*uMsg*/,
                         WPARAM /*wParam*/,
                         LPARAM /*lParam*/,
                         BOOL& /*bHandled*/);
    LRESULT OnClose(UINT /*uMsg*/,
                    WPARAM /*wParam*/,
                    LPARAM /*lParam*/,
                    BOOL& /*bHandled*/);
    LRESULT OnOK(WORD /*wNotifyCode*/,
                 WORD wID,
                 HWND /*hWndCtl*/,
                 BOOL& /*bHandled*/);
    LRESULT OnCancelDialog(WORD /*wNotifyCode*/,
                           WORD wID,
                           HWND /*hWndCtl*/,
                           BOOL& /*bHandled*/);
    LRESULT OnListViewItemChanged(WPARAM wParam,
                                  LPNMHDR lpnmhdr,
                                  BOOL& bHandled);
    LRESULT OnListViewKeyDown(WPARAM wParam, LPNMHDR lpnmhdr, BOOL& bHandled);

    CFileExtensionsDlg();
    ~CFileExtensionsDlg();

private:
    CStatic m_lblMessage;
    CButton m_btnOk;
    CButton m_btnCancel;
    CListViewCtrl m_lvFileExtensions;
    bool m_bInOnListViewItemChanged;
    CFileExtensionsRegistry* m_pRegistry;
    DarkMode::CDialogThemeHelper m_darkMode;

    void FillFileExtensionsList();
    void InsertExtension(LPCWSTR sExtension, LPCWSTR sHint);
    void InsertExtensions(LPCWSTR sExtensionList, LPCWSTR sHint);
    void ClassifyRowExtensions(WCHAR* const extensions[],
                               int nNumExtensions,
                               bool bIsSelected,
                               int oldSelectionState,
                               std::list<CString>& endingsToRegister,
                               std::list<CString>& endingsToUnregister,
                               std::list<CString>& endingsCantUnregister);
    void CollectExtensionChanges(std::list<CString>& endingsToRegister,
                                 std::list<CString>& endingsToUnregister,
                                 std::list<CString>& endingsCantUnregister);
    bool ConfirmCantUnregisterHKLM(
        const std::list<CString>& endingsCantUnregister);
    void ApplyExtensionOperations(const std::list<CString>& endings,
                                  bool bRegister,
                                  std::list<CString>& secondTry,
                                  CString& sChangeDACLRequiredEndings,
                                  CString& sProtectedByWindowsEndings,
                                  CString& sFailedEndings);
    bool RetryWithChangeDACL(const std::list<CString>& endings,
                             bool bRegister,
                             CString& sFailedEndings);
    void ShowProtectedExtensionsWarning(
        const CString& sProtectedByWindowsEndings);
};
