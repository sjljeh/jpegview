#include "stdafx.h"
#include "resource.h"
#include "QualityComparePanelCtl.h"
#include "QualityComparePanel.h"
#include "MainDlg.h"
#include "JPEGImage.h"
#include "PanelMgr.h"
#include "HelpersGUI.h"
#include "SettingsProvider.h"
#include "NLS.h"
#include <cstring>

static const int SPLIT_HIT_HALF_WIDTH = 8;

CQualityComparePanelCtl::CQualityComparePanelCtl(CMainDlg* pMainDlg)
    : CPanelController(pMainDlg, false),
      m_pComparePanel(NULL),
      m_pWorker(NULL),
      m_bComparisonActive(false),
      m_eStatus(CS_Idle),
      m_eViewMode(CVM_Current),
      m_dScore(0.0),
      m_dComputeMs(0.0),
      m_pRefImage(NULL),
      m_nRefFileSize(-1),
      m_nRefPixelHash(0),
      m_pErrorMapImage(NULL),
      m_nActiveLoadRequestId(0),
      m_nActiveComputeRequestId(0),
      m_dSplitPos(0.5),
      m_bDraggingSplit(false),
      m_bHoverSplit(false),
      m_lastDIBRect(0, 0, 0, 0)
{
    m_pPanel = m_pComparePanel =
        new CQualityComparePanel(pMainDlg->GetHWND(), this,
                                 pMainDlg->GetKeyMap(), &IsShowFileName, this);

    m_pComparePanel->GetBtnViewCurrent()->SetButtonPressedHandler(
        &CMainDlg::OnExecuteCommand, pMainDlg, IDM_COMPARE_VIEW_CURRENT);
    m_pComparePanel->GetBtnViewRef()->SetButtonPressedHandler(
        &CMainDlg::OnExecuteCommand, pMainDlg, IDM_COMPARE_VIEW_REFERENCE);
    m_pComparePanel->GetBtnViewSplit()->SetButtonPressedHandler(
        &CMainDlg::OnExecuteCommand, pMainDlg, IDM_COMPARE_VIEW_SPLIT);
    m_pComparePanel->GetBtnViewErrorMap()->SetButtonPressedHandler(
        &CMainDlg::OnExecuteCommand, pMainDlg, IDM_COMPARE_VIEW_ERRORMAP);
    m_pComparePanel->GetBtnPickFile()->SetButtonPressedHandler(
        &CMainDlg::OnExecuteCommand, pMainDlg, IDM_COMPARE_WITH_FILE);
    m_pComparePanel->GetBtnCopy()->SetButtonPressedHandler(
        &CMainDlg::OnExecuteCommand, pMainDlg, IDM_COMPARE_COPY_RESULT);
    m_pComparePanel->GetBtnClose()->SetButtonPressedHandler(
        &CMainDlg::OnExecuteCommand, pMainDlg, IDM_COMPARE_CLEAR);
}

CQualityComparePanelCtl::~CQualityComparePanelCtl()
{
    if (m_pWorker != NULL)
    {
        m_pWorker->CancelPending();
        delete m_pWorker;
        m_pWorker = NULL;
    }
    ReleaseErrorMap();
    ReleaseReference();
    delete m_pComparePanel;
    m_pComparePanel = NULL;
    m_pPanel = NULL;
}

void CQualityComparePanelCtl::EnsureWorkerCreated()
{
    if (m_pWorker == NULL)
    {
        m_pWorker = new CQualityCompareThread();
    }
}

void CQualityComparePanelCtl::ReleaseErrorMap()
{
    delete m_pErrorMapImage;
    m_pErrorMapImage = NULL;
}

void CQualityComparePanelCtl::ReleaseReference()
{
    delete m_pRefImage;
    m_pRefImage = NULL;
    m_sRefFileName.Empty();
    m_nRefFileSize = -1;
    m_nRefPixelHash = 0;
}

