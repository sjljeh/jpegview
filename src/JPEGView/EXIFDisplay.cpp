#include "stdafx.h"
#include "EXIFDisplay.h"
#include "Helpers.h"
#include "HelpersGUI.h"
#include "HistogramCorr.h"
#include "NLS.h"
#include <math.h>

#define BUTTON_SIZE 18
#define HISTOGRAM_HEIGHT 50
#define MAX_WIDTH 340
#define MAX_VALUE_WIDTH 280
#define PREFIX_GAP 10

static LPWSTR CopyStrAlloc(LPCWSTR str)
{
    if (str == NULL)
    {
        return NULL;
    }
    int nLen = (int)wcslen(str);
    WCHAR* pNewStr = new WCHAR[nLen + 1];
    wcscpy_s(pNewStr, nLen + 1, str);
    return pNewStr;
}

static CRect InflateRect(const CRect& rect, float fAmount)
{
    CRect r(rect);
    int nAmount = (int)(fAmount * r.Width());
    r.InflateRect(-nAmount, -nAmount);
    return r;
}

CEXIFDisplay::CEXIFDisplay(HWND hWnd, INotifiyMouseCapture* pNotifyMouseCapture)
    : CPanel(hWnd, pNotifyMouseCapture, true, true)
{
    m_bShowHistogram = false;
    m_nGap = (int)(m_fDPIScale * 10);
    m_nTab1 = 0;
    m_nLineHeight = 0;
    m_nTitleHeight = 0;
    m_pos = CPoint(0, 0);
    m_size = CSize(0, 0);
    m_sPrefix = NULL;
    m_sTitle = NULL;
    m_sComment = NULL;
    m_nCommentHeight = 0;
    m_nVisibleLines = 0;
    m_hTitleFont = 0;
    m_nNoHistogramSize = CSize(0, 0);
    m_pHistogram = NULL;

    AddUserPaintButton(ID_btnShowHideHistogram, &ShowHistogramTooltip,
                       &PaintShowHistogramBtn, NULL, this, this);
    AddUserPaintButton(ID_btnClose, CNLS::GetString(L"Close"), &PaintCloseBtn,
                       NULL, this, this);
    CURLCtrl* pLinkLocation = AddURL(ID_urlLocation, L"", L"", false);
    pLinkLocation->SetTooltip(CNLS::GetString(L"Open GPS location on map"));
    pLinkLocation->SetShow(false, false);
}

CEXIFDisplay::~CEXIFDisplay()
{
    ClearTexts();
    if (m_hTitleFont != 0)
    {
        ::DeleteObject(m_hTitleFont);
    }
}

void CEXIFDisplay::ClearTexts()
{
    delete[] m_sPrefix;
    m_sPrefix = NULL;
    delete[] m_sTitle;
    m_sTitle = NULL;
    delete[] m_sComment;
    m_sComment = NULL;
    m_nCommentHeight = 0;
    m_nVisibleLines = 0;
    m_nPrefixLength = 0;
    m_nTitleWidth = 0;
    std::list<TextLine>::iterator iter;
    for (iter = m_lines.begin(); iter != m_lines.end(); iter++)
    {
        delete[] iter->Desc;
        delete[] iter->Value;
    }
    m_lines.clear();

    CUICtrl* pLinkLocation = GetControl(CEXIFDisplay::ID_urlLocation);
    pLinkLocation->SetShow(false, false);

    RequestRepositioning();
}

void CEXIFDisplay::AddTitle(LPCWSTR sTitle)
{
    delete[] m_sTitle;
    m_sTitle = CopyStrAlloc(sTitle);
}

void CEXIFDisplay::AddPrefix(LPCWSTR sPrefix)
{
    delete[] m_sPrefix;
    m_sPrefix = CopyStrAlloc(sPrefix);
}

void CEXIFDisplay::SetComment(LPCWSTR sComment)
{
    delete[] m_sComment;
    CString s(sComment);
    s.TrimLeft();
    s.TrimRight();
    m_sComment = (s.GetLength() == 0) ? NULL : CopyStrAlloc(s);
}

