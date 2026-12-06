#include "stdafx.h"
#include "resource.h"
#include "MainDlg.h"
#include "JPEGImage.h"
#include "EXIFDisplayCtl.h"
#include "EXIFDisplay.h"
#include "RawMetadata.h"
#include "SettingsProvider.h"
#include "HelpersGUI.h"
#include "NLS.h"
#include <string>

static int GetFileNameHeight(HDC dc)
{
    CSize size;
    HelpersGUI::SelectDefaultFileNameFont(dc);
    ::GetTextExtentPoint32(dc, L"(", 1, &size);
    return size.cy;
}

static CString CreateGPSString(GPSCoordinate* latitude,
                               GPSCoordinate* longitude)
{
    CString sGPS;
    sGPS.Format(L"%.0f° %.0f' %.0f'' %s / %.0f° %.0f' %.0f'' %s",
                latitude->Degrees, latitude->Minutes, latitude->Seconds,
                latitude->GetReference(), longitude->Degrees,
                longitude->Minutes, longitude->Seconds,
                longitude->GetReference());
    return sGPS;
}

static CString CreateGPSURL(GPSCoordinate* latitude, GPSCoordinate* longitude)
{
    double lng = longitude->Degrees + longitude->Minutes / 60 +
                 longitude->Seconds / (60 * 60);
    if (_wcsicmp(longitude->GetReference(), L"W") == 0)
    {
        lng = -lng;
    }

    double lat = latitude->Degrees + latitude->Minutes / 60 +
                 latitude->Seconds / (60 * 60);
    if (_wcsicmp(latitude->GetReference(), L"S") == 0)
    {
        lat = -lat;
    }

    CString mapProvider = CSettingsProvider::This().GPSMapProvider();

    CString sLat, sLng;
    sLat.Format(L"%.5f", lat);
    sLng.Format(L"%.5f", lng);

    mapProvider.Replace(L"{lat}", sLat);
    mapProvider.Replace(L"{lng}", sLng);

    return mapProvider;
}

CEXIFDisplayCtl::CEXIFDisplayCtl(CMainDlg* pMainDlg, CPanel* pImageProcPanel)
    : CPanelController(pMainDlg, false)
{
    m_bVisible = CSettingsProvider::This().ShowFileInfo();
    m_nFileNameHeight = 0;
    m_pImageProcPanel = pImageProcPanel;
    m_pPanel = m_pEXIFDisplay = new CEXIFDisplay(pMainDlg->m_hWnd, this);
    m_pEXIFDisplay
        ->GetControl<CButtonCtrl*>(CEXIFDisplay::ID_btnShowHideHistogram)
        ->SetButtonPressedHandler(&OnShowHistogram, this);
    CButtonCtrl* pCloseBtn =
        m_pEXIFDisplay->GetControl<CButtonCtrl*>(CEXIFDisplay::ID_btnClose);
    pCloseBtn->SetButtonPressedHandler(&OnClose, this);
    pCloseBtn->SetShow(false);
    m_pEXIFDisplay->SetShowHistogram(CSettingsProvider::This().ShowHistogram());
}

CEXIFDisplayCtl::~CEXIFDisplayCtl()
{
    delete m_pEXIFDisplay;
    m_pEXIFDisplay = NULL;
}

bool CEXIFDisplayCtl::IsVisible()
{
    return CurrentImage() != NULL && m_bVisible;
}

void CEXIFDisplayCtl::SetVisible(bool bVisible)
{
    if (m_bVisible != bVisible)
    {
        m_bVisible = bVisible;
        InvalidateMainDlg();
    }
}

void CEXIFDisplayCtl::SetActive(bool bActive)
{
    SetVisible(bActive);
}

void CEXIFDisplayCtl::AfterNewImageLoaded()
{
    m_pEXIFDisplay->ClearTexts();
    m_pEXIFDisplay->SetHistogram(NULL);
}

void CEXIFDisplayCtl::OnPrePaintMainDlg(HDC hPaintDC)
{
    if (m_pMainDlg->IsShowFileName() && m_nFileNameHeight == 0)
    {
        m_nFileNameHeight = GetFileNameHeight(hPaintDC);
    }
    m_pEXIFDisplay->SetPosition(
        CPoint(m_pImageProcPanel->PanelRect().left,
               m_pMainDlg->IsShowFileName() ? m_nFileNameHeight + 6 : 0));
    FillEXIFDataDisplay();
    if (CurrentImage() != NULL && m_pEXIFDisplay->GetShowHistogram())
    {
        m_pEXIFDisplay->SetHistogram(CurrentImage()->GetProcessedHistogram());
    }
}