bool CQualityComparePanelCtl::IsVisible()
{
    return m_bComparisonActive &&
           !m_pMainDlg->GetPanelMgr()->IsModalPanelShown() &&
           !m_pMainDlg->IsInMovieMode() && !m_pMainDlg->IsDoCropping();
}

bool CQualityComparePanelCtl::IsActive()
{
    return IsVisible();
}

bool CQualityComparePanelCtl::OnMouseMove(int nX, int nY)
{
    if (!IsVisible())
    {
        return false;
    }
    return CPanelController::OnMouseMove(nX, nY);
}

void CQualityComparePanelCtl::AfterNewImageLoaded()
{
    if (!m_bComparisonActive)
    {
        return;
    }
    m_bDraggingSplit = false;
    m_bHoverSplit = false;
    TriggerComparisonForCurrentImage();
}

void CQualityComparePanelCtl::OnCurrentImageModified()
{
    if (!m_bComparisonActive)
    {
        return;
    }
    TriggerComparisonForCurrentImage();
}

void CQualityComparePanelCtl::SetCurrentAsReference()
{
    CJPEGImage* pCur = m_pMainDlg->GetCurrentImage();
    if (pCur == NULL || pCur->OriginalPixels() == NULL)
    {
        return;
    }
    // Ensure displayed rotation is baked into OriginalPixels before cloning
    pCur->VerifyRotation(
        CRotationParams(pCur->GetRotationParams(), m_pMainDlg->GetRotation()));

    CJPEGImage* pClone = QualityCompare::CloneImageForReference(pCur);
    if (pClone == NULL)
    {
        m_bComparisonActive = true;
        m_eStatus = CS_OutOfMemory;
        SyncPanelReadout();
        m_pMainDlg->Invalidate(FALSE);
        return;
    }

    if (m_pWorker != NULL)
    {
        m_pWorker->CancelPending();
    }
    ReleaseErrorMap();
    ReleaseReference();

    m_pRefImage = pClone;
    LPCWSTR sCurFile = m_pMainDlg->CurrentFileName(false);
    m_sRefFileName = (sCurFile != NULL && sCurFile[0] != 0)
                         ? CString(sCurFile)
                         : CString(CNLS::GetString(L"Clipboard Image"));
    m_nRefFileSize = QualityCompare::QueryFileSizeBytes(sCurFile);
    m_nRefPixelHash = pCur->GetPixelHash();

    m_bComparisonActive = true;
    m_eViewMode = CVM_Current;
    m_eStatus = CS_SameAsReference;
    m_dScore = 100.0;
    m_dComputeMs = 0.0;
    m_dSplitPos = 0.5;
    m_bDraggingSplit = false;
    m_bHoverSplit = false;
    m_nActiveLoadRequestId = 0;
    m_nActiveComputeRequestId = 0;

    SyncPanelReadout();
    m_pMainDlg->Invalidate(FALSE);
}

void CQualityComparePanelCtl::LoadReferenceFromFile(LPCWSTR sFileName)
{
    if (sFileName == NULL || sFileName[0] == 0)
    {
        return;
    }
    EnsureWorkerCreated();
    m_pWorker->CancelPending();
    ReleaseErrorMap();
    ReleaseReference();

    m_sRefFileName = sFileName;
    m_nRefFileSize = QualityCompare::QueryFileSizeBytes(sFileName);
    m_bComparisonActive = true;
    m_eStatus = CS_LoadingRef;
    m_dScore = 0.0;
    m_dComputeMs = 0.0;
    m_eViewMode = CVM_Current;
    m_bDraggingSplit = false;
    m_bHoverSplit = false;
    m_nActiveComputeRequestId = 0;

    m_nActiveLoadRequestId =
        m_pWorker->AsyncLoadReference(sFileName, m_pMainDlg->GetHWND());

    SyncPanelReadout();
    m_pMainDlg->Invalidate(FALSE);
}

