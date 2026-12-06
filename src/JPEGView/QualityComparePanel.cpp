#include "stdafx.h"
#include "QualityComparePanel.h"
#include "HelpersGUI.h"
#include "SettingsProvider.h"
#include "KeyMap.h"
#include "NLS.h"
#include "resource.h"

static const int QC_PANEL_HEIGHT = 56;
static const int QC_PANEL_BORDER = 8;
static const int QC_PANEL_GAP = 5;
static const int QC_PANEL_PREFERRED_WIDTH = 660;
static const int QC_PANEL_MIN_WIDTH = 360;

static void FormatShortBytes(CString& sOut, __int64 nBytes)
{
    if (nBytes < 0)
    {
        sOut.Empty();
        return;
    }
    if (nBytes < 1024)
    {
        sOut.Format(L"%lld B", nBytes);
    }
    else if (nBytes < 1024LL * 1024LL)
    {
        sOut.Format(L"%.1f KB", (double)nBytes / 1024.0);
    }
    else
    {
        sOut.Format(L"%.2f MB", (double)nBytes / (1024.0 * 1024.0));
    }
}

CQualityComparePanel::CQualityComparePanel(
    HWND hWnd,
    INotifiyMouseCapture* pNotifyMouseCapture,
    CKeyMap* pKeyMap,
    DecisionMethod* pIsShowFileName,
    void* pContext)
    : CPanel(hWnd, pNotifyMouseCapture, true, false),
      m_pKeyMap(pKeyMap),
      m_pIsShowFileName(pIsShowFileName),
      m_pContext(pContext),
      m_clientRect(0, 0, 0, 0),
      m_panelRect(0, 0, 0, 0),
      m_row1TextRect(0, 0, 0, 0),
      m_row2TextRect(0, 0, 0, 0),
      m_eStatus(CS_Idle),
      m_eViewMode(CVM_Current),
      m_dScore(0.0),
      m_dComputeMs(0.0),
      m_badgeColor(RGB(255, 255, 255)),
      m_bHasBadge(false),
      m_bCanShowRef(false),
      m_bCanShowErrorMap(false)
{
    m_nHeight = HelpersGUI::ScaleToScreen(QC_PANEL_HEIGHT);
    m_nBorder = HelpersGUI::ScaleToScreen(QC_PANEL_BORDER);
    m_nGap = HelpersGUI::ScaleToScreen(QC_PANEL_GAP);
    m_nRow1Height = HelpersGUI::ScaleToScreen(22);
    m_nRow2Height = HelpersGUI::ScaleToScreen(22);

    CButtonCtrl* pCur = AddButton(ID_btnViewCurrent, CNLS::GetString(L"Cur"));
    pCur->SetTooltip(FormatTooltip(CNLS::GetString(L"Show current image"),
                                   IDM_COMPARE_VIEW_CURRENT));
    pCur->SetDimmingFactor(0.15f);

    CButtonCtrl* pRef = AddButton(ID_btnViewRef, CNLS::GetString(L"Ref"));
    pRef->SetTooltip(FormatTooltip(CNLS::GetString(L"Show reference image"),
                                   IDM_COMPARE_VIEW_REFERENCE));
    pRef->SetDimmingFactor(0.15f);

    CButtonCtrl* pSplit = AddButton(ID_btnViewSplit, CNLS::GetString(L"Split"));
    pSplit->SetTooltip(
        FormatTooltip(CNLS::GetString(L"Split wipe comparison (Ref | Cur)"),
                      IDM_COMPARE_VIEW_SPLIT));
    pSplit->SetDimmingFactor(0.15f);

    CButtonCtrl* pMap = AddButton(ID_btnViewErrorMap, CNLS::GetString(L"Map"));
    pMap->SetTooltip(
        FormatTooltip(CNLS::GetString(L"SSIMULACRA2 perceptual error map"),
                      IDM_COMPARE_VIEW_ERRORMAP));
    pMap->SetDimmingFactor(0.15f);

    CButtonCtrl* pPick = AddButton(ID_btnPickFile, CNLS::GetString(L"Pick..."));
    pPick->SetTooltip(FormatTooltip(
        CNLS::GetString(L"Compare with another file"), IDM_COMPARE_WITH_FILE));
    pPick->SetDimmingFactor(0.15f);

    CButtonCtrl* pCopy = AddUserPaintButton(
        ID_btnCopy,
        FormatTooltip(CNLS::GetString(L"Copy comparison result to clipboard"),
                      IDM_COMPARE_COPY_RESULT),
        &PaintCopyBtn, NULL, this);
    pCopy->SetDimmingFactor(0.15f);

    CButtonCtrl* pClose = AddUserPaintButton(
        ID_btnClose,
        FormatTooltip(CNLS::GetString(L"Exit quality comparison"),
                      IDM_COMPARE_CLEAR),
        &PaintCloseBtn, NULL, this);
    pClose->SetDimmingFactor(0.15f);
}

