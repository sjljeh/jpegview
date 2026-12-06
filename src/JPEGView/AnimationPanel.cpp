#include "stdafx.h"
#include "AnimationPanel.h"
#include "Helpers.h"
#include "HelpersGUI.h"
#include "SettingsProvider.h"
#include "NLS.h"
#include "KeyMap.h"
#include "resource.h"

static const int ANIM_PANEL_HEIGHT = 36;
static const int ANIM_PANEL_BORDER = 6;
static const int ANIM_PANEL_GAP = 4;
static const int ANIM_PANEL_SECTION_GAP = 10;
static const int ANIM_PANEL_VERTICAL_GAP = 6;
static const int ANIM_SCRUBBER_DEFAULT_WIDTH = 180;
static const int ANIM_SCRUBBER_MIN_WIDTH = 60;

/////////////////////////////////////////////////////////////////////////////////////////////
// CFrameScrubberCtrl
/////////////////////////////////////////////////////////////////////////////////////////////

CFrameScrubberCtrl::CFrameScrubberCtrl(CPanel* pPanel,
                                       int nPreferredWidth,
                                       FrameScrubHandler* pScrubHandler,
                                       void* pContext)
    : CUICtrl(pPanel)
{
    m_nPreferredWidth = max(20, nPreferredWidth);
    m_nCurrentFrame = 0;
    m_nTotalFrames = 1;
    m_nLastScrubFrame = -1;
    m_bDragging = false;
    m_pScrubHandler = pScrubHandler;
    m_pContext = pContext;
}

void CFrameScrubberCtrl::SetFrameState(int nCurrentFrame, int nTotalFrames)
{
    m_nTotalFrames = max(1, nTotalFrames);
    m_nCurrentFrame = max(0, min(m_nTotalFrames - 1, nCurrentFrame));
}

void CFrameScrubberCtrl::SetPreferredWidth(int nWidth)
{
    m_nPreferredWidth = max(20, nWidth);
}

void CFrameScrubberCtrl::CancelDrag()
{
    if (m_bDragging)
    {
        m_bDragging = false;
        m_nLastScrubFrame = -1;
        m_bHighlight = false;
        if (m_pPanel != NULL)
        {
            m_pPanel->ReleaseMouse(this);
        }
    }
}

CSize CFrameScrubberCtrl::GetMinSize()
{
    return CSize(m_nPreferredWidth, HelpersGUI::ScaleToScreen(20));
}

CRect CFrameScrubberCtrl::GetTrackRect(const CRect& position) const
{
    int nPad = max(4, HelpersGUI::ScaleToScreen(6));
    int nLeft = position.left + nPad;
    int nRight = max(nLeft + 1, position.right - nPad);
    int nMidY = (position.top + position.bottom) / 2;
    int nHalfH = max(1, HelpersGUI::ScaleToScreen(2));
    return CRect(nLeft, nMidY - nHalfH, nRight, nMidY + nHalfH);
}

int CFrameScrubberCtrl::FrameToTrackX(const CRect& trackRect, int nFrame) const
{
    if (m_nTotalFrames <= 1)
    {
        return trackRect.left;
    }
    int nClamped = max(0, min(m_nTotalFrames - 1, nFrame));
    int nSpan = max(1, trackRect.Width());
    long long nOffset =
        ((long long)nClamped * (long long)nSpan + (m_nTotalFrames - 1) / 2) /
        (long long)(m_nTotalFrames - 1);
    return trackRect.left + (int)nOffset;
}

int CFrameScrubberCtrl::PositionToFrame(int nX) const
{
    if (m_nTotalFrames <= 1)
    {
        return 0;
    }
    CRect trackRect = GetTrackRect(m_position);
    int nSpan = max(1, trackRect.Width());
    int nRel = max(0, min(nSpan, nX - trackRect.left));
    int nFrame =
        (int)(((double)nRel / (double)nSpan) * (double)(m_nTotalFrames - 1) +
              0.5);
    return max(0, min(m_nTotalFrames - 1, nFrame));
}

