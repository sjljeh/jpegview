#include "stdafx.h"
#include "ExportWizardPanel.h"
#include "HelpersGUI.h"
#include "Helpers.h"
#include "SettingsProvider.h"
#include "JXLWrapper.h"
#include "MaxImageDef.h"
#include "NLS.h"
#include <cmath>
#include <cstdlib>

namespace
{

static const int EW_PREFERRED_WIDTH = 740;
static const int EW_MIN_WIDTH = 560;
static const int EW_BORDER = 12;
static const int EW_GAP = 6;
static const int EW_ROW_H = 22;
static const int EW_HEADER_H = 24;
static const int EW_FORMAT_BAR_H = 26;
static const int EW_EST_BAR_H = 28;
static const int EW_FOOTER_H = 28;

void FormatBytesShort(CString& sOut, __int64 nBytes)
{
    if (nBytes < 0)
    {
        sOut = L"?";
        return;
    }
    if (nBytes < 1024)
    {
        sOut.Format(L"%lld B", nBytes);
    }
    else if (nBytes < 1024LL * 1024LL)
    {
        sOut.Format(L"%.1f KB", (double)nBytes / 1024.0);
    }
    else
    {
        sOut.Format(L"%.2f MB", (double)nBytes / (1024.0 * 1024.0));
    }
}

void GetSSIM2Rating(double dScore, LPCWSTR& sLabel, COLORREF& color)
{
    if (dScore >= 99.5)
    {
        sLabel = L"Lossless";
        color = RGB(120, 235, 165);
    }
    else if (dScore >= 90.0)
    {
        sLabel = L"Very High";
        color = RGB(130, 225, 130);
    }
    else if (dScore >= 80.0)
    {
        sLabel = L"High";
        color = RGB(180, 225, 110);
    }
    else if (dScore >= 70.0)
    {
        sLabel = L"Medium";
        color = RGB(245, 210, 90);
    }
    else if (dScore >= 50.0)
    {
        sLabel = L"Low";
        color = RGB(245, 150, 80);
    }
    else
    {
        sLabel = L"Very Low";
        color = RGB(245, 95, 95);
    }
}

LPCWSTR SubsamplingName(TJSAMP eSamp)
{
    switch (eSamp)
    {
        case TJSAMP_444:
            return L"4:4:4";
        case TJSAMP_422:
            return L"4:2:2";
        case TJSAMP_420:
            return L"4:2:0";
        case TJSAMP_440:
            return L"4:4:0";
        case TJSAMP_411:
            return L"4:1:1";
        case TJSAMP_GRAY:
            return L"4:0:0 (Gray)";
        default:
            return L"4:2:0";
    }
}

int SubsamplingToIndex(TJSAMP eSamp)
{
    switch (eSamp)
    {
        case TJSAMP_420:
            return 0;
        case TJSAMP_422:
            return 1;
        case TJSAMP_444:
            return 2;
        case TJSAMP_440:
            return 3;
        case TJSAMP_411:
            return 4;
        case TJSAMP_GRAY:
            return 5;
        default:
            return 0;
    }
}

TJSAMP IndexToSubsampling(int nIdx)
{
    static const TJSAMP kTable[6] = {TJSAMP_420, TJSAMP_422, TJSAMP_444,
                                     TJSAMP_440, TJSAMP_411, TJSAMP_GRAY};
    int clamped = ((nIdx % 6) + 6) % 6;
    return kTable[clamped];
}

LPCWSTR CodecSettingsHeader(EExportFormat eFmt)
{
    switch (eFmt)
    {
        case EF_JPEG:
            return L"Codec settings (libjpeg-turbo)";
        case EF_PNG:
            return L"Codec settings (libpng)";
        case EF_WEBP:
            return L"Codec settings (libwebp)";
        case EF_JXL:
            return L"Codec settings (libjxl)";
        case EF_TIFF:
            return L"Codec settings (GDI+)";
        case EF_BMP:
            return L"Codec settings (BMP)";
        case EF_QOI:
            return L"Codec settings (qoi)";
        default:
            return L"Codec settings";
    }
}

int WrapIndex(int nVal, int nDelta, int nCount)
{
    return (((nVal + nDelta) % nCount) + nCount) % nCount;
}

}  // namespace

CExportWizardPanel::CExportWizardPanel(
    HWND hWnd,
    INotifiyMouseCapture* pNotifyMouseCapture,
    CExportOptions* pOptions,
    ExportOptionsChangedHandler* pOnChanged,
    void* pContext)
    : CPanel(hWnd, pNotifyMouseCapture, true, false),
      m_pOptions(pOptions),
      m_pOnChanged(pOnChanged),
      m_pContext(pContext),
      m_origSize(0, 0),
      m_screenSize(0, 0),
      m_nSourceFileBytes(-1),
      m_bSourceHasAlpha(false),
      m_bSourceIsJpeg(false),
      m_nInputJpegQuality(-1),
      m_eInputJpegSubsampling(TJSAMP_420),
      m_bHasExif(false),
      m_bHasComment(false),
      m_eEstStatus(EES_Idle),
      m_nEstBytes(0),
      m_bEstHasSSIM2(false),
      m_bEstIsLossless(false),
      m_dEstSSIM2Score(0.0),
      m_dEstTotalMs(0.0),
      m_clientRect(0, 0, 0, 0),
      m_panelRect(0, 0, 0, 0),
      m_headerRect(0, 0, 0, 0),
      m_leftColRect(0, 0, 0, 0),
      m_rightColRect(0, 0, 0, 0),
      m_estBarRect(0, 0, 0, 0),
      m_footerRect(0, 0, 0, 0),
      m_nHoverCol(-1),
      m_nHoverRow(-1),
      m_nDragCol(-1),
      m_nDragRow(-1),
      m_bDragChanged(false),
      m_hBoldFont(NULL)
{
    m_nBorder = HelpersGUI::ScaleToScreen(EW_BORDER);
    m_nGap = HelpersGUI::ScaleToScreen(EW_GAP);
    m_nRowH = HelpersGUI::ScaleToScreen(EW_ROW_H);
    m_nHeaderH = HelpersGUI::ScaleToScreen(EW_HEADER_H);
    m_nFormatBarH = HelpersGUI::ScaleToScreen(EW_FORMAT_BAR_H);
    m_nEstBarH = HelpersGUI::ScaleToScreen(EW_EST_BAR_H);
    m_nFooterH = HelpersGUI::ScaleToScreen(EW_FOOTER_H);

    for (int i = 0; i < (int)EF_Count; ++i)
    {
        EExportFormat eFmt = (EExportFormat)i;
        CButtonCtrl* pBtn = AddButton(ID_btnFmtJPEG + i,
                                      CExportOptions::FormatDisplayName(eFmt),
                                      &OnFormatBtnPressed, this, i);
        pBtn->SetDimmingFactor(0.15f);
    }

    CTextCtrl* pTxtW =
        AddText(ID_txtCustomW, L"0", true, &OnCustomWidthChanged, this);
    pTxtW->SetMaxTextWidth(HelpersGUI::ScaleToScreen(68));
    pTxtW->SetShow(false, false);

    CTextCtrl* pTxtH =
        AddText(ID_txtCustomH, L"0", true, &OnCustomHeightChanged, this);
    pTxtH->SetMaxTextWidth(HelpersGUI::ScaleToScreen(68));
    pTxtH->SetShow(false, false);

    CButtonCtrl* pEstNow =
        AddButton(ID_btnEstimateNow, CNLS::GetString(L"Estimate anyway"));
    pEstNow->SetDimmingFactor(0.15f);
    pEstNow->SetShow(false, false);

    CButtonCtrl* pReset =
        AddButton(ID_btnResetDefaults, CNLS::GetString(L"Reset Defaults"));
    pReset->SetDimmingFactor(0.15f);

    CButtonCtrl* pCancel = AddButton(ID_btnCancel, CNLS::GetString(L"Cancel"));
    pCancel->SetDimmingFactor(0.15f);

    CButtonCtrl* pExport =
        AddButton(ID_btnExport, CNLS::GetString(L"Export As..."));
    pExport->SetDimmingFactor(0.25f);
    pExport->SetActive(true);

    CButtonCtrl* pClose =
        AddUserPaintButton(ID_btnClose, CNLS::GetString(L"Close (Esc)"),
                           &PaintCloseBtn, NULL, this);
    pClose->SetDimmingFactor(0.15f);
}

CExportWizardPanel::~CExportWizardPanel()
{
    if (m_hBoldFont != NULL)
    {
        ::DeleteObject(m_hBoldFont);
        m_hBoldFont = NULL;
    }
}

void CExportWizardPanel::SetSourceInfo(CSize origSize,
                                       CSize screenSize,
                                       __int64 nSourceFileBytes,
                                       bool bSourceHasAlpha,
                                       bool bSourceIsJpeg,
                                       int nInputJpegQuality,
                                       TJSAMP eInputJpegSubsampling,
                                       bool bHasExif,
                                       bool bHasComment)
{
    m_origSize = origSize;
    m_screenSize = screenSize;
    m_nSourceFileBytes = nSourceFileBytes;
    m_bSourceHasAlpha = bSourceHasAlpha;
    m_bSourceIsJpeg = bSourceIsJpeg;
    m_nInputJpegQuality = nInputJpegQuality;
    m_eInputJpegSubsampling = eInputJpegSubsampling;
    m_bHasExif = bHasExif;
    m_bHasComment = bHasComment;
    SyncFromOptions();
}

void CExportWizardPanel::SetEstimateDisplay(EExportEstimateStatus eStatus,
                                            size_t nEstBytes,
                                            bool bHasSSIM2,
                                            bool bIsLossless,
                                            double dSSIM2Score,
                                            double dTotalMs)
{
    m_eEstStatus = eStatus;
    m_nEstBytes = nEstBytes;
    m_bEstHasSSIM2 = bHasSSIM2;
    m_bEstIsLossless = bIsLossless;
    m_dEstSSIM2Score = dSSIM2Score;
    m_dEstTotalMs = dTotalMs;

    CButtonCtrl* pEstNow = GetBtnEstimateNow();
    if (pEstNow != NULL)
    {
        bool bShowBtn = (eStatus == EES_DisabledSlowEffort);
        pEstNow->SetShow(bShowBtn, false);
    }
    ::InvalidateRect(m_hWnd, &m_panelRect, FALSE);
}

