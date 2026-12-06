#include "stdafx.h"
#include "DarkMode.h"

#include <atomic>
#include <dwmapi.h>
#include <uxtheme.h>
#include <commctrl.h>
#include <richedit.h>

namespace DarkMode
{

namespace
{

// DWMWA_USE_IMMERSIVE_DARK_MODE values:
// 20 on Windows 10 20H1+ (build 19041+) and Windows 11
// 19 on Windows 10 1809-1909 (builds 17763-18363)
const DWORD kDwmwaUseImmersiveDarkModeBefore20H1 = 19;
const DWORD kDwmwaUseImmersiveDarkMode = 20;

// Windows 10 build thresholds for uxtheme dark-mode exports
const DWORD kWin10Build1809 = 17763;
const DWORD kWin10Build1903 = 18362;

// Dark mode surface and text palette (high-contrast Windows 10/11 palette)
const COLORREF kColorDialogBg = RGB(32, 32, 32);
const COLORREF kColorControlBg = RGB(45, 45, 45);
const COLORREF kColorText = RGB(240, 240, 240);
const COLORREF kColorDisabledText = RGB(145, 145, 145);

enum EPreferredAppMode
{
    PAM_Default = 0,
    PAM_AllowDark = 1,
    PAM_ForceDark = 2,
    PAM_ForceLight = 3,
    PAM_Max = 4
};

typedef void(WINAPI* FnRtlGetNtVersionNumbers)(LPDWORD major,
                                               LPDWORD minor,
                                               LPDWORD build);
typedef bool(WINAPI* FnAllowDarkModeForWindow)(HWND hWnd, bool allow);
typedef bool(WINAPI* FnAllowDarkModeForApp)(bool allow);
typedef EPreferredAppMode(WINAPI* FnSetPreferredAppMode)(
    EPreferredAppMode appMode);
typedef void(WINAPI* FnFlushMenuThemes)();

struct CUxThemeApi
{
    bool bInitialized;
    DWORD dwBuildNumber;
    FnAllowDarkModeForWindow pfnAllowDarkModeForWindow;
    FnAllowDarkModeForApp pfnAllowDarkModeForApp;
    FnSetPreferredAppMode pfnSetPreferredAppMode;
    FnFlushMenuThemes pfnFlushMenuThemes;
};

struct CDarkBrushes
{
    HBRUSH hDialogBg;
    HBRUSH hControlBg;

    CDarkBrushes() : hDialogBg(NULL), hControlBg(NULL)
    {
    }

    ~CDarkBrushes()
    {
        if (hDialogBg != NULL)
        {
            ::DeleteObject(hDialogBg);
            hDialogBg = NULL;
        }
        if (hControlBg != NULL)
        {
            ::DeleteObject(hControlBg);
            hControlBg = NULL;
        }
    }

    HBRUSH GetDialogBg()
    {
        if (hDialogBg == NULL)
        {
            hDialogBg = ::CreateSolidBrush(kColorDialogBg);
        }
        return hDialogBg;
    }

