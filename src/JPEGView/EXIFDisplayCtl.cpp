#include "stdafx.h"
#include "resource.h"
#include "MainDlg.h"
#include "JPEGImage.h"
#include "EXIFDisplayCtl.h"
#include "EXIFDisplay.h"
#include "QualityComparePanelCtl.h"
#include "EXIFHelpers.h"
#include "RawMetadata.h"
#include "SettingsProvider.h"
#include "HelpersGUI.h"
#include "NLS.h"

static int GetFileNameHeight(HDC dc)
{
    CSize size;
    HelpersGUI::SelectDefaultFileNameFont(dc);
    ::GetTextExtentPoint32(dc, L"(", 1, &size);
    return size.cy;
}

static void FormatWithThousands(CString& sOut, __int64 nValue)
{
    CString sDigits;
    sDigits.Format(L"%lld", nValue);
    int nLen = sDigits.GetLength();
    if (nLen <= 3)
    {
        sOut = sDigits;
        return;
    }
    sOut.Empty();
    int nFirstGroup = nLen % 3;
    if (nFirstGroup == 0)
    {
        nFirstGroup = 3;
    }
    sOut = sDigits.Left(nFirstGroup);
    for (int i = nFirstGroup; i < nLen; i += 3)
    {
        sOut += L',';
        sOut += sDigits.Mid(i, 3);
    }
}

static void FormatFileSize(CString& sOut, __int64 nBytes)
{
    if (nBytes < 0)
    {
        sOut.Empty();
        return;
    }
    if (nBytes < 1024)
    {
        sOut.Format(L"%lld B", nBytes);
        return;
    }
    CString sExact;
    FormatWithThousands(sExact, nBytes);
    if (nBytes < 1024LL * 1024LL)
    {
        double dKB = (double)nBytes / 1024.0;
        sOut.Format(L"%.1f KB (%s B)", dKB, (LPCWSTR)sExact);
    }
    else if (nBytes < 1024LL * 1024LL * 1024LL)
    {
        double dMB = (double)nBytes / (1024.0 * 1024.0);
        sOut.Format(L"%.2f MB (%s B)", dMB, (LPCWSTR)sExact);
    }
    else
    {
        double dGB = (double)nBytes / (1024.0 * 1024.0 * 1024.0);
        sOut.Format(L"%.2f GB (%s B)", dGB, (LPCWSTR)sExact);
    }
}

static void FormatDimensions(CString& sOut, int nWidth, int nHeight)
{
    double dMegapixels = ((double)nWidth * (double)nHeight) / 1000000.0;
    if (dMegapixels >= 0.1)
    {
        sOut.Format(L"%d x %d (%.1f MP)", nWidth, nHeight, dMegapixels);
    }
    else
    {
        sOut.Format(L"%d x %d", nWidth, nHeight);
    }
}

static LPCWSTR GetImageFormatName(EImageFormat eFormat)
{
    switch (eFormat)
    {
        case IF_JPEG:
            return L"JPEG";
        case IF_JPEG_Embedded:
            return L"JPEG (embedded)";
        case IF_WindowsBMP:
            return L"BMP";
        case IF_PNG:
            return L"PNG";
        case IF_GIF:
            return L"GIF";
        case IF_TIFF:
            return L"TIFF";
        case IF_WEBP:
            return L"WebP";
        case IF_JXL:
            return L"JPEG XL";
        case IF_HEIF:
            return L"HEIF";
        case IF_AVIF:
            return L"AVIF";
        case IF_QOI:
            return L"QOI";
        case IF_PSD:
            return L"PSD";
        case IF_WIC:
            return L"WIC";
        case IF_CameraRAW:
            return L"Camera RAW";
        case IF_TGA:
            return L"TGA";
        case IF_DDS:
            return L"DDS";
        case IF_ICO:
            return L"ICO/CUR";
        case IF_SVG:
            return L"SVG";
        case IF_JP2:
            return L"JPEG 2000";
        case IF_CLIPBOARD:
            return L"Clipboard";
        default:
            return L"Unknown";
    }
}

