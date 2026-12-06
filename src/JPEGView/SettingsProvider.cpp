#include "stdafx.h"
#include "SettingsProvider.h"
#include "NLS.h"
#include <float.h>
#include <shlobj.h>
#include <algorithm>

static const WCHAR* DEFAULT_INI_FILE_NAME = L"JPEGView.ini";
static const WCHAR* SECTION_NAME = L"JPEGView";

static float COLOR_CORR_DEFAULT_FACTORS[6] = {0.2f, 0.1f, 0.3f,
                                              0.3f, 0.3f, 0.15f};

static CString ParseCommandLineForIniName(LPCWSTR sCommandLine)
{
    if (sCommandLine == NULL)
    {
        return CString();
    }
    LPCWSTR iniFile = Helpers::stristr(sCommandLine, L"/ini");
    if (iniFile == NULL)
    {
        return CString();
    }
    iniFile += wcslen(L"/ini");
    if (*iniFile == 0)
    {
        return CString();
    }
    iniFile++;
    LPCWSTR posSpace = wcschr(iniFile, L' ');
    CString iniFileName = (posSpace == NULL)
                              ? CString(iniFile)
                              : CString(iniFile, (int)(posSpace - iniFile));
    return iniFileName;
}

static CString ExtractEXEPathFromCommandLine(LPWSTR pCmdLine,
                                             LPWSTR& pRemainder)
{
    LPWSTR pStart = pCmdLine;
    WCHAR stopChar = L' ';
    if (pCmdLine[0] == L'"')
    {
        pStart++;
        stopChar = L'"';
    }
    LPWSTR pEnd = pStart;
    int nLastIdx = -1;
    int nIdx = 0;
    while (*pEnd != stopChar && *pEnd != 0)
    {
        if (*pEnd == L'\\')
        {
            nLastIdx = nIdx;
        }
        pEnd++;
        nIdx++;
    }
    pRemainder = pEnd;
    if (nIdx > 0 && nLastIdx > 0)
    {
        return CString(pStart, nLastIdx + 1);
    }
    return L".\\";
}

static CString GetKnownFolderPath(int csidl)
{
    WCHAR szFolderBuffer[MAX_PATH] = {};
    if (SUCCEEDED(::SHGetFolderPath(NULL, csidl, NULL, SHGFP_TYPE_CURRENT,
                                    szFolderBuffer)))
    {
        return CString(szFolderBuffer);
    }
    return CString();
}

static Helpers::CPUType ParseCPUType(const CString& sCPU)
{
#if !defined(_M_AMD64) && !defined(_M_X64) && !defined(_M_IX86)
    // Non-x86 architectures (ARM32/ARM64) do not support x86 MMX/SSE/AVX2
    // paths even if a migrated INI file specifies them.
    (void)sCPU;
    return Helpers::CPU_Generic;
#else
    if (sCPU.CompareNoCase(L"Generic") == 0)
    {
        return Helpers::CPU_Generic;
    }
    if (sCPU.CompareNoCase(L"MMX") == 0)
    {
        return Helpers::CPU_MMX;
    }
    if (sCPU.CompareNoCase(L"SSE") == 0)
    {
        return Helpers::CPU_SSE;
    }
    if (sCPU.CompareNoCase(L"AVX2") == 0)
    {
        return Helpers::CPU_AVX2;
    }
    return Helpers::ProbeCPU();
#endif
}

static EFilterType ParseDownsamplingFilter(const CString& sDownSampling)
{
    if (sDownSampling.CompareNoCase(L"NoAliasing") == 0)
    {
        return Filter_Downsampling_No_Aliasing;
    }
    if (sDownSampling.CompareNoCase(L"Narrow") == 0)
    {
        return Filter_Downsampling_Narrow;
    }
    return Filter_Downsampling_Best_Quality;
}

static Helpers::EDeleteConfirmation ParseDeleteConfirmation(
    const CString& sDeleteConfirmation)
{
    if (sDeleteConfirmation.CompareNoCase(L"OnlyWhenNoRecycleBin") == 0)
    {
        return Helpers::DC_OnlyWhenNoRecycleBin;
    }
    if (sDeleteConfirmation.CompareNoCase(L"Never") == 0)
    {
        return Helpers::DC_Never;
    }
    return Helpers::DC_Always;
}

static Helpers::EIniEditor ParseIniEditor(const CString& sIniEditor)
{
    if (sIniEditor.CompareNoCase(L"notepad") == 0)
    {
        return Helpers::INI_Notepad;
    }
    if (sIniEditor.CompareNoCase(L"system") == 0)
    {
        return Helpers::INI_System;
    }
    return Helpers::INI_Custom;
}

static Helpers::EDarkMode ParseDarkMode(const CString& sDarkMode)
{
    if (sDarkMode.CompareNoCase(L"true") == 0)
    {
        return Helpers::DM_Dark;
    }
    if (sDarkMode.CompareNoCase(L"false") == 0)
    {
        return Helpers::DM_Light;
    }
    return Helpers::DM_Auto;
}

static Helpers::EMeasureUnits ParseMeasureUnit(const CString& sUnit)
{
    if (sUnit.CompareNoCase(L"auto") == 0)
    {
        WCHAR buffer[2] = {};
        if (::GetLocaleInfo(LOCALE_USER_DEFAULT, LOCALE_IMEASURE, buffer,
                            _countof(buffer)) > 0)
        {
            return (buffer[0] == L'1') ? Helpers::MU_English
                                       : Helpers::MU_Metric;
        }
        return Helpers::MU_Metric;
    }
    if (sUnit.CompareNoCase(L"english") == 0)
    {
        return Helpers::MU_English;
    }
    return Helpers::MU_Metric;
}

