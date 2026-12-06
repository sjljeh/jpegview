#include "stdafx.h"
#include "resource.h"
#include "AnimationPanelCtl.h"
#include "AnimationPanel.h"
#include "MainDlg.h"
#include "JPEGImage.h"
#include "PanelMgr.h"
#include "NavigationPanelCtl.h"

CAnimationPanelCtl::CAnimationPanelCtl(CMainDlg* pMainDlg,
                                       CPanel* pImageProcPanel,
                                       CPanel* pNavPanel)
    : CPanelController(pMainDlg, false)
{
    m_pPanel = m_pAnimPanel = new CAnimationPanel(
        pMainDlg->GetHWND(), this, pImageProcPanel, pNavPanel,
        pMainDlg->GetKeyMap(), &IsAnimationPlaying, &IsNavPanelActive, this,
        &OnScrubFrame, this);

    m_pAnimPanel->GetBtnPrevFrame()->SetButtonPressedHandler(
        &CMainDlg::OnExecuteCommand, pMainDlg, IDM_ANIM_PREV_FRAME);
    m_pAnimPanel->GetBtnPlayPause()->SetButtonPressedHandler(
        &CMainDlg::OnExecuteCommand, pMainDlg, IDM_ANIM_PLAY_PAUSE);
    m_pAnimPanel->GetBtnNextFrame()->SetButtonPressedHandler(
        &CMainDlg::OnExecuteCommand, pMainDlg, IDM_ANIM_NEXT_FRAME);
    m_pAnimPanel->GetBtnSpeedDec()->SetButtonPressedHandler(
        &CMainDlg::OnExecuteCommand, pMainDlg, IDM_ANIM_SPEED_DEC);
    m_pAnimPanel->GetBtnSpeedReset()->SetButtonPressedHandler(
        &CMainDlg::OnExecuteCommand, pMainDlg, IDM_ANIM_SPEED_RESET);
    m_pAnimPanel->GetBtnSpeedInc()->SetButtonPressedHandler(
        &CMainDlg::OnExecuteCommand, pMainDlg, IDM_ANIM_SPEED_INC);
}

CAnimationPanelCtl::~CAnimationPanelCtl()
{
    delete m_pAnimPanel;
    m_pAnimPanel = NULL;
    m_pPanel = NULL;
}

bool CAnimationPanelCtl::IsCurrentImageAnimation() const
{
    CJPEGImage* pImage = m_pMainDlg->GetCurrentImage();
    return pImage != NULL && pImage->IsAnimation() &&
           pImage->NumberOfFrames() > 1;
}

bool CAnimationPanelCtl::IsVisible()
{
    return IsCurrentImageAnimation() &&
           !m_pMainDlg->GetPanelMgr()->IsModalPanelShown() &&
           !m_pMainDlg->IsInMovieMode() && !m_pMainDlg->IsDoCropping();
}

bool CAnimationPanelCtl::IsActive()
{
    return IsVisible();
}

bool CAnimationPanelCtl::OnMouseMove(int nX, int nY)
{
    if (!IsVisible())
    {
        return false;
    }
    return CPanelController::OnMouseMove(nX, nY);
}

void CAnimationPanelCtl::AfterNewImageLoaded()
{
    if (!IsVisible())
    {
        m_pAnimPanel->CancelScrubDrag();
        m_pAnimPanel->GetTooltipMgr().RemoveActiveTooltip();
    }
    UpdateState();
}

void CAnimationPanelCtl::OnAnimationStateChanged()
{
    UpdateState();
    if (IsVisible() && ::IsWindow(m_pMainDlg->GetHWND()))
    {
        CRect panelRect = PanelRect();
        m_pMainDlg->InvalidateRect(&panelRect, FALSE);
    }
}

void CAnimationPanelCtl::UpdateState()
{
    CJPEGImage* pImage = m_pMainDlg->GetCurrentImage();
    if (pImage != NULL && pImage->IsAnimation() && pImage->NumberOfFrames() > 1)
    {
        m_pAnimPanel->SetFrameInfo(pImage->FrameIndex(),
                                   pImage->NumberOfFrames());
    }
    else
    {
        m_pAnimPanel->SetFrameInfo(0, 1);
    }
    m_pAnimPanel->SetSpeedInfo(m_pMainDlg->GetAnimationSpeedLabel(),
                               !m_pMainDlg->IsAnimationDefaultSpeed());
}

bool CAnimationPanelCtl::IsAnimationPlaying(void* pContext)
{
    CAnimationPanelCtl* pThis = (CAnimationPanelCtl*)pContext;
    return pThis != NULL && pThis->m_pMainDlg->IsPlayingAnimation();
}

bool CAnimationPanelCtl::IsNavPanelActive(void* pContext)
{
    CAnimationPanelCtl* pThis = (CAnimationPanelCtl*)pContext;
    return pThis != NULL && pThis->m_pMainDlg->GetNavPanelCtl() != NULL &&
           pThis->m_pMainDlg->GetNavPanelCtl()->IsActive();
}

void CAnimationPanelCtl::OnScrubFrame(void* pContext, int nFrameIndex)
{
    CAnimationPanelCtl* pThis = (CAnimationPanelCtl*)pContext;
    if (pThis != NULL)
    {
        pThis->m_pMainDlg->SeekAnimationFrame(nFrameIndex);
    }
}
