#include "stdafx.h"
#include "HelpDlg.h"
#include "NLS.h"
#include "MainDlg.h"
#include "HelpDisplayCtl.h"
#include "MultiMonitorSupport.h"
#include "DarkMode.h"

///////////////////////////////////////////////////////////////////////////////////
// Class implementation
///////////////////////////////////////////////////////////////////////////////////

CHelpDlg::CHelpDlg(CMainDlg* pOwner)
{
    m_pOwner = pOwner;
    m_isDestoyed = false;
}

CHelpDlg::~CHelpDlg()
{
}

LRESULT CHelpDlg::OnInitDialog(UINT /*uMsg*/,
                               WPARAM /*wParam*/,
                               LPARAM /*lParam*/,
                               BOOL& /*bHandled*/)
{
    HICON hIconSmall = (HICON)::LoadImage(
        _Module.GetResourceInstance(), MAKEINTRESOURCE(IDR_MAINFRAME),
        IMAGE_ICON, ::GetSystemMetrics(SM_CXSMICON),
        ::GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR | LR_SHARED);
    SetIcon(hIconSmall, FALSE);

    CRect windowRect, clientRect;
    GetWindowRect(&windowRect);
    GetClientRect(&clientRect);
    int inflateX = (windowRect.Width() - clientRect.Width()) / 2;
    int inflateY = (windowRect.Height() - clientRect.Height()) / 2;

    CClientDC dc(m_hWnd);
    HFONT hOldFont = (HFONT)::GetCurrentObject(dc, OBJ_FONT);
    CHelpDisplayCtl helpDisplayCtl(m_pOwner, dc,
                                   m_pOwner->GetImageProcessingParams());
    CRect panelRect = helpDisplayCtl.PanelRect();
    dc.SelectFont(hOldFont);
    SetScrollSize(panelRect.Width() - 1, panelRect.Height() - 1);
    CRect monitorRect = CMultiMonitorSupport::GetWorkingRect(m_hWnd);
    int scrollbarWidth = (panelRect.Height() > monitorRect.Height())
                             ? ::GetSystemMetrics(SM_CXVSCROLL)
                             : 0;
    panelRect.InflateRect(inflateX, inflateY, inflateX + scrollbarWidth,
                          inflateY);
    MoveWindow(CRect(0, 0, min(monitorRect.Width(), panelRect.Width()),
                     min(monitorRect.Height(), panelRect.Height())));

    this->SetWindowText(CNLS::GetString(L"JPEGView Help"));
    CenterWindow();

    DarkMode::ApplyToWindow(m_hWnd, true);

    return TRUE;
}

LRESULT CHelpDlg::OnClose(UINT /*uMsg*/,
                          WPARAM /*wParam*/,
                          LPARAM /*lParam*/,
                          BOOL& /*bHandled*/)
{
    DestroyDialog();
    return 0;
}

LRESULT CHelpDlg::OnKeyDown(UINT /*uMsg*/,
                            WPARAM wParam,
                            LPARAM /*lParam*/,
                            BOOL& /*bHandled*/)
{
    if (wParam == VK_ESCAPE || wParam == VK_F1)
    {
        DestroyDialog();
    }
    return 1;
}

void CHelpDlg::DoPaint(HDC hDC)
{
    CDC dc(hDC);
    CHelpDisplayCtl helpDisplayCtl(m_pOwner, dc,
                                   m_pOwner->GetImageProcessingParams());
    helpDisplayCtl.Show();
    dc.Detach();
}

LRESULT CHelpDlg::OnEraseBackground(UINT /*uMsg*/,
                                    WPARAM /*wParam*/,
                                    LPARAM /*lParam*/,
                                    BOOL& bHandled)
{
    // prevent erasing background
    bHandled = TRUE;
    return TRUE;
}

LRESULT CHelpDlg::OnSettingChange(UINT uMsg,
                                  WPARAM wParam,
                                  LPARAM lParam,
                                  BOOL& bHandled)
{
    if (DarkMode::IsThemeSettingChange(wParam, lParam))
    {
        DarkMode::RefreshAppMode();
        DarkMode::ApplyToWindow(m_hWnd, true);
    }
    return CScrollImpl<CHelpDlg>::OnSettingChange(uMsg, wParam, lParam,
                                                  bHandled);
}

void CHelpDlg::DestroyDialog()
{
    DestroyWindow();
    m_isDestoyed = true;
}