static CString ExpandWallpaperPath(const CString& sRawPath)
{
    CString sResult = sRawPath;
    if (sResult == L"%temp%")
    {
        WCHAR tempPath[MAX_PATH];
        tempPath[0] = 0;
        ::GetTempPath(MAX_PATH, tempPath);
        sResult = tempPath;
    }
    else
    {
        DWORD nRequired = ::ExpandEnvironmentStrings(sResult, NULL, 0);
        if (nRequired > 0)
        {
            CString sExpanded;
            LPWSTR pBuf = sExpanded.GetBuffer(nRequired);
            DWORD nWritten =
                ::ExpandEnvironmentStrings(sResult, pBuf, nRequired);
            if (nWritten > 0 && nWritten <= nRequired)
            {
                sExpanded.ReleaseBuffer();
                sResult = sExpanded;
            }
            else
            {
                sExpanded.ReleaseBuffer(0);
            }
        }
    }
    sResult.TrimRight(L"\\/");
    return sResult;
}

CSettingsProvider& CSettingsProvider::This()
{
    static CSettingsProvider* pInstance = new CSettingsProvider();
    return *pInstance;
}

float* CSettingsProvider::ColorCorrectionAmounts()
{
    return (m_fColorCorrections[0] < 0) ? COLOR_CORR_DEFAULT_FACTORS
                                        : m_fColorCorrections;
}

CSettingsProvider::CSettingsProvider(void)
{
    InitINIPaths();
    ReadWriteableINISettings();
    LoadDisplayAndWindowSettings();
    LoadImageProcessingSettings();
    LoadNavigationAndFileSettings();
    LoadSlideshowAndPrintSettings();
    LoadUserAndOpenWithCommands();
}

void CSettingsProvider::InitINIPaths()
{
    // parse command line to find the process startup path
    LPWSTR pRemainder = NULL;
    m_sEXEPath = ExtractEXEPathFromCommandLine(::GetCommandLine(), pRemainder);

    // Check if a custom INI file name is specified on the command line
    m_sIniFileTitle = DEFAULT_INI_FILE_NAME;
    CString customIniFileName = ParseCommandLineForIniName(pRemainder);
    if (!customIniFileName.IsEmpty() &&
        customIniFileName.FindOneOf(L"/\\") == -1)
    {
        if (customIniFileName.GetLength() < 4 ||
            customIniFileName.Right(4) != L".ini")
        {
            customIniFileName = customIniFileName + L".ini";
        }
        m_sIniFileTitle = customIniFileName;
    }

    // Global INI file (at EXE location)
    m_sIniNameGlobal =
        m_sEXEPath + m_sIniFileTitle;  // use current dir as startup path
    if (!customIniFileName.IsEmpty() &&
        ::GetFileAttributes(m_sIniNameGlobal) == INVALID_FILE_ATTRIBUTES)
    {
        m_sIniNameGlobal = m_sEXEPath + DEFAULT_INI_FILE_NAME;
    }

    // Read if the user INI file shall be used
    m_bUserINIExists = false;
    m_pIniGlobalSectionBuffer = NULL;
    m_pIniUserSectionBuffer = NULL;
    m_pGlobalKeys = NULL;
    m_pUserKeys = NULL;
    m_sIniNameUser = m_sIniNameGlobal;
    m_bStoreToEXEPath = GetBool(L"StoreToEXEPath", false);

    if (!m_bStoreToEXEPath)
    {
        // User INI file
        m_sIniNameUser =
            CString(Helpers::JPEGViewAppDataPath()) + m_sIniFileTitle;
        m_bUserINIExists =
            (::GetFileAttributes(m_sIniNameUser) != INVALID_FILE_ATTRIBUTES);
    }
    else
    {
        Helpers::SetJPEGViewAppDataPath(m_sEXEPath);
    }
}

void CSettingsProvider::LoadDisplayAndWindowSettings()
{
    m_bAutoFullScreen =
        GetString(L"ShowFullScreen", L"").CompareNoCase(L"auto") == 0;
    m_bShowFullScreen =
        m_bAutoFullScreen ? true : GetBool(L"ShowFullScreen", true);
    m_bShowEXIFDateInTitle = GetBool(L"ShowEXIFDateInTitle", true);
    m_bShowFullPathInTitle = GetBool(L"ShowFilePathInTitle", false);
    m_bShowHistogram = GetBool(L"ShowHistogram", false);
    m_bShowJPEGComments = GetBool(L"ShowJPEGComments", true);
    m_bShowBottomPanel = GetBool(L"ShowBottomPanel", true);
    m_bShowZoomNavigator = GetBool(L"ShowZoomNavigator", true);
    m_fBlendFactorNavPanel =
        (float)GetDouble(L"BlendFactorNavPanel", 0.5, 0.0, 1.0);
    m_fScaleFactorNavPanel =
        (float)GetDouble(L"ScaleFactorNavPanel", 1.0, 0.8, 2.5);

    m_bSingleInstance = GetBool(L"SingleInstance", false);
    m_bSingleFullScreenInstance = GetBool(L"SingleFullScreenInstance", true);
    m_bFlashWindowAlert = GetBool(L"FlashWindowAlert", true);
    m_bBeepSoundAlert = GetBool(L"BeepSoundAlert",
                                false);  // don't make it default on... too much
                                         // sound feedback is pretty annoying
    m_bWindowBorderlessOnStartup = GetBool(L"WindowBorderlessOnStartup", false);
    m_bWindowAlwaysOnTopOnStartup =
        GetBool(L"WindowAlwaysOnTopOnStartup", false);
    m_eDarkMode = ParseDarkMode(GetString(L"DarkMode", L"auto"));
    m_nDisplayMonitor = GetInt(L"DisplayMonitor", -1, -1, 16);

    m_defaultWindowRect = GetRect(L"DefaultWindowRect", CRect(0, 0, 0, 0));
    m_stickyWindowRect = GetRect(L"StickyWindowRect", CRect(0, 0, 0, 0));
    m_bStickyWindowMaximized = GetBool(L"StickyWindowMaximized", false);
    m_bDefaultMaximized = false;
    m_bDefaultWndToImage = false;
    m_bStickyWindowSize = false;
    m_bExplicitWindowRect = false;
    if (m_defaultWindowRect.IsRectEmpty())
    {
        CString sAuto = GetString(L"DefaultWindowRect", L"");
        if (sAuto.CompareNoCase(L"max") == 0)
        {
            m_bDefaultMaximized = true;
        }
        else if (sAuto.CompareNoCase(L"image") == 0)
        {
            m_bDefaultWndToImage = true;
        }
        else if (sAuto.CompareNoCase(L"sticky") == 0)
        {
            m_bStickyWindowSize = true;
            m_bExplicitWindowRect = !m_stickyWindowRect.IsRectEmpty();
        }
    }
    else
    {
        m_bExplicitWindowRect = true;
    }

    m_colorBackground = GetColor(L"BackgroundColor", 0);
    m_colorGUI = GetColor(L"GUIColor", RGB(243, 242, 231));
    m_colorHighlight = GetColor(L"HighlightColor", RGB(255, 205, 0));
    m_colorSelected = GetColor(L"SelectionColor", RGB(255, 205, 0));
    m_colorSlider = GetColor(L"SliderColor", RGB(255, 0, 80));
    m_colorFileName = GetColor(L"FileNameColor", m_colorGUI);
    m_colorTransparency = GetColor(L"TransparencyColor", m_colorBackground);

    m_defaultGUIFont = GetString(L"DefaultGUIFont", L"Default");
    m_fileNameFont = GetString(L"FileNameFont", L"Default");

    m_minimalWindowSize = GetSize(L"MinimalWindowSize", CSize(320, 240));
    m_minimalDisplayTime = GetInt(L"MinimalDisplayTime", 0, 0, 1000);
}