void CQualityComparePanelCtl::ClearComparison()
{
    if (!m_bComparisonActive)
    {
        return;
    }
    if (m_pWorker != NULL)
    {
        m_pWorker->CancelPending();
    }
    ReleaseErrorMap();
    ReleaseReference();
    m_compositeDIB.clear();

    m_bComparisonActive = false;
    m_eStatus = CS_Idle;
    m_eViewMode = CVM_Current;
    m_dScore = 0.0;
    m_dComputeMs = 0.0;
    m_nActiveLoadRequestId = 0;
    m_nActiveComputeRequestId = 0;
    m_bDraggingSplit = false;
    m_bHoverSplit = false;
    m_pComparePanel->GetTooltipMgr().RemoveActiveTooltip();
    m_pMainDlg->Invalidate(FALSE);
}

void CQualityComparePanelCtl::TriggerComparisonForCurrentImage()
{
    ReleaseErrorMap();
    m_dScore = 0.0;
    m_dComputeMs = 0.0;
    m_nActiveComputeRequestId = 0;

    if (m_eStatus == CS_LoadingRef)
    {
        SyncPanelReadout();
        return;
    }
    if (m_pRefImage == NULL)
    {
        m_eStatus = CS_LoadFailed;
        m_eViewMode = CVM_Current;
        SyncPanelReadout();
        return;
    }

    CJPEGImage* pCur = m_pMainDlg->GetCurrentImage();
    if (pCur == NULL || pCur->OriginalPixels() == NULL)
    {
        m_eStatus = CS_Idle;
        m_eViewMode = CVM_Current;
        SyncPanelReadout();
        return;
    }

    pCur->VerifyRotation(
        CRotationParams(pCur->GetRotationParams(), m_pMainDlg->GetRotation()));

    // Check if the current image is identical to the reference file
    LPCWSTR sCurFile = m_pMainDlg->CurrentFileName(false);
    if (sCurFile != NULL && !m_sRefFileName.IsEmpty() &&
        _wcsicmp(sCurFile, m_sRefFileName) == 0 &&
        pCur->OrigSize() == m_pRefImage->OrigSize() &&
        !pCur->IsDestructivelyProcessed())
    {
        m_eStatus = CS_SameAsReference;
        m_dScore = 100.0;
        if (m_eViewMode == CVM_ErrorMap)
        {
            m_eViewMode = CVM_Current;
        }
        SyncPanelReadout();
        m_pMainDlg->Invalidate(FALSE);
        return;
    }

    if (pCur->OrigSize() != m_pRefImage->OrigSize())
    {
        m_eStatus = CS_SizeMismatch;
        m_eViewMode = CVM_Current;
        SyncPanelReadout();
        m_pMainDlg->Invalidate(FALSE);
        return;
    }

    int nW = pCur->OrigWidth();
    int nH = pCur->OrigHeight();
    if (nW < 8 || nH < 8)
    {
        m_eStatus = CS_TooSmall;
        if (m_eViewMode == CVM_ErrorMap)
        {
            m_eViewMode = CVM_Current;
        }
        SyncPanelReadout();
        m_pMainDlg->Invalidate(FALSE);
        return;
    }

    std::vector<unsigned char> refRgba;
    std::vector<unsigned char> curRgba;
    if (!QualityCompare::ConvertOriginalPixelsToRGBA(
            nW, nH, m_pRefImage->OriginalPixels(),
            m_pRefImage->OriginalChannels(), refRgba) ||
        !QualityCompare::ConvertOriginalPixelsToRGBA(
            nW, nH, pCur->OriginalPixels(), pCur->OriginalChannels(), curRgba))
    {
        m_eStatus = CS_OutOfMemory;
        if (m_eViewMode == CVM_ErrorMap)
        {
            m_eViewMode = CVM_Current;
        }
        SyncPanelReadout();
        m_pMainDlg->Invalidate(FALSE);
        return;
    }

    EnsureWorkerCreated();
    m_eStatus = CS_Computing;
    if (m_eViewMode == CVM_ErrorMap)
    {
        m_eViewMode = CVM_Current;
    }
    m_nActiveComputeRequestId = m_pWorker->AsyncCompute(
        nW, nH, refRgba, curRgba, m_pMainDlg->GetHWND());

    SyncPanelReadout();
    m_pMainDlg->Invalidate(FALSE);
}