void CEXIFDisplay::SetGPSLocation(LPCWSTR sLocation, LPCWSTR sURL)
{
    CURLCtrl* pLinkLocation =
        GetControl<CURLCtrl*>(CEXIFDisplay::ID_urlLocation);
    pLinkLocation->SetText(sLocation);
    pLinkLocation->SetURL(sURL);
    pLinkLocation->SetShow(true, false);
}

void CEXIFDisplay::AddLine(LPCWSTR sDescription,
                           LPCWSTR sValue,
                           bool valueIsURL)
{
    m_lines.push_back(
        TextLine(CopyStrAlloc(sDescription), CopyStrAlloc(sValue), valueIsURL));
}

void CEXIFDisplay::AddLine(LPCWSTR sDescription, double dValue, int nDigits)
{
    WCHAR buffFormat[8];
    swprintf_s(buffFormat, 8, L"%%.%df", nDigits);
    WCHAR buff[32];
    swprintf_s(buff, 32, buffFormat, dValue);
    AddLine(sDescription, buff);
}

void CEXIFDisplay::AddLine(LPCWSTR sDescription, int nValue)
{
    WCHAR buff[32];
    swprintf_s(buff, 32, L"%d", nValue);
    AddLine(sDescription, buff);
}

void CEXIFDisplay::AddLine(LPCWSTR sDescription, const SYSTEMTIME& time)
{
    CString sTime = Helpers::SystemTimeToString(time);
    AddLine(sDescription, sTime);
}

void CEXIFDisplay::AddLine(LPCWSTR sDescription, const FILETIME& time)
{
    SYSTEMTIME systemTime;
    ::FileTimeToSystemTime(&time, &systemTime);
    TIME_ZONE_INFORMATION tzi;
    ::GetTimeZoneInformation(&tzi);
    ::SystemTimeToTzSpecificLocalTime(&tzi, &systemTime, &systemTime);
    AddLine(sDescription, systemTime);
}

void CEXIFDisplay::AddLine(LPCWSTR sDescription, const Rational& number)
{
    if (number.Denominator == 1)
    {
        AddLine(sDescription, number.Numerator);
    }
    else if (number.Numerator > 9)
    {
        WCHAR buff[32];
        if (number.Numerator * 3 < number.Denominator)
        {
            swprintf_s(buff, 32, L"1/%d",
                       number.Denominator / number.Numerator);
        }
        else
        {
            swprintf_s(buff, 32, L"%.2f",
                       double(number.Numerator) / number.Denominator);
        }
        AddLine(sDescription, buff);
    }
    else
    {
        WCHAR buff[32];
        swprintf_s(buff, 32, L"%d/%d", number.Numerator, number.Denominator);
        AddLine(sDescription, buff);
    }
}