bool CFrameScrubberCtrl::OnMouseLButton(EMouseEvent eMouseEvent, int nX, int nY)
{
    CPoint mousePos(nX, nY);
    if (eMouseEvent == MouseEvent_BtnDown)
    {
        if (m_position.PtInRect(mousePos))
        {
            m_pPanel->CaptureMouse(this);
            m_bDragging = true;
            m_bHighlight = true;
            int nTarget = PositionToFrame(nX);
            m_nLastScrubFrame = nTarget;
            m_nCurrentFrame = nTarget;
            if (m_pScrubHandler != NULL)
            {
                m_pScrubHandler(m_pContext, nTarget);
            }
            return true;
        }
    }
    else if (eMouseEvent == MouseEvent_BtnUp)
    {
        if (m_bDragging)
        {
            m_bDragging = false;
            m_nLastScrubFrame = -1;
            m_pPanel->ReleaseMouse(this);
            m_bHighlight = (m_position.PtInRect(mousePos) != FALSE);
            ::InvalidateRect(m_pPanel->GetHWND(), &m_position, FALSE);
            return true;
        }
    }
    else if (eMouseEvent == MouseEvent_BtnDblClk)
    {
        if (m_position.PtInRect(mousePos))
        {
            return true;
        }
    }
    return false;
}

bool CFrameScrubberCtrl::OnMouseMove(int nX, int nY)
{
    if (m_bDragging)
    {
        int nTarget = PositionToFrame(nX);
        if (nTarget != m_nLastScrubFrame)
        {
            m_nLastScrubFrame = nTarget;
            m_nCurrentFrame = nTarget;
            if (m_pScrubHandler != NULL)
            {
                m_pScrubHandler(m_pContext, nTarget);
            }
        }
        return true;
    }

    bool bIn = (m_position.PtInRect(CPoint(nX, nY)) != FALSE);
    if (bIn != m_bHighlight)
    {
        m_bHighlight = bIn;
        ::InvalidateRect(m_pPanel->GetHWND(), &m_position, FALSE);
    }
    return false;
}

bool CFrameScrubberCtrl::MouseCursorCaptured()
{
    return m_bDragging;
}

void CFrameScrubberCtrl::Draw(CDC& dc, CRect position, bool bBlack)
{
    CRect trackRect = GetTrackRect(position);
    int nMidY = (trackRect.top + trackRect.bottom) / 2;
    int nThumbX = FrameToTrackX(trackRect, m_nCurrentFrame);
    int nThumbHalfW = max(3, HelpersGUI::ScaleToScreen(3));
    int nThumbHalfH = max(5, HelpersGUI::ScaleToScreen(6));
    int nTrackHalfH = max(1, HelpersGUI::ScaleToScreen(1));

    CRect baseTrackRect(trackRect.left, nMidY - nTrackHalfH, trackRect.right,
                        nMidY + nTrackHalfH + 1);
    CRect filledRect(trackRect.left, nMidY - nTrackHalfH,
                     max(trackRect.left, nThumbX), nMidY + nTrackHalfH + 1);
    CRect thumbRect(nThumbX - nThumbHalfW, nMidY - nThumbHalfH,
                    nThumbX + nThumbHalfW + 1, nMidY + nThumbHalfH + 1);

    if (bBlack)
    {
        HBRUSH hBlackBrush = (HBRUSH)::GetStockObject(BLACK_BRUSH);
        dc.FillRect(&baseTrackRect, hBlackBrush);
        dc.FillRect(&thumbRect, hBlackBrush);
        return;
    }

    CSettingsProvider& sp = CSettingsProvider::This();
    HBRUSH hTrackBrush = ::CreateSolidBrush(sp.ColorGUI());
    if (hTrackBrush != NULL)
    {
        dc.FillRect(&baseTrackRect, hTrackBrush);
        ::DeleteObject(hTrackBrush);
    }

    if (filledRect.Width() > 0)
    {
        HBRUSH hFillBrush = ::CreateSolidBrush(
            m_bHighlight ? sp.ColorHighlight() : sp.ColorSelected());
        if (hFillBrush != NULL)
        {
            dc.FillRect(&filledRect, hFillBrush);
            ::DeleteObject(hFillBrush);
        }
    }

    HBRUSH hThumbBrush = ::CreateSolidBrush(
        (m_bHighlight || m_bDragging) ? sp.ColorHighlight() : sp.ColorSlider());
    if (hThumbBrush != NULL)
    {
        dc.FillRect(&thumbRect, hThumbBrush);
        ::DeleteObject(hThumbBrush);
    }
}