static bool IsNullOrWhitespace(LPCWSTR sText)
{
    if (sText == NULL)
    {
        return true;
    }
    while (*sText != 0)
    {
        if (wcschr(L" \t\n\r\f\v", *sText) == NULL)
        {
            return false;
        }
        sText++;
    }
    return true;
}

void CEXIFDisplayCtl::AddFileModificationDate(const CFileList* pFileList)
{
    const FILETIME* pFileTime = pFileList->CurrentModificationTime();
    if (pFileTime != NULL)
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"Modification date:"),
                                *pFileTime);
    }
}

void CEXIFDisplayCtl::AddGPSInfo(GPSCoordinate* pLatitude,
                                 GPSCoordinate* pLongitude,
                                 bool bHasAltitude,
                                 double dAltitude)
{
    CString sGPSLocation = CreateGPSString(pLatitude, pLongitude);
    m_pEXIFDisplay->SetGPSLocation(sGPSLocation,
                                   CreateGPSURL(pLatitude, pLongitude));
    m_pEXIFDisplay->AddLine(CNLS::GetString(L"Location:"), sGPSLocation, true);
    if (bHasAltitude)
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"Altitude (m):"), dAltitude,
                                0);
    }
}

void CEXIFDisplayCtl::FillEXIFCameraAndExposure(CEXIFReader* pEXIFReader)
{
    if (pEXIFReader->GetCameraModelPresent())
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"Camera model:"),
                                pEXIFReader->GetCameraModel());
    }
    if (pEXIFReader->GetExposureTimePresent())
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"Exposure time (s):"),
                                pEXIFReader->GetExposureTime());
    }
    if (pEXIFReader->GetExposureBiasPresent())
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"Exposure bias (EV):"),
                                pEXIFReader->GetExposureBias(), 2);
    }
    if (pEXIFReader->GetFlashFiredPresent())
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"Flash fired:"),
                                pEXIFReader->GetFlashFired()
                                    ? CNLS::GetString(L"yes")
                                    : CNLS::GetString(L"no"));
    }
    if (pEXIFReader->GetFocalLengthPresent())
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"Focal length (mm):"),
                                pEXIFReader->GetFocalLength(), 1);
    }
    if (pEXIFReader->GetFNumberPresent())
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"F-Number:"),
                                pEXIFReader->GetFNumber(), 1);
    }
    if (pEXIFReader->GetISOSpeedPresent())
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"ISO Speed:"),
                                (int)pEXIFReader->GetISOSpeed());
    }
    if (pEXIFReader->GetSoftwarePresent())
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"Software:"),
                                pEXIFReader->GetSoftware());
    }
}

void CEXIFDisplayCtl::FillEXIFReaderFields(CEXIFReader* pEXIFReader,
                                           const CFileList* pFileList,
                                           LPCWSTR& sComment)
{
    sComment = pEXIFReader->GetUserComment();
    if (IsNullOrWhitespace(sComment))
    {
        sComment = pEXIFReader->GetImageDescription();
    }
    if (pEXIFReader->GetAcquisitionTimePresent())
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"Acquisition date:"),
                                pEXIFReader->GetAcquisitionTime());
    }
    else if (pEXIFReader->GetDateTimePresent())
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"Exif Date Time:"),
                                pEXIFReader->GetDateTime());
    }
    else
    {
        AddFileModificationDate(pFileList);
    }
    if (pEXIFReader->IsGPSInformationPresent())
    {
        AddGPSInfo(
            pEXIFReader->GetGPSLatitude(), pEXIFReader->GetGPSLongitude(),
            pEXIFReader->IsGPSAltitudePresent(), pEXIFReader->GetGPSAltitude());
    }
    FillEXIFCameraAndExposure(pEXIFReader);
}

