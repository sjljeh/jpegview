#pragma once

#include "PanelController.h"
#include "ExportOptions.h"
#include "ExportEstimator.h"
#include <memory>

class CExportWizardPanel;

// Modal panel controller for the GDI Export Processed Image (Wizard) panel.
// Coordinates option state, prepared-pixel caching, debounced async size &
// SSIMULACRA2 estimation (with auto-estimate disabled for JXL effort 9-10),
// and atomic file export.
class CExportWizardPanelCtl : public CPanelController
{
public:
    explicit CExportWizardPanelCtl(CMainDlg* pMainDlg);
    virtual ~CExportWizardPanelCtl();

    virtual float DimFactor()
    {
        return 0.78f;
    }

    virtual bool IsVisible();
    virtual bool IsActive();

    virtual void SetVisible(bool bVisible);
    virtual void SetActive(bool bActive);

    virtual void CancelModalPanel()
    {
        TerminatePanel();
    }

    virtual void AfterNewImageLoaded();

    virtual bool OnKeyDown(unsigned int nVirtualKey,
                           bool bShift,
                           bool bAlt,
                           bool bCtrl);
    virtual bool OnTimer(int nTimerId);

    // Called from CMainDlg when WM_EXPORT_ESTIMATE_COMPLETED arrives.
    void OnEstimateCompleted(int nRequestId);

private:
    void StartPanel();
    void TerminatePanel();
    void ResetToDefaults();
    void ScheduleEstimate(bool bGeometryChanged);
    void RunEstimateNow();
    bool EnsurePreparedCache();
    void ExecuteExport();

    static void OnOptionsChanged(void* pContext, bool bGeometryChanged);
    static void OnEstimateAnywayPressed(void* pContext,
                                        int nParameter,
                                        CButtonCtrl& sender);
    static void OnResetDefaultsPressed(void* pContext,
                                       int nParameter,
                                       CButtonCtrl& sender);
    static void OnExportPressed(void* pContext,
                                int nParameter,
                                CButtonCtrl& sender);
    static void OnCancelPressed(void* pContext,
                                int nParameter,
                                CButtonCtrl& sender);

    bool m_bVisible;
    bool m_bOldShowNavPanel;
    bool m_bHasSessionOptions;
    bool m_bTimerPending;

    CExportOptions m_options;
    CExportWizardPanel* m_pExportPanel;
    CExportEstimatorThread* m_pEstimator;
    std::shared_ptr<CPreparedExportImage> m_pPreparedCache;
    CExportEstimateResult m_cachedResult;
    int m_nActiveRequestId;
};