/////////////////////////////////////////////////////////////////////////////////////////////
// CAnimationPanel
/////////////////////////////////////////////////////////////////////////////////////////////

CAnimationPanel::CAnimationPanel(HWND hWnd,
                                 INotifiyMouseCapture* pNotifyMouseCapture,
                                 CPanel* pImageProcPanel,
                                 CPanel* pNavPanel,
                                 CKeyMap* pKeyMap,
                                 DecisionMethod* pIsPlaying,
                                 DecisionMethod* pIsNavPanelActive,
                                 void* pContext,
                                 FrameScrubHandler* pScrubHandler,
                                 void* pScrubContext)
    : CPanel(hWnd, pNotifyMouseCapture, true, false)
{
    m_pImageProcPanel = pImageProcPanel;
    m_pNavPanel = pNavPanel;
    m_pKeyMap = pKeyMap;
    m_pIsPlaying = pIsPlaying;
    m_pIsNavPanelActive = pIsNavPanelActive;
    m_pContext = pContext;
    m_clientRect = CRect(0, 0, 0, 0);
    m_sSpeedLabel = L"1x";
    m_nCurrentFrame = 0;
    m_nTotalFrames = 1;
    m_nCachedTotalFrames = 0;

    m_nHeight = (int)(ANIM_PANEL_HEIGHT * m_fDPIScale);
    m_nBorder = (int)(ANIM_PANEL_BORDER * m_fDPIScale);
    m_nGap = (int)(ANIM_PANEL_GAP * m_fDPIScale);
    m_nSectionGap = (int)(ANIM_PANEL_SECTION_GAP * m_fDPIScale);
    m_nVerticalGap = (int)(ANIM_PANEL_VERTICAL_GAP * m_fDPIScale);
    m_nSpeedBtnWidth =
        MeasureTextWidth(L"0.25x") + HelpersGUI::ScaleToScreen(12);
    m_nFrameTextWidth =
        MeasureTextWidth(L"Frame 99 / 99") + HelpersGUI::ScaleToScreen(6);

    AddUserPaintButton(
        ID_btnPrevFrame,
        FormatTooltip(L"Previous animation frame", IDM_ANIM_PREV_FRAME),
        &PaintPrevFrameBtn);
    AddUserPaintButton(ID_btnPlayPause, &PlayPauseTooltip, &PaintPlayPauseBtn,
                       NULL, this);
    AddUserPaintButton(
        ID_btnNextFrame,
        FormatTooltip(L"Next animation frame", IDM_ANIM_NEXT_FRAME),
        &PaintNextFrameBtn);

    CFrameScrubberCtrl* pScrubber = new CFrameScrubberCtrl(
        this, (int)(ANIM_SCRUBBER_DEFAULT_WIDTH * m_fDPIScale), pScrubHandler,
        pScrubContext);
    pScrubber->SetTooltip(CNLS::GetString(L"Drag or click to seek frame"));
    m_controls[ID_scrubber] = pScrubber;

    CTextCtrl* pFrameTxt = AddText(ID_txtFrameInfo, L"Frame 1 / 1", false);
    pFrameTxt->SetRightAligned(true);

    AddUserPaintButton(
        ID_btnSpeedDec,
        FormatTooltip(L"Decrease playback speed", IDM_ANIM_SPEED_DEC),
        &PaintSpeedDecBtn);
    AddUserPaintButton(
        ID_btnSpeedReset,
        FormatTooltip(L"Reset playback speed to 1x", IDM_ANIM_SPEED_RESET),
        &PaintSpeedLabelBtn, NULL, this);
    AddUserPaintButton(
        ID_btnSpeedInc,
        FormatTooltip(L"Increase playback speed", IDM_ANIM_SPEED_INC),
        &PaintSpeedIncBtn);
}

