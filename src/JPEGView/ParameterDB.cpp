#include "stdafx.h"
#include "ParameterDB.h"
#include "SettingsProvider.h"
#include "HistogramCorr.h"
#include "Helpers.h"
#include "NLS.h"
#include <math.h>
#include <shlobj.h>

const WCHAR PARAM_DB_NAME[] = L"ParamDB.db";
const uint32 MAGIC_HEADER_1 = 0xe8d2862a;
const uint32 MAGIC_HEADER_2 = 0xb651e752;
const uint32 DB_FILE_VERSION = 2;
const uint32 MAX_DB_FILE_SIZE = sizeof(CParameterDBEntry) * 1024 *
                                200;  // 6 MB, enough room for 200000 entries

/////////////////////////////////////////////////////////////////////////////////////////////
// Error handling helpers
/////////////////////////////////////////////////////////////////////////////////////////////

enum EFileError
{
    errorOpenFailed,
    errorHeaderInvalid,
    errorWriteFailed,
    errorReadFailed,
    errorTooLarge,
    errorVersion,
    errorRenameFailed
};

struct ParameterDBFileError
{
    bool hasError;
    EFileError eError;
    CString sFileName;
    DWORD lastError;

    ParameterDBFileError()
        : hasError(false), eError(errorOpenFailed), lastError(0)
    {
    }
};

static void RecordErrorAndCloseHandle(ParameterDBFileError& errorInfo,
                                      EFileError eError,
                                      LPCWSTR sParamDBName,
                                      HANDLE hFile)
{
    errorInfo.lastError = ::GetLastError();
    errorInfo.eError = eError;
    errorInfo.sFileName = sParamDBName;
    errorInfo.hasError = true;

    if (hFile != NULL && hFile != INVALID_HANDLE_VALUE)
    {
        ::CloseHandle(hFile);
    }
}

static void ShowFileError(const ParameterDBFileError& errorInfo, HWND hWnd)
{
    if (!errorInfo.hasError)
    {
        return;
    }
    CString sError;
    bool bLastError = false;
    switch (errorInfo.eError)
    {
        case errorOpenFailed:
            sError.Format(
                CNLS::GetString(L"Parameter DB file '%s' could not be opened!"),
                (LPCWSTR)errorInfo.sFileName);
            bLastError = true;
            break;
        case errorHeaderInvalid:
            sError.Format(
                CNLS::GetString(
                    L"Parameter DB file '%s' is not valid (invalid header)!"),
                (LPCWSTR)errorInfo.sFileName);
            bLastError = false;
            break;
        case errorWriteFailed:
            sError.Format(
                CNLS::GetString(L"Cannot write to parameter DB file '%s'!"),
                (LPCWSTR)errorInfo.sFileName);
            bLastError = true;
            break;
        case errorReadFailed:
            sError.Format(
                CNLS::GetString(L"Cannot read from parameter DB file '%s'!"),
                (LPCWSTR)errorInfo.sFileName);
            bLastError = true;
            break;
        case errorTooLarge:
            sError.Format(CNLS::GetString(L"Cannot read parameter DB file '%s' "
                                          L"because it is too large!"),
                          (LPCWSTR)errorInfo.sFileName);
            bLastError = false;
            break;
        case errorVersion:
            sError.Format(
                CNLS::GetString(L"The parameter DB file '%s' has been created "
                                L"by a newer version of JPEGView!"),
                (LPCWSTR)errorInfo.sFileName);
            bLastError = false;
            break;
        case errorRenameFailed:
            sError.Format(
                CNLS::GetString(L"The old parameter DB file '%s' could not be "
                                L"renamed during conversion to new format!"),
                (LPCWSTR)errorInfo.sFileName);
            bLastError = true;
            break;
    }
    if (bLastError)
    {
        LPWSTR lpMsgBuf = NULL;
        DWORD nChars = ::FormatMessage(
            FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                FORMAT_MESSAGE_IGNORE_INSERTS,
            NULL, errorInfo.lastError,
            MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), (LPWSTR)&lpMsgBuf, 0,
            NULL);
        if (nChars > 0 && lpMsgBuf != NULL)
        {
            sError += L"\n";
            sError += CNLS::GetString(L"Reason:");
            sError += L" ";
            sError += lpMsgBuf;
            ::LocalFree(lpMsgBuf);
        }
    }

    ::MessageBox(hWnd, sError, CNLS::GetString(L"Parameter DB error"),
                 MB_OK | MB_ICONSTOP);
}

// check the header of the parameter DB file
static bool CheckHeader(HANDLE hFile, uint32& nVersion)
{
    DWORD numRead = 0;
    ParameterDBHeader header{};
    BOOL bReadOk =
        ::ReadFile(hFile, &header, sizeof(ParameterDBHeader), &numRead, NULL);
    bool bHeaderOk = bReadOk && numRead == sizeof(ParameterDBHeader);
    if (bHeaderOk)
    {
        bHeaderOk = (header.nZero1 == 0 && header.nZero2 == 0 &&
                     header.nMagic1 == MAGIC_HEADER_1 &&
                     header.nMagic2 == MAGIC_HEADER_2);
        nVersion = header.nVersion;
    }
    return bHeaderOk;
}

