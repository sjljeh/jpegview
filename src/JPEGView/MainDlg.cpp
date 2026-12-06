// MainDlg.cpp : implementation of the CMainDlg class
//
/////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "resource.h"
#include <math.h>
#include <limits.h>

#include "MainDlg.h"
#include "HelpDlg.h"
#include "FileList.h"
#include "JPEGProvider.h"
#include "JPEGImage.h"
#include "SettingsProvider.h"
#include "BasicProcessing.h"
#include "MultiMonitorSupport.h"
#include "HistogramCorr.h"
#include "UserCommand.h"
#include "Clipboard.h"
#include "ParameterDB.h"
#include "SaveImage.h"
#include "NLS.h"
#include "HelpersGUI.h"
#include "TimerEventIDs.h"
#include "FileOpenDialog.h"
#include "BatchCopyDlg.h"
#include "FileExtensionsDlg.h"
#include "FileExtensionsRegistry.h"
#include "ManageOpenWithDlg.h"
#include "AboutDlg.h"
#include "CropSizeDlg.h"
#include "ResizeDlg.h"
#include "ResizeFilter.h"
#include "EXIFReader.h"
#include "EXIFHelpers.h"
#include "RawMetadata.h"
#include "ProcessingThreadPool.h"
#include "PaintMemDCMgr.h"
#include "PanelMgr.h"
#include "ZoomNavigatorCtl.h"
#include "ImageProcPanelCtl.h"
#include "WndButtonPanelCtl.h"
#include "InfoButtonPanelCtl.h"
#include "RotationPanelCtl.h"
#include "TiltCorrectionPanelCtl.h"
#include "UnsharpMaskPanelCtl.h"
#include "EXIFDisplayCtl.h"
#include "NavigationPanelCtl.h"
#include "NavigationPanel.h"
#include "AnimationPanelCtl.h"
#include "QualityComparePanelCtl.h"
#include "ExportWizardPanelCtl.h"
#include "KeyMap.h"
#include "JPEGLosslessTransform.h"
#include "JXLHEIFLosslessTransform.h"
#include "DirectoryWatcher.h"
#include "DesktopWallpaper.h"
#include "PrintImage.h"
#include "DarkMode.h"

//////////////////////////////////////////////////////////////////////////////////////////////
// Constants
//////////////////////////////////////////////////////////////////////////////////////////////

static const int MIN_WND_WIDTH = 320;
static const int MIN_WND_HEIGHT = 240;

static const double GAMMA_FACTOR = 1.02;  // multiplicator for gamma value
static const double CONTRAST_INC = 0.03;  // increment for contrast value
static const double SHARPEN_INC = 0.05;   // increment for sharpen value
static const double LDC_INC =
    0.1;  // increment for LDC (lighten shadows and darken highlights)
static const int NUM_THREADS = 1;  // number of readahead threads to use
static const int READ_AHEAD_BUFFERS =
    2;  // number of readahead buffers to use (NUM_THREADS+1 is a good choice)
static const int ZOOM_TIMEOUT =
    200;  // refinement done after this many milliseconds
static const int ZOOM_TEXT_TIMEOUT =
    1000;  // zoom label disappears after this many milliseconds

static const double ANIM_SPEED_PRESETS[] = {0.25, 0.5, 1.0, 2.0, 4.0};
static const LPCWSTR ANIM_SPEED_LABELS[] = {L"0.25x", L"0.5x", L"1x", L"2x",
                                            L"4x"};
static const int ANIM_DEFAULT_SPEED_INDEX = 2;
static const int ANIM_SPEED_PRESET_COUNT = (int)_countof(ANIM_SPEED_PRESETS);

static const int DARKEN_HIGHLIGHTS = 0;  // used in AdjustLDC() call
static const int BRIGHTEN_SHADOWS = 1;   // used in AdjustLDC() call

static const int ZOOM_TEXT_RECT_WIDTH = 70;   // zoom label width
static const int ZOOM_TEXT_RECT_HEIGHT = 25;  // zoom label height
static const int ZOOM_TEXT_RECT_OFFSET =
    35;                          // zoom label offset from right border
static const int PAN_STEP = 48;  // number of pixels to pan if pan with cursor
                                 // keys (SHIFT+up/down/left/right)

static const bool SHOW_TIMING_INFO = false;  // Set to true for debugging

static const int NO_REQUEST = 1;         // used in GotoImage() method
static const int NO_REMOVE_KEY_MSG = 2;  // used in GotoImage() method
static const int KEEP_PARAMETERS = 4;    // used in GotoImage() method
static const int NO_UPDATE_WINDOW = 8;   // used in GotoImage() method

static const CSize HUGE_SIZE = CSize(99999999, 99999999);

//////////////////////////////////////////////////////////////////////////////////////////////
// Helpers
//////////////////////////////////////////////////////////////////////////////////////////////

// Initializes default image processing parameters as set in INI file
static void InitDefaultProcessingParams(CImageProcessingParams& outParams)
{
    CSettingsProvider& sp = CSettingsProvider::This();
    outParams.Contrast = sp.Contrast();
    outParams.Gamma = sp.Gamma();
    outParams.Saturation = sp.Saturation();
    outParams.Sharpen = sp.Sharpen();
    outParams.ColorCorrectionFactor = 0.0;
    outParams.ContrastCorrectionFactor = 0.5;
    outParams.LightenShadows = sp.BrightenShadows();
    outParams.DarkenHighlights = sp.DarkenHighlights();
    outParams.LightenShadowSteepness = sp.BrightenShadowsSteepness();
    outParams.CyanRed = sp.CyanRed();
    outParams.MagentaGreen = sp.MagentaGreen();
    outParams.YellowBlue = sp.YellowBlue();
}

// Initializes hardcoded processing parameters, turning off all processing
// except sharpening according to INI
static void InitNoProcessingParams(CImageProcessingParams& outParams)
{
    outParams.Contrast = 0.0;
    outParams.Gamma = 1.0;
    outParams.Saturation = 1.0;
    outParams.Sharpen = CSettingsProvider::This().Sharpen();
    outParams.ColorCorrectionFactor = 0.0;
    outParams.ContrastCorrectionFactor = 0.5;
    outParams.LightenShadows = 0.5;
    outParams.DarkenHighlights = 0.25;
    outParams.LightenShadowSteepness = 0.5;
    outParams.CyanRed = 0.0;
    outParams.MagentaGreen = 0.0;
    outParams.YellowBlue = 0.0;
}

// Gets default image processing flags as set in INI file
static EProcessingFlags GetDefaultProcessingFlags(bool bLandscapeMode)
{
    CSettingsProvider& sp = CSettingsProvider::This();
    EProcessingFlags eProcFlags = PFLAG_None;
    eProcFlags = SetProcessingFlag(eProcFlags, PFLAG_HighQualityResampling,
                                   sp.HighQualityResampling());
    eProcFlags = SetProcessingFlag(eProcFlags, PFLAG_AutoContrast,
                                   sp.AutoContrastCorrection());
    eProcFlags =
        SetProcessingFlag(eProcFlags, PFLAG_LDC, sp.LocalDensityCorrection());
    eProcFlags =
        SetProcessingFlag(eProcFlags, PFLAG_LandscapeMode, bLandscapeMode);
    return eProcFlags;
}

// Create processing flags from literal boolean values
static EProcessingFlags CreateProcessingFlags(bool bHQResampling,
                                              bool bAutoContrast,
                                              bool bAutoContrastSection,
                                              bool bLDC,
                                              bool bKeepParams,
                                              bool bLandscapeMode)
{
    EProcessingFlags eProcFlags = PFLAG_None;
    eProcFlags = SetProcessingFlag(eProcFlags, PFLAG_HighQualityResampling,
                                   bHQResampling);
    eProcFlags =
        SetProcessingFlag(eProcFlags, PFLAG_AutoContrast, bAutoContrast);
    eProcFlags = SetProcessingFlag(eProcFlags, PFLAG_AutoContrastSection,
                                   bAutoContrastSection);
    eProcFlags = SetProcessingFlag(eProcFlags, PFLAG_LDC, bLDC);
    eProcFlags = SetProcessingFlag(eProcFlags, PFLAG_KeepParams, bKeepParams);
    eProcFlags =
        SetProcessingFlag(eProcFlags, PFLAG_LandscapeMode, bLandscapeMode);
    return eProcFlags;
}

// Initialize boolean processing values from flag bitfield
static void InitFromProcessingFlags(EProcessingFlags eFlags,
                                    bool& bHQResampling,
                                    bool& bAutoContrast,
                                    bool& bAutoContrastSection,
                                    bool& bLDC,
                                    bool& bLandscapeMode)
{
    bHQResampling = GetProcessingFlag(eFlags, PFLAG_HighQualityResampling);
    bAutoContrast = GetProcessingFlag(eFlags, PFLAG_AutoContrast);
    bAutoContrastSection = GetProcessingFlag(eFlags, PFLAG_AutoContrastSection);
    bLDC = GetProcessingFlag(eFlags, PFLAG_LDC);
    bLandscapeMode = GetProcessingFlag(eFlags, PFLAG_LandscapeMode);
}

// Applies landscape enhancement parameters in place when enabled
static void _ApplyLandscapeModeParams(bool bLandscapeMode,
                                      CImageProcessingParams& params)
{
    if (bLandscapeMode)
    {
        CSettingsProvider::This().ApplyLandscapeModeParams(params);
    }
}

// Sets the processing flags according to the landscape enhancement mode
static EProcessingFlags _SetLandscapeModeFlags(EProcessingFlags eFlags)
{
    if (GetProcessingFlag(eFlags, PFLAG_LandscapeMode))
    {
        eFlags = SetProcessingFlag(eFlags, PFLAG_AutoContrast, true);
        eFlags = SetProcessingFlag(eFlags, PFLAG_LDC, true);
        return eFlags;
    }
    else
    {
        return eFlags;
    }
}

//////////////////////////////////////////////////////////////////////////////////////////////
// Public
//////////////////////////////////////////////////////////////////////////////////////////////

CMainDlg::CMainDlg(bool bForceFullScreen)
{
    CSettingsProvider& sp = CSettingsProvider::This();

    CResizeFilterCache::This();  // Access before multiple threads are created

    // Read the string table for the requested language if one is present
    CNLS::ReadStringTable(CNLS::GetStringTableFileName(sp.Language()));

    m_bLandscapeMode = sp.LandscapeMode();
    m_pImageProcParams = new CImageProcessingParams();
    InitDefaultProcessingParams(*m_pImageProcParams);
    InitFromProcessingFlags(GetDefaultProcessingFlags(m_bLandscapeMode),
                            m_bHQResampling, m_bAutoContrast,
                            m_bAutoContrastSection, m_bLDC, m_bLandscapeMode);

    // Initialize second parameter set using hard coded values, turning off all
    // corrections except sharpening
    m_pImageProcParams2 = new CImageProcessingParams();
    InitNoProcessingParams(*m_pImageProcParams2);
    m_eProcessingFlags2 = PFLAG_HighQualityResampling;

    m_pImageProcParamsKept = new CImageProcessingParams();
    m_eProcessingFlagsKept = PFLAG_HighQualityResampling;
    m_dZoomKept = -1;
    m_offsetKept = CPoint(0, 0);
    m_bCurrentImageInParamDB = false;
    m_bCurrentImageIsSpecialProcessing = false;
    m_dCurrentInitialLightenShadows = -1;

    m_bDefaultSelectionMode = sp.DefaultSelectionMode();
    m_bShowFileName = sp.ShowFileName();
    m_bKeepParams = sp.KeepParams();
    m_eAutoZoomModeWindowed = sp.AutoZoomMode();
    m_eAutoZoomModeFullscreen = sp.AutoZoomModeFullscreen();

    m_eTransitionEffect = sp.SlideShowTransitionEffect();
    m_nTransitionTime = sp.SlideShowEffectTimeMs();

    CHistogramCorr::SetContrastCorrectionStrength(
        (float)sp.AutoContrastAmount());
    CHistogramCorr::SetBrightnessCorrectionStrength(
        (float)sp.AutoBrightnessAmount());

    m_pDirectoryWatcher = NULL;
    m_pFileList = NULL;
    m_pJPEGProvider = NULL;
    m_pCurrentImage = NULL;
    m_bOutOfMemoryLastImage = false;
    m_bExceptionErrorLastImage = false;
    m_nLastLoadError = HelpersGUI::FileLoad_Ok;

    m_dMovieFPS = 1.0;
    m_nAutoStartSlideShow = false;
    m_eForcedSorting = Helpers::FS_Undefined;

    m_eProcFlagsBeforeMovie = PFLAG_None;
    m_nRotation = 0;
    m_nUserRotation = 0;
    m_dZoomAtResizeStart = 1.0;
    m_bZoomMode = false;
    m_bZoomModeOnLeftMouse = false;
    m_bUserZoom = false;
    m_bUserPan = false;
    m_bMovieMode = false;
    m_bProcFlagsTouched = false;
    m_bInTrackPopupMenu = false;
    m_bResizeForNewImage = false;
    m_dZoom = -1.0;
    m_dRealizedZoom = -1.0;
    m_dZoomMult = -1.0;
    m_bDragging = false;
    m_bDoDragging = false;
    m_offsets = CPoint(0, 0);
    m_DIBOffsets = CPoint(0, 0);
    m_nCapturedX = m_nCapturedY = 0;
    m_nMouseX = m_nMouseY = 0;
    m_bAutoFitWndToImage = sp.DefaultWndToImage();
    m_bFullScreenMode =
        bForceFullScreen || (sp.ShowFullScreen() && !sp.AutoFullScreen());
    m_bLockPaint = true;
    m_nCurrentTimeout = 0;
    m_startMouse.x = m_startMouse.y = -1;
    m_virtualImageSize = CSize(-1, -1);
    m_bInZooming = false;
    m_bTemporaryLowQ = false;
    m_bShowZoomFactor = false;
    m_bSpanVirtualDesktop = false;
    m_bPanMouseCursorSet = false;
    m_storedWindowPlacement.length = sizeof(WINDOWPLACEMENT);
    m_nMonitor = 0;
    m_monitorRect = CRect(0, 0, 0, 0);
    m_windowRectOnClose = CRect(0, 0, 0, 0);
    m_bMaximizedOnClose = false;
    m_bMaximizedBeforeFullScreen =
        sp.DefaultMaximized() ||
        (sp.StickyWindowSize() && sp.StickyWindowMaximized());
    m_bMouseOn = false;
    m_bKeepParametersBeforeAnimation = false;
    m_bIsAnimationPlaying = false;
    m_nLastAnimationOffset = 0;
    m_nExpectedNextAnimationTickCount = 0;
    m_nAnimationSpeedIndex = ANIM_DEFAULT_SPEED_INDEX;
    m_bUseLosslessWEBP = false;
    m_bUseLosslessJXL = false;
    m_isBeforeFileSelected = true;
    m_dLastImageDisplayTime = 0.0;
    m_isUserFitToScreen = false;
    m_autoZoomFitToScreen = Helpers::ZM_FillScreen;
    m_bWindowBorderless =
        sp.WindowBorderlessOnStartup();  // unlike AlwaysOnTop, this is set
                                         // early on initialize as it affects
                                         // calculations of the window size,
                                         // position, etc
    m_bAlwaysOnTop =
        false;  // default normal window.  this will be set to true when
                // AlwaysOnTop is toggled if set to startup in INI
    m_bSelectZoom = false;  // this value is set when LButtonDown happens, to be
                            // read by LButtonUp

    m_pPanelMgr = new CPanelMgr();
    m_pZoomNavigatorCtl = NULL;
    m_pEXIFDisplayCtl = NULL;
    m_pWndButtonPanelCtl = NULL;
    m_pInfoButtonPanelCtl = NULL;
    m_pRotationPanelCtl = NULL;
    m_pTiltCorrectionPanelCtl = NULL;
    m_pUnsharpMaskPanelCtl = NULL;
    m_pImageProcPanelCtl = NULL;
    m_pNavPanelCtl = NULL;
    m_pAnimPanelCtl = NULL;
    m_pQualityComparePanelCtl = NULL;
    m_pExportWizardPanelCtl = NULL;
    m_lastDIBScreenRect = CRect(0, 0, 0, 0);
    m_pCropCtl = new CCropCtl(this);
    m_pKeyMap = new CKeyMap();  // routine to load the keymap, it's not as
                                // simple as just loading one file anymore, but
                                // all logic handled by CKeyMap
    m_pPrintImage =
        new CPrintImage(CSettingsProvider::This().PrintMargin(),
                        CSettingsProvider::This().DefaultPrintWidth());
    m_pHelpDlg = NULL;
}

CMainDlg::~CMainDlg()
{
    delete m_pFileList;
    delete m_pDirectoryWatcher;
    if (m_pJPEGProvider != NULL)
    {
        delete m_pJPEGProvider;
        m_pJPEGProvider = NULL;
    }
    CProcessingThreadPool::This().StopAllThreads();
    delete m_pImageProcParams;
    delete m_pImageProcParams2;
    delete m_pImageProcParamsKept;
    delete m_pZoomNavigatorCtl;
    delete m_pCropCtl;
    delete m_pPanelMgr;  // this will delete all panel controllers and all
                         // panels
    delete m_pKeyMap;
    delete m_pPrintImage;
    delete m_pHelpDlg;
}

void CMainDlg::SetStartupInfo(LPCWSTR sStartupFile,
                              int nAutostartSlideShow,
                              Helpers::ESorting eSorting,
                              Helpers::ETransitionEffect eEffect,
                              int nTransitionTime,
                              bool bAutoExit,
                              int nDisplayMonitor)
{
    m_sStartupFile = sStartupFile;
    m_nAutoStartSlideShow = nAutostartSlideShow;
    m_eForcedSorting = eSorting;
    m_bAutoExit = bAutoExit;
    if ((int)eEffect >= 0)
    {
        m_eTransitionEffect = eEffect;
    }
    if (nTransitionTime > 0)
    {
        m_nTransitionTime = nTransitionTime;
    }
    if (nDisplayMonitor >= 0)
    {
        CSettingsProvider::This().SetMonitorOverride(nDisplayMonitor);
    }
}

LRESULT CMainDlg::OnInitDialog(UINT /*uMsg*/,
                               WPARAM /*wParam*/,
                               LPARAM /*lParam*/,
                               BOOL& /*bHandled*/)
{
    UpdateWindowTitle();

    // set the scaling of the screen (DPI) compared to 96 DPI (design value)
    CClientDC dc(this->m_hWnd);
    HelpersGUI::ScreenScaling = ::GetDeviceCaps(dc, LOGPIXELSX) / 96.0f;

    ::SetClassLongPtr(m_hWnd, GCLP_HCURSOR, NULL);

    m_pDirectoryWatcher = new CDirectoryWatcher(m_hWnd);

    // determine the monitor rectangle and client rectangle
    CSettingsProvider& sp = CSettingsProvider::This();
    m_nMonitor = sp.DisplayMonitor();
    m_monitorRect = CMultiMonitorSupport::GetMonitorRect(m_nMonitor);
    // move to correct monitor - but no redraw as Windows does not like that
    // this early
    ::SetWindowPos(
        m_hWnd, HWND_TOP, m_monitorRect.left, m_monitorRect.top,
        m_monitorRect.Width(), m_monitorRect.Height(),
        SWP_NOZORDER | SWP_NOCOPYBITS | SWP_NOACTIVATE | SWP_NOREDRAW);
    m_clientRect = m_bFullScreenMode
                       ? m_monitorRect
                       : CMultiMonitorSupport::GetDefaultClientRectInWindowMode(
                             sp.AutoFullScreen());

    // Create image processing panel at bottom of screen
    m_pImageProcPanelCtl = new CImageProcPanelCtl(this, m_pImageProcParams,
                                                  &m_bLDC, &m_bAutoContrast);
    m_pPanelMgr->AddPanelController(m_pImageProcPanelCtl);

    // Create EXIF display panel
    m_pEXIFDisplayCtl =
        new CEXIFDisplayCtl(this, m_pImageProcPanelCtl->GetPanel());
    m_pPanelMgr->AddPanelController(m_pEXIFDisplayCtl);

    // Create unsharp mask panel
    m_pUnsharpMaskPanelCtl =
        new CUnsharpMaskPanelCtl(this, m_pImageProcPanelCtl->GetPanel());
    m_pPanelMgr->AddPanelController(m_pUnsharpMaskPanelCtl);

    // Create rotation panel
    m_pRotationPanelCtl =
        new CRotationPanelCtl(this, m_pImageProcPanelCtl->GetPanel());
    m_pPanelMgr->AddPanelController(m_pRotationPanelCtl);

    // Create perspective correction panel
    m_pTiltCorrectionPanelCtl =
        new CTiltCorrectionPanelCtl(this, m_pImageProcPanelCtl->GetPanel());
    m_pPanelMgr->AddPanelController(m_pTiltCorrectionPanelCtl);

    // Create navigation panel
    m_pNavPanelCtl = new CNavigationPanelCtl(
        this, m_pImageProcPanelCtl->GetPanel(), &m_bFullScreenMode);
    m_pPanelMgr->AddPanelController(m_pNavPanelCtl);

    // Create animation control panel
    m_pAnimPanelCtl = new CAnimationPanelCtl(
        this, m_pImageProcPanelCtl->GetPanel(), m_pNavPanelCtl->GetPanel());
    m_pPanelMgr->AddPanelController(m_pAnimPanelCtl);

    // Create SSIMULACRA2 quality comparison HUD panel
    m_pQualityComparePanelCtl = new CQualityComparePanelCtl(this);
    m_pPanelMgr->AddPanelController(m_pQualityComparePanelCtl);

    // Create GDI Export Wizard modal panel
    m_pExportWizardPanelCtl = new CExportWizardPanelCtl(this);
    m_pPanelMgr->AddPanelController(m_pExportWizardPanelCtl);

    // Create window button panel (on top, right)
    m_pWndButtonPanelCtl =
        new CWndButtonPanelCtl(this, m_pImageProcPanelCtl->GetPanel());
    m_pPanelMgr->AddPanelController(m_pWndButtonPanelCtl);

    // Create info button panel (on top, left)
    m_pInfoButtonPanelCtl =
        new CInfoButtonPanelCtl(this, m_pImageProcPanelCtl->GetPanel());
    m_pPanelMgr->AddPanelController(m_pInfoButtonPanelCtl);

    // Create zoom navigator
    m_pZoomNavigatorCtl = new CZoomNavigatorCtl(
        this, m_pImageProcPanelCtl->GetPanel(), m_pNavPanelCtl->GetPanel());

    // set icons (for toolbar)
    HICON hIcon = (HICON)::LoadImage(
        _Module.GetResourceInstance(), MAKEINTRESOURCE(IDR_MAINFRAME),
        IMAGE_ICON, ::GetSystemMetrics(SM_CXICON),
        ::GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR | LR_SHARED);
    SetIcon(hIcon, TRUE);
    HICON hIconSmall = (HICON)::LoadImage(
        _Module.GetResourceInstance(), MAKEINTRESOURCE(IDR_MAINFRAME),
        IMAGE_ICON, ::GetSystemMetrics(SM_CXSMICON),
        ::GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR | LR_SHARED);
    SetIcon(hIconSmall, FALSE);

    // turn on/off mouse coursor
    m_bMouseOn = !m_bFullScreenMode;
    ::ShowCursor(m_bMouseOn);

    // intitialize list of files to show with startup file (and folder)
    m_pFileList = new CFileList(m_sStartupFile, *m_pDirectoryWatcher,
                                (m_eForcedSorting == Helpers::FS_Undefined)
                                    ? sp.Sorting()
                                    : m_eForcedSorting,
                                sp.IsSortedAscending(), sp.WrapAroundFolder(),
                                0, m_eForcedSorting != Helpers::FS_Undefined);
    m_pFileList->SetNavigationMode(sp.Navigation());

    // pre-initialize parameter DB on UI thread before background loading
    // threads are created
    CParameterDB::This();

    // create thread pool for processing requests on multiple CPU cores
    CProcessingThreadPool::This().CreateThreadPoolThreads();

    // create JPEG provider and request first image - do no processing yet if
    // not in fullscreen mode (as we do not know the size yet)
    m_pJPEGProvider =
        new CJPEGProvider(m_hWnd, NUM_THREADS, READ_AHEAD_BUFFERS);
    CProcessParams initProcParams;
    CreateProcessParams(!m_bFullScreenMode, initProcParams);
    m_pCurrentImage = m_pJPEGProvider->RequestImage(
        m_pFileList, CJPEGProvider::FORWARD, m_pFileList->Current(), 0,
        initProcParams, m_bOutOfMemoryLastImage, m_bExceptionErrorLastImage);
    if (m_pCurrentImage != NULL && m_pCurrentImage->IsAnimation())
    {
        StartAnimation();
    }
    m_nLastLoadError = GetLoadErrorAfterOpenFile();
    CheckIfApplyAutoFitWndToImage(true);
    AfterNewImageLoaded(true, true,
                        false);  // synchronize to per image parameters

    bool bShouldMaximize = false;
    if (!m_bFullScreenMode)
    {
        // Window mode, set correct window size while still hidden to avoid
        // startup flicker
        SetCurrentWindowStyle(false);
        if (!IsAdjustWindowToImage())
        {
            CRect windowRect = CMultiMonitorSupport::GetDefaultWindowRect();
            this->SetWindowPos(HWND_TOP, windowRect.left, windowRect.top,
                               windowRect.Width(), windowRect.Height(),
                               SWP_NOZORDER | SWP_NOCOPYBITS | SWP_NOACTIVATE |
                                   SWP_NOREDRAW | SWP_FRAMECHANGED);
        }
        else
        {
            AdjustWindowToImage(true);
        }
        bShouldMaximize = sp.DefaultMaximized() ||
                          (sp.StickyWindowSize() && sp.StickyWindowMaximized());
    }
    else
    {
        PrefetchDIB(m_monitorRect);
        SetWindowLong(GWL_STYLE, 0);
        SetWindowPos(
            HWND_TOP, &m_monitorRect,
            SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW | SWP_FRAMECHANGED);
    }

    if (CSettingsProvider::This().WindowAlwaysOnTopOnStartup())
    {
        // if set by default for startup ... it is false by default, toggle =
        // true
        ToggleAlwaysOnTop();
    }

    m_bLockPaint = false;
    m_isBeforeFileSelected = m_sStartupFile.IsEmpty();

    if (m_nAutoStartSlideShow > 0)
    {
        StartMovieMode(1.0 / m_nAutoStartSlideShow);
    }

    this->DragAcceptFiles();

    DarkMode::ApplyToWindow(m_hWnd);

    this->ShowWindow(bShouldMaximize ? SW_SHOWMAXIMIZED : SW_SHOW);
    this->Invalidate(FALSE);

    return TRUE;
}

void CMainDlg::HandleFirstPaintStartup()
{
    static bool s_bFirst = true;
    if (!s_bFirst)
    {
        return;
    }
    s_bFirst = false;
    if (m_sStartupFile.IsEmpty())
    {
        if (CSettingsProvider::This().SkipFileOpenDialogOnStartup())
        {
            m_isBeforeFileSelected = false;
        }
        else
        {
            OpenFileWithDialog(true, true);
            Invalidate(TRUE);
        }
    }
}

void* CMainDlg::GetCurrentImageDIB(const CSize& newSize,
                                   const CSize& clippedSize,
                                   const CPoint& offsetsInImage)
{
    if (m_pUnsharpMaskPanelCtl->IsVisible())
    {
        return m_pUnsharpMaskPanelCtl->GetUSMDIBForPreview(
            clippedSize, offsetsInImage, *m_pImageProcParams,
            CreateProcessingFlags(
                m_bHQResampling && !m_bTemporaryLowQ && !m_bZoomMode,
                m_bAutoContrast, m_bAutoContrastSection, m_bLDC, false,
                m_bLandscapeMode));
    }
    if (m_pRotationPanelCtl->IsVisible())
    {
        return m_pRotationPanelCtl->GetDIBForPreview(
            newSize, clippedSize, offsetsInImage, *m_pImageProcParams,
            CreateProcessingFlags(false, m_bAutoContrast,
                                  m_bAutoContrastSection, m_bLDC, false,
                                  m_bLandscapeMode));
    }
    if (m_pTiltCorrectionPanelCtl->IsVisible())
    {
        return m_pTiltCorrectionPanelCtl->GetDIBForPreview(
            newSize, clippedSize, offsetsInImage, *m_pImageProcParams,
            CreateProcessingFlags(false, m_bAutoContrast,
                                  m_bAutoContrastSection, m_bLDC, false,
                                  m_bLandscapeMode));
    }
    EProcessingFlags eFlags = CreateProcessingFlags(
        (m_bHQResampling || m_pCurrentImage->IsVectorImage()) &&
            !m_bTemporaryLowQ && !m_bZoomMode,
        m_bAutoContrast, m_bAutoContrastSection, m_bLDC, false,
        m_bLandscapeMode);
    void* pCurDIB = m_pCurrentImage->GetDIB(
        newSize, clippedSize, offsetsInImage, *m_pImageProcParams, eFlags);
    if (m_pQualityComparePanelCtl != NULL &&
        m_pQualityComparePanelCtl->IsComparisonActive() &&
        m_pQualityComparePanelCtl->GetViewMode() != CVM_Current)
    {
        void* pCompareDIB = m_pQualityComparePanelCtl->GetComparisonDIB(
            newSize, clippedSize, offsetsInImage, *m_pImageProcParams, eFlags,
            pCurDIB);
        if (pCompareDIB != NULL)
        {
            return pCompareDIB;
        }
    }
    return pCurDIB;
}

