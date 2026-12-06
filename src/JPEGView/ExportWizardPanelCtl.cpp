#include "stdafx.h"
#include "resource.h"
#include "ExportWizardPanelCtl.h"
#include "ExportWizardPanel.h"
#include "MainDlg.h"
#include "JPEGImage.h"
#include "SaveImage.h"
#include "NavigationPanelCtl.h"
#include "SettingsProvider.h"
#include "FileList.h"
#include "Helpers.h"
#include "NLS.h"
#include "TimerEventIDs.h"

namespace
{

__int64 GetFileSizeBytes(LPCWSTR sPath)
{
    if (sPath == NULL || sPath[0] == 0)
    {
        return -1;
    }
    WIN32_FILE_ATTRIBUTE_DATA fad = {};
    if (!::GetFileAttributesEx(sPath, GetFileExInfoStandard, &fad))
    {
        return -1;
    }
    LARGE_INTEGER li;
    li.HighPart = (LONG)fad.nFileSizeHigh;
    li.LowPart = fad.nFileSizeLow;
    return li.QuadPart;
}

CString BuildSingleFormatFilter(EExportFormat eFormat)
{
    CString sFilter;
    switch (eFormat)
    {
        case EF_PNG:
            sFilter = L"PNG (*.png)|*.png|";
            break;
        case EF_WEBP:
            sFilter = L"WEBP (*.webp)|*.webp|";
            break;
        case EF_JXL:
            sFilter = L"JPEG XL (*.jxl)|*.jxl|";
            break;
        case EF_TIFF:
            sFilter = L"TIFF (*.tiff;*.tif)|*.tiff;*.tif|";
            break;
        case EF_BMP:
            sFilter = L"BMP (*.bmp)|*.bmp|";
            break;
        case EF_QOI:
            sFilter = L"QOI (*.qoi)|*.qoi|";
            break;
        case EF_JPEG:
        default:
            sFilter = L"JPEG (*.jpg;*.jpeg)|*.jpg;*.jpeg|";
            break;
    }
    sFilter += CNLS::GetString(L"All Files");
    sFilter += L"|*.*|";
    return sFilter;
}

}  // namespace

CExportWizardPanelCtl::CExportWizardPanelCtl(CMainDlg* pMainDlg)
    : CPanelController(pMainDlg, true),
      m_bVisible(false),
      m_bOldShowNavPanel(false),
      m_bHasSessionOptions(false),
      m_bTimerPending(false),
      m_pExportPanel(NULL),
      m_pEstimator(NULL),
      m_nActiveRequestId(0)
{
    m_pPanel = m_pExportPanel = new CExportWizardPanel(
        pMainDlg->GetHWND(), this, &m_options, &OnOptionsChanged, this);

    m_pExportPanel->GetBtnEstimateNow()->SetButtonPressedHandler(
        &OnEstimateAnywayPressed, this);
    m_pExportPanel->GetBtnResetDefaults()->SetButtonPressedHandler(
        &OnResetDefaultsPressed, this);
    m_pExportPanel->GetBtnExport()->SetButtonPressedHandler(&OnExportPressed,
                                                            this);
    m_pExportPanel->GetBtnCancel()->SetButtonPressedHandler(&OnCancelPressed,
                                                            this);
    m_pExportPanel->GetBtnClose()->SetButtonPressedHandler(&OnCancelPressed,
                                                           this);
}

CExportWizardPanelCtl::~CExportWizardPanelCtl()
{
    if (m_bTimerPending && m_pMainDlg != NULL &&
        ::IsWindow(m_pMainDlg->GetHWND()))
    {
        ::KillTimer(m_pMainDlg->GetHWND(), EXPORT_ESTIMATE_TIMER_EVENT_ID);
        m_bTimerPending = false;
    }
    delete m_pEstimator;
    m_pEstimator = NULL;
    delete m_pExportPanel;
    m_pExportPanel = NULL;
    m_pPanel = NULL;
}

bool CExportWizardPanelCtl::IsVisible()
{
    return m_bVisible;
}

bool CExportWizardPanelCtl::IsActive()
{
    return m_bVisible;
}

void CExportWizardPanelCtl::SetVisible(bool bVisible)
{
    if (bVisible != m_bVisible)
    {
        if (bVisible)
        {
            StartPanel();
        }
        else
        {
            TerminatePanel();
        }
    }
}