/////////////////////////////////////////////////////////////////////////////////////////////
// CParameterDBEntry
/////////////////////////////////////////////////////////////////////////////////////////////

CParameterDBEntry::CParameterDBEntry()
{
    memset(this, 0, sizeof(CParameterDBEntry));
}

void CParameterDBEntry::InitFromProcessParams(
    const CImageProcessingParams& processParams,
    EProcessingFlags eFlags,
    const CRotationParams& rotationParams)
{
    contrast = Convert((float)processParams.Contrast, -0.5f, 0.5f, false);
    brightness = Convert((float)processParams.Gamma, 0.5f, 2.0f, false);
    saturation = ConvertSigned((float)processParams.Saturation - 1, 1.0f);
    sharpen = Convert((float)processParams.Sharpen, 0.0f, 0.5f, false);
    lightenShadows =
        Convert((float)processParams.LightenShadows, 0.0f, 1.0f, false);
    darkenHighlights =
        Convert((float)processParams.DarkenHighlights, 0.0f, 1.0f, false);
    lightenShadowSteepness =
        Convert((float)processParams.LightenShadowSteepness, 0.0f, 1.0f, false);
    colorCorrection =
        Convert((float)processParams.ColorCorrectionFactor, -0.5f, 0.5f, false);
    contrastCorrection = Convert((float)processParams.ContrastCorrectionFactor,
                                 0.0f, 1.0f, false);
    cyanRed = Convert((float)processParams.CyanRed, -1.0f, 1.0f, false);
    magentaGreen =
        Convert((float)processParams.MagentaGreen, -1.0f, 1.0f, false);
    yellowBlue = Convert((float)processParams.YellowBlue, -1.0f, 1.0f, false);

    flags = 0;
    if (GetProcessingFlag(eFlags, PFLAG_AutoContrast))
    {
        flags |= 1;
    }
    if (GetProcessingFlag(eFlags, PFLAG_LDC))
    {
        flags |= 2;
    }
    if (GetProcessingFlag(eFlags, PFLAG_HighQualityResampling))
    {
        flags |= 4;
    }

    if (rotationParams.Rotation == 90)
    {
        flags |= 8;
    }
    else if (rotationParams.Rotation == 180)
    {
        flags |= 16;
    }
    else if (rotationParams.Rotation == 270)
    {
        flags |= 24;
    }
    if (GetRotationFlag(rotationParams.Flags, RFLAG_AutoCrop))
    {
        flags |= 64;
    }
    if (GetRotationFlag(rotationParams.Flags, RFLAG_KeepAspectRatio))
    {
        flags |= 128;
    }
    double dNormRot =
        fmod(fmod(rotationParams.FreeRotation, 360.0) + 360.0, 360.0);
    freeRotation = (uint16)(dNormRot * 100.0 + 0.5);

    float* pCorrections = CSettingsProvider::This().ColorCorrectionAmounts();
    for (int i = 0; i < 6; i++)
    {
        colorCorrectionAmount[i] = Convert(pCorrections[i], 0.0f, 1.0f, false);
    }
    memset(reserved, 0, sizeof(reserved));
}

void CParameterDBEntry::WriteToProcessParams(
    CImageProcessingParams& processParams,
    EProcessingFlags& eFlags,
    CRotationParams& rotationParams) const
{
    processParams.Contrast = Convert(contrast, -0.5f, 0.5f, false);
    processParams.Gamma = Convert(brightness, 0.5f, 2.0f, false);
    processParams.Saturation = ConvertSigned(saturation, 1.0f) + 1;
    processParams.Sharpen = Convert(sharpen, 0.0f, 0.5f, false);
    processParams.LightenShadows = Convert(lightenShadows, 0.0f, 1.0f, false);
    processParams.DarkenHighlights =
        Convert(darkenHighlights, 0.0f, 1.0f, false);
    processParams.LightenShadowSteepness =
        Convert(lightenShadowSteepness, 0.0f, 1.0f, false);
    processParams.ColorCorrectionFactor =
        Convert(colorCorrection, -0.5f, 0.5f, false);
    processParams.ContrastCorrectionFactor =
        Convert(contrastCorrection, 0.0f, 1.0f, false);
    processParams.CyanRed = Convert(cyanRed, -1.0f, 1.0f, false);
    processParams.MagentaGreen = Convert(magentaGreen, -1.0f, 1.0f, false);
    processParams.YellowBlue = Convert(yellowBlue, -1.0f, 1.0f, false);

    eFlags = SetProcessingFlag(eFlags, PFLAG_AutoContrast, (flags & 1) != 0);
    eFlags = SetProcessingFlag(eFlags, PFLAG_LDC, (flags & 2) != 0);
    eFlags = SetProcessingFlag(eFlags, PFLAG_HighQualityResampling,
                               (flags & 4) != 0);

    if ((flags & 24) == 0)
    {
        rotationParams.Rotation = 0;
    }
    else if ((flags & 24) == 8)
    {
        rotationParams.Rotation = 90;
    }
    else if ((flags & 24) == 16)
    {
        rotationParams.Rotation = 180;
    }
    else if ((flags & 24) == 24)
    {
        rotationParams.Rotation = 270;
    }
    rotationParams.Flags = SetRotationFlag(rotationParams.Flags, RFLAG_AutoCrop,
                                           (flags & 64) != 0);
    rotationParams.Flags = SetRotationFlag(
        rotationParams.Flags, RFLAG_KeepAspectRatio, (flags & 128) != 0);
    rotationParams.FreeRotation = (freeRotation > 18000)
                                      ? freeRotation * 0.01 - 360
                                      : freeRotation * 0.01;
}

