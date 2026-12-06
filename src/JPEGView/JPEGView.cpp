// JPEGView.cpp : main entry point for JPEGView.exe

#include "stdafx.h"
#include <locale.h>
#include <gdiplus.h>
#include "resource.h"
#include "MainDlg.h"
#include "SettingsProvider.h"
#include "DarkMode.h"

#ifdef DEBUG
#include <dbghelp.h>
#endif

// _CrtDumpMemoryLeaks

CAppModule _Module;

static HWND _HWNDOtherInstance = NULL;

static BOOL CALLBACK EnumWindowsProc(HWND hwnd, LPARAM /*lParam*/)
{
    const int BUF_LEN = 255;
    WCHAR buff[BUF_LEN + 1] = {};
    if (::GetWindowText(hwnd, buff, _countof(buff)) > 0)
    {
        if (wcsstr(buff, L" - JPEGView") != NULL)
        {
            _HWNDOtherInstance = hwnd;
            return FALSE;
        }
    }
    return TRUE;
}

static CString ParseCommandLineForStartupFile(LPCWSTR sCommandLine)
{
    CString sStartupFile = sCommandLine;
    if (sStartupFile.GetLength() == 0)
    {
        return CString(L"");
    }
    if (sCommandLine[0] == L'/')
    {  // parameter
        return CString(L"");
    }

    // Extract the startup file or directory from the command line parameter
    // string
    int nHyphen = sStartupFile.Find(L'"');
    if (nHyphen == -1)
    {
        // not enclosed with "", use part until first space is found
        int nSpace = sStartupFile.Find(L' ');
        if (nSpace > 0)
        {
            sStartupFile = sStartupFile.Left(nSpace);
        }  // else we use the whole command line (as there is no space character
           // in it)
    }
    else
    {
        // enclosed in "", take first string enclosed in ""
        int nHyphenNext = sStartupFile.Find(L'"', nHyphen + 1);
        if (nHyphenNext > nHyphen)
        {
            sStartupFile =
                sStartupFile.Mid(nHyphen + 1, nHyphenNext - nHyphen - 1);
        }
    }
    // if it's a directory, add a trailing backslash
    if (sStartupFile.GetLength() > 0)
    {
        DWORD nAttributes = ::GetFileAttributes(sStartupFile);
        if (nAttributes != INVALID_FILE_ATTRIBUTES &&
            (nAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
        {
            if (sStartupFile[sStartupFile.GetLength() - 1] != L'\\')
            {
                sStartupFile += L'\\';
            }
        }
    }

    if (sStartupFile.Find(L'\\') == -1)
    {
        return L".\\" + sStartupFile;
    }

    return sStartupFile;
}

static int ParseCommandLineForAutostart(LPCWSTR sCommandLine)
{
    LPCWSTR sAutoStart = Helpers::stristr(sCommandLine, L"/slideshow");
    if (sAutoStart == NULL)
    {
        return 0;
    }
    int interval = _wtoi(sAutoStart + wcslen(L"/slideshow"));
    return (interval == 0) ? 5 : interval;
}

static bool ParseCommandLineForFullScreen(LPCWSTR sCommandLine)
{
    return Helpers::stristr(sCommandLine, L"/fullscreen") != NULL;
}

static bool ParseCommandLineForAutoExit(LPCWSTR sCommandLine)
{
    return Helpers::stristr(sCommandLine, L"/autoexit") != NULL;
}

static int ParseCommandLineForDisplayMonitor(LPCWSTR sCommandLine)
{
    LPCWSTR sMonitor = Helpers::stristr(sCommandLine, L"/monitor");
    if (sMonitor == NULL)
    {
        return -1;
    }
    return _wtoi(sMonitor + wcslen(L"/monitor"));
}

static Helpers::ESorting ParseCommandLineForSorting(LPCWSTR sCommandLine)
{
    LPCWSTR sSorting = Helpers::stristr(sCommandLine, L"/order");
    if (sSorting == NULL)
    {
        return Helpers::FS_Undefined;
    }
    LPCWSTR sSortingMode = sSorting + wcslen(L"/order");
    if (sSortingMode[0] != 0)
    {
        return (_totupper(sSortingMode[1]) == L'M')   ? Helpers::FS_LastModTime
               : (_totupper(sSortingMode[1]) == L'C') ? Helpers::FS_CreationTime
               : (_totupper(sSortingMode[1]) == L'N') ? Helpers::FS_FileName
               : (_totupper(sSortingMode[1]) == L'Z') ? Helpers::FS_Random
               : (_totupper(sSortingMode[1]) == L'S') ? Helpers::FS_FileSize
                                                      : Helpers::FS_Undefined;
    }
    return Helpers::FS_Undefined;
}

static Helpers::ETransitionEffect ParseCommandLineForSlideShowEffect(
    LPCWSTR sCommandLine)
{
    LPCWSTR sEffect = Helpers::stristr(sCommandLine, L"/effect");
    if (sEffect == NULL)
    {
        return (Helpers::ETransitionEffect)(-1);
    }
    sEffect += wcslen(L"/effect");
    if (*sEffect == 0)
    {
        return (Helpers::ETransitionEffect)(-1);
    }
    sEffect++;
    LPCWSTR posSpace = wcschr(sEffect, L' ');
    CString effect = (posSpace == NULL)
                         ? CString(sEffect)
                         : CString(sEffect, (int)(posSpace - sEffect));
    return Helpers::ConvertTransitionEffectFromString(effect);
}

static int ParseCommandLineForTransitionTime(LPCWSTR sCommandLine)
{
    LPCWSTR sTransitionTime =
        Helpers::stristr(sCommandLine, L"/transitiontime");
    if (sTransitionTime == NULL)
    {
        return 0;
    }
    return max(100,
               min(5000, _wtoi(sTransitionTime + wcslen(L"/transitiontime"))));
}

#ifdef DEBUG
static CRITICAL_SECTION s_lock;

static BOOL GenerateDump(EXCEPTION_POINTERS* pExceptionPointers)
{
    const WCHAR* szAppName = L"JPEGView";
    HANDLE hDumpFile;
    SYSTEMTIME stLocalTime;
    MINIDUMP_EXCEPTION_INFORMATION ExpParam;

    GetLocalTime(&stLocalTime);

    CString fileName;
    fileName.Format(L"%s\\%s-%04d%02d%02d-%02d%02d%02d-%ld-%ld.dmp",
                    Helpers::JPEGViewAppDataPath(), szAppName,
                    stLocalTime.wYear, stLocalTime.wMonth, stLocalTime.wDay,
                    stLocalTime.wHour, stLocalTime.wMinute, stLocalTime.wSecond,
                    GetCurrentProcessId(), GetCurrentThreadId());

    hDumpFile = ::CreateFile(fileName, GENERIC_READ | GENERIC_WRITE,
                             FILE_SHARE_WRITE | FILE_SHARE_READ, 0,
                             CREATE_ALWAYS, 0, 0);
    if (hDumpFile == INVALID_HANDLE_VALUE)
    {
        return FALSE;
    }

    ExpParam.ThreadId = GetCurrentThreadId();
    ExpParam.ExceptionPointers = pExceptionPointers;
    ExpParam.ClientPointers = TRUE;

    BOOL bOk = ::MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(),
                                   hDumpFile, MiniDumpWithDataSegs, &ExpParam,
                                   NULL, NULL);
    ::CloseHandle(hDumpFile);
    return bOk;
}

static LONG WINAPI CrashHandler(EXCEPTION_POINTERS* pExceptionInfo)
{
    ::EnterCriticalSection(&s_lock);
    if (GenerateDump(pExceptionInfo))
    {
        ::MessageBox(
            NULL,
            CString(L"Unhandled exception\nMinidump file written to:\n") +
                Helpers::JPEGViewAppDataPath(),
            L"Unhandled exception", MB_OK);
    }
    else
    {
        ::MessageBox(NULL, L"Unhandled exception\nError writing minidump file",
                     L"Error writing minidump", MB_OK);
    }
    ::LeaveCriticalSection(&s_lock);
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif

int WINAPI wWinMain(HINSTANCE hInstance,
                    HINSTANCE /*hPrevInstance*/,
                    LPWSTR lpstrCmdLine,
                    int /*nCmdShow*/)
{
    ::CoInitialize(NULL);

#ifdef DEBUG
    ::InitializeCriticalSection(&s_lock);

    ::SetUnhandledExceptionFilter(CrashHandler);
#endif

    // use the locale from the operating system, however for numeric
    // input/output always use 'C' locale with the OS locale the INI file can
    // not be read correctly (due to the different decimal point characters)
    _tsetlocale(LC_ALL, L"");
    _tsetlocale(LC_NUMERIC, L"C");

    srand(::GetTickCount());

    // this resolves ATL window thunking problem when Microsoft Layer for
    // Unicode (MSLU) is used
    ::DefWindowProc(NULL, 0, 0, 0L);

    AtlInitCommonControls(
        ICC_BAR_CLASSES);  // add flags to support other controls

    HRESULT hRes = _Module.Init(NULL, hInstance);
    ATLASSERT(SUCCEEDED(hRes));
    (void)hRes;

    CString sStartupFile = ParseCommandLineForStartupFile(lpstrCmdLine);
    int nAutostartSlideShow = (sStartupFile.GetLength() == 0)
                                  ? 0
                                  : ParseCommandLineForAutostart(lpstrCmdLine);
    bool bForceFullScreen = ParseCommandLineForFullScreen(lpstrCmdLine);
    bool bAutoExit = ParseCommandLineForAutoExit(lpstrCmdLine);
    Helpers::ESorting eSorting = ParseCommandLineForSorting(lpstrCmdLine);
    Helpers::ETransitionEffect eTransitionEffect =
        ParseCommandLineForSlideShowEffect(lpstrCmdLine);
    int nTransitionTime = ParseCommandLineForTransitionTime(lpstrCmdLine);
    int nDisplayMonitor = ParseCommandLineForDisplayMonitor(lpstrCmdLine);

    // Searches for other instances and terminates them
    bool bFileLoadedByExistingInstance = false;
    HANDLE hMutex = ::CreateMutex(NULL, FALSE, L"JPVMtX2869");
    if (::GetLastError() == ERROR_ALREADY_EXISTS)
    {
        ::EnumWindows((WNDENUMPROC)EnumWindowsProc, 0);
        if (_HWNDOtherInstance != NULL)
        {
            // Other instance found, allow it to take foreground and send the
            // filename to be loaded
            DWORD dwOtherPid = 0;
            ::GetWindowThreadProcessId(_HWNDOtherInstance, &dwOtherPid);
            if (dwOtherPid != 0)
            {
                ::AllowSetForegroundWindow(dwOtherPid);
            }
            COPYDATASTRUCT copyData{};
            copyData.dwData = KEY_MAGIC;
            copyData.cbData = (sStartupFile.GetLength() + 1) * sizeof(WCHAR);
            copyData.lpData = (LPVOID)(LPCWSTR)sStartupFile;
            ULONG_PTR result = 0;
            PDWORD_PTR resultPtr = &result;
            ::SendMessageTimeout(_HWNDOtherInstance, WM_COPYDATA, 0,
                                 (LPARAM)&copyData, 0, 250, resultPtr);
            bFileLoadedByExistingInstance = *resultPtr == (ULONG_PTR)KEY_MAGIC;
        }
    }

    int nRet = 0;
    // Run application
    if (!bFileLoadedByExistingInstance)
    {
        // Initialize GDI+
        Gdiplus::GdiplusStartupInput gdiplusStartupInput;
        ULONG_PTR gdiplusToken = 0;
        Gdiplus::Status gdiplusStatus =
            Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusStartupInput, NULL);

        DarkMode::Initialize(CSettingsProvider::This().DarkMode());

        CMainDlg dlgMain(bForceFullScreen);

        dlgMain.SetStartupInfo(sStartupFile, nAutostartSlideShow, eSorting,
                               eTransitionEffect, nTransitionTime, bAutoExit,
                               nDisplayMonitor);

        try
        {
            nRet = (int)dlgMain.DoModal();
            if (CSettingsProvider::This().StickyWindowSize() &&
                !dlgMain.IsFullScreenMode())
            {
                CSettingsProvider::This().SaveStickyWindowRect(
                    dlgMain.WindowRectOnClose(), dlgMain.IsMaximizedOnClose());
            }
            ::ShowCursor(TRUE);
        }
        catch (...)
        {
            ::ShowCursor(TRUE);
        }

        // Shut down GDI+
        if (gdiplusStatus == Gdiplus::Ok)
        {
            Gdiplus::GdiplusShutdown(gdiplusToken);
        }
    }

    if (hMutex != NULL)
    {
        ::CloseHandle(hMutex);
    }

    _Module.Term();
    ::CoUninitialize();

    return nRet;
}