CString CSettingsProvider::GetFolderPatternSetting(
    LPCWSTR sKey,
    const CString& sMyDocumentsFolder,
    const CString& sMyPicturesFolder)
{
    CString sPattern = GetString(sKey, L"");
    sPattern.Replace(L"%mydocuments%", sMyDocumentsFolder);
    sPattern.Replace(L"%mypictures%", sMyPicturesFolder);
    return sPattern;
}

void CSettingsProvider::LoadImageProcessingSettings()
{
    m_eCPUAlgorithm = ParseCPUType(GetString(L"CPUType", L"AutoDetect"));
    m_nNumCores = GetInt(L"CPUCoresUsed", 0, 0, 64);
    if (m_nNumCores == 0)
    {
        m_nNumCores = Helpers::NumCoresPerPhysicalProc();
        m_nNumCores = max(1, min(m_nNumCores, 16));
    }
    m_eDownsamplingFilter = ParseDownsamplingFilter(
        GetString(L"DownSamplingFilter", L"BestQuality"));

    m_bForceGDIPlus = GetBool(L"ForceGDIPlus", false);
    m_bAutoRotateEXIF = GetBool(L"AutoRotateEXIF", true);
    m_bUseEmbeddedColorProfiles = GetBool(L"UseEmbeddedColorProfiles", false);
    m_dAutoContrastAmount =
        GetDouble(L"AutoContrastCorrectionAmount", 0.5, 0.0, 1.0);
    m_dAutoBrightnessAmount =
        GetDouble(L"AutoBrightnessCorrectionAmount", 0.2, 0.0, 1.0);
    m_sLandscapeModeParams = GetString(
        L"LandscapeModeParams", L"-1 -1 -1 -1 0.5 1.0 0.75 0.4 -1 -1 -1");
    m_bLandscapeMode = GetBool(L"LandscapeMode", false);

    CString sUnsharpMaskParams = GetString(L"UnsharpMaskParameters", L"");
    float fRadius, fAmount, fThreshold;
    if (swscanf(sUnsharpMaskParams, L" %f %f %f ", &fRadius, &fAmount,
                &fThreshold) == 3)
    {
        m_unsharpMaskParms.Radius = fRadius;
        m_unsharpMaskParms.Amount = fAmount;
        m_unsharpMaskParms.Threshold = fThreshold;
    }
    else
    {
        m_unsharpMaskParms.Radius = 1.0;
        m_unsharpMaskParms.Amount = 1.0;
        m_unsharpMaskParms.Threshold = 4.0;
    }
    m_bRTShowGridLines = GetBool(L"RTShowGridLines", true);
    m_bRTAutoCrop = GetBool(L"RTAutoCrop", true);
    m_bRTPreserveAspectRatio = GetBool(L"RTPreserveAspectRatio", true);

    m_userCropAspectRatio = GetSize(L"UserCropAspectRatio", CSize(1, 1));
    if (m_userCropAspectRatio.cx <= 0 || m_userCropAspectRatio.cy <= 0)
    {
        m_userCropAspectRatio = CSize(1, 1);
    }
    m_DefaultFixedCropSize = GetSize(L"DefaultFixedCropSize", CSize(320, 200));

    CString sMyDocumentsFolder = GetKnownFolderPath(CSIDL_PERSONAL);
    CString sMyPicturesFolder = GetKnownFolderPath(CSIDL_MYPICTURES);
    m_sACCExclude = GetFolderPatternSetting(L"ACCExclude", sMyDocumentsFolder,
                                            sMyPicturesFolder);
    m_sACCInclude = GetFolderPatternSetting(L"ACCInclude", sMyDocumentsFolder,
                                            sMyPicturesFolder);
    m_sLDCExclude = GetFolderPatternSetting(L"LDCExclude", sMyDocumentsFolder,
                                            sMyPicturesFolder);
    m_sLDCInclude = GetFolderPatternSetting(L"LDCInclude", sMyDocumentsFolder,
                                            sMyPicturesFolder);

    CString sColorCorrections = GetString(L"ColorCorrection", L"");
    if (sColorCorrections.GetLength() > 0 &&
        swscanf(sColorCorrections, L"R: %f G: %f B: %f C: %f M: %f Y: %f",
                &m_fColorCorrections[0], &m_fColorCorrections[1],
                &m_fColorCorrections[2], &m_fColorCorrections[3],
                &m_fColorCorrections[4], &m_fColorCorrections[5]) == 6)
    {
        for (int i = 0; i < 6; i++)
        {
            m_fColorCorrections[i] =
                min(1.0f, max(0.0f, m_fColorCorrections[i]));
        }
    }
    else
    {
        for (int i = 0; i < 6; i++)
        {
            m_fColorCorrections[i] = -1;
        }
    }
}