void CExportWizardPanel::SyncFromOptions()
{
    if (m_pOptions == NULL)
    {
        return;
    }
    for (int i = 0; i < (int)EF_Count; ++i)
    {
        CButtonCtrl* pBtn = GetBtnFormat((EExportFormat)i);
        if (pBtn != NULL)
        {
            pBtn->SetActive(i == (int)m_pOptions->Format);
        }
    }

    CTextCtrl* pTxtW = GetControl<CTextCtrl*>(ID_txtCustomW);
    CTextCtrl* pTxtH = GetControl<CTextCtrl*>(ID_txtCustomH);
    if (pTxtW != NULL && pTxtH != NULL)
    {
        CString sW, sH;
        sW.Format(L"%d", max(1, m_pOptions->CustomWidth));
        sH.Format(L"%d", max(1, m_pOptions->CustomHeight));
        pTxtW->SetText(sW);
        pTxtH->SetText(sH);
        bool bCustom = (m_pOptions->Scope == ES_CustomSize);
        pTxtW->SetShow(bCustom, false);
        pTxtH->SetShow(bCustom, false);
    }

    RebuildRows();
    m_clientRect = CRect(0, 0, 0, 0);
    RepositionAll();
    ::InvalidateRect(m_hWnd, NULL, FALSE);
}

void CExportWizardPanel::CommitTextEdits()
{
    CTextCtrl* pTxtW = GetControl<CTextCtrl*>(ID_txtCustomW);
    if (pTxtW != NULL)
    {
        pTxtW->TerminateEditMode(true);
    }
    CTextCtrl* pTxtH = GetControl<CTextCtrl*>(ID_txtCustomH);
    if (pTxtH != NULL)
    {
        pTxtH->TerminateEditMode(true);
    }
}

