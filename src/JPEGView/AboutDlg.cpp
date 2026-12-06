#include "stdafx.h"
#include "AboutDlg.h"
#include "NLS.h"
#include "SettingsProvider.h"
#include "Helpers.h"

//////////////////////////////////////////////////////////////////////////////////////////////
// Helpers
//////////////////////////////////////////////////////////////////////////////////////////////

static LPCWSTR GetSIMDModeString()
{
    Helpers::CPUType cpuType =
        CSettingsProvider::This().AlgorithmImplementation();
    if (cpuType == Helpers::CPU_MMX)
    {
        return L"64-bit MMX";
    }
    else if (cpuType == Helpers::CPU_SSE)
    {
        return L"128-bit SSE2";
    }
    else if (cpuType == Helpers::CPU_AVX2)
    {
        return L"256-bit AVX2";
    }
    else
    {
        return L"Generic CPU";
    }
}

static CString GetReadmeFileName()
{
    // Check if there is a localized version of the readme.html file
    CString sReadmeFileName = CNLS::GetLocalizedFileName(
        L"", L"readme", L"html", CSettingsProvider::This().Language());
    if (::GetFileAttributes(CString(CSettingsProvider::This().GetEXEPath()) +
                            sReadmeFileName) == INVALID_FILE_ATTRIBUTES)
    {
        sReadmeFileName = L"readme.html";
    }
    return sReadmeFileName;
}

//////////////////////////////////////////////////////////////////////////////////////////////
// CAboutDlg
//////////////////////////////////////////////////////////////////////////////////////////////

CAboutDlg::CAboutDlg(void)
{
}

CAboutDlg::~CAboutDlg(void)
{
}

LRESULT CAboutDlg::OnInitDialog(UINT /*uMsg*/,
                                WPARAM /*wParam*/,
                                LPARAM /*lParam*/,
                                BOOL& /*bHandled*/)
{
    CenterWindow(GetParent());

    HICON hIconSmall = (HICON)::LoadImage(
        _Module.GetResourceInstance(), MAKEINTRESOURCE(IDR_MAINFRAME),
        IMAGE_ICON, ::GetSystemMetrics(SM_CXSMICON),
        ::GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR | LR_SHARED);
    SetIcon(hIconSmall, FALSE);

#ifdef _DEBUG
    // the debug version does not require localized title strings
#ifdef _WIN64
    LPCWSTR sTitle = L"About JPEGView (Debug version, 64-bit)...";
#else
    LPCWSTR sTitle = L"About JPEGView (Debug version, 32-bit)...";
#endif
#else
#ifdef _WIN64
    LPCWSTR sTitle = CNLS::GetString(L"About JPEGView (64-bit version)...");
#else
    LPCWSTR sTitle = CNLS::GetString(L"About JPEGView (32-bit version)...");
#endif
#endif
    this->SetWindowText(sTitle);

    m_lblVersion.Attach(GetDlgItem(IDC_JPEGVIEW));
    m_lblSIMD.Attach(GetDlgItem(IDC_SIMDMODE));
    m_lblNumCores.Attach(GetDlgItem(IDC_NUMCORES));
    m_richEdit.Attach(GetDlgItem(IDC_LICENSE));
    m_btnClose.Attach(GetDlgItem(IDC_CLOSE));
    m_lblIcon.Attach(GetDlgItem(IDC_ICONJPEGVIEW));

    m_lblVersion.SetWindowText(CString(L"JPEGView ") + JPEGVIEW_VERSION);

    m_lblSIMD.SetWindowText(CString(CNLS::GetString(L"SIMD mode used")) +
                            L": " + GetSIMDModeString());
    WCHAR sNumCores[16];
    _snwprintf_s(sNumCores, 16, 16, L"%d",
                 CSettingsProvider::This().NumberOfCoresToUse());
    m_lblNumCores.SetWindowText(
        CString(CNLS::GetString(L"Number of CPU cores used")) + L": " +
        sNumCores);
    m_btnClose.SetWindowText(CNLS::GetString(L"Close"));

    m_richEdit.SetBackgroundColor(::GetSysColor(COLOR_3DFACE));
    m_richEdit.SetAutoURLDetect(TRUE);
    m_richEdit.SetWindowText(
        CString(
            CNLS::GetString(L"Licensed under the GNU general public license "
                            L"(GPL), see readme file for details")) +
        L":\nfile://" + GetReadmeFileName() + L"\n" +
        CNLS::GetString(L"Project home page") +
        L":\nhttps://github.com/sylikc/jpegview/\n");
    m_richEdit.SetEventMask(ENM_LINK);

    HICON hIconLarge = (HICON)::LoadImage(
        _Module.GetResourceInstance(), MAKEINTRESOURCE(IDR_MAINFRAME),
        IMAGE_ICON, 64, 64, LR_DEFAULTCOLOR | LR_SHARED);
    m_lblIcon.SetIcon(hIconLarge);

    DarkMode::ApplyToDialog(m_hWnd);

    return TRUE;
}

LRESULT CAboutDlg::OnCloseDialog(WORD /*wNotifyCode*/,
                                 WORD /*wID*/,
                                 HWND /*hWndCtl*/,
                                 BOOL& /*bHandled*/)
{
    EndDialog(IDCANCEL);
    return 0;
}

LRESULT CAboutDlg::OnClose(UINT /*uMsg*/,
                           WPARAM /*wParam*/,
                           LPARAM /*lParam*/,
                           BOOL& /*bHandled*/)
{
    EndDialog(IDCANCEL);
    return 0;
}

LRESULT CAboutDlg::OnLinkClicked(WPARAM /*wParam*/,
                                 LPNMHDR lpnmhdr,
                                 BOOL& /*bHandled*/)
{
    ENLINK* pLink = (ENLINK*)lpnmhdr;
    if (pLink->msg == WM_LBUTTONUP)
    {
        int nLen = pLink->chrg.cpMax - pLink->chrg.cpMin;
        WCHAR* pTextLink = new WCHAR[nLen + 1];
        m_richEdit.GetTextRange(pLink->chrg.cpMin, pLink->chrg.cpMax,
                                pTextLink);
        CString sReadmeFileName = GetReadmeFileName();
        if (wcsstr(pTextLink, sReadmeFileName) != NULL)
        {
            ::ShellExecute(m_hWnd, L"open",
                           CString(CSettingsProvider::This().GetEXEPath()) +
                               L"\\" + sReadmeFileName,
                           NULL, CSettingsProvider::This().GetEXEPath(),
                           SW_SHOW);
        }
        else
        {
            ::ShellExecute(m_hWnd, L"open", pTextLink, NULL, NULL, SW_SHOW);
        }
        delete[] pTextLink;
    }
    return 0;
}