static LPCWSTR GetJPEGChromoSamplingName(TJSAMP eSampling)
{
    switch (eSampling)
    {
        case TJSAMP_444:
            return L"4:4:4";
        case TJSAMP_422:
            return L"4:2:2";
        case TJSAMP_420:
            return L"4:2:0";
        case TJSAMP_GRAY:
            return L"Grayscale";
        case TJSAMP_440:
            return L"4:4:0";
        case TJSAMP_411:
            return L"4:1:1";
        default:
            return NULL;
    }
}

static void FormatImageFormatLine(CString& sOut, CJPEGImage* pImage)
{
    EImageFormat eFormat = pImage->GetImageFormat();
    sOut = GetImageFormatName(eFormat);

    CString sDetails;
    int nBpp = pImage->GetBitsPerPixel();
    if (nBpp > 0)
    {
        sDetails.Format(L"%d bpp", nBpp);
    }
    if (eFormat == IF_JPEG)
    {
        LPCWSTR sSampling =
            GetJPEGChromoSamplingName(pImage->GetJPEGChromoSampling());
        if (sSampling != NULL)
        {
            if (!sDetails.IsEmpty())
            {
                sDetails += L", ";
            }
            sDetails += sSampling;
        }
    }
    if (pImage->NumberOfFrames() > 1)
    {
        CString sFrames;
        sFrames.Format(L"%d/%d %s", pImage->FrameIndex() + 1,
                       pImage->NumberOfFrames(), CNLS::GetString(L"frames"));
        if (!sDetails.IsEmpty())
        {
            sDetails += L", ";
        }
        sDetails += sFrames;
    }
    if (!sDetails.IsEmpty())
    {
        sOut += L" (";
        sOut += sDetails;
        sOut += L")";
    }
}