void CExportWizardPanel::RebuildRows()
{
    m_leftRows.clear();
    m_rightRows.clear();
    if (m_pOptions == NULL)
    {
        return;
    }
    const CExportOptions& o = *m_pOptions;

    // --- Left Column: Generic Options ---
    // Scope
    {
        RowItem r = {};
        r.Kind = RK_Cycler;
        r.Field = FLD_Scope;
        r.Label = L"Scope";
        r.Enabled = true;
        if (o.Scope == ES_ScreenView)
        {
            r.ValueText.Format(L"Screen (%dx%d)", m_screenSize.cx,
                               m_screenSize.cy);
        }
        else if (o.Scope == ES_CustomSize)
        {
            r.ValueText = L"Custom Resize";
        }
        else
        {
            r.ValueText.Format(L"Full (%dx%d)", m_origSize.cx, m_origSize.cy);
        }
        m_leftRows.push_back(r);
    }

    if (o.Scope == ES_CustomSize)
    {
        RowItem dims = {};
        dims.Kind = RK_CustomDimSlot;
        dims.Field = FLD_CustomDims;
        dims.Label = L"Dimensions";
        dims.Enabled = true;
        m_leftRows.push_back(dims);

        RowItem lockAr = {};
        lockAr.Kind = RK_Toggle;
        lockAr.Field = FLD_LockAR;
        lockAr.Label = L"Lock aspect ratio";
        lockAr.BoolVal = o.LockAspectRatio;
        lockAr.Enabled = true;
        m_leftRows.push_back(lockAr);

        RowItem flt = {};
        flt.Kind = RK_Cycler;
        flt.Field = FLD_ResizeFilter;
        flt.Label = L"Resampling";
        flt.Enabled = true;
        switch (o.ResizeFilter)
        {
            case Resize_PointFilter:
                flt.ValueText = L"Nearest";
                break;
            case Resize_SharpenLow:
                flt.ValueText = L"Sharpen Low";
                break;
            case Resize_SharpenMedium:
                flt.ValueText = L"Sharpen Med";
                break;
            case Resize_NoAliasing:
            default:
                flt.ValueText = L"High Quality";
                break;
        }
        m_leftRows.push_back(flt);
    }

    // Processing toggle
    {
        RowItem r = {};
        r.Kind = RK_Toggle;
        r.Field = FLD_ApplyProcessing;
        r.Label = L"Apply viewer adjustments";
        r.BoolVal = o.ApplyProcessing;
        r.Enabled = true;
        m_leftRows.push_back(r);
    }

    // Alpha options
    bool bFmtAlpha = CExportOptions::FormatSupportsAlpha(o.Format) &&
                     !(o.Format == EF_BMP && o.BmpBitDepthMode == 1);
    {
        RowItem r = {};
        r.Kind = RK_Toggle;
        r.Field = FLD_PreserveAlpha;
        r.Label = m_bSourceHasAlpha ? L"Preserve alpha channel"
                                    : L"Preserve alpha (source opaque)";
        r.BoolVal = o.PreserveAlpha && bFmtAlpha;
        r.Enabled = m_bSourceHasAlpha && bFmtAlpha;
        m_leftRows.push_back(r);
    }
    if (m_bSourceHasAlpha && (!o.PreserveAlpha || !bFmtAlpha))
    {
        RowItem r = {};
        r.Kind = RK_Cycler;
        r.Field = FLD_FlattenBg;
        r.Label = L"Flatten BG";
        r.Enabled = true;
        if (o.FlattenBgMode == 1)
        {
            r.ValueText = L"Black";
        }
        else if (o.FlattenBgMode == 2)
        {
            r.ValueText = L"White";
        }
        else
        {
            r.ValueText = L"Viewer BG";
        }
        m_leftRows.push_back(r);
    }

    // Metadata & ParameterDB options
    bool bFmtSupportsExif =
        (o.Format == EF_JPEG || o.Format == EF_PNG || o.Format == EF_JXL);
    if (bFmtSupportsExif)
    {
        RowItem r = {};
        r.Kind = RK_Toggle;
        r.Field = FLD_KeepEXIF;
        r.Label = m_bHasExif ? L"Keep EXIF metadata" : L"Keep EXIF (none)";
        r.BoolVal = o.KeepEXIF;
        r.Enabled = m_bHasExif;
        m_leftRows.push_back(r);

        if (m_bHasExif && o.KeepEXIF)
        {
            RowItem gps = {};
            gps.Kind = RK_Toggle;
            gps.Field = FLD_StripGPS;
            gps.Label = L"Strip GPS location tags";
            gps.BoolVal = o.StripGPS;
            gps.Enabled = true;
            m_leftRows.push_back(gps);

            if (o.Format == EF_JPEG && o.Scope != ES_ScreenView)
            {
                RowItem thumb = {};
                thumb.Kind = RK_Toggle;
                thumb.Field = FLD_UpdateThumb;
                thumb.Label = L"Update EXIF thumbnail";
                thumb.BoolVal = o.UpdateEXIFThumbnail;
                thumb.Enabled = true;
                m_leftRows.push_back(thumb);
            }
        }
    }

    if (o.Format == EF_JPEG && m_bHasComment)
    {
        RowItem cmt = {};
        cmt.Kind = RK_Toggle;
        cmt.Field = FLD_KeepComment;
        cmt.Label = L"Keep JPEG comment";
        cmt.BoolVal = o.KeepComment;
        cmt.Enabled = true;
        m_leftRows.push_back(cmt);
    }

    {
        RowItem db = {};
        db.Kind = RK_Toggle;
        db.Field = FLD_CreateParamDB;
        db.Label = L"Create ParameterDB entry";
        db.BoolVal = o.CreateParamDBEntry;
        db.Enabled = true;
        m_leftRows.push_back(db);
    }

    // --- Right Column: Codec-Specific Options ---
    {
        RowItem hdr = {};
        hdr.Kind = RK_Header;
        hdr.Label = CodecSettingsHeader(o.Format);
        hdr.Enabled = true;
        m_rightRows.push_back(hdr);
    }

    bool bEffectiveAlpha = m_bSourceHasAlpha && o.PreserveAlpha && bFmtAlpha;

    if (o.Format == EF_JPEG)
    {
        if (m_bSourceIsJpeg && m_nInputJpegQuality > 0)
        {
            RowItem mi = {};
            mi.Kind = RK_Toggle;
            mi.Field = FLD_JpegMatchInput;
            mi.Label.Format(L"Match input (Q=%d, %s)", m_nInputJpegQuality,
                            SubsamplingName(m_eInputJpegSubsampling));
            mi.BoolVal = o.JpegMatchInputQuality;
            mi.Enabled = true;
            m_rightRows.push_back(mi);
        }

        int shownQ = (o.JpegMatchInputQuality && m_bSourceIsJpeg &&
                      m_nInputJpegQuality > 0)
                         ? m_nInputJpegQuality
                         : o.JpegQuality;
        TJSAMP shownSamp = (o.JpegMatchInputQuality && m_bSourceIsJpeg &&
                            m_nInputJpegQuality > 0)
                               ? m_eInputJpegSubsampling
                               : o.JpegSubsampling;

        {
            RowItem r = {};
            r.Kind = RK_Slider;
            r.Field = FLD_JpegQuality;
            r.Label = L"Quality";
            r.IntVal = shownQ;
            r.MinVal = 1;
            r.MaxVal = 100;
            r.DefaultVal = CSettingsProvider::This().JPEGSaveQuality();
            r.ValueText.Format(L"%d", shownQ);
            r.Enabled = true;
            m_rightRows.push_back(r);
        }
        {
            RowItem r = {};
            r.Kind = RK_Cycler;
            r.Field = FLD_JpegSubsampling;
            r.Label = L"Subsampling";
            r.ValueText = SubsamplingName(shownSamp);
            r.Enabled = true;
            m_rightRows.push_back(r);
        }
        {
            RowItem r = {};
            r.Kind = RK_Toggle;
            r.Field = FLD_JpegProgressive;
            r.Label = L"Progressive scan";
            r.BoolVal = o.JpegProgressive;
            r.Enabled = true;
            m_rightRows.push_back(r);
        }
        {
            RowItem r = {};
            r.Kind = RK_Toggle;
            r.Field = FLD_JpegOptimizeHuffman;
            r.Label = L"Optimize Huffman tables";
            r.BoolVal = o.JpegOptimizeHuffman && !o.JpegArithmetic;
            r.Enabled = !o.JpegArithmetic;
            m_rightRows.push_back(r);
        }
        {
            RowItem r = {};
            r.Kind = RK_Toggle;
            r.Field = FLD_JpegArithmetic;
            r.Label = L"Arithmetic coding";
            r.BoolVal = o.JpegArithmetic;
            r.Enabled = true;
            m_rightRows.push_back(r);
        }
        {
            RowItem r = {};
            r.Kind = RK_Toggle;
            r.Field = FLD_JpegFastDCT;
            r.Label = L"Fast DCT (lower accuracy)";
            r.BoolVal = o.JpegFastDCT;
            r.Enabled = true;
            m_rightRows.push_back(r);
        }
        {
            RowItem r = {};
            r.Kind = RK_Toggle;
            r.Field = FLD_JpegKeepJFIF;
            r.Label = L"Keep JFIF DPI density";
            r.BoolVal = o.JpegKeepJFIFDensity;
            r.Enabled = true;
            m_rightRows.push_back(r);
        }
    }
    else if (o.Format == EF_PNG)
    {
        {
            RowItem r = {};
            r.Kind = RK_Slider;
            r.Field = FLD_PngCompression;
            r.Label = L"Compression";
            r.IntVal = o.PngCompressionLevel;
            r.MinVal = 0;
            r.MaxVal = 9;
            r.DefaultVal = 6;
            r.ValueText.Format(L"%d", o.PngCompressionLevel);
            r.Enabled = true;
            m_rightRows.push_back(r);
        }
        {
            static const LPCWSTR kFilters[6] = {
                L"All (Auto)", L"None", L"Sub", L"Up", L"Avg", L"Paeth"};
            RowItem r = {};
            r.Kind = RK_Cycler;
            r.Field = FLD_PngFilter;
            r.Label = L"Row filter";
            r.ValueText = kFilters[max(0, min(5, o.PngFilterMode))];
            r.Enabled = true;
            m_rightRows.push_back(r);
        }
        {
            static const LPCWSTR kStrats[5] = {L"Default", L"Filtered",
                                               L"Huffman", L"RLE", L"Fixed"};
            RowItem r = {};
            r.Kind = RK_Cycler;
            r.Field = FLD_PngStrategy;
            r.Label = L"Zlib strategy";
            r.ValueText = kStrats[max(0, min(4, o.PngZlibStrategy))];
            r.Enabled = true;
            m_rightRows.push_back(r);
        }
        {
            RowItem r = {};
            r.Kind = RK_Toggle;
            r.Field = FLD_PngInterlaced;
            r.Label = L"Interlaced (Adam7)";
            r.BoolVal = o.PngInterlaced;
            r.Enabled = true;
            m_rightRows.push_back(r);
        }
        {
            RowItem info = {};
            info.Kind = RK_Info;
            info.Label = bEffectiveAlpha ? L"Lossless 32-bit RGBA"
                                         : L"Lossless 24-bit RGB";
            info.Enabled = true;
            m_rightRows.push_back(info);
        }
    }
    else if (o.Format == EF_WEBP)
    {
        {
            static const LPCWSTR kModes[3] = {L"Lossy", L"Lossless",
                                              L"Near-Lossless"};
            RowItem r = {};
            r.Kind = RK_Cycler;
            r.Field = FLD_WebpMode;
            r.Label = L"Mode";
            r.ValueText = kModes[max(0, min(2, o.WebpMode))];
            r.Enabled = true;
            m_rightRows.push_back(r);
        }
        {
            RowItem r = {};
            r.Kind = RK_Slider;
            r.Field = FLD_WebpQuality;
            r.Label = (o.WebpMode == 1) ? L"Effort Q" : L"Quality";
            r.IntVal = o.WebpQuality;
            r.MinVal = 0;
            r.MaxVal = 100;
            r.DefaultVal = CSettingsProvider::This().WEBPSaveQuality();
            r.ValueText.Format(L"%d", o.WebpQuality);
            r.Enabled = true;
            m_rightRows.push_back(r);
        }
        if (o.WebpMode == 2)
        {
            RowItem r = {};
            r.Kind = RK_Slider;
            r.Field = FLD_WebpNearLossless;
            r.Label = L"Near-Lossless";
            r.IntVal = o.WebpNearLossless;
            r.MinVal = 0;
            r.MaxVal = 100;
            r.DefaultVal = 60;
            r.ValueText.Format(L"%d", o.WebpNearLossless);
            r.Enabled = true;
            m_rightRows.push_back(r);
        }
        {
            RowItem r = {};
            r.Kind = RK_Slider;
            r.Field = FLD_WebpMethod;
            r.Label = L"Method";
            r.IntVal = o.WebpMethod;
            r.MinVal = 0;
            r.MaxVal = 6;
            r.DefaultVal = 4;
            r.ValueText.Format(L"%d", o.WebpMethod);
            r.Enabled = true;
            m_rightRows.push_back(r);
        }
        if (o.WebpMode == 0)
        {
            static const LPCWSTR kPresets[6] = {
                L"Default", L"Picture", L"Photo", L"Drawing", L"Icon", L"Text"};
            {
                RowItem r = {};
                r.Kind = RK_Cycler;
                r.Field = FLD_WebpPreset;
                r.Label = L"Preset";
                r.ValueText = kPresets[max(0, min(5, o.WebpPreset))];
                r.Enabled = true;
                m_rightRows.push_back(r);
            }
            if (bEffectiveAlpha)
            {
                RowItem r = {};
                r.Kind = RK_Slider;
                r.Field = FLD_WebpAlphaQuality;
                r.Label = L"Alpha quality";
                r.IntVal = o.WebpAlphaQuality;
                r.MinVal = 0;
                r.MaxVal = 100;
                r.DefaultVal = 100;
                r.ValueText.Format(L"%d", o.WebpAlphaQuality);
                r.Enabled = true;
                m_rightRows.push_back(r);
            }
            {
                RowItem r = {};
                r.Kind = RK_Slider;
                r.Field = FLD_WebpSnsStrength;
                r.Label = L"SNS strength";
                r.IntVal = o.WebpSnsStrength;
                r.MinVal = 0;
                r.MaxVal = 100;
                r.DefaultVal = 50;
                r.ValueText.Format(L"%d", o.WebpSnsStrength);
                r.Enabled = true;
                m_rightRows.push_back(r);
            }
            {
                RowItem r = {};
                r.Kind = RK_Slider;
                r.Field = FLD_WebpFilterStrength;
                r.Label = L"Filter strength";
                r.IntVal = o.WebpFilterStrength;
                r.MinVal = 0;
                r.MaxVal = 100;
                r.DefaultVal = 60;
                r.ValueText.Format(L"%d", o.WebpFilterStrength);
                r.Enabled = true;
                m_rightRows.push_back(r);
            }
            {
                RowItem r = {};
                r.Kind = RK_Slider;
                r.Field = FLD_WebpPasses;
                r.Label = L"Passes";
                r.IntVal = o.WebpPasses;
                r.MinVal = 1;
                r.MaxVal = 10;
                r.DefaultVal = 1;
                r.ValueText.Format(L"%d", o.WebpPasses);
                r.Enabled = true;
                m_rightRows.push_back(r);
            }
            {
                RowItem r = {};
                r.Kind = RK_Toggle;
                r.Field = FLD_WebpSharpYUV;
                r.Label = L"Sharp YUV conversion";
                r.BoolVal = o.WebpSharpYUV;
                r.Enabled = true;
                m_rightRows.push_back(r);
            }
            {
                RowItem r = {};
                r.Kind = RK_Toggle;
                r.Field = FLD_WebpAutofilter;
                r.Label = L"Auto-adjust filter";
                r.BoolVal = o.WebpAutofilter;
                r.Enabled = true;
                m_rightRows.push_back(r);
            }
        }
        if (bEffectiveAlpha)
        {
            RowItem r = {};
            r.Kind = RK_Toggle;
            r.Field = FLD_WebpExact;
            r.Label = L"Exact RGB under transparent";
            r.BoolVal = o.WebpExact;
            r.Enabled = true;
            m_rightRows.push_back(r);
        }
    }
    else if (o.Format == EF_JXL)
    {
        {
            RowItem r = {};
            r.Kind = RK_Cycler;
            r.Field = FLD_JxlMode;
            r.Label = L"Mode";
            r.ValueText = o.JxlLossless ? L"Lossless" : L"Lossy";
            r.Enabled = true;
            m_rightRows.push_back(r);
        }
        if (!o.JxlLossless)
        {
            RowItem r = {};
            r.Kind = RK_Slider;
            r.Field = FLD_JxlQuality;
            r.Label = L"Quality";
            r.IntVal = o.JxlQuality;
            r.MinVal = 0;
            r.MaxVal = 100;
            r.DefaultVal = CSettingsProvider::This().JXLQuality();
            float dist = JxlReader::DistanceFromQuality(o.JxlQuality);
            r.ValueText.Format(L"%d (d=%.2f)", o.JxlQuality, dist);
            r.Enabled = true;
            m_rightRows.push_back(r);
        }
        {
            RowItem r = {};
            r.Kind = RK_Slider;
            r.Field = FLD_JxlEffort;
            r.Label = L"Effort";
            r.IntVal = o.JxlEffort;
            r.MinVal = 1;
            r.MaxVal = 10;
            r.DefaultVal = CSettingsProvider::This().JXLEffort();
            r.ValueText.Format(L"%d", o.JxlEffort);
            r.Enabled = true;
            m_rightRows.push_back(r);
        }
        {
            RowItem r = {};
            r.Kind = RK_Slider;
            r.Field = FLD_JxlDecodingSpeed;
            r.Label = L"Decode speed";
            r.IntVal = o.JxlDecodingSpeed;
            r.MinVal = 0;
            r.MaxVal = 4;
            r.DefaultVal = 0;
            r.ValueText.Format(L"%d", o.JxlDecodingSpeed);
            r.Enabled = true;
            m_rightRows.push_back(r);
        }
        if (!o.JxlLossless)
        {
            {
                RowItem r = {};
                r.Kind = RK_Cycler;
                r.Field = FLD_JxlModularMode;
                r.Label = L"Coding mode";
                r.ValueText =
                    (o.JxlModularMode == 0)
                        ? L"VarDCT"
                        : ((o.JxlModularMode == 1) ? L"Modular" : L"Auto");
                r.Enabled = true;
                m_rightRows.push_back(r);
            }
            {
                RowItem r = {};
                r.Kind = RK_Cycler;
                r.Field = FLD_JxlEpf;
                r.Label = L"EPF filter";
                if (o.JxlEpf < 0)
                {
                    r.ValueText = L"Auto";
                }
                else if (o.JxlEpf == 0)
                {
                    r.ValueText = L"0 (Off)";
                }
                else
                {
                    r.ValueText.Format(L"%d", o.JxlEpf);
                }
                r.Enabled = true;
                m_rightRows.push_back(r);
            }
            {
                RowItem r = {};
                r.Kind = RK_Cycler;
                r.Field = FLD_JxlGaborish;
                r.Label = L"Gaborish";
                r.ValueText = (o.JxlGaborish == 0)
                                  ? L"Off"
                                  : ((o.JxlGaborish == 1) ? L"On" : L"Auto");
                r.Enabled = true;
                m_rightRows.push_back(r);
            }
            {
                RowItem r = {};
                r.Kind = RK_Toggle;
                r.Field = FLD_JxlProgressiveAC;
                r.Label = L"Progressive AC";
                r.BoolVal = o.JxlProgressiveAC;
                r.Enabled = true;
                m_rightRows.push_back(r);
            }
        }
        if (m_bHasExif && o.KeepEXIF)
        {
            RowItem r = {};
            r.Kind = RK_Slider;
            r.Field = FLD_JxlBrotliEffort;
            r.Label = L"Brotli effort";
            r.IntVal = o.JxlBrotliEffort;
            r.MinVal = 0;
            r.MaxVal = 11;
            r.DefaultVal = 9;
            r.ValueText.Format(L"%d", o.JxlBrotliEffort);
            r.Enabled = true;
            m_rightRows.push_back(r);
        }
        if (bEffectiveAlpha)
        {
            RowItem r = {};
            r.Kind = RK_Toggle;
            r.Field = FLD_JxlKeepInvisible;
            r.Label = L"Keep invisible RGB";
            r.BoolVal = o.JxlKeepInvisible;
            r.Enabled = true;
            m_rightRows.push_back(r);
        }
    }
    else if (o.Format == EF_TIFF)
    {
        static const LPCWSTR kTiffComp[3] = {L"LZW", L"None", L"RLE"};
        RowItem r = {};
        r.Kind = RK_Cycler;
        r.Field = FLD_TiffCompression;
        r.Label = L"Compression";
        r.ValueText = kTiffComp[max(0, min(2, o.TiffCompression))];
        r.Enabled = true;
        m_rightRows.push_back(r);

        RowItem info = {};
        info.Kind = RK_Info;
        info.Label = bEffectiveAlpha ? L"Lossless 32-bit ARGB TIFF"
                                     : L"Lossless 24-bit RGB TIFF";
        info.Enabled = true;
        m_rightRows.push_back(info);
    }
    else if (o.Format == EF_BMP)
    {
        static const LPCWSTR kBmpDepth[3] = {L"Auto (24/32)", L"24-bit RGB",
                                             L"32-bit BGRA"};
        RowItem r = {};
        r.Kind = RK_Cycler;
        r.Field = FLD_BmpBitDepth;
        r.Label = L"Bit depth";
        r.ValueText = kBmpDepth[max(0, min(2, o.BmpBitDepthMode))];
        r.Enabled = true;
        m_rightRows.push_back(r);

        RowItem info = {};
        info.Kind = RK_Info;
        info.Label = L"Uncompressed Windows BMP";
        info.Enabled = true;
        m_rightRows.push_back(info);
    }
    else if (o.Format == EF_QOI)
    {
        RowItem r = {};
        r.Kind = RK_Cycler;
        r.Field = FLD_QoiColorspace;
        r.Label = L"Colorspace";
        r.ValueText = o.QoiLinearColorspace ? L"Linear" : L"sRGB";
        r.Enabled = true;
        m_rightRows.push_back(r);

        RowItem info = {};
        info.Kind = RK_Info;
        info.Label = bEffectiveAlpha ? L"Lossless 4-channel RGBA QOI"
                                     : L"Lossless 3-channel RGB QOI";
        info.Enabled = true;
        m_rightRows.push_back(info);
    }
}