CQualityComparePanel::~CQualityComparePanel()
{
}

CString CQualityComparePanel::FormatTooltip(LPCWSTR sTooltip,
                                            int nCommand) const
{
    CString sResult(sTooltip);
    if (m_pKeyMap != NULL)
    {
        CString sShortcut = m_pKeyMap->GetKeyStringForCommand(nCommand);
        if (!sShortcut.IsEmpty())
        {
            sResult += L" (";
            sResult += sShortcut;
            sResult += L")";
        }
    }
    return sResult;
}

void CQualityComparePanel::UpdateReadout(ECompareStatus eStatus,
                                         ECompareViewMode eViewMode,
                                         double dScore,
                                         double dComputeMs,
                                         LPCWSTR sRefName,
                                         __int64 nRefBytes,
                                         CSize refSize,
                                         LPCWSTR sCurName,
                                         __int64 nCurBytes,
                                         CSize curSize,
                                         bool bCanShowRef,
                                         bool bCanShowErrorMap)
{
    m_eStatus = eStatus;
    m_eViewMode = eViewMode;
    m_dScore = dScore;
    m_dComputeMs = dComputeMs;
    m_bCanShowRef = bCanShowRef;
    m_bCanShowErrorMap = bCanShowErrorMap;
    m_bHasBadge = false;
    m_badgeColor = CSettingsProvider::This().ColorGUI();

    switch (eStatus)
    {
        case CS_LoadingRef:
            m_sPrimaryText =
                CNLS::GetString(L"SSIMULACRA2: Loading reference...");
            break;
        case CS_SameAsReference:
            m_sPrimaryText = L"SSIMULACRA2: 100.00";
            m_sBadgeText = CNLS::GetString(L"Reference");
            m_badgeColor = RGB(120, 200, 255);
            m_bHasBadge = true;
            break;
        case CS_Computing:
            m_sPrimaryText = CNLS::GetString(L"SSIMULACRA2: Computing...");
            break;
        case CS_Ready:
            m_sPrimaryText.Format(L"SSIMULACRA2: %.2f", dScore);
            m_sBadgeText = QualityCompare::GetScoreRatingText(dScore);
            m_badgeColor = QualityCompare::GetScoreRatingColor(dScore);
            m_bHasBadge = true;
            break;
        case CS_SizeMismatch:
            m_sPrimaryText.Format(
                L"%s (%dx%d vs %dx%d)",
                CNLS::GetString(L"SSIMULACRA2: Size mismatch"), refSize.cx,
                refSize.cy, curSize.cx, curSize.cy);
            m_badgeColor = RGB(255, 175, 95);
            break;
        case CS_TooSmall:
            m_sPrimaryText =
                CNLS::GetString(L"SSIMULACRA2: Image too small (< 8x8)");
            break;
        case CS_OutOfMemory:
            m_sPrimaryText = CNLS::GetString(L"SSIMULACRA2: Out of memory");
            break;
        case CS_LoadFailed:
            m_sPrimaryText =
                CNLS::GetString(L"SSIMULACRA2: Failed to load reference");
            break;
        default:
            m_sPrimaryText = L"SSIMULACRA2";
            break;
    }

    // Build Row 2 metadata: Ref: name (size) -> cur (size, delta)
    CString sRefBase = QualityCompare::ExtractFileNameOnly(sRefName);
    CString sCurBase = QualityCompare::ExtractFileNameOnly(sCurName);
    CString sRefSizeStr;
    FormatShortBytes(sRefSizeStr, nRefBytes);
    CString sCurDelta;
    QualityCompare::FormatSizeDelta(sCurDelta, nRefBytes, nCurBytes);

    if (eStatus == CS_SameAsReference)
    {
        if (!sRefSizeStr.IsEmpty())
        {
            m_sDetailText.Format(
                L"%s: %s (%s) — %s", CNLS::GetString(L"Ref"), (LPCWSTR)sRefBase,
                (LPCWSTR)sRefSizeStr,
                CNLS::GetString(L"browse to another image to compare"));
        }
        else
        {
            m_sDetailText.Format(
                L"%s: %s — %s", CNLS::GetString(L"Ref"), (LPCWSTR)sRefBase,
                CNLS::GetString(L"browse to another image to compare"));
        }
    }
    else
    {
        CString sRefPart = sRefBase;
        if (!sRefSizeStr.IsEmpty())
        {
            sRefPart += L" (";
            sRefPart += sRefSizeStr;
            sRefPart += L")";
        }
        CString sCurPart = sCurBase;
        if (!sCurDelta.IsEmpty())
        {
            sCurPart += L" (";
            sCurPart += sCurDelta;
            sCurPart += L")";
        }
        if (!sRefPart.IsEmpty() && !sCurPart.IsEmpty())
        {
            m_sDetailText.Format(L"%s: %s  ->  %s", CNLS::GetString(L"Ref"),
                                 (LPCWSTR)sRefPart, (LPCWSTR)sCurPart);
        }
        else if (!sRefPart.IsEmpty())
        {
            m_sDetailText.Format(L"%s: %s", CNLS::GetString(L"Ref"),
                                 (LPCWSTR)sRefPart);
        }
        else
        {
            m_sDetailText.Empty();
        }
    }

    GetBtnViewCurrent()->SetActive(eViewMode == CVM_Current);
    GetBtnViewRef()->SetActive(eViewMode == CVM_Reference);
    GetBtnViewSplit()->SetActive(eViewMode == CVM_Split);
    GetBtnViewErrorMap()->SetActive(eViewMode == CVM_ErrorMap);

    GetBtnViewRef()->SetShow(bCanShowRef, false);
    GetBtnViewSplit()->SetShow(bCanShowRef, false);
    GetBtnViewErrorMap()->SetShow(bCanShowErrorMap, false);
    GetBtnCopy()->SetShow(eStatus == CS_Ready || eStatus == CS_SameAsReference,
                          false);

    RequestRepositioning();
}