bool CSettingsProvider::ReadSaveWithoutPromptSetting()
{
    LPCWSTR sSaveWithoutPrompt = NULL;
    if (m_bUserINIExists)
    {
        sSaveWithoutPrompt =
            ReadUserIniString(L"OverwriteOriginalFileWithoutSaveDialog");
        if (sSaveWithoutPrompt == NULL)
        {
            sSaveWithoutPrompt =
                ReadUserIniString(L"OverrideOriginalFileWithoutSaveDialog");
        }
    }
    if (sSaveWithoutPrompt == NULL)
    {
        sSaveWithoutPrompt =
            ReadGlobalIniString(L"OverwriteOriginalFileWithoutSaveDialog");
        if (sSaveWithoutPrompt == NULL)
        {
            sSaveWithoutPrompt =
                ReadGlobalIniString(L"OverrideOriginalFileWithoutSaveDialog");
        }
    }
    return sSaveWithoutPrompt != NULL &&
           _wcsicmp(sSaveWithoutPrompt, L"true") == 0;
}

void CSettingsProvider::LoadNavigationAndFileSettings()
{
    m_bNavigateMouseWheel = GetBool(L"NavigateWithMouseWheel", false);
    m_dMouseWheelZoomSpeed = GetDouble(L"MouseWheelZoomSpeed", 1.0, 0.1, 10);
    m_eDeleteConfirmation = ParseDeleteConfirmation(
        GetString(L"DeleteConfirmation", L"OnlyWhenNoRecycleBin"));

    m_nJPEGSaveQuality = GetInt(L"JPEGSaveQuality", 85, 0, 100);
    m_bPreserveJPEGQuality = GetBool(L"PreserveJPEGQuality", true);
    m_nWEBPSaveQuality = GetInt(L"WEBPSaveQuality", 85, 0, 100);
    m_nJXLQuality = GetInt(L"JXLQuality", 90, 0, 100);
    m_nJXLEffort = GetInt(L"JXLEffort", 7, 1, 10);
    m_sDefaultSaveFormat = GetString(L"DefaultSaveFormat", L"jpg");
    m_sFilesProcessedByWIC =
        GetString(L"FilesProcessedByWIC", L"*.wdp;*.mdp;*.hdp");
    m_sFileEndingsRAW =
        GetString(L"FileEndingsRAW",
                  L"*.pef;*.dng;*.crw;*.nef;*.cr2;*.mrw;*.rw2;*.orf;*.x3f;*."
                  L"arw;*.kdc;*.nrw;*.dcr;*.sr2;*.raf;*.kc2;*.erf;*.3fr;*.raw;*"
                  L".mef;*.mos;*.mdc;*.cr3");
    m_nDisplayFullSizeRAW = GetInt(L"DisplayFullSizeRAW", 0, 0, 3);
    m_bCreateParamDBEntryOnSave = GetBool(L"CreateParamDBEntryOnSave", true);
    m_bWrapAroundFolder = GetBool(L"WrapAroundFolder", true);
    m_zoomPauseFactor =
        GetInt(L"ZoomPausePercent", 100, 0, 6553500) /
        100.0;  // can't have a % larger than the MAX_IMAGE_DIMENSION %, and
                // convert to a scale factor (double/double division) only once
    m_bSaveWithoutPrompt = ReadSaveWithoutPromptSetting();
    m_bCropWithoutPromptLosslessJPEG =
        GetBool(L"CropWithoutPromptLosslessJPEG", false);
    m_bAllowFileDeletion = GetBool(L"AllowFileDeletion", true);
    m_bExchangeXButtons = GetBool(L"ExchangeXButtons", true);
    m_sCopyRenamePattern = GetString(L"CopyRenamePattern", L"");
    m_sFileNameFormat = ReplacePlaceholdersFileNameFormat(
        GetString(L"FileNameFormat", L"%index% %filepath%"));
    m_bReloadWhenDisplayedImageChanged =
        GetBool(L"ReloadWhenDisplayedImageChanged", true);
    m_bAllowEditGlobalSettings = GetBool(L"AllowEditGlobalSettings", false);

    m_sIniEditor = GetString(L"IniEditor", L"notepad");
    m_eIniEditor = ParseIniEditor(m_sIniEditor);
    m_sWallpaperPath =
        ExpandWallpaperPath(GetString(L"WallpaperPath", L"%temp%"));
    m_bSkipFileOpenDialogOnStartup =
        GetBool(L"SkipFileOpenDialogOnStartup", false);
    m_sLanguage = GetString(L"Language", L"auto");
    m_sGPSMapProvider = GetString(
        L"GPSMapProvider", L"https://opentopomap.org/#marker=15/{lat}/{lng}");
}

void CSettingsProvider::LoadSlideshowAndPrintSettings()
{
    m_nMaxSlideShowFileListSize =
        GetInt(L"MaxSlideShowFileListSizeKB", 200, 100, 10000);
    m_nSlideShowEffectTimeMs = GetInt(L"SlideShowEffectTime", 200, 100, 5000);
    m_dPrintMargin = GetDouble(L"PrintMargin", 1.0, 0.0, 100.0);
    m_dDefaultPrintWidth = GetDouble(L"PrintWidth", -15.0, -1000, 1000);
    m_eMeasureUnit = ParseMeasureUnit(GetString(L"Units", L"auto"));
}

void CSettingsProvider::LoadUserAndOpenWithCommands()
{
    LoadUserCommands();
    LoadOpenWithCommands();
}

void CSettingsProvider::LoadUserCommands()
{
    CString sCmd;
    int nIndex = 0;
    do
    {
        CString sKey;
        sKey.Format(L"UserCmd%d", nIndex++);
        sCmd = GetString(sKey, L"");
        if (sCmd.GetLength() > 0)
        {
            CUserCommand* pUserCmd = new CUserCommand(nIndex - 1, sCmd, true);
            if (pUserCmd->IsValid())
            {
                m_userCommands.push_back(pUserCmd);
            }
            else
            {
                delete pUserCmd;
            }
        }
    } while (sCmd.GetLength() > 0 || nIndex <= 3);
}

