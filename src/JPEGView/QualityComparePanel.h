#pragma once

#include "Panel.h"
#include "QualityCompare.h"

class CKeyMap;

// Translucent floating HUD panel displayed at the top-center of the viewport
// during SSIMULACRA2 image quality comparison. Shows the score, rating badge,
// reference vs current file size delta, and view mode toggle buttons
// (Current / Reference / Split Wipe / Error Map / Pick File / Copy / Close).
class CQualityComparePanel : public CPanel
{
public:
    enum
    {
        ID_btnViewCurrent,
        ID_btnViewRef,
        ID_btnViewSplit,
        ID_btnViewErrorMap,
        ID_btnPickFile,
        ID_btnCopy,
        ID_btnClose
    };

    CQualityComparePanel(HWND hWnd,
                         INotifiyMouseCapture* pNotifyMouseCapture,
                         CKeyMap* pKeyMap,
                         DecisionMethod* pIsShowFileName,
                         void* pContext);
    virtual ~CQualityComparePanel();

    CButtonCtrl* GetBtnViewCurrent()
    {
        return GetControl<CButtonCtrl*>(ID_btnViewCurrent);
    }
    CButtonCtrl* GetBtnViewRef()
    {
        return GetControl<CButtonCtrl*>(ID_btnViewRef);
    }
    CButtonCtrl* GetBtnViewSplit()
    {
        return GetControl<CButtonCtrl*>(ID_btnViewSplit);
    }
    CButtonCtrl* GetBtnViewErrorMap()
    {
        return GetControl<CButtonCtrl*>(ID_btnViewErrorMap);
    }
    CButtonCtrl* GetBtnPickFile()
    {
        return GetControl<CButtonCtrl*>(ID_btnPickFile);
    }
    CButtonCtrl* GetBtnCopy()
    {
        return GetControl<CButtonCtrl*>(ID_btnCopy);
    }
    CButtonCtrl* GetBtnClose()
    {
        return GetControl<CButtonCtrl*>(ID_btnClose);
    }

    // Updates the displayed comparison readout and button active states
    void UpdateReadout(ECompareStatus eStatus,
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
                       bool bCanShowErrorMap);

    virtual CRect PanelRect();
    virtual void RequestRepositioning();
    virtual void OnPaint(CDC& dc, const CPoint& offset);

protected:
    virtual void RepositionAll();

private:
    static void PaintCloseBtn(void* pContext, const CRect& rect, CDC& dc);
    static void PaintCopyBtn(void* pContext, const CRect& rect, CDC& dc);

    CString FormatTooltip(LPCWSTR sTooltip, int nCommand) const;
    int GetTopOffset() const;
    void DrawBorderedText(CDC& dc,
                          LPCWSTR sText,
                          const CRect& rect,
                          COLORREF color,
                          UINT nFlags) const;

    CKeyMap* m_pKeyMap;
    DecisionMethod* m_pIsShowFileName;
    void* m_pContext;
    CRect m_clientRect;
    CRect m_panelRect;
    CRect m_row1TextRect;
    CRect m_row2TextRect;

    ECompareStatus m_eStatus;
    ECompareViewMode m_eViewMode;
    double m_dScore;
    double m_dComputeMs;
    CString m_sPrimaryText;
    CString m_sBadgeText;
    COLORREF m_badgeColor;
    CString m_sDetailText;
    bool m_bHasBadge;
    bool m_bCanShowRef;
    bool m_bCanShowErrorMap;

    int m_nHeight;
    int m_nBorder;
    int m_nGap;
    int m_nRow1Height;
    int m_nRow2Height;
};