int CQualityComparePanel::GetTopOffset() const
{
    int nTop = HelpersGUI::ScaleToScreen(8);
    if (m_pIsShowFileName != NULL && m_pIsShowFileName(m_pContext))
    {
        nTop = HelpersGUI::ScaleToScreen(30);
    }
    return nTop;
}

CRect CQualityComparePanel::PanelRect()
{
    CRect clientRect;
    ::GetClientRect(m_hWnd, &clientRect);
    if (clientRect != m_clientRect)
    {
        m_clientRect = clientRect;
        RepositionAll();
    }
    return m_panelRect;
}

void CQualityComparePanel::RequestRepositioning()
{
    ::GetClientRect(m_hWnd, &m_clientRect);
    RepositionAll();
}

void CQualityComparePanel::RepositionAll()
{
    int nClientW = m_clientRect.Width();
    int nMargin = HelpersGUI::ScaleToScreen(16);
    int nPreferredW = HelpersGUI::ScaleToScreen(QC_PANEL_PREFERRED_WIDTH);
    int nMinW = HelpersGUI::ScaleToScreen(QC_PANEL_MIN_WIDTH);
    int nWidth =
        min(nPreferredW, max(min(nMinW, nClientW - 8), nClientW - 2 * nMargin));
    if (nWidth < 200)
    {
        nWidth = max(120, nClientW - 8);
    }

    int nLeft = (nClientW - nWidth) / 2;
    int nTop = GetTopOffset();
    m_panelRect = CRect(nLeft, nTop, nLeft + nWidth, nTop + m_nHeight);

    int nInnerLeft = m_panelRect.left + m_nBorder;
    int nInnerRight = m_panelRect.right - m_nBorder;
    int nRow1Top = m_panelRect.top + HelpersGUI::ScaleToScreen(5);
    int nRow1Bottom = nRow1Top + m_nRow1Height;
    int nRow2Top = nRow1Bottom + HelpersGUI::ScaleToScreen(3);
    int nRow2Bottom = m_panelRect.bottom - HelpersGUI::ScaleToScreen(5);

    // Row 1 right-aligned icon buttons: [Copy] [Close]
    int nIconBtnSize = HelpersGUI::ScaleToScreen(20);
    int nBtnY1 = nRow1Top + (m_nRow1Height - nIconBtnSize) / 2;
    int nRightCursor = nInnerRight;

    CButtonCtrl* pClose = GetBtnClose();
    pClose->SetPosition(CRect(nRightCursor - nIconBtnSize, nBtnY1, nRightCursor,
                              nBtnY1 + nIconBtnSize));
    nRightCursor -= nIconBtnSize + m_nGap;

    CButtonCtrl* pCopy = GetBtnCopy();
    if (pCopy->IsShown())
    {
        pCopy->SetPosition(CRect(nRightCursor - nIconBtnSize, nBtnY1,
                                 nRightCursor, nBtnY1 + nIconBtnSize));
        nRightCursor -= nIconBtnSize + m_nGap;
    }

    m_row1TextRect =
        CRect(nInnerLeft, nRow1Top, max(nInnerLeft, nRightCursor), nRow1Bottom);

    // Row 2 right-aligned view buttons: [Cur] [Ref] [Split] [Map] [Pick...]
    int nBtnH = HelpersGUI::ScaleToScreen(20);
    int nBtnY2 = nRow2Top + max(0, (nRow2Bottom - nRow2Top - nBtnH) / 2);
    int nRow2Right = nInnerRight;
    int nPadX = HelpersGUI::ScaleToScreen(12);

    CButtonCtrl* pRow2Btns[] = {GetBtnPickFile(), GetBtnViewErrorMap(),
                                GetBtnViewSplit(), GetBtnViewRef(),
                                GetBtnViewCurrent()};
    for (int i = 0; i < 5; ++i)
    {
        CButtonCtrl* pBtn = pRow2Btns[i];
        if (!pBtn->IsShown())
        {
            pBtn->SetPosition(CRect(0, 0, 0, 0));
            continue;
        }
        int nBtnW = max(HelpersGUI::ScaleToScreen(34),
                        pBtn->GetTextLabelWidth() + nPadX);
        pBtn->SetPosition(
            CRect(nRow2Right - nBtnW, nBtnY2, nRow2Right, nBtnY2 + nBtnH));
        nRow2Right -= nBtnW + m_nGap;
    }

    m_row2TextRect = CRect(nInnerLeft, nRow2Top,
                           max(nInnerLeft, nRow2Right - m_nGap), nRow2Bottom);
}