void CMainDlg::PaintCurrentImage(CPaintDC& dc,
                                 CBrush& backBrush,
                                 CPaintMemDCMgr& memDCMgr,
                                 std::list<CRect>& excludedClippingRects,
                                 CRectF& visRectZoomNavigator)
{
    // do this as very first - may changes size of image
    m_pCurrentImage->VerifyRotation(
        CRotationParams(m_pCurrentImage->GetRotationParams(), m_nRotation));

    // Find out zoom multiplier if not yet known
    if (m_dZoomMult < 0.0)
    {
        m_dZoomMult = GetZoomMultiplier(m_pCurrentImage, m_clientRect);
    }

    // find out the new virtual image size and the size of the bitmap to request
    Helpers::EAutoZoomMode eAutoZoom = Helpers::EffectiveAutoZoomMode(
        IsAdjustWindowToImage()
            ? Helpers::ZM_FitToScreenNoZoom
            : (m_isUserFitToScreen ? m_autoZoomFitToScreen : GetAutoZoomMode()),
        m_pCurrentImage->IsVectorImage());
    CSize newSize = Helpers::GetVirtualImageSize(
        m_pCurrentImage->OrigSize(), m_clientRect.Size(), eAutoZoom, m_dZoom,
        m_pCurrentImage->MaxVirtualDimension());
    m_virtualImageSize = newSize;
    m_dRealizedZoom = (double)newSize.cx / m_pCurrentImage->OrigSize().cx;
    CPoint unlimitedOffsets = m_offsets;
    m_offsets = Helpers::LimitOffsets(m_offsets, m_clientRect.Size(), newSize);
    m_DIBOffsets =
        m_bZoomMode ? CPoint(unlimitedOffsets - m_offsets) : CPoint(0, 0);

    // Clip to client rectangle and request the DIB
    CSize clippedSize(min(m_clientRect.Width(), newSize.cx),
                      min(m_clientRect.Height(), newSize.cy));
    CPoint offsetsInImage =
        m_pCurrentImage->ConvertOffset(newSize, clippedSize, m_offsets);
    void* pDIBData = GetCurrentImageDIB(newSize, clippedSize, offsetsInImage);

    // Zoom navigator - check if visible and create exclusion rectangle
    if (m_pZoomNavigatorCtl->IsVisible())
    {
        visRectZoomNavigator = m_pZoomNavigatorCtl->GetVisibleRect(
            newSize, clippedSize, offsetsInImage);
        excludedClippingRects.push_back(m_pZoomNavigatorCtl->PanelRect());
    }

    m_pPanelMgr->OnPrePaint(dc);
    m_pPanelMgr->PrepareMemDCMgr(memDCMgr, excludedClippingRects);
    memDCMgr.ExcludeFromClippingRegion(dc, excludedClippingRects);

    // Paint the DIB
    if (pDIBData != NULL)
    {
        BITMAPINFO bmInfo{};
        CPoint ptDIBStart = HelpersGUI::DrawDIB32bppWithBlackBorders(
            dc, bmInfo, pDIBData, backBrush, m_clientRect, clippedSize,
            m_DIBOffsets);
        m_lastDIBScreenRect = CRect(ptDIBStart, clippedSize);
        // The DIB is also blitted into the memory DCs of the panels
        memDCMgr.BlitImageToMemDC(pDIBData, &bmInfo, ptDIBStart,
                                  m_pNavPanelCtl->CurrentBlendingFactor());
    }
    else
    {
        m_lastDIBScreenRect = CRect(0, 0, 0, 0);
    }
    if (m_bZoomMode)
    {
        m_offsets = unlimitedOffsets;
    }
}

void CMainDlg::PaintOverlays(CPaintDC& dc,
                             const CRect& imageProcessingArea,
                             const CRectF& visRectZoomNavigator,
                             CPaintMemDCMgr& memDCMgr)
{
    // paint zoom navigator
    bool bRotationVisible = m_pRotationPanelCtl->IsVisible();
    bool bTiltVisible = m_pTiltCorrectionPanelCtl->IsVisible();
    CTrapezoid trapezoid;
    if (m_pCurrentImage != NULL && bTiltVisible)
    {
        m_pTiltCorrectionPanelCtl->GetCurrentTrapezoid(
            CZoomNavigator::GetNavigatorRect(m_pCurrentImage,
                                             m_pImageProcPanelCtl->PanelRect(),
                                             m_pNavPanelCtl->PanelRect())
                .Size(),
            trapezoid);
    }
    m_pZoomNavigatorCtl->OnPaint(
        dc, visRectZoomNavigator, m_pImageProcParams,
        CreateProcessingFlags(!bRotationVisible && !bTiltVisible,
                              m_bAutoContrast, false, m_bLDC, false,
                              m_bLandscapeMode),
        bRotationVisible ? m_pRotationPanelCtl->GetLQRotationAngle() : 0.0,
        bTiltVisible ? &trapezoid : NULL);

    // Display file name if enabled
    DisplayFileName(imageProcessingArea, dc, m_dRealizedZoom);

    // Display errors and warnings
    DisplayErrors(m_pCurrentImage, m_clientRect, dc);

    // Paint split-wipe divider before panels so HUD panels sit cleanly on top
    if (m_pQualityComparePanelCtl != NULL)
    {
        m_pQualityComparePanelCtl->PaintSplitOverlay(dc, m_lastDIBScreenRect);
    }

    // Now blit the memory DCs of the panels to the screen
    memDCMgr.PaintMemDCToScreen();

    // Show timing info if requested
    if (SHOW_TIMING_INFO && m_pCurrentImage != NULL)
    {
        WCHAR buff[256];
        swprintf_s(buff, 256,
                   L"Loading: %.2f ms, Last op: %.2f ms, Last resize: %s, Last "
                   L"sharpen: %.2f ms",
                   m_pCurrentImage->GetLoadTickCount(),
                   m_pCurrentImage->LastOpTickCount(),
                   (LPCWSTR)CBasicProcessing::TimingInfo(),
                   m_pCurrentImage->GetUnsharpMaskTickCount());
        dc.SetTextColor(RGB(255, 255, 255));
        dc.SetBkMode(OPAQUE);
        dc.TextOut(5, 5, buff);
        dc.SetBkMode(TRANSPARENT);
    }

    // Show current zoom factor
    if (m_bInZooming || m_bShowZoomFactor)
    {
        WCHAR buff[32];
        swprintf_s(buff, 32, L"%d %%", int(m_dZoom * 100 + 0.5));
        dc.SetTextColor(CSettingsProvider::This().ColorGUI());
        HelpersGUI::SelectDefaultFileNameFont(dc);
        HelpersGUI::DrawTextBordered(
            dc, buff, GetZoomTextRect(imageProcessingArea), DT_RIGHT);
    }

    // let crop controller and panels paint its stuff
    m_pCropCtl->OnPaint(dc);
    m_pPanelMgr->OnPostPaint(dc);

    SetCursorForMoveSection();
}

LRESULT CMainDlg::OnPaint(UINT /*uMsg*/,
                          WPARAM /*wParam*/,
                          LPARAM /*lParam*/,
                          BOOL& /*bHandled*/)
{
    if (m_bLockPaint)
    {
        return 0;
    }

    // On first paint show 'Open File' dialog if no file passed on command line
    HandleFirstPaintStartup();

    CPaintDC dc(m_hWnd);
    m_dRealizedZoom = 1.0;

    this->GetClientRect(&m_clientRect);
    CRect imageProcessingArea = m_pImageProcPanelCtl->PanelRect();
    CRectF visRectZoomNavigator(0.0f, 0.0f, 1.0f, 1.0f);
    CBrush backBrush;
    backBrush.CreateSolidBrush(CSettingsProvider::This().ColorBackground());

    std::list<CRect> excludedClippingRects;

    // Panels are handled over memory DCs to eliminate flickering
    CPaintMemDCMgr memDCMgr(dc);

    if (m_pCurrentImage == NULL)
    {
        m_pPanelMgr->OnPrePaint(dc);
        m_pPanelMgr->PrepareMemDCMgr(memDCMgr, excludedClippingRects);
        memDCMgr.ExcludeFromClippingRegion(dc, excludedClippingRects);
        dc.FillRect(&m_clientRect, backBrush);
    }
    else
    {
        PaintCurrentImage(dc, backBrush, memDCMgr, excludedClippingRects,
                          visRectZoomNavigator);
    }

    // Restore the old clipping region by adding the excluded rectangles again
    memDCMgr.IncludeIntoClippingRegion(dc, excludedClippingRects);

    PaintOverlays(dc, imageProcessingArea, visRectZoomNavigator, memDCMgr);

    return 0;
}

void CMainDlg::PaintToDC(CDC& dc)
{
    COLORREF backColor = CSettingsProvider::This().ColorBackground();
    if (backColor == 0)
    {
        backColor = RGB(0, 0, 1);  // these f**ing nVidia drivers have a bug
                                   // when blending pure black
    }
    CBrush backBrush;
    backBrush.CreateSolidBrush(backColor);
    m_dRealizedZoom = 1.0;

    CJPEGImage* pCurrentImage = GetCurrentImage();
    if (pCurrentImage == NULL)
    {
        dc.FillRect(&m_clientRect, backBrush);
    }
    else
    {
        // do this as very first - may changes size of image
        pCurrentImage->VerifyRotation(
            CRotationParams(pCurrentImage->GetRotationParams(), GetRotation()));

        // find out the new virtual image size and the size of the bitmap to
        // request
        double dZoom = m_dZoom;
        Helpers::EAutoZoomMode eAutoZoom = Helpers::EffectiveAutoZoomMode(
            GetAutoZoomMode(), pCurrentImage->IsVectorImage());
        CSize newSize = Helpers::GetVirtualImageSize(
            pCurrentImage->OrigSize(), m_clientRect.Size(), eAutoZoom, dZoom,
            pCurrentImage->MaxVirtualDimension());
        CPoint offsets =
            Helpers::LimitOffsets(GetOffsets(), m_clientRect.Size(), newSize);
        m_dRealizedZoom = (double)newSize.cx / m_pCurrentImage->OrigSize().cx;

        // Clip to client rectangle and request the DIB
        CSize clippedSize(min(m_clientRect.Width(), newSize.cx),
                          min(m_clientRect.Height(), newSize.cy));
        CPoint offsetsInImage =
            pCurrentImage->ConvertOffset(newSize, clippedSize, offsets);

        void* pDIBData = pCurrentImage->GetDIB(
            newSize, clippedSize, offsetsInImage, *GetImageProcessingParams(),
            CreateDefaultProcessingFlags());
        if (pDIBData != NULL)
        {
            BITMAPINFO bmInfo{};
            HelpersGUI::DrawDIB32bppWithBlackBorders(dc, bmInfo, pDIBData,
                                                     backBrush, m_clientRect,
                                                     clippedSize, CPoint(0, 0));
        }

        CRect imageProcessingArea = m_pImageProcPanelCtl->PanelRect();

        if (m_pEXIFDisplayCtl->IsVisible())
        {
            m_pEXIFDisplayCtl->OnPrePaintMainDlg(dc);
            BlendBlackRect(dc, *m_pEXIFDisplayCtl->GetPanel(), 0.5f);
            m_pEXIFDisplayCtl->OnPaintPanel(dc, CPoint(0, 0));
        }

        DisplayFileName(imageProcessingArea, dc, m_dRealizedZoom);
        DisplayErrors(pCurrentImage, m_clientRect, dc);
    }
}

void CMainDlg::BlendBlackRect(CDC& targetDC, CPanel& panel, float fBlendFactor)
{
    int nW = panel.PanelRect().Width(), nH = panel.PanelRect().Height();
    CDC memDCPanel;
    memDCPanel.CreateCompatibleDC(targetDC);
    CBitmap bitmapPanel;
    bitmapPanel.CreateCompatibleBitmap(targetDC, nW, nH);
    HBITMAP hOldBmp = memDCPanel.SelectBitmap(bitmapPanel);
    memDCPanel.FillSolidRect(
        0, 0, nW, nH,
        RGB(0, 0, 1));  // nVidia workaround: blending pure black has a bug

    BLENDFUNCTION blendFunc{};
    blendFunc.BlendOp = AC_SRC_OVER;
    blendFunc.SourceConstantAlpha = (unsigned char)(fBlendFactor * 255 + 0.5f);
    blendFunc.AlphaFormat = 0;
    targetDC.AlphaBlend(panel.PanelRect().left, panel.PanelRect().top, nW, nH,
                        memDCPanel, 0, 0, nW, nH, blendFunc);
    memDCPanel.SelectBitmap(hOldBmp);
}

