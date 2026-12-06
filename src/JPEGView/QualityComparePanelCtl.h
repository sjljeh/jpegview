#pragma once

#include "PanelController.h"
#include "ProcessParams.h"
#include "QualityCompare.h"
#include <vector>

class CQualityComparePanel;
class CJPEGImage;
class CImageProcessingParams;

// Controller managing SSIMULACRA2 quality comparison state, async worker
// lifecycle, HUD panel, pixel-locked Reference/ErrorMap/Split Wipe rendering,
// and interactive split-divider mouse dragging.
class CQualityComparePanelCtl : public CPanelController
{
public:
    explicit CQualityComparePanelCtl(CMainDlg* pMainDlg);
    virtual ~CQualityComparePanelCtl();

    virtual float DimFactor()
    {
        return 0.65f;
    }

    virtual bool IsVisible();
    virtual bool IsActive();

    virtual void SetVisible(bool /*bVisible*/)
    {
    }
    virtual void SetActive(bool /*bActive*/)
    {
    }

    virtual void AfterNewImageLoaded();
    virtual bool OnMouseMove(int nX, int nY);

    // Comparison actions
    void SetCurrentAsReference();
    void LoadReferenceFromFile(LPCWSTR sFileName);
    void ClearComparison();
    void OnCompareCompleted(int nRequestId);
    void OnCurrentImageModified();

    void SetViewMode(ECompareViewMode eMode);
    void CycleViewMode();
    void CopyResultToClipboard();

    // State queries
    bool IsComparisonActive() const
    {
        return m_bComparisonActive;
    }
    ECompareStatus GetStatus() const
    {
        return m_eStatus;
    }
    ECompareViewMode GetViewMode() const
    {
        return m_eViewMode;
    }
    double GetScore() const
    {
        return m_dScore;
    }
    bool CanShowReference() const;
    bool CanShowErrorMap() const;
    bool GetF2ScoreSummary(CString& sOut) const;

    // Returns a replacement 32bpp BGRA DIB when viewing Reference, Error Map,
    // or Split Wipe (at the exact same zoom/pan as the current image).
    // Returns NULL when showing the normal Current image.
    void* GetComparisonDIB(CSize fullTargetSize,
                           CSize clippingSize,
                           CPoint targetOffset,
                           const CImageProcessingParams& procParams,
                           EProcessingFlags eProcFlags,
                           void* pCurrentDIB);

    // Draws the interactive vertical wipe line, grip pill, and REF/CUR tags
    void PaintSplitOverlay(CDC& dc, const CRect& dibRect);

    // Split wipe mouse interaction (called from CMainDlg before pan/crop)
    bool OnSplitMouseLButton(EMouseEvent eMouseEvent, int nX, int nY);
    bool OnSplitMouseMove(int nX, int nY);
    bool IsSplitCursorActive() const;
    bool IsDraggingSplit() const
    {
        return m_bDraggingSplit;
    }

private:
    static bool IsShowFileName(void* pContext);

    void EnsureWorkerCreated();
    void ReleaseErrorMap();
    void ReleaseReference();
    void TriggerComparisonForCurrentImage();
    void SyncPanelReadout();
    bool HitTestSplitDivider(int nX, int nY) const;
    void UpdateSplitPosFromX(int nX);

    CQualityComparePanel* m_pComparePanel;
    CQualityCompareThread* m_pWorker;

    bool m_bComparisonActive;
    ECompareStatus m_eStatus;
    ECompareViewMode m_eViewMode;
    double m_dScore;
    double m_dComputeMs;

    CJPEGImage* m_pRefImage;
    CString m_sRefFileName;
    __int64 m_nRefFileSize;
    __int64 m_nRefPixelHash;

    CJPEGImage* m_pErrorMapImage;

    int m_nActiveLoadRequestId;
    int m_nActiveComputeRequestId;

    double m_dSplitPos;  // [0.0..1.0] across visible DIB width
    bool m_bDraggingSplit;
    bool m_bHoverSplit;
    CRect m_lastDIBRect;
    std::vector<unsigned char> m_compositeDIB;
};