void CParameterDBEntry::InitGeometricParams(CSize sourceSize,
                                            double fZoom,
                                            CPoint offsets,
                                            CSize targetSize,
                                            bool bStoreRelativeToScreenSize)
{
    CSize zoomSourceSize = CSize((int)(sourceSize.cx * fZoom + 0.5f),
                                 (int)(sourceSize.cy * fZoom + 0.5f));
    CRect rectSource(CPoint(-zoomSourceSize.cx / 2, -zoomSourceSize.cy / 2),
                     CSize(zoomSourceSize.cx, zoomSourceSize.cy));
    rectSource.OffsetRect(offsets);
    CRect rectTarget(CPoint(-targetSize.cx / 2, -targetSize.cy / 2),
                     CSize(targetSize.cx, targetSize.cy));

    if (rectSource.Width() == 0 || rectTarget.Width() == 0 ||
        rectSource.Height() == 0 || rectTarget.Height() == 0)
    {
        assert(false);
        return;
    }

    if (bStoreRelativeToScreenSize)
    {
        flags |= 32;
    }

    // Target values are in (-32767, 0) if scaled image is smaller than screen
    // and in (0, 32767) if scaled image is larger than screen. In case A, the
    // values denote the fraction of the screen that the scaled image uses, in
    // case B the values denote the fraction of the image that is visible.

    int nStartX, nEndX;
    if (rectTarget.Width() > rectSource.Width())
    {
        nStartX =
            -32767 * (rectSource.left - rectTarget.left) / rectTarget.Width();
        nEndX =
            -32767 * (rectSource.right - rectTarget.left) / rectTarget.Width();
        nStartX = max(-32767, min(0, nStartX));
        nEndX = max(-32767, min(0, nEndX));
    }
    else
    {
        nStartX =
            32767 * (rectTarget.left - rectSource.left) / rectSource.Width();
        nEndX =
            32767 * (rectTarget.right - rectSource.left) / rectSource.Width();
        nStartX = max(0, min(32767, nStartX));
        nEndX = max(0, min(32767, nEndX));
    }

    int nStartY, nEndY;
    if (rectTarget.Height() > rectSource.Height())
    {
        nStartY =
            -32767 * (rectSource.top - rectTarget.top) / rectTarget.Height();
        nEndY =
            -32767 * (rectSource.bottom - rectTarget.top) / rectTarget.Height();
        nStartY = max(-32767, min(0, nStartY));
        nEndY = max(-32767, min(0, nEndY));
    }
    else
    {
        nStartY =
            32767 * (rectTarget.top - rectSource.top) / rectSource.Height();
        nEndY =
            32767 * (rectTarget.bottom - rectSource.top) / rectSource.Height();
        nStartY = max(0, min(32767, nStartY));
        nEndY = max(0, min(32767, nEndY));
    }

    zoomRectLeft = (int16)nStartX;
    zoomRectTop = (int16)nStartY;
    zoomRectRigth = (int16)nEndX;
    zoomRectBottom = (int16)nEndY;
}

void CParameterDBEntry::WriteToGeometricParams(double& fZoom,
                                               CPoint& offsets,
                                               CSize imageSize,
                                               CSize windowSize)
{
    if (!HasZoomOffsetStored())
    {
        return;  // no zoom is stored
    }

    double fOldZoom = fZoom;
    if (zoomRectRigth < 0 && zoomRectBottom < 0)
    {
        offsets = CPoint(0, 0);
        if ((float)imageSize.cx / imageSize.cy <
            (float)windowSize.cx / windowSize.cy)
        {
            // Height is dominating
            fZoom = windowSize.cy *
                    ((double)(-zoomRectBottom + zoomRectTop) / 32767) /
                    imageSize.cy;
        }
        else
        {
            // Width is dominating
            fZoom = windowSize.cx *
                    ((double)(-zoomRectRigth + zoomRectLeft) / 32767) /
                    imageSize.cx;
        }
        if (fZoom < 0.01 || fZoom > 40)
        {
            fZoom = fOldZoom;
        }
        return;
    }

    float fSectionW = imageSize.cx * (zoomRectRigth - zoomRectLeft) / 32767.0f;
    float fSectionH = imageSize.cy * (zoomRectBottom - zoomRectTop) / 32767.0f;
    if (zoomRectRigth < 0)
    {
        fSectionW = (float)imageSize.cx;
    }
    else if (zoomRectBottom < 0)
    {
        fSectionH = (float)imageSize.cy;
    }
    bool bTakeW =
        ((float)windowSize.cx / windowSize.cy < fSectionW / fSectionH);
    if (bTakeW)
    {
        // Width is dominating
        fZoom = windowSize.cx / fSectionW;
    }
    else
    {
        // Height is dominating
        fZoom = windowSize.cy / fSectionH;
    }
    if (fZoom < 0.01 || fZoom > 40)
    {
        fZoom = fOldZoom;
        return;
    }

    int nOffsetX = 0;
    if (zoomRectRigth >= 0)
    {
        double fZoomedImageSX = fZoom * imageSize.cx;
        int nZoomRectMiddleX = (zoomRectRigth + zoomRectLeft) / 2;
        nOffsetX = Helpers::RoundToInt(fZoomedImageSX * 0.5 -
                                       fZoomedImageSX *
                                           (double)nZoomRectMiddleX / 32767);
    }
    int nOffsetY = 0;
    if (zoomRectBottom >= 0)
    {
        double fZoomedImageSY = fZoom * imageSize.cy;
        int nZoomRectMiddleY = (zoomRectBottom + zoomRectTop) / 2;
        nOffsetY = Helpers::RoundToInt(fZoomedImageSY * 0.5 -
                                       fZoomedImageSY *
                                           (double)nZoomRectMiddleY / 32767);
    }
    offsets = CPoint(nOffsetX, nOffsetY);
}