CString CAnimationPanel::FormatTooltip(LPCWSTR sTooltip, int nCommand) const
{
    LPCWSTR sLocalized = CNLS::GetString(sTooltip);
    if (m_pKeyMap == NULL)
    {
        return CString(sLocalized);
    }
    CString sShortcut = m_pKeyMap->GetKeyStringForCommand(nCommand);
    if (sShortcut.IsEmpty())
    {
        return CString(sLocalized);
    }
    CString sResult;
    sResult.Format(L"%s (%s)", sLocalized, (LPCWSTR)sShortcut);
    return sResult;
}

int CAnimationPanel::MeasureTextWidth(LPCWSTR sText) const
{
    CClientDC dc(m_hWnd);
    HFONT hOldFont = (HFONT)::GetCurrentObject(dc, OBJ_FONT);
    HelpersGUI::SelectDefaultGUIFont(dc);
    CSize textSize(0, 0);
    dc.GetTextExtent(sText, (int)wcslen(sText), &textSize);
    dc.SelectFont(hOldFont);
    return textSize.cx;
}

void CAnimationPanel::SetFrameInfo(int nCurrentFrame, int nTotalFrames)
{
    m_nTotalFrames = max(1, nTotalFrames);
    m_nCurrentFrame = max(0, min(m_nTotalFrames - 1, nCurrentFrame));

    CFrameScrubberCtrl* pScrubber = GetScrubber();
    if (pScrubber != NULL)
    {
        pScrubber->SetFrameState(m_nCurrentFrame, m_nTotalFrames);
    }

    if (m_nCachedTotalFrames != m_nTotalFrames)
    {
        m_nCachedTotalFrames = m_nTotalFrames;
        int nTemplateMax = max(99, m_nTotalFrames);
        WCHAR templateBuff[64];
        swprintf_s(templateBuff, _countof(templateBuff), L"%s %d / %d",
                   CNLS::GetString(L"Frame"), nTemplateMax, nTemplateMax);
        m_nFrameTextWidth =
            MeasureTextWidth(templateBuff) + HelpersGUI::ScaleToScreen(6);
    }

    CTextCtrl* pFrameTxt = GetTxtFrameInfo();
    if (pFrameTxt != NULL)
    {
        WCHAR frameBuff[64];
        swprintf_s(frameBuff, _countof(frameBuff), L"%s %d / %d",
                   CNLS::GetString(L"Frame"), m_nCurrentFrame + 1,
                   m_nTotalFrames);
        if (wcscmp(pFrameTxt->GetText(), frameBuff) != 0)
        {
            pFrameTxt->SetText(frameBuff);
        }
    }
}

void CAnimationPanel::SetSpeedInfo(LPCWSTR sSpeedLabel, bool bIsModified)
{
    if (sSpeedLabel != NULL)
    {
        m_sSpeedLabel = sSpeedLabel;
    }
    CButtonCtrl* pSpeedBtn = GetBtnSpeedReset();
    if (pSpeedBtn != NULL)
    {
        pSpeedBtn->SetActive(bIsModified);
    }
}

void CAnimationPanel::CancelScrubDrag()
{
    CFrameScrubberCtrl* pScrubber = GetScrubber();
    if (pScrubber != NULL)
    {
        pScrubber->CancelDrag();
    }
}

