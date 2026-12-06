#include "stdafx.h"
#include "DesktopWallpaper.h"
#include "JPEGImage.h"
#include "SaveImage.h"
#include "MultiMonitorSupport.h"
#include "SettingsProvider.h"

namespace SetDesktopWallpaper
{

// Sets a string value in the registry in the path HKEY_CURRENT_USER\Control
// Panel\Desktop
static bool SetRegistryStringValue(LPCWSTR name, LPCWSTR stringValue)
{
    HKEY key;
    if (RegOpenKeyEx(HKEY_CURRENT_USER, L"Control Panel\\Desktop", 0,
                     KEY_READ | KEY_WRITE, &key) != ERROR_SUCCESS)
    {
        return false;
    }
    bool bSuccess =
        RegSetValueEx(key, name, 0, REG_SZ, (const BYTE*)stringValue,
                      ((DWORD)wcslen(stringValue) + 1) * sizeof(WCHAR)) ==
        ERROR_SUCCESS;
    RegCloseKey(key);
    return bSuccess;
}

void SetFileAsWallpaper(CJPEGImage& /*image*/, LPCWSTR fileName)
{
    void* parameter = (void*)fileName;
    ::SystemParametersInfo(SPI_SETDESKWALLPAPER, 0, parameter,
                           SPIF_UPDATEINIFILE | SPIF_SENDWININICHANGE);
}

void SetProcessedImageAsWallpaper(CJPEGImage& image)
{
    bool bitmapMatchesDesktop = false;
    int windowsVersion = Helpers::GetWindowsVersion();
    LPCWSTR wallpaperStyle = L"0";
    LPCWSTR tileWallpaper = L"0";
    if (windowsVersion >= 601)
    {
        // Check if image spans all screens
        CRect allScreens = CMultiMonitorSupport::GetVirtualDesktop();
        bitmapMatchesDesktop =
            (allScreens.Size() == CSize(image.DIBWidth(), image.DIBHeight()));
        if (bitmapMatchesDesktop && windowsVersion >= 602)
        {
            wallpaperStyle = L"22";  // for Windows 8 ff
        }
        if (bitmapMatchesDesktop && windowsVersion == 601)
        {
            tileWallpaper = L"1";  // for Windows 7
        }
    }
    SetRegistryStringValue(L"WallpaperStyle", wallpaperStyle);
    SetRegistryStringValue(L"TileWallpaper", tileWallpaper);

    LPCWSTR path = CSettingsProvider::This().WallpaperPath();
    if (path[0] == 0)
    {
        return;
    }

    CString basePath(path);
    basePath.TrimRight(L"\\/");
    if (basePath.IsEmpty())
    {
        return;
    }
    CString fileName = basePath + L"\\JPEGViewWallpaper.bmp";

    if (!CSaveImage::SaveImage(fileName, &image, false))
    {
        return;
    }

    void* parameter = (void*)(LPCWSTR)fileName;
    ::SystemParametersInfo(SPI_SETDESKWALLPAPER, 0, parameter,
                           SPIF_UPDATEINIFILE | SPIF_SENDWININICHANGE);
}
}  // namespace SetDesktopWallpaper