void CSettingsProvider::LoadOpenWithCommands()
{
    int nIndex = 0;
    m_nNextOpenWithIndex = 0;
    int nGapIndex = 0;
    do
    {
        CString sKey;
        sKey.Format(L"OpenWith%d", nIndex++);
        CString sCmd = GetString(sKey, L"");
        if (!sCmd.IsEmpty())
        {
            if (sCmd != L"[deleted]")
            {
                CUserCommand* pOpenWithCmd =
                    new CUserCommand(nIndex - 1, sCmd, false);
                if (pOpenWithCmd->IsValid())
                {
                    m_openWithCommands.push_back(pOpenWithCmd);
                }
                else
                {
                    delete pOpenWithCmd;
                }
            }
            m_nNextOpenWithIndex = nIndex;
            nGapIndex = 0;
        }
        else
        {
            nGapIndex++;
        }
    } while (nGapIndex <= 2);
}

void CSettingsProvider::ApplyLandscapeModeParams(CImageProcessingParams& params)
{
    const float cfUndefined = -1;
    const int cnParams = 12;
    float fParams[cnParams];
    for (int i = 0; i < cnParams; i++)
    {
        fParams[i] = cfUndefined;
    }
    swscanf(m_sLandscapeModeParams, L"%f %f %f %f %f %f %f %f %f %f %f %f",
            &fParams[0], &fParams[1], &fParams[2], &fParams[3], &fParams[4],
            &fParams[5], &fParams[6], &fParams[7], &fParams[8], &fParams[9],
            &fParams[10], &fParams[11]);
    if (fParams[0] != cfUndefined)
    {
        params.Contrast = fParams[0];
    }
    if (fParams[1] != cfUndefined)
    {
        params.Gamma = fParams[1];
    }
    if (fParams[11] != cfUndefined)
    {
        params.Saturation = fParams[11];
    }
    if (fParams[2] != cfUndefined)
    {
        params.Sharpen = fParams[2];
    }
    if (fParams[3] != cfUndefined)
    {
        params.ColorCorrectionFactor = fParams[3];
    }
    if (fParams[4] != cfUndefined)
    {
        params.ContrastCorrectionFactor = fParams[4];
    }
    if (fParams[5] != cfUndefined)
    {
        params.LightenShadows = fParams[5];
    }
    if (fParams[6] != cfUndefined)
    {
        params.DarkenHighlights = fParams[6];
    }
    if (fParams[7] != cfUndefined)
    {
        params.LightenShadowSteepness = fParams[7];
    }
    if (fParams[8] != cfUndefined)
    {
        params.CyanRed = fParams[8];
    }
    if (fParams[9] != cfUndefined)
    {
        params.MagentaGreen = fParams[9];
    }
    if (fParams[10] != cfUndefined)
    {
        params.YellowBlue = fParams[10];
    }
}

void CSettingsProvider::ReadWriteableINISettings()
{
    m_dContrast = GetDouble(L"Contrast", 0.0, -0.5, 0.5);
    m_dGamma = GetDouble(L"Gamma", 1.0, 0.1, 10.0);
    m_dSaturation = GetDouble(L"Saturation", 1.0, 0.0, 2.0);
    m_dSharpen = GetDouble(L"Sharpen", 0.3, 0.0, 0.5);
    m_dCyanRed = GetDouble(L"CyanRed", 0.0, -1.0, 1.0);
    m_dMagentaGreen = GetDouble(L"MagentaGreen", 0.0, -1.0, 1.0);
    m_dYellowBlue = GetDouble(L"YellowBlue", 0.0, -1.0, 1.0);
    m_bAutoContrastCorrection = GetBool(L"AutoContrastCorrection", false);
    m_bLocalDensityCorrection = GetBool(L"LocalDensityCorrection", false);
    m_dBrightenShadows = GetDouble(L"LDCBrightenShadows", 0.5, 0.0, 1.0);
    m_dDarkenHighlights = GetDouble(L"LDCDarkenHighlights", 0.25, 0.0, 1.0);
    m_dBrightenShadowsSteepness =
        GetDouble(L"LDCBrightenShadowsSteepness", 0.5, 0.0, 1.0);
    CString sNavigation = GetString(L"FolderNavigation", L"LoopFolder");
    if (sNavigation.CompareNoCase(L"LoopSameFolderLevel") == 0)
    {
        m_eNavigation = Helpers::NM_LoopSameDirectoryLevel;
    }
    else if (sNavigation.CompareNoCase(L"LoopSubFolders") == 0)
    {
        m_eNavigation = Helpers::NM_LoopSubDirectories;
    }
    else
    {
        m_eNavigation = Helpers::NM_LoopDirectory;
    }
    CString sSorting = GetString(L"FileDisplayOrder", L"LastModDate");
    if (sSorting.CompareNoCase(L"CreationDate") == 0)
    {
        m_eSorting = Helpers::FS_CreationTime;
    }
    else if (sSorting.CompareNoCase(L"FileName") == 0)
    {
        m_eSorting = Helpers::FS_FileName;
    }
    else if (sSorting.CompareNoCase(L"Random") == 0)
    {
        m_eSorting = Helpers::FS_Random;
    }
    else if (sSorting.CompareNoCase(L"FileSize") == 0)
    {
        m_eSorting = Helpers::FS_FileSize;
    }
    else
    {
        m_eSorting = Helpers::FS_LastModTime;
    }
    m_bIsSortedAscending = GetBool(L"FileSortAscending", true);
    m_eAutoZoomMode =
        GetAutoZoomMode(L"AutoZoomMode", Helpers::ZM_FitToScreenNoZoom);
    m_eAutoZoomModeFullscreen =
        GetAutoZoomMode(L"AutoZoomModeFullscreen", m_eAutoZoomMode);
    m_bShowNavPanel = GetBool(L"ShowNavPanel", true);

    m_bHQRS = GetBool(L"HighQualityResampling", true);
    m_bDefaultSelectionMode = GetBool(L"DefaultSelectionMode", true);
    m_bShowFileName = GetBool(L"ShowFileName", false);
    m_bShowFileInfo = GetBool(L"ShowFileInfo", false);
    m_bKeepParams = GetBool(L"KeepParameters", false);
    m_eSlideShowTransitionEffect = Helpers::ConvertTransitionEffectFromString(
        GetString(L"SlideShowTransitionEffect", L""));
}