void CExportWizardPanelCtl::SetActive(bool bActive)
{
    SetVisible(bActive);
}

void CExportWizardPanelCtl::AfterNewImageLoaded()
{
    if (m_bVisible)
    {
        TerminatePanel();
    }
    m_pPreparedCache.reset();
    m_cachedResult = CExportEstimateResult();
}

bool CExportWizardPanelCtl::OnKeyDown(unsigned int nVirtualKey,
                                      bool /*bShift*/,
                                      bool /*bAlt*/,
                                      bool /*bCtrl*/)
{
    if (nVirtualKey == VK_ESCAPE)
    {
        TerminatePanel();
        return true;
    }
    if (nVirtualKey == VK_RETURN)
    {
        ExecuteExport();
        return true;
    }
    return true;  // Modal panel eats all other keys while open
}

bool CExportWizardPanelCtl::OnTimer(int nTimerId)
{
    if (nTimerId == EXPORT_ESTIMATE_TIMER_EVENT_ID)
    {
        ::KillTimer(m_pMainDlg->GetHWND(), EXPORT_ESTIMATE_TIMER_EVENT_ID);
        m_bTimerPending = false;
        if (m_bVisible)
        {
            RunEstimateNow();
        }
        return true;
    }
    return false;
}

void CExportWizardPanelCtl::OnEstimateCompleted(int nRequestId)
{
    if (m_pEstimator == NULL || !m_bVisible || nRequestId != m_nActiveRequestId)
    {
        return;
    }
    CExportEstimateResult result;
    if (!m_pEstimator->TakeResult(nRequestId, result))
    {
        return;
    }
    m_cachedResult = std::move(result);
    m_pExportPanel->SetEstimateDisplay(
        m_cachedResult.Status, m_cachedResult.EncodedBytes,
        m_cachedResult.HasSSIM2, m_cachedResult.IsLossless,
        m_cachedResult.SSIM2Score, m_cachedResult.TotalMs);
}

void CExportWizardPanelCtl::StartPanel()
{
    CJPEGImage* pImg = CurrentImage();
    if (pImg == NULL)
    {
        return;
    }

    if (m_pEstimator == NULL)
    {
        m_pEstimator = new CExportEstimatorThread();
    }

    if (!m_bHasSessionOptions)
    {
        EExportFormat defFmt = CExportOptions::FormatFromExtension(
            CSettingsProvider::This().DefaultSaveFormat());
        m_options.InitDefaults(pImg, defFmt);
        m_bHasSessionOptions = true;
    }
    else
    {
        // Refresh per-image dimensions and input JPEG quality match
        m_options.CustomWidth = pImg->OrigWidth();
        m_options.CustomHeight = pImg->OrigHeight();
        m_options.FlattenBgColor =
            CSettingsProvider::This().ColorTransparency();
        if (m_options.JpegMatchInputQuality && pImg->InputJPEGQuality() > 0)
        {
            m_options.JpegQuality = pImg->InputJPEGQuality();
            m_options.JpegSubsampling = pImg->GetJPEGChromoSampling();
        }
    }

    __int64 nSourceBytes = GetFileSizeBytes(m_pMainDlg->CurrentFileName(false));
    CSize screenSize(max(1, pImg->DIBWidth()), max(1, pImg->DIBHeight()));
    bool bIsJpeg = (pImg->GetImageFormat() == IF_JPEG ||
                    pImg->GetImageFormat() == IF_JPEG_Embedded);
    bool bHasExif =
        (pImg->GetEXIFData() != NULL && pImg->GetEXIFDataLength() > 10);
    bool bHasComment =
        (pImg->GetJPEGComment() != NULL && pImg->GetJPEGComment()[0] != 0);

    m_pExportPanel->SetSourceInfo(
        pImg->OrigSize(), screenSize, nSourceBytes, pImg->HasAlpha(), bIsJpeg,
        pImg->InputJPEGQuality(), pImg->GetJPEGChromoSampling(), bHasExif,
        bHasComment);

    m_pPreparedCache.reset();
    m_cachedResult = CExportEstimateResult();

    m_bVisible = true;
    m_bOldShowNavPanel = m_pMainDlg->PrepareForModalPanel();
    m_pMainDlg->MouseOn();
    InvalidateMainDlg();

    ScheduleEstimate(true);
}