    HBRUSH GetControlBg()
    {
        if (hControlBg == NULL)
        {
            hControlBg = ::CreateSolidBrush(kColorControlBg);
        }
        return hControlBg;
    }
};

std::atomic<int> g_eDarkMode(static_cast<int>(Helpers::DM_Auto));
CUxThemeApi g_uxTheme = {};

CDarkBrushes& GetBrushes()
{
    static CDarkBrushes s_brushes;
    return s_brushes;
}

DWORD QueryWindows10BuildNumber()
{
    HMODULE hNtDll = ::GetModuleHandleW(L"ntdll.dll");
    if (hNtDll == NULL)
    {
        return 0;
    }
    FnRtlGetNtVersionNumbers pfnRtlGetNtVersionNumbers =
        reinterpret_cast<FnRtlGetNtVersionNumbers>(
            ::GetProcAddress(hNtDll, "RtlGetNtVersionNumbers"));
    if (pfnRtlGetNtVersionNumbers == NULL)
    {
        return 0;
    }
    DWORD dwMajor = 0;
    DWORD dwMinor = 0;
    DWORD dwBuild = 0;
    pfnRtlGetNtVersionNumbers(&dwMajor, &dwMinor, &dwBuild);
    dwBuild &= ~0xF0000000u;
    if (dwMajor < 10)
    {
        return 0;
    }
    if (dwMajor > 10)
    {
        return 0xFFFFFFFFu;
    }
    return dwBuild;
}

void EnsureUxThemeLoaded()
{
    if (g_uxTheme.bInitialized)
    {
        return;
    }
    g_uxTheme.bInitialized = true;
    g_uxTheme.dwBuildNumber = QueryWindows10BuildNumber();

    if (g_uxTheme.dwBuildNumber < kWin10Build1809)
    {
        return;
    }

    HMODULE hUxTheme = ::GetModuleHandleW(L"uxtheme.dll");
    if (hUxTheme == NULL)
    {
        return;
    }

    g_uxTheme.pfnAllowDarkModeForWindow =
        reinterpret_cast<FnAllowDarkModeForWindow>(::GetProcAddress(
            hUxTheme, reinterpret_cast<LPCSTR>(static_cast<ULONG_PTR>(133))));
    g_uxTheme.pfnFlushMenuThemes =
        reinterpret_cast<FnFlushMenuThemes>(::GetProcAddress(
            hUxTheme, reinterpret_cast<LPCSTR>(static_cast<ULONG_PTR>(136))));

    FARPROC pfnOrd135 = ::GetProcAddress(
        hUxTheme, reinterpret_cast<LPCSTR>(static_cast<ULONG_PTR>(135)));
    if (pfnOrd135 != NULL)
    {
        if (g_uxTheme.dwBuildNumber >= kWin10Build1903)
        {
            g_uxTheme.pfnSetPreferredAppMode =
                reinterpret_cast<FnSetPreferredAppMode>(pfnOrd135);
        }
        else
        {
            g_uxTheme.pfnAllowDarkModeForApp =
                reinterpret_cast<FnAllowDarkModeForApp>(pfnOrd135);
        }
    }
}

void AllowDarkModeForWindow(HWND hWnd, bool bAllow)
{
    EnsureUxThemeLoaded();
    if (g_uxTheme.pfnAllowDarkModeForWindow != NULL && hWnd != NULL)
    {
        g_uxTheme.pfnAllowDarkModeForWindow(hWnd, bAllow);
    }
}

void ApplyTitleBarTheme(HWND hWnd, bool bDark)
{
    if (hWnd == NULL || !::IsWindow(hWnd))
    {
        return;
    }
    BOOL bUseDark = bDark ? TRUE : FALSE;
    HRESULT hr = ::DwmSetWindowAttribute(hWnd, kDwmwaUseImmersiveDarkMode,
                                         &bUseDark, sizeof(bUseDark));
    if (FAILED(hr))
    {
        ::DwmSetWindowAttribute(hWnd, kDwmwaUseImmersiveDarkModeBefore20H1,
                                &bUseDark, sizeof(bUseDark));
    }
}

void ApplyButtonTheme(HWND hCtrl, bool bDark)
{
    LONG_PTR style = ::GetWindowLongPtrW(hCtrl, GWL_STYLE);
    LONG_PTR btnType = style & BS_TYPEMASK;
    bool bIsPushButton =
        (btnType == BS_PUSHBUTTON || btnType == BS_DEFPUSHBUTTON ||
         (style & BS_PUSHLIKE) != 0);
    if (bIsPushButton)
    {
        AllowDarkModeForWindow(hCtrl, bDark);
        ::SetWindowTheme(hCtrl, bDark ? L"DarkMode_Explorer" : NULL, NULL);
        return;
    }
    // Disable visual style on radio buttons, checkboxes, and group boxes
    // in dark mode so WM_CTLCOLORSTATIC controls label color instead of
    // UxTheme rendering unreadable black text.
    ::SetWindowTheme(hCtrl, bDark ? L"" : NULL, bDark ? L"" : NULL);
}

void ApplyComboBoxTheme(HWND hCtrl, bool bDark)
{
    AllowDarkModeForWindow(hCtrl, bDark);
    ::SetWindowTheme(hCtrl, bDark ? L"DarkMode_CFD" : NULL, NULL);

    COMBOBOXINFO cbi{};
    cbi.cbSize = sizeof(COMBOBOXINFO);
    if (!::GetComboBoxInfo(hCtrl, &cbi))
    {
        return;
    }
    if (cbi.hwndList != NULL)
    {
        AllowDarkModeForWindow(cbi.hwndList, bDark);
        ::SetWindowTheme(cbi.hwndList, bDark ? L"DarkMode_Explorer" : NULL,
                         NULL);
    }
    if (cbi.hwndItem != NULL && cbi.hwndItem != hCtrl)
    {
        AllowDarkModeForWindow(cbi.hwndItem, bDark);
        ::SetWindowTheme(cbi.hwndItem, bDark ? L"DarkMode_Explorer" : NULL,
                         NULL);
    }
}

void ApplyListViewTheme(HWND hCtrl, bool bDark)
{
    AllowDarkModeForWindow(hCtrl, bDark);
    ::SetWindowTheme(hCtrl, bDark ? L"DarkMode_Explorer" : NULL, NULL);
    if (bDark)
    {
        ListView_SetBkColor(hCtrl, kColorControlBg);
        ListView_SetTextBkColor(hCtrl, kColorControlBg);
        ListView_SetTextColor(hCtrl, kColorText);
    }
    else
    {
        ListView_SetBkColor(hCtrl, ::GetSysColor(COLOR_WINDOW));
        ListView_SetTextBkColor(hCtrl, ::GetSysColor(COLOR_WINDOW));
        ListView_SetTextColor(hCtrl, ::GetSysColor(COLOR_WINDOWTEXT));
    }

    HWND hHeader = ListView_GetHeader(hCtrl);
    if (hHeader != NULL)
    {
        AllowDarkModeForWindow(hHeader, bDark);
        ::SetWindowTheme(hHeader, bDark ? L"DarkMode_ItemsView" : NULL, NULL);
    }
}

void ApplyRichEditTheme(HWND hCtrl, bool bDark)
{
    AllowDarkModeForWindow(hCtrl, bDark);
    ::SetWindowTheme(hCtrl, bDark ? L"DarkMode_Explorer" : NULL, NULL);

    COLORREF bgColor = bDark ? kColorDialogBg : ::GetSysColor(COLOR_3DFACE);
    ::SendMessageW(hCtrl, EM_SETBKGNDCOLOR, 0, static_cast<LPARAM>(bgColor));

    CHARFORMAT2W cf{};
    cf.cbSize = sizeof(CHARFORMAT2W);
    cf.dwMask = CFM_COLOR;
    if (bDark)
    {
        cf.dwEffects = 0;
        cf.crTextColor = kColorText;
    }
    else
    {
        cf.dwEffects = CFE_AUTOCOLOR;
        cf.crTextColor = ::GetSysColor(COLOR_WINDOWTEXT);
    }
    ::SendMessageW(hCtrl, EM_SETCHARFORMAT, SCF_DEFAULT,
                   reinterpret_cast<LPARAM>(&cf));
    ::SendMessageW(hCtrl, EM_SETCHARFORMAT, SCF_ALL,
                   reinterpret_cast<LPARAM>(&cf));
}

BOOL CALLBACK ApplyToChildControlProc(HWND hCtrl, LPARAM lParam)
{
    bool bDark = (lParam != 0);
    WCHAR szClass[64] = {};
    if (::GetClassNameW(hCtrl, szClass, _countof(szClass)) == 0)
    {
        return TRUE;
    }

    if (_wcsicmp(szClass, L"Button") == 0)
    {
        ApplyButtonTheme(hCtrl, bDark);
    }
    else if (_wcsicmp(szClass, L"Edit") == 0 ||
             _wcsicmp(szClass, L"ListBox") == 0)
    {
        AllowDarkModeForWindow(hCtrl, bDark);
        ::SetWindowTheme(hCtrl, bDark ? L"DarkMode_Explorer" : NULL, NULL);
    }
    else if (_wcsicmp(szClass, L"ComboBox") == 0)
    {
        ApplyComboBoxTheme(hCtrl, bDark);
    }
    else if (_wcsicmp(szClass, L"SysListView32") == 0)
    {
        ApplyListViewTheme(hCtrl, bDark);
    }
    else if (_wcsicmp(szClass, L"SysHeader32") == 0)
    {
        AllowDarkModeForWindow(hCtrl, bDark);
        ::SetWindowTheme(hCtrl, bDark ? L"DarkMode_ItemsView" : NULL, NULL);
    }
    else if (_wcsicmp(szClass, L"RichEdit20W") == 0 ||
             _wcsicmp(szClass, L"RICHEDIT50W") == 0)
    {
        ApplyRichEditTheme(hCtrl, bDark);
    }

    return TRUE;
}

}  // namespace

void Initialize(Helpers::EDarkMode ePreference)
{
    g_eDarkMode.store(static_cast<int>(ePreference));
    EnsureUxThemeLoaded();
    RefreshAppMode();
}

bool IsHighContrastActive()
{
    HIGHCONTRASTW hc{};
    hc.cbSize = sizeof(HIGHCONTRASTW);
    if (::SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(HIGHCONTRASTW), &hc,
                                0))
    {
        return (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
    }
    return false;
}

bool IsSystemDarkModeEnabled()
{
    if (IsHighContrastActive())
    {
        return false;
    }

    HKEY hKey = NULL;
    LONG lResult = ::RegOpenKeyExW(
        HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0,
        KEY_QUERY_VALUE, &hKey);
    if (lResult != ERROR_SUCCESS || hKey == NULL)
    {
        return false;
    }

    DWORD dwAppsUseLightTheme = 1;
    DWORD dwType = 0;
    DWORD dwSize = sizeof(DWORD);
    lResult = ::RegQueryValueExW(hKey, L"AppsUseLightTheme", NULL, &dwType,
                                 reinterpret_cast<LPBYTE>(&dwAppsUseLightTheme),
                                 &dwSize);
    ::RegCloseKey(hKey);

    if (lResult == ERROR_SUCCESS && dwType == REG_DWORD &&
        dwSize == sizeof(DWORD))
    {
        return dwAppsUseLightTheme == 0;
    }
    return false;
}

bool IsEnabled()
{
    if (IsHighContrastActive())
    {
        return false;
    }
    Helpers::EDarkMode eMode = GetMode();
    if (eMode == Helpers::DM_Dark)
    {
        return true;
    }
    if (eMode == Helpers::DM_Light)
    {
        return false;
    }
    return IsSystemDarkModeEnabled();
}

Helpers::EDarkMode GetMode()
{
    return static_cast<Helpers::EDarkMode>(g_eDarkMode.load());
}

void SetMode(Helpers::EDarkMode eMode)
{
    g_eDarkMode.store(static_cast<int>(eMode));
    RefreshAppMode();
}

bool Toggle()
{
    bool bNewDark = !IsEnabled();
    SetMode(bNewDark ? Helpers::DM_Dark : Helpers::DM_Light);
    return IsEnabled();
}

bool IsThemeSettingChange(WPARAM wParam, LPARAM lParam)
{
    if (wParam == SPI_SETHIGHCONTRAST)
    {
        return true;
    }
    if (lParam != 0)
    {
        LPCWSTR sArea = reinterpret_cast<LPCWSTR>(lParam);
        if (_wcsicmp(sArea, L"ImmersiveColorSet") == 0)
        {
            return true;
        }
    }
    return false;
}

void RefreshAppMode()
{
    EnsureUxThemeLoaded();

    bool bHighContrast = IsHighContrastActive();
    Helpers::EDarkMode eMode = GetMode();

    if (g_uxTheme.pfnSetPreferredAppMode != NULL)
    {
        EPreferredAppMode appMode = PAM_Default;
        if (!bHighContrast)
        {
            if (eMode == Helpers::DM_Dark)
            {
                appMode = PAM_ForceDark;
            }
            else if (eMode == Helpers::DM_Light)
            {
                appMode = PAM_ForceLight;
            }
            else
            {
                appMode = PAM_AllowDark;
            }
        }
        g_uxTheme.pfnSetPreferredAppMode(appMode);
    }
    else if (g_uxTheme.pfnAllowDarkModeForApp != NULL)
    {
        bool bAllow =
            !bHighContrast &&
            (eMode == Helpers::DM_Dark ||
             (eMode == Helpers::DM_Auto && IsSystemDarkModeEnabled()));
        g_uxTheme.pfnAllowDarkModeForApp(bAllow);
    }

    if (g_uxTheme.pfnFlushMenuThemes != NULL)
    {
        g_uxTheme.pfnFlushMenuThemes();
    }
}

void ApplyToWindow(HWND hWnd, bool bApplyExplorerScrollbars)
{
    if (hWnd == NULL || !::IsWindow(hWnd))
    {
        return;
    }

    bool bDark = IsEnabled();
    AllowDarkModeForWindow(hWnd, bDark);
    ApplyTitleBarTheme(hWnd, bDark);

    if (bApplyExplorerScrollbars)
    {
        ::SetWindowTheme(hWnd, bDark ? L"DarkMode_Explorer" : NULL, NULL);
    }

    if (::IsWindowVisible(hWnd))
    {
        ::SetWindowPos(hWnd, NULL, 0, 0, 0, 0,
                       SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                           SWP_FRAMECHANGED);
        ::RedrawWindow(hWnd, NULL, NULL, RDW_FRAME | RDW_INVALIDATE);
    }
}

void ApplyToDialog(HWND hWnd)
{
    if (hWnd == NULL || !::IsWindow(hWnd))
    {
        return;
    }

    bool bDark = IsEnabled();
    AllowDarkModeForWindow(hWnd, bDark);
    ApplyTitleBarTheme(hWnd, bDark);

    ::EnumChildWindows(hWnd, ApplyToChildControlProc, bDark ? 1 : 0);

    if (::IsWindowVisible(hWnd))
    {
        ::SetWindowPos(hWnd, NULL, 0, 0, 0, 0,
                       SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                           SWP_FRAMECHANGED);
        ::RedrawWindow(
            hWnd, NULL, NULL,
            RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME);
    }
}

bool HandleCtlColor(UINT uMsg, WPARAM wParam, LPARAM lParam, LRESULT& lResult)
{
    if (!IsEnabled())
    {
        return false;
    }

    HDC hDC = reinterpret_cast<HDC>(wParam);
    HWND hCtrl = reinterpret_cast<HWND>(lParam);

    switch (uMsg)
    {
        case WM_CTLCOLORDLG:
        case WM_CTLCOLORBTN:
            ::SetTextColor(hDC, kColorText);
            ::SetBkColor(hDC, kColorDialogBg);
            lResult = reinterpret_cast<LRESULT>(GetBrushes().GetDialogBg());
            return true;

        case WM_CTLCOLORSTATIC:
        {
            bool bIsEdit = false;
            if (hCtrl != NULL)
            {
                WCHAR szClass[32] = {};
                if (::GetClassNameW(hCtrl, szClass, _countof(szClass)) > 0 &&
                    _wcsicmp(szClass, L"Edit") == 0)
                {
                    bIsEdit = true;
                }
            }
            bool bEnabled =
                (hCtrl == NULL || ::IsWindowEnabled(hCtrl) != FALSE);
            ::SetTextColor(hDC, bEnabled ? kColorText : kColorDisabledText);
            if (bIsEdit)
            {
                ::SetBkColor(hDC, kColorControlBg);
                lResult =
                    reinterpret_cast<LRESULT>(GetBrushes().GetControlBg());
            }
            else
            {
                ::SetBkColor(hDC, kColorDialogBg);
                lResult = reinterpret_cast<LRESULT>(GetBrushes().GetDialogBg());
            }
            return true;
        }

        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX:
        {
            bool bEnabled =
                (hCtrl == NULL || ::IsWindowEnabled(hCtrl) != FALSE);
            ::SetTextColor(hDC, bEnabled ? kColorText : kColorDisabledText);
            ::SetBkColor(hDC, kColorControlBg);
            lResult = reinterpret_cast<LRESULT>(GetBrushes().GetControlBg());
            return true;
        }

        default:
            return false;
    }
}

COLORREF GetDialogBgColor()
{
    return kColorDialogBg;
}

COLORREF GetControlBgColor()
{
    return kColorControlBg;
}

COLORREF GetTextColor()
{
    return kColorText;
}

COLORREF GetDisabledTextColor()
{
    return kColorDisabledText;
}

BOOL CDialogThemeHelper::ProcessWindowMessage(HWND hWnd,
                                              UINT uMsg,
                                              WPARAM wParam,
                                              LPARAM lParam,
                                              LRESULT& lResult)
{
    if (uMsg == WM_SETTINGCHANGE)
    {
        if (IsThemeSettingChange(wParam, lParam))
        {
            RefreshAppMode();
            ApplyToDialog(hWnd);
        }
        return FALSE;
    }
    return HandleCtlColor(uMsg, wParam, lParam, lResult) ? TRUE : FALSE;
}

}  // namespace DarkMode