CRect CExportWizardPanel::PanelRect()
{
    CRect clientRect;
    ::GetClientRect(m_hWnd, &clientRect);
    if (clientRect != m_clientRect)
    {
        m_clientRect = clientRect;
        int nPrefW = HelpersGUI::ScaleToScreen(EW_PREFERRED_WIDTH);
        int nMinW = HelpersGUI::ScaleToScreen(EW_MIN_WIDTH);
        int nAvailW = max(280, clientRect.Width() - m_nBorder * 2);
        int nPanelW = min(nPrefW, nAvailW);
        if (nAvailW >= nMinW)
        {
            nPanelW = max(nMinW, nPanelW);
        }

        int nMaxRows = max((int)m_leftRows.size(), (int)m_rightRows.size());
        nMaxRows = max(nMaxRows, 9);
        int nBodyH = nMaxRows * m_nRowH + m_nGap * 2;
        int nPanelH = m_nBorder * 2 + m_nHeaderH + m_nGap + m_nFormatBarH +
                      m_nGap + nBodyH + m_nGap + m_nEstBarH + m_nGap +
                      m_nFooterH;
        int nAvailH = max(240, clientRect.Height() - m_nBorder * 2);
        if (nPanelH > nAvailH)
        {
            nPanelH = nAvailH;
        }

        int nLeft = clientRect.left + (clientRect.Width() - nPanelW) / 2;
        int nTop = clientRect.top + (clientRect.Height() - nPanelH) / 2;
        m_panelRect = CRect(nLeft, nTop, nLeft + nPanelW, nTop + nPanelH);
        RepositionAll();
    }
    return m_panelRect;
}

void CExportWizardPanel::RequestRepositioning()
{
    m_clientRect = CRect(0, 0, 0, 0);
}

void CExportWizardPanel::RepositionAll()
{
    if (m_panelRect.IsRectEmpty())
    {
        return;
    }

    int innerLeft = m_panelRect.left + m_nBorder;
    int innerRight = m_panelRect.right - m_nBorder;
    int y = m_panelRect.top + m_nBorder;

    // Header
    m_headerRect = CRect(innerLeft, y, innerRight, y + m_nHeaderH);
    CButtonCtrl* pClose = GetBtnClose();
    if (pClose != NULL)
    {
        int nBtnS = m_nHeaderH - 2;
        pClose->SetPosition(
            CRect(innerRight - nBtnS, y + 1, innerRight, y + 1 + nBtnS));
    }
    y += m_nHeaderH + m_nGap;

    // Format tabs across full width
    int nTotalW = innerRight - innerLeft;
    int nFmtGap = max(4, m_nGap);
    int nTabW = (nTotalW - nFmtGap * ((int)EF_Count - 1)) / (int)EF_Count;
    int x = innerLeft;
    for (int i = 0; i < (int)EF_Count; ++i)
    {
        CButtonCtrl* pBtn = GetBtnFormat((EExportFormat)i);
        if (pBtn != NULL)
        {
            int right = (i == (int)EF_Count - 1) ? innerRight : (x + nTabW);
            pBtn->SetPosition(CRect(x, y, right, y + m_nFormatBarH));
            x = right + nFmtGap;
        }
    }
    y += m_nFormatBarH + m_nGap;

    // Footer & Estimator strip anchored at bottom
    int bottomY = m_panelRect.bottom - m_nBorder;
    m_footerRect = CRect(innerLeft, bottomY - m_nFooterH, innerRight, bottomY);
    m_estBarRect = CRect(innerLeft, m_footerRect.top - m_nGap - m_nEstBarH,
                         innerRight, m_footerRect.top - m_nGap);

    // Body columns between format bar and estimator strip
    int bodyBottom = m_estBarRect.top - m_nGap;
    int colGap = m_nBorder * 2;
    int leftColW = (nTotalW - colGap) * 46 / 100;
    m_leftColRect = CRect(innerLeft, y, innerLeft + leftColW, bodyBottom);
    m_rightColRect =
        CRect(m_leftColRect.right + colGap, y, innerRight, bodyBottom);

    LayoutRows();

    // Estimator "Estimate anyway" button on right of estimator strip
    CButtonCtrl* pEstNow = GetBtnEstimateNow();
    if (pEstNow != NULL)
    {
        CSize sz = pEstNow->GetMinSize();
        int btnW = max(sz.cx + HelpersGUI::ScaleToScreen(10),
                       HelpersGUI::ScaleToScreen(110));
        int btnH = min(m_nEstBarH - 2, max(sz.cy, m_nRowH));
        int btnY = m_estBarRect.top + (m_estBarRect.Height() - btnH) / 2;
        pEstNow->SetPosition(
            CRect(innerRight - btnW, btnY, innerRight, btnY + btnH));
    }

    // Footer buttons
    CButtonCtrl* pReset = GetBtnResetDefaults();
    if (pReset != NULL)
    {
        CSize sz = pReset->GetMinSize();
        int w = max(sz.cx + HelpersGUI::ScaleToScreen(10),
                    HelpersGUI::ScaleToScreen(105));
        pReset->SetPosition(CRect(innerLeft, m_footerRect.top, innerLeft + w,
                                  m_footerRect.bottom));
    }

    int rx = innerRight;
    CButtonCtrl* pExport = GetBtnExport();
    if (pExport != NULL)
    {
        CSize sz = pExport->GetMinSize();
        int w = max(sz.cx + HelpersGUI::ScaleToScreen(18),
                    HelpersGUI::ScaleToScreen(105));
        pExport->SetPosition(
            CRect(rx - w, m_footerRect.top, rx, m_footerRect.bottom));
        rx -= w + m_nGap * 2;
    }
    CButtonCtrl* pCancel = GetBtnCancel();
    if (pCancel != NULL)
    {
        CSize sz = pCancel->GetMinSize();
        int w = max(sz.cx + HelpersGUI::ScaleToScreen(14),
                    HelpersGUI::ScaleToScreen(80));
        pCancel->SetPosition(
            CRect(rx - w, m_footerRect.top, rx, m_footerRect.bottom));
    }
}