void CSettingsProvider::SaveSettings(
    const CImageProcessingParams& procParams,
    EProcessingFlags eProcFlags,
    Helpers::ENavigationMode eNavigationMode,
    Helpers::ESorting eFileSorting,
    bool isSortedAscending,
    Helpers::EAutoZoomMode eAutoZoomMode,
    Helpers::EAutoZoomMode eAutoZoomModeFullScreen,
    bool bShowNavPanel,
    bool bShowFileName,
    bool bShowFileInfo,
    Helpers::ETransitionEffect eSlideShowTransitionEffect)
{
    MakeSureUserINIExists();

    WriteDouble(L"Contrast", procParams.Contrast);
    WriteDouble(L"Gamma", procParams.Gamma);
    WriteDouble(L"Saturation", procParams.Saturation);
    WriteDouble(L"Sharpen", procParams.Sharpen);
    WriteDouble(L"CyanRed", procParams.CyanRed);
    WriteDouble(L"MagentaGreen", procParams.MagentaGreen);
    WriteDouble(L"YellowBlue", procParams.YellowBlue);
    WriteBool(L"AutoContrastCorrection",
              GetProcessingFlag(eProcFlags, PFLAG_AutoContrast));
    WriteBool(L"LocalDensityCorrection",
              GetProcessingFlag(eProcFlags, PFLAG_LDC));
    if (GetProcessingFlag(eProcFlags, PFLAG_LDC))
    {
        WriteDouble(L"LDCBrightenShadows", procParams.LightenShadows);
        WriteDouble(L"LDCDarkenHighlights", procParams.DarkenHighlights);
        WriteDouble(L"LDCBrightenShadowsSteepness",
                    procParams.LightenShadowSteepness);
    }

    LPCWSTR sNavigation = L"LoopFolder";
    if (eNavigationMode == Helpers::NM_LoopSameDirectoryLevel)
    {
        sNavigation = L"LoopSameFolderLevel";
    }
    else if (eNavigationMode == Helpers::NM_LoopSubDirectories)
    {
        sNavigation = L"LoopSubFolders";
    }
    WriteString(L"FolderNavigation", sNavigation);

    LPCWSTR sSorting = L"FileName";
    if (eFileSorting == Helpers::FS_CreationTime)
    {
        sSorting = L"CreationDate";
    }
    else if (eFileSorting == Helpers::FS_LastModTime)
    {
        sSorting = L"LastModDate";
    }
    else if (eFileSorting == Helpers::FS_Random)
    {
        sSorting = L"Random";
    }
    else if (eFileSorting == Helpers::FS_FileSize)
    {
        sSorting = L"FileSize";
    }
    WriteString(L"FileDisplayOrder", sSorting);

    WriteBool(L"FileSortAscending", isSortedAscending);

    WriteString(L"AutoZoomMode", GetAutoZoomModeString(eAutoZoomMode));
    WriteString(L"AutoZoomModeFullscreen",
                GetAutoZoomModeString(eAutoZoomModeFullScreen));

    WriteBool(L"ShowNavPanel", bShowNavPanel);

    WriteBool(L"HighQualityResampling",
              GetProcessingFlag(eProcFlags, PFLAG_HighQualityResampling));
    WriteBool(L"KeepParameters",
              GetProcessingFlag(eProcFlags, PFLAG_KeepParams));
    WriteBool(L"ShowFileName", bShowFileName);
    WriteBool(L"ShowFileInfo", bShowFileInfo);

    WriteString(
        L"SlideShowTransitionEffect",
        Helpers::ConvertTransitionEffectToString(eSlideShowTransitionEffect));

    m_bUserINIExists = true;
    ReadWriteableINISettings();
}

void CSettingsProvider::SaveCopyRenamePattern(const CString& sPattern)
{
    MakeSureUserINIExists();

    m_sCopyRenamePattern = sPattern;
    WriteString(L"CopyRenamePattern", sPattern);

    m_bUserINIExists = true;
}

void CSettingsProvider::SaveStickyWindowRect(CRect rect, bool bMaximized)
{
    bool bRectChanged = (rect != m_stickyWindowRect && !rect.IsRectEmpty());
    bool bMaxChanged = (bMaximized != m_bStickyWindowMaximized);
    if (bRectChanged || bMaxChanged)
    {
        if (!m_bStoreToEXEPath)
        {
            ::CreateDirectory(Helpers::JPEGViewAppDataPath(), NULL);
        }
        if (bRectChanged)
        {
            const int BUFF_SIZE = 64;
            WCHAR buff[BUFF_SIZE];
            _snwprintf(buff, BUFF_SIZE, L"%d %d %d %d", rect.left, rect.top,
                       rect.right, rect.bottom);
            WriteString(L"StickyWindowRect", buff);
            m_stickyWindowRect = rect;
        }
        if (bMaxChanged)
        {
            WriteBool(L"StickyWindowMaximized", bMaximized);
            m_bStickyWindowMaximized = bMaximized;
        }
        m_bUserINIExists = true;
    }
}

bool CSettingsProvider::ExistsUserINI()
{
    LPCWSTR sINIFileName = GetUserINIFileName();
    return ::GetFileAttributes(sINIFileName) != INVALID_FILE_ATTRIBUTES;
}

void CSettingsProvider::CopyUserINIFromTemplate()
{
    if (m_bStoreToEXEPath)
    {
        return;  // no user INI file
    }

    LPCWSTR sINIFileName = GetUserINIFileName();
    ::CreateDirectory(Helpers::JPEGViewAppDataPath(), NULL);
    ::CopyFile(GetINITemplateName(), sINIFileName, TRUE);
}