CRect CEXIFDisplay::PanelRect()
{
    if (m_nLineHeight == 0)
    {
        CClientDC dc(m_hWnd);
        HFONT hOldFont = (HFONT)::GetCurrentObject(dc, OBJ_FONT);
        HelpersGUI::SelectDefaultGUIFont(dc);
        if (m_hTitleFont == 0)
        {
            m_hTitleFont = HelpersGUI::CreateBoldFontOfSelectedFont(dc);
        }

        if (m_hTitleFont != 0)
        {
            ::SelectObject(dc, m_hTitleFont);
        }

        m_titleIsSingleLine = true;
        m_nTitleHeight = 0;
        m_nPrefixLength = 0;
        m_nTitleWidth = 0;
        int nTitleLength = 0;
        int nMaxLength1 = 0, nMaxLength2 = 0;
        CSize size;
        if (m_sPrefix != NULL)
        {
            ::GetTextExtentPoint32(dc, m_sPrefix, (int)wcslen(m_sPrefix),
                                   &size);
            nTitleLength = m_nPrefixLength = size.cx;
            m_nTitleHeight = size.cy + HelpersGUI::ScaleToScreen(9);
        }
        if (m_sTitle != NULL)
        {
            ::GetTextExtentPoint32(dc, m_sTitle, (int)wcslen(m_sTitle), &size);
            if (size.cx > HelpersGUI::ScaleToScreen(MAX_WIDTH))
            {
                m_titleIsSingleLine = false;
                CRect rectTitle(0, 0, HelpersGUI::ScaleToScreen(MAX_WIDTH),
                                HelpersGUI::ScaleToScreen(2));
                ::DrawText(dc, m_sTitle, (int)wcslen(m_sTitle), &rectTitle,
                           DT_CALCRECT | DT_NOPREFIX | DT_WORDBREAK |
                               DT_WORD_ELLIPSIS);
                m_nTitleWidth = rectTitle.Width();
                nTitleLength += m_nTitleWidth;
                m_nTitleHeight =
                    max(m_nTitleHeight,
                        rectTitle.Height() + HelpersGUI::ScaleToScreen(9));
            }
            else
            {
                m_nTitleWidth = size.cx;
                nTitleLength += m_nTitleWidth;
                m_nTitleHeight =
                    max(m_nTitleHeight, size.cy + HelpersGUI::ScaleToScreen(9));
            }
            int nGap = HelpersGUI::ScaleToScreen(PREFIX_GAP);
            m_nPrefixLength += nGap;
            nTitleLength += nGap;
        }

        HelpersGUI::SelectDefaultGUIFont(dc);

        int nMaxValueWidth = HelpersGUI::ScaleToScreen(MAX_VALUE_WIDTH);
        std::list<TextLine>::iterator iter;
        for (iter = m_lines.begin(); iter != m_lines.end(); iter++)
        {
            if (iter->Desc != NULL)
            {
                ::GetTextExtentPoint32(dc, iter->Desc, (int)wcslen(iter->Desc),
                                       &size);
                m_nLineHeight = max(m_nLineHeight, size.cy);
                nMaxLength1 = max(nMaxLength1, size.cx);
            }
            if (iter->Value != NULL)
            {
                ::GetTextExtentPoint32(dc, iter->Value,
                                       (int)wcslen(iter->Value), &size);
                m_nLineHeight = max(m_nLineHeight, size.cy);
                nMaxLength2 = max(nMaxLength2, min(size.cx, nMaxValueWidth));
            }
        }

        int nExpansionX = 0;
        int nExpansionY = 0;
        if (m_bShowHistogram)
        {
            nExpansionY = HelpersGUI::ScaleToScreen(HISTOGRAM_HEIGHT) + m_nGap;
        }

        CRect clientRect(0, 0, 0, 0);
        ::GetClientRect(m_hWnd, &clientRect);

        int nPreliminaryWidth =
            max(nTitleLength, nMaxLength1 + nMaxLength2 + m_nGap) + m_nGap * 2;
        if (clientRect.Width() > 0)
        {
            int nMaxPanelWidth = max(HelpersGUI::ScaleToScreen(240),
                                     clientRect.Width() - m_pos.x - m_nGap);
            nPreliminaryWidth = min(nPreliminaryWidth, nMaxPanelWidth);
        }

        m_nCommentHeight = 0;
        if (m_sComment != NULL)
        {
            CRect rectComment(0, 0, max(1, nPreliminaryWidth - m_nGap * 2),
                              HelpersGUI::ScaleToScreen(200));
            ::DrawText(
                dc, m_sComment, (int)wcslen(m_sComment), &rectComment,
                DT_CALCRECT | DT_NOPREFIX | DT_WORDBREAK | DT_WORD_ELLIPSIS);
            m_nCommentHeight = min(3 * m_nLineHeight, rectComment.Height());
        }

        int nCommentExtraY =
            (m_sComment != NULL) ? ((m_nGap >> 1) + m_nCommentHeight) : 0;
        int nBaseHeight =
            m_nTitleHeight + m_nGap * 2 + nExpansionY + nCommentExtraY;
        m_nVisibleLines = (int)m_lines.size();
        if (clientRect.Height() > 0 && m_nLineHeight > 0 && m_nVisibleLines > 0)
        {
            int nAvailHeight = clientRect.bottom - m_pos.y - m_nGap;
            if (nAvailHeight > nBaseHeight)
            {
                int nMaxLines =
                    max(1, (nAvailHeight - nBaseHeight) / m_nLineHeight);
                if (m_nVisibleLines > nMaxLines)
                {
                    m_nVisibleLines = nMaxLines;
                }
            }
            else if (nAvailHeight > 0)
            {
                m_nVisibleLines = min(m_nVisibleLines, 3);
            }
        }

        int nLen1 = 0;
        int nLen2 = 0;
        int nIdx = 0;
        for (iter = m_lines.begin();
             iter != m_lines.end() && nIdx < m_nVisibleLines; iter++, nIdx++)
        {
            nLen2 = nLen1;
            nLen1 = 0;
            if (iter->Value != NULL)
            {
                ::GetTextExtentPoint32(dc, iter->Value,
                                       (int)wcslen(iter->Value), &size);
                nLen1 = min(size.cx, nMaxValueWidth);
            }
        }

        int nButtonWidth = (int)(m_fDPIScale * BUTTON_SIZE);
        bool bNeedsExpansionForButton =
            (nMaxLength2 - max(nLen1, nLen2)) < nButtonWidth + m_nGap;
        int nNeededWidthNoBorders =
            max(nTitleLength, nMaxLength1 + nMaxLength2 + m_nGap) +
            (bNeedsExpansionForButton ? m_nGap + nButtonWidth : 0);
        if (m_bShowHistogram)
        {
            nExpansionX =
                max(0, HelpersGUI::ScaleToScreen(256) - nNeededWidthNoBorders);
        }

        int nFinalWidth = nNeededWidthNoBorders + m_nGap * 2 + nExpansionX;
        if (clientRect.Width() > 0)
        {
            int nMaxPanelWidth = max(HelpersGUI::ScaleToScreen(240),
                                     clientRect.Width() - m_pos.x - m_nGap);
            nFinalWidth = min(nFinalWidth, nMaxPanelWidth);
        }

        m_size = CSize(nFinalWidth,
                       m_nTitleHeight + m_nVisibleLines * m_nLineHeight +
                           m_nGap * 2 + nExpansionY + nCommentExtraY);

        m_nNoHistogramSize =
            CSize(m_size.cx - nExpansionX, m_size.cy - nExpansionY);
        m_nTab1 = nMaxLength1 + m_nGap;
        ::SelectObject(dc, hOldFont);
    }
    return CRect(m_pos, m_size);
}