void CParameterDBEntry::GetColorCorrectionAmounts(float corrections[6]) const
{
    for (int i = 0; i < 6; i++)
    {
        corrections[i] = Convert(colorCorrectionAmount[i], 0.0f, 1.0f, false);
    }
}

uint8 CParameterDBEntry::Convert(float value,
                                 float lowerLimit,
                                 float upperLimit,
                                 bool isLog10) const
{
    if (isLog10)
    {
        value = log10f(value);
    }
    value = max(lowerLimit, min(upperLimit, value));
    return (uint8)(0.5f +
                   255 * (value - lowerLimit) / (upperLimit - lowerLimit));
}

float CParameterDBEntry::Convert(uint8 value,
                                 float lowerLimit,
                                 float upperLimit,
                                 bool isLog10) const
{
    float fValue = value * (upperLimit - lowerLimit) / 255.0f + lowerLimit;
    if (isLog10)
    {
        fValue = powf(fValue, 10);
    }
    return fValue;
}

int8 CParameterDBEntry::ConvertSigned(float value, float range) const
{
    value = max(-range, min(range, value));
    return (int8)min(127, Helpers::RoundToInt(128 * value / range));
}

float CParameterDBEntry::ConvertSigned(int8 value, float range) const
{
    return range * value / 128.0f;
}

bool CParameterDBEntry::HasZoomOffsetStored() const
{
    if (zoomRectRigth == zoomRectLeft || zoomRectBottom == zoomRectTop)
    {
        return false;  // no zoom is stored
    }
    return true;
}

/////////////////////////////////////////////////////////////////////////////////////////////
// CParameterDB
/////////////////////////////////////////////////////////////////////////////////////////////

CParameterDB& CParameterDB::This()
{
    static CParameterDB* pInstance = new CParameterDB();
    return *pInstance;
}

CString CParameterDB::GetParamDBName()
{
    return CString(Helpers::JPEGViewAppDataPath()) + PARAM_DB_NAME;
}

bool CParameterDB::IsEmpty()
{
    Helpers::CAutoCriticalSection lock(m_csDBLock);
    return m_blockList.size() == 0;
}

bool CParameterDB::FindEntry(__int64 nHash, CParameterDBEntry& outEntry)
{
    if (nHash == 0)
    {
        return false;
    }

    // Acquire lock before modifying the class
    Helpers::CAutoCriticalSection lock(m_csDBLock);

    // maintain the least recently used entry for fast access
    if (nHash == m_LRUHash)
    {
        if (m_pLRUEntry != NULL)
        {
            outEntry = *m_pLRUEntry;
            return true;
        }
        return false;
    }
    int notUsed;
    CParameterDBEntry* pEntry = FindEntryInternal(nHash, notUsed);
    m_LRUHash = nHash;
    m_pLRUEntry = pEntry;
    if (pEntry != NULL)
    {
        outEntry = *pEntry;
        return true;
    }
    return false;
}

bool CParameterDB::DeleteEntry(__int64 nHash)
{
    ParameterDBFileError errorInfo;
    bool bResult = false;
    {
        // Acquire lock before modifying the class
        Helpers::CAutoCriticalSection lock(m_csDBLock);

        if (nHash == m_LRUHash)
        {
            m_LRUHash = 0;
            m_pLRUEntry = NULL;
        }
        int nIndex = -1;
        CParameterDBEntry* pEntry = FindEntryInternal(nHash, nIndex);
        if (pEntry != NULL)
        {
            pEntry->SetHash(0);
            if (!SaveToFile(nIndex, *pEntry, errorInfo))
            {
                // restore...
                pEntry->SetHash(nHash);
            }
            else
            {
                bResult = true;
            }
        }
    }
    if (errorInfo.hasError)
    {
        ShowFileError(errorInfo, NULL);
    }
    return bResult;
}