void CSettingsProvider::UpdateUserSettings()
{
    if (m_bStoreToEXEPath)
    {
        return;  // no user INI file
    }

    CString sINIFileName = CString(GetUserINIFileName());
    ::DeleteFile(sINIFileName + L".old");
    if (!ExistsUserINI())
    {
        CopyUserINIFromTemplate();
        return;
    }

    const int BUFFER_LEN = 16000;
    WCHAR* buffer = new WCHAR[BUFFER_LEN];
    if (::GetPrivateProfileString(SECTION_NAME, NULL, L"", buffer, BUFFER_LEN,
                                  sINIFileName) == BUFFER_LEN - 2)
    {
        // buffer was too small, maybe INI file corrupt, do not touch
        delete[] buffer;
        return;
    }

    CString newINIFileName = sINIFileName + L".new";
    if (!::CopyFile(GetINITemplateName(), newINIFileName, FALSE))
    {
        delete[] buffer;
        return;
    }

    WCHAR* currentKey = buffer;
    while (*currentKey != 0)
    {
        CString value = GetString(currentKey, L"");
        if (!::WritePrivateProfileString(SECTION_NAME, currentKey, value,
                                         newINIFileName))
        {
            delete[] buffer;
            return;
        }
        // go to next key
        while (*currentKey != 0)
        {
            currentKey++;
        }
        currentKey++;
    }

    delete[] buffer;
    if (::MoveFile(sINIFileName, sINIFileName + L".old"))
    {
        ::MoveFile(newINIFileName, sINIFileName);
    }
}

int CSettingsProvider::DeleteOpenWithCommand(CUserCommand* pCommand)
{
    MakeSureUserINIExists();

    int index = 0;
    std::list<CUserCommand*>::iterator iter;
    for (iter = m_openWithCommands.begin(); iter != m_openWithCommands.end();
         iter++)
    {
        if (*iter == pCommand)
        {
            break;
        }
        index++;
    }

    if ((size_t)index < m_openWithCommands.size())
    {
        CString sKey;
        sKey.Format(L"OpenWith%d", pCommand->GetIndex());

        WriteString(sKey, L"[deleted]");

        m_openWithCommands.remove(pCommand);
        delete pCommand;

        m_bUserINIExists = true;
        return index;
    }

    return -1;
}

void CSettingsProvider::AddOpenWithCommand(const CString& sCommandString)
{
    MakeSureUserINIExists();

    CUserCommand* pNewCommand =
        new CUserCommand(m_nNextOpenWithIndex, sCommandString, false);
    m_openWithCommands.push_back(pNewCommand);

    CString sKey;
    sKey.Format(L"OpenWith%d", m_nNextOpenWithIndex);

    WriteString(sKey, sCommandString);

    m_bUserINIExists = true;
    m_nNextOpenWithIndex++;
}

void CSettingsProvider::ChangeOpenWithCommand(CUserCommand* pCommand,
                                              const CString& sCommandString)
{
    CUserCommand* pChangedCommand =
        new CUserCommand(pCommand->GetIndex(), sCommandString, false);
    m_openWithCommands.insert(std::find(m_openWithCommands.begin(),
                                        m_openWithCommands.end(), pCommand),
                              pChangedCommand);
    m_openWithCommands.remove(pCommand);
    delete pCommand;

    CString sKey;
    sKey.Format(L"OpenWith%d", pChangedCommand->GetIndex());

    WriteString(sKey, sCommandString);
}

CString CSettingsProvider::ReplacePlaceholdersFileNameFormat(
    const CString& sFileNameFormat)
{
    // needed because a file name may contains the original placeholders from
    // INI file
    CString sNewString = sFileNameFormat;
    sNewString.Replace(L"%filename%", L"<f>");
    sNewString.Replace(L"%filepath%", L"<p>");
    sNewString.Replace(L"%index%", L"<i>");
    sNewString.Replace(L"%zoom%", L"<z>");
    sNewString.Replace(L"%size%", L"<s>");
    sNewString.Replace(L"%filesize%", L"<l>");
    return sNewString;
}

void CSettingsProvider::MakeSureUserINIExists()
{
    if (m_bStoreToEXEPath)
    {
        return;  // no user INI file needed
    }

    // Create JPEGView appdata directory and copy INI file if it does not exist
    ::CreateDirectory(Helpers::JPEGViewAppDataPath(), NULL);
    if (::GetFileAttributes(m_sIniNameUser) == INVALID_FILE_ATTRIBUTES)
    {
        ::CopyFile(GetINITemplateName(), m_sIniNameUser, TRUE);
    }
}

CString CSettingsProvider::GetINITemplateName()
{
    CString defaultGlobalIniName = m_sEXEPath + DEFAULT_INI_FILE_NAME;
    CString localizedTemplate = CNLS::GetLocalizedFileName(
        defaultGlobalIniName, L"", L"tpl", Language());
    if (::GetFileAttributes(localizedTemplate) != INVALID_FILE_ATTRIBUTES)
    {
        return localizedTemplate;
    }
    return defaultGlobalIniName + L".tpl";
}

LPCWSTR CSettingsProvider::ReadUserIniString(LPCWSTR key)
{
    return ReadIniString(key, m_sIniNameUser, m_pUserKeys,
                         m_pIniUserSectionBuffer);
}

LPCWSTR CSettingsProvider::ReadGlobalIniString(LPCWSTR key)
{
    return ReadIniString(key, m_sIniNameGlobal, m_pGlobalKeys,
                         m_pIniGlobalSectionBuffer);
}

LPCWSTR CSettingsProvider::ReadIniString(LPCWSTR key,
                                         LPCWSTR fileName,
                                         IniHashMap*& keyMap,
                                         WCHAR*& pBuffer)
{
    if (keyMap == NULL)
    {
        keyMap = new IniHashMap();
        ReadIniFile(fileName, keyMap, pBuffer);
    }
    IniHashMap::const_iterator iter = keyMap->find(key);
    if (iter == keyMap->end())
    {
        return NULL;  // not found
    }
    else
    {
        return iter->second;
    }
}