void CQualityComparePanelCtl::OnCompareCompleted(int nRequestId)
{
    if (m_pWorker == NULL)
    {
        return;
    }
    CQualityCompareResult res;
    if (!m_pWorker->TakeResult(nRequestId, res))
    {
        return;
    }

    if (!m_bComparisonActive)
    {
        delete res.LoadedRefImage;
        delete res.ErrorMapImage;
        return;
    }

    if (res.IsRefLoad)
    {
        if (res.RequestId != m_nActiveLoadRequestId)
        {
            delete res.LoadedRefImage;
            return;
        }
        m_nActiveLoadRequestId = 0;
        if (res.Status == CS_Ready && res.LoadedRefImage != NULL)
        {
            ReleaseReference();
            m_pRefImage = res.LoadedRefImage;
            m_sRefFileName = res.RefFileName;
            m_nRefFileSize = res.RefFileSize;
            m_nRefPixelHash = m_pRefImage->GetPixelHash();
            m_eStatus = CS_Idle;
            TriggerComparisonForCurrentImage();
        }
        else
        {
            delete res.LoadedRefImage;
            m_eStatus =
                (res.Status == CS_OutOfMemory) ? CS_OutOfMemory : CS_LoadFailed;
            m_eViewMode = CVM_Current;
            SyncPanelReadout();
            m_pMainDlg->Invalidate(FALSE);
        }
    }
    else
    {
        if (res.RequestId != m_nActiveComputeRequestId)
        {
            delete res.ErrorMapImage;
            return;
        }
        m_nActiveComputeRequestId = 0;
        ReleaseErrorMap();
        m_eStatus = res.Status;
        m_dScore = res.Score;
        m_dComputeMs = res.ComputeMs;
        m_pErrorMapImage = res.ErrorMapImage;
        if (m_eStatus != CS_Ready && m_eViewMode == CVM_ErrorMap)
        {
            m_eViewMode = CVM_Current;
        }
        SyncPanelReadout();
        m_pMainDlg->Invalidate(FALSE);
    }
}

bool CQualityComparePanelCtl::CanShowReference() const
{
    CJPEGImage* pCur = m_pMainDlg->GetCurrentImage();
    return m_bComparisonActive && m_pRefImage != NULL && pCur != NULL &&
           m_pRefImage->OrigSize() == pCur->OrigSize();
}

bool CQualityComparePanelCtl::CanShowErrorMap() const
{
    CJPEGImage* pCur = m_pMainDlg->GetCurrentImage();
    return m_bComparisonActive && m_eStatus == CS_Ready &&
           m_pErrorMapImage != NULL && pCur != NULL &&
           m_pErrorMapImage->OrigSize() == pCur->OrigSize();
}

void CQualityComparePanelCtl::SetViewMode(ECompareViewMode eMode)
{
    if (!m_bComparisonActive)
    {
        return;
    }
    if ((eMode == CVM_Reference || eMode == CVM_Split) && !CanShowReference())
    {
        return;
    }
    if (eMode == CVM_ErrorMap && !CanShowErrorMap())
    {
        return;
    }
    if (m_eViewMode != eMode)
    {
        m_eViewMode = eMode;
        m_bDraggingSplit = false;
        m_bHoverSplit = false;
        SyncPanelReadout();
        m_pMainDlg->Invalidate(FALSE);
    }
}

void CQualityComparePanelCtl::CycleViewMode()
{
    if (!m_bComparisonActive)
    {
        return;
    }
    ECompareViewMode eNext = CVM_Current;
    switch (m_eViewMode)
    {
        case CVM_Current:
            if (CanShowReference())
            {
                eNext = CVM_Reference;
            }
            break;
        case CVM_Reference:
            if (CanShowReference())
            {
                eNext = CVM_Split;
            }
            break;
        case CVM_Split:
            if (CanShowErrorMap())
            {
                eNext = CVM_ErrorMap;
            }
            else
            {
                eNext = CVM_Current;
            }
            break;
        case CVM_ErrorMap:
        default:
            eNext = CVM_Current;
            break;
    }
    SetViewMode(eNext);
}

