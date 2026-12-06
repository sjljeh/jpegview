#pragma once

#include "Panel.h"

class CKeyMap;

// Handler invoked when the user clicks or drags the animation frame scrubber
typedef void FrameScrubHandler(void* pContext, int nFrameIndex);

// Interactive frame scrubber control for animated images
class CFrameScrubberCtrl : public CUICtrl
{
public:
    CFrameScrubberCtrl(CPanel* pPanel,
                       int nPreferredWidth,
                       FrameScrubHandler* pScrubHandler,
                       void* pContext);

    void SetFrameState(int nCurrentFrame, int nTotalFrames);
    void SetPreferredWidth(int nWidth);
    void CancelDrag();

    virtual CSize GetMinSize();
    virtual bool OnMouseLButton(EMouseEvent eMouseEvent, int nX, int nY);
    virtual bool OnMouseMove(int nX, int nY);
    virtual bool MouseCursorCaptured();

protected:
    virtual void Draw(CDC& dc, CRect position, bool bBlack);

private:
    int PositionToFrame(int nX) const;
    int FrameToTrackX(const CRect& trackRect, int nFrame) const;
    CRect GetTrackRect(const CRect& position) const;

    int m_nPreferredWidth;
    int m_nCurrentFrame;
    int m_nTotalFrames;
    int m_nLastScrubFrame;
    bool m_bDragging;
    FrameScrubHandler* m_pScrubHandler;
    void* m_pContext;
};

// Translucent control bar for animated images (GIF, APNG, WebP, JXL, AVIF).
// Provides Play/Pause, frame stepping, interactive frame scrubbing, frame
// counter, and playback speed controls.
class CAnimationPanel : public CPanel
{
public:
    enum
    {
        ID_btnPrevFrame,
        ID_btnPlayPause,
        ID_btnNextFrame,
        ID_scrubber,
        ID_txtFrameInfo,
        ID_btnSpeedDec,
        ID_btnSpeedReset,
        ID_btnSpeedInc
    };

    CAnimationPanel(HWND hWnd,
                    INotifiyMouseCapture* pNotifyMouseCapture,
                    CPanel* pImageProcPanel,
                    CPanel* pNavPanel,
                    CKeyMap* pKeyMap,
                    DecisionMethod* pIsPlaying,
                    DecisionMethod* pIsNavPanelActive,
                    void* pContext,
                    FrameScrubHandler* pScrubHandler,
                    void* pScrubContext);

    CButtonCtrl* GetBtnPrevFrame()
    {
        return GetControl<CButtonCtrl*>(ID_btnPrevFrame);
    }
    CButtonCtrl* GetBtnPlayPause()
    {
        return GetControl<CButtonCtrl*>(ID_btnPlayPause);
    }
    CButtonCtrl* GetBtnNextFrame()
    {
        return GetControl<CButtonCtrl*>(ID_btnNextFrame);
    }
    CFrameScrubberCtrl* GetScrubber()
    {
        return GetControl<CFrameScrubberCtrl*>(ID_scrubber);
    }
    CTextCtrl* GetTxtFrameInfo()
    {
        return GetControl<CTextCtrl*>(ID_txtFrameInfo);
    }
    CButtonCtrl* GetBtnSpeedDec()
    {
        return GetControl<CButtonCtrl*>(ID_btnSpeedDec);
    }
    CButtonCtrl* GetBtnSpeedReset()
    {
        return GetControl<CButtonCtrl*>(ID_btnSpeedReset);
    }
    CButtonCtrl* GetBtnSpeedInc()
    {
        return GetControl<CButtonCtrl*>(ID_btnSpeedInc);
    }

    void SetFrameInfo(int nCurrentFrame, int nTotalFrames);
    void SetSpeedInfo(LPCWSTR sSpeedLabel, bool bIsModified);
    void CancelScrubDrag();

    virtual CRect PanelRect();
    virtual void RequestRepositioning();

protected:
    virtual void RepositionAll();

private:
    static void PaintPrevFrameBtn(void* pContext, const CRect& rect, CDC& dc);
    static void PaintPlayPauseBtn(void* pContext, const CRect& rect, CDC& dc);
    static void PaintNextFrameBtn(void* pContext, const CRect& rect, CDC& dc);
    static void PaintSpeedDecBtn(void* pContext, const CRect& rect, CDC& dc);
    static void PaintSpeedLabelBtn(void* pContext, const CRect& rect, CDC& dc);
    static void PaintSpeedIncBtn(void* pContext, const CRect& rect, CDC& dc);
    static LPCWSTR PlayPauseTooltip(void* pContext);

    CString FormatTooltip(LPCWSTR sTooltip, int nCommand) const;
    int MeasureTextWidth(LPCWSTR sText) const;
    void ComputeLayoutMetrics(const CRect& sliderRect,
                              int& nOutWidth,
                              int& nOutScrubberWidth,
                              bool& bOutShowFrameText,
                              bool& bOutShowScrubber) const;

    CPanel* m_pImageProcPanel;
    CPanel* m_pNavPanel;
    CKeyMap* m_pKeyMap;
    DecisionMethod* m_pIsPlaying;
    DecisionMethod* m_pIsNavPanelActive;
    void* m_pContext;
    CRect m_clientRect;
    CString m_sSpeedLabel;
    CString m_sPlayPauseTooltip;
    int m_nHeight;
    int m_nBorder;
    int m_nGap;
    int m_nSectionGap;
    int m_nVerticalGap;
    int m_nSpeedBtnWidth;
    int m_nFrameTextWidth;
    int m_nCachedTotalFrames;
    int m_nCurrentFrame;
    int m_nTotalFrames;
};