static void BuildLensDisplayString(CString& sOut,
                                   LPCWSTR sLensMake,
                                   LPCWSTR sLensModel)
{
    bool bHasMake = (sLensMake != NULL && sLensMake[0] != 0);
    bool bHasModel = (sLensModel != NULL && sLensModel[0] != 0);
    if (!bHasMake && !bHasModel)
    {
        sOut.Empty();
        return;
    }
    if (!bHasMake)
    {
        sOut = sLensModel;
        return;
    }
    if (!bHasModel)
    {
        sOut = sLensMake;
        return;
    }
    CString sMakeLower(sLensMake);
    CString sModelLower(sLensModel);
    sMakeLower.MakeLower();
    sModelLower.MakeLower();
    if (sModelLower.Find(sMakeLower) != -1)
    {
        sOut = sLensModel;
    }
    else
    {
        sOut = CString(sLensMake) + L" " + sLensModel;
    }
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

void CEXIFDisplayCtl::AddImageSummaryFields(const CFileList* pFileList)
{
    CString sDimensions;
    FormatDimensions(sDimensions, CurrentImage()->OrigWidth(),
                     CurrentImage()->OrigHeight());
    m_pEXIFDisplay->AddLine(CNLS::GetString(L"Dimensions:"), sDimensions);

    if (!CurrentImage()->IsClipboardImage() && pFileList != NULL)
    {
        __int64 nFileSize = pFileList->CurrentFileSize();
        if (nFileSize >= 0)
        {
            CString sFileSize;
            FormatFileSize(sFileSize, nFileSize);
            m_pEXIFDisplay->AddLine(CNLS::GetString(L"File size:"), sFileSize);
        }
    }

    CString sFormat;
    FormatImageFormatLine(sFormat, CurrentImage());
    m_pEXIFDisplay->AddLine(CNLS::GetString(L"Format:"), sFormat);

    CQualityComparePanelCtl* pCompareCtl =
        m_pMainDlg->GetQualityComparePanelCtl();
    if (pCompareCtl != NULL)
    {
        CString sQualitySummary;
        if (pCompareCtl->GetF2ScoreSummary(sQualitySummary))
        {
            m_pEXIFDisplay->AddLine(L"SSIMULACRA2:", sQualitySummary);
        }
    }

    LPCWSTR sICCProfile = CurrentImage()->GetICCProfileName();
    if (sICCProfile != NULL && sICCProfile[0] != 0)
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"Color profile:"),
                                sICCProfile);
    }
    else if (!CurrentImage()->IsClipboardImage())
    {
        CEXIFReader* pEXIFReader = CurrentImage()->GetEXIFReader();
        if (pEXIFReader != NULL && pEXIFReader->GetColorSpacePresent())
        {
            LPCWSTR sCS = (pEXIFReader->GetColorSpace() == 1)
                              ? L"sRGB (EXIF)"
                              : L"Adobe RGB (EXIF)";
            m_pEXIFDisplay->AddLine(CNLS::GetString(L"Color profile:"), sCS);
        }
    }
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
    CString sGPSLocation;
    EXIFHelpers::FormatGPSCoordinates(sGPSLocation, pLatitude, pLongitude);
    CString sGPSURL;
    EXIFHelpers::BuildGPSMapURL(sGPSURL, pLatitude, pLongitude);
    m_pEXIFDisplay->SetGPSLocation(sGPSLocation, sGPSURL);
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
    if (pEXIFReader->GetLensModelPresent() || pEXIFReader->GetLensMakePresent())
    {
        CString sLens;
        BuildLensDisplayString(sLens, pEXIFReader->GetLensMake(),
                               pEXIFReader->GetLensModel());
        if (!sLens.IsEmpty())
        {
            m_pEXIFDisplay->AddLine(CNLS::GetString(L"Lens:"), sLens);
        }
    }
    if (pEXIFReader->GetFocalLengthPresent() ||
        pEXIFReader->GetFocalLength35mmPresent())
    {
        CString sFocal;
        if (pEXIFReader->GetFocalLengthPresent() &&
            pEXIFReader->GetFocalLength35mmPresent())
        {
            sFocal.Format(L"%.1f mm (%d mm eq.)", pEXIFReader->GetFocalLength(),
                          pEXIFReader->GetFocalLength35mm());
        }
        else if (pEXIFReader->GetFocalLengthPresent())
        {
            sFocal.Format(L"%.1f mm", pEXIFReader->GetFocalLength());
        }
        else
        {
            sFocal.Format(L"%d mm (35mm eq.)",
                          pEXIFReader->GetFocalLength35mm());
        }
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"Focal length:"), sFocal);
    }
    if (pEXIFReader->GetExposureTimePresent())
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"Exposure time (s):"),
                                pEXIFReader->GetExposureTime());
    }
    if (pEXIFReader->GetFNumberPresent())
    {
        CString sFNumber;
        sFNumber.Format(L"f/%.1f", pEXIFReader->GetFNumber());
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"F-Number:"), sFNumber);
    }
    if (pEXIFReader->GetISOSpeedPresent())
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"ISO Speed:"),
                                (int)pEXIFReader->GetISOSpeed());
    }
    if (pEXIFReader->GetExposureBiasPresent())
    {
        double dBias = pEXIFReader->GetExposureBias();
        CString sBias;
        sBias.Format(dBias >= 0.005 ? L"+%.2f" : L"%.2f", dBias);
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"Exposure bias (EV):"), sBias);
    }
    if (pEXIFReader->GetExposureProgramPresent())
    {
        LPCWSTR sProg = CEXIFReader::GetExposureProgramString(
            pEXIFReader->GetExposureProgram());
        if (sProg != NULL)
        {
            m_pEXIFDisplay->AddLine(CNLS::GetString(L"Exposure program:"),
                                    CNLS::GetString(sProg));
        }
    }
    if (pEXIFReader->GetMeteringModePresent())
    {
        LPCWSTR sMeter =
            CEXIFReader::GetMeteringModeString(pEXIFReader->GetMeteringMode());
        if (sMeter != NULL)
        {
            m_pEXIFDisplay->AddLine(CNLS::GetString(L"Metering mode:"),
                                    CNLS::GetString(sMeter));
        }
    }
    if (pEXIFReader->GetWhiteBalancePresent())
    {
        LPCWSTR sWB =
            CEXIFReader::GetWhiteBalanceString(pEXIFReader->GetWhiteBalance());
        if (sWB != NULL)
        {
            m_pEXIFDisplay->AddLine(CNLS::GetString(L"White balance:"),
                                    CNLS::GetString(sWB));
        }
    }
    if (pEXIFReader->GetFlashFiredPresent())
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"Flash fired:"),
                                pEXIFReader->GetFlashFired()
                                    ? CNLS::GetString(L"yes")
                                    : CNLS::GetString(L"no"));
    }
    if (pEXIFReader->GetSoftwarePresent())
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"Software:"),
                                pEXIFReader->GetSoftware());
    }
}