bool CParameterDB::AddEntry(const CParameterDBEntry& newEntry)
{
    ParameterDBFileError errorInfo;
    bool bResult = false;
    {
        // Acquire lock before modifying the class
        Helpers::CAutoCriticalSection lock(m_csDBLock);

        int nIndex = -1;
        CParameterDBEntry* pNewEntry =
            FindEntryInternal(newEntry.GetHash(), nIndex);
        bool bExisting = (pNewEntry != NULL);
        CParameterDBEntry previousEntry;
        if (bExisting)
        {
            previousEntry = *pNewEntry;
        }
        else
        {
            pNewEntry = AllocateNewEntry(nIndex);
        }
        *pNewEntry = newEntry;
        if (!SaveToFile(nIndex, *pNewEntry, errorInfo))
        {
            // restore previous state
            if (bExisting)
            {
                *pNewEntry = previousEntry;
            }
            else
            {
                pNewEntry->SetHash(0);
            }
        }
        else
        {
            m_LRUHash = pNewEntry->GetHash();
            m_pLRUEntry = pNewEntry;
            bResult = true;
        }
    }
    if (errorInfo.hasError)
    {
        ShowFileError(errorInfo, NULL);
    }
    return bResult;
}

bool CParameterDB::MergeParamDB(LPCWSTR sParamDBName, HWND hWnd)
{
    ParameterDBFileError errorInfo;
    DBBlock* pBlock = LoadFromFile(CString(sParamDBName), false, errorInfo);
    if (errorInfo.hasError)
    {
        ShowFileError(errorInfo, hWnd);
    }
    if (pBlock == NULL)
    {
        return false;
    }

    // Check for conflicting entries under lock, then prompt outside lock to
    // avoid AB/BA deadlock
    bool bHasConflict = false;
    {
        Helpers::CAutoCriticalSection lock(m_csDBLock);
        for (int i = 0; i < pBlock->UsedEntries; i++)
        {
            __int64 nThisHash = pBlock->Block[i].GetHash();
            if (nThisHash != 0)
            {
                int notUsed;
                if (FindEntryInternal(nThisHash, notUsed) != NULL)
                {
                    bHasConflict = true;
                    break;
                }
            }
        }
    }

    bool bPreserve = true;
    if (bHasConflict)
    {
        bPreserve =
            IDYES ==
            ::MessageBox(
                hWnd,
                CString(
                    CNLS::GetString(L"The imported param DB contains entries "
                                    L"already present in active param DB.")) +
                    L"\n" +
                    CNLS::GetString(
                        L"Shall existing entries be preserved (Yes) or be "
                        L"overwritten by the imported entries (No)?"),
                CNLS::GetString(L"Conflicting entries in Param DB"),
                MB_YESNO | MB_ICONQUESTION);
    }

    bool bResult = false;
    {
        // Acquire lock before modifying the class
        Helpers::CAutoCriticalSection lock(m_csDBLock);

        for (int i = 0; i < pBlock->UsedEntries; i++)
        {
            __int64 nThisHash = pBlock->Block[i].GetHash();
            if (nThisHash != 0)
            {
                int notUsed;
                CParameterDBEntry* pEntry =
                    FindEntryInternal(nThisHash, notUsed);
                if (pEntry != NULL)
                {
                    if (!bPreserve)
                    {
                        *pEntry = pBlock->Block[i];
                    }
                }
                else
                {
                    // Entry to be merged not in parameter DB
                    pEntry = AllocateNewEntry(notUsed);
                    *pEntry = pBlock->Block[i];
                }
            }
        }
        m_LRUHash = 0;
        m_pLRUEntry = NULL;

        CParameterDBEntry dummy;
        bResult = SaveToFile(-1, dummy, errorInfo);  // this saves all entries
    }

    delete[] pBlock->Block;
    delete pBlock;

    if (errorInfo.hasError)
    {
        ShowFileError(errorInfo, hWnd);
    }
    return bResult;
}

void CParameterDB::BackupParamDB(HWND hWnd)
{
    CFileDialog fileDlg(
        FALSE, L".db", L"ParamDBBackup.db",
        OFN_EXPLORER | OFN_ENABLESIZING | OFN_HIDEREADONLY |
            OFN_NOREADONLYRETURN,
        Helpers::CReplacePipe(CString(L"Param DB (*.db)|*.db|") +
                              CNLS::GetString(L"All Files") + L"|*.*|"),
        hWnd);
    WCHAR buff[MAX_PATH] = {};
    if (SUCCEEDED(::SHGetFolderPath(NULL, CSIDL_PERSONAL, NULL,
                                    SHGFP_TYPE_CURRENT, buff)))
    {
        fileDlg.m_ofn.lpstrInitialDir = buff;
    }
    if (IDOK == fileDlg.DoModal(hWnd))
    {
        if (!::CopyFile(GetParamDBName(), fileDlg.m_szFileName, TRUE))
        {
            DWORD lastError = ::GetLastError();
            LPWSTR lpMsgBuf = NULL;
            DWORD nChars = ::FormatMessage(
                FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                    FORMAT_MESSAGE_IGNORE_INSERTS,
                NULL, lastError, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                (LPWSTR)&lpMsgBuf, 0, NULL);
            CString sMsg;
            sMsg.Format(
                CNLS::GetString(
                    L"Copying parameter DB to file '%s' failed. Reason: %s"),
                fileDlg.m_szFileName,
                (nChars > 0 && lpMsgBuf != NULL) ? lpMsgBuf : L"");
            ::MessageBox(hWnd, sMsg, L"JPEGView", MB_OK | MB_ICONERROR);
            if (lpMsgBuf != NULL)
            {
                ::LocalFree(lpMsgBuf);
            }
        }
    }
}