void CMainDlg::DisplayErrors(CJPEGImage* pCurrentImage,
                             const CRect& clientRect,
                             CDC& dc)
{
    dc.SetTextColor(CSettingsProvider::This().ColorGUI());
    if (m_sStartupFile.IsEmpty() && m_pCurrentImage == NULL)
    {
        CRect rectText(0,
                       clientRect.Height() / 2 - HelpersGUI::ScaleToScreen(40),
                       clientRect.Width(), clientRect.Height());
        if (m_isBeforeFileSelected)
        {
            dc.DrawText(CNLS::GetString(
                            L"Select file to display in 'File Open' dialog"),
                        -1, &rectText, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
        }
        else
        {
            dc.DrawText(
                CString(CNLS::GetString(L"No image loaded!")) + L"\n\n" +
                    CNLS::GetString(L"Right mouse button: Context menu") +
                    L"\nCtrl-V: " + CNLS::GetString(L"Paste from clipboard") +
                    L"\nCtrl-O: " +
                    CNLS::GetString(L"Open new image or slideshow file") +
                    L"\n\n" + CNLS::GetString(L"Press ESC to exit..."),
                -1, &rectText, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
        }
    }
    else if (pCurrentImage == NULL)
    {
        HelpersGUI::DrawImageLoadErrorText(
            dc, clientRect,
            (m_nLastLoadError == HelpersGUI::FileLoad_SlideShowListInvalid)
                ? (LPCWSTR)m_sStartupFile
            : (m_nLastLoadError == HelpersGUI::FileLoad_NoFilesInDirectory)
                ? m_pFileList->CurrentDirectory()
                : CurrentFileName(false),
            m_nLastLoadError,
            (m_bOutOfMemoryLastImage ? HelpersGUI::FileLoad_OutOfMemory : 0) |
                (m_bExceptionErrorLastImage
                     ? HelpersGUI::FileLoad_ExceptionError
                     : 0));
    }
}

void CMainDlg::DisplayFileName(const CRect& imageProcessingArea,
                               CDC& dc,
                               double realizedZoom)
{
    dc.SetBkMode(TRANSPARENT);
    dc.SetTextColor(CSettingsProvider::This().ColorFileName());
    dc.SetBkColor(RGB(0, 0, 0));

    if (m_bShowFileName)
    {
        HelpersGUI::SelectDefaultFileNameFont(dc);
        CString sFileName = Helpers::GetFileInfoString(
            CSettingsProvider::This().FileNameFormat(), m_pCurrentImage,
            m_pFileList, realizedZoom);
        HelpersGUI::DrawTextBordered(
            dc, sFileName,
            CRect(HelpersGUI::ScaleToScreen(2) + imageProcessingArea.left, 0,
                  imageProcessingArea.right, HelpersGUI::ScaleToScreen(30)),
            DT_LEFT);
    }
}

LRESULT CMainDlg::OnSize(UINT /*uMsg*/,
                         WPARAM /*wParam*/,
                         LPARAM /*lParam*/,
                         BOOL& /*bHandled*/)
{
    bool bKeepFitToScreen =
        !m_bResizeForNewImage &&
        fabs(m_dZoom - GetZoomFactorForFitToScreen(false, false)) < 0.01;
    this->GetClientRect(&m_clientRect);
    this->Invalidate(FALSE);
    if (m_clientRect.Width() < HelpersGUI::ScaleToScreen(800))
    {
        if (m_pImageProcPanelCtl != NULL)
        {
            m_pImageProcPanelCtl->SetVisible(false);
        }
    }
    if (m_pNavPanelCtl != NULL)
    {
        m_pNavPanelCtl->AdjustMaximalWidth(m_clientRect.Width() -
                                           HelpersGUI::ScaleToScreen(16));
    }
    if (m_pAnimPanelCtl != NULL)
    {
        m_pAnimPanelCtl->GetPanel()->RequestRepositioning();
    }
    m_nMouseX = m_nMouseY = -1;

    // keep fit to screen
    if (bKeepFitToScreen)
    {
        if (fabs(m_dZoom - GetZoomFactorForFitToScreen(false, false)) >=
            0.00001)
        {
            StartLowQTimer(ZOOM_TIMEOUT);
        }
        ResetZoomToFitScreen(false, false, false);
    }
    return 0;
}

LRESULT CMainDlg::OnGetMinMaxInfo(UINT /*uMsg*/,
                                  WPARAM /*wParam*/,
                                  LPARAM lParam,
                                  BOOL& /*bHandled*/)
{
    if (m_pJPEGProvider != NULL)
    {
        MINMAXINFO* pMinMaxInfo = (MINMAXINFO*)lParam;
        CSize minimalSize = CSettingsProvider::This().MinimalWindowSize();
        pMinMaxInfo->ptMinTrackSize =
            CPoint(max(0, minimalSize.cx), max(0, minimalSize.cy));
        return 1;
    }
    else
    {
        return 0;
    }
}

LRESULT CMainDlg::OnAnotherInstanceStarted(UINT /*uMsg*/,
                                           WPARAM /*wParam*/,
                                           LPARAM lParam,
                                           BOOL& bHandled)
{
    bHandled = FALSE;
    COPYDATASTRUCT* pData = (COPYDATASTRUCT*)lParam;
    if (pData != NULL && pData->dwData == KEY_MAGIC && pData->lpData != NULL &&
        pData->cbData >= sizeof(WCHAR) &&
        ((m_bFullScreenMode &&
          CSettingsProvider::This().SingleFullScreenInstance()) ||
         CSettingsProvider::This().SingleInstance()))
    {
        m_sStartupFile = CString((LPCWSTR)pData->lpData,
                                 (int)(pData->cbData / sizeof(WCHAR) - 1));
        ::PostMessage(m_hWnd, WM_LOAD_FILE_ASYNCH, 0, KEY_MAGIC);
        bHandled = TRUE;
        return KEY_MAGIC;
    }
    return 0;
}

LRESULT CMainDlg::OnLoadFileAsynch(UINT /*uMsg*/,
                                   WPARAM /*wParam*/,
                                   LPARAM lParam,
                                   BOOL& bHandled)
{
    bHandled = lParam == KEY_MAGIC;
    if (lParam == KEY_MAGIC && ::IsWindowEnabled(m_hWnd))
    {
        m_pPanelMgr->CancelModalPanel();
        GetNavPanelCtl()->HideNavPanelTemporary(true);
        StopMovieMode();
        StopAnimation();
        MouseOn();
        if (::IsIconic(m_hWnd))
        {
            ::ShowWindow(m_hWnd, SW_RESTORE);
        }
        ::SetForegroundWindow(m_hWnd);
        if (m_sStartupFile.IsEmpty())
        {
            OpenFile(NULL, false);
        }
        else
        {
            OpenFile(m_sStartupFile, false);
        }
    }
    return 0;
}

LRESULT CMainDlg::OnQualityCompareCompleted(UINT /*uMsg*/,
                                            WPARAM /*wParam*/,
                                            LPARAM lParam,
                                            BOOL& /*bHandled*/)
{
    if (m_pQualityComparePanelCtl != NULL)
    {
        m_pQualityComparePanelCtl->OnCompareCompleted((int)lParam);
    }
    return 0;
}

LRESULT CMainDlg::OnExportEstimateCompleted(UINT /*uMsg*/,
                                            WPARAM /*wParam*/,
                                            LPARAM lParam,
                                            BOOL& /*bHandled*/)
{
    if (m_pExportWizardPanelCtl != NULL)
    {
        m_pExportWizardPanelCtl->OnEstimateCompleted((int)lParam);
    }
    return 0;
}

LRESULT CMainDlg::OnClose(UINT /*uMsg*/,
                          WPARAM /*wParam*/,
                          LPARAM /*lParam*/,
                          BOOL& bHandled)
{
    CaptureWindowStateOnClose();
    bHandled = FALSE;
    return 0;
}

LRESULT CMainDlg::OnLButtonDown(UINT /*uMsg*/,
                                WPARAM /*wParam*/,
                                LPARAM lParam,
                                BOOL& /*bHandled*/)
{
    this->SetCapture();
    bool isCropping = m_pCropCtl->IsCropping();
    CPoint pointClicked(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
    bool bEatenByPanel =
        isCropping ? false
                   : m_pPanelMgr->OnMouseLButton(
                         MouseEvent_BtnDown, pointClicked.x, pointClicked.y);

    if (!bEatenByPanel && !isCropping && m_pQualityComparePanelCtl != NULL &&
        m_pQualityComparePanelCtl->OnSplitMouseLButton(
            MouseEvent_BtnDown, pointClicked.x, pointClicked.y))
    {
        return 0;
    }

    if (!bEatenByPanel)
    {
        bool bCtrl = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
        bool bShift = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;

        bool bDraggingRequired = m_virtualImageSize.cx > m_clientRect.Width() ||
                                 m_virtualImageSize.cy > m_clientRect.Height();
        bool bHandleByCropping =
            isCropping ||
            m_pCropCtl->HitHandle(pointClicked.x, pointClicked.y) !=
                CCropCtl::HH_None;
        bool bTransformPanelShown = m_pRotationPanelCtl->IsVisible() ||
                                    m_pTiltCorrectionPanelCtl->IsVisible();
        if (bHandleByCropping ||
            !m_pZoomNavigatorCtl->OnMouseLButton(
                MouseEvent_BtnDown, pointClicked.x, pointClicked.y))
        {
            if (!m_bZoomModeOnLeftMouse && !bHandleByCropping &&
                HandleMouseButtonByKeymap(VK_LBUTTON))
            {
                return 0;
            }
            bool bZoomMode = (bShift || m_bZoomModeOnLeftMouse) && !bCtrl &&
                             !bTransformPanelShown && !bHandleByCropping &&
                             !m_pUnsharpMaskPanelCtl->IsVisible() &&
                             !m_pExportWizardPanelCtl->IsVisible();
            if (bZoomMode)
            {
                m_bZoomMode = true;
                m_dStartZoom = m_dZoom;
                m_nCapturedX = m_nMouseX;
                m_nCapturedY = m_nMouseY;
            }
            else if ((bCtrl || bHandleByCropping ||
                      (!bDraggingRequired && m_bDefaultSelectionMode)) &&
                     !bTransformPanelShown)
            {
                // always go into selection/crop when in the right state and
                // CTRL held down, otherwise it depends on the
                // DefaultSelectionMode setting
                m_bSelectZoom = bShift;  // if shift, go into select-to-zoom
                                         // mode (no crop popup)
                m_pCropCtl->StartCropping(pointClicked.x, pointClicked.y);
            }
            else if (bDraggingRequired && !bTransformPanelShown)
            {
                StartDragging(pointClicked.x, pointClicked.y, false);
            }
        }
        SetCursorForMoveSection();
    }

    m_pCropCtl->ResetStartCropOnNextClick();
    return 0;
}

LRESULT CMainDlg::OnLButtonUp(UINT /*uMsg*/,
                              WPARAM /*wParam*/,
                              LPARAM lParam,
                              BOOL& /*bHandled*/)
{
    if (m_pQualityComparePanelCtl != NULL &&
        m_pQualityComparePanelCtl->OnSplitMouseLButton(
            MouseEvent_BtnUp, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)))
    {
        return 0;
    }
    if (m_bZoomMode)
    {
        m_bZoomMode = false;
        AdjustWindowToImage(false);
        Invalidate(FALSE);
    }
    else if (m_bDragging)
    {
        EndDragging();
    }
    else if (m_pCropCtl->IsCropping())
    {
        m_pCropCtl->EndCropping(!m_bSelectZoom);
        if (m_bSelectZoom)
        {
            // select to zoom
            m_bSelectZoom = false;
            ZoomToSelection();
            m_pCropCtl->AbortCropping();
        }
    }
    else
    {
        m_pPanelMgr->OnMouseLButton(MouseEvent_BtnUp, GET_X_LPARAM(lParam),
                                    GET_Y_LPARAM(lParam));
    }
    ::ReleaseCapture();
    InvalidateHelpDlg();
    return 0;
}

// based on
// https://www.codeproject.com/Articles/18400/How-to-move-a-dialog-which-does-not-have-a-caption
// https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-nchittest
LRESULT CMainDlg::OnNCHitTest(UINT uMsg,
                              WPARAM wParam,
                              LPARAM lParam,
                              BOOL& bHandled)
{
    bool bAlt = (::GetKeyState(VK_MENU) & 0x8000) != 0;
    bool bLButton = ::GetAsyncKeyState(MK_LBUTTON) < 0;

    // only move when alt is held down, double click causes this to expand as
    // well
    if (!m_bFullScreenMode && bAlt &&
        ::DefWindowProc(m_hWnd, uMsg, wParam, lParam) == HTCLIENT && bLButton)
    {
        // don't allow intercepting if we're in full screen mode
        // (which is really just the window repositioned so the titlebar falls
        // off the screen)
        return HTCAPTION;
    }

    bHandled = FALSE;  // if not moving window, considered unhandled, or else
                       // all the mouse button code stops working
    return 0;
}

LRESULT CMainDlg::OnNCLButtonDown(UINT /*uMsg*/,
                                  WPARAM /*wParam*/,
                                  LPARAM /*lParam*/,
                                  BOOL& bHandled)
{
    m_dZoomAtResizeStart = m_dZoom;
    bHandled = FALSE;  // do not handle message, this would block correct
                       // processing by OS
    return 0;
}

LRESULT CMainDlg::OnRButtonDown(UINT /*uMsg*/,
                                WPARAM /*wParam*/,
                                LPARAM /*lParam*/,
                                BOOL& bHandled)
{
    bHandled = HandleMouseButtonByKeymap(VK_RBUTTON);
    return 0;
}

LRESULT CMainDlg::OnRButtonUp(UINT /*uMsg*/,
                              WPARAM /*wParam*/,
                              LPARAM /*lParam*/,
                              BOOL& bHandled)
{
    bHandled = HandleMouseButtonByKeymap(VK_RBUTTON, false);
    return 0;
}

LRESULT CMainDlg::OnMButtonDown(UINT /*uMsg*/,
                                WPARAM /*wParam*/,
                                LPARAM lParam,
                                BOOL& /*bHandled*/)
{
    this->SetCapture();
    if (HandleMouseButtonByKeymap(VK_MBUTTON))
    {
        return 0;
    }
    StartDragging(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), false);
    return 0;
}

LRESULT CMainDlg::OnMButtonUp(UINT /*uMsg*/,
                              WPARAM /*wParam*/,
                              LPARAM /*lParam*/,
                              BOOL& /*bHandled*/)
{
    EndDragging();
    ::ReleaseCapture();
    return 0;
}

LRESULT CMainDlg::OnLButtonDblClk(UINT /*uMsg*/,
                                  WPARAM /*wParam*/,
                                  LPARAM lParam,
                                  BOOL& /*bHandled*/)
{
    if (!m_bDragging && !m_pCropCtl->IsCropping())
    {
        if (m_pPanelMgr->OnMouseLButton(MouseEvent_BtnDblClk,
                                        GET_X_LPARAM(lParam),
                                        GET_Y_LPARAM(lParam)))
        {
            return 0;
        }
        if (m_pQualityComparePanelCtl != NULL &&
            m_pQualityComparePanelCtl->OnSplitMouseLButton(
                MouseEvent_BtnDblClk, GET_X_LPARAM(lParam),
                GET_Y_LPARAM(lParam)))
        {
            return 0;
        }
    }
    if (!m_pCropCtl->IsCropping() && m_pCurrentImage != NULL)
    {
        if (HandleMouseButtonByKeymap(VK_LBUTTONDBLCLK))
        {
            return 0;
        }
        double dZoom = -1.0;
        Helpers::EAutoZoomMode eAutoZoom = Helpers::EffectiveAutoZoomMode(
            IsAdjustWindowToImage() ? Helpers::ZM_FitToScreenNoZoom
                                    : GetAutoZoomMode(),
            m_pCurrentImage->IsVectorImage());
        CSize sizeAutoZoom = Helpers::GetVirtualImageSize(
            m_pCurrentImage->OrigSize(), m_clientRect.Size(), eAutoZoom, dZoom,
            m_pCurrentImage->MaxVirtualDimension());
        if (sizeAutoZoom != m_virtualImageSize)
        {
            ExecuteCommand(GetAutoZoomMode() * 10 + IDM_AUTO_ZOOM_FIT_NO_ZOOM);
        }
        else
        {
            ResetZoomTo100Percents(true);
        }
    }
    return 0;
}

LRESULT CMainDlg::OnXButtonDown(UINT /*uMsg*/,
                                WPARAM wParam,
                                LPARAM /*lParam*/,
                                BOOL& /*bHandled*/)
{
    if (!m_pPanelMgr->IsModalPanelShown())
    {
        if (HandleMouseButtonByKeymap((GET_XBUTTON_WPARAM(wParam) == XBUTTON1)
                                          ? VK_XBUTTON1
                                          : VK_XBUTTON2))
        {
            return 0;
        }
        bool bExchangeXButtons = CSettingsProvider::This().ExchangeXButtons();
        if (GET_XBUTTON_WPARAM(wParam) == XBUTTON1)
        {
            GotoImage(bExchangeXButtons ? POS_Next : POS_Previous);
        }
        else
        {
            GotoImage(bExchangeXButtons ? POS_Previous : POS_Next);
        }
    }
    return 0;
}

LRESULT CMainDlg::OnMouseMove(UINT /*uMsg*/,
                              WPARAM /*wParam*/,
                              LPARAM lParam,
                              BOOL& /*bHandled*/)
{
    // Turn mouse pointer on when mouse has moved some distance
    int nOldMouseY = m_nMouseY;
    int nOldMouseX = m_nMouseX;
    m_nMouseX = GET_X_LPARAM(lParam);
    m_nMouseY = GET_Y_LPARAM(lParam);
    if (!m_bDragging)
    {
        if (m_startMouse.x == -1 && m_startMouse.y == -1)
        {
            m_startMouse.x = m_nMouseX;
            m_startMouse.y = m_nMouseY;
        }
        else
        {
            if (abs(m_nMouseX - m_startMouse.x) +
                    abs(m_nMouseY - m_startMouse.y) >
                50)
            {
                MouseOn();
            }
        }
    }

    // Do dragging or cropping when needed, else pass event to panel manager and
    // zoom navigator
    bool bMouseCursorSet = false;
    if (m_pQualityComparePanelCtl != NULL &&
        m_pQualityComparePanelCtl->IsDraggingSplit())
    {
        bMouseCursorSet =
            m_pQualityComparePanelCtl->OnSplitMouseMove(m_nMouseX, m_nMouseY);
    }
    else if (m_bZoomMode)
    {
        int nDX = m_nMouseX - m_nCapturedX;
        double dFactor = 1 + pow(nDX * nDX, 0.8) / 1500;
        if (nDX < 0)
        {
            dFactor = 1.0 / dFactor;
        }
        PerformZoom(m_dStartZoom * dFactor, false, true, false);
    }
    else if (m_bDragging)
    {
        DoDragging();
    }
    else if (m_pCropCtl->IsCropping())
    {
        bMouseCursorSet = m_pCropCtl->DoCropping(m_nMouseX, m_nMouseY);
    }
    else if (!m_pPanelMgr->OnMouseMove(m_nMouseX, m_nMouseY))
    {
        if (m_pQualityComparePanelCtl != NULL &&
            m_pQualityComparePanelCtl->OnSplitMouseMove(m_nMouseX, m_nMouseY))
        {
            bMouseCursorSet = true;
        }
        else
        {
            m_pZoomNavigatorCtl->OnMouseMove(nOldMouseX, nOldMouseY);
        }
    }
    if (!m_bPanMouseCursorSet && !bMouseCursorSet)
    {
        if (!m_pPanelMgr->MouseCursorCaptured() &&
            (m_pQualityComparePanelCtl == NULL ||
             !m_pQualityComparePanelCtl->IsSplitCursorActive()))
        {
            ::SetCursor(::LoadCursor(NULL, IDC_ARROW));
        }
    }

    return 0;
}

LRESULT CMainDlg::OnMouseWheel(UINT /*uMsg*/,
                               WPARAM wParam,
                               LPARAM /*lParam*/,
                               BOOL& /*bHandled*/)
{
    bool bCtrl = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
    int nDelta = GET_WHEEL_DELTA_WPARAM(wParam);
    if (!bCtrl && CSettingsProvider::This().NavigateWithMouseWheel() &&
        !m_pPanelMgr->IsModalPanelShown())
    {
        if (nDelta < 0)
        {
            GotoImage(POS_Next);
        }
        else if (nDelta > 0)
        {
            GotoImage(POS_Previous);
        }
    }
    else if (m_dZoom > 0 && !m_pUnsharpMaskPanelCtl->IsVisible() &&
             !m_pExportWizardPanelCtl->IsVisible())
    {
        PerformZoom(CSettingsProvider::This().MouseWheelZoomSpeed() *
                        double(nDelta) / WHEEL_DELTA,
                    true, m_bMouseOn, true);
    }
    return 0;
}

LRESULT CMainDlg::OnKeyDown(UINT /*uMsg*/,
                            WPARAM wParam,
                            LPARAM /*lParam*/,
                            BOOL& /*bHandled*/)
{
    bool bCtrl = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
    bool bShift = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
    bool bAlt = (::GetKeyState(VK_MENU) & 0x8000) != 0;
    if (m_pPanelMgr->OnKeyDown((unsigned int)wParam, bShift, bAlt, bCtrl))
    {
        return 1;  // a panel has handled the key
    }
    bool bHandled = false;
    if (wParam == VK_ESCAPE && CloseHelpDlg())
    {
        bHandled = true;
    }
    else if (wParam == VK_ESCAPE && m_pCropCtl->IsCropping())
    {
        bHandled = true;
        m_pCropCtl->AbortCropping();
    }
    else if (!bCtrl && wParam != VK_ESCAPE &&
             m_nLastLoadError == HelpersGUI::FileLoad_NoFilesInDirectory &&
             !m_sStartupFile.IsEmpty())
    {
        // search in subfolders if initial directory has no images
        bHandled = true;
        m_pFileList->SetNavigationMode(Helpers::NM_LoopSubDirectories);
        GotoImage(POS_Next);
    }
    else if (wParam >= '1' && wParam <= '9' && (!bShift || bCtrl))
    {
        // Start the slideshow
        bHandled = true;
        int nValue = (int)wParam - '1' + 1;
        if (bCtrl && bShift)
        {
            nValue *= 10;  // 1/100 seconds
        }
        else if (bCtrl)
        {
            nValue *= 100;  // 1/10 seconds
        }
        else
        {
            nValue *= 1000;  // seconds
        }
        StartMovieMode(1000.0 / nValue);
    }
    else if (wParam == VK_F1)
    {
        bHandled = true;
        ExecuteCommand(IDM_HELP);
    }
    else
    {
        int nCommand =
            m_pKeyMap->GetCommandIdForKey((int)wParam, bAlt, bCtrl, bShift);
        if (nCommand > 0)
        {
            bHandled = true;
            ExecuteCommand(nCommand);
        }
    }

    if (!bHandled)
    {
        // look if any of the user commands wants to handle this key
        if (m_pFileList->Current() != NULL)
        {
            HandleUserCommands(
                CKeyMap::GetCombinedKeyCode((int)wParam, bAlt, bCtrl, bShift));
        }
    }

    return 1;
}

LRESULT CMainDlg::OnSysKeyDown(UINT /*uMsg*/,
                               WPARAM wParam,
                               LPARAM /*lParam*/,
                               BOOL& /*bHandled*/)
{
    if (m_pPanelMgr->IsModalPanelShown())
    {
        return 1;
    }
    bool bShift = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
    if (wParam == VK_F4)
    {
        CleanupAndTerminate();
    }
    else
    {
        int nCommand =
            m_pKeyMap->GetCommandIdForKey((int)wParam, true, false, bShift);
        if (nCommand > 0)
        {
            ExecuteCommand(nCommand);
        }
        else if (m_pFileList->Current() != NULL)
        {
            HandleUserCommands(
                CKeyMap::GetCombinedKeyCode((int)wParam, true, false, bShift));
        }
    }
    return 1;
}

LRESULT CMainDlg::OnGetDlgCode(UINT /*uMsg*/,
                               WPARAM /*wParam*/,
                               LPARAM /*lParam*/,
                               BOOL& /*bHandled*/)
{
    // need to request key messages, else the dialog proc eats them all up
    return DLGC_WANTALLKEYS;
}

LRESULT CMainDlg::OnImageLoadCompleted(UINT /*uMsg*/,
                                       WPARAM /*wParam*/,
                                       LPARAM lParam,
                                       BOOL& /*bHandled*/)
{
    // route to JPEG provider
    if (m_pJPEGProvider != NULL)
    {
        m_pJPEGProvider->OnImageLoadCompleted((int)lParam);
    }
    return 0;
}

LRESULT CMainDlg::OnDisplayedFileChangedOnDisk(UINT /*uMsg*/,
                                               WPARAM /*wParam*/,
                                               LPARAM /*lParam*/,
                                               BOOL& /*bHandled*/)
{
    if (m_pJPEGProvider != NULL &&
        CSettingsProvider::This().ReloadWhenDisplayedImageChanged() &&
        !m_pPanelMgr->IsModalPanelShown() && m_pCurrentImage != NULL &&
        !m_pCurrentImage->IsClipboardImage() && m_pFileList != NULL &&
        m_pFileList->CanOpenCurrentFileForReading())
    {
        ExecuteCommand(IDM_RELOAD);
    }
    return 0;
}

LRESULT CMainDlg::OnActiveDirectoryFilelistChanged(UINT /*uMsg*/,
                                                   WPARAM /*wParam*/,
                                                   LPARAM /*lParam*/,
                                                   BOOL& /*bHandled*/)
{
    if (CSettingsProvider::This().ReloadWhenDisplayedImageChanged() &&
        m_pFileList != NULL && m_pFileList->CurrentFileExists())
    {
        m_pFileList->Reload(NULL, false);
        Invalidate(FALSE);
    }
    return 0;
}

LRESULT CMainDlg::OnDropFiles(UINT /*uMsg*/,
                              WPARAM wParam,
                              LPARAM /*lParam*/,
                              BOOL& /*bHandled*/)
{
    HDROP hDrop = (HDROP)wParam;
    if (hDrop != NULL)
    {
        if (!m_pPanelMgr->IsModalPanelShown())
        {
            const int BUFF_SIZE = 512;
            WCHAR buff[BUFF_SIZE];
            if (::DragQueryFile(hDrop, 0, (LPWSTR)&buff, BUFF_SIZE - 1) > 0)
            {
                DWORD attrs = ::GetFileAttributes(buff);
                if (attrs != INVALID_FILE_ATTRIBUTES &&
                    (attrs & FILE_ATTRIBUTE_DIRECTORY))
                {
                    wcsncat_s(buff, BUFF_SIZE, L"\\", _TRUNCATE);
                }
                OpenFile(buff, false);
            }
        }
        ::DragFinish(hDrop);
    }
    return 0;
}

LRESULT CMainDlg::OnTimer(UINT /*uMsg*/,
                          WPARAM wParam,
                          LPARAM /*lParam*/,
                          BOOL& /*bHandled*/)
{
    if ((wParam == ANIMATION_TIMER_EVENT_ID && m_bIsAnimationPlaying) ||
        (wParam == SLIDESHOW_TIMER_EVENT_ID && m_nCurrentTimeout > 0))
    {
        // Remove all timer messages for slideshow and animation events that
        // accumulated in the queue
        MSG msg;
        while (::PeekMessage(&msg, this->m_hWnd, WM_TIMER, WM_TIMER, PM_REMOVE))
        {
            if (msg.wParam != SLIDESHOW_TIMER_EVENT_ID &&
                msg.wParam != ANIMATION_TIMER_EVENT_ID)
            {
                BOOL bNotUsed;
                OnTimer(WM_TIMER, msg.wParam, msg.lParam, bNotUsed);
            }
            if (msg.wParam == SLIDESHOW_TIMER_EVENT_ID &&
                wParam == ANIMATION_TIMER_EVENT_ID)
            {
                // if there are queued slideshow timer events and we process an
                // animation event, the slideshow event has preceedence
                wParam = SLIDESHOW_TIMER_EVENT_ID;
            }
        }
        // Goto next image if no other messages to process are pending
        if (!::PeekMessage(&msg, this->m_hWnd, 0, 0, PM_NOREMOVE))
        {
            DWORD nRealDisplayTimeMs =
                ::GetTickCount() - m_nLastSlideShowImageTickCount;
            if (m_nCurrentTimeout > 250 && wParam == SLIDESHOW_TIMER_EVENT_ID)
            {
                if (nRealDisplayTimeMs < (DWORD)m_nCurrentTimeout &&
                    (DWORD)m_nCurrentTimeout - nRealDisplayTimeMs > 100)
                {
                    // restart timer
                    ::Sleep((DWORD)m_nCurrentTimeout - nRealDisplayTimeMs);
                    ::KillTimer(this->m_hWnd, SLIDESHOW_TIMER_EVENT_ID);
                    ::SetTimer(this->m_hWnd, SLIDESHOW_TIMER_EVENT_ID,
                               m_nCurrentTimeout, NULL);
                }
            }
            GotoImage((wParam == ANIMATION_TIMER_EVENT_ID) ? POS_NextAnimation
                                                           : POS_NextSlideShow,
                      NO_REMOVE_KEY_MSG);
            if (wParam == SLIDESHOW_TIMER_EVENT_ID &&
                UseSlideShowTransitionEffect())
            {
                AnimateTransition();
            }
            if (wParam != ANIMATION_TIMER_EVENT_ID)
            {
                m_nLastSlideShowImageTickCount = ::GetTickCount();
            }
        }
    }
    else if (wParam == ZOOM_TIMER_EVENT_ID)
    {
        ::KillTimer(this->m_hWnd, ZOOM_TIMER_EVENT_ID);
        if (m_bTemporaryLowQ || m_bInZooming)
        {
            ::SetTimer(this->m_hWnd, ZOOM_TEXT_TIMER_EVENT_ID,
                       ZOOM_TEXT_TIMEOUT, NULL);
            if (m_bInZooming)
            {
                m_bShowZoomFactor = true;
            }
            m_bTemporaryLowQ = false;
            m_bInZooming = false;
            if (m_pCurrentImage != NULL &&
                (m_bHQResampling || m_pCurrentImage->IsVectorImage()))
            {
                this->Invalidate(FALSE);
            }
        }
    }
    else if (wParam == ZOOM_TEXT_TIMER_EVENT_ID)
    {
        m_bShowZoomFactor = false;
        ::KillTimer(this->m_hWnd, ZOOM_TEXT_TIMER_EVENT_ID);
        m_pZoomNavigatorCtl->InvalidateZoomNavigatorRect();
        CRect imageProcArea = m_pImageProcPanelCtl->PanelRect();
        this->InvalidateRect(GetZoomTextRect(imageProcArea), FALSE);
    }
    else
    {
        if (!m_pCropCtl->OnTimer((int)wParam))
        {
            m_pPanelMgr->OnTimer((int)wParam);
        }
    }
    return 0;
}

static void CheckMenuItemIf(HMENU hMenu, UINT nId, bool bChecked)
{
    if (bChecked)
    {
        ::CheckMenuItem(hMenu, nId, MF_CHECKED);
    }
}

static void GrayMenuItemIf(HMENU hMenu,
                           UINT nId,
                           bool bGrayed,
                           UINT uFlags = MF_BYCOMMAND)
{
    if (bGrayed)
    {
        ::EnableMenuItem(hMenu, nId, uFlags | MF_GRAYED);
    }
}

static UINT GetSortingMenuId(Helpers::ESorting eSorting)
{
    switch (eSorting)
    {
        case Helpers::FS_LastModTime:
            return IDM_SORT_MOD_DATE;
        case Helpers::FS_CreationTime:
            return IDM_SORT_CREATION_DATE;
        case Helpers::FS_FileName:
            return IDM_SORT_NAME;
        case Helpers::FS_Random:
            return IDM_SORT_RANDOM;
        default:
            return IDM_SORT_SIZE;
    }
}

static int GetTransitionTimeIndex(int nTransitionTime)
{
    static const int kThresholds[] = {180, 375, 750, 1500};
    for (int i = 0; i < (int)(sizeof(kThresholds) / sizeof(kThresholds[0]));
         i++)
    {
        if (nTransitionTime < kThresholds[i])
        {
            return i;
        }
    }
    return 4;
}

void CMainDlg::PopulateContextMenuCheckStates(HMENU hMenuTrackPopup,
                                              HMENU hMenuMovie,
                                              HMENU hMenuZoom,
                                              HMENU hMenuSettings)
{
    CheckMenuItemIf(hMenuTrackPopup, IDM_SHOW_FILEINFO,
                    m_pEXIFDisplayCtl->IsActive());
    CheckMenuItemIf(hMenuTrackPopup, IDM_SHOW_FILENAME, m_bShowFileName);
    CheckMenuItemIf(hMenuTrackPopup, IDM_SHOW_NAVPANEL,
                    m_pNavPanelCtl->IsActive());
    CheckMenuItemIf(hMenuTrackPopup, IDM_AUTO_CORRECTION, m_bAutoContrast);
    CheckMenuItemIf(hMenuTrackPopup, IDM_LDC, m_bLDC);
    CheckMenuItemIf(hMenuTrackPopup, IDM_KEEP_PARAMETERS, m_bKeepParams);

    HMENU hMenuNavigation =
        ::GetSubMenu(hMenuTrackPopup, SUBMENU_POS_NAVIGATION);
    ::CheckMenuItem(
        hMenuNavigation,
        (UINT)(m_pFileList->GetNavigationMode() * 10 + IDM_LOOP_FOLDER),
        MF_CHECKED);

    HMENU hMenuOrdering =
        ::GetSubMenu(hMenuTrackPopup, SUBMENU_POS_DISPLAY_ORDER);
    ::CheckMenuItem(hMenuOrdering, GetSortingMenuId(m_pFileList->GetSorting()),
                    MF_CHECKED);
    ::CheckMenuItem(hMenuOrdering,
                    m_pFileList->IsSortedAscending() ? IDM_SORT_ASCENDING
                                                     : IDM_SORT_DESCENDING,
                    MF_CHECKED);
    if (m_pFileList->GetSorting() == Helpers::FS_Random)
    {
        ::EnableMenuItem(hMenuOrdering, IDM_SORT_ASCENDING,
                         MF_BYCOMMAND | MF_GRAYED);
        ::EnableMenuItem(hMenuOrdering, IDM_SORT_DESCENDING,
                         MF_BYCOMMAND | MF_GRAYED);
    }

    GrayMenuItemIf(hMenuMovie, IDM_STOP_MOVIE, !m_bMovieMode);

    CheckMenuItemIf(hMenuZoom, IDM_SPAN_SCREENS, m_bSpanVirtualDesktop);
    CheckMenuItemIf(hMenuZoom, IDM_FULL_SCREEN_MODE, m_bFullScreenMode);
    CheckMenuItemIf(hMenuZoom, IDM_HIDE_TITLE_BAR, m_bWindowBorderless);
    CheckMenuItemIf(hMenuZoom, IDM_ALWAYS_ON_TOP, m_bAlwaysOnTop);
    CheckMenuItemIf(hMenuZoom, IDM_FIT_WINDOW_TO_IMAGE,
                    IsAdjustWindowToImage() && IsImageExactlyFittingWindow());

    HMENU hMenuAutoZoomMode =
        ::GetSubMenu(hMenuTrackPopup, SUBMENU_POS_AUTOZOOMMODE);
    ::CheckMenuItem(hMenuAutoZoomMode,
                    (UINT)(GetAutoZoomMode() * 10 + IDM_AUTO_ZOOM_FIT_NO_ZOOM),
                    MF_CHECKED);

    HMENU hMenuUserCommands =
        ::GetSubMenu(hMenuTrackPopup, SUBMENU_POS_USER_COMMANDS);
    if (!HelpersGUI::CreateUserCommandsMenu(hMenuUserCommands))
    {
        ::DeleteMenu(hMenuTrackPopup, SUBMENU_POS_USER_COMMANDS + 1,
                     MF_BYPOSITION);
        ::DeleteMenu(hMenuTrackPopup, SUBMENU_POS_USER_COMMANDS, MF_BYPOSITION);
        ::DeleteMenu(hMenuTrackPopup, SUBMENU_POS_USER_COMMANDS - 1,
                     MF_BYPOSITION);
    }

    if (!m_bFullScreenMode)
    {
        // Transition effect and speed only available in full screen mode
        ::DeleteMenu(hMenuMovie, 9, MF_BYPOSITION);
        ::DeleteMenu(hMenuMovie, 9, MF_BYPOSITION);
    }
    else
    {
        ::CheckMenuItem(hMenuMovie,
                        (UINT)(m_eTransitionEffect + IDM_EFFECT_NONE),
                        MF_CHECKED);
        ::CheckMenuItem(hMenuMovie,
                        (UINT)(GetTransitionTimeIndex(m_nTransitionTime) +
                               IDM_EFFECTTIME_VERY_FAST),
                        MF_CHECKED);
    }

    GrayMenuItemIf(hMenuSettings, IDM_BACKUP_PARAMDB,
                   CParameterDB::This().IsEmpty());
    GrayMenuItemIf(hMenuSettings, IDM_UPDATE_USER_CONFIG,
                   CSettingsProvider::This().StoreToEXEPath());
    GrayMenuItemIf(hMenuZoom, IDM_FIT_WINDOW_TO_IMAGE, m_bFullScreenMode);
    GrayMenuItemIf(hMenuZoom, IDM_SPAN_SCREENS, !m_bFullScreenMode);
    GrayMenuItemIf(hMenuZoom, IDM_HIDE_TITLE_BAR, m_bFullScreenMode);

    ::EnableMenuItem(hMenuMovie, IDM_SLIDESHOW_START, MF_BYCOMMAND | MF_GRAYED);
    ::EnableMenuItem(hMenuMovie, IDM_MOVIE_START_FPS, MF_BYCOMMAND | MF_GRAYED);

    if (!CSettingsProvider::This().AllowEditGlobalSettings())
    {
        ::DeleteMenu(hMenuSettings, 0, MF_BYPOSITION);
    }

    GrayMenuItemIf(hMenuTrackPopup, IDM_PASTE,
                   !::IsClipboardFormatAvailable(CF_DIB));
}

bool CMainDlg::CanSetOriginalAsWallpaper()
{
    if (m_pCurrentImage->IsClipboardImage() ||
        !m_pCurrentImage->IsGDIPlusFormat())
    {
        return false;
    }
    int windowsVersion = Helpers::GetWindowsVersion();
    EImageFormat format = m_pCurrentImage->GetImageFormat();
    if (windowsVersion < 600 && format != IF_WindowsBMP)
    {
        return false;
    }
    if (windowsVersion < 602 && format != IF_WindowsBMP && format != IF_JPEG)
    {
        return false;
    }
    return true;
}

void CMainDlg::PopulateContextMenuImageStates(HMENU hMenuTrackPopup,
                                              HMENU hMenuModDate,
                                              HMENU hMenuWallpaper)
{
    EImageFormat eCurrentFormat = (m_pCurrentImage != NULL)
                                      ? m_pCurrentImage->GetImageFormat()
                                      : IF_Unknown;
    bool bCanDoLosslessTransform =
        (m_pCurrentImage != NULL) && !m_pCurrentImage->IsClipboardImage() &&
        !m_pCurrentImage->IsDestructivelyProcessed() &&
        (eCurrentFormat == IF_JPEG || eCurrentFormat == IF_JXL ||
         eCurrentFormat == IF_HEIF);
    if (eCurrentFormat == IF_JXL || eCurrentFormat == IF_HEIF)
    {
        LPCWSTR sLosslessMenuTitle =
            (eCurrentFormat == IF_JXL)
                ? CNLS::GetString(L"Lossless JXL transformations")
                : CNLS::GetString(L"Lossless HEIF transformations");
        MENUITEMINFOW menuInfo{};
        menuInfo.cbSize = sizeof(menuInfo);
        menuInfo.fMask = MIIM_STRING;
        menuInfo.dwTypeData = (LPWSTR)sLosslessMenuTitle;
        ::SetMenuItemInfoW(hMenuTrackPopup, SUBMENU_POS_TRANSFORM_LOSSLESS,
                           TRUE, &menuInfo);
    }
    GrayMenuItemIf(hMenuTrackPopup, SUBMENU_POS_TRANSFORM_LOSSLESS,
                   !bCanDoLosslessTransform, MF_BYPOSITION);

    if (m_pCurrentImage == NULL)
    {
        static const UINT kGrayCmdIds[] = {
            IDM_SAVE,      IDM_EXPORT_WIZARD, IDM_RELOAD,
            IDM_PRINT,     IDM_COPY,          IDM_COPY_FULL,
            IDM_COPY_PATH, IDM_SAVE_PARAM_DB, IDM_CLEAR_PARAM_DB};
        for (size_t i = 0; i < sizeof(kGrayCmdIds) / sizeof(kGrayCmdIds[0]);
             i++)
        {
            ::EnableMenuItem(hMenuTrackPopup, kGrayCmdIds[i],
                             MF_BYCOMMAND | MF_GRAYED);
        }
        static const UINT kGraySubMenus[] = {
            SUBMENU_POS_ZOOM, SUBMENU_POS_MODDATE, SUBMENU_POS_TRANSFORM,
            SUBMENU_POS_WALLPAPER};
        for (size_t i = 0; i < sizeof(kGraySubMenus) / sizeof(kGraySubMenus[0]);
             i++)
        {
            ::EnableMenuItem(hMenuTrackPopup, kGraySubMenus[i],
                             MF_BYPOSITION | MF_GRAYED);
        }
        return;
    }

    CParameterDBEntry dbEntry;
    bool bIsClipboard = m_pCurrentImage->IsClipboardImage();
    GrayMenuItemIf(hMenuTrackPopup, IDM_CLEAR_PARAM_DB,
                   m_bKeepParams || bIsClipboard ||
                       !CParameterDB::This().FindEntry(
                           m_pCurrentImage->GetPixelHash(), dbEntry));
    GrayMenuItemIf(hMenuTrackPopup, IDM_SAVE_PARAM_DB,
                   m_bKeepParams || bIsClipboard);
    if (bIsClipboard)
    {
        ::EnableMenuItem(
            hMenuTrackPopup, IDM_EXPLORE,
            MF_BYCOMMAND | MF_GRAYED);  // cannot explore clipboard image
        ::EnableMenuItem(hMenuTrackPopup, IDM_COPY_PATH,
                         MF_BYCOMMAND | MF_GRAYED);
        ::EnableMenuItem(hMenuModDate, IDM_TOUCH_IMAGE,
                         MF_BYCOMMAND | MF_GRAYED);
        ::EnableMenuItem(hMenuModDate, IDM_TOUCH_IMAGE_EXIF,
                         MF_BYCOMMAND | MF_GRAYED);
    }
    bool bHasExifAcqTime =
        m_pCurrentImage->GetEXIFReader() != NULL &&
        m_pCurrentImage->GetEXIFReader()->GetAcquisitionTimePresent();
    GrayMenuItemIf(hMenuModDate, IDM_TOUCH_IMAGE_EXIF, !bHasExifAcqTime);
    GrayMenuItemIf(hMenuWallpaper, IDM_SET_WALLPAPER_ORIG,
                   !CanSetOriginalAsWallpaper());
}

void CMainDlg::PopulateContextMenuMovieModeStates(HMENU hMenuTrackPopup)
{
    if (m_bMovieMode)
    {
        static const UINT kMovieGrayIds[] = {
            IDM_SAVE,          IDM_EXPORT_WIZARD, IDM_RELOAD,
            IDM_PRINT,         IDM_BATCH_COPY,    IDM_SAVE_PARAMETERS,
            IDM_SAVE_PARAM_DB, IDM_CLEAR_PARAM_DB};
        for (size_t i = 0; i < sizeof(kMovieGrayIds) / sizeof(kMovieGrayIds[0]);
             i++)
        {
            ::EnableMenuItem(hMenuTrackPopup, kMovieGrayIds[i],
                             MF_BYCOMMAND | MF_GRAYED);
        }
    }
    else
    {
        // Delete the 'Stop movie' menu entry if no movie is playing
        ::DeleteMenu(hMenuTrackPopup, 0, MF_BYPOSITION);
        ::DeleteMenu(hMenuTrackPopup, 0, MF_BYPOSITION);
    }
}

static void InsertGPSContextMenuItem(HMENU hMenu,
                                     CJPEGImage* pImage,
                                     CKeyMap* pKeyMap)
{
    if (!EXIFHelpers::HasGPSCoordinates(pImage))
    {
        return;
    }
    int nInsertPos = -1;
    int nCount = ::GetMenuItemCount(hMenu);
    for (int i = 0; i < nCount; i++)
    {
        if (::GetMenuItemID(hMenu, i) == (UINT)IDM_SHOW_FILEINFO)
        {
            nInsertPos = i + 1;
            break;
        }
    }
    if (nInsertPos < 0)
    {
        return;
    }
    CString sMenuText(CNLS::GetString(L"Open GPS location on map"));
    if (pKeyMap != NULL)
    {
        CString sShortcut = pKeyMap->GetKeyStringForCommand(IDM_OPEN_GPS_MAP);
        if (!sShortcut.IsEmpty())
        {
            sMenuText += L'\t';
            sMenuText += sShortcut;
        }
    }
    ::InsertMenu(hMenu, (UINT)nInsertPos, MF_BYPOSITION | MF_STRING,
                 IDM_OPEN_GPS_MAP, sMenuText);
}

static void AppendCompareMenuItem(HMENU hSubMenu,
                                  UINT nFlags,
                                  UINT_PTR nId,
                                  LPCWSTR sLabel,
                                  CKeyMap* pKeyMap)
{
    CString sText(CNLS::GetString(sLabel));
    if (pKeyMap != NULL)
    {
        CString sShortcut = pKeyMap->GetKeyStringForCommand((int)nId);
        if (!sShortcut.IsEmpty())
        {
            sText += L'\t';
            sText += sShortcut;
        }
    }
    ::AppendMenu(hSubMenu, nFlags, nId, sText);
}

static void InsertCompareContextMenu(HMENU hMenu,
                                     CJPEGImage* pImage,
                                     CFileList* pFileList,
                                     CQualityComparePanelCtl* pCompareCtl,
                                     CKeyMap* pKeyMap)
{
    if (pImage == NULL || pCompareCtl == NULL)
    {
        return;
    }
    int nInsertPos = -1;
    int nCount = ::GetMenuItemCount(hMenu);
    for (int i = 0; i < nCount; i++)
    {
        if (::GetMenuItemID(hMenu, i) == (UINT)IDM_SHOW_FILEINFO)
        {
            nInsertPos = i + 1;
            break;
        }
    }
    if (nInsertPos < 0)
    {
        return;
    }

    HMENU hSub = ::CreatePopupMenu();
    if (hSub == NULL)
    {
        return;
    }
    AppendCompareMenuItem(hSub, MF_STRING, IDM_COMPARE_SET_REFERENCE,
                          L"Set as Reference Image", pKeyMap);
    AppendCompareMenuItem(hSub, MF_STRING, IDM_COMPARE_WITH_FILE,
                          L"Compare with File...", pKeyMap);
    bool bHasMarked = (pFileList != NULL && pFileList->FileMarkedForToggle());
    AppendCompareMenuItem(hSub, MF_STRING | (bHasMarked ? 0 : MF_GRAYED),
                          IDM_COMPARE_WITH_MARKED, L"Compare with Marked Image",
                          pKeyMap);

    if (pCompareCtl->IsComparisonActive())
    {
        ::AppendMenu(hSub, MF_SEPARATOR, 0, NULL);
        ECompareViewMode eMode = pCompareCtl->GetViewMode();
        bool bCanRef = pCompareCtl->CanShowReference();
        bool bCanMap = pCompareCtl->CanShowErrorMap();

        AppendCompareMenuItem(
            hSub, MF_STRING | ((eMode == CVM_Current) ? MF_CHECKED : 0),
            IDM_COMPARE_VIEW_CURRENT, L"View: Current Image", pKeyMap);
        AppendCompareMenuItem(hSub,
                              MF_STRING | (bCanRef ? 0 : MF_GRAYED) |
                                  ((eMode == CVM_Reference) ? MF_CHECKED : 0),
                              IDM_COMPARE_VIEW_REFERENCE,
                              L"View: Reference Image", pKeyMap);
        AppendCompareMenuItem(hSub,
                              MF_STRING | (bCanRef ? 0 : MF_GRAYED) |
                                  ((eMode == CVM_Split) ? MF_CHECKED : 0),
                              IDM_COMPARE_VIEW_SPLIT,
                              L"View: Split Wipe (Ref | Cur)", pKeyMap);
        AppendCompareMenuItem(hSub,
                              MF_STRING | (bCanMap ? 0 : MF_GRAYED) |
                                  ((eMode == CVM_ErrorMap) ? MF_CHECKED : 0),
                              IDM_COMPARE_VIEW_ERRORMAP,
                              L"View: SSIMULACRA2 Error Map", pKeyMap);

        ::AppendMenu(hSub, MF_SEPARATOR, 0, NULL);
        bool bHasScore = (pCompareCtl->GetStatus() == CS_Ready ||
                          pCompareCtl->GetStatus() == CS_SameAsReference);
        AppendCompareMenuItem(hSub, MF_STRING | (bHasScore ? 0 : MF_GRAYED),
                              IDM_COMPARE_COPY_RESULT,
                              L"Copy Score to Clipboard", pKeyMap);
        AppendCompareMenuItem(hSub, MF_STRING, IDM_COMPARE_CLEAR,
                              L"Exit Quality Comparison", pKeyMap);
    }

    ::InsertMenu(hMenu, (UINT)nInsertPos, MF_BYPOSITION | MF_POPUP,
                 (UINT_PTR)hSub,
                 CNLS::GetString(L"Compare Quality (SSIMULACRA2)"));
}

LRESULT CMainDlg::OnContextMenu(UINT /*uMsg*/,
                                WPARAM /*wParam*/,
                                LPARAM lParam,
                                BOOL& /*bHandled*/)
{
    if (m_pPanelMgr->IsModalPanelShown())
    {
        return 1;
    }
    int nX = GET_X_LPARAM(lParam);
    int nY = GET_Y_LPARAM(lParam);

    MouseOn();

    if (m_pCropCtl->IsCropping())
    {
        m_pCropCtl->ShowCropContextMenu();
        return 1;
    }

    HMENU hMenu = ::LoadMenu(_Module.m_hInst, L"PopupMenu");
    if (hMenu == NULL)
    {
        return 1;
    }

    HMENU hMenuTrackPopup = ::GetSubMenu(hMenu, 0);
    HelpersGUI::TranslateMenuStrings(hMenuTrackPopup, m_pKeyMap);

    HMENU hMenuMovie = ::GetSubMenu(hMenuTrackPopup, SUBMENU_POS_MOVIE);
    HMENU hMenuZoom = ::GetSubMenu(hMenuTrackPopup, SUBMENU_POS_ZOOM);
    HMENU hMenuSettings = ::GetSubMenu(hMenuTrackPopup, SUBMENU_POS_SETTINGS);
    HMENU hMenuModDate = ::GetSubMenu(hMenuTrackPopup, SUBMENU_POS_MODDATE);
    HMENU hMenuOpenWithCommands =
        ::GetSubMenu(hMenuTrackPopup, SUBMENU_POS_OPENWITH);
    HMENU hMenuWallpaper = ::GetSubMenu(hMenuTrackPopup, SUBMENU_POS_WALLPAPER);

    PopulateContextMenuCheckStates(hMenuTrackPopup, hMenuMovie, hMenuZoom,
                                   hMenuSettings);
    PopulateContextMenuImageStates(hMenuTrackPopup, hMenuModDate,
                                   hMenuWallpaper);
    if (!HelpersGUI::CreateOpenWithCommandsMenu(hMenuOpenWithCommands) ||
        m_pCurrentImage == NULL)
    {
        ::DeleteMenu(hMenuTrackPopup, SUBMENU_POS_OPENWITH, MF_BYPOSITION);
    }
    PopulateContextMenuMovieModeStates(hMenuTrackPopup);
    InsertCompareContextMenu(hMenuTrackPopup, m_pCurrentImage, m_pFileList,
                             m_pQualityComparePanelCtl, m_pKeyMap);
    InsertGPSContextMenuItem(hMenuTrackPopup, m_pCurrentImage, m_pKeyMap);

    int nMenuCmd = TrackPopupMenu(CPoint(nX, nY), hMenuTrackPopup);
    ExecuteCommand(nMenuCmd);

    ::DestroyMenu(hMenu);
    return 1;
}

// Make the text edit control for renaming image colored black/white
LRESULT CMainDlg::OnCtlColorEdit(UINT /*uMsg*/,
                                 WPARAM wParam,
                                 LPARAM /*lParam*/,
                                 BOOL& /*bHandled*/)
{
    HDC hDC = (HDC)wParam;
    ::SetTextColor(hDC, RGB(255, 255, 255));
    ::SetBkColor(hDC, RGB(0, 0, 0));
    return (LRESULT)::GetStockObject(BLACK_BRUSH);
}

LRESULT CMainDlg::OnSettingChange(UINT /*uMsg*/,
                                  WPARAM wParam,
                                  LPARAM lParam,
                                  BOOL& bHandled)
{
    if (DarkMode::IsThemeSettingChange(wParam, lParam))
    {
        DarkMode::RefreshAppMode();
        DarkMode::ApplyToWindow(m_hWnd);
        if (m_pHelpDlg != NULL && !m_pHelpDlg->IsDestroyed() &&
            m_pHelpDlg->IsWindow())
        {
            DarkMode::ApplyToWindow(m_pHelpDlg->m_hWnd, true);
        }
    }
    bHandled = FALSE;
    return 0;
}

LRESULT CMainDlg::OnEraseBackground(UINT /*uMsg*/,
                                    WPARAM /*wParam*/,
                                    LPARAM /*lParam*/,
                                    BOOL& bHandled)
{
    // prevent erasing background
    bHandled = TRUE;
    return TRUE;
}

LRESULT CMainDlg::OnOK(WORD /*wNotifyCode*/,
                       WORD /*wID*/,
                       HWND /*hWndCtl*/,
                       BOOL& /*bHandled*/)
{
    // NOP
    return 0;
}

LRESULT CMainDlg::OnCancel(WORD /*wNotifyCode*/,
                           WORD /*wID*/,
                           HWND /*hWndCtl*/,
                           BOOL& /*bHandled*/)
{
    CleanupAndTerminate();
    return 0;
}

///////////////////////////////////////////////////////////////////////////////////
// Static helpers for being called from UI controls
///////////////////////////////////////////////////////////////////////////////////

void CMainDlg::OnExecuteCommand(void* pContext,
                                int nParameter,
                                CButtonCtrl& /*sender*/)
{
    ((CMainDlg*)pContext)->ExecuteCommand(nParameter);
}

bool CMainDlg::IsCurrentImageFitToScreen(void* pContext)
{
    CMainDlg* pThis = (CMainDlg*)pContext;
    return fabs(pThis->m_dZoom -
                pThis->GetZoomFactorForFitToScreen(false, true)) <= 0.01;
}

///////////////////////////////////////////////////////////////////////////////////
// Private
///////////////////////////////////////////////////////////////////////////////////

void CMainDlg::InvalidateHelpDlg()
{
    if (m_pHelpDlg != NULL && !m_pHelpDlg->IsDestroyed())
    {
        m_pHelpDlg->Invalidate();
    }
}

bool CMainDlg::CloseHelpDlg()
{
    if (m_pHelpDlg != NULL && !m_pHelpDlg->IsDestroyed())
    {
        m_pHelpDlg->DestroyDialog();
        delete m_pHelpDlg;
        m_pHelpDlg = NULL;
        return true;
    }
    return false;
}

static bool IsCommandInList(int nCommand, const int* pList, size_t nCount)
{
    for (size_t i = 0; i < nCount; i++)
    {
        if (pList[i] == nCommand)
        {
            return true;
        }
    }
    return false;
}

static bool TryGetSortMode(int nCommand, Helpers::ESorting& eSorting)
{
    struct SortCommandEntry
    {
        int cmd;
        Helpers::ESorting mode;
    };
    static const SortCommandEntry kSortMap[] = {
        {IDM_SORT_MOD_DATE, Helpers::FS_LastModTime},
        {IDM_SORT_CREATION_DATE, Helpers::FS_CreationTime},
        {IDM_SORT_NAME, Helpers::FS_FileName},
        {IDM_SORT_RANDOM, Helpers::FS_Random},
        {IDM_SORT_SIZE, Helpers::FS_FileSize}};
    for (size_t i = 0; i < sizeof(kSortMap) / sizeof(kSortMap[0]); i++)
    {
        if (kSortMap[i].cmd == nCommand)
        {
            eSorting = kSortMap[i].mode;
            return true;
        }
    }
    return false;
}

static bool TryGetFixedZoomFactor(int nCommand, double& dZoom)
{
    struct ZoomCommandEntry
    {
        int cmd;
        double zoom;
    };
    static const ZoomCommandEntry kZoomMap[] = {{IDM_ZOOM_400, 4.0},
                                                {IDM_ZOOM_200, 2.0},
                                                {IDM_ZOOM_50, 0.5},
                                                {IDM_ZOOM_25, 0.25}};
    for (size_t i = 0; i < sizeof(kZoomMap) / sizeof(kZoomMap[0]); i++)
    {
        if (kZoomMap[i].cmd == nCommand)
        {
            dZoom = kZoomMap[i].zoom;
            return true;
        }
    }
    return false;
}

static bool TryGetCropAspectRatioPreset(int nCommand, CSize& sizeAR)
{
    struct CropARCommandEntry
    {
        int cmd;
        int cx;
        int cy;
    };
    static const CropARCommandEntry kCropARMap[] = {
        {IDM_CROPMODE_5_4, 5, 4},   {IDM_CROPMODE_4_3, 4, 3},
        {IDM_CROPMODE_7_5, 7, 5},   {IDM_CROPMODE_3_2, 3, 2},
        {IDM_CROPMODE_16_9, 16, 9}, {IDM_CROPMODE_16_10, 16, 10},
        {IDM_CROPMODE_1_1, 1, 1}};
    for (size_t i = 0; i < sizeof(kCropARMap) / sizeof(kCropARMap[0]); i++)
    {
        if (kCropARMap[i].cmd == nCommand)
        {
            sizeAR = CSize(kCropARMap[i].cx, kCropARMap[i].cy);
            return true;
        }
    }
    return false;
}

void CMainDlg::SaveCurrentImage(int nCommand)
{
    if (m_pCurrentImage == NULL)
    {
        return;
    }
    if (nCommand == IDM_SAVE_ALLOW_NO_PROMPT &&
        CSettingsProvider::This().SaveWithoutPrompt() &&
        !m_pCurrentImage->IsClipboardImage())
    {
        SaveImageNoPrompt(CurrentFileName(false), true);
    }
    else
    {
        SaveImage(nCommand != IDM_SAVE_SCREEN);
    }
}

void CMainDlg::DeleteCurrentFile(int nCommand)
{
    MouseOn();
    if (m_pCurrentImage == NULL || m_pFileList == NULL ||
        m_pCurrentImage->IsClipboardImage() ||
        !CSettingsProvider::This().AllowFileDeletion())
    {
        return;
    }
    LPCWSTR lpCurrentFileName = CurrentFileName(false);
    if (lpCurrentFileName == NULL)
    {
        return;
    }
    CString currentFileName(lpCurrentFileName);
    bool noConfirmation =
        nCommand == IDM_MOVE_TO_RECYCLE_BIN ||
        (nCommand == IDM_MOVE_TO_RECYCLE_BIN_CONFIRM_PERMANENT_DELETE &&
         CFileList::DriveHasRecycleBin(currentFileName));
    if (!noConfirmation &&
        IDYES !=
            ::MessageBox(
                m_hWnd,
                CString(CNLS::GetString(L"Do you really want to delete the "
                                        L"current image file on disk?")) +
                    L"\n" + currentFileName,
                CNLS::GetString(L"Confirm"), MB_YESNOCANCEL | MB_ICONWARNING))
    {
        return;
    }
    CFileList* fileListOfDeletedImage = m_pFileList;
    GotoImage(POS_AwayFromCurrent, NO_REQUEST);
    if (m_pFileList->DeleteFile(currentFileName))
    {
        fileListOfDeletedImage->Reload(NULL, false);
        m_pFileList->DeleteHistory(true);
        Invalidate();
        GotoImage(POS_Current);
    }
    else
    {
        Invalidate();
        if (m_pFileList->Current() == NULL)
        {
            GotoImage(POS_First);
        }
        else
        {
            GotoImage(POS_Previous);
        }
    }
}

void CMainDlg::TouchCurrentImage(int nCommand)
{
    if (m_pCurrentImage == NULL)
    {
        return;
    }
    if (nCommand == IDM_TOUCH_IMAGE_EXIF_FOLDER)
    {
        if (m_pFileList->CurrentDirectory() != NULL)
        {
            MouseOn();
            EXIFHelpers::EXIFResult result =
                EXIFHelpers::SetModificationDateToEXIFAllFiles(
                    m_pFileList->CurrentDirectory());
            CString sMsg1, sMsg2;
            sMsg1.Format(
                CNLS::GetString(L"Number of JPEG files in folder: %d"),
                result.NumberOfSucceededFiles + result.NumberOfFailedFiles);
            sMsg2.Format(CNLS::GetString(L"EXIF date successfully set on %d "
                                         L"images, failed on %d images"),
                         result.NumberOfSucceededFiles,
                         result.NumberOfFailedFiles);
            ::MessageBox(m_hWnd, sMsg1 + L'\n' + sMsg2, JPEGVIEW_TITLE,
                         MB_OK | MB_ICONINFORMATION);
            m_pFileList->Reload();
            if (m_pEXIFDisplayCtl->IsActive())
            {
                this->Invalidate(FALSE);
            }
        }
        return;
    }
    LPCWSTR strFileName = CurrentFileName(false);
    bool bOk;
    if (nCommand == IDM_TOUCH_IMAGE_EXIF)
    {
        bOk = EXIFHelpers::SetModificationDateToEXIF(strFileName,
                                                     m_pCurrentImage);
    }
    else
    {
        SYSTEMTIME st;
        ::GetSystemTime(&st);  // gets current time
        bOk = EXIFHelpers::SetModificationDate(strFileName, st);
    }
    if (bOk)
    {
        m_pFileList->ModificationTimeChanged();
        if (m_pEXIFDisplayCtl->IsActive())
        {
            this->Invalidate(FALSE);
        }
    }
}

void CMainDlg::SaveCurrentImageToParamDB()
{
    if (m_pCurrentImage == NULL || m_bMovieMode || m_bKeepParams)
    {
        return;
    }
    CParameterDBEntry newEntry;
    EProcessingFlags procFlags =
        CreateProcessingFlags(m_bHQResampling, m_bAutoContrast, false, m_bLDC,
                              false, m_bLandscapeMode);
    newEntry.InitFromProcessParams(
        *m_pImageProcParams, procFlags,
        m_pCurrentImage->IsAnimation()
            ? CRotationParams(m_nRotation)
            : CRotationParams(m_pCurrentImage->GetRotationParams(),
                              m_nRotation));
    if ((m_bUserZoom || m_bUserPan) && !m_pCurrentImage->IsCropped())
    {
        newEntry.InitGeometricParams(
            m_pCurrentImage->OrigSize(), m_dZoom, m_offsets,
            m_bAutoFitWndToImage
                ? CMultiMonitorSupport::GetMonitorRect(m_hWnd).Size()
                : m_clientRect.Size(),
            m_bAutoFitWndToImage);
    }
    newEntry.SetHash(m_pCurrentImage->GetPixelHash());
    if (CParameterDB::This().AddEntry(newEntry))
    {
        // these parameters need to be updated when image is reused from cache
        m_pCurrentImage->SetInitialParameters(*m_pImageProcParams, procFlags,
                                              m_nRotation, m_dZoom, m_offsets);
        m_pCurrentImage->SetIsInParamDB(true);
        m_pImageProcPanelCtl->ShowHideSaveDBButtons();
    }
}

void CMainDlg::ClearCurrentImageFromParamDB()
{
    if (m_pCurrentImage == NULL || m_bMovieMode || m_bKeepParams)
    {
        return;
    }
    if (!CParameterDB::This().DeleteEntry(m_pCurrentImage->GetPixelHash()))
    {
        return;
    }
    // restore initial parameters and realize the parameters
    EProcessingFlags procFlags = GetDefaultProcessingFlags(m_bLandscapeMode);
    InitDefaultProcessingParams(*m_pImageProcParams);
    m_pCurrentImage->RestoreInitialParameters(
        m_pFileList->Current(), *m_pImageProcParams, procFlags, 0, -1,
        CPoint(0, 0), CSize(0, 0), CSize(0, 0));
    // Sunset and night shot detection may have changed this
    m_pImageProcParams->LightenShadows =
        m_pCurrentImage->GetInitialProcessParams().LightenShadows;
    InitFromProcessingFlags(procFlags, m_bHQResampling, m_bAutoContrast,
                            m_bAutoContrastSection, m_bLDC, m_bLandscapeMode);
    m_nRotation = m_pCurrentImage->GetInitialRotation();
    m_nUserRotation = 0;
    m_dZoom = -1;
    m_pCurrentImage->SetIsInParamDB(false);
    m_pImageProcPanelCtl->ShowHideSaveDBButtons();
    if (fabs(m_pCurrentImage->GetRotationParams().FreeRotation) > 0.009)
    {
        ReloadImage(false);  // free rotation cannot be restored, needs reload
    }
    this->Invalidate(FALSE);
}

void CMainDlg::ExecuteLosslessTransform(int nCommand)
{
    if (m_pCurrentImage == NULL || m_pCurrentImage->IsClipboardImage() ||
        m_pCurrentImage->IsDestructivelyProcessed() ||
        m_pFileList->Current() == NULL)
    {
        return;
    }

    EImageFormat eFormat = m_pCurrentImage->GetImageFormat();
    if (eFormat != IF_JPEG && eFormat != IF_JXL && eFormat != IF_HEIF)
    {
        return;
    }

    LPCWSTR sDialogTitle = CNLS::GetString(L"Lossless JPEG transformations");
    if (eFormat == IF_JXL)
    {
        sDialogTitle = CNLS::GetString(L"Lossless JXL transformations");
    }
    else if (eFormat == IF_HEIF)
    {
        sDialogTitle = CNLS::GetString(L"Lossless HEIF transformations");
    }

    CSettingsProvider& sp = CSettingsProvider::This();
    bool bCrop = false;
    MouseOn();

    if (eFormat == IF_JPEG)
    {
        bool bCanTransformWithoutCrop =
            m_pCurrentImage->CanUseLosslessJPEGTransformations();
        bool bAskIfToCrop =
            !(bCanTransformWithoutCrop || sp.CropWithoutPromptLosslessJPEG());
        if (bAskIfToCrop)
        {
            bCrop =
                IDYES ==
                ::MessageBox(
                    m_hWnd,
                    CString(CNLS::GetString(
                        L"Image width and height must be dividable by the JPEG "
                        L"block size (8 or 16) for lossless "
                        L"transformations!")) +
                        L"\n" +
                        CNLS::GetString(
                            L"The transformation can be applied if the image "
                            L"is cropped to the next matching size but this "
                            L"will remove some border pixels.") +
                        L"\n" +
                        CNLS::GetString(
                            L"Crop the image and apply transformation? "
                            L"Cropping cannot be undone!") +
                        L"\n\n" +
                        CNLS::GetString(
                            L"Note: Set the key "
                            L"'CropWithoutPromptLosslessJPEG=true' in the INI "
                            L"file to always crop without showing this "
                            L"message."),
                    sDialogTitle,
                    MB_YESNO | MB_ICONEXCLAMATION | MB_DEFBUTTON2);
            if (!bCrop)
            {
                return;
            }
        }
        else if (nCommand == IDM_ROTATE_90_LOSSLESS_CONFIRM ||
                 nCommand == IDM_ROTATE_270_LOSSLESS_CONFIRM)
        {
            LPCWSTR sConfirmMsg =
                (nCommand == IDM_ROTATE_90_LOSSLESS_CONFIRM)
                    ? CNLS::GetString(
                          L"Rotate current file on disk lossless by 90 deg "
                          L"(W/H must be multiple of 16)")
                    : CNLS::GetString(
                          L"Rotate current file on disk lossless by 270 deg "
                          L"(W/H must be multiple of 16)");
            if (IDYES != ::MessageBox(m_hWnd, sConfirmMsg,
                                      CNLS::GetString(L"Confirm"),
                                      MB_YESNOCANCEL | MB_ICONWARNING))
            {
                return;
            }
        }
    }
    else if (nCommand == IDM_ROTATE_90_LOSSLESS_CONFIRM ||
             nCommand == IDM_ROTATE_270_LOSSLESS_CONFIRM)
    {
        LPCWSTR sConfirmMsg =
            (nCommand == IDM_ROTATE_90_LOSSLESS_CONFIRM)
                ? CNLS::GetString(
                      L"Rotate current file on disk lossless by 90 deg?")
                : CNLS::GetString(
                      L"Rotate current file on disk lossless by 270 deg?");
        if (IDYES != ::MessageBox(m_hWnd, sConfirmMsg,
                                  CNLS::GetString(L"Confirm"),
                                  MB_YESNOCANCEL | MB_ICONWARNING))
        {
            return;
        }
    }

    CJPEGLosslessTransform::ETransformation eTransform =
        HelpersGUI::CommandIdToLosslessTransformation(nCommand);
    CJPEGLosslessTransform::EResult eResult =
        CJPEGLosslessTransform::TransformationFailed;
    if (eFormat == IF_JPEG)
    {
        eResult = CJPEGLosslessTransform::PerformTransformation(
            m_pFileList->Current(), m_pFileList->Current(), eTransform,
            bCrop || sp.CropWithoutPromptLosslessJPEG());
    }
    else if (eFormat == IF_JXL)
    {
        eResult = CJXLHEIFLosslessTransform::PerformJXLTransformation(
            m_pFileList->Current(), m_pFileList->Current(), eTransform);
    }
    else if (eFormat == IF_HEIF)
    {
        eResult = CJXLHEIFLosslessTransform::PerformHEIFTransformation(
            m_pFileList->Current(), m_pFileList->Current(), eTransform);
    }

    if (eResult != CJPEGLosslessTransform::Success)
    {
        ::MessageBox(m_hWnd,
                     CString(CNLS::GetString(
                         L"Performing the lossless transformation failed!")) +
                         L"\n" + CNLS::GetString(L"Reason:") + L" " +
                         HelpersGUI::LosslessTransformationResultToString(
                             eResult, eFormat),
                     sDialogTitle, MB_OK | MB_ICONWARNING);
    }
    else
    {
        ReloadImage(false);  // reload current image
    }
}

void CMainDlg::ToggleLandscapeMode()
{
    m_bLandscapeMode = !m_bLandscapeMode;
    m_pNavPanelCtl->GetNavPanel()->GetBtnLandscapeMode()->SetActive(
        m_bLandscapeMode);
    if (m_bLandscapeMode)
    {
        _ApplyLandscapeModeParams(true, *m_pImageProcParams);
        if (m_pCurrentImage != NULL)
        {
            m_pImageProcParams->LightenShadows *=
                m_pCurrentImage->GetLightenShadowFactor();
        }
        m_bLDC = true;
        m_bAutoContrast = true;
    }
    else
    {
        EProcessingFlags eProcFlags = GetDefaultProcessingFlags(false);
        InitDefaultProcessingParams(*m_pImageProcParams);
        if (m_pCurrentImage != NULL)
        {
            m_pCurrentImage->GetFileParams(m_pFileList->Current(), eProcFlags,
                                           *m_pImageProcParams);
        }
        m_bLDC = GetProcessingFlag(eProcFlags, PFLAG_LDC);
        m_bAutoContrast = GetProcessingFlag(eProcFlags, PFLAG_AutoContrast);
    }
    this->Invalidate(FALSE);
}

void CMainDlg::ToggleKeepParameters()
{
    m_bKeepParams = !m_bKeepParams;
    m_pNavPanelCtl->GetNavPanel()->GetBtnKeepParams()->SetActive(m_bKeepParams);
    if (m_bKeepParams)
    {
        *m_pImageProcParamsKept = *m_pImageProcParams;
        m_eProcessingFlagsKept =
            CreateProcessingFlags(m_bHQResampling, m_bAutoContrast, false,
                                  m_bLDC, m_bKeepParams, m_bLandscapeMode);
        m_dZoomKept = (m_bUserZoom || IsAdjustWindowToImage()) ? m_dZoom : -1;
        m_offsetKept = m_bUserPan ? m_offsets : CPoint(0, 0);
    }
    m_pImageProcPanelCtl->ShowHideSaveDBButtons();
}

void CMainDlg::ToggleSpanScreens()
{
    if (!m_bFullScreenMode || !CMultiMonitorSupport::IsMultiMonitorSystem())
    {
        return;
    }
    m_dZoom = -1.0;
    this->Invalidate(FALSE);
    if (m_bSpanVirtualDesktop)
    {
        this->SetWindowPlacement(&m_storedWindowPlacement);
    }
    else
    {
        this->GetWindowPlacement(&m_storedWindowPlacement);
        CRect rectAllScreens = CMultiMonitorSupport::GetVirtualDesktop();
        this->SetWindowPos(HWND_TOP, &rectAllScreens, SWP_NOZORDER);
    }
    m_bSpanVirtualDesktop = !m_bSpanVirtualDesktop;
    this->GetClientRect(&m_clientRect);
}

void CMainDlg::SaveWindowRectBeforeFullScreen()
{
    if (!m_bMaximizedBeforeFullScreen)
    {
        // Save the old window rect to be able to restore it
        CRect rect;
        GetWindowRect(&rect);
        CMultiMonitorSupport::SetDefaultWindowRect(rect);
        return;
    }
    WINDOWPLACEMENT wp{};
    wp.length = sizeof(WINDOWPLACEMENT);
    if (::GetWindowPlacement(m_hWnd, &wp))
    {
        CRect normalRect(wp.rcNormalPosition);
        HMONITOR hMon =
            ::MonitorFromRect(&normalRect, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(MONITORINFO);
        if (hMon != NULL && ::GetMonitorInfo(hMon, &mi))
        {
            normalRect.OffsetRect(mi.rcWork.left - mi.rcMonitor.left,
                                  mi.rcWork.top - mi.rcMonitor.top);
        }
        CMultiMonitorSupport::SetDefaultWindowRect(normalRect);
    }
}

void CMainDlg::ToggleFullScreenMode()
{
    CSettingsProvider& sp = CSettingsProvider::This();
    m_bFullScreenMode = !m_bFullScreenMode;
    m_dZoomAtResizeStart = 1.0;
    if (!m_bFullScreenMode)
    {
        // restore hidden title bar if enabled
        SetCurrentWindowStyle();

        HICON hIconSmall = (HICON)::LoadImage(
            _Module.GetResourceInstance(), MAKEINTRESOURCE(IDR_MAINFRAME),
            IMAGE_ICON, ::GetSystemMetrics(SM_CXSMICON),
            ::GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR | LR_SHARED);
        SetIcon(hIconSmall, FALSE);
        CRect defaultWindowRect = CMultiMonitorSupport::GetDefaultWindowRect();
        double dZoom = -1;
        CRect windowRect =
            sp.ExplicitWindowRect()
                ? defaultWindowRect
                : Helpers::GetWindowRectMatchingImageSize(
                      m_hWnd, CSize(MIN_WND_WIDTH, MIN_WND_HEIGHT),
                      defaultWindowRect.Size(), dZoom, m_pCurrentImage, false,
                      true, m_bWindowBorderless);
        this->SetWindowPos(HWND_TOP, windowRect.left, windowRect.top,
                           windowRect.Width(), windowRect.Height(),
                           SWP_NOZORDER | SWP_NOCOPYBITS | SWP_FRAMECHANGED);
        if (m_bMaximizedBeforeFullScreen)
        {
            this->ShowWindow(SW_MAXIMIZE);
        }
        this->MouseOn();
        m_bSpanVirtualDesktop = false;
    }
    else
    {
        m_bMaximizedBeforeFullScreen = (IsZoomed() != FALSE);
        if (sp.ExplicitWindowRect())
        {
            SaveWindowRectBeforeFullScreen();
        }
        HMONITOR hMonitor =
            ::MonitorFromWindow(m_hWnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO monitorInfo;
        monitorInfo.cbSize = sizeof(MONITORINFO);
        if (::GetMonitorInfo(hMonitor, &monitorInfo))
        {
            CRect monitorRect(&(monitorInfo.rcMonitor));
            this->SetWindowLongW(GWL_STYLE, WS_VISIBLE);
            this->SetWindowPos(HWND_TOP, monitorRect.left, monitorRect.top,
                               monitorRect.Width(), monitorRect.Height(),
                               SWP_NOZORDER | SWP_NOCOPYBITS);
        }
        this->MouseOn();
    }
    m_dZoom = -1;
    StartLowQTimer(ZOOM_TIMEOUT);
    this->SetWindowPos(NULL, 0, 0, 0, 0,
                       SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOCOPYBITS |
                           SWP_FRAMECHANGED);
}

void CMainDlg::ToggleWindowBorderless()
{
    if (m_bFullScreenMode)
    {
        // only available when full screen mode is not active
        return;
    }
    m_bWindowBorderless = !m_bWindowBorderless;
    SetCurrentWindowStyle();

    // get the size of the border to shift the window pos downwards
    int windowCaptionHeight = Helpers::GetWindowCaptionSize();
    double dZoom = -1;
    CRect windowRect = Helpers::GetWindowRectMatchingImageSize(
        m_hWnd, CSize(MIN_WND_WIDTH, MIN_WND_HEIGHT), HUGE_SIZE, dZoom,
        m_pCurrentImage, false, true, m_bWindowBorderless);

    // don't try to adjust for an image that isn't loaded!
    if (m_pCurrentImage == NULL)
    {
        return;
    }
    // Shift top so transitioning between bordered and borderless stays visually
    // seamless
    int newTop;
    if (windowCaptionHeight % 2 == 0)
    {
        newTop = m_bWindowBorderless
                     ? windowRect.top + (windowCaptionHeight / 2)
                     : windowRect.top - (windowCaptionHeight / 2);
    }
    else
    {
        newTop = m_bWindowBorderless
                     ? windowRect.top + (windowCaptionHeight / 2)
                     : windowRect.top - (windowCaptionHeight / 2) + 1;
    }

    this->SetWindowPos(HWND_TOP, windowRect.left, newTop, windowRect.Width(),
                       windowRect.Height(),
                       SWP_NOZORDER | SWP_NOCOPYBITS | SWP_FRAMECHANGED);

    // don't auto adjust unless auto is selected in options
    if (IsAdjustWindowToImage() &&
        !(m_bAutoFitWndToImage && !IsImageExactlyFittingWindow()))
    {
        AdjustWindowToImage(false);
        this->Invalidate(FALSE);
    }

    StartLowQTimer(ZOOM_TIMEOUT);
}

void CMainDlg::HandleDefaultEscape()
{
    if (m_bMovieMode)
    {
        if (m_bAutoExit)
        {
            CleanupAndTerminate();
        }
        else
        {
            StopMovieMode();  // stop any running movie/slideshow
        }
    }
    else if (m_bIsAnimationPlaying)
    {
        if (m_bAutoExit)
        {
            CleanupAndTerminate();
        }
        else
        {
            StopAnimation();  // stop any running animation
        }
    }
    else if (m_pQualityComparePanelCtl != NULL &&
             m_pQualityComparePanelCtl->IsComparisonActive())
    {
        m_pQualityComparePanelCtl->ClearComparison();
    }
    else
    {
        CleanupAndTerminate();
    }
}

void CMainDlg::SetAutoZoomMode(int nCommand)
{
    Helpers::EAutoZoomMode eAutoZoomMode =
        (Helpers::EAutoZoomMode)((nCommand - IDM_AUTO_ZOOM_FIT_NO_ZOOM) / 10);
    if (m_eAutoZoomModeFullscreen == m_eAutoZoomModeWindowed)
    {
        m_eAutoZoomModeFullscreen = m_eAutoZoomModeWindowed = eAutoZoomMode;
    }
    else if (m_bFullScreenMode)
    {
        m_eAutoZoomModeFullscreen = eAutoZoomMode;
    }
    else
    {
        m_eAutoZoomModeWindowed = eAutoZoomMode;
    }
    m_dZoom = -1.0;
    m_offsets = CPoint(0, 0);
    this->Invalidate(FALSE);
    AdjustWindowToImage(false);
}

void CMainDlg::PanByCommand(int nCommand)
{
    int dx = (nCommand == IDM_PAN_LEFT)    ? PAN_STEP
             : (nCommand == IDM_PAN_RIGHT) ? -PAN_STEP
                                           : 0;
    int dy = (nCommand == IDM_PAN_UP)     ? PAN_STEP
             : (nCommand == IDM_PAN_DOWN) ? -PAN_STEP
                                          : 0;
    PerformPan(dx, dy, false);
}

bool CMainDlg::ExecuteNavigationCommand(int nCommand)
{
    Helpers::ESorting eSorting = Helpers::FS_FileName;
    if (TryGetSortMode(nCommand, eSorting))
    {
        m_pFileList->SetSorting(eSorting, m_pFileList->IsSortedAscending());
        if (m_pEXIFDisplayCtl->IsActive() || m_bShowFileName)
        {
            this->Invalidate(FALSE);
        }
        return true;
    }
    switch (nCommand)
    {
        case IDM_NEXT:
            GotoImage(POS_Next);
            return true;
        case IDM_PREV:
            GotoImage(POS_Previous);
            return true;
        case IDM_FIRST:
            GotoImage(POS_First);
            return true;
        case IDM_LAST:
            GotoImage(POS_Last);
            return true;
        case IDM_TOGGLE:
            if (m_pFileList->FileMarkedForToggle())
            {
                GotoImage(POS_Toggle);
            }
            return true;
        case IDM_MARK_FOR_TOGGLE:
            if (m_pFileList->Current() != NULL && m_pCurrentImage != NULL &&
                !m_pCurrentImage->IsClipboardImage())
            {
                m_pFileList->MarkCurrentFile();
            }
            return true;
        case IDM_LOOP_FOLDER:
            m_pFileList->SetNavigationMode(Helpers::NM_LoopDirectory);
            return true;
        case IDM_LOOP_RECURSIVELY:
            m_pFileList->SetNavigationMode(Helpers::NM_LoopSubDirectories);
            return true;
        case IDM_LOOP_SIBLINGS:
            m_pFileList->SetNavigationMode(Helpers::NM_LoopSameDirectoryLevel);
            return true;
        case IDM_SORT_ASCENDING:
        case IDM_SORT_DESCENDING:
            m_pFileList->SetSorting(m_pFileList->GetSorting(),
                                    nCommand == IDM_SORT_ASCENDING);
            if (m_pEXIFDisplayCtl->IsActive() || m_bShowFileName)
            {
                this->Invalidate(FALSE);
            }
            return true;
        default:
            return false;
    }
}

bool CMainDlg::ExecuteFileOperationCommand(int nCommand)
{
    switch (nCommand)
    {
        case IDM_OPEN:
            OpenFileWithDialog(false, false);
            return true;
        case IDM_EXPLORE:
            if (m_pCurrentImage == NULL || !m_pCurrentImage->IsClipboardImage())
            {
                ExploreFile();
            }
            return true;
        case IDM_SAVE:
        case IDM_SAVE_SCREEN:
        case IDM_SAVE_ALLOW_NO_PROMPT:
            SaveCurrentImage(nCommand);
            return true;
        case IDM_EXPORT_WIZARD:
            if (!m_bMovieMode && m_pCurrentImage != NULL &&
                m_pExportWizardPanelCtl != NULL)
            {
                StopAnimation();
                m_pExportWizardPanelCtl->SetVisible(true);
            }
            return true;
        case IDM_RELOAD:
            ReloadImage(false);
            return true;
        case IDM_PRINT:
            if (m_pCurrentImage != NULL)
            {
                StopAnimation();  // stop any running animation
                if (m_pPrintImage->Print(
                        this->m_hWnd, m_pCurrentImage, *m_pImageProcParams,
                        CreateDefaultProcessingFlags(), m_pFileList->Current()))
                {
                    this->Invalidate(FALSE);
                }
            }
            return true;
        case IDM_BATCH_COPY:
            if (m_pCurrentImage != NULL)
            {
                BatchCopy();
            }
            return true;
        case IDM_RENAME:
            m_pImageProcPanelCtl->EnterRenameCurrentFile();
            return true;
        case IDM_MOVE_TO_RECYCLE_BIN:
        case IDM_MOVE_TO_RECYCLE_BIN_CONFIRM:
        case IDM_MOVE_TO_RECYCLE_BIN_CONFIRM_PERMANENT_DELETE:
            DeleteCurrentFile(nCommand);
            return true;
        case IDM_TOUCH_IMAGE:
        case IDM_TOUCH_IMAGE_EXIF:
        case IDM_TOUCH_IMAGE_EXIF_FOLDER:
            TouchCurrentImage(nCommand);
            return true;
        default:
            return false;
    }
}

bool CMainDlg::ExecuteClipboardAndWallpaperCommand(int nCommand)
{
    switch (nCommand)
    {
        case IDM_COPY:
            if (m_pCurrentImage != NULL)
            {
                CClipboard::CopyImageToClipboard(this->m_hWnd, m_pCurrentImage,
                                                 m_pFileList->Current());
            }
            return true;
        case IDM_COPY_FULL:
            if (m_pCurrentImage != NULL)
            {
                CClipboard::CopyFullImageToClipboard(
                    this->m_hWnd, m_pCurrentImage, *m_pImageProcParams,
                    CreateDefaultProcessingFlags(), m_pFileList->Current());
                this->Invalidate(FALSE);
            }
            return true;
        case IDM_COPY_PATH:
            if (m_pCurrentImage != NULL && !m_pCurrentImage->IsClipboardImage())
            {
                CClipboard::CopyPathToClipboard(this->m_hWnd, m_pCurrentImage,
                                                m_pFileList->Current());
            }
            return true;
        case IDM_PASTE:
            if (::IsClipboardFormatAvailable(CF_DIB))
            {
                GotoImage(POS_Clipboard);
            }
            return true;
        case IDM_SET_WALLPAPER_ORIG:
            if (m_pFileList->Current() != NULL && m_pCurrentImage != NULL)
            {
                SetDesktopWallpaper::SetFileAsWallpaper(*m_pCurrentImage,
                                                        m_pFileList->Current());
            }
            return true;
        case IDM_SET_WALLPAPER_DISPLAY:
            if (m_pCurrentImage != NULL)
            {
                SetDesktopWallpaper::SetProcessedImageAsWallpaper(
                    *m_pCurrentImage);
            }
            return true;
        default:
            return false;
    }
}

bool CMainDlg::ExecuteZoomAndViewCommand(int nCommand)
{
    double dFixedZoom = 1.0;
    if (TryGetFixedZoomFactor(nCommand, dFixedZoom))
    {
        PerformZoom(dFixedZoom, false, m_bMouseOn, true);
        return true;
    }
    switch (nCommand)
    {
        case IDM_FIT_TO_SCREEN:
        case IDM_FIT_TO_SCREEN_NO_ENLARGE:
            ResetZoomToFitScreen(false, nCommand == IDM_FIT_TO_SCREEN, true);
            return true;
        case IDM_FILL_WITH_CROP:
            ResetZoomToFitScreen(true, true, true);
            return true;
        case IDM_TOGGLE_FIT_TO_SCREEN_100_PERCENTS:
        case IDM_TOGGLE_FILL_WITH_CROP_100_PERCENTS:
            if (fabs(m_dZoom - 1) < 0.01)
            {
                ResetZoomToFitScreen(
                    nCommand == IDM_TOGGLE_FILL_WITH_CROP_100_PERCENTS, true,
                    true);
            }
            else
            {
                ResetZoomTo100Percents(m_bMouseOn);
            }
            return true;
        case IDM_ZOOM_100:
            ResetZoomTo100Percents(m_bMouseOn);
            return true;
        case IDM_ZOOM_INC:
        case IDM_ZOOM_DEC:
            PerformZoom((nCommand == IDM_ZOOM_INC) ? 1 : -1, true, m_bMouseOn,
                        true);
            return true;
        case IDM_ZOOM_MODE:
            m_bZoomModeOnLeftMouse = !m_bZoomModeOnLeftMouse;
            m_pNavPanelCtl->GetNavPanel()->GetBtnZoomMode()->SetActive(
                m_bZoomModeOnLeftMouse);
            return true;
        case IDM_AUTO_ZOOM_FIT_NO_ZOOM:
        case IDM_AUTO_ZOOM_FILL_NO_ZOOM:
        case IDM_AUTO_ZOOM_FIT:
        case IDM_AUTO_ZOOM_FILL:
            SetAutoZoomMode(nCommand);
            return true;
        case IDM_PAN_UP:
        case IDM_PAN_DOWN:
        case IDM_PAN_RIGHT:
        case IDM_PAN_LEFT:
            PanByCommand(nCommand);
            return true;
        default:
            return false;
    }
}

bool CMainDlg::ExecuteWindowModeCommand(int nCommand)
{
    switch (nCommand)
    {
        case IDM_MINIMIZE:
            this->ShowWindow(SW_MINIMIZE);
            return true;
        case IDM_SPAN_SCREENS:
            ToggleSpanScreens();
            return true;
        case IDM_FULL_SCREEN_MODE:
            ToggleFullScreenMode();
            return true;
        case IDM_HIDE_TITLE_BAR:
            ToggleWindowBorderless();
            return true;
        case IDM_ALWAYS_ON_TOP:
            ToggleAlwaysOnTop();
            return true;
        case IDM_TOGGLE_DARK_MODE:
            DarkMode::Toggle();
            DarkMode::ApplyToWindow(m_hWnd);
            if (m_pHelpDlg != NULL && !m_pHelpDlg->IsDestroyed() &&
                m_pHelpDlg->IsWindow())
            {
                DarkMode::ApplyToWindow(m_pHelpDlg->m_hWnd, true);
            }
            return true;
        case IDM_FIT_WINDOW_TO_IMAGE:
            // Note: If auto fit is on but the window size does not match the
            // image size (due to manual window resizing), restore window to
            // image
            if (!(m_bAutoFitWndToImage && !IsImageExactlyFittingWindow()))
            {
                m_bAutoFitWndToImage = !m_bAutoFitWndToImage;
            }
            AdjustWindowToImage(false);
            return true;
        case IDM_TOGGLE_MONITOR:
            ToggleMonitor();
            return true;
        case IDM_EXIT:
            CleanupAndTerminate();
            return true;
        case IDM_DEFAULT_ESC:
            HandleDefaultEscape();
            return true;
        default:
            return false;
    }
}

bool CMainDlg::ExecuteTransformCommand(int nCommand)
{
    static const int kLosslessCommands[] = {
        IDM_ROTATE_90_LOSSLESS,  IDM_ROTATE_90_LOSSLESS_CONFIRM,
        IDM_ROTATE_270_LOSSLESS, IDM_ROTATE_270_LOSSLESS_CONFIRM,
        IDM_ROTATE_180_LOSSLESS, IDM_MIRROR_H_LOSSLESS,
        IDM_MIRROR_V_LOSSLESS};
    if (IsCommandInList(
            nCommand, kLosslessCommands,
            sizeof(kLosslessCommands) / sizeof(kLosslessCommands[0])))
    {
        ExecuteLosslessTransform(nCommand);
        return true;
    }
    switch (nCommand)
    {
        case IDM_ROTATE_90:
        case IDM_ROTATE_270:
            if (m_pCurrentImage != NULL)
            {
                uint32 nRotationDelta = (nCommand == IDM_ROTATE_90) ? 90 : 270;
                m_nRotation = (m_nRotation + nRotationDelta) % 360;
                m_nUserRotation = (m_nUserRotation + nRotationDelta) % 360;
                m_pCurrentImage->Rotate(nRotationDelta);
                if (!IsAdjustWindowToImage())
                {
                    m_dZoom = -1;
                }
                m_bUserZoom = false;
                m_bUserPan = false;
                AdjustWindowToImage(false);
                if (m_pQualityComparePanelCtl != NULL)
                {
                    m_pQualityComparePanelCtl->OnCurrentImageModified();
                }
                this->Invalidate(FALSE);
            }
            return true;
        case IDM_ROTATE:
            m_pCropCtl->AbortCropping();
            GetRotationPanelCtl()->SetVisible(true);
            return true;
        case IDM_CHANGESIZE:
            if (m_pCurrentImage != NULL)
            {
                MouseOn();
                CResizeDlg dlgResize(m_pCurrentImage->OrigSize());
                if (dlgResize.DoModal(m_hWnd) == IDOK)
                {
                    HCURSOR hOldCursor =
                        ::SetCursor(::LoadCursor(NULL, IDC_WAIT));
                    m_pCurrentImage->ResizeOriginalPixels(
                        dlgResize.GetFilter(), dlgResize.GetNewSize());
                    ::SetCursor(hOldCursor);
                    m_pImageProcPanelCtl->ShowHideSaveDBButtons();
                    if (m_pQualityComparePanelCtl != NULL)
                    {
                        m_pQualityComparePanelCtl->OnCurrentImageModified();
                    }
                    this->Invalidate(FALSE);
                }
            }
            return true;
        case IDM_PERSPECTIVE:
            m_pCropCtl->AbortCropping();
            GetTiltCorrectionPanelCtl()->SetVisible(true);
            return true;
        case IDM_MIRROR_H:
        case IDM_MIRROR_V:
            if (m_pCurrentImage != NULL)
            {
                m_pCurrentImage->Mirror(nCommand == IDM_MIRROR_H);
                m_pImageProcPanelCtl->ShowHideSaveDBButtons();
                if (m_pQualityComparePanelCtl != NULL)
                {
                    m_pQualityComparePanelCtl->OnCurrentImageModified();
                }
                this->Invalidate(FALSE);
            }
            return true;
        default:
            return false;
    }
}

bool CMainDlg::ExecuteImageParamAdjustCommand(int nCommand)
{
    switch (nCommand)
    {
        case IDM_CONTRAST_CORRECTION_INC:
            AdjustContrastCorrection(0.05);
            return true;
        case IDM_CONTRAST_CORRECTION_DEC:
            AdjustContrastCorrection(-0.05);
            return true;
        case IDM_COLOR_CORRECTION_INC:
            AdjustColorCorrection(0.05);
            return true;
        case IDM_COLOR_CORRECTION_DEC:
            AdjustColorCorrection(-0.05);
            return true;
        case IDM_CONTRAST_INC:
            AdjustContrast(CONTRAST_INC);
            return true;
        case IDM_CONTRAST_DEC:
            AdjustContrast(-CONTRAST_INC);
            return true;
        case IDM_GAMMA_INC:
            AdjustGamma(1.0 / GAMMA_FACTOR);
            return true;
        case IDM_GAMMA_DEC:
            AdjustGamma(GAMMA_FACTOR);
            return true;
        case IDM_LDC_SHADOWS_INC:
            AdjustLDC(BRIGHTEN_SHADOWS, LDC_INC);
            return true;
        case IDM_LDC_SHADOWS_DEC:
            AdjustLDC(BRIGHTEN_SHADOWS, -LDC_INC);
            return true;
        case IDM_LDC_HIGHLIGHTS_INC:
            AdjustLDC(DARKEN_HIGHLIGHTS, LDC_INC);
            return true;
        case IDM_LDC_HIGHLIGHTS_DEC:
            AdjustLDC(DARKEN_HIGHLIGHTS, -LDC_INC);
            return true;
        case IDM_SHARPEN_INC:
            AdjustSharpen(SHARPEN_INC);
            return true;
        case IDM_SHARPEN_DEC:
            AdjustSharpen(-SHARPEN_INC);
            return true;
        default:
            return false;
    }
}

bool CMainDlg::ExecuteImageProcessingCommand(int nCommand)
{
    switch (nCommand)
    {
        case IDM_AUTO_CORRECTION:
            m_bAutoContrastSection = false;
            m_bAutoContrast = !m_bAutoContrast;
            this->Invalidate(FALSE);
            return true;
        case IDM_AUTO_CORRECTION_SECTION:
            m_bAutoContrast = true;
            m_bAutoContrastSection = !m_bAutoContrastSection;
            this->Invalidate(FALSE);
            return true;
        case IDM_LDC:
            m_bLDC = !m_bLDC;
            this->Invalidate(FALSE);
            return true;
        case IDM_LANDSCAPE_MODE:
            ToggleLandscapeMode();
            return true;
        case IDM_KEEP_PARAMETERS:
            ToggleKeepParameters();
            return true;
        case IDM_TOGGLE_RESAMPLING_QUALITY:
            m_bHQResampling = !m_bHQResampling;
            this->Invalidate(FALSE);
            return true;
        case IDM_EXCHANGE_PROC_PARAMS:
            ExchangeProcessingParams();
            return true;
        default:
            return ExecuteImageParamAdjustCommand(nCommand);
    }
}

bool CMainDlg::ExecuteCropCommand(int nCommand)
{
    CSize sizePresetAR;
    if (TryGetCropAspectRatioPreset(nCommand, sizePresetAR))
    {
        m_pCropCtl->SetCropRectAR(sizePresetAR);
        return true;
    }
    switch (nCommand)
    {
        case IDM_ZOOM_SEL:
            ZoomToSelection();
            return true;
        case IDM_CROP_SEL:
            if (m_pCurrentImage != NULL)
            {
                m_pCurrentImage->Crop(m_pCropCtl->GetImageCropRect(false));
                m_pImageProcPanelCtl->ShowHideSaveDBButtons();
                this->Invalidate(FALSE);
                AdjustWindowToImage(false);
            }
            return true;
        case IDM_LOSSLESS_CROP_SEL:
            m_pCropCtl->CropLossless();
            return true;
        case IDM_COPY_SEL:
            if (m_pCurrentImage != NULL)
            {
                CClipboard::CopyFullImageToClipboard(
                    this->m_hWnd, m_pCurrentImage, *m_pImageProcParams,
                    CreateDefaultProcessingFlags(),
                    m_pCropCtl->GetImageCropRect(false), NULL);
                this->Invalidate(FALSE);
            }
            return true;
        case IDM_CROPMODE_FREE:
            m_pCropCtl->SetCropMode(CCropCtl::CM_Free);
            return true;
        case IDM_CROPMODE_FIXED_SIZE:
        {
            CCropSizeDlg dlgSetCropSize;
            dlgSetCropSize.DoModal();
        }
            m_pCropCtl->SetCropMode(CCropCtl::CM_FixedSize);
            return true;
        case IDM_CROPMODE_USER:
            m_pCropCtl->SetCropRectAR(
                CSettingsProvider::This().UserCropAspectRatio());
            return true;
        case IDM_CROPMODE_IMAGE:
            m_pCropCtl->SetCropMode(CCropCtl::CM_FixedAspectRatioImage);
            return true;
        default:
            return false;
    }
}

bool CMainDlg::ExecuteSlideshowCommand(int nCommand)
{
    if (nCommand == IDM_STOP_MOVIE)
    {
        StopMovieMode();
        return true;
    }
    if (nCommand == IDM_SLIDESHOW_RESUME)
    {
        StartMovieMode(m_dMovieFPS);
        return true;
    }
    if (nCommand >= IDM_EFFECT_NONE && nCommand <= IDM_EFFECT_SCROLL_BT)
    {
        m_eTransitionEffect =
            (Helpers::ETransitionEffect)(nCommand - IDM_EFFECT_NONE);
        return true;
    }
    if (nCommand >= IDM_EFFECTTIME_VERY_FAST &&
        nCommand <= IDM_EFFECTTIME_VERY_SLOW)
    {
        m_nTransitionTime = 125 * (1 << (nCommand - IDM_EFFECTTIME_VERY_FAST));
        return true;
    }
    static const int kSlideshowCommands[] = {
        IDM_SLIDESHOW_1, IDM_SLIDESHOW_2, IDM_SLIDESHOW_3,  IDM_SLIDESHOW_4,
        IDM_SLIDESHOW_5, IDM_SLIDESHOW_7, IDM_SLIDESHOW_10, IDM_SLIDESHOW_20};
    if (IsCommandInList(
            nCommand, kSlideshowCommands,
            sizeof(kSlideshowCommands) / sizeof(kSlideshowCommands[0])))
    {
        StartMovieMode(1.0 / (nCommand - IDM_SLIDESHOW_START));
        return true;
    }
    static const int kMovieFpsCommands[] = {
        IDM_MOVIE_5_FPS,  IDM_MOVIE_10_FPS, IDM_MOVIE_25_FPS,
        IDM_MOVIE_30_FPS, IDM_MOVIE_50_FPS, IDM_MOVIE_100_FPS};
    if (IsCommandInList(
            nCommand, kMovieFpsCommands,
            sizeof(kMovieFpsCommands) / sizeof(kMovieFpsCommands[0])))
    {
        StartMovieMode(nCommand - IDM_MOVIE_START_FPS);
        return true;
    }
    return false;
}

bool CMainDlg::ExecuteSettingsAndDBCommand(int nCommand)
{
    switch (nCommand)
    {
        case IDM_SAVE_PARAM_DB:
            SaveCurrentImageToParamDB();
            return true;
        case IDM_CLEAR_PARAM_DB:
            ClearCurrentImageFromParamDB();
            return true;
        case IDM_SAVE_PARAMETERS:
            SaveParameters();
            return true;
        case IDM_EDIT_GLOBAL_CONFIG:
        case IDM_EDIT_USER_CONFIG:
            EditINIFile(nCommand == IDM_EDIT_GLOBAL_CONFIG);
            return true;
        case IDM_UPDATE_USER_CONFIG:
            if (::MessageBox(
                    m_hWnd,
                    CString(CNLS::GetString(
                        L"Update user settings with new settings from settings "
                        L"template file?")) +
                        L'\n' +
                        CNLS::GetString(
                            L"All existing user settings will be preserved."),
                    JPEGVIEW_TITLE, MB_YESNOCANCEL | MB_ICONQUESTION) == IDYES)
            {
                CSettingsProvider::This().UpdateUserSettings();
            }
            return true;
        case IDM_MANAGE_OPEN_WITH_MENU:
        {
            CManageOpenWithDlg dlgManageOpenWithMenu;
            dlgManageOpenWithMenu.DoModal();
        }
            return true;
        case IDM_SET_AS_DEFAULT_VIEWER:
            SetAsDefaultViewer();
            return true;
        case IDM_BACKUP_PARAMDB:
            CParameterDB::This().BackupParamDB(m_hWnd);
            return true;
        case IDM_RESTORE_PARAMDB:
            CParameterDB::This().RestoreParamDB(m_hWnd);
            return true;
        default:
            return false;
    }
}

bool CMainDlg::ExecutePanelAndToolCommand(int nCommand)
{
    switch (nCommand)
    {
        case IDM_HELP:
            if (m_pHelpDlg == NULL || m_pHelpDlg->IsDestroyed())
            {
                delete m_pHelpDlg;
                m_pHelpDlg = new CHelpDlg(this);
                m_pHelpDlg->Create(m_hWnd);
                m_pHelpDlg->ShowWindow(SW_SHOWNORMAL);
            }
            else
            {
                CloseHelpDlg();
            }
            MouseOn();
            return true;
        case IDM_SHOW_FILEINFO:
            m_pEXIFDisplayCtl->SetActive(!m_pEXIFDisplayCtl->IsActive());
            m_pNavPanelCtl->GetNavPanel()->GetBtnShowInfo()->SetActive(
                m_pEXIFDisplayCtl->IsActive());
            return true;
        case IDM_OPEN_GPS_MAP:
            if (EXIFHelpers::HasGPSCoordinates(m_pCurrentImage))
            {
                EXIFHelpers::OpenGPSMapForImage(m_hWnd, m_pCurrentImage);
            }
            return true;
        case IDM_SHOW_FILENAME:
            m_bShowFileName = !m_bShowFileName;
            this->Invalidate(FALSE);
            return true;
        case IDM_SHOW_NAVPANEL:
            m_pNavPanelCtl->SetActive(!m_pNavPanelCtl->IsActive());
            if (m_pAnimPanelCtl != NULL)
            {
                m_pAnimPanelCtl->GetPanel()->RequestRepositioning();
            }
            return true;
        case IDM_ABOUT:
        {
            MouseOn();
            HMODULE hMod = ::LoadLibrary(L"RICHED20.DLL");
            if (hMod == NULL)
            {
                hMod = ::LoadLibrary(L"RICHED32.DLL");
            }
            CAboutDlg dlgAbout;
            dlgAbout.DoModal();
            if (hMod != NULL)
            {
                ::FreeLibrary(hMod);
            }
        }
            return true;
        case IDM_CONTEXT_MENU:
        {
            BOOL bNotUsed = FALSE;
            OnContextMenu(0, 0,
                          (m_nMouseX & 0xFFFF) | ((m_nMouseY & 0xFFFF) << 16),
                          bNotUsed);
        }
            return true;
        default:
            return false;
    }
}

void CMainDlg::OpenCompareReferenceWithDialog()
{
    if (m_pCurrentImage == NULL || m_pQualityComparePanelCtl == NULL)
    {
        return;
    }
    StopMovieMode();
    StopAnimation();
    MouseOn();
    CFileOpenDialog dlgOpen(this->m_hWnd, m_pFileList->Current(),
                            CFileList::GetSupportedFileEndings(),
                            m_bFullScreenMode);
    if (IDOK == dlgOpen.DoModal(this->m_hWnd))
    {
        m_pQualityComparePanelCtl->LoadReferenceFromFile(dlgOpen.m_szFileName);
    }
}

bool CMainDlg::ExecuteCompareCommand(int nCommand)
{
    if (m_pQualityComparePanelCtl == NULL)
    {
        return false;
    }
    switch (nCommand)
    {
        case IDM_COMPARE_SET_REFERENCE:
            m_pQualityComparePanelCtl->SetCurrentAsReference();
            return true;
        case IDM_COMPARE_WITH_FILE:
            OpenCompareReferenceWithDialog();
            return true;
        case IDM_COMPARE_WITH_MARKED:
            if (m_pFileList != NULL && m_pFileList->MarkedFile() != NULL)
            {
                m_pQualityComparePanelCtl->LoadReferenceFromFile(
                    m_pFileList->MarkedFile());
            }
            return true;
        case IDM_COMPARE_TOGGLE_MODE:
            if (m_pQualityComparePanelCtl->IsComparisonActive())
            {
                m_pQualityComparePanelCtl->CycleViewMode();
            }
            else if (m_pFileList != NULL && m_pFileList->MarkedFile() != NULL &&
                     CurrentFileName(false) != NULL &&
                     _wcsicmp(m_pFileList->MarkedFile(),
                              CurrentFileName(false)) != 0)
            {
                m_pQualityComparePanelCtl->LoadReferenceFromFile(
                    m_pFileList->MarkedFile());
            }
            else
            {
                m_pQualityComparePanelCtl->SetCurrentAsReference();
            }
            return true;
        case IDM_COMPARE_CLEAR:
            m_pQualityComparePanelCtl->ClearComparison();
            return true;
        case IDM_COMPARE_VIEW_CURRENT:
            m_pQualityComparePanelCtl->SetViewMode(CVM_Current);
            return true;
        case IDM_COMPARE_VIEW_REFERENCE:
            m_pQualityComparePanelCtl->SetViewMode(CVM_Reference);
            return true;
        case IDM_COMPARE_VIEW_SPLIT:
            m_pQualityComparePanelCtl->SetViewMode(CVM_Split);
            return true;
        case IDM_COMPARE_VIEW_ERRORMAP:
            m_pQualityComparePanelCtl->SetViewMode(CVM_ErrorMap);
            return true;
        case IDM_COMPARE_COPY_RESULT:
            m_pQualityComparePanelCtl->CopyResultToClipboard();
            return true;
        default:
            return false;
    }
}

bool CMainDlg::ExecuteAnimationCommand(int nCommand)
{
    switch (nCommand)
    {
        case IDM_ANIM_PLAY_PAUSE:
            ToggleAnimationPlayPause();
            return true;
        case IDM_ANIM_PREV_FRAME:
            StepAnimationFrame(-1);
            return true;
        case IDM_ANIM_NEXT_FRAME:
            StepAnimationFrame(1);
            return true;
        case IDM_ANIM_SPEED_DEC:
            AdjustAnimationSpeed(-1);
            return true;
        case IDM_ANIM_SPEED_INC:
            AdjustAnimationSpeed(1);
            return true;
        case IDM_ANIM_SPEED_RESET:
            ResetAnimationSpeed();
            return true;
        default:
            return false;
    }
}

void CMainDlg::ExecuteCommand(int nCommand)
{
    InvalidateHelpDlg();
    if (nCommand >= IDM_FIRST_USER_CMD && nCommand <= IDM_LAST_USER_CMD)
    {
        ExecuteUserCommand(
            HelpersGUI::FindUserCommand(nCommand - IDM_FIRST_USER_CMD));
        return;
    }
    if (nCommand >= IDM_FIRST_OPENWITH_CMD && nCommand <= IDM_LAST_OPENWITH_CMD)
    {
        ExecuteUserCommand(
            HelpersGUI::FindOpenWithCommand(nCommand - IDM_FIRST_OPENWITH_CMD));
        return;
    }
    if (ExecuteNavigationCommand(nCommand))
    {
        return;
    }
    if (ExecuteFileOperationCommand(nCommand))
    {
        return;
    }
    if (ExecuteClipboardAndWallpaperCommand(nCommand))
    {
        return;
    }
    if (ExecuteZoomAndViewCommand(nCommand))
    {
        return;
    }
    if (ExecuteWindowModeCommand(nCommand))
    {
        return;
    }
    if (ExecuteTransformCommand(nCommand))
    {
        return;
    }
    if (ExecuteImageProcessingCommand(nCommand))
    {
        return;
    }
    if (ExecuteCropCommand(nCommand))
    {
        return;
    }
    if (ExecuteSlideshowCommand(nCommand))
    {
        return;
    }
    if (ExecuteSettingsAndDBCommand(nCommand))
    {
        return;
    }
    if (ExecuteAnimationCommand(nCommand))
    {
        return;
    }
    if (ExecuteCompareCommand(nCommand))
    {
        return;
    }
    ExecutePanelAndToolCommand(nCommand);
}

// Setting window styles have gotten out of hand with the addition of no title
// bar instead of each call trying to figure out the logic, consolidate it to
// one function
LONG CMainDlg::SetCurrentWindowStyle(bool bVisible)
{
    LONG style = this->GetWindowLongW(GWL_STYLE);
    if (!m_bWindowBorderless)
    {
        style |= WS_OVERLAPPEDWINDOW;
    }
    else
    {
        style = (style & ~WS_OVERLAPPEDWINDOW) | WS_MINIMIZEBOX |
                WS_MAXIMIZEBOX;  // lose resizing
        // just doing (& ~WS_CAPTION) leads to having a sliver of white bar on
        // top but allows for resizing
    }
    if (bVisible)
    {
        style |= WS_VISIBLE;
    }
    else
    {
        style &= ~WS_VISIBLE;
    }
    LONG prevStyle = this->SetWindowLongW(GWL_STYLE, style);
    DarkMode::ApplyToWindow(m_hWnd);
    return prevStyle;
}

void CMainDlg::ExploreFile()
{
    LPCWSTR fileName = CurrentFileName(false);
    if (fileName == NULL)
    {
        return;
    }
    PIDLIST_ABSOLUTE pidl = ILCreateFromPath(fileName);
    if (pidl)
    {
        // https://docs.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shopenfolderandselectitems
        SHOpenFolderAndSelectItems(pidl, 0, 0, 0);
        ILFree(pidl);
    }
}

bool CMainDlg::OpenFileWithDialog(bool bFullScreen, bool bAfterStartup)
{
    StopMovieMode();
    StopAnimation();
    MouseOn();
    CFileOpenDialog dlgOpen(this->m_hWnd, m_pFileList->Current(),
                            CFileList::GetSupportedFileEndings(), bFullScreen);
    if (IDOK == dlgOpen.DoModal(this->m_hWnd))
    {
        m_isBeforeFileSelected = false;
        OpenFile(dlgOpen.m_szFileName, bAfterStartup);
        return true;
    }
    m_isBeforeFileSelected = false;
    return false;
}

void CMainDlg::OpenFile(LPCWSTR sFileName, bool bAfterStartup)
{
    StopMovieMode();
    StopAnimation();
    m_nAnimationSpeedIndex = ANIM_DEFAULT_SPEED_INDEX;
    // recreate file list based on image opened
    Helpers::ESorting eOldSorting = m_pFileList->GetSorting();
    bool oOldAscending = m_pFileList->IsSortedAscending();
    delete m_pFileList;
    m_sStartupFile = sFileName;
    m_pFileList = new CFileList(m_sStartupFile, *m_pDirectoryWatcher,
                                eOldSorting, oOldAscending,
                                CSettingsProvider::This().WrapAroundFolder());
    // free current image and all read ahead images
    InitParametersForNewImage();
    m_pJPEGProvider->NotifyNotUsed(m_pCurrentImage);
    m_pJPEGProvider->ClearAllRequests();
    CProcessParams openProcParams;
    CreateProcessParams(
        !m_bFullScreenMode && (bAfterStartup || IsAdjustWindowToImage()),
        openProcParams);
    m_pCurrentImage = m_pJPEGProvider->RequestImage(
        m_pFileList, CJPEGProvider::FORWARD, m_pFileList->Current(), 0,
        openProcParams, m_bOutOfMemoryLastImage, m_bExceptionErrorLastImage);
    m_nLastLoadError = GetLoadErrorAfterOpenFile();
    if (bAfterStartup)
    {
        CheckIfApplyAutoFitWndToImage(false);
    }
    AfterNewImageLoaded(true, false, false);
    if (m_pCurrentImage != NULL && m_pCurrentImage->IsAnimation())
    {
        StartAnimation();
    }
    m_startMouse.x = m_startMouse.y = -1;
    m_sSaveDirectory = L"";
    MouseOff();
    this->Invalidate(FALSE);
}

bool CMainDlg::SaveImage(bool bFullSize)
{
    if (m_bMovieMode)
    {
        return false;
    }

    MouseOn();

    CString sCurrentFile;
    if (m_sSaveDirectory.GetLength() == 0)
    {
        sCurrentFile = CurrentFileName(false);
    }
    else
    {
        sCurrentFile = m_sSaveDirectory + CurrentFileName(true);
    }
    int nIndexPoint = sCurrentFile.ReverseFind(L'.');
    if (nIndexPoint > 0)
    {
        sCurrentFile = sCurrentFile.Left(nIndexPoint);
        sCurrentFile += L"_proc";
    }

    CString sExtension = m_sSaveExtension;
    if (sExtension.IsEmpty())
    {
        sExtension = CSettingsProvider::This().DefaultSaveFormat();
    }
    // NOTE: this list is used in the "Edit with" registry entry in
    // JPEGView.Setup, update that when this updates
    CFileDialog fileDlg(
        FALSE, sExtension, sCurrentFile,
        OFN_EXPLORER | OFN_ENABLESIZING | OFN_HIDEREADONLY |
            OFN_NOREADONLYRETURN | OFN_OVERWRITEPROMPT,
        Helpers::CReplacePipe(
            CString(L"JPEG (*.jpg;*.jpeg)|*.jpg;*.jpeg|BMP (*.bmp)|*.bmp|PNG "
                    L"(*.png)|*.png|TIFF (*.tiff;*.tif)|*.tiff;*.tif|WEBP "
                    L"(*.webp)|*.webp|WEBP lossless (*.webp)|*.webp|QOI "
                    L"(*.qoi)|*.qoi|JPEG XL (*.jxl)|*.jxl|JPEG XL lossless "
                    L"(*.jxl)|*.jxl|") +
            CNLS::GetString(L"All Files") + L"|*.*|"),
        m_hWnd);
    if (sExtension.CompareNoCase(L"bmp") == 0)
    {
        fileDlg.m_ofn.nFilterIndex = 2;
    }
    else if (sExtension.CompareNoCase(L"png") == 0)
    {
        fileDlg.m_ofn.nFilterIndex = 3;
    }
    else if (sExtension.CompareNoCase(L"tiff") == 0 ||
             sExtension.CompareNoCase(L"tif") == 0)
    {
        fileDlg.m_ofn.nFilterIndex = 4;
    }
    else if (sExtension.CompareNoCase(L"webp") == 0)
    {
        fileDlg.m_ofn.nFilterIndex = m_bUseLosslessWEBP ? 6 : 5;
    }
    else if (sExtension.CompareNoCase(L"qoi") == 0)
    {
        fileDlg.m_ofn.nFilterIndex = 7;
    }
    else if (sExtension.CompareNoCase(L"jxl") == 0)
    {
        fileDlg.m_ofn.nFilterIndex = m_bUseLosslessJXL ? 9 : 8;
    }
    if (!bFullSize)
    {
        fileDlg.m_ofn.lpstrTitle =
            CNLS::GetString(L"Save as (in screen size/resolution)");
    }
    if (IDOK == fileDlg.DoModal(m_hWnd))
    {
        m_sSaveDirectory = fileDlg.m_szFileName;
        m_bUseLosslessWEBP = fileDlg.m_ofn.nFilterIndex == 6;
        m_bUseLosslessJXL = fileDlg.m_ofn.nFilterIndex == 9;
        m_sSaveExtension =
            m_sSaveDirectory.Right(m_sSaveDirectory.GetLength() -
                                   m_sSaveDirectory.ReverseFind(L'.') - 1);
        m_sSaveDirectory =
            m_sSaveDirectory.Left(m_sSaveDirectory.ReverseFind(L'\\') + 1);
        return SaveImageNoPrompt(fileDlg.m_szFileName, bFullSize);
    }
    return false;
}

bool CMainDlg::SaveImageNoPrompt(LPCWSTR sFileName, bool bFullSize)
{
    if (m_bMovieMode)
    {
        return false;
    }

    MouseOn();

    HCURSOR hOldCursor = ::SetCursor(::LoadCursor(NULL, IDC_WAIT));

    if (CSaveImage::SaveImage(sFileName, m_pCurrentImage, *m_pImageProcParams,
                              CreateDefaultProcessingFlags(), bFullSize,
                              m_bUseLosslessWEBP, true, m_bUseLosslessJXL))
    {
        m_pFileList->Reload();  // maybe image is stored to current directory -
                                // needs reload
        ::SetCursor(hOldCursor);
        Invalidate();
        return true;
    }
    else
    {
        ::SetCursor(hOldCursor);
        ::MessageBox(m_hWnd, CNLS::GetString(L"Error saving file"),
                     CNLS::GetString(L"Error writing file to disk!"),
                     MB_ICONSTOP | MB_OK);
        return false;
    }
}

void CMainDlg::BatchCopy()
{
    if (m_bMovieMode)
    {
        return;
    }
    MouseOn();

    CBatchCopyDlg dlgBatchCopy(*m_pFileList);
    dlgBatchCopy.DoModal();
    this->Invalidate(FALSE);
}

void CMainDlg::SetAsDefaultViewer()
{
    if (m_bMovieMode)
    {
        return;
    }
    MouseOn();

    if (Helpers::GetWindowsVersion() >= 602)
    {
        // It is Windows 8 or later, launch the system provided assiciation
        // setting dialog
        CFileExtensionsRegistrationWindows8 registry;
        if (registry.RegisterJPEGView())
        {
            registry.LaunchApplicationAssociationDialog();
        }
        else
        {
            CString sError = CNLS::GetString(
                L"Error while writing the following registry key");
            sError += L":\n";
            sError += registry.GetLastFailedRegistryKey();
            ::MessageBox(m_hWnd, sError, CNLS::GetString(L"Error"),
                         MB_OK | MB_ICONERROR);
        }
    }
    else
    {
        CFileExtensionsDlg dlgSetAsDefaultViewer;
        dlgSetAsDefaultViewer.DoModal();
    }
    Invalidate(FALSE);
}

void CMainDlg::HandleUserCommands(uint32 virtualKeyCode)
{
    if (::GetFileAttributes(CurrentFileName(false)) == INVALID_FILE_ATTRIBUTES)
    {
        return;  // file does not exist
    }

    // iterate over user command list
    std::list<CUserCommand*>::iterator iter;
    std::list<CUserCommand*>& userCmdList =
        CSettingsProvider::This().UserCommandList();
    for (iter = userCmdList.begin(); iter != userCmdList.end(); iter++)
    {
        if ((*iter)->GetKeyCode() == (int)virtualKeyCode)
        {
            ExecuteUserCommand(*iter);
            return;
        }
    }
    // iterate over open with command list
    std::list<CUserCommand*>& openWithCmdList =
        CSettingsProvider::This().OpenWithCommandList();
    for (iter = openWithCmdList.begin(); iter != openWithCmdList.end(); iter++)
    {
        if ((*iter)->GetKeyCode() == (int)virtualKeyCode)
        {
            ExecuteUserCommand(*iter);
            return;
        }
    }
}

void CMainDlg::ExecuteUserCommand(CUserCommand* pUserCommand)
{
    MouseOn();
    LPCWSTR lpCurrentFileName = CurrentFileName(false);
    if (lpCurrentFileName == NULL)
    {
        return;
    }
    CString sCurrentFileName(lpCurrentFileName);
    if (pUserCommand != NULL &&
        pUserCommand->CanExecute(this->m_hWnd, sCurrentFileName))
    {
        bool bReloadCurrent = false;
        // First go to next, then execute the command and reload current file.
        // Otherwise we get into troubles when the current image was deleted or
        // moved.
        CFileList* oldFileList = m_pFileList;
        if (pUserCommand->MoveToNextAfterCommand())
        {
            // don't send a request if we reload all, it would be canceled
            // anyway later
            GotoImage(POS_AwayFromCurrent,
                      pUserCommand->NeedsReloadAll() ? NO_REQUEST : 0);
        }
        if (pUserCommand->Execute(this->m_hWnd, sCurrentFileName))
        {
            if (pUserCommand->NeedsReloadAll() ||
                pUserCommand->NeedsReloadFileList())
            {
                m_pFileList->Reload(NULL, false);
                if (oldFileList != m_pFileList)
                {
                    // If GotoImage(POS_AwayFromCurrent) changed the file list,
                    // the old file list also needs to be reloaded
                    oldFileList->Reload(NULL, false);
                }
                m_pFileList->DeleteHistory(true);
            }
            if (pUserCommand->NeedsReloadAll())
            {
                m_pJPEGProvider->NotifyNotUsed(m_pCurrentImage);
                m_pJPEGProvider->ClearAllRequests();
                m_pCurrentImage = NULL;
                bReloadCurrent = true;
            }
            else
            {
                if (pUserCommand->NeedsReloadFileList())
                {
                    bReloadCurrent = m_pFileList->Current() ==
                                     NULL;  // needs "reload" in this case
                    Invalidate();
                }
                if (pUserCommand->NeedsReloadCurrent() &&
                    !pUserCommand->MoveToNextAfterCommand())
                {
                    bReloadCurrent = true;
                }
            }
            if (bReloadCurrent)
            {
                ReloadImage(false);
            }
        }
    }
}

void CMainDlg::StartDragging(int nX, int nY, bool bDragWithZoomNavigator)
{
    m_startMouse.x = m_startMouse.y = -1;
    m_bDragging = true;
    if (bDragWithZoomNavigator)
    {
        m_pZoomNavigatorCtl->StartDragging(nX, nY);
    }
    m_nCapturedX = nX;
    m_nCapturedY = nY;
    SetCursorForMoveSection();
    m_pNavPanelCtl->StartNavPanelAnimation(true, true);
}

void CMainDlg::DoDragging()
{
    if (m_bDragging && m_pCurrentImage != NULL)
    {
        int nXDelta = m_nMouseX - m_nCapturedX;
        int nYDelta = m_nMouseY - m_nCapturedY;
        if (!m_bDoDragging && (nXDelta != 0 || nYDelta != 0))
        {
            m_bDoDragging = true;
        }
        if (m_pZoomNavigatorCtl->IsDragging())
        {
            m_pZoomNavigatorCtl->DoDragging(nXDelta, nYDelta);
        }
        else
        {
            if (PerformPan(nXDelta, nYDelta, false))
            {
                m_nCapturedX = m_nMouseX;
                m_nCapturedY = m_nMouseY;
            }
        }
    }
}

void CMainDlg::EndDragging()
{
    if (!m_bDoDragging && !m_pZoomNavigatorCtl->IsPointInZoomNavigatorThumbnail(
                              CPoint(m_nMouseX, m_nMouseY)))
    {
        if (!GetNavPanelCtl()->IsVisible())
        {
            MouseOn();
            GetNavPanelCtl()->ShowNavPanelTemporary();
        }
        else
        {
            GetNavPanelCtl()->HideNavPanelTemporary();
        }
    }
    m_bDragging = false;
    m_bDoDragging = false;
    m_pZoomNavigatorCtl->EndDragging();
    if (m_pCurrentImage != NULL)
    {
        m_pCurrentImage->VerifyDIBPixelsCreated();
    }
    if (m_DIBOffsets != CPoint(0, 0))
    {
        Invalidate(FALSE);
    }
    else
    {
        this->InvalidateRect(m_pNavPanelCtl->PanelRect(), FALSE);
    }
    SetCursorForMoveSection();
}

void CMainDlg::GotoImage(EImagePosition ePos)
{
    GotoImage(ePos, 0);
}

void CMainDlg::UpdatePlaybackForNavigation(EImagePosition ePos)
{
    // Timer handling for slideshows
    if (ePos == POS_Next || ePos == POS_NextSlideShow)
    {
        if (m_nCurrentTimeout > 0)
        {
            StartSlideShowTimer(m_nCurrentTimeout);
        }
        StopAnimation();
        m_nAnimationSpeedIndex = ANIM_DEFAULT_SPEED_INDEX;
    }
    else if (ePos != POS_NextAnimation)
    {
        StopMovieMode();
        StopAnimation();
        if (ePos != POS_Current)
        {
            m_nAnimationSpeedIndex = ANIM_DEFAULT_SPEED_INDEX;
        }
    }

    m_pCropCtl->CancelCropping();  // cancel any running crop
}

void CMainDlg::AdvanceFileListForTarget(EImagePosition ePos,
                                        int& nFrameIndex,
                                        int& nReadAheadDirection,
                                        bool& bNoWrapAroundEdgeFrame,
                                        bool& bCheckIfSameImage)
{
    switch (ePos)
    {
        case POS_First:
            m_pFileList->First();
            break;
        case POS_Last:
            m_pFileList->Last();
            break;
        case POS_Next:
        case POS_NextAnimation:
        {
            bool bGotoNextImage = true;
            nFrameIndex = Helpers::GetFrameIndex(m_pCurrentImage, true,
                                                 ePos == POS_NextAnimation,
                                                 bGotoNextImage);
            if (bGotoNextImage)
            {
                m_pFileList = m_pFileList->Next();
            }
            else
            {
                bNoWrapAroundEdgeFrame =
                    false;  // the "next" operation didn't request going to the
                            // next image (next frame index is not current one)
            }
            break;
        }
        case POS_NextSlideShow:
            m_pFileList = m_pFileList->Next();
            break;
        case POS_Previous:
        {
            bool bGotoPrevImage = true;
            nFrameIndex = Helpers::GetFrameIndex(m_pCurrentImage, false, false,
                                                 bGotoPrevImage);
            if (bGotoPrevImage)
            {
                m_pFileList = m_pFileList->Prev();
            }
            nReadAheadDirection = CJPEGProvider::BACKWARD;
            bNoWrapAroundEdgeFrame =
                false;  // previous image at edge is not a wraparound
            break;
        }
        case POS_Toggle:
            m_pFileList->ToggleBetweenMarkedAndCurrentFile();
            nReadAheadDirection = CJPEGProvider::TOGGLE;
            break;
        case POS_Current:
        case POS_Clipboard:
            bCheckIfSameImage = false;  // do something even when not moving
                                        // iterator on filelist
            break;
        case POS_AwayFromCurrent:
            m_pFileList = m_pFileList->AwayFromCurrent();
            break;
    }
}

void CMainDlg::HandleSameImageNavigation()
{
    if (m_bMovieMode && m_bAutoExit)
    {
        CleanupAndTerminate();
        return;
    }
    if (CSettingsProvider::This().FlashWindowAlert())
    {
        // Flash window to notify user
        FlashWindow(
            TRUE);  // https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-flashwindow
    }
    if (CSettingsProvider::This().BeepSoundAlert())
    {
        // Use the system's default beep sound
        MessageBeep(
            0xFFFFFFFF);  // https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-messagebeep
    }
}

void CMainDlg::PrepareForNewImageLoad(EImagePosition ePos, int nFlags)
{
    if (ePos != POS_Current && ePos != POS_NextAnimation &&
        ePos != POS_Clipboard && ePos != POS_AwayFromCurrent)
    {
        MouseOff();
    }

    if (nFlags & KEEP_PARAMETERS)
    {
        if (!(m_bUserZoom || IsAdjustWindowToImage()))
        {
            m_dZoom = -1;
        }
    }
    else
    {
        InitParametersForNewImage();
    }
    m_pJPEGProvider->NotifyNotUsed(m_pCurrentImage);
    if (ePos == POS_Current || ePos == POS_AwayFromCurrent)
    {
        m_pJPEGProvider->ClearRequest(m_pCurrentImage, true);
    }
    m_pCurrentImage = NULL;
}

void CMainDlg::LoadTargetImage(EImagePosition ePos,
                               int nFlags,
                               int nFrameIndex,
                               int nReadAheadDirection)
{
    CProcessParams procParams;
    CreateProcessParams(false, procParams);
    if (nFlags & KEEP_PARAMETERS)
    {
        procParams.ProcFlags =
            SetProcessingFlag(procParams.ProcFlags, PFLAG_KeepParams, true);
    }
    if (ePos == POS_Clipboard)
    {
        m_pCurrentImage = CClipboard::PasteImageFromClipboard(
            m_hWnd, procParams.ImageProcParams, procParams.ProcFlags);
        if (m_pCurrentImage != NULL)
        {
            m_pCurrentImage->SetFileDependentProcessParams(L"_cbrd_",
                                                           &procParams);
            m_nLastLoadError = HelpersGUI::FileLoad_Ok;
        }
        else
        {
            m_nLastLoadError = HelpersGUI::FileLoad_PasteFromClipboardFailed;
        }
        return;
    }
    CJPEGProvider::EReadAheadDirection eDirection =
        (ePos == POS_AwayFromCurrent)
            ? CJPEGProvider::NONE
            : (CJPEGProvider::EReadAheadDirection)nReadAheadDirection;
    m_pCurrentImage = m_pJPEGProvider->RequestImage(
        m_pFileList, eDirection, m_pFileList->Current(), nFrameIndex,
        procParams, m_bOutOfMemoryLastImage, m_bExceptionErrorLastImage);
    m_nLastLoadError = (m_pCurrentImage == NULL)
                           ? ((m_pFileList->Current() == NULL)
                                  ? HelpersGUI::FileLoad_NoFilesInDirectory
                                  : HelpersGUI::FileLoad_LoadError)
                           : HelpersGUI::FileLoad_Ok;
}

void CMainDlg::FinalizeGotoImage(EImagePosition ePos, int nFlags)
{
    double minimalDisplayTime = CSettingsProvider::This().MinimalDisplayTime();
    bool bSynchronize = (nFlags & KEEP_PARAMETERS) == 0;
    AfterNewImageLoaded(bSynchronize, false, minimalDisplayTime > 0);

    // if it is an animation (currently only animated GIF) start movie
    // automatically
    if (m_pCurrentImage != NULL && m_pCurrentImage->IsAnimation())
    {
        if (m_bIsAnimationPlaying)
        {
            AdjustAnimationFrameTime();
        }
        else
        {
            StartAnimation();
        }
    }

    // Sleep if a minimal display time is defined
    double currentTime = Helpers::GetExactTickCount();
    if (ePos == POS_Next || ePos == POS_Previous)
    {
        double imageTime = currentTime - m_dLastImageDisplayTime;
        if (minimalDisplayTime > 0 && (imageTime < minimalDisplayTime))
        {
            ::Sleep((int)(minimalDisplayTime - imageTime));
        }
    }
    m_dLastImageDisplayTime = Helpers::GetExactTickCount();

    // Do that now when using a minimal display time, as it has been skipped in
    // AfterNewImageLoaded() to avoid wrong display during the ::Sleep()
    if (minimalDisplayTime > 0 && bSynchronize && !m_bIsAnimationPlaying)
    {
        AdjustWindowToImage(false);
    }

    if (((nFlags & NO_UPDATE_WINDOW) == 0) &&
        !(ePos == POS_NextSlideShow && UseSlideShowTransitionEffect()))
    {
        this->Invalidate(FALSE);
        // this will force to wait until really redrawn, preventing to process
        // images but do not show them
        this->UpdateWindow();
    }

    // remove key messages accumulated so far
    if (!(nFlags & NO_REMOVE_KEY_MSG))
    {
        MSG msg;
        while (::PeekMessage(&msg, this->m_hWnd, WM_KEYFIRST, WM_KEYLAST,
                             PM_REMOVE))
        {
        }
    }
}

void CMainDlg::GotoImage(EImagePosition ePos, int nFlags)
{
    UpdatePlaybackForNavigation(ePos);

    // solving a specific "edge" case, pun intended
    // if wraparound = false, at the last image and last index of a multi-framed
    // image (not animation), don't wrap around to index 0
    bool bNoWrapAroundEdgeFrame =
        !CSettingsProvider::This().WrapAroundFolder() &&
        (m_pCurrentImage != NULL && m_pCurrentImage->NumberOfFrames() > 1 &&
         !m_pCurrentImage->IsAnimation());

    int nFrameIndex = 0;
    bool bCheckIfSameImage = true;
    m_pFileList->SetCheckpoint();
    CFileList* pOldFileList = m_pFileList;
    int nOldFrameIndex =
        (m_pCurrentImage == NULL) ? 0 : m_pCurrentImage->FrameIndex();
    int nReadAheadDirection = CJPEGProvider::FORWARD;

    AdvanceFileListForTarget(ePos, nFrameIndex, nReadAheadDirection,
                             bNoWrapAroundEdgeFrame, bCheckIfSameImage);

    if (bCheckIfSameImage && m_pFileList == pOldFileList &&
        (nOldFrameIndex == nFrameIndex || bNoWrapAroundEdgeFrame) &&
        !m_pFileList->ChangedSinceCheckpoint())
    {
        HandleSameImageNavigation();
        return;
    }

    PrepareForNewImageLoad(ePos, nFlags);

    // do not perform a new image request if flagged
    if (nFlags & NO_REQUEST)
    {
        return;
    }

    LoadTargetImage(ePos, nFlags, nFrameIndex, nReadAheadDirection);
    FinalizeGotoImage(ePos, nFlags);
}

void CMainDlg::ReloadImage(bool keepParameters, bool updateWindow)
{
    int flags = keepParameters ? KEEP_PARAMETERS : 0;
    GotoImage(CMainDlg::POS_Current,
              updateWindow ? flags : flags | NO_UPDATE_WINDOW);
}

void CMainDlg::AdjustLDC(int nMode, double dInc)
{
    if (nMode == BRIGHTEN_SHADOWS)
    {
        m_pImageProcParams->LightenShadows =
            min(1.0, max(0.0, m_pImageProcParams->LightenShadows + dInc));
    }
    else
    {
        m_pImageProcParams->DarkenHighlights =
            min(1.0, max(0.0, m_pImageProcParams->DarkenHighlights + dInc));
    }
    this->Invalidate(FALSE);
}

void CMainDlg::AdjustGamma(double dFactor)
{
    m_pImageProcParams->Gamma *= dFactor;
    m_pImageProcParams->Gamma = min(2.0, max(0.5, m_pImageProcParams->Gamma));
    this->Invalidate(FALSE);
}

void CMainDlg::AdjustContrast(double dInc)
{
    m_pImageProcParams->Contrast += dInc;
    m_pImageProcParams->Contrast =
        min(0.5, max(-0.5, m_pImageProcParams->Contrast));
    this->Invalidate(FALSE);
}

void CMainDlg::AdjustSharpen(double dInc)
{
    m_pImageProcParams->Sharpen += dInc;
    m_pImageProcParams->Sharpen =
        min(0.5, max(0.0, m_pImageProcParams->Sharpen));
    this->Invalidate(FALSE);
}

void CMainDlg::AdjustContrastCorrection(double dInc)
{
    if (m_bAutoContrast)
    {
        m_pImageProcParams->ContrastCorrectionFactor = max(
            0.0, min(1.0, m_pImageProcParams->ContrastCorrectionFactor + dInc));
        this->Invalidate(FALSE);
    }
}

void CMainDlg::AdjustColorCorrection(double dInc)
{
    if (m_bAutoContrast)
    {
        m_pImageProcParams->ColorCorrectionFactor = max(
            -0.5, min(0.5, m_pImageProcParams->ColorCorrectionFactor + dInc));
        this->Invalidate(FALSE);
    }
}

// returns true on success, false if nothing was done
bool CMainDlg::PerformZoom(double dValue,
                           bool bExponent,
                           bool bZoomToMouse,
                           bool bAdjustWindowToImage)
{
    double dOldZoom = m_dZoom;
    m_bUserZoom = true;
    m_isUserFitToScreen = false;
    if (bExponent)
    {
        m_dZoom = m_dZoom * pow(m_dZoomMult, dValue);
    }
    else
    {
        m_dZoom = dValue;
    }

    if (m_pCurrentImage == NULL)
    {
        m_dZoom = max(Helpers::ZoomMin, min(Helpers::ZoomMax, m_dZoom));
        return true;
    }

    double dZoomMin = max(
        0.0001,
        min(Helpers::ZoomMin, GetZoomFactorForFitToScreen(false, false) * 0.5));
    m_dZoom = max(dZoomMin, min(Helpers::ZoomMax, m_dZoom));

    // always try to snap to 100%... aka if within 1% of 100%, snap exactly to
    // it
    if (abs(m_dZoom - 1.0) < 0.01)
    {
        m_dZoom = 1.0;
    }

    // only pause on some percent if enabled
    double pauseAtZoom = CSettingsProvider::This().ZoomPauseFactor();
    if (pauseAtZoom != 0)
    {
        // snap to zoom factor... aka if within 1% of the set zoom factor, snap
        // exactly to it skip it if the zoom factor is 100% since it's already
        // checked above - save one expensive calculation of abs()
        if (pauseAtZoom != 1 && abs(m_dZoom - pauseAtZoom) < 0.01)
        {
            m_dZoom = pauseAtZoom;
        }

        if ((dOldZoom - pauseAtZoom) * (m_dZoom - pauseAtZoom) <= 0 &&
            m_bInZooming && !m_bZoomMode)
        {
            // make a stop at 100 % (or whatever % is configured)
            m_dZoom = pauseAtZoom;
        }
    }

    // Limit virtual image size to the maximum supported by the rendering
    // pipeline (65535 for raster images, up to 1048576 for vector SVG).
    int nMaxDim = m_pCurrentImage->MaxVirtualDimension();
    int nOldXSize = max(
        1, min(nMaxDim, (int)(m_pCurrentImage->OrigWidth() * dOldZoom + 0.5)));
    int nOldYSize = max(
        1, min(nMaxDim, (int)(m_pCurrentImage->OrigHeight() * dOldZoom + 0.5)));
    double dNewXSize = m_pCurrentImage->OrigWidth() * m_dZoom + 0.5;
    double dNewYSize = m_pCurrentImage->OrigHeight() * m_dZoom + 0.5;
    if (dNewXSize > (double)nMaxDim || dNewYSize > (double)nMaxDim)
    {
        double dFac = (double)nMaxDim / max(dNewXSize, dNewYSize);
        m_dZoom = m_dZoom * dFac;
        dNewXSize = m_pCurrentImage->OrigWidth() * m_dZoom + 0.5;
        dNewYSize = m_pCurrentImage->OrigHeight() * m_dZoom + 0.5;
    }
    int nNewXSize = max(1, min(nMaxDim, (int)dNewXSize));
    int nNewYSize = max(1, min(nMaxDim, (int)dNewYSize));

#ifdef DEBUG
    CString a;
    a.Format(L"dZoom dOldZoom: %f %f\n", m_dZoom, dOldZoom);
    ::OutputDebugString(a);
#endif

    // because we've increased/decreased to the maximum zoom allowed,
    // only actually perform the zoom if the old and new dimensions differ
    // the float arithmetic doesn't always come up with the same answer, but the
    // new sizes can be directly compared
    if (nNewXSize == nOldXSize && nNewYSize == nOldYSize)
    {
        // because there's rounding errors, it is possible to get stuck zooming
        // out from fractional zoom, due to the new/old size being the same, but
        // the zoom factor still changing hence, only reset the zoom value IF
        // when zooming out (aka, it is getting smaller)
        //
        // when zooming in, do not set the old zoom value so that it can
        // "escape" the initial few steps where the zoom ratio has changed, but
        // the size is still the same, due to rounding errors
        if (bExponent && dValue < 0)
        {
            // zooming out
            // NOTE: this gets triggered on pauseAtZoom
            m_dZoom = dOldZoom;  // restore previous zoom value
        }
        // zooming in does not require restoring the previous zoom value
        // because the code which checks the 65535 will re-scale the zoom factor
        // to ensure it never exceeds 65535

        return false;  // then do nothing
    }

    if (bZoomToMouse)
    {
        // zoom to mouse
        int nCenterX = m_bZoomMode ? m_nCapturedX : m_nMouseX;
        int nCenterY = m_bZoomMode ? m_nCapturedY : m_nMouseY;
        int nOldX =
            nOldXSize / 2 - m_clientRect.Width() / 2 + nCenterX - m_offsets.x;
        int nOldY =
            nOldYSize / 2 - m_clientRect.Height() / 2 + nCenterY - m_offsets.y;
        double dFac = m_dZoom / dOldZoom;
        m_offsets.x = Helpers::RoundToInt(
            nNewXSize / 2 - m_clientRect.Width() / 2 + nCenterX - nOldX * dFac);
        m_offsets.y =
            Helpers::RoundToInt(nNewYSize / 2 - m_clientRect.Height() / 2 +
                                nCenterY - nOldY * dFac);
    }
    else
    {
        // zoom to center
        m_offsets.x = (int)(m_offsets.x * m_dZoom / dOldZoom);
        m_offsets.y = (int)(m_offsets.y * m_dZoom / dOldZoom);
    }

    m_bInZooming = true;
    StartLowQTimer(ZOOM_TIMEOUT);
    if (fabs(dOldZoom - m_dZoom) > 0.0001 || m_bZoomMode)
    {
        this->Invalidate(FALSE);
        InvalidateHelpDlg();
        if (bAdjustWindowToImage)
        {
            AdjustWindowToImage(false);
        }
    }

    return true;
}

bool CMainDlg::PerformPan(int dx, int dy, bool bAbsolute)
{
    if ((m_virtualImageSize.cx > 0 &&
         m_virtualImageSize.cx > m_clientRect.Width()) ||
        (m_virtualImageSize.cy > 0 &&
         m_virtualImageSize.cy > m_clientRect.Height()))
    {
        if (bAbsolute)
        {
            m_offsets = CPoint(dx, dy);
        }
        else
        {
            m_offsets = CPoint(m_offsets.x + dx, m_offsets.y + dy);
        }
        m_bUserPan = true;

        this->Invalidate(FALSE);
        return true;
    }
    return false;
}

void CMainDlg::ZoomToSelection()
{
    CRect zoomRect(m_pCropCtl->GetImageCropRect(false));
    if (zoomRect.Width() > 0 && zoomRect.Height() > 0 &&
        m_pCurrentImage != NULL)
    {
        float fZoom;
        CPoint offsets;
        Helpers::GetZoomParameters(fZoom, offsets, m_pCurrentImage->OrigSize(),
                                   m_clientRect.Size(), zoomRect);
        if (fZoom > 0)
        {
            // if PerformZoom returns false, the zoom rect was invalid, don't
            // move the offsets
            if (PerformZoom(fZoom, false, m_bMouseOn, false))
            {
                m_offsets = offsets;
                m_bUserPan = true;
            }
        }
    }
}

double CMainDlg::GetZoomFactorForFitToScreen(bool bFillWithCrop,
                                             bool bAllowEnlarge)
{
    if (m_pCurrentImage != NULL)
    {
        double dZoom;
        Helpers::GetImageRect(m_pCurrentImage->OrigWidth(),
                              m_pCurrentImage->OrigHeight(),
                              m_clientRect.Width(), m_clientRect.Height(), true,
                              bFillWithCrop, false, dZoom);
        double dZoomMax =
            bAllowEnlarge ? Helpers::ZoomMax : max(1.0, m_dZoomAtResizeStart);
        return max(0.0001, min(dZoomMax, dZoom));
    }
    else
    {
        return 1.0;
    }
}

void CMainDlg::ResetZoomToFitScreen(bool bFillWithCrop,
                                    bool bAllowEnlarge,
                                    bool bAdjustWindowSize)
{
    m_isUserFitToScreen = false;
    if (m_pCurrentImage != NULL)
    {
        if (bAdjustWindowSize && !m_bFullScreenMode && !IsZoomed() &&
            m_bAutoFitWndToImage)
        {
            m_dZoom = bAllowEnlarge ? Helpers::ZoomMax : 1;
            CRect wndRect = Helpers::GetWindowRectMatchingImageSize(
                m_hWnd, CSize(MIN_WND_WIDTH, MIN_WND_HEIGHT), HUGE_SIZE,
                m_dZoom, m_pCurrentImage, false, true, m_bWindowBorderless);
            if (m_dZoom <= 1)
            {
                m_dZoom = -1;
            }
            m_bResizeForNewImage = true;
            this->SetWindowPos(HWND_TOP, wndRect.left, wndRect.top,
                               wndRect.Width(), wndRect.Height(),
                               SWP_NOZORDER | SWP_NOCOPYBITS);
            this->GetClientRect(&m_clientRect);
            m_bResizeForNewImage = false;
            this->Invalidate(FALSE);
        }
        else
        {
            double dOldZoom = m_dZoom;
            bool bAllowEnlargeEff =
                bAllowEnlarge || m_pCurrentImage->IsVectorImage();
            m_dZoom =
                GetZoomFactorForFitToScreen(bFillWithCrop, bAllowEnlargeEff);
            if (bAllowEnlargeEff && !IsAdjustWindowToImage())
            {
                m_isUserFitToScreen = true;
                m_dZoom = -1;
                m_autoZoomFitToScreen = bFillWithCrop ? Helpers::ZM_FillScreen
                                                      : Helpers::ZM_FitToScreen;
            }
            m_bUserZoom = m_dZoom > 1.0;
            m_bUserPan = false;
            if (fabs(dOldZoom - m_dZoom) > 0.01)
            {
                this->Invalidate(FALSE);
            }
        }
    }
}

void CMainDlg::ResetZoomTo100Percents(bool bZoomToMouse)
{
    if (m_pCurrentImage != NULL && fabs(m_dZoom - 1) > 0.01)
    {
        // the current design (unless changed) cursor always shows in windowed
        // mode, so always zoom to cursor when not fullscreen
        PerformZoom(1.0, false, bZoomToMouse || !m_bFullScreenMode, true);
    }
}

void CMainDlg::CreateProcessParams(bool bNoProcessingAfterLoad,
                                   CProcessParams& outParams)
{
    int nClientWidth = m_clientRect.Width();
    int nClientHeight = m_clientRect.Height();
    if (nClientWidth == 0 && nClientHeight == 0)
    {
        CRect rect = CMultiMonitorSupport::GetMonitorRect(m_hWnd);
        nClientWidth = rect.Width();
        nClientHeight = rect.Height();
    }
    Helpers::EAutoZoomMode eAutoZoomMode = GetAutoZoomMode();
    if (IsAdjustWindowToImage() && !bNoProcessingAfterLoad)
    {
        CSize maxClientSize = Helpers::GetMaxClientSize(m_hWnd);
        nClientWidth = maxClientSize.cx;
        nClientHeight = maxClientSize.cy;
        eAutoZoomMode = Helpers::ZM_FitToScreenNoZoom;
    }
    outParams.TargetWidth = nClientWidth;
    outParams.TargetHeight = nClientHeight;
    outParams.MonitorSize = CMultiMonitorSupport::GetMonitorRect(m_hWnd).Size();
    outParams.RotationParams = CRotationParams(0);
    outParams.AutoZoomMode = eAutoZoomMode;
    if (m_bKeepParams)
    {
        double dOldLightenShadows = m_pImageProcParamsKept->LightenShadows;
        *m_pImageProcParamsKept = *m_pImageProcParams;
        // when last image was detected as sunset or nightshot, do not take this
        // value for next image
        if (m_bCurrentImageIsSpecialProcessing &&
            m_pImageProcParams->LightenShadows ==
                m_dCurrentInitialLightenShadows)
        {
            m_pImageProcParamsKept->LightenShadows = dOldLightenShadows;
        }
        m_eProcessingFlagsKept =
            CreateProcessingFlags(m_bHQResampling, m_bAutoContrast, false,
                                  m_bLDC, m_bKeepParams, m_bLandscapeMode);
        m_dZoomKept = (m_bUserZoom || IsAdjustWindowToImage()) ? m_dZoom : -1;
        m_offsetKept = m_bUserPan ? m_offsets : CPoint(0, 0);
        if (m_isUserFitToScreen && !IsAdjustWindowToImage())
        {
            outParams.AutoZoomMode = m_autoZoomFitToScreen;
        }

        outParams.UserRotation = m_nUserRotation;
        outParams.Zoom = m_dZoomKept;
        outParams.Offsets = m_offsetKept;
        outParams.ImageProcParams = *m_pImageProcParamsKept;
        _ApplyLandscapeModeParams(m_bLandscapeMode, outParams.ImageProcParams);
        outParams.ProcFlags = SetProcessingFlag(
            _SetLandscapeModeFlags(m_eProcessingFlagsKept),
            PFLAG_NoProcessingAfterLoad, bNoProcessingAfterLoad);
    }
    else
    {
        m_isUserFitToScreen = false;
        outParams.UserRotation = 0;
        outParams.Zoom = -1;
        outParams.Offsets = CPoint(0, 0);
        InitDefaultProcessingParams(outParams.ImageProcParams);
        _ApplyLandscapeModeParams(m_bLandscapeMode, outParams.ImageProcParams);
        outParams.ProcFlags = SetProcessingFlag(
            _SetLandscapeModeFlags(GetDefaultProcessingFlags(m_bLandscapeMode)),
            PFLAG_NoProcessingAfterLoad, bNoProcessingAfterLoad);
    }
}

void CMainDlg::ResetParamsToDefault()
{
    m_nRotation = 0;
    m_nUserRotation = 0;
    m_dZoom = m_dZoomMult = -1.0;
    m_offsets = CPoint(0, 0);
    m_bUserZoom = false;
    m_bUserPan = false;
    InitDefaultProcessingParams(*m_pImageProcParams);
    InitFromProcessingFlags(GetDefaultProcessingFlags(m_bLandscapeMode),
                            m_bHQResampling, m_bAutoContrast,
                            m_bAutoContrastSection, m_bLDC, m_bLandscapeMode);
}

void CMainDlg::StartSlideShowTimer(int nMilliSeconds)
{
    m_nCurrentTimeout = nMilliSeconds;
    ::SetTimer(this->m_hWnd, SLIDESHOW_TIMER_EVENT_ID, nMilliSeconds, NULL);
    m_pNavPanelCtl->EndNavPanelAnimation();
    m_nLastSlideShowImageTickCount = ::GetTickCount();
}

void CMainDlg::StopSlideShowTimer(void)
{
    if (m_nCurrentTimeout > 0)
    {
        m_nCurrentTimeout = 0;
        ::KillTimer(this->m_hWnd, SLIDESHOW_TIMER_EVENT_ID);
    }
}

void CMainDlg::StartMovieMode(double dFPS)
{
    // if more than this number of frames are requested per seconds, it is
    // considered to be a movie
    const double cdFPSMovie = 4.9;

    m_dMovieFPS = dFPS;

    // Save processing flags at the time movie mode starts
    if (!m_bMovieMode)
    {
        m_eProcFlagsBeforeMovie = CreateDefaultProcessingFlags(m_bKeepParams);
    }
    // Keep parameters during movie mode
    if (!m_bKeepParams && dFPS > cdFPSMovie)
    {
        ExecuteCommand(IDM_KEEP_PARAMETERS);
    }
    // Turn off high quality resamping and auto corrections when requested to
    // play many frames per second
    if (dFPS > cdFPSMovie)
    {
        m_bProcFlagsTouched = true;
        m_bHQResampling = false;
        m_bAutoContrastSection = false;
        m_bAutoContrast = false;
        m_bLDC = false;
        m_bLandscapeMode = false;
    }
    m_bMovieMode = true;
    StartSlideShowTimer(Helpers::RoundToInt(1000.0 / dFPS));
    AfterNewImageLoaded(false, false, false);
    Invalidate(FALSE);
}

void CMainDlg::StopMovieMode()
{
    if (m_bMovieMode)
    {
        // undo changes done on processing parameters due to movie mode
        if (!GetProcessingFlag(m_eProcFlagsBeforeMovie, PFLAG_KeepParams))
        {
            if (m_bKeepParams)
            {
                ExecuteCommand(IDM_KEEP_PARAMETERS);
            }
        }
        if (m_bProcFlagsTouched)
        {
            if (GetProcessingFlag(m_eProcFlagsBeforeMovie, PFLAG_AutoContrast))
            {
                m_bAutoContrast = true;
            }
            if (GetProcessingFlag(m_eProcFlagsBeforeMovie, PFLAG_LDC))
            {
                m_bLDC = true;
            }
            if (GetProcessingFlag(m_eProcFlagsBeforeMovie,
                                  PFLAG_HighQualityResampling))
            {
                m_bHQResampling = true;
            }
            if (GetProcessingFlag(m_eProcFlagsBeforeMovie, PFLAG_LandscapeMode))
            {
                m_bLandscapeMode = true;
            }
        }
        m_bMovieMode = false;
        m_bProcFlagsTouched = false;
        StopSlideShowTimer();
        AfterNewImageLoaded(false, false, false);
        this->Invalidate(FALSE);
    }
}

void CMainDlg::StartLowQTimer(int nTimeout)
{
    m_bTemporaryLowQ = true;
    ::KillTimer(this->m_hWnd, ZOOM_TIMER_EVENT_ID);
    ::SetTimer(this->m_hWnd, ZOOM_TIMER_EVENT_ID, nTimeout, NULL);
}

void CMainDlg::MouseOff()
{
    if (m_bMouseOn)
    {
        if (m_nMouseY < m_clientRect.bottom -
                            m_pImageProcPanelCtl->PanelRect().Height() &&
            !m_bInTrackPopupMenu &&
            !m_pNavPanelCtl->PanelRect().PtInRect(
                CPoint(m_nMouseX, m_nMouseY)) &&
            (m_pAnimPanelCtl == NULL || !m_pAnimPanelCtl->IsVisible() ||
             !m_pAnimPanelCtl->PanelRect().PtInRect(
                 CPoint(m_nMouseX, m_nMouseY))))
        {
            if (m_bFullScreenMode)
            {
                // cursor only hides when in full screen mode
                while (::ShowCursor(FALSE) >= 0)
                {
                }
            }
            m_startMouse.x = m_startMouse.y = -1;
            m_bMouseOn = false;
        }
        this->InvalidateRect(m_pNavPanelCtl->PanelRect(), FALSE);
    }
}

void CMainDlg::MouseOn()
{
    if (!m_bMouseOn)
    {
        ::ShowCursor(TRUE);
        m_bMouseOn = true;
        if (m_pNavPanelCtl != NULL)
        {  // can be called very early
            this->InvalidateRect(m_pNavPanelCtl->PanelRect(), FALSE);
        }
    }
}

void CMainDlg::InitParametersForNewImage()
{
    if (!m_bKeepParams)
    {
        ResetParamsToDefault();
    }
    else if (!(m_bUserZoom || IsAdjustWindowToImage()))
    {
        m_dZoom = -1;
    }

    m_bAutoContrastSection = false;
    InitNoProcessingParams(*m_pImageProcParams2);
    m_eProcessingFlags2 = PFLAG_HighQualityResampling;

    if (!m_bIsAnimationPlaying)
    {
        m_bInZooming = m_bTemporaryLowQ = m_bShowZoomFactor = false;
    }
}

void CMainDlg::ExchangeProcessingParams()
{
    bool bOldAutoContrastSection = m_bAutoContrastSection;
    CImageProcessingParams tempParams = *m_pImageProcParams;
    EProcessingFlags tempFlags = CreateDefaultProcessingFlags();
    *m_pImageProcParams = *m_pImageProcParams2;
    InitFromProcessingFlags(m_eProcessingFlags2, m_bHQResampling,
                            m_bAutoContrast, m_bAutoContrastSection, m_bLDC,
                            m_bLandscapeMode);
    *m_pImageProcParams2 = tempParams;
    m_eProcessingFlags2 = tempFlags;
    m_bAutoContrastSection =
        bOldAutoContrastSection;  // this flag cannot be exchanged this way
    this->Invalidate(FALSE);
}

void CMainDlg::AfterNewImageLoaded(bool bSynchronize,
                                   bool bAfterStartup,
                                   bool noAdjustWindow)
{
    UpdateWindowTitle();
    InvalidateHelpDlg();
    m_pDirectoryWatcher->SetCurrentFile(CurrentFileName(false));
    if (!m_bIsAnimationPlaying)
    {
        m_pNavPanelCtl->HideNavPanelTemporary();
    }
    m_pPanelMgr->AfterNewImageLoaded();
    m_pCropCtl->AbortCropping();
    if (m_pCurrentImage != NULL)
    {
        m_pCropCtl->SetImageSize(
            m_pCurrentImage->OrigSize());  // inform CropCtl of the image size
                                           // for CropImageAR
    }
    m_pPrintImage->ClearOffsets();
    if (bSynchronize)
    {
        // after loading an image, the per image processing parameters must be
        // synchronized with the current processing parameters
        bool bLastWasSpecialProcessing = m_bCurrentImageIsSpecialProcessing;
        m_bCurrentImageInParamDB = false;
        m_bCurrentImageIsSpecialProcessing = false;
        if (m_pCurrentImage != NULL)
        {
            m_dCurrentInitialLightenShadows =
                m_pCurrentImage->GetInitialProcessParams().LightenShadows;
            m_bCurrentImageInParamDB = m_pCurrentImage->IsInParamDB();
            m_bCurrentImageIsSpecialProcessing =
                m_pCurrentImage->GetLightenShadowFactor() != 1.0f;
            if (!m_bKeepParams)
            {
                m_bHQResampling =
                    GetProcessingFlag(m_pCurrentImage->GetInitialProcessFlags(),
                                      PFLAG_HighQualityResampling);
                m_bAutoContrast =
                    GetProcessingFlag(m_pCurrentImage->GetInitialProcessFlags(),
                                      PFLAG_AutoContrast);
                m_bLDC = GetProcessingFlag(
                    m_pCurrentImage->GetInitialProcessFlags(), PFLAG_LDC);

                m_nRotation = m_pCurrentImage->GetInitialRotation();
                m_dZoom = m_pCurrentImage->GetInititialZoom();
                m_offsets = m_pCurrentImage->GetInitialOffsets();

                if (m_pCurrentImage->HasZoomStoredInParamDB())
                {
                    m_bUserZoom = m_bUserPan = true;
                }

                *m_pImageProcParams =
                    m_pCurrentImage->GetInitialProcessParams();
            }
            else if (m_bCurrentImageIsSpecialProcessing && m_bKeepParams)
            {
                // set this factor, no matter if we keep parameters
                m_pImageProcParams->LightenShadows =
                    m_pCurrentImage->GetInitialProcessParams().LightenShadows;
            }
            else if (bLastWasSpecialProcessing && m_bKeepParams)
            {
                // take kept value when last was special processing as the
                // special processing value is not usable
                m_pImageProcParams->LightenShadows =
                    m_pImageProcParamsKept->LightenShadows;
            }
            if (m_bKeepParams)
            {
                m_nRotation =
                    (m_pCurrentImage->GetInitialRotation() + m_nUserRotation) %
                    360;
            }
        }
        if (!bAfterStartup && !m_bIsAnimationPlaying && !noAdjustWindow)
        {
            AdjustWindowToImage(false);
        }
    }
}

bool CMainDlg::IsAdjustWindowToImage()
{
    return !m_bFullScreenMode && !::IsZoomed(m_hWnd) && m_bAutoFitWndToImage;
}

bool CMainDlg::IsImageExactlyFittingWindow()
{
    return (m_pCurrentImage != NULL) &&
           m_pCurrentImage->DIBWidth() == m_clientRect.Width() &&
           m_pCurrentImage->DIBHeight() == m_clientRect.Height();
}

void CMainDlg::AdjustWindowToImage(bool bAfterStartup)
{
    if (IsAdjustWindowToImage() && (m_pCurrentImage != NULL || bAfterStartup))
    {
        // window size shall be adjusted to image size (at least keep aspect
        // ratio)
        double dZoom = m_dZoom;
        CRect windowRect = Helpers::GetWindowRectMatchingImageSize(
            m_hWnd, CSize(MIN_WND_WIDTH, MIN_WND_HEIGHT), HUGE_SIZE, dZoom,
            m_pCurrentImage, bAfterStartup, dZoom < 0, m_bWindowBorderless);
        CRect defaultRect = CMultiMonitorSupport::GetDefaultWindowRect();
        if (bAfterStartup && CSettingsProvider::This().ExplicitWindowRect())
        {
            windowRect = CRect(defaultRect.TopLeft(), windowRect.Size());
        }
        m_bResizeForNewImage = true;
        this->Invalidate(FALSE);
        this->SetWindowPos(HWND_TOP, windowRect.left, windowRect.top,
                           windowRect.Width(), windowRect.Height(),
                           SWP_NOZORDER | SWP_NOCOPYBITS);
        this->GetClientRect(&m_clientRect);
        m_bResizeForNewImage = false;
    }
}

void CMainDlg::CheckIfApplyAutoFitWndToImage(bool bInInitDialog)
{
    if (CSettingsProvider::This().AutoFullScreen())
    {
        if (!Helpers::CanDisplayImageWithoutResize(m_hWnd, m_pCurrentImage))
        {
            if (!bInInitDialog)
            {
                ExecuteCommand(IDM_FULL_SCREEN_MODE);
            }
            m_bFullScreenMode = true;
            m_bTemporaryLowQ = false;
            MouseOff();
        }
        else
        {
            m_bAutoFitWndToImage = true;
        }
    }
}

void CMainDlg::SaveParameters()
{
    if (m_bMovieMode)
    {
        return;
    }

    EProcessingFlags eFlags = CreateDefaultProcessingFlags(m_bKeepParams);
    CString sText = HelpersGUI::GetINIFileSaveConfirmationText(
        *m_pImageProcParams, eFlags, m_pFileList->GetNavigationMode(),
        m_pFileList->GetSorting(), m_pFileList->IsSortedAscending(),
        GetAutoZoomMode(), m_pNavPanelCtl->IsActive(), m_bShowFileName,
        m_pEXIFDisplayCtl->IsActive(), m_eTransitionEffect);

    if (IDYES == this->MessageBox(
                     sText, CNLS::GetString(L"Confirm save default parameters"),
                     MB_YESNO | MB_ICONQUESTION))
    {
        CSettingsProvider::This().SaveSettings(
            *m_pImageProcParams, eFlags, m_pFileList->GetNavigationMode(),
            m_pFileList->GetSorting(), m_pFileList->IsSortedAscending(),
            m_eAutoZoomModeWindowed, m_eAutoZoomModeFullscreen,
            m_pNavPanelCtl->IsActive(), m_bShowFileName,
            m_pEXIFDisplayCtl->IsActive(), m_eTransitionEffect);
    }
}

CRect CMainDlg::ScreenToDIB(const CSize& sizeDIB, const CRect& rect)
{
    int nOffsetX = (sizeDIB.cx - m_clientRect.Width()) / 2;
    int nOffsetY = (sizeDIB.cy - m_clientRect.Height()) / 2;

    CRect rectDIB = CRect(rect.left + nOffsetX, rect.top + nOffsetY,
                          rect.right + nOffsetX, rect.bottom + nOffsetY);

    CRect rectClipped;
    rectClipped.IntersectRect(rectDIB, CRect(0, 0, sizeDIB.cx, sizeDIB.cy));
    return rectClipped;
}

bool CMainDlg::ScreenToImage(float& fX, float& fY)
{
    if (m_pCurrentImage == NULL)
    {
        return false;
    }
    int nOffsetX = (m_pCurrentImage->DIBWidth() - m_clientRect.Width()) / 2;
    int nOffsetY = (m_pCurrentImage->DIBHeight() - m_clientRect.Height()) / 2;

    fX += nOffsetX;
    fY += nOffsetY;

    m_pCurrentImage->DIBToOrig(fX, fY);

    return true;
}

bool CMainDlg::ImageToScreen(float& fX, float& fY)
{
    if (m_pCurrentImage == NULL)
    {
        return false;
    }
    m_pCurrentImage->OrigToDIB(fX, fY);

    int nOffsetX = (m_pCurrentImage->DIBWidth() - m_clientRect.Width()) / 2;
    int nOffsetY = (m_pCurrentImage->DIBHeight() - m_clientRect.Height()) / 2;

    fX -= nOffsetX;
    fY -= nOffsetY;

    return true;
}

/// <summary>
/// Get current filename/filepath
/// </summary>
/// <param name="bFileTitle">If true, returns only the filename part.  If false,
/// returns complete filepath</param> <returns>Returns the filename either just
/// the title or full filepath</returns>
LPCWSTR CMainDlg::CurrentFileName(bool bFileTitle)
{
    if (m_pCurrentImage != NULL && m_pCurrentImage->IsClipboardImage())
    {
        return CNLS::GetString(L"Clipboard Image");
    }

    if (m_pFileList != NULL)
    {
        return bFileTitle ? m_pFileList->CurrentFileTitle()
                          : m_pFileList->Current();
    }
    else
    {
        return NULL;
    }
}

void CMainDlg::SetCursorForMoveSection()
{
    if (!m_pCropCtl->IsCropping())
    {
        if (m_pZoomNavigatorCtl->IsPointInZoomNavigatorThumbnail(
                CPoint(m_nMouseX, m_nMouseY)) ||
            m_bDragging)
        {
            ::SetCursor(::LoadCursor(NULL, IDC_SIZEALL));
            m_bPanMouseCursorSet = true;
        }
        else if (m_bPanMouseCursorSet)
        {
            ::SetCursor(::LoadCursor(NULL, IDC_ARROW));
            m_bPanMouseCursorSet = false;
        }
    }
}

void CMainDlg::ToggleMonitor()
{
    if (CMultiMonitorSupport::IsMultiMonitorSystem() && !m_bSpanVirtualDesktop)
    {
        int nMaxMonitorIdx = ::GetSystemMetrics(SM_CMONITORS);
        if (m_nMonitor == -1)
        {
            // index unknown, search
            for (int i = 0; i < nMaxMonitorIdx; i++)
            {
                if (m_monitorRect == CMultiMonitorSupport::GetMonitorRect(i))
                {
                    m_nMonitor = i;
                    break;
                }
            }
        }
        m_dZoom = -1.0;
        this->Invalidate(FALSE);
        m_nMonitor = (m_nMonitor + 1) % nMaxMonitorIdx;
        m_monitorRect = CMultiMonitorSupport::GetMonitorRect(m_nMonitor);
        SetWindowPos(HWND_TOP, &m_monitorRect, SWP_NOZORDER);
        this->GetClientRect(&m_clientRect);
    }
}

CRect CMainDlg::GetZoomTextRect(CRect imageProcessingArea)
{
    int nZoomTextRectBottomOffset =
        (m_clientRect.Width() < HelpersGUI::ScaleToScreen(800))
            ? 25
            : ZOOM_TEXT_RECT_OFFSET;
    int nStartX =
        imageProcessingArea.right -
        HelpersGUI::ScaleToScreen(ZOOM_TEXT_RECT_WIDTH + ZOOM_TEXT_RECT_OFFSET);
    if (m_pImageProcPanelCtl->IsVisible())
    {
        nStartX = max(nStartX,
                      m_pImageProcPanelCtl->GetUnsharpMaskButtonRect().right);
    }
    int nEndX = nStartX + HelpersGUI::ScaleToScreen(ZOOM_TEXT_RECT_WIDTH);
    if (m_pImageProcPanelCtl->IsVisible())
    {
        nEndX = min(nEndX, imageProcessingArea.right - 2);
    }
    return CRect(nStartX,
                 imageProcessingArea.bottom -
                     HelpersGUI::ScaleToScreen(ZOOM_TEXT_RECT_HEIGHT +
                                               nZoomTextRectBottomOffset),
                 nEndX,
                 imageProcessingArea.bottom -
                     HelpersGUI::ScaleToScreen(nZoomTextRectBottomOffset));
}

void CMainDlg::EditINIFile(bool bGlobalINI)
{
    LPCWSTR sINIFileName =
        bGlobalINI ? CSettingsProvider::This().GetGlobalINIFileName()
                   : CSettingsProvider::This().GetUserINIFileName();
    if (!bGlobalINI)
    {
        if (!CSettingsProvider::This().ExistsUserINI())
        {
            // No user INI file, ask if global INI shall be copied
            if (IDYES ==
                ::MessageBox(
                    m_hWnd,
                    CNLS::GetString(L"No user INI file exists yet. Create user "
                                    L"INI file from INI file template?"),
                    JPEGVIEW_TITLE, MB_YESNO | MB_ICONQUESTION))
            {
                CSettingsProvider::This().CopyUserINIFromTemplate();
            }
            else
            {
                return;
            }
        }
    }

    Helpers::EIniEditor iniEditor = CSettingsProvider::This().IniEditor();
    CString command;
    LPCWSTR argument;
    if (iniEditor == Helpers::INI_Notepad)
    {
        command = L"notepad.exe";
        argument = sINIFileName;
    }
    else if (iniEditor == Helpers::INI_System)
    {
        command = sINIFileName;
        argument = NULL;
    }
    else
    {
        command = CSettingsProvider::This().CustomIniEditor();
        command.Replace(L"%exepath%", CSettingsProvider::This().GetEXEPath());
        argument = sINIFileName;
    }
    ::ShellExecute(m_hWnd, L"open", command, argument, NULL, SW_SHOW);
}

void CMainDlg::UpdateWindowTitle()
{
    bool bShowFullPathInTitle = CSettingsProvider::This().ShowFullPathInTitle();
    LPCWSTR sCurrentFileName = CurrentFileName(!bShowFullPathInTitle);

    if (sCurrentFileName == NULL || m_pCurrentImage == NULL)
    {
        this->SetWindowText(JPEGVIEW_TITLE);
    }
    else
    {
        CString sWindowText = sCurrentFileName;
        sWindowText += Helpers::GetMultiframeIndex(m_pCurrentImage);
        if (CSettingsProvider::This().ShowEXIFDateInTitle())
        {
            CEXIFReader* pEXIF = m_pCurrentImage->GetEXIFReader();
            CRawMetadata* pRawMetadata = m_pCurrentImage->GetRawMetadata();
            if (pEXIF != NULL && pEXIF->GetAcquisitionTime().wYear > 1600)
            {
                sWindowText += " - " + Helpers::SystemTimeToString(
                                           pEXIF->GetAcquisitionTime());
            }
            else if (pRawMetadata != NULL &&
                     pRawMetadata->GetAcquisitionTime().wYear > 1985)
            {
                sWindowText += " - " + Helpers::SystemTimeToString(
                                           pRawMetadata->GetAcquisitionTime());
            }
        }
        sWindowText += L" - " + CString(JPEGVIEW_TITLE);
        this->SetWindowText(sWindowText);
    }
}

bool CMainDlg::PrepareForModalPanel()
{
    m_pImageProcPanelCtl->SetVisible(false);
    bool bOldShowNavPanel = m_pNavPanelCtl->IsActive();
    m_pNavPanelCtl->SetActive(false);
    StopSlideShowTimer();
    StopMovieMode();
    StopAnimation();
    return bOldShowNavPanel;
}

int CMainDlg::TrackPopupMenu(CPoint pos, HMENU hMenu)
{
    m_bInTrackPopupMenu = true;
    int nMenuCmd = ::TrackPopupMenu(
        hMenu, TPM_LEFTALIGN | TPM_RIGHTBUTTON | TPM_NONOTIFY | TPM_RETURNCMD,
        pos.x, pos.y, 0, this->m_hWnd, NULL);
    m_bInTrackPopupMenu = false;
    return nMenuCmd;
}

int CMainDlg::GetLoadErrorAfterOpenFile()
{
    if (m_pCurrentImage == NULL)
    {
        if (CurrentFileName(false) == NULL)
        {
            if (m_pFileList->IsSlideShowList())
            {
                return HelpersGUI::FileLoad_SlideShowListInvalid;
            }
            return HelpersGUI::FileLoad_NoFilesInDirectory;
        }
        return HelpersGUI::FileLoad_LoadError;
    }
    return HelpersGUI::FileLoad_Ok;
}

void CMainDlg::PrefetchDIB(const CRect& clientRect)
{
    if (m_pCurrentImage == NULL)
    {
        return;
    }

    Helpers::EAutoZoomMode eAutoZoom = Helpers::EffectiveAutoZoomMode(
        GetAutoZoomMode(), m_pCurrentImage->IsVectorImage());
    CSize newSize = Helpers::GetVirtualImageSize(
        m_pCurrentImage->OrigSize(), clientRect.Size(), eAutoZoom, m_dZoom,
        m_pCurrentImage->MaxVirtualDimension());
    CSize clippedSize(min(clientRect.Width(), newSize.cx),
                      min(clientRect.Height(), newSize.cy));
    CPoint offsetsInImage = m_pCurrentImage->ConvertOffset(
        newSize, clippedSize,
        Helpers::LimitOffsets(m_offsets, clientRect.Size(), newSize));
    m_pCurrentImage->GetDIB(newSize, clippedSize, offsetsInImage,
                            *m_pImageProcParams,
                            CreateDefaultProcessingFlags());
}

double CMainDlg::GetZoomMultiplier(CJPEGImage* pImage, const CRect& clientRect)
{
    double dZoomToFit;
    Helpers::GetImageRect(pImage->OrigWidth(), pImage->OrigHeight(),
                          clientRect.Width(), clientRect.Height(), true, false,
                          false, dZoomToFit);
    // Zoom multiplier (zoom step) should be around 1.1 but reach the value 1.0
    // after an integral number of zooming steps
    int n = Helpers::RoundToInt(log(1 / dZoomToFit) / log(1.1));
    return (n == 0) ? 1.1 : exp(log(1 / dZoomToFit) / n);
}

EProcessingFlags CMainDlg::CreateDefaultProcessingFlags(bool bKeepParams)
{
    return CreateProcessingFlags(m_bHQResampling, m_bAutoContrast,
                                 m_bAutoContrastSection, m_bLDC, bKeepParams,
                                 m_bLandscapeMode);
}

bool CMainDlg::HandleMouseButtonByKeymap(int nMouseButtonCode,
                                         bool bExecuteCommand)
{
    if (m_pPanelMgr->IsModalPanelShown())
    {
        return false;
    }
    bool bAlt = (::GetKeyState(VK_MENU) & 0x8000) != 0;
    bool bCtrl = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
    bool bShift = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
    int nCommand =
        m_pKeyMap->GetCommandIdForKey(nMouseButtonCode, bAlt, bCtrl, bShift);
    if (nCommand > 0)
    {
        if (bExecuteCommand)
        {
            ExecuteCommand(nCommand);
        }
        return true;
    }
    return false;
}

bool CMainDlg::UseSlideShowTransitionEffect()
{
    return m_bFullScreenMode && m_nCurrentTimeout >= 1000 &&
           m_eTransitionEffect != Helpers::TE_None;
}

static void RenderTransitionBlend(CDC& paintDC,
                                  CDC& memDC,
                                  int nW,
                                  int nH,
                                  int nStep,
                                  int nSteps,
                                  float fAlphaStep)
{
    if (nStep == nSteps)
    {
        paintDC.BitBlt(0, 0, nW, nH, memDC, 0, 0, SRCCOPY);
        return;
    }
    BLENDFUNCTION blendFunc{};
    blendFunc.BlendOp = AC_SRC_OVER;
    blendFunc.AlphaFormat = 0;
    float fFactor = (float)nStep / nSteps;
    blendFunc.SourceConstantAlpha = (BYTE)min(
        255, (int)((fFactor * fFactor * nStep + 1) * fAlphaStep + 0.5f));
    paintDC.AlphaBlend(0, 0, nW, nH, memDC, 0, 0, nW, nH, blendFunc);
}

static void RenderTransitionSlide(CDC& paintDC,
                                  CDC& memDC,
                                  Helpers::ETransitionEffect eEffect,
                                  int nW,
                                  int nH,
                                  int nStep,
                                  int nSteps)
{
    float fFactor = (float)(nStep + 1) / (nSteps + 1);
    int nFracHeight = (int)(nH * fFactor + 0.5f);
    int nFracWidth = (int)(nW * fFactor + 0.5f);
    int nStartX = (eEffect == Helpers::TE_SlideLR)   ? nFracWidth - nW
                  : (eEffect == Helpers::TE_SlideRL) ? nW - nFracWidth
                                                     : 0;
    int nStartY = (eEffect == Helpers::TE_SlideTB)   ? nFracHeight - nH
                  : (eEffect == Helpers::TE_SlideBT) ? nH - nFracHeight
                                                     : 0;
    paintDC.BitBlt(nStartX, nStartY, nW, nH, memDC, 0, 0, SRCCOPY);
}

static void RenderTransitionRoll(CDC& paintDC,
                                 CDC& memDC,
                                 Helpers::ETransitionEffect eEffect,
                                 int nW,
                                 int nH,
                                 int nStep,
                                 int nSteps)
{
    float fFactor = (float)(nStep + 1) / (nSteps + 1);
    int nFracHeight = (int)(nH * fFactor + 0.5f);
    int nFracWidth = (int)(nW * fFactor + 0.5f);
    bool bHorizontal =
        (eEffect == Helpers::TE_RollLR || eEffect == Helpers::TE_RollRL);
    int nClipH = bHorizontal ? nH : 1 + nH / (nSteps + 1);
    int nClipW = bHorizontal ? 1 + nW / (nSteps + 1) : nW;
    int nClipX = (eEffect == Helpers::TE_RollLR)   ? nFracWidth - nClipW
                 : (eEffect == Helpers::TE_RollRL) ? nW - nFracWidth
                                                   : 0;
    int nClipY = (eEffect == Helpers::TE_RollTB)   ? nFracHeight - nClipH
                 : (eEffect == Helpers::TE_RollBT) ? nH - nFracHeight
                                                   : 0;
    CRgn region;
    region.CreateRectRgn(nClipX, nClipY, nClipX + nClipW, nClipY + nClipH);
    paintDC.SelectClipRgn(region);
    paintDC.BitBlt(0, 0, nW, nH, memDC, 0, 0, SRCCOPY);
}

static void RenderTransitionScroll(CDC& paintDC,
                                   CDC& memDC,
                                   Helpers::ETransitionEffect eEffect,
                                   int nW,
                                   int nH,
                                   int nStep,
                                   int nSteps)
{
    float fFactorLast = (float)nStep / (nSteps + 1);
    float fFactor = (float)(nStep + 1) / (nSteps + 1);
    int nScrollW = 0, nScrollH = 0;
    int nStartX = 0, nStartY = 0;
    int nStartClipX = 0, nStartClipY = 0, nEndClipX = nW, nEndClipY = nH;
    if (eEffect == Helpers::TE_ScrollLR)
    {
        nScrollW = (int)(nW * fFactor + 0.5f) - (int)(nW * fFactorLast + 0.5f);
        nStartX = (int)(nW * fFactor + 0.5f) - nW;
        nEndClipX = nScrollW;
    }
    else if (eEffect == Helpers::TE_ScrollRL)
    {
        nScrollW =
            -((int)(nW * fFactor + 0.5f) - (int)(nW * fFactorLast + 0.5f));
        nStartX = nW - (int)(nW * fFactor + 0.5f);
        nStartClipX = nW + nScrollW;
    }
    else if (eEffect == Helpers::TE_ScrollTB)
    {
        nScrollH = (int)(nH * fFactor + 0.5f) - (int)(nH * fFactorLast + 0.5f);
        nStartY = (int)(nH * fFactor + 0.5f) - nH;
        nEndClipY = nScrollH;
    }
    else
    {
        nScrollH =
            -((int)(nH * fFactor + 0.5f) - (int)(nH * fFactorLast + 0.5f));
        nStartY = nH - (int)(nH * fFactor + 0.5f);
        nStartClipY = nH + nScrollH;
    }

    paintDC.SelectClipRgn(NULL);
    paintDC.BitBlt(nScrollW, nScrollH, nW, nH, paintDC, 0, 0, SRCCOPY);

    CRgn region;
    region.CreateRectRgn(nStartClipX, nStartClipY, nEndClipX, nEndClipY);
    paintDC.SelectClipRgn(region);
    paintDC.BitBlt(nStartX, nStartY, nW, nH, memDC, 0, 0, SRCCOPY);
}

static void RenderTransitionFrame(CDC& paintDC,
                                  CDC& memDC,
                                  Helpers::ETransitionEffect eEffect,
                                  int nW,
                                  int nH,
                                  int nStep,
                                  int nSteps,
                                  float fAlphaStep)
{
    if (eEffect == Helpers::TE_Blend)
    {
        RenderTransitionBlend(paintDC, memDC, nW, nH, nStep, nSteps,
                              fAlphaStep);
    }
    else if (eEffect >= Helpers::TE_SlideRL && eEffect <= Helpers::TE_SlideBT)
    {
        RenderTransitionSlide(paintDC, memDC, eEffect, nW, nH, nStep, nSteps);
    }
    else if (eEffect >= Helpers::TE_RollRL && eEffect <= Helpers::TE_RollBT)
    {
        RenderTransitionRoll(paintDC, memDC, eEffect, nW, nH, nStep, nSteps);
    }
    else if (eEffect >= Helpers::TE_ScrollRL && eEffect <= Helpers::TE_ScrollBT)
    {
        RenderTransitionScroll(paintDC, memDC, eEffect, nW, nH, nStep, nSteps);
    }
}

void CMainDlg::AnimateTransition()
{
    int nFrameTimeMs = (m_eTransitionEffect >= Helpers::TE_RollRL &&
                        m_eTransitionEffect <= Helpers::TE_ScrollBT)
                           ? 10
                           : 20;

    // paint to memory DC
    int nW = m_clientRect.Width(), nH = m_clientRect.Height();
    CClientDC paintDC(m_hWnd);
    CDC memDC;
    memDC.CreateCompatibleDC(paintDC);
    CBitmap memDCBitmap;
    memDCBitmap.CreateCompatibleBitmap(paintDC, nW, nH);
    HBITMAP hOldBmp = memDC.SelectBitmap(memDCBitmap);
    PaintToDC(memDC);

    int nSteps = max(1, (m_nTransitionTime + 20) / nFrameTimeMs);
    float fAlphaStep = 255.0f / nSteps;

    DWORD lastTime = ::GetTickCount();
    for (int i = 0; i <= nSteps; i++)
    {
        RenderTransitionFrame(paintDC, memDC, m_eTransitionEffect, nW, nH, i,
                              nSteps, fAlphaStep);

        DWORD time = ::GetTickCount();
        if (time - lastTime < (DWORD)nFrameTimeMs)
        {
            ::Sleep(nFrameTimeMs - (time - lastTime));
        }
        lastTime = time;

        // terminate if a key is pressed or context menu shall be shown
        MSG msg;
        if (::PeekMessage(&msg, m_hWnd, WM_KEYFIRST, WM_KEYLAST, PM_NOREMOVE))
        {
            break;
        }
        if (::PeekMessage(&msg, m_hWnd, WM_CONTEXTMENU, WM_CONTEXTMENU,
                          PM_NOREMOVE))
        {
            break;
        }
    }
    memDC.SelectBitmap(hOldBmp);
}

void CMainDlg::CaptureWindowStateOnClose()
{
    if (!::IsWindow(m_hWnd))
    {
        return;
    }
    WINDOWPLACEMENT wp{};
    wp.length = sizeof(WINDOWPLACEMENT);
    if (::GetWindowPlacement(m_hWnd, &wp))
    {
        m_bMaximizedOnClose = (wp.showCmd == SW_SHOWMAXIMIZED) ||
                              (wp.showCmd == SW_SHOWMINIMIZED &&
                               (wp.flags & WPF_RESTORETOMAXIMIZED) != 0);
        if (wp.showCmd == SW_SHOWNORMAL)
        {
            GetWindowRect(m_windowRectOnClose);
        }
        else
        {
            CRect normalRect(wp.rcNormalPosition);
            HMONITOR hMonitor =
                ::MonitorFromRect(&normalRect, MONITOR_DEFAULTTONEAREST);
            MONITORINFO mi{};
            mi.cbSize = sizeof(MONITORINFO);
            if (hMonitor != NULL && ::GetMonitorInfo(hMonitor, &mi))
            {
                normalRect.OffsetRect(mi.rcWork.left - mi.rcMonitor.left,
                                      mi.rcWork.top - mi.rcMonitor.top);
            }
            m_windowRectOnClose = normalRect;
        }
    }
    else
    {
        GetWindowRect(m_windowRectOnClose);
        m_bMaximizedOnClose = (::IsZoomed(m_hWnd) != FALSE);
    }
}

void CMainDlg::CleanupAndTerminate()
{
    CaptureWindowStateOnClose();
    CloseHelpDlg();
    StopMovieMode();
    StopAnimation();
    if (m_pDirectoryWatcher != NULL)
    {
        m_pDirectoryWatcher->Terminate();
    }
    if (m_pCurrentImage != NULL && m_pJPEGProvider != NULL)
    {
        m_pJPEGProvider->NotifyNotUsed(m_pCurrentImage);
    }
    m_pCurrentImage = NULL;
    delete m_pJPEGProvider;  // delete this early to properly shut down the
                             // loading threads
    m_pJPEGProvider = NULL;
    CProcessingThreadPool::This().StopAllThreads();
    EndDialog(0);
}

int CMainDlg::GetScaledAnimationFrameTimeMs(int nBaseFrameTimeMs) const
{
    int nIdx = max(0, min(ANIM_SPEED_PRESET_COUNT - 1, m_nAnimationSpeedIndex));
    double dSpeed = ANIM_SPEED_PRESETS[nIdx];
    double dScaled = (double)max(10, nBaseFrameTimeMs) / dSpeed;
    int nResult = (int)(dScaled + 0.5);
    return max(10, min(60000, nResult));
}

void CMainDlg::StartAnimation()
{
    if (m_bIsAnimationPlaying || m_pCurrentImage == NULL ||
        !m_pCurrentImage->IsAnimation() ||
        m_pCurrentImage->NumberOfFrames() <= 1)
    {
        return;
    }
    m_eProcFlagsBeforeMovie = CreateDefaultProcessingFlags(m_bKeepParams);
    m_bKeepParametersBeforeAnimation = IsKeepParams();
    if (!m_bKeepParametersBeforeAnimation)
    {
        ExecuteCommand(IDM_KEEP_PARAMETERS);
    }
    m_bAutoContrastSection = false;
    m_bAutoContrast = false;
    m_bLDC = false;
    m_bLandscapeMode = false;
    m_bIsAnimationPlaying = true;
    int nNewFrameTime =
        GetScaledAnimationFrameTimeMs(m_pCurrentImage->FrameTimeMs());
    ::SetTimer(this->m_hWnd, ANIMATION_TIMER_EVENT_ID, nNewFrameTime, NULL);
    m_pNavPanelCtl->EndNavPanelAnimation();
    m_nLastSlideShowImageTickCount = ::GetTickCount();
    m_nLastAnimationOffset = 0;
    m_nExpectedNextAnimationTickCount = ::GetTickCount() + (DWORD)nNewFrameTime;
    if (m_pAnimPanelCtl != NULL)
    {
        m_pAnimPanelCtl->OnAnimationStateChanged();
    }
}

void CMainDlg::AdjustAnimationFrameTime()
{
    // restart timer with new frame time
    ::KillTimer(this->m_hWnd, ANIMATION_TIMER_EVENT_ID);
    int nScaledFrameTime =
        GetScaledAnimationFrameTimeMs(m_pCurrentImage->FrameTimeMs());
    int nDelta = (int)(::GetTickCount() - m_nExpectedNextAnimationTickCount);
    int nMaxOffset = max(100, nScaledFrameTime);
    m_nLastAnimationOffset = max(
        -nMaxOffset,
        min(nMaxOffset, m_nLastAnimationOffset +
                            nDelta));  // prevent offset from getting too big
    int nNewFrameTime =
        max(10, nScaledFrameTime - max(0, m_nLastAnimationOffset));
    m_nExpectedNextAnimationTickCount =
        ::GetTickCount() + (DWORD)nScaledFrameTime;
    ::SetTimer(this->m_hWnd, ANIMATION_TIMER_EVENT_ID, nNewFrameTime, NULL);
}

void CMainDlg::StopAnimation()
{
    if (!m_bIsAnimationPlaying)
    {
        return;
    }
    if (IsKeepParams() != m_bKeepParametersBeforeAnimation)
    {
        ExecuteCommand(IDM_KEEP_PARAMETERS);
    }
    if (GetProcessingFlag(m_eProcFlagsBeforeMovie, PFLAG_AutoContrast))
    {
        m_bAutoContrast = true;
    }
    if (GetProcessingFlag(m_eProcFlagsBeforeMovie, PFLAG_LDC))
    {
        m_bLDC = true;
    }
    if (GetProcessingFlag(m_eProcFlagsBeforeMovie, PFLAG_LandscapeMode))
    {
        m_bLandscapeMode = true;
    }
    ::KillTimer(this->m_hWnd, ANIMATION_TIMER_EVENT_ID);
    m_bIsAnimationPlaying = false;
    if (m_pAnimPanelCtl != NULL)
    {
        m_pAnimPanelCtl->OnAnimationStateChanged();
    }
}

void CMainDlg::ToggleAnimationPlayPause()
{
    if (m_pCurrentImage == NULL || !m_pCurrentImage->IsAnimation() ||
        m_pCurrentImage->NumberOfFrames() <= 1)
    {
        return;
    }
    if (m_bIsAnimationPlaying)
    {
        StopAnimation();
    }
    else
    {
        StartAnimation();
    }
}

void CMainDlg::StepAnimationFrame(int nDelta)
{
    if (m_pCurrentImage == NULL || !m_pCurrentImage->IsAnimation() ||
        m_pCurrentImage->NumberOfFrames() <= 1)
    {
        return;
    }
    SeekAnimationFrame(m_pCurrentImage->FrameIndex() + nDelta);
}

void CMainDlg::SeekAnimationFrame(int nTargetFrame)
{
    if (m_pCurrentImage == NULL || !m_pCurrentImage->IsAnimation() ||
        m_pCurrentImage->NumberOfFrames() <= 1 || m_pFileList == NULL ||
        m_pFileList->Current() == NULL || m_pJPEGProvider == NULL)
    {
        return;
    }

    int nTotalFrames = m_pCurrentImage->NumberOfFrames();
    nTargetFrame =
        ((nTargetFrame % nTotalFrames) + nTotalFrames) % nTotalFrames;

    if (m_bIsAnimationPlaying)
    {
        StopAnimation();
    }

    if (nTargetFrame == m_pCurrentImage->FrameIndex())
    {
        if (m_pAnimPanelCtl != NULL)
        {
            m_pAnimPanelCtl->OnAnimationStateChanged();
        }
        return;
    }

    m_pCropCtl->CancelCropping();

    // Preserve current zoom, pan, rotation, and image processing parameters
    CProcessParams procParams;
    CreateProcessParams(false, procParams);
    procParams.ProcFlags =
        SetProcessingFlag(procParams.ProcFlags, PFLAG_KeepParams, true);

    m_pJPEGProvider->NotifyNotUsed(m_pCurrentImage);
    m_pCurrentImage = NULL;

    m_pCurrentImage = m_pJPEGProvider->RequestImage(
        m_pFileList, CJPEGProvider::NONE, m_pFileList->Current(), nTargetFrame,
        procParams, m_bOutOfMemoryLastImage, m_bExceptionErrorLastImage);
    m_nLastLoadError = (m_pCurrentImage == NULL)
                           ? HelpersGUI::FileLoad_LoadError
                           : HelpersGUI::FileLoad_Ok;

    if (m_pCurrentImage != NULL)
    {
        m_pCropCtl->SetImageSize(m_pCurrentImage->OrigSize());
    }

    UpdateWindowTitle();
    InvalidateHelpDlg();
    if (m_pAnimPanelCtl != NULL)
    {
        m_pAnimPanelCtl->AfterNewImageLoaded();
    }
    this->Invalidate(FALSE);
    this->UpdateWindow();
}

void CMainDlg::SetAnimationSpeedIndex(int nSpeedIndex)
{
    if (m_pCurrentImage == NULL || !m_pCurrentImage->IsAnimation() ||
        m_pCurrentImage->NumberOfFrames() <= 1)
    {
        return;
    }
    int nClamped = max(0, min(ANIM_SPEED_PRESET_COUNT - 1, nSpeedIndex));
    if (nClamped == m_nAnimationSpeedIndex)
    {
        return;
    }
    m_nAnimationSpeedIndex = nClamped;
    if (m_bIsAnimationPlaying)
    {
        ::KillTimer(this->m_hWnd, ANIMATION_TIMER_EVENT_ID);
        int nNewFrameTime =
            GetScaledAnimationFrameTimeMs(m_pCurrentImage->FrameTimeMs());
        m_nLastAnimationOffset = 0;
        m_nExpectedNextAnimationTickCount =
            ::GetTickCount() + (DWORD)nNewFrameTime;
        ::SetTimer(this->m_hWnd, ANIMATION_TIMER_EVENT_ID, nNewFrameTime, NULL);
    }
    if (m_pAnimPanelCtl != NULL)
    {
        m_pAnimPanelCtl->OnAnimationStateChanged();
    }
}

void CMainDlg::AdjustAnimationSpeed(int nDelta)
{
    SetAnimationSpeedIndex(m_nAnimationSpeedIndex + nDelta);
}

void CMainDlg::ResetAnimationSpeed()
{
    SetAnimationSpeedIndex(ANIM_DEFAULT_SPEED_INDEX);
}

LPCWSTR CMainDlg::GetAnimationSpeedLabel() const
{
    int nIdx = max(0, min(ANIM_SPEED_PRESET_COUNT - 1, m_nAnimationSpeedIndex));
    return ANIM_SPEED_LABELS[nIdx];
}

bool CMainDlg::IsAnimationDefaultSpeed() const
{
    return m_nAnimationSpeedIndex == ANIM_DEFAULT_SPEED_INDEX;
}

void CMainDlg::ToggleAlwaysOnTop()
{
    // toggle the member variable and call the SetWindowPos to set
    m_bAlwaysOnTop = !m_bAlwaysOnTop;

    // SetWindowPos -
    // https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwindowpos
    this->SetWindowPos(
        m_bAlwaysOnTop ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE  // causes SetWindowPos to ignore the parameters
                                 // for top/left/width/height
    );
}