void CExportWizardPanelCtl::TerminatePanel()
{
    if (m_bTimerPending)
    {
        ::KillTimer(m_pMainDlg->GetHWND(), EXPORT_ESTIMATE_TIMER_EVENT_ID);
        m_bTimerPending = false;
    }
    if (m_pEstimator != NULL)
    {
        m_pEstimator->CancelPending();
    }
    if (m_pExportPanel != NULL)
    {
        m_pExportPanel->CommitTextEdits();
    }
    m_bVisible = false;
    m_pPreparedCache.reset();
    m_cachedResult = CExportEstimateResult();
    m_pMainDlg->GetNavPanelCtl()->SetActive(m_bOldShowNavPanel);
    InvalidateMainDlg();
}

void CExportWizardPanelCtl::ResetToDefaults()
{
    CJPEGImage* pImg = CurrentImage();
    if (pImg == NULL)
    {
        return;
    }
    EExportFormat curFmt = m_options.Format;
    m_options.InitDefaults(pImg, curFmt);
    m_pExportPanel->SyncFromOptions();
    ScheduleEstimate(true);
}

void CExportWizardPanelCtl::ScheduleEstimate(bool bGeometryChanged)
{
    if (bGeometryChanged)
    {
        m_pPreparedCache.reset();
    }
    m_cachedResult = CExportEstimateResult();

    if (m_bTimerPending)
    {
        ::KillTimer(m_pMainDlg->GetHWND(), EXPORT_ESTIMATE_TIMER_EVENT_ID);
        m_bTimerPending = false;
    }
    if (m_pEstimator != NULL)
    {
        m_pEstimator->CancelPending();
    }

    if (m_options.IsSlowEffort())
    {
        m_pExportPanel->SetEstimateDisplay(EES_DisabledSlowEffort, 0, false,
                                           false, 0.0, 0.0);
        return;
    }

    m_pExportPanel->SetEstimateDisplay(EES_Estimating, 0, false, false, 0.0,
                                       0.0);
    ::SetTimer(m_pMainDlg->GetHWND(), EXPORT_ESTIMATE_TIMER_EVENT_ID, 180,
               NULL);
    m_bTimerPending = true;
}

bool CExportWizardPanelCtl::EnsurePreparedCache()
{
    if (m_pPreparedCache)
    {
        return true;
    }
    CJPEGImage* pImg = CurrentImage();
    if (pImg == NULL)
    {
        return false;
    }
    std::shared_ptr<CPreparedExportImage> pPrep =
        std::make_shared<CPreparedExportImage>();
    if (!CSaveImage::PrepareExportImage(
            pImg, *(m_pMainDlg->GetImageProcessingParams()),
            m_pMainDlg->CreateDefaultProcessingFlags(), m_options, *pPrep))
    {
        return false;
    }
    m_pPreparedCache = pPrep;
    return true;
}

void CExportWizardPanelCtl::RunEstimateNow()
{
    if (!m_bVisible || m_pEstimator == NULL)
    {
        return;
    }
    if (!EnsurePreparedCache())
    {
        m_pExportPanel->SetEstimateDisplay(EES_Error, 0, false, false, 0.0,
                                           0.0);
        return;
    }
    m_pExportPanel->SetEstimateDisplay(EES_Estimating, 0, false, false, 0.0,
                                       0.0);
    m_nActiveRequestId = m_pEstimator->StartEstimate(
        m_pMainDlg->GetHWND(), m_pPreparedCache, m_options);
}