void CParameterDB::RestoreParamDB(HWND hWnd)
{
    CFileDialog fileDlg(
        TRUE, L".db", L"ParamDBBackup.db",
        OFN_EXPLORER | OFN_ENABLESIZING | OFN_HIDEREADONLY,
        Helpers::CReplacePipe(CString(L"Param DB (*.db)|*.db|") +
                              CNLS::GetString(L"All Files") + L"|*.*|"),
        hWnd);
    WCHAR buff[MAX_PATH] = {};
    if (SUCCEEDED(::SHGetFolderPath(NULL, CSIDL_PERSONAL, NULL,
                                    SHGFP_TYPE_CURRENT, buff)))
    {
        fileDlg.m_ofn.lpstrInitialDir = buff;
    }
    fileDlg.m_ofn.lpstrTitle =
        CNLS::GetString(L"Select parameter DB to restore");
    if (IDOK == fileDlg.DoModal(hWnd))
    {
        MergeParamDB(fileDlg.m_szFileName, hWnd);
    }
}

/////////////////////////////////////////////////////////////////////////////////////////////
// Private
/////////////////////////////////////////////////////////////////////////////////////////////

CParameterDB::CParameterDB(void) : m_csDBLock{}
{
    ::InitializeCriticalSection(&m_csDBLock);

    m_LRUHash = 0;
    m_pLRUEntry = NULL;
    ParameterDBFileError errorInfo;
    DBBlock* pBlock = LoadFromFile(GetParamDBName(), true, errorInfo);
    if (errorInfo.hasError)
    {
        ShowFileError(errorInfo, NULL);
    }
    if (pBlock != NULL)
    {
        if (pBlock->UsedEntries > 0)
        {
            m_blockList.push_back(pBlock);
        }
        else
        {
            delete[] pBlock->Block;
            delete pBlock;
        }
    }
}

CParameterDB::~CParameterDB(void)
{
    // not implemented, never deleted (singleton)
}

CParameterDBEntry* CParameterDB::FindEntryInternal(__int64 nHash, int& nIndex)
{
    nIndex = -1;
    std::list<DBBlock*>::iterator iter;
    for (iter = m_blockList.begin(); iter != m_blockList.end(); iter++)
    {
        DBBlock* pCurrentBlock = *iter;
        for (int i = 0; i < pCurrentBlock->UsedEntries; i++)
        {
            nIndex++;
            __int64 nThisHash = pCurrentBlock->Block[i].GetHash();
            if (nThisHash != 0 && nThisHash == nHash)
            {
                return &(pCurrentBlock->Block[i]);
            }
        }
    }
    return NULL;
}

CParameterDBEntry* CParameterDB::AllocateNewEntry(int& nIndex)
{
    const int BLOCK_SIZE = 64;
    // First try to find a free entry, marked by a hash of 0
    nIndex = -1;
    std::list<DBBlock*>::iterator iter;
    for (iter = m_blockList.begin(); iter != m_blockList.end(); iter++)
    {
        DBBlock* pCurrentBlock = *iter;
        for (int i = 0; i < pCurrentBlock->BlockLen; i++)
        {
            nIndex++;
            if (i >= pCurrentBlock->UsedEntries ||
                pCurrentBlock->Block[i].GetHash() == 0)
            {
                pCurrentBlock->UsedEntries =
                    max(i + 1, pCurrentBlock->UsedEntries);
                return &(pCurrentBlock->Block[i]);
            }
        }
    }
    // No free entry found, create new block
    DBBlock* pBlock = new DBBlock();
    pBlock->Block = new CParameterDBEntry[BLOCK_SIZE];
    pBlock->BlockLen = BLOCK_SIZE;
    pBlock->UsedEntries = 1;
    memset(pBlock->Block, 0, sizeof(CParameterDBEntry) * BLOCK_SIZE);
    m_blockList.push_back(pBlock);
    nIndex++;
    return &(pBlock->Block[0]);
}

