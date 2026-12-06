#include "stdafx.h"
#include "ResizeDlg.h"
#include "NLS.h"
#include "MaxImageDef.h"
#include "Helpers.h"

double CResizeDlg::sm_dPercents = 100.0;
int CResizeDlg::sm_nSelectedFilter = 2;

CResizeDlg::CResizeDlg(CSize originalSize)
{
    m_blockUpdate = false;
    m_originalSize = originalSize;
    m_newSize = CSize(0, 0);
    m_eFilter = Resize_NoAliasing;
}

CResizeDlg::~CResizeDlg(void)
{
}

LRESULT CResizeDlg::OnInitDialog(UINT /*uMsg*/,
                                 WPARAM /*wParam*/,
                                 LPARAM /*lParam*/,
                                 BOOL& /*bHandled*/)
{
    this->SetWindowText(CNLS::GetString(L"Resize Image"));

    m_btnOk.Attach(GetDlgItem(IDOK));
    m_btnCancel.Attach(GetDlgItem(IDCANCEL));

    m_lblPercents.Attach(GetDlgItem(IDC_RS_LABEL_NEW_PERCENTS));
    m_lblWidth.Attach(GetDlgItem(IDC_RS_LABEL_NEW__WIDTH));
    m_lblHeight.Attach(GetDlgItem(IDC_RS_LABEL_NEW_HEIGHT));
    m_lblFilter.Attach(GetDlgItem(IDC_RS_LABEL_FILTER));
    m_lblPixel.Attach(GetDlgItem(IDC_RS_PIXELS));
    m_lblPixel2.Attach(GetDlgItem(IDC_RS_PIXELS2));

    m_edtPercents.Attach(GetDlgItem(IDC_RS_ED_PERCENTS));
    m_edtWidth.Attach(GetDlgItem(IDC_RS_ED_WIDTH));
    m_edtHeight.Attach(GetDlgItem(IDC_RS_ED_HEIGHT));

    m_edtPercents.LimitText(4);
    m_edtWidth.LimitText(5);
    m_edtHeight.LimitText(5);

    m_cbFilter.Attach(GetDlgItem(IDC_RS_CB_FILTER));

    m_btnOk.SetWindowText(CNLS::GetString(L"OK"));
    m_btnCancel.SetWindowText(CNLS::GetString(L"Cancel"));
    m_lblPercents.SetWindowText(CNLS::GetString(L"New size:"));
    m_lblWidth.SetWindowText(CNLS::GetString(L"New width:"));
    m_lblHeight.SetWindowText(CNLS::GetString(L"New height:"));
    m_lblFilter.SetWindowText(CNLS::GetString(L"Filter:"));
    m_lblPixel.SetWindowText(CNLS::GetString(L"Pixels"));
    m_lblPixel2.SetWindowText(CNLS::GetString(L"Pixels"));

    m_cbFilter.AddString(CNLS::GetString(L"Box"));
    m_cbFilter.AddString(CNLS::GetString(L"Lanczos/Bicubic"));
    m_cbFilter.AddString(CNLS::GetString(L"Sharpen low"));
    m_cbFilter.AddString(CNLS::GetString(L"Sharpen medium"));

    m_cbFilter.SetCurSel(sm_nSelectedFilter);

    m_blockUpdate = true;
    SetNumber(m_edtPercents, Helpers::RoundToInt(sm_dPercents));
    SetNumber(m_edtWidth,
              Helpers::RoundToInt(sm_dPercents * 0.01 * m_originalSize.cx));
    SetNumber(m_edtHeight,
              Helpers::RoundToInt(sm_dPercents * 0.01 * m_originalSize.cy));
    m_blockUpdate = false;

    m_dLastPercent = sm_dPercents;

    DarkMode::ApplyToDialog(m_hWnd);

    return TRUE;
}