void CQualityComparePanelCtl::CopyResultToClipboard()
{
    if (!m_bComparisonActive ||
        (m_eStatus != CS_Ready && m_eStatus != CS_SameAsReference))
    {
        return;
    }
    LPCWSTR sCurFile = m_pMainDlg->CurrentFileName(false);
    CString sRefBase = QualityCompare::ExtractFileNameOnly(m_sRefFileName);
    CString sCurBase = QualityCompare::ExtractFileNameOnly(sCurFile);
    __int64 nCurBytes = QualityCompare::QueryFileSizeBytes(sCurFile);
    CString sDelta;
    QualityCompare::FormatSizeDelta(sDelta, m_nRefFileSize, nCurBytes);

    CString sClip;
    if (!sDelta.IsEmpty())
    {
        sClip.Format(L"SSIMULACRA2: %.2f (%s) | Ref: %s vs Cur: %s (%s)",
                     m_dScore, QualityCompare::GetScoreRatingText(m_dScore),
                     (LPCWSTR)sRefBase, (LPCWSTR)sCurBase, (LPCWSTR)sDelta);
    }
    else
    {
        sClip.Format(L"SSIMULACRA2: %.2f (%s) | Ref: %s vs Cur: %s", m_dScore,
                     QualityCompare::GetScoreRatingText(m_dScore),
                     (LPCWSTR)sRefBase, (LPCWSTR)sCurBase);
    }

    if (::OpenClipboard(m_pMainDlg->GetHWND()))
    {
        ::EmptyClipboard();
        size_t nBytes = (size_t)(sClip.GetLength() + 1) * sizeof(WCHAR);
        HGLOBAL hMem = ::GlobalAlloc(GMEM_MOVEABLE, nBytes);
        if (hMem != NULL)
        {
            void* pLock = ::GlobalLock(hMem);
            if (pLock != NULL)
            {
                memcpy(pLock, (LPCWSTR)sClip, nBytes);
                ::GlobalUnlock(hMem);
                ::SetClipboardData(CF_UNICODETEXT, hMem);
            }
            else
            {
                ::GlobalFree(hMem);
            }
        }
        ::CloseClipboard();
    }
}

bool CQualityComparePanelCtl::GetF2ScoreSummary(CString& sOut) const
{
    if (!m_bComparisonActive)
    {
        return false;
    }
    CString sRefBase = QualityCompare::ExtractFileNameOnly(m_sRefFileName);
    if (m_eStatus == CS_Ready)
    {
        sOut.Format(L"%.2f (%s) vs %s", m_dScore,
                    QualityCompare::GetScoreRatingText(m_dScore),
                    (LPCWSTR)sRefBase);
        return true;
    }
    if (m_eStatus == CS_SameAsReference)
    {
        sOut.Format(L"100.00 (%s)", CNLS::GetString(L"Reference"));
        return true;
    }
    if (m_eStatus == CS_Computing)
    {
        sOut = CNLS::GetString(L"Computing...");
        return true;
    }
    if (m_eStatus == CS_SizeMismatch)
    {
        sOut = CNLS::GetString(L"Size mismatch");
        return true;
    }
    return false;
}

void CQualityComparePanelCtl::SyncPanelReadout()
{
    CJPEGImage* pCur = m_pMainDlg->GetCurrentImage();
    LPCWSTR sCurFile = m_pMainDlg->CurrentFileName(false);
    __int64 nCurBytes = QualityCompare::QueryFileSizeBytes(sCurFile);
    CSize refSize =
        (m_pRefImage != NULL) ? m_pRefImage->OrigSize() : CSize(0, 0);
    CSize curSize = (pCur != NULL) ? pCur->OrigSize() : CSize(0, 0);

    m_pComparePanel->UpdateReadout(m_eStatus, m_eViewMode, m_dScore,
                                   m_dComputeMs, m_sRefFileName, m_nRefFileSize,
                                   refSize, sCurFile, nCurBytes, curSize,
                                   CanShowReference(), CanShowErrorMap());
}