void CEXIFDisplay::RequestRepositioning()
{
    m_nLineHeight = 0;
}

void CEXIFDisplay::OnPaint(CDC& dc, const CPoint& offset)
{
    CURLCtrl* pLinkLocation =
        GetControl<CURLCtrl*>(CEXIFDisplay::ID_urlLocation);
    bool isLinkLocationShown = pLinkLocation->IsShown();
    pLinkLocation->SetShow(false, false);

    CPanel::OnPaint(dc, offset);

    int nX = m_pos.x + offset.x;
    int nY = m_pos.y + offset.y;

    if (m_hTitleFont != 0)
    {
        ::SelectObject(dc, m_hTitleFont);
    }
    ::SetBkMode(dc, TRANSPARENT);
    ::SetTextColor(dc, RGB(255, 255, 255));
    if (m_sPrefix != NULL)
    {
        ::TextOut(dc, nX + m_nGap, nY + m_nGap, m_sPrefix,
                  (int)wcslen(m_sPrefix));
    }
    if (m_sTitle != NULL)
    {
        int nXStart = nX + m_nGap + m_nPrefixLength;
        if (m_titleIsSingleLine)
        {
            ::TextOut(dc, nXStart, nY + m_nGap, m_sTitle,
                      (int)wcslen(m_sTitle));
        }
        else
        {
            CRect rectTitle(nXStart, nY + m_nGap, nXStart + m_nTitleWidth,
                            nY + m_nGap + m_nTitleHeight);
            ::DrawText(dc, m_sTitle, (int)wcslen(m_sTitle), &rectTitle,
                       DT_NOPREFIX | DT_WORDBREAK | DT_WORD_ELLIPSIS);
        }
    }

    ::SetTextColor(dc, RGB(243, 242, 231));
    HelpersGUI::SelectDefaultGUIFont(dc);

    int nRunningY = nY + m_nTitleHeight + m_nGap;

    if (m_sComment != NULL)
    {
        CRect rectComment(nX + m_nGap, nRunningY, nX + m_size.cx - m_nGap,
                          nRunningY + m_nCommentHeight);
        ::DrawText(dc, m_sComment, (int)wcslen(m_sComment), &rectComment,
                   DT_NOPREFIX | DT_WORDBREAK | DT_WORD_ELLIPSIS);
        nRunningY += m_nCommentHeight;
        nRunningY += m_nGap >> 1;
    }

    int nValueLeft = nX + m_nGap + m_nTab1;
    int nButtonWidth = (int)(m_fDPIScale * BUTTON_SIZE);
    int nTotalLines = (int)m_lines.size();
    bool bTruncated = nTotalLines > m_nVisibleLines;
    int nLineIdx = 0;

    std::list<TextLine>::iterator iter;
    for (iter = m_lines.begin();
         iter != m_lines.end() && nLineIdx < m_nVisibleLines;
         iter++, nLineIdx++)
    {
        if (bTruncated && nLineIdx == m_nVisibleLines - 1)
        {
            ::SetTextColor(dc, RGB(195, 195, 185));
            ::TextOut(dc, nX + m_nGap, nRunningY, L"...", 3);
            nRunningY += m_nLineHeight;
            break;
        }
        int nValueRight = nX + m_size.cx - m_nGap;
        if (nLineIdx >= m_nVisibleLines - 2)
        {
            int nBtnLeft = nX + m_nNoHistogramSize.cx - m_nGap - nButtonWidth -
                           (m_nGap >> 1);
            nValueRight = min(nValueRight, nBtnLeft);
        }
        if (iter->Desc != NULL)
        {
            ::SetTextColor(dc, RGB(195, 195, 185));
            ::TextOut(dc, nX + m_nGap, nRunningY, iter->Desc,
                      (int)wcslen(iter->Desc));
        }
        if (iter->Value != NULL)
        {
            int nAvailValWidth = max(0, nValueRight - nValueLeft);
            if (iter->ValueIsURL)
            {
                CSize linkSize = pLinkLocation->GetMinSize();
                linkSize.cx = min(linkSize.cx, nAvailValWidth);
                linkSize.cy = max(linkSize.cy, m_nLineHeight);
                pLinkLocation->SetShow(isLinkLocationShown, false);
                pLinkLocation->SetPosition(
                    CRect(CPoint(nValueLeft - offset.x, nRunningY - offset.y),
                          linkSize));
                if (isLinkLocationShown)
                {
                    pLinkLocation->OnPaint(dc, offset);
                }
                ::SetTextColor(dc, RGB(248, 248, 242));
                HelpersGUI::SelectDefaultGUIFont(dc);
            }
            else if (nAvailValWidth > 0)
            {
                ::SetTextColor(dc, RGB(248, 248, 242));
                CRect rectValue(nValueLeft, nRunningY, nValueRight,
                                nRunningY + m_nLineHeight);
                ::DrawText(
                    dc, iter->Value, (int)wcslen(iter->Value), &rectValue,
                    DT_SINGLELINE | DT_LEFT | DT_NOPREFIX | DT_END_ELLIPSIS);
            }
        }
        nRunningY += m_nLineHeight;
    }

    if (m_bShowHistogram)
    {
        ::SelectObject(dc, ::GetStockObject(WHITE_PEN));
        int nHistogramYBase = nY + m_size.cy - m_nGap;
        int nHistogramXBase =
            nX + (m_size.cx - HelpersGUI::ScaleToScreen(256)) / 2;
        dc.MoveTo(nHistogramXBase, nHistogramYBase);
        dc.LineTo(nHistogramXBase + HelpersGUI::ScaleToScreen(256),
                  nHistogramYBase);
        if (m_pHistogram != NULL)
        {
            PaintHistogram(dc, nHistogramXBase, nHistogramYBase);
        }
    }
}

