#include "stdafx.h"
#include "resource.h"
#include "HelpersGUI.h"
#include "NLS.h"
#include "ProcessParams.h"
#include "KeyMap.h"
#include "SettingsProvider.h"

static void AddFlagText(CString& sText, LPCWSTR sFlagText, bool bFlag)
{
    sText += sFlagText;
    sText += bFlag ? CNLS::GetString(L"on") : CNLS::GetString(L"off");
    sText += L'\n';
}

static void AddFloatParamText(CString& sText, LPCWSTR sLabel, double dValue)
{
    CString sLine;
    sLine.Format(L"%s: %.2f\n", sLabel, dValue);
    sText += sLine;
}

// Creates a font from the INI file description:
// "Font face" fontSizePoints [bold]
// Returns NULL if default font shall be used
static HFONT CreateFontFromINIDescription(HDC dc, LPCWSTR sIniFileDescription)
{
    CString sIniDesc(sIniFileDescription);
    sIniDesc.TrimLeft();
    sIniDesc.TrimRight();

    CString sFontName;
    float fFontSize = 9.0f;
    bool isBold = false;
    if (sIniDesc.CompareNoCase(L"default") != 0)
    {
        if (sIniDesc.Find(L' ') == -1)
        {
            sIniDesc.TrimLeft(L'"');
            sIniDesc.TrimRight(L'"');
            sFontName = sIniDesc;
        }
        else
        {
            WCHAR delimiter = (sIniDesc.GetAt(0) == L'"') ? L'"' : L' ';
            sIniDesc.TrimLeft(L'"');
            if (delimiter != L'"' && sIniDesc.FindOneOf(L"0123456789") == -1)
            {
                sFontName = sIniDesc;
            }
            else
            {
                int indexEndOfFilename = sIniDesc.Find(delimiter);
                if (indexEndOfFilename < 0)
                {
                    sFontName = sIniDesc;
                }
                else
                {
                    sFontName = sIniDesc.Left(indexEndOfFilename);
                    sIniDesc = sIniDesc.Mid(indexEndOfFilename + 1);
                    fFontSize = (float)_ttof(sIniDesc);
                    if (fFontSize <= 0.0)
                    {
                        fFontSize = 9.0;
                    }
                    fFontSize = max(7.0f, min(30.0f, fFontSize));
                    isBold = sIniDesc.Find(L"bold") != -1;
                }
            }
        }
    }

    if (sFontName.IsEmpty())
    {
        return (HFONT)NULL;
    }

    int nHeight =
        -(int)(0.5f + fFontSize * ::GetDeviceCaps(dc, LOGPIXELSY) / 72);
    return ::CreateFont(nHeight, 0, 0, 0, isBold ? FW_BOLD : FW_NORMAL, FALSE,
                        FALSE, FALSE, DEFAULT_CHARSET, OUT_OUTLINE_PRECIS,
                        CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, VARIABLE_PITCH,
                        sFontName);
}

static bool CreateCommandsMenu(HMENU hMenu,
                               std::list<CUserCommand*>& commandList,
                               int firstCommandId)
{
    bool hasItems = false;
    int count = 0;
    std::list<CUserCommand*>::iterator iter;
    ::DeleteMenu(hMenu, 0, MF_BYPOSITION);
    for (iter = commandList.begin(); iter != commandList.end(); iter++)
    {
        LPCWSTR menuItemText = (*iter)->MenuItemText();
        if (menuItemText != NULL)
        {
            hasItems = true;
            CString itemText(menuItemText);
            CString shortcutKey =
                CKeyMap::GetShortcutKey((*iter)->GetKeyCode());
            if (!shortcutKey.IsEmpty())
            {
                itemText += L'\t';
                itemText += shortcutKey;
            }
            ::AppendMenu(hMenu, MF_ENABLED | MF_STRING,
                         (UINT_PTR)(firstCommandId + count), itemText);
            count++;
        }
    }
    return hasItems;
}

CUserCommand* FindCommand(int index, std::list<CUserCommand*>& commandList)
{
    int count = 0;
    std::list<CUserCommand*>::iterator iter;
    for (iter = commandList.begin(); iter != commandList.end(); iter++)
    {
        LPCWSTR menuItemText = (*iter)->MenuItemText();
        if (menuItemText != NULL)
        {
            if (count == index)
            {
                return *iter;
            }
            count++;
        }
    }
    return NULL;
}