void* CQualityComparePanelCtl::GetComparisonDIB(
    CSize fullTargetSize,
    CSize clippingSize,
    CPoint targetOffset,
    const CImageProcessingParams& procParams,
    EProcessingFlags eProcFlags,
    void* pCurrentDIB)
{
    if (!m_bComparisonActive || m_eViewMode == CVM_Current ||
        clippingSize.cx <= 0 || clippingSize.cy <= 0)
    {
        return NULL;
    }

    if (m_eViewMode == CVM_Reference)
    {
        if (!CanShowReference())
        {
            return NULL;
        }
        return m_pRefImage->GetDIB(fullTargetSize, clippingSize, targetOffset,
                                   procParams, eProcFlags);
    }

    if (m_eViewMode == CVM_ErrorMap)
    {
        if (!CanShowErrorMap())
        {
            return NULL;
        }
        // Render error heatmap with neutral processing so user contrast/gamma
        // adjustments never distort the Magma error palette.
        CImageProcessingParams neutralParams(0.0, 1.0, 1.0, 0.0, 0.0, 0.0, 0.0,
                                             0.0, 0.0, 0.0, 0.0, 0.0);
        EProcessingFlags eNeutralFlags =
            GetProcessingFlag(eProcFlags, PFLAG_HighQualityResampling)
                ? PFLAG_HighQualityResampling
                : PFLAG_None;
        return m_pErrorMapImage->GetDIB(fullTargetSize, clippingSize,
                                        targetOffset, neutralParams,
                                        eNeutralFlags);
    }

    if (m_eViewMode == CVM_Split)
    {
        if (!CanShowReference() || pCurrentDIB == NULL)
        {
            return NULL;
        }
        void* pRefDIB = m_pRefImage->GetDIB(
            fullTargetSize, clippingSize, targetOffset, procParams, eProcFlags);
        if (pRefDIB == NULL)
        {
            return NULL;
        }

        const size_t nRowBytes = (size_t)clippingSize.cx * 4;
        const size_t nTotalBytes = nRowBytes * (size_t)clippingSize.cy;
        if (m_compositeDIB.size() < nTotalBytes)
        {
            try
            {
                m_compositeDIB.resize(nTotalBytes);
            }
            catch (...)
            {
                return NULL;
            }
        }

        int nSplitCol = (int)(m_dSplitPos * (double)clippingSize.cx + 0.5);
        nSplitCol = max(0, min(clippingSize.cx, nSplitCol));
        const size_t nLeftBytes = (size_t)nSplitCol * 4;
        const size_t nRightBytes = nRowBytes - nLeftBytes;

        const unsigned char* pRef = (const unsigned char*)pRefDIB;
        const unsigned char* pCur = (const unsigned char*)pCurrentDIB;
        unsigned char* pDst = m_compositeDIB.data();
        for (int y = 0; y < clippingSize.cy; ++y)
        {
            const size_t nOff = (size_t)y * nRowBytes;
            if (nLeftBytes > 0)
            {
                memcpy(pDst + nOff, pRef + nOff, nLeftBytes);
            }
            if (nRightBytes > 0)
            {
                memcpy(pDst + nOff + nLeftBytes, pCur + nOff + nLeftBytes,
                       nRightBytes);
            }
        }
        return m_compositeDIB.data();
    }

    return NULL;
}