void CEXIFDisplayCtl::FillRawMetadataFields(CRawMetadata* pRawMetaData,
                                            const CFileList* pFileList)
{
    if (pRawMetaData->GetAcquisitionTime().wYear > 1985)
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"Acquisition date:"),
                                pRawMetaData->GetAcquisitionTime());
    }
    else
    {
        AddFileModificationDate(pFileList);
    }
    if (pRawMetaData->IsGPSInformationPresent())
    {
        AddGPSInfo(pRawMetaData->GetGPSLatitude(),
                   pRawMetaData->GetGPSLongitude(),
                   pRawMetaData->IsGPSAltitudePresent(),
                   pRawMetaData->GetGPSAltitude());
    }
    if (pRawMetaData->GetManufacturer()[0] != 0)
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"Camera model:"),
                                CString(pRawMetaData->GetManufacturer()) +
                                    L" " + pRawMetaData->GetModel());
    }
    if (pRawMetaData->GetExposureTime() > 0.0)
    {
        double exposureTime = pRawMetaData->GetExposureTime();
        Rational rational =
            (exposureTime < 1.0)
                ? Rational(1, Helpers::RoundToInt(1.0 / exposureTime))
                : Rational(Helpers::RoundToInt(exposureTime), 1);
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"Exposure time (s):"),
                                rational);
    }
    if (pRawMetaData->IsFlashFired())
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"Flash fired:"),
                                CNLS::GetString(L"yes"));
    }
    if (pRawMetaData->GetFocalLength() > 0.0)
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"Focal length (mm):"),
                                pRawMetaData->GetFocalLength(), 1);
    }
    if (pRawMetaData->GetAperture() > 0.0)
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"F-Number:"),
                                pRawMetaData->GetAperture(), 1);
    }
    if (pRawMetaData->GetIsoSpeed() > 0.0)
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"ISO Speed:"),
                                (int)pRawMetaData->GetIsoSpeed());
    }
}

void CEXIFDisplayCtl::FillEXIFDataDisplay()
{
    m_pEXIFDisplay->ClearTexts();
    m_pEXIFDisplay->SetHistogram(NULL);

    CString sPrefix, sFileTitle;
    LPCWSTR sCurrentFileName = m_pMainDlg->CurrentFileName(true);
    const CFileList* pFileList = m_pMainDlg->GetFileList();
    if (CurrentImage()->IsClipboardImage())
    {
        sPrefix = sCurrentFileName;
    }
    else if (pFileList->Current() != NULL)
    {
        sPrefix.Format(L"[%d/%d]", pFileList->CurrentIndex() + 1,
                       pFileList->Size());
        sFileTitle = sCurrentFileName;
        sFileTitle +=
            Helpers::GetMultiframeIndex(m_pMainDlg->GetCurrentImage());
    }
    LPCWSTR sComment = NULL;
    m_pEXIFDisplay->AddPrefix(sPrefix);
    m_pEXIFDisplay->AddTitle(sFileTitle);
    m_pEXIFDisplay->AddLine(CNLS::GetString(L"Image width:"),
                            CurrentImage()->OrigWidth());
    m_pEXIFDisplay->AddLine(CNLS::GetString(L"Image height:"),
                            CurrentImage()->OrigHeight());
    if (!CurrentImage()->IsClipboardImage())
    {
        CEXIFReader* pEXIFReader = CurrentImage()->GetEXIFReader();
        CRawMetadata* pRawMetaData = CurrentImage()->GetRawMetadata();
        if (pEXIFReader != NULL)
        {
            FillEXIFReaderFields(pEXIFReader, pFileList, sComment);
        }
        else if (pRawMetaData != NULL)
        {
            FillRawMetadataFields(pRawMetaData, pFileList);
        }
        else
        {
            AddFileModificationDate(pFileList);
        }
    }

    if (IsNullOrWhitespace(sComment))
    {
        sComment = CurrentImage()->GetJPEGComment();
    }
    if (CSettingsProvider::This().ShowJPEGComments() && sComment != NULL &&
        sComment[0] != 0)
    {
        m_pEXIFDisplay->SetComment(sComment);
    }
}

bool CEXIFDisplayCtl::OnMouseMove(int nX, int nY)
{
    bool bHandled = CPanelController::OnMouseMove(nX, nY);
    bool bMouseOver = m_pEXIFDisplay->PanelRect().PtInRect(CPoint(nX, nY));
    m_pEXIFDisplay->GetControl<CButtonCtrl*>(CEXIFDisplay::ID_btnClose)
        ->SetShow(bMouseOver);
    return bHandled;
}

void CEXIFDisplayCtl::OnShowHistogram(void* pContext,
                                      int /*nParameter*/,
                                      CButtonCtrl& /*sender*/)
{
    CEXIFDisplayCtl* pThis = (CEXIFDisplayCtl*)pContext;
    pThis->m_pEXIFDisplay->SetShowHistogram(
        !pThis->m_pEXIFDisplay->GetShowHistogram());
    pThis->m_pEXIFDisplay->RequestRepositioning();
    pThis->InvalidateMainDlg();
}

void CEXIFDisplayCtl::OnClose(void* pContext,
                              int /*nParameter*/,
                              CButtonCtrl& /*sender*/)
{
    CEXIFDisplayCtl* pThis = (CEXIFDisplayCtl*)pContext;
    pThis->m_pMainDlg->ExecuteCommand(IDM_SHOW_FILEINFO);
}