void CEXIFDisplay::PaintHistogram(CDC& dc, int nXStart, int nYBaseLine)
{
    const int* pChannelGrey = m_pHistogram->GetChannelGrey();
    int nMaxValue = 0;
    for (int i = 0; i < 256; i++)
    {
        nMaxValue = max(pChannelGrey[i], nMaxValue);
    }
    double dScaling = (nMaxValue == 0)
                          ? 0.0f
                          : HelpersGUI::ScaleToScreen(HISTOGRAM_HEIGHT) /
                                sqrt((double)nMaxValue);

    HPEN hPen = ::CreatePen(PS_SOLID, 1, RGB(190, 190, 170));
    HGDIOBJ hOldPen = ::SelectObject(dc, hPen);
    int length = HelpersGUI::ScaleToScreen(256);
    float reductionFactor = 256.0f / length;
    for (int i = 0; i < length; i++)
    {
        int nLineHeight =
            (int)(sqrt((double)pChannelGrey[(int)(i * reductionFactor)]) *
                      dScaling +
                  0.5);
        dc.MoveTo(nXStart + i, nYBaseLine - nLineHeight);
        dc.LineTo(nXStart + i, nYBaseLine);
    }
    ::SelectObject(dc, hOldPen);
    ::DeleteObject(hPen);
}