void CQualityComparePanelCtl::PaintSplitOverlay(CDC& dc, const CRect& dibRect)
{
    m_lastDIBRect = dibRect;
    if (!IsVisible() || m_eViewMode != CVM_Split || !CanShowReference() ||
        dibRect.Width() <= 4 || dibRect.Height() <= 4)
    {
        return;
    }

    int nSplitX =
        dibRect.left + (int)(m_dSplitPos * (double)dibRect.Width() + 0.5);
    nSplitX = max(dibRect.left, min(dibRect.right - 1, nSplitX));

    int nSaved = dc.SaveDC();

    // Dark outer casing + bright center divider line for contrast on any image
    CPen penDark;
    penDark.CreatePen(PS_SOLID, 1, RGB(20, 20, 20));
    CPen penLight;
    penLight.CreatePen(PS_SOLID, 2,
                       (m_bDraggingSplit || m_bHoverSplit)
                           ? RGB(255, 225, 110)
                           : RGB(255, 255, 255));

    dc.SelectPen(penDark);
    dc.MoveTo(nSplitX - 2, dibRect.top);
    dc.LineTo(nSplitX - 2, dibRect.bottom);
    dc.MoveTo(nSplitX + 2, dibRect.top);
    dc.LineTo(nSplitX + 2, dibRect.bottom);

    dc.SelectPen(penLight);
    dc.MoveTo(nSplitX, dibRect.top);
    dc.LineTo(nSplitX, dibRect.bottom);

    // Center drag handle pill
    int nMidY = (dibRect.top + dibRect.bottom) / 2;
    int nHalfW = HelpersGUI::ScaleToScreen(11);
    int nHalfH = HelpersGUI::ScaleToScreen(14);
    CRect handleRect(nSplitX - nHalfW, nMidY - nHalfH, nSplitX + nHalfW,
                     nMidY + nHalfH);

    CBrush fillBrush;
    fillBrush.CreateSolidBrush((m_bDraggingSplit || m_bHoverSplit)
                                   ? RGB(45, 45, 50)
                                   : RGB(28, 28, 32));
    dc.SelectBrush(fillBrush);
    dc.SelectPen(penLight);
    dc.RoundRect(&handleRect, CPoint(6, 6));

    // Draw "< >" chevrons inside the handle
    int nArrow = HelpersGUI::ScaleToScreen(4);
    int nArrowOff = HelpersGUI::ScaleToScreen(3);
    dc.MoveTo(nSplitX - nArrowOff, nMidY - nArrow);
    dc.LineTo(nSplitX - nArrowOff - nArrow, nMidY);
    dc.LineTo(nSplitX - nArrowOff, nMidY + nArrow);

    dc.MoveTo(nSplitX + nArrowOff, nMidY - nArrow);
    dc.LineTo(nSplitX + nArrowOff + nArrow, nMidY);
    dc.LineTo(nSplitX + nArrowOff, nMidY + nArrow);

    // Small REF / CUR labels next to the top of the divider line
    HelpersGUI::SelectDefaultSystemFont(dc);
    dc.SetBkMode(TRANSPARENT);
    int nLabelY =
        max(dibRect.top + HelpersGUI::ScaleToScreen(8),
            m_pComparePanel->PanelRect().bottom + HelpersGUI::ScaleToScreen(8));
    if (nLabelY + HelpersGUI::ScaleToScreen(20) < dibRect.bottom)
    {
        int nTagW = HelpersGUI::ScaleToScreen(36);
        int nTagH = HelpersGUI::ScaleToScreen(18);
        int nTagGap = HelpersGUI::ScaleToScreen(6);

        if (nSplitX - nTagGap - nTagW >= dibRect.left)
        {
            CRect refTag(nSplitX - nTagGap - nTagW, nLabelY, nSplitX - nTagGap,
                         nLabelY + nTagH);
            HelpersGUI::DrawTextBordered(
                dc, CNLS::GetString(L"REF"), refTag,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        if (nSplitX + nTagGap + nTagW <= dibRect.right)
        {
            CRect curTag(nSplitX + nTagGap, nLabelY, nSplitX + nTagGap + nTagW,
                         nLabelY + nTagH);
            HelpersGUI::DrawTextBordered(
                dc, CNLS::GetString(L"CUR"), curTag,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }

    dc.RestoreDC(nSaved);
}

bool CQualityComparePanelCtl::HitTestSplitDivider(int nX, int nY) const
{
    if (!m_bComparisonActive || m_eViewMode != CVM_Split ||
        !CanShowReference() || m_lastDIBRect.Width() <= 4)
    {
        return false;
    }
    if (nY < m_lastDIBRect.top || nY > m_lastDIBRect.bottom)
    {
        return false;
    }
    int nSplitX = m_lastDIBRect.left +
                  (int)(m_dSplitPos * (double)m_lastDIBRect.Width() + 0.5);
    int nHitHalf = HelpersGUI::ScaleToScreen(SPLIT_HIT_HALF_WIDTH);
    int nMidY = (m_lastDIBRect.top + m_lastDIBRect.bottom) / 2;
    if (abs(nY - nMidY) <= HelpersGUI::ScaleToScreen(16))
    {
        nHitHalf = HelpersGUI::ScaleToScreen(14);
    }
    return abs(nX - nSplitX) <= nHitHalf;
}

void CQualityComparePanelCtl::UpdateSplitPosFromX(int nX)
{
    if (m_lastDIBRect.Width() <= 1)
    {
        return;
    }
    double dRel =
        (double)(nX - m_lastDIBRect.left) / (double)m_lastDIBRect.Width();
    if (dRel < 0.0)
    {
        dRel = 0.0;
    }
    else if (dRel > 1.0)
    {
        dRel = 1.0;
    }
    m_dSplitPos = dRel;
}

bool CQualityComparePanelCtl::OnSplitMouseLButton(EMouseEvent eMouseEvent,
                                                  int nX,
                                                  int nY)
{
    if (!IsVisible() || m_eViewMode != CVM_Split || !CanShowReference())
    {
        return false;
    }
    if (eMouseEvent == MouseEvent_BtnDown)
    {
        if (HitTestSplitDivider(nX, nY))
        {
            m_bDraggingSplit = true;
            m_bHoverSplit = true;
            ::SetCapture(m_pMainDlg->GetHWND());
            UpdateSplitPosFromX(nX);
            ::SetCursor(::LoadCursor(NULL, IDC_SIZEWE));
            m_pMainDlg->Invalidate(FALSE);
            return true;
        }
    }
    else if (eMouseEvent == MouseEvent_BtnUp)
    {
        if (m_bDraggingSplit)
        {
            m_bDraggingSplit = false;
            ::ReleaseCapture();
            m_bHoverSplit = HitTestSplitDivider(nX, nY);
            m_pMainDlg->Invalidate(FALSE);
            return true;
        }
    }
    else if (eMouseEvent == MouseEvent_BtnDblClk)
    {
        if (HitTestSplitDivider(nX, nY))
        {
            m_dSplitPos = 0.5;
            m_pMainDlg->Invalidate(FALSE);
            return true;
        }
    }
    return false;
}

bool CQualityComparePanelCtl::OnSplitMouseMove(int nX, int nY)
{
    if (!IsVisible() || m_eViewMode != CVM_Split || !CanShowReference())
    {
        m_bHoverSplit = false;
        return false;
    }
    if (m_bDraggingSplit)
    {
        UpdateSplitPosFromX(nX);
        ::SetCursor(::LoadCursor(NULL, IDC_SIZEWE));
        m_pMainDlg->Invalidate(FALSE);
        return true;
    }
    bool bHover = HitTestSplitDivider(nX, nY);
    if (bHover != m_bHoverSplit)
    {
        m_bHoverSplit = bHover;
        m_pMainDlg->Invalidate(FALSE);
    }
    if (bHover)
    {
        ::SetCursor(::LoadCursor(NULL, IDC_SIZEWE));
        return true;
    }
    return false;
}

bool CQualityComparePanelCtl::IsSplitCursorActive() const
{
    return m_bDraggingSplit || m_bHoverSplit;
}

bool CQualityComparePanelCtl::IsShowFileName(void* pContext)
{
    CQualityComparePanelCtl* pThis = (CQualityComparePanelCtl*)pContext;
    return pThis != NULL && pThis->m_pMainDlg->IsShowFileName();
}
