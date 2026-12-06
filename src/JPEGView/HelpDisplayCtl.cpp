#include "stdafx.h"
#include "resource.h"
#include "MainDlg.h"
#include "HelpDisplayCtl.h"
#include "HelpDisplay.h"
#include "NLS.h"
#include "JPEGImage.h"
#include "UserCommand.h"
#include "ProcessParams.h"
#include "EXIFDisplayCtl.h"
#include "NavigationPanelCtl.h"
#include "FileList.h"
#include "SettingsProvider.h"
#include "KeyMap.h"

CHelpDisplayCtl::CHelpDisplayCtl(CMainDlg* pMainDlg,
                                 CDC& dc,
                                 const CImageProcessingParams* pImageProcParams)
{
    m_pMainDlg = pMainDlg;
    m_pImageProcParams = pImageProcParams;
    m_pHelpDisplay = new CHelpDisplay(dc);
    GenerateHelpDisplay();
    CSize helpRectSize = m_pHelpDisplay->GetSize();
    m_helpDisplayRect =
        (pMainDlg->ClientRect().Width() > pMainDlg->MonitorRect().Width())
            ? pMainDlg->MonitorRect()
            : pMainDlg->ClientRect();
    m_panelRect =
        CRect(CPoint(m_helpDisplayRect.Width() / 2 - helpRectSize.cx / 2,
                     m_helpDisplayRect.Height() / 2 - helpRectSize.cy / 2),
              helpRectSize);
}

CHelpDisplayCtl::~CHelpDisplayCtl()
{
    delete m_pHelpDisplay;
}

void CHelpDisplayCtl::Show()
{
    m_pHelpDisplay->Show();
}

