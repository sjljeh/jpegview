#pragma once

#include "Helpers.h"

namespace DarkMode
{

// Initializes dark mode support from application settings and configures
// Win32 preferred app mode (including dark context menus on Windows 10 1903+).
// Safe to call on all Windows versions; gracefully no-ops on older OSes.
void Initialize(Helpers::EDarkMode ePreference);

// Returns true if high-contrast mode is currently enabled in Windows.
bool IsHighContrastActive();

// Queries Windows AppsUseLightTheme registry preference.
// Returns true if Windows prefers dark mode and high-contrast is not active.
bool IsSystemDarkModeEnabled();

// Returns true if JPEGView should currently render in dark mode.
bool IsEnabled();

// Returns the active dark mode preference (DM_Auto, DM_Dark, or DM_Light).
Helpers::EDarkMode GetMode();

// Updates the active dark mode preference at runtime and refreshes Win32
// preferred app mode and menu themes.
void SetMode(Helpers::EDarkMode eMode);

// Toggles between dark and light mode for the current session.
// Returns the new effective IsEnabled() state.
bool Toggle();

// Returns true if a WM_SETTINGCHANGE message indicates a Windows theme or
// high-contrast change that requires refreshing dark mode state.
bool IsThemeSettingChange(WPARAM wParam, LPARAM lParam);

// Refreshes Win32 preferred app mode and flushes menu themes (e.g., after
// WM_SETTINGCHANGE).
void RefreshAppMode();

// Applies dark (or light) immersive title bar and window dark-mode allowance
// to a top-level window (e.g., CMainDlg, CHelpDlg).
void ApplyToWindow(HWND hWnd, bool bApplyExplorerScrollbars = false);

// Applies dark (or light) title bar and child control theming to a standard
// Win32 modal dialog and all of its child controls.
void ApplyToDialog(HWND hWnd);

// Handles WM_CTLCOLORDLG / WM_CTLCOLORSTATIC / WM_CTLCOLOREDIT /
// WM_CTLCOLORLISTBOX / WM_CTLCOLORBTN when dark mode is active.
// Returns true if the message was handled and lResult was populated.
bool HandleCtlColor(UINT uMsg, WPARAM wParam, LPARAM lParam, LRESULT& lResult);

// Dark mode palette colors
COLORREF GetDialogBgColor();
COLORREF GetControlBgColor();
COLORREF GetTextColor();
COLORREF GetDisabledTextColor();

// Lightweight ATL message-map member helper for modal dialogs.
// Add `CHAIN_MSG_MAP_MEMBER(m_darkMode)` in the dialog's BEGIN_MSG_MAP.
class CDialogThemeHelper
{
public:
    BOOL ProcessWindowMessage(HWND hWnd,
                              UINT uMsg,
                              WPARAM wParam,
                              LPARAM lParam,
                              LRESULT& lResult);
};

}  // namespace DarkMode