void CAnimationPanel::ComputeLayoutMetrics(const CRect& sliderRect,
                                           int& nOutWidth,
                                           int& nOutScrubberWidth,
                                           bool& bOutShowFrameText,
                                           bool& bOutShowScrubber) const
{
    int nBtnSize = max(12, m_nHeight - m_nBorder * 2);
    int nTransportWidth = 3 * nBtnSize + 2 * m_nGap;
    int nSpeedWidth = 2 * nBtnSize + m_nSpeedBtnWidth + 2 * m_nGap;
    int nBaseWidth = 2 * m_nBorder + nTransportWidth + nSpeedWidth;

    int nAvailWidth = max(nBaseWidth + m_nSectionGap,
                          sliderRect.Width() - HelpersGUI::ScaleToScreen(16));
    int nDefaultScrubber = (int)(ANIM_SCRUBBER_DEFAULT_WIDTH * m_fDPIScale);
    int nMinScrubber = (int)(ANIM_SCRUBBER_MIN_WIDTH * m_fDPIScale);

    int nFixedWithText = nBaseWidth + 3 * m_nSectionGap + m_nFrameTextWidth;
    if (nAvailWidth >= nFixedWithText + nMinScrubber)
    {
        bOutShowFrameText = true;
        bOutShowScrubber = true;
        nOutScrubberWidth = min(nDefaultScrubber, nAvailWidth - nFixedWithText);
        nOutWidth = nFixedWithText + nOutScrubberWidth;
        return;
    }

    int nFixedNoText = nBaseWidth + 2 * m_nSectionGap;
    if (nAvailWidth >= nFixedNoText + nMinScrubber)
    {
        bOutShowFrameText = false;
        bOutShowScrubber = true;
        nOutScrubberWidth = min(nDefaultScrubber, nAvailWidth - nFixedNoText);
        nOutWidth = nFixedNoText + nOutScrubberWidth;
        return;
    }

    bOutShowFrameText = false;
    bOutShowScrubber = false;
    nOutScrubberWidth = 0;
    nOutWidth = nBaseWidth + m_nSectionGap;
}

CRect CAnimationPanel::PanelRect()
{
    CRect sliderRect = m_pImageProcPanel->PanelRect();
    CRect navRect = m_pNavPanel->PanelRect();

    int nWidth = 0;
    int nScrubberWidth = 0;
    bool bShowFrameText = true;
    bool bShowScrubber = true;
    ComputeLayoutMetrics(sliderRect, nWidth, nScrubberWidth, bShowFrameText,
                         bShowScrubber);

    int nCenterX = (sliderRect.left + sliderRect.right) / 2;
    int nLeft = nCenterX - nWidth / 2;
    int nMinLeft = sliderRect.left + 4;
    if (nLeft < nMinLeft)
    {
        nLeft = nMinLeft;
    }

    int nTop;
    if (m_pIsNavPanelActive != NULL && m_pIsNavPanelActive(m_pContext))
    {
        nTop = navRect.top - m_nHeight - m_nVerticalGap;
    }
    else
    {
        nTop = navRect.bottom - m_nHeight;
    }
    if (nTop < 4)
    {
        nTop = 4;
    }

    m_clientRect = CRect(CPoint(nLeft, nTop), CSize(nWidth, m_nHeight));
    return m_clientRect;
}

void CAnimationPanel::RequestRepositioning()
{
    RepositionAll();
}

