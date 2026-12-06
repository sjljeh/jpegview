#pragma once

// Message posted when image (of any format, not only JPEG) has finished
// loading. LPARAM is the request handle to retrieve the image
#define WM_IMAGE_LOAD_COMPLETED (WM_APP + 6)

// Message posted when the currently shown imae has been changed on disk and
// needs to be reloaded
#define WM_DISPLAYED_FILE_CHANGED_ON_DISK (WM_APP + 7)

// Message posted when the files in the current directory have been added or
// removed and thus the list of images in the directory needs to be reloaded
#define WM_ACTIVE_DIRECTORY_FILELIST_CHANGED (WM_APP + 8)

// Posted to main dialog for asynchronously loading the image with file name
// CMainDlg::m_sStartupFile
#define WM_LOAD_FILE_ASYNCH (WM_APP + 24)

// Posted to main dialog when an async SSIMULACRA2 quality comparison or
// reference image load has finished. LPARAM is the request ID.
#define WM_QUALITY_COMPARE_COMPLETED (WM_APP + 25)

// Posted to main dialog when an async Export Wizard size / SSIMULACRA2
// estimation job has finished. LPARAM is the request ID.
#define WM_EXPORT_ESTIMATE_COMPLETED (WM_APP + 26)

#define KEY_MAGIC 2978465