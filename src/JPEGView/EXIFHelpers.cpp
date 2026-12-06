#include "stdafx.h"
#include "EXIFHelpers.h"
#include "JPEGImage.h"
#include "EXIFReader.h"
#include <gdiplus.h>
#include <gdiplusimaging.h>

namespace EXIFHelpers
{

static void FindFiles(LPCWSTR sDirectory,
                      LPCWSTR sEnding,
                      std::list<CString>& fileList)
{
    CFindFile fileFind;
    CString sPattern = CString(sDirectory) + L'\\' + sEnding;
    if (fileFind.FindFile(sPattern))
    {
        fileList.push_back(fileFind.GetFilePath());
        while (fileFind.FindNextFile())
        {
            fileList.push_back(fileFind.GetFilePath());
        }
    }
}

bool SetModificationDate(LPCWSTR sFileName, const SYSTEMTIME& time)
{
    FILETIME ft = {};
    if (!::SystemTimeToFileTime(&time, &ft))
    {
        return false;
    }
    HANDLE hFile = ::CreateFile(sFileName, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                                OPEN_EXISTING, 0, NULL);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    BOOL bOk = ::SetFileTime(hFile, NULL, NULL, &ft);
    ::CloseHandle(hFile);
    return bOk != FALSE;
}

bool SetModificationDateToEXIF(LPCWSTR sFileName, CJPEGImage* pImage)
{
    if (pImage->GetEXIFReader() == NULL ||
        !pImage->GetEXIFReader()->GetAcquisitionTimePresent())
    {
        return false;
    }
    SYSTEMTIME st = pImage->GetEXIFReader()->GetAcquisitionTime();
    SYSTEMTIME utcTime = {};
    // EXIF times are always local times, convert to UTC
    TIME_ZONE_INFORMATION tzi = {};
    ::GetTimeZoneInformation(&tzi);
    if (!::TzSpecificLocalTimeToSystemTime(&tzi, &st, &utcTime))
    {
        return false;
    }
    return SetModificationDate(sFileName, utcTime);
}

bool SetModificationDateToEXIF(LPCWSTR sFileName)
{
    bool bSuccess = false;
    Gdiplus::Bitmap* pBitmap = new Gdiplus::Bitmap(sFileName);
    if (pBitmap->GetLastStatus() == Gdiplus::Ok)
    {
        int nSize = pBitmap->GetPropertyItemSize(PropertyTagExifDTOrig);
        if (nSize > 0)
        {
            Gdiplus::PropertyItem* pItem =
                (Gdiplus::PropertyItem*)malloc((size_t)nSize);
            if (pItem != NULL)
            {
                if (pBitmap->GetPropertyItem(PropertyTagExifDTOrig, nSize,
                                             pItem) == Gdiplus::Ok &&
                    pItem->value != NULL && pItem->length > 0)
                {
                    SYSTEMTIME time = {};
                    int nStrLen =
                        (int)strnlen((const char*)pItem->value, pItem->length);
                    if (CEXIFReader::ParseDateString(
                            time, CString((LPCSTR)pItem->value, nStrLen)))
                    {
                        delete pBitmap;
                        pBitmap = NULL;  // else the file is locked
                        TIME_ZONE_INFORMATION tzi = {};
                        SYSTEMTIME utcTime = {};
                        ::GetTimeZoneInformation(&tzi);
                        if (::TzSpecificLocalTimeToSystemTime(&tzi, &time,
                                                              &utcTime))
                        {
                            bSuccess = SetModificationDate(sFileName, utcTime);
                        }
                    }
                }
                free(pItem);
            }
        }
    }
    delete pBitmap;
    return bSuccess;
}

EXIFResult SetModificationDateToEXIFAllFiles(LPCWSTR sDirectory)
{
    std::list<CString> listFileNames;
    FindFiles(sDirectory, L"*.jpg", listFileNames);
    FindFiles(sDirectory, L"*.jpeg", listFileNames);

    int nNumFailed = 0;
    std::list<CString>::iterator iter;
    for (iter = listFileNames.begin(); iter != listFileNames.end(); iter++)
    {
        if (!SetModificationDateToEXIF(*iter))
        {
            nNumFailed++;
        }
    }

    EXIFResult result;
    result.NumberOfSucceededFiles = (int)listFileNames.size() - nNumFailed;
    result.NumberOfFailedFiles = nNumFailed;
    return result;
}

}  // namespace EXIFHelpers