void CAnimationPanel::RepositionAll()
{
    CRect sliderRect = m_pImageProcPanel->PanelRect();
    int nWidth = 0;
    int nScrubberWidth = 0;
    bool bShowFrameText = true;
    bool bShowScrubber = true;
    ComputeLayoutMetrics(sliderRect, nWidth, nScrubberWidth, bShowFrameText,
                         bShowScrubber);

    m_clientRect = PanelRect();
    int nBtnSize = max(12, m_nHeight - m_nBorder * 2);
    int nX = m_clientRect.left + m_nBorder;
    int nBtnY = m_clientRect.top + (m_nHeight - nBtnSize) / 2;

    CButtonCtrl* pBtnPrev = GetBtnPrevFrame();
    if (pBtnPrev != NULL)
    {
        pBtnPrev->SetPosition(
            CRect(CPoint(nX, nBtnY), CSize(nBtnSize, nBtnSize)));
        nX += nBtnSize + m_nGap;
    }

    CButtonCtrl* pBtnPlay = GetBtnPlayPause();
    if (pBtnPlay != NULL)
    {
        pBtnPlay->SetPosition(
            CRect(CPoint(nX, nBtnY), CSize(nBtnSize, nBtnSize)));
        nX += nBtnSize + m_nGap;
    }

    CButtonCtrl* pBtnNext = GetBtnNextFrame();
    if (pBtnNext != NULL)
    {
        pBtnNext->SetPosition(
            CRect(CPoint(nX, nBtnY), CSize(nBtnSize, nBtnSize)));
        nX += nBtnSize + m_nSectionGap;
    }

    CFrameScrubberCtrl* pScrubber = GetScrubber();
    if (pScrubber != NULL)
    {
        pScrubber->SetShow(bShowScrubber, false);
        if (bShowScrubber)
        {
            pScrubber->SetPreferredWidth(nScrubberWidth);
            pScrubber->SetPosition(
                CRect(CPoint(nX, nBtnY), CSize(nScrubberWidth, nBtnSize)));
            nX += nScrubberWidth + m_nSectionGap;
        }
    }

    CTextCtrl* pFrameTxt = GetTxtFrameInfo();
    if (pFrameTxt != NULL)
    {
        pFrameTxt->SetShow(bShowFrameText, false);
        if (bShowFrameText)
        {
            pFrameTxt->SetPosition(
                CRect(CPoint(nX, nBtnY), CSize(m_nFrameTextWidth, nBtnSize)));
            nX += m_nFrameTextWidth + m_nSectionGap;
        }
    }

    CButtonCtrl* pBtnSpeedDec = GetBtnSpeedDec();
    if (pBtnSpeedDec != NULL)
    {
        pBtnSpeedDec->SetPosition(
            CRect(CPoint(nX, nBtnY), CSize(nBtnSize, nBtnSize)));
        nX += nBtnSize + m_nGap;
    }

    CButtonCtrl* pBtnSpeedReset = GetBtnSpeedReset();
    if (pBtnSpeedReset != NULL)
    {
        pBtnSpeedReset->SetPosition(
            CRect(CPoint(nX, nBtnY), CSize(m_nSpeedBtnWidth, nBtnSize)));
        nX += m_nSpeedBtnWidth + m_nGap;
    }

    CButtonCtrl* pBtnSpeedInc = GetBtnSpeedInc();
    if (pBtnSpeedInc != NULL)
    {
        pBtnSpeedInc->SetPosition(
            CRect(CPoint(nX, nBtnY), CSize(nBtnSize, nBtnSize)));
    }
}

void CAnimationPanel::PaintPrevFrameBtn(void* /*pContext*/,
                                        const CRect& rect,
                                        CDC& dc)
{
    CRect r = Helpers::InflateRect(rect, 0.28f);
    int nMidY = (r.top + r.bottom) / 2;
    int nBarX = r.left + max(1, r.Width() / 8);

    // Vertical stop bar on the left
    dc.MoveTo(nBarX, r.top);
    dc.LineTo(nBarX, r.bottom + 1);
    dc.MoveTo(nBarX + 1, r.top);
    dc.LineTo(nBarX + 1, r.bottom + 1);

    // Left-pointing step triangle
    int nTriTipX = nBarX + max(2, r.Width() / 6);
    dc.MoveTo(r.right, r.top);
    dc.LineTo(nTriTipX, nMidY);
    dc.LineTo(r.right, r.bottom);
    dc.LineTo(r.right, r.top);
}

void CAnimationPanel::PaintNextFrameBtn(void* /*pContext*/,
                                        const CRect& rect,
                                        CDC& dc)
{
    CRect r = Helpers::InflateRect(rect, 0.28f);
    int nMidY = (r.top + r.bottom) / 2;
    int nBarX = r.right - max(1, r.Width() / 8);

    // Right-pointing step triangle
    int nTriTipX = nBarX - max(2, r.Width() / 6);
    dc.MoveTo(r.left, r.top);
    dc.LineTo(nTriTipX, nMidY);
    dc.LineTo(r.left, r.bottom);
    dc.LineTo(r.left, r.top);

    // Vertical stop bar on the right
    dc.MoveTo(nBarX - 1, r.top);
    dc.LineTo(nBarX - 1, r.bottom + 1);
    dc.MoveTo(nBarX, r.top);
    dc.LineTo(nBarX, r.bottom + 1);
}