void CExportWizardPanelCtl::ExecuteExport()
{
    CJPEGImage* pImg = CurrentImage();
    if (pImg == NULL)
    {
        return;
    }
    m_pExportPanel->CommitTextEdits();

    CString sDefaultPath;
    CString sSaveDir = m_pMainDlg->GetSaveDirectory();
    if (sSaveDir.IsEmpty())
    {
        sDefaultPath = m_pMainDlg->CurrentFileName(false);
    }
    else
    {
        sDefaultPath = sSaveDir + m_pMainDlg->CurrentFileName(true);
    }
    int nDot = sDefaultPath.ReverseFind(L'.');
    if (nDot > 0)
    {
        sDefaultPath = sDefaultPath.Left(nDot);
        sDefaultPath += L"_proc";
    }

    LPCWSTR sExt = CExportOptions::DefaultExtension(m_options.Format);
    CString sFilter = BuildSingleFormatFilter(m_options.Format);

    CFileDialog fileDlg(FALSE, sExt, sDefaultPath,
                        OFN_EXPLORER | OFN_ENABLESIZING | OFN_HIDEREADONLY |
                            OFN_NOREADONLYRETURN | OFN_OVERWRITEPROMPT,
                        Helpers::CReplacePipe(sFilter), m_pMainDlg->GetHWND());
    fileDlg.m_ofn.lpstrTitle =
        CNLS::GetString(L"Export processed image (Wizard)");

    if (IDOK != fileDlg.DoModal(m_pMainDlg->GetHWND()))
    {
        return;
    }

    CString sTargetPath(fileDlg.m_szFileName);
    int nSlash = sTargetPath.ReverseFind(L'\\');
    if (nSlash >= 0)
    {
        m_pMainDlg->SetSaveDirectory(sTargetPath.Left(nSlash + 1));
    }

    HCURSOR hOldCursor = ::SetCursor(::LoadCursor(NULL, IDC_WAIT));
    EProcessingFlags eFlags = m_pMainDlg->CreateDefaultProcessingFlags();
    bool bSuccess = false;

    // Fast path: if the async estimator already encoded this exact image +
    // options in memory, write that buffer directly without re-encoding!
    if (m_cachedResult.Status == EES_Ready &&
        !m_cachedResult.EncodedBuffer.empty() && m_pPreparedCache &&
        m_cachedResult.Options == m_options)
    {
        bSuccess = CSaveImage::WriteEncodedToFile(
            sTargetPath, m_cachedResult.EncodedBuffer, *m_pPreparedCache,
            eFlags, m_options);
    }
    else
    {
        bSuccess = CSaveImage::SaveImage(
            sTargetPath, pImg, *(m_pMainDlg->GetImageProcessingParams()),
            eFlags, m_options);
    }

    ::SetCursor(hOldCursor);

    if (bSuccess)
    {
        m_pMainDlg->GetFileList()->Reload();
        TerminatePanel();
    }
    else
    {
        ::MessageBox(m_pMainDlg->GetHWND(),
                     CNLS::GetString(L"Error saving file"),
                     CNLS::GetString(L"Error writing file to disk!"),
                     MB_ICONSTOP | MB_OK);
    }
}

void CExportWizardPanelCtl::OnOptionsChanged(void* pContext,
                                             bool bGeometryChanged)
{
    CExportWizardPanelCtl* pThis = (CExportWizardPanelCtl*)pContext;
    if (pThis != NULL)
    {
        pThis->ScheduleEstimate(bGeometryChanged);
    }
}

void CExportWizardPanelCtl::OnEstimateAnywayPressed(void* pContext,
                                                    int /*nParameter*/,
                                                    CButtonCtrl& /*sender*/)
{
    CExportWizardPanelCtl* pThis = (CExportWizardPanelCtl*)pContext;
    if (pThis != NULL)
    {
        pThis->RunEstimateNow();
    }
}

void CExportWizardPanelCtl::OnResetDefaultsPressed(void* pContext,
                                                   int /*nParameter*/,
                                                   CButtonCtrl& /*sender*/)
{
    CExportWizardPanelCtl* pThis = (CExportWizardPanelCtl*)pContext;
    if (pThis != NULL)
    {
        pThis->ResetToDefaults();
    }
}

void CExportWizardPanelCtl::OnExportPressed(void* pContext,
                                            int /*nParameter*/,
                                            CButtonCtrl& /*sender*/)
{
    CExportWizardPanelCtl* pThis = (CExportWizardPanelCtl*)pContext;
    if (pThis != NULL)
    {
        pThis->ExecuteExport();
    }
}

void CExportWizardPanelCtl::OnCancelPressed(void* pContext,
                                            int /*nParameter*/,
                                            CButtonCtrl& /*sender*/)
{
    CExportWizardPanelCtl* pThis = (CExportWizardPanelCtl*)pContext;
    if (pThis != NULL)
    {
        pThis->TerminatePanel();
    }
}