namespace HelpersGUI
{

float ScreenScaling = -1.0f;

HFONT DefaultGUIFont = NULL;
HFONT SystemFont = NULL;
HFONT DefaultFileNameFont = NULL;

int ScaleToScreen(int value)
{
    return (int)(value * ScreenScaling + 0.5f);
}

HFONT CreateBoldFontOfSelectedFont(CDC& dc)
{
    WCHAR buff[LF_FACESIZE] = {};
    if (::GetTextFace(dc, LF_FACESIZE, buff) != 0)
    {
        TEXTMETRIC textMetrics{};
        ::GetTextMetrics(dc, &textMetrics);
        LOGFONT logFont{};
        logFont.lfHeight = textMetrics.tmHeight;
        logFont.lfWeight = FW_BOLD;
        wcsncpy_s(logFont.lfFaceName, LF_FACESIZE, buff, _TRUNCATE);
        return ::CreateFontIndirect(&logFont);
    }
    return NULL;
}

void SelectDefaultGUIFont(HDC dc)
{
    if (DefaultGUIFont == NULL)
    {
        DefaultGUIFont = CreateFontFromINIDescription(
            dc, CSettingsProvider::This().DefaultGUIFont());
        if (DefaultGUIFont == NULL)
        {
            DefaultGUIFont = (HFONT)::GetStockObject(DEFAULT_GUI_FONT);
        }
    }
    ::SelectObject(dc, DefaultGUIFont);
}

void SelectDefaultSystemFont(HDC dc)
{
    if (SystemFont == NULL)
    {
        SystemFont = CreateFontFromINIDescription(dc, L"\"Arial\" 12.0 bold");
    }
    ::SelectObject(dc, SystemFont);
}

void SelectDefaultFileNameFont(HDC dc)
{
    if (DefaultFileNameFont == NULL)
    {
        DefaultFileNameFont = CreateFontFromINIDescription(
            dc, CSettingsProvider::This().FileNameFont());
        if (DefaultFileNameFont == NULL)
        {
            DefaultFileNameFont =
                CreateFontFromINIDescription(dc, L"\"Arial\" 10.0 bold");
        }
    }
    ::SelectObject(dc, DefaultFileNameFont);
}

void TranslateMenuStrings(HMENU hMenu, CKeyMap* pKeyMap)
{
    int nMenuItemCount = ::GetMenuItemCount(hMenu);
    for (int i = 0; i < nMenuItemCount; i++)
    {
        const int TEXT_BUFF_LEN = 128;
        WCHAR menuText[TEXT_BUFF_LEN] = {};
        ::GetMenuString(hMenu, i, (LPWSTR)&menuText, TEXT_BUFF_LEN,
                        MF_BYPOSITION);
        menuText[TEXT_BUFF_LEN - 1] = 0;
        WCHAR* pTab = wcschr(menuText, L'\t');
        if (pTab != NULL)
        {
            *pTab = 0;
            pTab++;
        }
        CString sKeyDesc;
        if (pKeyMap != NULL)
        {
            int nMenuItemId = ::GetMenuItemID(hMenu, i);
            sKeyDesc = pKeyMap->GetKeyStringForCommand(nMenuItemId);
        }
        CString sNewMenuText = CNLS::GetString(menuText);
        if (sNewMenuText != menuText || !sKeyDesc.IsEmpty() || pTab != NULL)
        {
            if (pTab != NULL && pTab[0] != 0)
            {
                sNewMenuText += L'\t';
                if (pTab[0] == L'0' && pTab[1] == L'x')
                {
                    // These hexadecimal mappings force to use the shortcut for
                    // the given command id instead of the shortcut of the menu
                    // item command id.
                    int nCommand = 0;
                    if (pKeyMap != NULL && swscanf(pTab, L"%x", &nCommand) == 1)
                    {
                        if (nCommand == 0xFFFF)
                        {
                            // Exit JPEGView is special
                            CString shortCutExit =
                                pKeyMap->GetKeyStringForCommand(0xFF);
                            if (shortCutExit.IsEmpty())
                            {
                                shortCutExit =
                                    pKeyMap->GetKeyStringForCommand(IDM_EXIT);
                            }
                            sNewMenuText += shortCutExit;
                        }
                        else
                        {
                            sNewMenuText +=
                                pKeyMap->GetKeyStringForCommand(nCommand);
                        }
                    }
                }
                else
                {
                    // if the text after the \t is not a hex code, append it
                    // translated
                    sNewMenuText += CNLS::GetString(pTab);
                }
            }
            else if (!sKeyDesc.IsEmpty())
            {
                sNewMenuText += L'\t';
                sNewMenuText += sKeyDesc;
            }
            MENUITEMINFO menuInfo{};
            menuInfo.cbSize = sizeof(MENUITEMINFO);
            menuInfo.fMask = MIIM_STRING;
            menuInfo.dwTypeData = (LPWSTR)(LPCWSTR)sNewMenuText;
            ::SetMenuItemInfo(hMenu, i, TRUE, &menuInfo);
        }

        HMENU hSubMenu = ::GetSubMenu(hMenu, i);
        if (hSubMenu != NULL)
        {
            TranslateMenuStrings(hSubMenu, pKeyMap);
        }
    }
}

void DrawTextBordered(CDC& dc, LPCWSTR sText, const CRect& rect, UINT nFormat)
{
    COLORREF oldColor = dc.SetTextColor(RGB(0, 0, 0));
    CRect textRect = rect;
    textRect.InflateRect(-1, -1);
    textRect.OffsetRect(-1, 0);
    dc.DrawText(sText, -1, &textRect, nFormat | DT_NOPREFIX);
    textRect.OffsetRect(2, 0);
    dc.DrawText(sText, -1, &textRect, nFormat | DT_NOPREFIX);
    textRect.OffsetRect(-1, -1);
    dc.DrawText(sText, -1, &textRect, nFormat | DT_NOPREFIX);
    textRect.OffsetRect(0, 2);
    dc.DrawText(sText, -1, &textRect, nFormat | DT_NOPREFIX);
    textRect.OffsetRect(0, -1);
    dc.SetTextColor(oldColor);
    dc.DrawText(sText, -1, &textRect, nFormat | DT_NOPREFIX);
}

void DrawRectangle(CDC& dc, const CRect& rect)
{
    dc.Rectangle(rect);
    if (HelpersGUI::ScreenScaling >= 2)
    {
        CRect copy(rect);
        copy.DeflateRect(1, 1);
        dc.Rectangle(copy);
    }
}

CPoint DrawDIB32bppWithBlackBorders(CDC& dc,
                                    BITMAPINFO& bmInfo,
                                    void* pDIBData,
                                    HBRUSH backBrush,
                                    const CRect& targetArea,
                                    CSize dibSize,
                                    CPoint offset)
{
    memset(&bmInfo, 0, sizeof(BITMAPINFO));
    bmInfo.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmInfo.bmiHeader.biWidth = dibSize.cx;
    bmInfo.bmiHeader.biHeight = -dibSize.cy;
    bmInfo.bmiHeader.biPlanes = 1;
    bmInfo.bmiHeader.biBitCount = 32;
    bmInfo.bmiHeader.biCompression = BI_RGB;
    int xDest = (targetArea.Width() - dibSize.cx) / 2 + offset.x;
    int yDest = (targetArea.Height() - dibSize.cy) / 2 + offset.y;

    // remaining client area is painted black
    if (xDest > 0)
    {
        CRect r(0, 0, xDest, targetArea.Height());
        dc.FillRect(&r, backBrush);
    }
    if (xDest + dibSize.cx < targetArea.Width())
    {
        CRect r(xDest + dibSize.cx, 0, targetArea.Width(), targetArea.Height());
        dc.FillRect(&r, backBrush);
    }
    if (yDest > 0)
    {
        CRect r(xDest, 0, xDest + dibSize.cx, yDest);
        dc.FillRect(&r, backBrush);
    }
    if (yDest + dibSize.cy < targetArea.Height())
    {
        CRect r(xDest, yDest + dibSize.cy, xDest + dibSize.cx,
                targetArea.Height());
        dc.FillRect(&r, backBrush);
    }

    dc.SetDIBitsToDevice(xDest, yDest, dibSize.cx, dibSize.cy, 0, 0, 0,
                         dibSize.cy, pDIBData, &bmInfo, DIB_RGB_COLORS);

    return CPoint(xDest, yDest);
}

CString GetINIFileSaveConfirmationText(
    const CImageProcessingParams& procParams,
    EProcessingFlags eProcFlags,
    Helpers::ENavigationMode eNavigationMode,
    Helpers::ESorting eFileSorting,
    bool isSortedAscending,
    Helpers::EAutoZoomMode eAutoZoomMode,
    bool bShowNavPanel,
    bool bShowFileName,
    bool bShowFileInfo,
    Helpers::ETransitionEffect eSlideShowTransitionEffect)
{
    CString sText =
        CString(CNLS::GetString(L"Do you really want to save the following "
                                L"parameters as default to the INI file")) +
        L'\n' + Helpers::JPEGViewAppDataPath() +
        CSettingsProvider::This().GetINIFileTitle() + L" ?\n\n";
    AddFloatParamText(sText, CNLS::GetString(L"Contrast"), procParams.Contrast);
    AddFloatParamText(sText, CNLS::GetString(L"Brightness"), procParams.Gamma);
    AddFloatParamText(sText, CNLS::GetString(L"Saturation"),
                      procParams.Saturation);
    AddFloatParamText(sText, CNLS::GetString(L"Sharpen"), procParams.Sharpen);
    AddFloatParamText(sText, CNLS::GetString(L"Cyan-Red"), procParams.CyanRed);
    AddFloatParamText(sText, CNLS::GetString(L"Magenta-Green"),
                      procParams.MagentaGreen);
    AddFloatParamText(sText, CNLS::GetString(L"Yellow-Blue"),
                      procParams.YellowBlue);
    if (GetProcessingFlag(eProcFlags, PFLAG_LDC))
    {
        AddFloatParamText(sText, CNLS::GetString(L"Lighten Shadows"),
                          procParams.LightenShadows);
        AddFloatParamText(sText, CNLS::GetString(L"Darken Highlights"),
                          procParams.DarkenHighlights);
        AddFloatParamText(sText, CNLS::GetString(L"Deep Shadows"),
                          procParams.LightenShadowSteepness);
    }
    AddFlagText(
        sText,
        CNLS::GetString(L"Auto contrast and color correction") + CString(L": "),
        GetProcessingFlag(eProcFlags, PFLAG_AutoContrast));
    AddFlagText(sText,
                CNLS::GetString(L"Local density correction") + CString(L": "),
                GetProcessingFlag(eProcFlags, PFLAG_LDC));
    AddFlagText(sText,
                CNLS::GetString(L"High quality resampling") + CString(L": "),
                GetProcessingFlag(eProcFlags, PFLAG_HighQualityResampling));
    AddFlagText(sText, CNLS::GetString(L"Keep parameters") + CString(L": "),
                GetProcessingFlag(eProcFlags, PFLAG_KeepParams));
    sText += CNLS::GetString(L"Navigation");
    sText += L": ";
    if (eNavigationMode == Helpers::NM_LoopSameDirectoryLevel)
    {
        sText += CNLS::GetString(L"Loop siblings");
    }
    else if (eNavigationMode == Helpers::NM_LoopSubDirectories)
    {
        sText += CNLS::GetString(L"Loop recursively");
    }
    else if (eNavigationMode == Helpers::NM_LoopDirectory)
    {
        sText += CNLS::GetString(L"Loop folder");
    }
    sText += L"\n";
    sText += CNLS::GetString(L"Order files by");
    sText += L": ";
    if (eFileSorting == Helpers::FS_CreationTime)
    {
        sText += CNLS::GetString(L"Creation date/time");
    }
    else if (eFileSorting == Helpers::FS_LastModTime)
    {
        sText += CNLS::GetString(L"Last modification date/time");
    }
    else if (eFileSorting == Helpers::FS_FileSize)
    {
        sText += CNLS::GetString(L"File size");
    }
    else if (eFileSorting == Helpers::FS_Random)
    {
        sText += CNLS::GetString(L"Random");
    }
    else
    {
        sText += CNLS::GetString(L"File name");
    }
    if (eFileSorting != Helpers::FS_Random)
    {
        sText += L", ";
        sText += isSortedAscending ? CNLS::GetString(L"Ascending")
                                   : CNLS::GetString(L"Descending");
    }
    sText += L"\n";
    sText += CNLS::GetString(L"Auto zoom mode");
    sText += L": ";
    if (eAutoZoomMode == Helpers::ZM_FillScreen)
    {
        sText += CNLS::GetString(L"Fill with crop");
    }
    else if (eAutoZoomMode == Helpers::ZM_FillScreenNoZoom)
    {
        sText += CNLS::GetString(L"Fill with crop (no zoom)");
    }
    else if (eAutoZoomMode == Helpers::ZM_FitToScreen)
    {
        sText += CNLS::GetString(L"Fit to screen");
    }
    else
    {
        sText += CNLS::GetString(L"Fit to screen (no zoom)");
    }
    sText += L"\n";
    sText += CNLS::GetString(L"Show navigation panel");
    sText += L": ";
    sText += bShowNavPanel ? CNLS::GetString(L"yes") : CNLS::GetString(L"no");
    sText += L"\n";
    AddFlagText(sText, CString(CNLS::GetString(L"Show filename")) + L": ",
                bShowFileName);
    AddFlagText(sText,
                CString(CNLS::GetString(L"Show picture info (EXIF)")) + L": ",
                bShowFileInfo);

    sText += CNLS::GetString(L"Slideshow");
    sText += L" > ";
    sText += CNLS::GetString(L"Transition Effect");
    sText += L": ";
    switch (eSlideShowTransitionEffect)
    {
        case Helpers::TE_None:
            sText += CNLS::GetString(L"None");
            break;
        case Helpers::TE_Blend:
            sText += CNLS::GetString(L"Blend");
            break;
        case Helpers::TE_SlideRL:
            sText += CNLS::GetString(L"Slide from right");
            break;
        case Helpers::TE_SlideLR:
            sText += CNLS::GetString(L"Slide from left");
            break;
        case Helpers::TE_SlideTB:
            sText += CNLS::GetString(L"Slide from top");
            break;
        case Helpers::TE_SlideBT:
            sText += CNLS::GetString(L"Slide from bottom");
            break;
        case Helpers::TE_RollRL:
            sText += CNLS::GetString(L"Roll from right");
            break;
        case Helpers::TE_RollLR:
            sText += CNLS::GetString(L"Roll from left");
            break;
        case Helpers::TE_RollTB:
            sText += CNLS::GetString(L"Roll from top");
            break;
        case Helpers::TE_RollBT:
            sText += CNLS::GetString(L"Roll from bottom");
            break;
        case Helpers::TE_ScrollRL:
            sText += CNLS::GetString(L"Scroll from right");
            break;
        case Helpers::TE_ScrollLR:
            sText += CNLS::GetString(L"Scroll from left");
            break;
        case Helpers::TE_ScrollTB:
            sText += CNLS::GetString(L"Scroll from top");
            break;
        case Helpers::TE_ScrollBT:
            sText += CNLS::GetString(L"Scroll from bottom");
            break;
    }

    sText += L"\n\n";
    sText += CNLS::GetString(
        L"These values will override the values from the INI file located in "
        L"the program folder of JPEGView!");

    return sText;
}

void DrawImageLoadErrorText(CDC& dc,
                            const CRect& clientRect,
                            LPCWSTR sFailedFileName,
                            int nFileLoadError,
                            int nLoadErrorDetail)
{
    bool bOutOfMemory = (nLoadErrorDetail & FileLoad_OutOfMemory) != 0;
    bool bExceptionError = (nLoadErrorDetail & FileLoad_ExceptionError) != 0;
    LPCWSTR sFileNameSafe = (sFailedFileName != NULL) ? sFailedFileName : L"";

    CString sText;
    CRect rectText(0, clientRect.Height() / 2 - HelpersGUI::ScaleToScreen(40),
                   clientRect.Width(), clientRect.Height());
    switch (nFileLoadError)
    {
        case FileLoad_PasteFromClipboardFailed:
            sText = CNLS::GetString(L"Pasting image from clipboard failed!");
            break;
        case FileLoad_LoadError:
            sText = CNLS::GetString(L"The file '%s' could not be read!");
            sText.Replace(L"%s", sFileNameSafe);
            break;
        case FileLoad_SlideShowListInvalid:
            sText = CNLS::GetString(
                L"The file '%s' does not contain a list of file names!");
            sText.Replace(L"%s", sFileNameSafe);
            break;
        case FileLoad_NoFilesInDirectory:
            sText = CNLS::GetString(
                L"The directory '%s' does not contain any image files!");
            sText.Replace(L"%s", sFileNameSafe);
            sText += L'\n';
            sText += CNLS::GetString(
                L"Press any key to search the subdirectories for image files.");
            break;
        default:
            return;
    }
    if (bOutOfMemory)
    {
        sText += L"\n";
        sText += CNLS::GetString(L"Reason:");
        sText += L" ";
        sText += CNLS::GetString(L"Not enough memory available");
    }
    else if (nFileLoadError == FileLoad_LoadError && sFailedFileName != NULL)
    {
        LPCWSTR sEnding = wcsrchr(sFailedFileName, L'.');
        if (sEnding != NULL)
        {
            sEnding += 1;
            if (_wcsicmp(sEnding, L"JXL") == 0 ||
                _wcsicmp(sEnding, L"HEIF") == 0 ||
                _wcsicmp(sEnding, L"HEIC") == 0 ||
                _wcsicmp(sEnding, L"AVIF") == 0)
            {
                if (bExceptionError)
                {
                    sText += L"\n";
                    sText += CNLS::GetString(
                        L"Decoding this format requires the Microsoft Visual "
                        L"C++ Redistributable.");
                }
            }
        }
    }
    dc.DrawText(sText, -1, &rectText, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
}

CJPEGLosslessTransform::ETransformation CommandIdToLosslessTransformation(
    int nCommandId)
{
    switch (nCommandId)
    {
        case IDM_ROTATE_90_LOSSLESS:
        case IDM_ROTATE_90_LOSSLESS_CONFIRM:
            return CJPEGLosslessTransform::Rotate90;
        case IDM_ROTATE_270_LOSSLESS:
        case IDM_ROTATE_270_LOSSLESS_CONFIRM:
            return CJPEGLosslessTransform::Rotate270;
        case IDM_ROTATE_180_LOSSLESS:
            return CJPEGLosslessTransform::Rotate180;
        case IDM_MIRROR_H_LOSSLESS:
            return CJPEGLosslessTransform::MirrorH;
        case IDM_MIRROR_V_LOSSLESS:
            return CJPEGLosslessTransform::MirrorV;
        default:
            return (CJPEGLosslessTransform::ETransformation)(-1);
    }
}

LPCWSTR LosslessTransformationResultToString(
    CJPEGLosslessTransform::EResult eResult)
{
    return LosslessTransformationResultToString(eResult, IF_JPEG);
}

LPCWSTR LosslessTransformationResultToString(
    CJPEGLosslessTransform::EResult eResult,
    EImageFormat eFormat)
{
    switch (eResult)
    {
        case CJPEGLosslessTransform::ReadFileFailed:
            if (eFormat == IF_JPEG)
            {
                return CNLS::GetString(
                    L"Reading the JPEG file from disk failed");
            }
            return CNLS::GetString(L"Reading the image file from disk failed");
        case CJPEGLosslessTransform::WriteFileFailed:
            if (eFormat == IF_JPEG)
            {
                return CNLS::GetString(
                    L"Writing the resulting JPEG file to disk failed");
            }
            return CNLS::GetString(
                L"Writing the resulting image file to disk failed");
        case CJPEGLosslessTransform::TransformationFailed:
            return CNLS::GetString(L"Performing the transformation failed");
        default:
            return L"";
    }
}

bool CreateUserCommandsMenu(HMENU hMenu)
{
    return CreateCommandsMenu(
        hMenu, CSettingsProvider::This().UserCommandList(), IDM_FIRST_USER_CMD);
}

bool CreateOpenWithCommandsMenu(HMENU hMenu)
{
    return CreateCommandsMenu(hMenu,
                              CSettingsProvider::This().OpenWithCommandList(),
                              IDM_FIRST_OPENWITH_CMD);
}

CUserCommand* FindUserCommand(int index)
{
    return FindCommand(index, CSettingsProvider::This().UserCommandList());
}

CUserCommand* FindOpenWithCommand(int index)
{
    return FindCommand(index, CSettingsProvider::This().OpenWithCommandList());
}

bool SetMenuTextById(HMENU hMenu, int nMenuId, const CString& sText)
{
    // While ModifyMenu works... it destroys and recreates menu, so it wouldn't
    // preserve any existing properties like disabled or checked...
    // https://stackoverflow.com/questions/6834541/problems-with-cmenumodifymenu
    // ::ModifyMenu(hMenuCropMode, IDM_CROPMODE_5_4, MF_CHECKED | MF_STRING, 0,
    // L"Test AR") ... you would have to re-set all the previous properties

    MENUITEMINFO itemInfo{};
    itemInfo.cbSize = sizeof(MENUITEMINFO);
    itemInfo.fMask = MIIM_STRING;
    itemInfo.dwTypeData = (LPWSTR)(LPCWSTR)sText;
    itemInfo.cch = sText.GetLength();
    return ::SetMenuItemInfo(hMenu, nMenuId, FALSE, &itemInfo);
}
}  // namespace HelpersGUI