void CEXIFDisplay::RepositionAll()
{
    CRect panelRect = PanelRect();

    CUICtrl* pButton = GetControl(ID_btnShowHideHistogram);
    if (pButton != NULL)
    {
        int nButtonSize = (int)(m_fDPIScale * BUTTON_SIZE);
        pButton->SetPosition(CRect(
            CPoint(
                panelRect.left + m_nNoHistogramSize.cx - m_nGap - nButtonSize,
                panelRect.top + m_nNoHistogramSize.cy - m_nGap - nButtonSize),
            CSize(nButtonSize, nButtonSize)));
    }
    CUICtrl* pButtonClose = GetControl(ID_btnClose);
    if (pButtonClose != NULL)
    {
        int nButtonSize = (int)(m_fDPIScale * BUTTON_SIZE * 0.9f);
        pButtonClose->SetPosition(
            CRect(CPoint(panelRect.right - nButtonSize, panelRect.top),
                  CSize(nButtonSize, nButtonSize)));
    }
}

static void PaintShowHistogramBtnOnePass(CDC& dc,
                                         const CRect& r,
                                         bool bArrowDown)
{
    CPoint p1(r.left + 1, r.top + 1);
    CPoint p2(r.right, r.top);
    int nMiddleX = (r.left + r.right) / 2;
    CPoint p3(nMiddleX, r.top + (r.right - r.left) / 2);
    if (bArrowDown)
    {
        dc.MoveTo(CPoint(p1.x, p3.y));
        dc.LineTo(CPoint(p3.x, p1.y));
        dc.MoveTo(CPoint(p3.x, p1.y));
        dc.LineTo(CPoint(p2.x, p3.y + 1));
    }
    else
    {
        dc.MoveTo(p1);
        dc.LineTo(p3);
        dc.MoveTo(p3);
        dc.LineTo(p2);
    }
}

void CEXIFDisplay::PaintShowHistogramBtn(void* pContext,
                                         const CRect& rect,
                                         CDC& dc)
{
    CEXIFDisplay* pThis = (CEXIFDisplay*)pContext;
    CRect r = InflateRect(rect, 0.3f);
    r.OffsetRect(CPoint(0, 1));
    PaintShowHistogramBtnOnePass(dc, r, pThis->GetShowHistogram());
    if (HelpersGUI::ScreenScaling >= 2)
    {
        r.OffsetRect(0, 1);
        PaintShowHistogramBtnOnePass(dc, r, pThis->GetShowHistogram());
    }
}

static void PaintCloseBtnOnePass(CDC& dc, const CRect& r)
{
    CPoint p1(r.left + 1, r.top + 1);
    dc.MoveTo(p1);
    CPoint p2(r.right, r.bottom);
    dc.LineTo(p2);
    CPoint p3(r.right - 1, r.top + 1);
    dc.MoveTo(p3);
    CPoint p4(r.left, r.bottom);
    dc.LineTo(p4);
}

void CEXIFDisplay::PaintCloseBtn(void* /*pContext*/, const CRect& rect, CDC& dc)
{
    CRect r = Helpers::InflateRect(rect, 0.25f);
    PaintCloseBtnOnePass(dc, r);
    if (HelpersGUI::ScreenScaling >= 2)
    {
        r.OffsetRect(0, 1);
        PaintCloseBtnOnePass(dc, r);
    }
}

LPCWSTR CEXIFDisplay::ShowHistogramTooltip(void* pContext)
{
    CEXIFDisplay* pThis = (CEXIFDisplay*)pContext;
    if (pThis->GetShowHistogram())
    {
        return CNLS::GetString(L"Hide histogram");
    }
    else
    {
        return CNLS::GetString(L"Show histogram");
    }
}