CParameterDB::DBBlock* CParameterDB::LoadFromFile(
    const CString& sParamDBName,
    bool bConvertOldFormats,
    ParameterDBFileError& errorInfo)
{
    // file does not exist - no error
    if (::GetFileAttributes(sParamDBName) == INVALID_FILE_ATTRIBUTES)
    {
        return NULL;
    }

    // file exists, open it
    HANDLE hFile = ::CreateFile(sParamDBName, GENERIC_READ, 0, NULL,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        RecordErrorAndCloseHandle(errorInfo, errorOpenFailed, sParamDBName, 0);
        return NULL;
    }

    uint32 nVersion;
    if (!CheckHeader(hFile, nVersion))
    {
        RecordErrorAndCloseHandle(errorInfo, errorHeaderInvalid, sParamDBName,
                                  hFile);
        return NULL;
    }

    // check version and convert if possible and requested
    if (nVersion == 1)
    {
        if (bConvertOldFormats)
        {
            // convert parameter DB file
            if (ConvertVersion1To2(hFile, sParamDBName, errorInfo))
            {
                return LoadFromFile(sParamDBName, false, errorInfo);
            }
            else
            {
                return NULL;
            }
        }
        else
        {
            RecordErrorAndCloseHandle(errorInfo, errorHeaderInvalid,
                                      sParamDBName, hFile);
            return NULL;
        }
    }
    else if (nVersion > DB_FILE_VERSION)
    {
        RecordErrorAndCloseHandle(errorInfo, errorHeaderInvalid, sParamDBName,
                                  hFile);
        return NULL;
    }

    // Check if file is too large or too small
    __int64 nFileSize = Helpers::GetFileSize(hFile);
    if (nFileSize > MAX_DB_FILE_SIZE)
    {
        RecordErrorAndCloseHandle(errorInfo, errorTooLarge, sParamDBName,
                                  hFile);
        return NULL;
    }
    if (nFileSize < (__int64)sizeof(ParameterDBHeader))
    {
        RecordErrorAndCloseHandle(errorInfo, errorHeaderInvalid, sParamDBName,
                                  hFile);
        return NULL;
    }
    int nBlocks = (int)((uint32)(nFileSize - sizeof(ParameterDBHeader)) /
                        sizeof(CParameterDBEntry));

    // if not, read whole file into one block
    DBBlock* pBlock = new DBBlock();
    if (nBlocks == 0)
    {
        pBlock->Block = NULL;
        pBlock->BlockLen = 0;
        pBlock->UsedEntries = 0;
        ::CloseHandle(hFile);
        return pBlock;
    }
    pBlock->Block = new CParameterDBEntry[nBlocks];
    pBlock->BlockLen = nBlocks;
    DWORD numRead = 0;
    BOOL bReadOk = ::ReadFile(hFile, pBlock->Block,
                              (DWORD)(sizeof(CParameterDBEntry) * nBlocks),
                              &numRead, NULL);
    if (!bReadOk || numRead == 0)
    {
        RecordErrorAndCloseHandle(errorInfo, errorReadFailed, sParamDBName,
                                  hFile);
        delete[] pBlock->Block;
        delete pBlock;
        return NULL;
    }

    pBlock->UsedEntries = (int)(numRead / sizeof(CParameterDBEntry));

    // Close file and exit
    ::CloseHandle(hFile);

    return pBlock;
}

bool CParameterDB::SaveToFile(int nIndex,
                              const CParameterDBEntry& dbEntry,
                              ParameterDBFileError& errorInfo)
{
    CString sParamDBName = GetParamDBName();

    // Create the directory in the application data path if it does not exist
    if (::GetFileAttributes(Helpers::JPEGViewAppDataPath()) ==
        INVALID_FILE_ATTRIBUTES)
    {
        ::CreateDirectory(Helpers::JPEGViewAppDataPath(), NULL);
    }

    HANDLE hFile = ::CreateFile(sParamDBName, GENERIC_READ | GENERIC_WRITE, 0,
                                NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        RecordErrorAndCloseHandle(errorInfo, errorOpenFailed, sParamDBName, 0);
        return false;
    }

    // Check header, do not overwrite unknown files or versions
    __int64 nFileSize = Helpers::GetFileSize(hFile);
    if (nFileSize >= (__int64)sizeof(ParameterDBHeader))
    {
        // check the header
        uint32 nVersion = 0;
        if (!CheckHeader(hFile, nVersion) || nVersion != DB_FILE_VERSION)
        {
            RecordErrorAndCloseHandle(errorInfo, errorHeaderInvalid,
                                      sParamDBName, hFile);
            return false;
        }
    }
    else if (nFileSize == 0)
    {
        // new file created, write the header
        ParameterDBHeader header{};
        header.nMagic1 = MAGIC_HEADER_1;
        header.nMagic2 = MAGIC_HEADER_2;
        header.nVersion = DB_FILE_VERSION;
        DWORD numWritten = 0;
        if (!::WriteFile(hFile, &header, sizeof(ParameterDBHeader), &numWritten,
                         NULL) ||
            numWritten != sizeof(ParameterDBHeader))
        {
            RecordErrorAndCloseHandle(errorInfo, errorWriteFailed, sParamDBName,
                                      hFile);
            return false;
        }
    }
    else
    {
        RecordErrorAndCloseHandle(errorInfo, errorHeaderInvalid, sParamDBName,
                                  hFile);
        return false;
    }

    bool bWriteAll = nIndex < 0;
    if (bWriteAll)
    {
        nIndex = 0;
    }

    // Seek to position of new entry to write
    if (::SetFilePointer(hFile, (nIndex + 1) * sizeof(CParameterDBEntry), NULL,
                         FILE_BEGIN) == INVALID_SET_FILE_POINTER)
    {
        RecordErrorAndCloseHandle(errorInfo, errorWriteFailed, sParamDBName,
                                  hFile);
        return false;
    }

    if (bWriteAll)
    {
        // Write all entries
        std::list<DBBlock*>::iterator iter;
        for (iter = m_blockList.begin(); iter != m_blockList.end(); iter++)
        {
            DBBlock* pCurrentBlock = *iter;
            DWORD bytesToWrite =
                (DWORD)(sizeof(CParameterDBEntry) * pCurrentBlock->UsedEntries);
            if (bytesToWrite > 0)
            {
                DWORD numWritten = 0;
                if (!::WriteFile(hFile, pCurrentBlock->Block, bytesToWrite,
                                 &numWritten, NULL) ||
                    numWritten != bytesToWrite)
                {
                    RecordErrorAndCloseHandle(errorInfo, errorWriteFailed,
                                              sParamDBName, hFile);
                    return false;
                }
            }
        }
    }
    else
    {
        // Write a single entry
        DWORD numWritten = 0;
        if (!::WriteFile(hFile, &dbEntry, sizeof(CParameterDBEntry),
                         &numWritten, NULL) ||
            numWritten != sizeof(CParameterDBEntry))
        {
            RecordErrorAndCloseHandle(errorInfo, errorWriteFailed, sParamDBName,
                                      hFile);
            return false;
        }
    }

    // Close file and exit
    ::CloseHandle(hFile);
    return true;
}