void CExportWizardPanel::LayoutRows()
{
    int ly = m_leftColRect.top + 2;
    int labelWLeft = m_leftColRect.Width() * 44 / 100;
    for (size_t i = 0; i < m_leftRows.size(); ++i)
    {
        RowItem& r = m_leftRows[i];
        r.Rect =
            CRect(m_leftColRect.left, ly, m_leftColRect.right, ly + m_nRowH);
        if (r.Kind == RK_Cycler)
        {
            r.InteractiveRect = CRect(r.Rect.left + labelWLeft, r.Rect.top + 1,
                                      r.Rect.right, r.Rect.bottom - 1);
        }
        else if (r.Kind == RK_Toggle)
        {
            r.InteractiveRect = r.Rect;
        }
        else if (r.Kind == RK_CustomDimSlot)
        {
            r.InteractiveRect = CRect(r.Rect.left + labelWLeft, r.Rect.top,
                                      r.Rect.right, r.Rect.bottom);
            CTextCtrl* pTxtW = GetControl<CTextCtrl*>(ID_txtCustomW);
            CTextCtrl* pTxtH = GetControl<CTextCtrl*>(ID_txtCustomH);
            if (pTxtW != NULL && pTxtH != NULL)
            {
                int boxW = max(HelpersGUI::ScaleToScreen(52),
                               (r.InteractiveRect.Width() -
                                HelpersGUI::ScaleToScreen(22)) /
                                   2);
                int midGap = HelpersGUI::ScaleToScreen(20);
                pTxtW->SetPosition(CRect(r.InteractiveRect.left, r.Rect.top + 2,
                                         r.InteractiveRect.left + boxW,
                                         r.Rect.bottom - 1));
                pTxtH->SetPosition(CRect(
                    r.InteractiveRect.left + boxW + midGap, r.Rect.top + 2,
                    r.InteractiveRect.left + boxW * 2 + midGap,
                    r.Rect.bottom - 1));
            }
        }
        else
        {
            r.InteractiveRect = CRect(0, 0, 0, 0);
        }
        ly += m_nRowH;
    }

    int ry = m_rightColRect.top + 2;
    int labelWRight = m_rightColRect.Width() * 38 / 100;
    int valWRight = HelpersGUI::ScaleToScreen(72);
    for (size_t i = 0; i < m_rightRows.size(); ++i)
    {
        RowItem& r = m_rightRows[i];
        r.Rect =
            CRect(m_rightColRect.left, ry, m_rightColRect.right, ry + m_nRowH);
        if (r.Kind == RK_Slider)
        {
            int trackLeft = r.Rect.left + labelWRight;
            int trackRight = max(trackLeft + 40, r.Rect.right - valWRight);
            r.InteractiveRect =
                CRect(trackLeft, r.Rect.top + 1, trackRight, r.Rect.bottom - 1);
        }
        else if (r.Kind == RK_Cycler)
        {
            r.InteractiveRect = CRect(r.Rect.left + labelWRight, r.Rect.top + 1,
                                      r.Rect.right, r.Rect.bottom - 1);
        }
        else if (r.Kind == RK_Toggle)
        {
            r.InteractiveRect = r.Rect;
        }
        else
        {
            r.InteractiveRect = CRect(0, 0, 0, 0);
        }
        ry += m_nRowH;
    }
}

void CExportWizardPanel::DrawBorderedText(CDC& dc,
                                          LPCWSTR sText,
                                          const CRect& rect,
                                          COLORREF color,
                                          UINT nFlags) const
{
    if (sText == NULL || sText[0] == 0)
    {
        return;
    }
    dc.SetBkMode(TRANSPARENT);
    dc.SetTextColor(RGB(0, 0, 0));
    CRect rShadow = rect;
    rShadow.OffsetRect(1, 1);
    dc.DrawText(sText, (int)wcslen(sText), &rShadow, nFlags);
    dc.SetTextColor(color);
    CRect rDraw = rect;
    dc.DrawText(sText, (int)wcslen(sText), &rDraw, nFlags);
}

void CExportWizardPanel::DrawCheckbox(CDC& dc,
                                      const CRect& box,
                                      bool bChecked,
                                      bool bHighlight,
                                      bool bEnabled) const
{
    COLORREF col =
        !bEnabled ? RGB(130, 130, 130)
                  : (bHighlight ? CSettingsProvider::This().ColorHighlight()
                                : CSettingsProvider::This().ColorGUI());
    HPEN hPen = ::CreatePen(PS_SOLID, 1, col);
    HPEN hOldPen = dc.SelectPen(hPen);
    dc.SelectStockBrush(HOLLOW_BRUSH);
    HelpersGUI::DrawRectangle(dc, box);
    if (bChecked)
    {
        dc.MoveTo(box.left + 2, box.top + box.Height() / 2);
        dc.LineTo(box.left + box.Width() * 2 / 5, box.bottom - 3);
        dc.LineTo(box.right - 2, box.top + 2);
    }
    dc.SelectPen(hOldPen);
    ::DeleteObject(hPen);
}