void CAnimationPanel::PaintPlayPauseBtn(void* pContext,
                                        const CRect& rect,
                                        CDC& dc)
{
    CAnimationPanel* pPanel = (CAnimationPanel*)pContext;
    CRect r = Helpers::InflateRect(rect, 0.28f);
    bool bPlaying = (pPanel != NULL && pPanel->m_pIsPlaying != NULL)
                        ? pPanel->m_pIsPlaying(pPanel->m_pContext)
                        : false;

    if (bPlaying)
    {
        // Pause icon: two vertical bars
        int nBarW = max(2, r.Width() / 4);
        int nLeftBarX = r.left + max(1, r.Width() / 8);
        int nRightBarX = r.right - max(1, r.Width() / 8) - nBarW;
        dc.Rectangle(nLeftBarX, r.top, nLeftBarX + nBarW + 1, r.bottom + 1);
        dc.Rectangle(nRightBarX, r.top, nRightBarX + nBarW + 1, r.bottom + 1);
    }
    else
    {
        // Play icon: crisp right-pointing triangle
        int nMidY = (r.top + r.bottom) / 2;
        int nLeft = r.left + max(1, r.Width() / 8);
        dc.MoveTo(nLeft, r.top);
        dc.LineTo(r.right, nMidY);
        dc.LineTo(nLeft, r.bottom);
        dc.LineTo(nLeft, r.top);
    }
}

void CAnimationPanel::PaintSpeedDecBtn(void* /*pContext*/,
                                       const CRect& rect,
                                       CDC& dc)
{
    CRect r = Helpers::InflateRect(rect, 0.30f);
    int nMidY = (r.top + r.bottom) / 2;
    dc.MoveTo(r.left, nMidY);
    dc.LineTo(r.right + 1, nMidY);
    if (HelpersGUI::ScreenScaling >= 1.5f)
    {
        dc.MoveTo(r.left, nMidY + 1);
        dc.LineTo(r.right + 1, nMidY + 1);
    }
}

void CAnimationPanel::PaintSpeedIncBtn(void* /*pContext*/,
                                       const CRect& rect,
                                       CDC& dc)
{
    CRect r = Helpers::InflateRect(rect, 0.30f);
    int nMidX = (r.left + r.right) / 2;
    int nMidY = (r.top + r.bottom) / 2;
    dc.MoveTo(r.left, nMidY);
    dc.LineTo(r.right + 1, nMidY);
    dc.MoveTo(nMidX, r.top);
    dc.LineTo(nMidX, r.bottom + 1);
    if (HelpersGUI::ScreenScaling >= 1.5f)
    {
        dc.MoveTo(r.left, nMidY + 1);
        dc.LineTo(r.right + 1, nMidY + 1);
        dc.MoveTo(nMidX + 1, r.top);
        dc.LineTo(nMidX + 1, r.bottom + 1);
    }
}

void CAnimationPanel::PaintSpeedLabelBtn(void* pContext,
                                         const CRect& rect,
                                         CDC& dc)
{
    CAnimationPanel* pPanel = (CAnimationPanel*)pContext;
    if (pPanel == NULL)
    {
        return;
    }
    HFONT hOldFont = (HFONT)::GetCurrentObject(dc, OBJ_FONT);
    HelpersGUI::SelectDefaultGUIFont(dc);
    CRect r(rect);
    dc.DrawText(pPanel->m_sSpeedLabel, pPanel->m_sSpeedLabel.GetLength(), &r,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    dc.SelectFont(hOldFont);
}

LPCWSTR CAnimationPanel::PlayPauseTooltip(void* pContext)
{
    CAnimationPanel* pPanel = (CAnimationPanel*)pContext;
    if (pPanel == NULL)
    {
        return L"";
    }
    bool bPlaying = (pPanel->m_pIsPlaying != NULL)
                        ? pPanel->m_pIsPlaying(pPanel->m_pContext)
                        : false;
    pPanel->m_sPlayPauseTooltip = pPanel->FormatTooltip(
        bPlaying ? L"Pause animation" : L"Play animation", IDM_ANIM_PLAY_PAUSE);
    return (LPCWSTR)pPanel->m_sPlayPauseTooltip;
}