LRESULT CResizeDlg::OnResizeAndClose(WORD /*wNotifyCode*/,
                                     WORD /*wID*/,
                                     HWND /*hWndCtl*/,
                                     BOOL& /*bHandled*/)
{
    sm_dPercents = m_dLastPercent;

    sm_nSelectedFilter = m_cbFilter.GetCurSel();
    switch (sm_nSelectedFilter)
    {
        case 0:
            m_eFilter = Resize_PointFilter;
            break;
        case 1:
            m_eFilter = Resize_NoAliasing;
            break;
        case 2:
            m_eFilter = Resize_SharpenLow;
            break;
        case 3:
            m_eFilter = Resize_SharpenMedium;
            break;
        default:
            m_eFilter = Resize_NoAliasing;
            break;
    }

    CSize newSize =
        CSize(ConvertToNumber(m_edtWidth), ConvertToNumber(m_edtHeight));
    if (!CheckValidSize(newSize))
    {
        ::MessageBox(
            m_hWnd,
            CNLS::GetString(
                L"The new size is too large - width or height is larger than "
                L"65535 or total number of pixels is too large!"),
            CNLS::GetString(L"Error"), MB_OK | MB_ICONERROR);
        return 0;
    }

    m_newSize = newSize;

    EndDialog(IDOK);
    return 0;
}

LRESULT CResizeDlg::OnCancel(WORD /*wNotifyCode*/,
                             WORD /*wID*/,
                             HWND /*hWndCtl*/,
                             BOOL& /*bHandled*/)
{
    EndDialog(IDCANCEL);
    return 0;
}

LRESULT CResizeDlg::OnPercentChanged(WORD /*wNotifyCode*/,
                                     WORD /*wID*/,
                                     HWND /*hWndCtl*/,
                                     BOOL& /*bHandled*/)
{
    if (m_blockUpdate)
    {
        return 0;
    }
    m_blockUpdate = true;
    m_dLastPercent = ConvertToNumber(m_edtPercents);
    SetNumber(m_edtWidth,
              Helpers::RoundToInt(m_dLastPercent * 0.01 * m_originalSize.cx));
    SetNumber(m_edtHeight,
              Helpers::RoundToInt(m_dLastPercent * 0.01 * m_originalSize.cy));
    m_blockUpdate = false;
    return 0;
}

LRESULT CResizeDlg::OnWidthChanged(WORD /*wNotifyCode*/,
                                   WORD /*wID*/,
                                   HWND /*hWndCtl*/,
                                   BOOL& /*bHandled*/)
{
    if (m_blockUpdate)
    {
        return 0;
    }
    m_blockUpdate = true;
    int nWidth = ConvertToNumber(m_edtWidth);
    m_dLastPercent = 100.0 * nWidth / m_originalSize.cx;
    SetNumber(m_edtPercents, Helpers::RoundToInt(m_dLastPercent));
    SetNumber(m_edtHeight,
              Helpers::RoundToInt(m_dLastPercent * 0.01 * m_originalSize.cy));
    m_blockUpdate = false;
    return 0;
}

LRESULT CResizeDlg::OnHeightChanged(WORD /*wNotifyCode*/,
                                    WORD /*wID*/,
                                    HWND /*hWndCtl*/,
                                    BOOL& /*bHandled*/)
{
    if (m_blockUpdate)
    {
        return 0;
    }
    m_blockUpdate = true;
    int nHeight = ConvertToNumber(m_edtHeight);
    m_dLastPercent = 100.0 * nHeight / m_originalSize.cy;
    SetNumber(m_edtPercents, Helpers::RoundToInt(m_dLastPercent));
    SetNumber(m_edtWidth,
              Helpers::RoundToInt(m_dLastPercent * 0.01 * m_originalSize.cx));
    m_blockUpdate = false;
    return 0;
}

int CResizeDlg::ConvertToNumber(CEdit& editControl)
{
    const int MAX_LEN = 16;
    WCHAR sPercents[MAX_LEN];
    editControl.GetWindowText(sPercents, MAX_LEN);
    int value = -1;
    swscanf_s(sPercents, L"%d", &value);
    return value;
}

void CResizeDlg::SetNumber(CEdit& editControl, int number)
{
    CString strNumber;
    if (number > 0)
    {
        strNumber.Format(L"%d", number);
    }
    editControl.SetWindowText(strNumber);
}

bool CResizeDlg::CheckValidSize(CSize size)
{
    if (size.cx <= 0 || size.cy <= 0)
    {
        return false;
    }
    if (((long long)size.cx) * size.cy > MAX_IMAGE_PIXELS)
    {
        return false;
    }
    if (size.cx > (LONG)MAX_IMAGE_DIMENSION ||
        size.cy > (LONG)MAX_IMAGE_DIMENSION)
    {
        return false;
    }
    return true;
}