void CSettingsProvider::ReadIniFile(LPCWSTR fileName,
                                    IniHashMap* keyMap,
                                    WCHAR*& pBuffer)
{
    int bufferSize = 1024 * 2;

    pBuffer = NULL;
    int actualSize;
    do
    {
        delete[] pBuffer;
        bufferSize = bufferSize * 2;
        pBuffer = new WCHAR[bufferSize];
        actualSize = ::GetPrivateProfileSection(SECTION_NAME, pBuffer,
                                                bufferSize, fileName);
    } while (actualSize == bufferSize - 2);

    LPWSTR current = pBuffer;
    // TODO not sure why the original author manually parses the file instead of
    // using GetPrivateProfileString/Int APIs
    while (*current != 0)
    {
        while (*current != 0 && _istspace(*current))
        {
            current++;
        }
        LPCWSTR key = current;
        while (*current != 0 && !_istspace(*current) && *current != L'=')
        {
            current++;
        }
        LPCWSTR value = current;
        if (*current != 0)
        {
            *current++ = 0;
            while (*current != 0 && _istspace(*current))
            {
                current++;
            }
            value = current;
        }
        if (*key != 0)
        {
            (*keyMap)[key] = value;
        }
        current += wcslen(value) + 1;
    }
}

CString CSettingsProvider::GetString(LPCWSTR sKey, LPCWSTR sDefault)
{
    if (m_bUserINIExists)
    {
        // try first user path
        LPCWSTR value = ReadUserIniString(sKey);
        if (value != NULL)
        {
            return CString(value);
        }
    }
    // finally global path if not found in user path
    LPCWSTR value = ReadGlobalIniString(sKey);
    if (value == NULL)
    {
        return CString(sDefault);
    }
    return CString(value);
}

int CSettingsProvider::GetInt(LPCWSTR sKey, int nDefault, int nMin, int nMax)
{
    CString s = GetString(sKey, L"");
    if (s.IsEmpty())
    {
        return nDefault;
    }
    int nValue = (int)_wtof((LPCWSTR)s);
    return min(nMax, max(nMin, nValue));
}

double CSettingsProvider::GetDouble(LPCWSTR sKey,
                                    double dDefault,
                                    double dMin,
                                    double dMax)
{
    CString s = GetString(sKey, L"");
    if (s.IsEmpty())
    {
        return dDefault;
    }
    double dValue = _wtof((LPCWSTR)s);
    return min(dMax, max(dMin, dValue));
}

bool CSettingsProvider::GetBool(LPCWSTR sKey, bool bDefault)
{
    CString s = GetString(sKey, L"");
    if (s.IsEmpty())
    {
        return bDefault;
    }
    if (s.CompareNoCase(L"true") == 0)
    {
        return true;
    }
    else if (s.CompareNoCase(L"false") == 0)
    {
        return false;
    }
    else
    {
        return bDefault;
    }
}

CRect CSettingsProvider::GetRect(LPCWSTR sKey, const CRect& defaultRect)
{
    CString s = GetString(sKey, L"");
    if (s.IsEmpty())
    {
        return defaultRect;
    }
    int nLeft, nTop, nRight, nBottom;
    if (swscanf((LPCWSTR)s, L" %d %d %d %d ", &nLeft, &nTop, &nRight,
                &nBottom) == 4)
    {
        CRect newRect = CRect(nLeft, nTop, nRight, nBottom);
        newRect.NormalizeRect();
        return newRect;
    }
    else
    {
        return defaultRect;
    }
}

CSize CSettingsProvider::GetSize(LPCWSTR sKey, const CSize& defaultSize)
{
    CString s = GetString(sKey, L"");
    if (s.IsEmpty())
    {
        return defaultSize;
    }
    int nWidth, nHeight;
    if (swscanf((LPCWSTR)s, L" %d %d ", &nWidth, &nHeight) == 2)
    {
        nWidth = max(1, nWidth);
        nHeight = max(1, nHeight);
        return CSize(nWidth, nHeight);
    }
    else
    {
        return defaultSize;
    }
}

COLORREF CSettingsProvider::GetColor(LPCWSTR sKey, COLORREF defaultColor)
{
    int nRed, nGreen, nBlue;
    CString sColor = GetString(sKey, L"");
    if (sColor.IsEmpty())
    {
        return defaultColor;
    }
    if (swscanf(sColor, L" %d %d %d", &nRed, &nGreen, &nBlue) == 3)
    {
        return RGB(nRed, nGreen, nBlue);
    }
    else
    {
        return defaultColor;
    }
}

Helpers::EAutoZoomMode CSettingsProvider::GetAutoZoomMode(
    LPCWSTR sKey,
    Helpers::EAutoZoomMode defaultZoomMode)
{
    CString sAutoZoomMode = GetString(sKey, L"FitNoZoom");
    if (sAutoZoomMode.CompareNoCase(L"Fit") == 0)
    {
        return Helpers::ZM_FitToScreen;
    }
    else if (sAutoZoomMode.CompareNoCase(L"Fill") == 0)
    {
        return Helpers::ZM_FillScreen;
    }
    else if (sAutoZoomMode.CompareNoCase(L"FillNoZoom") == 0)
    {
        return Helpers::ZM_FillScreenNoZoom;
    }
    else
    {
        return defaultZoomMode;
    }
}

LPCWSTR CSettingsProvider::GetAutoZoomModeString(
    Helpers::EAutoZoomMode autoZoomMode)
{
    if (autoZoomMode == Helpers::ZM_FillScreen)
    {
        return L"Fill";
    }
    else if (autoZoomMode == Helpers::ZM_FitToScreen)
    {
        return L"Fit";
    }
    else if (autoZoomMode == Helpers::ZM_FillScreenNoZoom)
    {
        return L"FillNoZoom";
    }
    return L"FitNoZoom";
}

void CSettingsProvider::WriteString(LPCWSTR sKey, LPCWSTR sString)
{
    ::WritePrivateProfileString(SECTION_NAME, sKey, sString, m_sIniNameUser);
}

void CSettingsProvider::WriteDouble(LPCWSTR sKey, double dValue)
{
    WCHAR buff[32];
    swprintf_s(buff, 32, L"%.2f", dValue);
    WriteString(sKey, buff);
}

void CSettingsProvider::WriteBool(LPCWSTR sKey, bool bValue)
{
    WriteString(sKey, bValue ? L"true" : L"false");
}

void CSettingsProvider::WriteInt(LPCWSTR sKey, int nValue)
{
    WCHAR buff[32];
    swprintf_s(buff, 32, L"%d", nValue);
    WriteString(sKey, buff);
}