void CQualityComparePanel::DrawBorderedText(CDC& dc,
                                            LPCWSTR sText,
                                            const CRect& rect,
                                            COLORREF color,
                                            UINT nFlags) const
{
    if (rect.Width() <= 4 || sText == NULL || sText[0] == 0)
    {
        return;
    }
    CRect rShadow = rect;
    dc.SetTextColor(RGB(0, 0, 0));
    rShadow.OffsetRect(1, 1);
    dc.DrawText(sText, -1, &rShadow, nFlags);
    rShadow.OffsetRect(-2, 0);
    dc.DrawText(sText, -1, &rShadow, nFlags);
    rShadow.OffsetRect(0, -2);
    dc.DrawText(sText, -1, &rShadow, nFlags);
    rShadow.OffsetRect(2, 0);
    dc.DrawText(sText, -1, &rShadow, nFlags);

    CRect rMain = rect;
    dc.SetTextColor(color);
    dc.DrawText(sText, -1, &rMain, nFlags);
}

void CQualityComparePanel::OnPaint(CDC& dc, const CPoint& offset)
{
    // Paint standard framed panel + buttons
    CPanel::OnPaint(dc, offset);

    int nSaved = dc.SaveDC();
    dc.SetBkMode(TRANSPARENT);
    HelpersGUI::SelectDefaultSystemFont(dc);

    // Paint Row 1: Score + optional colored quality tier badge
    CRect r1 = m_row1TextRect;
    r1.OffsetRect(offset);
    if (r1.Width() > 10)
    {
        COLORREF scoreColor =
            m_bHasBadge ? m_badgeColor : CSettingsProvider::This().ColorGUI();
        if (m_eStatus == CS_SizeMismatch || m_eStatus == CS_LoadFailed ||
            m_eStatus == CS_OutOfMemory)
        {
            scoreColor = RGB(255, 175, 95);
        }

        CSize textSz(0, 0);
        ::GetTextExtentPoint32W(dc, m_sPrimaryText, m_sPrimaryText.GetLength(),
                                &textSz);

        DrawBorderedText(dc, m_sPrimaryText, r1, scoreColor,
                         DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX |
                             DT_END_ELLIPSIS);

        if (m_bHasBadge && !m_sBadgeText.IsEmpty())
        {
            int nBadgeLeft =
                r1.left + textSz.cx + HelpersGUI::ScaleToScreen(10);
            CSize badgeSz(0, 0);
            ::GetTextExtentPoint32W(dc, m_sBadgeText, m_sBadgeText.GetLength(),
                                    &badgeSz);
            int nBadgePadX = HelpersGUI::ScaleToScreen(6);
            int nBadgeW = badgeSz.cx + 2 * nBadgePadX;
            int nBadgeH = HelpersGUI::ScaleToScreen(17);
            int nBadgeTop = r1.top + (r1.Height() - nBadgeH) / 2;
            if (nBadgeLeft + nBadgeW <= r1.right)
            {
                CRect badgeRect(nBadgeLeft, nBadgeTop, nBadgeLeft + nBadgeW,
                                nBadgeTop + nBadgeH);
                CPen pen;
                pen.CreatePen(PS_SOLID, 1, m_badgeColor);
                HPEN hOldPen = dc.SelectPen(pen);
                HBRUSH hOldBrush =
                    dc.SelectBrush((HBRUSH)::GetStockObject(NULL_BRUSH));
                dc.Rectangle(&badgeRect);
                dc.SelectBrush(hOldBrush);
                dc.SelectPen(hOldPen);

                DrawBorderedText(
                    dc, m_sBadgeText, badgeRect, m_badgeColor,
                    DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

                // Show compute time subtly after badge if ready
                if (m_eStatus == CS_Ready && m_dComputeMs > 0.0)
                {
                    CString sTime;
                    sTime.Format(L"%.0f ms", m_dComputeMs);
                    CRect timeRect(
                        badgeRect.right + HelpersGUI::ScaleToScreen(8), r1.top,
                        r1.right, r1.bottom);
                    if (timeRect.Width() >= HelpersGUI::ScaleToScreen(40))
                    {
                        DrawBorderedText(
                            dc, sTime, timeRect, RGB(185, 185, 185),
                            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                    }
                }
            }
        }
    }

    // Paint Row 2: Reference -> Current summary
    CRect r2 = m_row2TextRect;
    r2.OffsetRect(offset);
    if (r2.Width() > 20 && !m_sDetailText.IsEmpty())
    {
        DrawBorderedText(dc, m_sDetailText, r2, RGB(215, 215, 215),
                         DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX |
                             DT_END_ELLIPSIS);
    }

    dc.RestoreDC(nSaved);
}

void CQualityComparePanel::PaintCloseBtn(void* /*pContext*/,
                                         const CRect& rect,
                                         CDC& dc)
{
    int nPad = max(4, rect.Width() / 4);
    int nL = rect.left + nPad;
    int nT = rect.top + nPad;
    int nR = rect.right - nPad - 1;
    int nB = rect.bottom - nPad - 1;
    dc.MoveTo(nL, nT);
    dc.LineTo(nR + 1, nB + 1);
    dc.MoveTo(nR, nT);
    dc.LineTo(nL - 1, nB + 1);
}

void CQualityComparePanel::PaintCopyBtn(void* /*pContext*/,
                                        const CRect& rect,
                                        CDC& dc)
{
    // Draw a crisp two-overlapping-sheets clipboard/copy icon
    int nW = rect.Width();
    int nH = rect.Height();
    int nPad = max(3, nW / 5);
    int nOff = max(2, nW / 6);

    CRect backRect(rect.left + nPad + nOff, rect.top + nPad, rect.right - nPad,
                   rect.bottom - nPad - nOff);
    CRect frontRect(rect.left + nPad, rect.top + nPad + nOff,
                    rect.right - nPad - nOff, rect.bottom - nPad);

    // Back sheet top and right edges
    dc.MoveTo(backRect.left, frontRect.top);
    dc.LineTo(backRect.left, backRect.top);
    dc.LineTo(backRect.right, backRect.top);
    dc.LineTo(backRect.right, backRect.bottom);
    dc.LineTo(frontRect.right, backRect.bottom);

    // Front sheet rectangle
    dc.MoveTo(frontRect.left, frontRect.top);
    dc.LineTo(frontRect.right, frontRect.top);
    dc.LineTo(frontRect.right, frontRect.bottom);
    dc.LineTo(frontRect.left, frontRect.bottom);
    dc.LineTo(frontRect.left, frontRect.top);
    (void)nH;
}
