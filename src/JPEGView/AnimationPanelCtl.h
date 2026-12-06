#pragma once

#include "PanelController.h"

class CAnimationPanel;

// Controller for the animation playback control panel (play/pause, frame
// stepping, frame scrubbing, and playback speed). Automatically visible only
// when displaying a multi-frame animated image.
class CAnimationPanelCtl : public CPanelController
{
public:
    CAnimationPanelCtl(CMainDlg* pMainDlg,
                       CPanel* pImageProcPanel,
                       CPanel* pNavPanel);
    virtual ~CAnimationPanelCtl();

    virtual float DimFactor()
    {
        return 0.5f;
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

    // Notifies the panel when playback state (play/pause or speed) changes
    void OnAnimationStateChanged();

    // Synchronizes panel controls with current image frame and playback speed
    void UpdateState();

    CAnimationPanel* GetAnimationPanel()
    {
        return m_pAnimPanel;
    }

private:
    CAnimationPanel* m_pAnimPanel;

    bool IsCurrentImageAnimation() const;

    static bool IsAnimationPlaying(void* pContext);
    static bool IsNavPanelActive(void* pContext);
    static void OnScrubFrame(void* pContext, int nFrameIndex);
};