void CEXIFDisplayCtl::FillEXIFMetadataTextFields(CEXIFReader* pEXIFReader,
                                                 LPCWSTR sActiveComment)
{
    if (pEXIFReader->GetArtistPresent())
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"Author:"),
                                pEXIFReader->GetArtist());
    }
    else if (pEXIFReader->GetXPAuthorPresent())
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"Author:"),
                                pEXIFReader->GetXPAuthor());
    }
    if (pEXIFReader->GetCopyrightPresent())
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"Copyright:"),
                                pEXIFReader->GetCopyright());
    }
    if (pEXIFReader->GetXPTitlePresent())
    {
        LPCWSTR sTitle = pEXIFReader->GetXPTitle();
        if (sActiveComment == NULL || wcscmp(sTitle, sActiveComment) != 0)
        {
            m_pEXIFDisplay->AddLine(CNLS::GetString(L"Title:"), sTitle);
        }
    }
    if (pEXIFReader->GetXPSubjectPresent())
    {
        LPCWSTR sSubject = pEXIFReader->GetXPSubject();
        bool bSameAsTitle = pEXIFReader->GetXPTitlePresent() &&
                            wcscmp(sSubject, pEXIFReader->GetXPTitle()) == 0;
        bool bSameAsComment =
            sActiveComment != NULL && wcscmp(sSubject, sActiveComment) == 0;
        if (!bSameAsTitle && !bSameAsComment)
        {
            m_pEXIFDisplay->AddLine(CNLS::GetString(L"Subject:"), sSubject);
        }
    }
    if (pEXIFReader->GetXPKeywordsPresent())
    {
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"Keywords:"),
                                pEXIFReader->GetXPKeywords());
    }
    if (CSettingsProvider::This().ShowJPEGComments() &&
        pEXIFReader->GetXPCommentPresent())
    {
        LPCWSTR sXPComment = pEXIFReader->GetXPComment();
        if (sActiveComment != NULL && wcscmp(sXPComment, sActiveComment) != 0)
        {
            m_pEXIFDisplay->AddLine(CNLS::GetString(L"Comment:"), sXPComment);
        }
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
    if (IsNullOrWhitespace(sComment))
    {
        sComment = pEXIFReader->GetXPComment();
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
    FillEXIFMetadataTextFields(pEXIFReader, sComment);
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
        CString sFocal;
        sFocal.Format(L"%.1f mm", pRawMetaData->GetFocalLength());
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"Focal length:"), sFocal);
    }
    if (pRawMetaData->GetAperture() > 0.0)
    {
        CString sFNumber;
        sFNumber.Format(L"f/%.1f", pRawMetaData->GetAperture());
        m_pEXIFDisplay->AddLine(CNLS::GetString(L"F-Number:"), sFNumber);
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
    AddImageSummaryFields(pFileList);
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