void CExportWizardPanel::DrawRow(CDC& dc,
                                 const RowItem& row,
                                 const CPoint& offset,
                                 bool bHovered,
                                 bool bDragging) const
{
    CRect r = row.Rect;
    r.OffsetRect(offset);
    CRect rInt = row.InteractiveRect;
    rInt.OffsetRect(offset);

    COLORREF colGui = CSettingsProvider::This().ColorGUI();
    COLORREF colHi = CSettingsProvider::This().ColorHighlight();
    COLORREF colSel = CSettingsProvider::This().ColorSelected();
    COLORREF colDim = RGB(145, 145, 145);

    if (row.Kind == RK_Header)
    {
        if (m_hBoldFont == NULL)
        {
            m_hBoldFont = HelpersGUI::CreateBoldFontOfSelectedFont(dc);
        }
        HFONT hOldFont =
            (m_hBoldFont != NULL) ? dc.SelectFont(m_hBoldFont) : NULL;
        DrawBorderedText(dc, row.Label, r, colGui,
                         DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (hOldFont != NULL)
        {
            dc.SelectFont(hOldFont);
        }
        return;
    }

    if (row.Kind == RK_Info)
    {
        DrawBorderedText(dc, row.Label, r, colDim,
                         DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                             DT_END_ELLIPSIS | DT_NOPREFIX);
        return;
    }

    if (row.Kind == RK_CustomDimSlot)
    {
        CRect rLbl(r.left, r.top, rInt.left - 4, r.bottom);
        DrawBorderedText(dc, row.Label, rLbl, colGui,
                         DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        CTextCtrl* pTxtW =
            const_cast<CExportWizardPanel*>(this)->GetControl<CTextCtrl*>(
                ID_txtCustomW);
        CTextCtrl* pTxtH =
            const_cast<CExportWizardPanel*>(this)->GetControl<CTextCtrl*>(
                ID_txtCustomH);
        if (pTxtW != NULL && pTxtH != NULL)
        {
            CRect rw = pTxtW->GetPosition();
            CRect rh = pTxtH->GetPosition();
            rw.OffsetRect(offset);
            rh.OffsetRect(offset);
            HPEN hPen = ::CreatePen(PS_SOLID, 1, RGB(120, 120, 120));
            HPEN hOld = dc.SelectPen(hPen);
            dc.SelectStockBrush(HOLLOW_BRUSH);
            CRect rwBox = rw;
            rwBox.InflateRect(2, 0);
            CRect rhBox = rh;
            rhBox.InflateRect(2, 0);
            HelpersGUI::DrawRectangle(dc, rwBox);
            HelpersGUI::DrawRectangle(dc, rhBox);
            dc.SelectPen(hOld);
            ::DeleteObject(hPen);

            CRect rX(rwBox.right, r.top, rhBox.left, r.bottom);
            DrawBorderedText(
                dc, L"x", rX, colDim,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
        return;
    }

    if (row.Kind == RK_Toggle)
    {
        int boxS = HelpersGUI::ScaleToScreen(12);
        CRect box(r.left + 1, r.top + (r.Height() - boxS) / 2,
                  r.left + 1 + boxS, r.top + (r.Height() - boxS) / 2 + boxS);
        DrawCheckbox(dc, box, row.BoolVal, bHovered && row.Enabled,
                     row.Enabled);
        CRect rLbl(box.right + HelpersGUI::ScaleToScreen(7), r.top, r.right,
                   r.bottom);
        COLORREF textCol = !row.Enabled ? colDim : (bHovered ? colHi : colGui);
        DrawBorderedText(dc, row.Label, rLbl, textCol,
                         DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                             DT_END_ELLIPSIS | DT_NOPREFIX);
        return;
    }

    if (row.Kind == RK_Cycler)
    {
        CRect rLbl(r.left, r.top, rInt.left - 4, r.bottom);
        DrawBorderedText(dc, row.Label, rLbl, row.Enabled ? colGui : colDim,
                         DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                             DT_END_ELLIPSIS | DT_NOPREFIX);

        COLORREF borderCol = !row.Enabled
                                 ? RGB(85, 85, 85)
                                 : (bHovered ? colHi : RGB(120, 120, 120));
        HPEN hPen = ::CreatePen(PS_SOLID, 1, borderCol);
        HPEN hOld = dc.SelectPen(hPen);
        dc.SelectStockBrush(HOLLOW_BRUSH);
        HelpersGUI::DrawRectangle(dc, rInt);
        dc.SelectPen(hOld);
        ::DeleteObject(hPen);

        COLORREF valCol = !row.Enabled ? colDim : (bHovered ? colHi : colGui);
        int chevW = HelpersGUI::ScaleToScreen(14);
        CRect rLeft(rInt.left + 2, rInt.top, rInt.left + chevW, rInt.bottom);
        CRect rRight(rInt.right - chevW, rInt.top, rInt.right - 2, rInt.bottom);
        CRect rMid(rLeft.right, rInt.top, rRight.left, rInt.bottom);
        DrawBorderedText(dc, L"<", rLeft, bHovered ? colHi : colDim,
                         DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        DrawBorderedText(dc, row.ValueText, rMid, valCol,
                         DT_CENTER | DT_VCENTER | DT_SINGLELINE |
                             DT_END_ELLIPSIS | DT_NOPREFIX);
        DrawBorderedText(dc, L">", rRight, bHovered ? colHi : colDim,
                         DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        return;
    }

    if (row.Kind == RK_Slider)
    {
        CRect rLbl(r.left, r.top, rInt.left - 4, r.bottom);
        DrawBorderedText(dc, row.Label, rLbl, row.Enabled ? colGui : colDim,
                         DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                             DT_END_ELLIPSIS | DT_NOPREFIX);

        int padX = HelpersGUI::ScaleToScreen(4);
        int trackL = rInt.left + padX;
        int trackR = rInt.right - padX;
        int midY = (rInt.top + rInt.bottom) / 2;

        // Track background
        HPEN hBgPen = ::CreatePen(PS_SOLID, 2, RGB(95, 95, 95));
        HPEN hOld = dc.SelectPen(hBgPen);
        dc.MoveTo(trackL, midY);
        dc.LineTo(trackR, midY);
        dc.SelectPen(hOld);
        ::DeleteObject(hBgPen);

        // Filled portion & thumb
        double t = 0.0;
        if (row.MaxVal > row.MinVal)
        {
            t = (double)(row.IntVal - row.MinVal) /
                (double)(row.MaxVal - row.MinVal);
            t = max(0.0, min(1.0, t));
        }
        int thumbX = trackL + (int)((trackR - trackL) * t + 0.5);
        COLORREF fillCol =
            !row.Enabled ? colDim : ((bHovered || bDragging) ? colHi : colSel);
        HPEN hFillPen = ::CreatePen(PS_SOLID, 2, fillCol);
        hOld = dc.SelectPen(hFillPen);
        dc.MoveTo(trackL, midY);
        dc.LineTo(thumbX, midY);
        dc.SelectPen(hOld);
        ::DeleteObject(hFillPen);

        int thW = HelpersGUI::ScaleToScreen(4);
        int thH = HelpersGUI::ScaleToScreen(6);
        CRect rThumb(thumbX - thW, midY - thH, thumbX + thW, midY + thH);
        HBRUSH hBr = ::CreateSolidBrush(fillCol);
        dc.FillRect(&rThumb, hBr);
        ::DeleteObject(hBr);

        // Value readout on right
        CRect rVal(rInt.right + 4, r.top, r.right, r.bottom);
        DrawBorderedText(dc, row.ValueText, rVal,
                         (bHovered || bDragging) ? colHi : colGui,
                         DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
}

void CExportWizardPanel::OnPaint(CDC& dc, const CPoint& offset)
{
    PanelRect();
    HelpersGUI::SelectDefaultGUIFont(dc);

    // Header title + source info
    CRect rHdr = m_headerRect;
    rHdr.OffsetRect(offset);
    CButtonCtrl* pClose = GetBtnClose();
    int closeLeft = (pClose != NULL)
                        ? (pClose->GetPosition().left + offset.x - m_nGap)
                        : rHdr.right;

    if (m_hBoldFont == NULL)
    {
        m_hBoldFont = HelpersGUI::CreateBoldFontOfSelectedFont(dc);
    }
    HFONT hOldTitleFont =
        (m_hBoldFont != NULL) ? dc.SelectFont(m_hBoldFont) : NULL;
    CString sTitle = CNLS::GetString(L"Export Processed Image (Wizard)");
    CRect rTitle(rHdr.left, rHdr.top, closeLeft, rHdr.bottom);
    DrawBorderedText(dc, sTitle, rTitle, CSettingsProvider::This().ColorGUI(),
                     DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    if (hOldTitleFont != NULL)
    {
        dc.SelectFont(hOldTitleFont);
    }

    // Right-aligned source summary in header
    CString sSrcBytes;
    FormatBytesShort(sSrcBytes, m_nSourceFileBytes);
    CString sSrcInfo;
    sSrcInfo.Format(L"Source: %dx%d  |  %s  |  %s", m_origSize.cx,
                    m_origSize.cy, (LPCWSTR)sSrcBytes,
                    m_bSourceHasAlpha ? L"Alpha" : L"Opaque");
    CRect rSrcInfo(rHdr.left + HelpersGUI::ScaleToScreen(240), rHdr.top,
                   closeLeft, rHdr.bottom);
    DrawBorderedText(
        dc, sSrcInfo, rSrcInfo, RGB(180, 180, 180),
        DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

    // Vertical divider between left & right columns
    {
        int divX = (m_leftColRect.right + m_rightColRect.left) / 2 + offset.x;
        HPEN hPen = ::CreatePen(PS_SOLID, 1, RGB(85, 85, 85));
        HPEN hOld = dc.SelectPen(hPen);
        dc.MoveTo(divX, m_leftColRect.top + offset.y);
        dc.LineTo(divX, m_leftColRect.bottom + offset.y);
        dc.SelectPen(hOld);
        ::DeleteObject(hPen);
    }

    // Left & right column rows
    for (size_t i = 0; i < m_leftRows.size(); ++i)
    {
        bool bHov = (m_nHoverCol == 0 && m_nHoverRow == (int)i);
        bool bDrg = (m_nDragCol == 0 && m_nDragRow == (int)i);
        DrawRow(dc, m_leftRows[i], offset, bHov, bDrg);
    }
    for (size_t i = 0; i < m_rightRows.size(); ++i)
    {
        bool bHov = (m_nHoverCol == 1 && m_nHoverRow == (int)i);
        bool bDrg = (m_nDragCol == 1 && m_nDragRow == (int)i);
        DrawRow(dc, m_rightRows[i], offset, bHov, bDrg);
    }

    // Estimator strip border + readout
    CRect rEst = m_estBarRect;
    rEst.OffsetRect(offset);
    {
        HPEN hPen = ::CreatePen(PS_SOLID, 1, RGB(90, 90, 90));
        HPEN hOld = dc.SelectPen(hPen);
        dc.MoveTo(rEst.left, rEst.top);
        dc.LineTo(rEst.right, rEst.top);
        dc.MoveTo(rEst.left, rEst.bottom);
        dc.LineTo(rEst.right, rEst.bottom);
        dc.SelectPen(hOld);
        ::DeleteObject(hPen);
    }

    int estTextRight = rEst.right;
    CButtonCtrl* pEstNow = GetBtnEstimateNow();
    if (pEstNow != NULL && pEstNow->IsShown())
    {
        estTextRight = pEstNow->GetPosition().left + offset.x - m_nGap;
    }
    CRect rEstText(rEst.left + 2, rEst.top + 2, estTextRight, rEst.bottom - 2);

    COLORREF colGui = CSettingsProvider::This().ColorGUI();
    if (m_eEstStatus == EES_DisabledSlowEffort)
    {
        DrawBorderedText(dc, L"Est: (estimation disabled for effort 9-10)",
                         rEstText, RGB(240, 200, 100),
                         DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                             DT_END_ELLIPSIS | DT_NOPREFIX);
    }
    else if (m_eEstStatus == EES_Estimating)
    {
        DrawBorderedText(dc, L"Est: Estimating size & quality...", rEstText,
                         RGB(190, 210, 240),
                         DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    else if (m_eEstStatus == EES_Error)
    {
        DrawBorderedText(dc, L"Est: Estimation failed", rEstText,
                         RGB(245, 110, 110),
                         DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    else if (m_eEstStatus == EES_Ready)
    {
        CString sSize;
        FormatBytesShort(sSize, (__int64)m_nEstBytes);
        CString sDelta;
        if (m_nSourceFileBytes > 0)
        {
            double pct = ((double)m_nEstBytes - (double)m_nSourceFileBytes) *
                         100.0 / (double)m_nSourceFileBytes;
            sDelta.Format(L" (%+.1f%%)", pct);
        }

        CString sPrefix;
        sPrefix.Format(L"Est: %s%s", (LPCWSTR)sSize, (LPCWSTR)sDelta);
        if (m_bEstIsLossless)
        {
            CString sFull;
            sFull.Format(L"%s  |  Lossless  |  %.0f ms", (LPCWSTR)sPrefix,
                         m_dEstTotalMs);
            DrawBorderedText(dc, sFull, rEstText, RGB(140, 230, 165),
                             DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                                 DT_END_ELLIPSIS | DT_NOPREFIX);
        }
        else if (m_bEstHasSSIM2)
        {
            LPCWSTR sBadge = L"";
            COLORREF badgeCol = colGui;
            GetSSIM2Rating(m_dEstSSIM2Score, sBadge, badgeCol);

            CString sPart1;
            sPart1.Format(L"%s  |  SSIMULACRA2: %.2f ", (LPCWSTR)sPrefix,
                          m_dEstSSIM2Score);
            DrawBorderedText(
                dc, sPart1, rEstText, colGui,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

            CSize sz1(0, 0);
            ::GetTextExtentPoint32(dc, sPart1, sPart1.GetLength(), &sz1);
            CString sPart2;
            sPart2.Format(L"[%s]", sBadge);
            CRect rBadge(rEstText.left + sz1.cx, rEstText.top, rEstText.right,
                         rEstText.bottom);
            if (rBadge.left < rBadge.right)
            {
                HFONT hOldBadgeFont =
                    (m_hBoldFont != NULL) ? dc.SelectFont(m_hBoldFont) : NULL;
                DrawBorderedText(
                    dc, sPart2, rBadge, badgeCol,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                CSize sz2(0, 0);
                ::GetTextExtentPoint32(dc, sPart2, sPart2.GetLength(), &sz2);
                if (hOldBadgeFont != NULL)
                {
                    dc.SelectFont(hOldBadgeFont);
                }

                CString sPart3;
                sPart3.Format(L"  |  %.0f ms", m_dEstTotalMs);
                CRect rTail(rBadge.left + sz2.cx, rEstText.top, rEstText.right,
                            rEstText.bottom);
                if (rTail.left < rTail.right)
                {
                    DrawBorderedText(dc, sPart3, rTail, RGB(180, 180, 180),
                                     DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                                         DT_END_ELLIPSIS | DT_NOPREFIX);
                }
            }
        }
        else
        {
            CString sFull;
            sFull.Format(L"%s  |  %.0f ms", (LPCWSTR)sPrefix, m_dEstTotalMs);
            DrawBorderedText(dc, sFull, rEstText, colGui,
                             DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                                 DT_END_ELLIPSIS | DT_NOPREFIX);
        }
    }

    // Paint standard CUICtrl buttons and text controls + frame
    CPanel::OnPaint(dc, offset);
}

bool CExportWizardPanel::ApplySliderX(RowItem& row, int nX)
{
    int padX = HelpersGUI::ScaleToScreen(4);
    int trackL = row.InteractiveRect.left + padX;
    int trackR = row.InteractiveRect.right - padX;
    if (trackR <= trackL)
    {
        return false;
    }
    double t = (double)(nX - trackL) / (double)(trackR - trackL);
    t = max(0.0, min(1.0, t));
    int nVal = row.MinVal + (int)((row.MaxVal - row.MinVal) * t + 0.5);
    nVal = max(row.MinVal, min(row.MaxVal, nVal));
    if (nVal == row.IntVal)
    {
        return false;
    }
    row.IntVal = nVal;
    return SetSliderField(row.Field, nVal);
}

bool CExportWizardPanel::SetSliderField(EFieldId field, int nNewValue)
{
    if (m_pOptions == NULL)
    {
        return false;
    }
    CExportOptions& o = *m_pOptions;
    switch (field)
    {
        case FLD_JpegQuality:
            o.JpegMatchInputQuality = false;
            o.JpegQuality = max(1, min(100, nNewValue));
            return true;
        case FLD_PngCompression:
            o.PngCompressionLevel = max(0, min(9, nNewValue));
            return true;
        case FLD_WebpQuality:
            o.WebpQuality = max(0, min(100, nNewValue));
            return true;
        case FLD_WebpNearLossless:
            o.WebpNearLossless = max(0, min(100, nNewValue));
            return true;
        case FLD_WebpMethod:
            o.WebpMethod = max(0, min(6, nNewValue));
            return true;
        case FLD_WebpAlphaQuality:
            o.WebpAlphaQuality = max(0, min(100, nNewValue));
            return true;
        case FLD_WebpSnsStrength:
            o.WebpSnsStrength = max(0, min(100, nNewValue));
            return true;
        case FLD_WebpFilterStrength:
            o.WebpFilterStrength = max(0, min(100, nNewValue));
            return true;
        case FLD_WebpPasses:
            o.WebpPasses = max(1, min(10, nNewValue));
            return true;
        case FLD_JxlQuality:
            o.JxlQuality = max(0, min(100, nNewValue));
            return true;
        case FLD_JxlEffort:
            o.JxlEffort = max(1, min(10, nNewValue));
            return true;
        case FLD_JxlDecodingSpeed:
            o.JxlDecodingSpeed = max(0, min(4, nNewValue));
            return true;
        case FLD_JxlBrotliEffort:
            o.JxlBrotliEffort = max(0, min(11, nNewValue));
            return true;
        default:
            return false;
    }
}

void CExportWizardPanel::ToggleField(EFieldId field)
{
    if (m_pOptions == NULL)
    {
        return;
    }
    CExportOptions& o = *m_pOptions;
    bool bGeomChanged = false;
    switch (field)
    {
        case FLD_LockAR:
            o.LockAspectRatio = !o.LockAspectRatio;
            if (o.LockAspectRatio && m_origSize.cx > 0 && m_origSize.cy > 0)
            {
                o.CustomHeight =
                    max(1, (int)((double)o.CustomWidth * (double)m_origSize.cy /
                                     (double)m_origSize.cx +
                                 0.5));
                bGeomChanged = true;
            }
            break;
        case FLD_ApplyProcessing:
            o.ApplyProcessing = !o.ApplyProcessing;
            bGeomChanged = true;
            break;
        case FLD_PreserveAlpha:
            o.PreserveAlpha = !o.PreserveAlpha;
            bGeomChanged = true;
            break;
        case FLD_KeepEXIF:
            o.KeepEXIF = !o.KeepEXIF;
            break;
        case FLD_StripGPS:
            o.StripGPS = !o.StripGPS;
            break;
        case FLD_UpdateThumb:
            o.UpdateEXIFThumbnail = !o.UpdateEXIFThumbnail;
            break;
        case FLD_KeepComment:
            o.KeepComment = !o.KeepComment;
            break;
        case FLD_CreateParamDB:
            o.CreateParamDBEntry = !o.CreateParamDBEntry;
            break;
        case FLD_JpegMatchInput:
            o.JpegMatchInputQuality = !o.JpegMatchInputQuality;
            if (o.JpegMatchInputQuality && m_nInputJpegQuality > 0)
            {
                o.JpegQuality = m_nInputJpegQuality;
                o.JpegSubsampling = m_eInputJpegSubsampling;
            }
            break;
        case FLD_JpegProgressive:
            o.JpegProgressive = !o.JpegProgressive;
            break;
        case FLD_JpegOptimizeHuffman:
            o.JpegOptimizeHuffman = !o.JpegOptimizeHuffman;
            if (o.JpegOptimizeHuffman)
            {
                o.JpegArithmetic = false;
            }
            break;
        case FLD_JpegArithmetic:
            o.JpegArithmetic = !o.JpegArithmetic;
            if (o.JpegArithmetic)
            {
                o.JpegOptimizeHuffman = false;
            }
            break;
        case FLD_JpegFastDCT:
            o.JpegFastDCT = !o.JpegFastDCT;
            break;
        case FLD_JpegKeepJFIF:
            o.JpegKeepJFIFDensity = !o.JpegKeepJFIFDensity;
            break;
        case FLD_PngInterlaced:
            o.PngInterlaced = !o.PngInterlaced;
            break;
        case FLD_WebpSharpYUV:
            o.WebpSharpYUV = !o.WebpSharpYUV;
            break;
        case FLD_WebpAutofilter:
            o.WebpAutofilter = !o.WebpAutofilter;
            break;
        case FLD_WebpExact:
            o.WebpExact = !o.WebpExact;
            break;
        case FLD_JxlProgressiveAC:
            o.JxlProgressiveAC = !o.JxlProgressiveAC;
            break;
        case FLD_JxlKeepInvisible:
            o.JxlKeepInvisible = !o.JxlKeepInvisible;
            break;
        default:
            return;
    }
    SyncFromOptions();
    NotifyChanged(bGeomChanged);
}

void CExportWizardPanel::CycleField(EFieldId field, int nDelta)
{
    if (m_pOptions == NULL)
    {
        return;
    }
    CExportOptions& o = *m_pOptions;
    bool bGeomChanged = false;
    switch (field)
    {
        case FLD_Scope:
            o.Scope = (EExportScope)WrapIndex((int)o.Scope, nDelta, 3);
            if (o.Scope == ES_CustomSize &&
                (o.CustomWidth <= 0 || o.CustomHeight <= 0))
            {
                o.CustomWidth = max(1, m_origSize.cx);
                o.CustomHeight = max(1, m_origSize.cy);
            }
            bGeomChanged = true;
            break;
        case FLD_ResizeFilter:
        {
            static const EResizeFilter kFlt[4] = {
                Resize_NoAliasing, Resize_SharpenLow, Resize_SharpenMedium,
                Resize_PointFilter};
            int cur = 0;
            for (int i = 0; i < 4; ++i)
            {
                if (kFlt[i] == o.ResizeFilter)
                {
                    cur = i;
                    break;
                }
            }
            o.ResizeFilter = kFlt[WrapIndex(cur, nDelta, 4)];
            bGeomChanged = true;
            break;
        }
        case FLD_FlattenBg:
            o.FlattenBgMode = WrapIndex(o.FlattenBgMode, nDelta, 3);
            bGeomChanged = true;
            break;
        case FLD_JpegSubsampling:
            o.JpegMatchInputQuality = false;
            o.JpegSubsampling = IndexToSubsampling(
                WrapIndex(SubsamplingToIndex(o.JpegSubsampling), nDelta, 6));
            break;
        case FLD_PngFilter:
            o.PngFilterMode = WrapIndex(o.PngFilterMode, nDelta, 6);
            break;
        case FLD_PngStrategy:
            o.PngZlibStrategy = WrapIndex(o.PngZlibStrategy, nDelta, 5);
            break;
        case FLD_WebpMode:
            o.WebpMode = WrapIndex(o.WebpMode, nDelta, 3);
            break;
        case FLD_WebpPreset:
            o.WebpPreset = WrapIndex(o.WebpPreset, nDelta, 6);
            break;
        case FLD_JxlMode:
            o.JxlLossless = !o.JxlLossless;
            break;
        case FLD_JxlModularMode:
        {
            int cur = o.JxlModularMode + 1;  // 0=Auto, 1=VarDCT, 2=Modular
            o.JxlModularMode = WrapIndex(cur, nDelta, 3) - 1;
            break;
        }
        case FLD_JxlEpf:
        {
            int cur = o.JxlEpf + 1;  // 0=Auto, 1..4=0..3
            o.JxlEpf = WrapIndex(cur, nDelta, 5) - 1;
            break;
        }
        case FLD_JxlGaborish:
        {
            int cur = o.JxlGaborish + 1;  // 0=Auto, 1=Off, 2=On
            o.JxlGaborish = WrapIndex(cur, nDelta, 3) - 1;
            break;
        }
        case FLD_TiffCompression:
            o.TiffCompression = WrapIndex(o.TiffCompression, nDelta, 3);
            break;
        case FLD_BmpBitDepth:
            o.BmpBitDepthMode = WrapIndex(o.BmpBitDepthMode, nDelta, 3);
            bGeomChanged = true;
            break;
        case FLD_QoiColorspace:
            o.QoiLinearColorspace = !o.QoiLinearColorspace;
            break;
        default:
            return;
    }
    SyncFromOptions();
    NotifyChanged(bGeomChanged);
}

void CExportWizardPanel::HandleRowClick(RowItem& row, int nX, bool bDoubleClick)
{
    if (!row.Enabled)
    {
        return;
    }
    if (row.Kind == RK_Toggle)
    {
        ToggleField(row.Field);
    }
    else if (row.Kind == RK_Cycler)
    {
        int mid = (row.InteractiveRect.left + row.InteractiveRect.right) / 2;
        int delta = (nX < mid) ? -1 : 1;
        CycleField(row.Field, delta);
    }
    else if (row.Kind == RK_Slider && bDoubleClick)
    {
        if (SetSliderField(row.Field, row.DefaultVal))
        {
            SyncFromOptions();
            NotifyChanged(false);
        }
    }
}

void CExportWizardPanel::NotifyChanged(bool bGeometryChanged)
{
    if (m_pOnChanged != NULL)
    {
        m_pOnChanged(m_pContext, bGeometryChanged);
    }
}

bool CExportWizardPanel::OnMouseLButton(EMouseEvent eMouseEvent, int nX, int nY)
{
    if (eMouseEvent == MouseEvent_BtnUp && m_nDragCol >= 0)
    {
        bool bChanged = m_bDragChanged;
        m_nDragCol = -1;
        m_nDragRow = -1;
        m_bDragChanged = false;
        ::ReleaseCapture();
        if (bChanged)
        {
            SyncFromOptions();
            NotifyChanged(false);
        }
        ::InvalidateRect(m_hWnd, &m_panelRect, FALSE);
        return true;
    }

    // Route to standard CUICtrl buttons and editable text boxes first
    CPoint pt(nX, nY);
    for (ControlsIterator iter = m_controls.begin(); iter != m_controls.end();
         ++iter)
    {
        if (iter->second->IsShown() &&
            iter->second->OnMouseLButton(eMouseEvent, nX, nY))
        {
            return true;
        }
    }

    if (!m_panelRect.PtInRect(pt))
    {
        return false;
    }

    // Check left and right interactive rows
    std::vector<RowItem>* cols[2] = {&m_leftRows, &m_rightRows};
    for (int c = 0; c < 2; ++c)
    {
        std::vector<RowItem>& rows = *cols[c];
        for (size_t i = 0; i < rows.size(); ++i)
        {
            RowItem& r = rows[i];
            if (!r.Enabled || !r.Rect.PtInRect(pt))
            {
                continue;
            }
            if (r.Kind == RK_Slider)
            {
                if (eMouseEvent == MouseEvent_BtnDblClk)
                {
                    HandleRowClick(r, nX, true);
                    return true;
                }
                if (eMouseEvent == MouseEvent_BtnDown &&
                    nX >= r.InteractiveRect.left - 4)
                {
                    m_nDragCol = c;
                    m_nDragRow = (int)i;
                    m_bDragChanged = ApplySliderX(r, nX);
                    if (m_bDragChanged)
                    {
                        if (r.Field == FLD_JxlQuality)
                        {
                            float dist =
                                JxlReader::DistanceFromQuality(r.IntVal);
                            r.ValueText.Format(L"%d (d=%.2f)", r.IntVal, dist);
                        }
                        else
                        {
                            r.ValueText.Format(L"%d", r.IntVal);
                        }
                    }
                    ::SetCapture(m_hWnd);
                    ::InvalidateRect(m_hWnd, &m_panelRect, FALSE);
                    return true;
                }
            }
            else if ((r.Kind == RK_Toggle || r.Kind == RK_Cycler) &&
                     eMouseEvent == MouseEvent_BtnDown)
            {
                HandleRowClick(r, nX, false);
                return true;
            }
        }
    }

    return true;  // Modal panel consumes clicks inside panel rect
}

bool CExportWizardPanel::OnMouseMove(int nX, int nY)
{
    if (m_nDragCol >= 0)
    {
        std::vector<RowItem>& rows =
            (m_nDragCol == 0) ? m_leftRows : m_rightRows;
        if (m_nDragRow >= 0 && m_nDragRow < (int)rows.size())
        {
            RowItem& r = rows[(size_t)m_nDragRow];
            if (ApplySliderX(r, nX))
            {
                m_bDragChanged = true;
                if (r.Field == FLD_JxlQuality)
                {
                    float dist = JxlReader::DistanceFromQuality(r.IntVal);
                    r.ValueText.Format(L"%d (d=%.2f)", r.IntVal, dist);
                }
                else
                {
                    r.ValueText.Format(L"%d", r.IntVal);
                }
                ::InvalidateRect(m_hWnd, &m_panelRect, FALSE);
            }
        }
        return true;
    }

    CPanel::OnMouseMove(nX, nY);

    CPoint pt(nX, nY);
    int newCol = -1;
    int newRow = -1;
    if (m_panelRect.PtInRect(pt))
    {
        std::vector<RowItem>* cols[2] = {&m_leftRows, &m_rightRows};
        for (int c = 0; c < 2 && newCol < 0; ++c)
        {
            std::vector<RowItem>& rows = *cols[c];
            for (size_t i = 0; i < rows.size(); ++i)
            {
                if (rows[i].Enabled &&
                    (rows[i].Kind == RK_Toggle || rows[i].Kind == RK_Cycler ||
                     rows[i].Kind == RK_Slider) &&
                    rows[i].Rect.PtInRect(pt))
                {
                    newCol = c;
                    newRow = (int)i;
                    break;
                }
            }
        }
    }
    if (newCol != m_nHoverCol || newRow != m_nHoverRow)
    {
        m_nHoverCol = newCol;
        m_nHoverRow = newRow;
        ::InvalidateRect(m_hWnd, &m_panelRect, FALSE);
    }
    return m_panelRect.PtInRect(pt) != FALSE;
}

bool CExportWizardPanel::MouseCursorCaptured()
{
    if (m_nDragCol >= 0)
    {
        return true;
    }
    return CPanel::MouseCursorCaptured();
}

void CExportWizardPanel::PaintCloseBtn(void* /*pContext*/,
                                       const CRect& rect,
                                       CDC& dc)
{
    int pad = max(4, rect.Width() / 4);
    dc.MoveTo(rect.left + pad, rect.top + pad);
    dc.LineTo(rect.right - pad, rect.bottom - pad);
    dc.MoveTo(rect.right - pad - 1, rect.top + pad);
    dc.LineTo(rect.left + pad - 1, rect.bottom - pad);
}

bool CExportWizardPanel::OnCustomWidthChanged(void* pContext,
                                              CTextCtrl& /*sender*/,
                                              LPCWSTR sChangedText)
{
    CExportWizardPanel* pThis = (CExportWizardPanel*)pContext;
    if (pThis == NULL || pThis->m_pOptions == NULL || sChangedText == NULL)
    {
        return false;
    }
    int nW = _wtoi(sChangedText);
    if (nW < 1 || nW > (int)MAX_IMAGE_DIMENSION)
    {
        return false;
    }
    pThis->m_pOptions->CustomWidth = nW;
    if (pThis->m_pOptions->LockAspectRatio && pThis->m_origSize.cx > 0 &&
        pThis->m_origSize.cy > 0)
    {
        int nH = max(1, (int)((double)nW * (double)pThis->m_origSize.cy /
                                  (double)pThis->m_origSize.cx +
                              0.5));
        nH = min((int)MAX_IMAGE_DIMENSION, nH);
        pThis->m_pOptions->CustomHeight = nH;
    }
    pThis->SyncFromOptions();
    pThis->NotifyChanged(true);
    return true;
}

bool CExportWizardPanel::OnCustomHeightChanged(void* pContext,
                                               CTextCtrl& /*sender*/,
                                               LPCWSTR sChangedText)
{
    CExportWizardPanel* pThis = (CExportWizardPanel*)pContext;
    if (pThis == NULL || pThis->m_pOptions == NULL || sChangedText == NULL)
    {
        return false;
    }
    int nH = _wtoi(sChangedText);
    if (nH < 1 || nH > (int)MAX_IMAGE_DIMENSION)
    {
        return false;
    }
    pThis->m_pOptions->CustomHeight = nH;
    if (pThis->m_pOptions->LockAspectRatio && pThis->m_origSize.cx > 0 &&
        pThis->m_origSize.cy > 0)
    {
        int nW = max(1, (int)((double)nH * (double)pThis->m_origSize.cx /
                                  (double)pThis->m_origSize.cy +
                              0.5));
        nW = min((int)MAX_IMAGE_DIMENSION, nW);
        pThis->m_pOptions->CustomWidth = nW;
    }
    pThis->SyncFromOptions();
    pThis->NotifyChanged(true);
    return true;
}

void CExportWizardPanel::OnFormatBtnPressed(void* pContext,
                                            int nParameter,
                                            CButtonCtrl& /*sender*/)
{
    CExportWizardPanel* pThis = (CExportWizardPanel*)pContext;
    if (pThis == NULL || pThis->m_pOptions == NULL || nParameter < 0 ||
        nParameter >= (int)EF_Count)
    {
        return;
    }
    EExportFormat newFmt = (EExportFormat)nParameter;
    if (pThis->m_pOptions->Format != newFmt)
    {
        bool oldAlpha =
            CExportOptions::FormatSupportsAlpha(pThis->m_pOptions->Format) &&
            !(pThis->m_pOptions->Format == EF_BMP &&
              pThis->m_pOptions->BmpBitDepthMode == 1);
        bool newAlpha =
            CExportOptions::FormatSupportsAlpha(newFmt) &&
            !(newFmt == EF_BMP && pThis->m_pOptions->BmpBitDepthMode == 1);
        pThis->m_pOptions->Format = newFmt;
        pThis->SyncFromOptions();
        pThis->NotifyChanged(oldAlpha != newAlpha);
    }
}