void CHelpDisplayCtl::GenerateHelpDisplay()
{
    CJPEGImage* pCurrentImage = m_pMainDlg->GetCurrentImage();
    LPCWSTR sTitle = m_pMainDlg->CurrentFileName(true);
    if (sTitle != NULL && pCurrentImage != NULL)
    {
        double fMPix =
            ((double)pCurrentImage->OrigWidth() * pCurrentImage->OrigHeight()) /
            1000000.0;
        CString sImgInfo;
        sImgInfo.Format(L"%s (%d x %d   %.1f MPixel)", sTitle,
                        pCurrentImage->OrigWidth(), pCurrentImage->OrigHeight(),
                        fMPix);
        m_pHelpDisplay->AddLine(CNLS::GetString(L"Current image"), sImgInfo);
    }
    m_pHelpDisplay->AddLine(
        L"Esc", CNLS::GetString(L"Close help text display / Close JPEGView"));
    m_pHelpDisplay->AddLine(L"F1",
                            CNLS::GetString(L"Show/hide this help text"));
    m_pHelpDisplay->AddLineInfo(
        _KeyDesc(IDM_SHOW_FILEINFO),
        m_pMainDlg->GetEXIFDisplayCtl()->IsActive(),
        CNLS::GetString(L"Show/hide picture information (EXIF data)"));
    m_pHelpDisplay->AddLineInfo(_KeyDesc(IDM_SHOW_FILENAME),
                                m_pMainDlg->IsShowFileName(),
                                CNLS::GetString(L"Show/hide file name"));
    m_pHelpDisplay->AddLineInfo(
        _KeyDesc(IDM_TOGGLE_RESAMPLING_QUALITY), m_pMainDlg->IsHQResampling(),
        CNLS::GetString(L"Enable/disable high quality resampling"));
    if (m_pHelpDisplay->AddLineInfo(
            _KeyDesc(IDM_KEEP_PARAMETERS), m_pMainDlg->IsKeepParams(),
            CNLS::GetString(L"Enable/disable keeping of geometry related "
                            L"(zoom/pan/rotation)")))
    {
        m_pHelpDisplay->AddLineInfo(
            L"", LPCWSTR(NULL),
            CNLS::GetString(
                L"and image processing (brightness/contrast/sharpen) "
                L"parameters between images"));
    }
    m_pHelpDisplay->AddLineInfo(
        _KeyDesc(IDM_AUTO_CORRECTION), m_pMainDlg->IsAutoContrast(),
        CNLS::GetString(L"Enable/disable automatic contrast correction "
                        L"(histogram equalization)"));
    m_pHelpDisplay->AddLineInfo(
        _KeyDesc(IDM_AUTO_CORRECTION_SECTION),
        m_pMainDlg->IsAutoContrastSection(),
        CNLS::GetString(L"Apply auto contrast correction using only visible "
                        L"section of image"));
    m_pHelpDisplay->AddLineInfo(
        _KeyDesc(IDM_LDC), m_pMainDlg->IsLDC(),
        CNLS::GetString(L"Enable/disable automatic density correction (local "
                        L"brightness correction)"));
    WCHAR buffLS[16];
    swprintf_s(buffLS, 16, L"%.2f", m_pImageProcParams->LightenShadows);
    m_pHelpDisplay->AddLineInfo(
        _KeyDesc(IDM_LDC_SHADOWS_INC, IDM_LDC_SHADOWS_DEC), buffLS,
        CNLS::GetString(
            L"Increase/decrease lightening of shadows (LDC must be on)"));
    WCHAR buffDH[16];
    swprintf_s(buffDH, 16, L"%.2f", m_pImageProcParams->DarkenHighlights);
    m_pHelpDisplay->AddLineInfo(
        _KeyDesc(IDM_LDC_HIGHLIGHTS_INC, IDM_LDC_HIGHLIGHTS_DEC), buffDH,
        CNLS::GetString(
            L"Increase/decrease darkening of highlights (LDC must be on)"));
    m_pHelpDisplay->AddLineInfo(
        _KeyDesc(IDM_LANDSCAPE_MODE), m_pMainDlg->IsLandscapeMode(),
        CNLS::GetString(L"Enable/disable landscape picture enhancement mode"));
    m_pHelpDisplay->AddLineInfo(
        _KeyDesc(IDM_LOOP_FOLDER),
        m_pMainDlg->GetFileList()->GetNavigationMode() ==
            Helpers::NM_LoopDirectory,
        CNLS::GetString(L"Loop through files in current folder"));
    m_pHelpDisplay->AddLineInfo(
        _KeyDesc(IDM_LOOP_RECURSIVELY),
        m_pMainDlg->GetFileList()->GetNavigationMode() ==
            Helpers::NM_LoopSubDirectories,
        CNLS::GetString(
            L"Loop through files in current directory and all subfolders"));
    m_pHelpDisplay->AddLineInfo(
        _KeyDesc(IDM_LOOP_SIBLINGS),
        m_pMainDlg->GetFileList()->GetNavigationMode() ==
            Helpers::NM_LoopSameDirectoryLevel,
        CNLS::GetString(L"Loop through files in current directory and all "
                        L"sibling folders (folders on same level)"));
    m_pHelpDisplay->AddLineInfo(
        _KeyDesc(IDM_FULL_SCREEN_MODE), m_pMainDlg->IsFullScreenMode(),
        CNLS::GetString(L"Enable/disable full screen mode"));
    m_pHelpDisplay->AddLineInfo(
        _KeyDesc(IDM_SPAN_SCREENS), m_pMainDlg->IsSpanVirtualDesktop(),
        CNLS::GetString(L"Maximize/restore to/from virtual desktop (only for "
                        L"multi-monitor systems)"));
    m_pHelpDisplay->AddLineInfo(
        _KeyDesc(IDM_TOGGLE_MONITOR), LPCWSTR(NULL),
        CNLS::GetString(
            L"Toggle between screens (only for multi-monitor systems)"));
    CString sMI;
    sMI.Format(CNLS::GetString(L"Mark image for toggling. Use %s to toggle "
                               L"between marked and current image"),
               (LPCWSTR)_KeyDesc(IDM_TOGGLE));
    m_pHelpDisplay->AddLine(_KeyDesc(IDM_MARK_FOR_TOGGLE), sMI);
    m_pHelpDisplay->AddLine(
        _KeyDesc(IDM_COMPARE_SET_REFERENCE, IDM_COMPARE_WITH_FILE),
        CNLS::GetString(L"SSIMULACRA2 quality comparison: set current as "
                        L"reference / compare with file"));
    m_pHelpDisplay->AddLine(
        _KeyDesc(IDM_COMPARE_TOGGLE_MODE),
        CNLS::GetString(L"Cycle quality comparison view "
                        L"(Current / Reference / Split Wipe / Error Map)"));
    m_pHelpDisplay->AddLineInfo(_KeyDesc(IDM_SHOW_NAVPANEL),
                                m_pMainDlg->GetNavPanelCtl()->IsActive(),
                                CNLS::GetString(L"Show/hide navigation panel"));
    m_pHelpDisplay->AddLine(
        _KeyDesc(IDM_COPY, IDM_COPY_FULL),
        CNLS::GetString(L"Copy screen to clipboard / Copy processed full size "
                        L"image to clipboard"));
    m_pHelpDisplay->AddLine(
        _KeyDesc(IDM_COPY_PATH),
        CNLS::GetString(L"Copy file path of the image to clipboard"));
    m_pHelpDisplay->AddLine(
        _KeyDesc(IDM_OPEN),
        CNLS::GetString(L"Open new image or slideshow file"));
    m_pHelpDisplay->AddLine(
        _KeyDesc(IDM_EXPLORE),
        CNLS::GetString(
            L"Open folder containing image and select in Windows Explorer"));
    m_pHelpDisplay->AddLine(
        _KeyDesc(IDM_SAVE_ALLOW_NO_PROMPT),
        CNLS::GetString(L"Export processed image (Quick) (original size)"));
    m_pHelpDisplay->AddLine(
        _KeyDesc(IDM_EXPORT_WIZARD),
        CNLS::GetString(L"Export processed image (Wizard) (codec options & "
                        L"SSIMULACRA2 estimator)"));
    m_pHelpDisplay->AddLine(
        _KeyDesc(IDM_SAVE_SCREEN),
        CNLS::GetString(L"Save processed image to JPEG file (screen size)"));
    sMI.Format(CNLS::GetString(L"Save (%s) / delete (%s) image processing "
                               L"parameters into/from parameter DB"),
               (LPCWSTR)_KeyDesc(IDM_SAVE_PARAM_DB),
               (LPCWSTR)_KeyDesc(IDM_CLEAR_PARAM_DB));
    m_pHelpDisplay->AddLine(_KeyDesc(IDM_SAVE_PARAM_DB, IDM_CLEAR_PARAM_DB),
                            sMI);
    m_pHelpDisplay->AddLineInfo(
        _KeyDesc(IDM_SORT_CREATION_DATE, IDM_SORT_MOD_DATE, IDM_SORT_NAME,
                 IDM_SORT_RANDOM),
        (m_pMainDlg->GetFileList()->GetSorting() == Helpers::FS_LastModTime)
            ? _KeyDesc(IDM_SORT_MOD_DATE)
        : (m_pMainDlg->GetFileList()->GetSorting() == Helpers::FS_FileName)
            ? _KeyDesc(IDM_SORT_NAME)
        : (m_pMainDlg->GetFileList()->GetSorting() == Helpers::FS_Random)
            ? _KeyDesc(IDM_SORT_RANDOM)
        : (m_pMainDlg->GetFileList()->GetSorting() == Helpers::FS_FileSize)
            ? _KeyDesc(IDM_SORT_SIZE)
            : _KeyDesc(IDM_SORT_CREATION_DATE),
        CNLS::GetString(L"Sort images by creation date, resp. modification "
                        L"date, resp. file name"));
    m_pHelpDisplay->AddLine(_KeyDesc(IDM_PREV),
                            CNLS::GetString(L"Goto previous image"));
    m_pHelpDisplay->AddLine(_KeyDesc(IDM_NEXT),
                            CNLS::GetString(L"Goto next image"));
    m_pHelpDisplay->AddLine(
        _KeyDesc(IDM_FIRST, IDM_LAST),
        CNLS::GetString(L"Goto first/last image of current folder (using sort "
                        L"order as defined)"));
    WCHAR buff[16];
    swprintf_s(buff, 16, L"%.2f", m_pImageProcParams->Gamma);
    m_pHelpDisplay->AddLineInfo(
        _KeyDesc(IDM_GAMMA_INC, IDM_GAMMA_DEC), buff,
        CNLS::GetString(L"Increase/decrease brightness"));
    WCHAR buff1[16];
    swprintf_s(buff1, 16, L"%.2f", m_pImageProcParams->Contrast);
    m_pHelpDisplay->AddLineInfo(_KeyDesc(IDM_CONTRAST_INC, IDM_CONTRAST_DEC),
                                buff1,
                                CNLS::GetString(L"Increase/decrease contrast"));
    WCHAR buff2[16];
    swprintf_s(buff2, 16, L"%.2f", m_pImageProcParams->Sharpen);
    m_pHelpDisplay->AddLineInfo(
        _KeyDesc(IDM_SHARPEN_INC, IDM_SHARPEN_DEC), buff2,
        CNLS::GetString(L"Increase/decrease sharpness"));
    WCHAR buff3[16];
    swprintf_s(buff3, 16, L"%.2f", m_pImageProcParams->ColorCorrectionFactor);
    m_pHelpDisplay->AddLineInfo(
        _KeyDesc(IDM_COLOR_CORRECTION_INC, IDM_COLOR_CORRECTION_DEC), buff3,
        CNLS::GetString(
            L"Increase/decrease auto color cast correction amount"));
    WCHAR buff4[16];
    swprintf_s(buff4, 16, L"%.2f",
               m_pImageProcParams->ContrastCorrectionFactor);
    m_pHelpDisplay->AddLineInfo(
        _KeyDesc(IDM_CONTRAST_CORRECTION_INC, IDM_CONTRAST_CORRECTION_DEC),
        buff4,
        CNLS::GetString(L"Increase/decrease auto contrast correction amount"));
    m_pHelpDisplay->AddLine(
        L"1 .. 9", CNLS::GetString(
                       L"Slideshow with timeout of 'n' seconds (ESC to stop)"));
    m_pHelpDisplay->AddLineInfo(
        L"Ctrl[+Shift] 1 .. 9", LPCWSTR(NULL),
        CNLS::GetString(
            L"Set timeout to n/10 sec, respectively n/100 sec (Ctrl+Shift)"));
    m_pHelpDisplay->AddLine(_KeyDesc(IDM_ROTATE_270, IDM_ROTATE_90),
                            CNLS::GetString(L"Rotate image and fit to screen"));
    m_pHelpDisplay->AddLine(_KeyDesc(IDM_FIT_TO_SCREEN),
                            CNLS::GetString(L"Fit image to screen"));
    m_pHelpDisplay->AddLineInfo(
        _KeyDesc(IDM_HIDE_TITLE_BAR), m_pMainDlg->IsWindowBorderless(),
        CNLS::GetString(L"Toggle window title bar hidden mode"));
    m_pHelpDisplay->AddLineInfo(
        _KeyDesc(IDM_ALWAYS_ON_TOP), m_pMainDlg->IsAlwaysOnTop(),
        CNLS::GetString(L"Toggle window always on top mode"));
    m_pHelpDisplay->AddLine(_KeyDesc(IDM_TOGGLE_FIT_TO_SCREEN_100_PERCENTS),
                            CNLS::GetString(L"Zoom 1:1 (100 %)"));
    WCHAR buff5[16];
    buff5[0] = 0;
    if (m_pMainDlg->GetZoom() > 0)
    {
        swprintf_s(buff5, 16, L"%.0f %%", m_pMainDlg->GetZoom() * 100);
    }
    sMI.Format(CNLS::GetString(L"Zoom in (%s)/Zoom out (%s)"),
               (LPCWSTR)_KeyDesc(IDM_ZOOM_INC),
               (LPCWSTR)_KeyDesc(IDM_ZOOM_DEC));
    m_pHelpDisplay->AddLineInfo(_KeyDesc(IDM_ZOOM_INC, IDM_ZOOM_DEC), buff5,
                                sMI);
    m_pHelpDisplay->AddLine(CNLS::GetString(L"Mouse wheel"),
                            CNLS::GetString(L"Zoom in/out image"));
    m_pHelpDisplay->AddLine(CNLS::GetString(L"Left mouse & drag"),
                            CNLS::GetString(L"Pan image"));
    m_pHelpDisplay->AddLine(CNLS::GetString(L"Ctrl + Left mouse"),
                            CNLS::GetString(L"Crop image"));
    m_pHelpDisplay->AddLine(CNLS::GetString(L"Forward mouse button"),
                            CNLS::GetString(L"Next image"));
    m_pHelpDisplay->AddLine(CNLS::GetString(L"Back mouse button"),
                            CNLS::GetString(L"Previous image"));
    m_pHelpDisplay->AddLine(
        _KeyDesc(IDM_MOVE_TO_RECYCLE_BIN_CONFIRM, IDM_MOVE_TO_RECYCLE_BIN),
        CNLS::GetString(L"Delete image file"));
    std::list<CUserCommand*>::iterator iter;
    std::list<CUserCommand*>& userCmdList =
        CSettingsProvider::This().UserCommandList();
    for (iter = userCmdList.begin(); iter != userCmdList.end(); iter++)
    {
        if (!(*iter)->HelpText().IsEmpty())
        {
            m_pHelpDisplay->AddLine((*iter)->HelpKey(),
                                    CNLS::GetString((*iter)->HelpText()));
        }
    }
}