bool CParameterDB::ConvertVersion1To2(HANDLE hFile,
                                      const CString& sFileName,
                                      ParameterDBFileError& errorInfo)
{
    __int64 nFileSize = Helpers::GetFileSize(hFile);
    if (nFileSize > MAX_DB_FILE_SIZE)
    {
        RecordErrorAndCloseHandle(errorInfo, errorTooLarge, sFileName, hFile);
        return false;
    }
    if (nFileSize < 32)
    {
        RecordErrorAndCloseHandle(errorInfo, errorHeaderInvalid, sFileName,
                                  hFile);
        return false;
    }
    DWORD numRead = 0;
    uint8* pSource = new uint8[(size_t)nFileSize];
    ::SetFilePointer(hFile, 0, NULL, FILE_BEGIN);
    BOOL bReadOk = ::ReadFile(hFile, pSource, (DWORD)nFileSize, &numRead, NULL);
    if (!bReadOk || numRead != (DWORD)nFileSize)
    {
        RecordErrorAndCloseHandle(errorInfo, errorReadFailed, sFileName, hFile);
        delete[] pSource;
        return false;
    }
    int nOldEntries = (int)(nFileSize / 32);
    uint8* pTarget = new uint8[(size_t)nOldEntries * sizeof(CParameterDBEntry)];
    memset(pTarget, 0, (size_t)nOldEntries * sizeof(CParameterDBEntry));
    for (int i = 0; i < nOldEntries; i++)
    {
        CParameterDBEntry* pTgt =
            (CParameterDBEntry*)(pTarget +
                                 (size_t)i * sizeof(CParameterDBEntry));
        memcpy(pTgt, pSource + (size_t)i * 32, 32);
        if (i > 0)
        {
            pTgt->cyanRed = 128;
            pTgt->magentaGreen = 128;
            pTgt->yellowBlue = 128;
        }
    }
    ((ParameterDBHeader*)pTarget)->nVersion = DB_FILE_VERSION;

    delete[] pSource;
    ::CloseHandle(hFile);

    // Write converted version 2 database to a temporary file first
    CString sTempFileName = sFileName + L".v2.tmp";
    HANDLE hFileWrite =
        ::CreateFile(sTempFileName, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                     FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFileWrite == INVALID_HANDLE_VALUE)
    {
        delete[] pTarget;
        RecordErrorAndCloseHandle(errorInfo, errorOpenFailed, sTempFileName, 0);
        return false;
    }
    DWORD bytesToWrite =
        (DWORD)((size_t)nOldEntries * sizeof(CParameterDBEntry));
    DWORD numWritten = 0;
    BOOL bWriteOk =
        ::WriteFile(hFileWrite, pTarget, bytesToWrite, &numWritten, NULL);
    delete[] pTarget;
    if (!bWriteOk || numWritten != bytesToWrite)
    {
        RecordErrorAndCloseHandle(errorInfo, errorWriteFailed, sTempFileName,
                                  hFileWrite);
        ::DeleteFile(sTempFileName);
        return false;
    }
    ::CloseHandle(hFileWrite);

    // Backup old version 1 file and move new version 2 file into place
    if (!::MoveFile(sFileName, sFileName + L".v1"))
    {
        RecordErrorAndCloseHandle(errorInfo, errorRenameFailed, sFileName, 0);
        ::DeleteFile(sTempFileName);
        return false;
    }
    if (!::MoveFileEx(sTempFileName, sFileName,
                      MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        RecordErrorAndCloseHandle(errorInfo, errorRenameFailed, sFileName, 0);
        ::MoveFile(sFileName + L".v1", sFileName);  // best-effort rollback
        ::DeleteFile(sTempFileName);
        return false;
    }
    return true;
}