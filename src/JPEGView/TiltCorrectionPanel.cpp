#include "stdafx.h"
#include "TiltCorrectionPanel.h"
#include "NLS.h"

/////////////////////////////////////////////////////////////////////////////////////////////
// CTiltCorrectionPanel
/////////////////////////////////////////////////////////////////////////////////////////////

CTiltCorrectionPanel::CTiltCorrectionPanel(
    HWND hWnd,
    INotifiyMouseCapture* pNotifyMouseCapture,
    CPanel* pImageProcPanel)
    : CTransformPanel(
          hWnd,
          pNotifyMouseCapture,
          pImageProcPanel,
          CNLS::GetString(L"Perspective Correction"),
          CNLS::GetString(L"Auto crop corrected image (avoids black border)"))
{
}