CString CHelpDisplayCtl::_KeyDesc(int nCommandId)
{
    CString keyDesc =
        m_pMainDlg->GetKeyMap()->GetKeyStringForCommand(nCommandId);
    if (keyDesc.IsEmpty())
    {
        return CString(L"n.a.");
    }
    return keyDesc;
}

CString CHelpDisplayCtl::_KeyDesc(int nCommandId1, int nCommandId2)
{
    CString keyDesc1 =
        m_pMainDlg->GetKeyMap()->GetKeyStringForCommand(nCommandId1);
    CString keyDesc2 =
        m_pMainDlg->GetKeyMap()->GetKeyStringForCommand(nCommandId2);
    if (keyDesc1.IsEmpty() || keyDesc2.IsEmpty())
    {
        if (keyDesc1.IsEmpty() && keyDesc2.IsEmpty())
        {
            return CString(L"n.a.");
        }
        return keyDesc1.IsEmpty() ? keyDesc2 : keyDesc1;
    }
    return keyDesc1 + L"/" + keyDesc2;
}

CString CHelpDisplayCtl::_KeyDesc(int nCommandId1,
                                  int nCommandId2,
                                  int nCommandId3,
                                  int nCommandId4)
{
    CString keyDesc1 =
        m_pMainDlg->GetKeyMap()->GetKeyStringForCommand(nCommandId1);
    CString keyDesc2 =
        m_pMainDlg->GetKeyMap()->GetKeyStringForCommand(nCommandId2);
    CString keyDesc3 =
        m_pMainDlg->GetKeyMap()->GetKeyStringForCommand(nCommandId3);
    CString keyDesc4 =
        m_pMainDlg->GetKeyMap()->GetKeyStringForCommand(nCommandId4);
    CString result = keyDesc1;
    if (!keyDesc2.IsEmpty())
    {
        if (!result.IsEmpty())
        {
            result += L"/";
        }
        result += keyDesc2;
    }
    if (!keyDesc3.IsEmpty())
    {
        if (!result.IsEmpty())
        {
            result += L"/";
        }
        result += keyDesc3;
    }
    if (!keyDesc4.IsEmpty())
    {
        if (!result.IsEmpty())
        {
            result += L"/";
        }
        result += keyDesc4;
    }
    return result.IsEmpty() ? CString(L"n.a.") : result;
}
