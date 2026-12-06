#include "stdafx.h"
#include "FileList.h"
#include "SettingsProvider.h"
#include "Helpers.h"
#include "DirectoryWatcher.h"
#include "Shlwapi.h"
#include <vector>

///////////////////////////////////////////////////////////////////////////////////
// Helpers
///////////////////////////////////////////////////////////////////////////////////

// static initializers
Helpers::ESorting CFileDesc::sm_eSorting = Helpers::FS_LastModTime;
bool CFileDesc::sm_bSortAscending = true;
Helpers::ENavigationMode CFileList::sm_eMode = Helpers::NM_LoopDirectory;

// Helper to add the current file of filefind object to the list
static void AddToFileList(std::list<CFileDesc>& fileList,
                          CFindFile& fileFind,
                          LPCWSTR expectedExtension)
{
    if (!fileFind.IsDirectory())
    {
        if (expectedExtension != NULL)
        {
            // compare if the extension is the expected extension
            // this is required because a strange behavior of CFindFile: If
            // searching for "*.tif", .tiff files are also found
            CString fileName = fileFind.GetFileName();
            int lastDot = fileName.ReverseFind(L'.');
            if (_wcsicmp(((LPCWSTR)fileName) + lastDot + 1,
                         expectedExtension) != 0)
            {
                return;
            }
        }
        FILETIME lastWriteTime, creationTime;
        fileFind.GetLastWriteTime(&lastWriteTime);
        fileFind.GetCreationTime(&creationTime);
        CFileDesc thisFile(fileFind.GetFilePath(), &lastWriteTime,
                           &creationTime, fileFind.GetFileSize());
        fileList.push_back(thisFile);
    }
}

static bool s_bUseLogicalStringCompare = true;
static bool s_bUseLogicalStringCompareValid = false;

// Used by method below
static bool IsNoLogicalStrCmpSetInRegistryHive(HKEY hKeyRoot)
{
    HKEY key;
    if (RegOpenKeyEx(
            hKeyRoot,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer",
            0, KEY_READ, &key) == ERROR_SUCCESS)
    {
        DWORD value;
        DWORD size = sizeof(DWORD);
        DWORD type;
        if (RegQueryValueEx(key, L"NoStrCmpLogical", NULL, &type,
                            (LPBYTE)&value, &size) == ERROR_SUCCESS)
        {
            if (type == REG_DWORD)
            {
                RegCloseKey(key);
                return value == 1;
            }
        }
        RegCloseKey(key);
    }
    return false;
}

// Queries the registry if logical string comparing (file9.txt before
// file10.txt) shall be used. This is default in Windows XP and later.
static bool UseLogicalStringCompare()
{
    if (!s_bUseLogicalStringCompareValid)
    {
        s_bUseLogicalStringCompareValid = true;
        s_bUseLogicalStringCompare =
            !(IsNoLogicalStrCmpSetInRegistryHive(HKEY_LOCAL_MACHINE) ||
              IsNoLogicalStrCmpSetInRegistryHive(HKEY_CURRENT_USER));
    }
    return s_bUseLogicalStringCompare;
}

///////////////////////////////////////////////////////////////////////////////////
// CFileDesc
///////////////////////////////////////////////////////////////////////////////////

CFileDesc::CFileDesc(const CString& sName,
                     const FILETIME* lastModTime,
                     const FILETIME* creationTime,
                     __int64 fileSize)
{
    m_sName = sName;
    m_sTitle = (LPCWSTR)m_sName + sName.ReverseFind(L'\\') + 1;
    memcpy(&m_lastModTime, lastModTime, sizeof(FILETIME));
    memcpy(&m_creationTime, creationTime, sizeof(FILETIME));
    m_nRandomOrderNumber = rand();
    m_fileSize = fileSize;
}

bool CFileDesc::SortAscending(const CFileDesc& other) const
{
    if (sm_eSorting == Helpers::FS_CreationTime ||
        sm_eSorting == Helpers::FS_LastModTime)
    {
        const FILETIME* pTime = (sm_eSorting == Helpers::FS_LastModTime)
                                    ? &m_lastModTime
                                    : &m_creationTime;
        const FILETIME* pTimeOther = (sm_eSorting == Helpers::FS_LastModTime)
                                         ? &(other.m_lastModTime)
                                         : &(other.m_creationTime);
        if (pTime->dwHighDateTime < pTimeOther->dwHighDateTime)
        {
            return true;
        }
        else if (pTime->dwHighDateTime > pTimeOther->dwHighDateTime)
        {
            return false;
        }
        else
        {
            return pTime->dwLowDateTime < pTimeOther->dwLowDateTime;
        }
    }
    else if (sm_eSorting == Helpers::FS_Random)
    {
        return m_nRandomOrderNumber < other.m_nRandomOrderNumber;
    }
    else if (sm_eSorting == Helpers::FS_FileSize)
    {
        return m_fileSize < other.m_fileSize;
    }
    else
    {
        if (UseLogicalStringCompare())
        {
            // If the filename contains numbers, we want to sort the files
            // according to the numbers to place 'File9' before 'File10'
            return StrCmpLogicalW(m_sTitle, other.m_sTitle) < 0;
        }
        else
        {
            return _wcsicoll(m_sTitle, other.m_sTitle) < 0;
        }
    }
}

bool CFileDesc::operator<(const CFileDesc& other) const
{
    return sm_bSortAscending ? SortAscending(other)
                             : other.SortAscending(*this);
}

void CFileDesc::SetName(LPCWSTR sNewName)
{
    m_sName = sNewName;
    m_sTitle = (LPCWSTR)m_sName + m_sName.ReverseFind(L'\\') + 1;
}

void CFileDesc::SetModificationDate(const FILETIME& lastModDate)
{
    memcpy(&m_lastModTime, &lastModDate, sizeof(FILETIME));
}

///////////////////////////////////////////////////////////////////////////////////
// Public interface
///////////////////////////////////////////////////////////////////////////////////

// image file types supported internally (there are additional endings for RAW
// and WIC - these come from INI file) NOTE: when adding more supported
// filetypes, update installer to add another extension for "SupportedTypes"
static const int cnNumEndingsInternal = 29;
static const WCHAR* csFileEndingsInternal[cnNumEndingsInternal] = {
    L"jpg",  L"jpeg", L"jfif", L"bmp",  L"png",  L"tif", L"tiff", L"gif",
    L"webp", L"jxl",  L"avif", L"heif", L"heic", L"hif", L"tga",  L"qoi",
    L"psd",  L"psb",  L"dds",  L"ico",  L"cur",  L"svg", L"svgz", L"jp2",
    L"j2k",  L"j2c",  L"jpc",  L"jpf",  L"jpx"};
// supported camera RAW formats
static const WCHAR* csFileEndingsRAW =
    L"*.pef;*.dng;*.crw;*.nef;*.cr2;*.mrw;*.rw2;*.orf;*.x3f;*.arw;*.kdc;*.nrw;*"
    L".dcr;*.sr2;*.raf;*.kc2;*.erf;*.3fr;*.raw;*.mef;*.mos;*.mdc;*.cr3";

static const int MAX_ENDINGS = 96;
static int nNumEndings;
static LPCWSTR* sFileEndings;

__declspec(dllimport) bool __stdcall WICPresent(void);

// Check if Windows Image Codecs library is present
static bool WICPresentGuarded(void)
{
    try
    {
        return WICPresent();
    }
    catch (...)
    {
        return false;
    }
}

// Parses a semicolon separated list of file endings of the form
// "*.nef;*.cr2;*.dng"
static void ParseAndAddFileEndings(LPCWSTR sEndings)
{
    if (wcslen(sEndings) > 2)
    {
        LPWSTR buffer =
            new WCHAR[wcslen(sEndings) +
                      1];  // this buffer will not be freed deliberately!
        wcscpy(buffer, sEndings);
        LPWSTR sStart = buffer, sCurrent = buffer;
        while (*sCurrent != 0 && nNumEndings < MAX_ENDINGS)
        {
            while (*sCurrent != 0 && *sCurrent != L';')
            {
                sCurrent++;
            }
            if (*sCurrent == L';')
            {
                *sCurrent = 0;
                sCurrent++;
            }
            if (wcslen(sStart) > 2)
            {
                sFileEndings[nNumEndings++] = sStart + 2;
            }
            sStart = sCurrent;
        }
    }
}

// Gets all supported file endings, including the ones from WIC.
// The length of the returned list is nNumEndings
static LPCWSTR* GetSupportedFileEndingList()
{
    if (sFileEndings == NULL)
    {
        sFileEndings = new LPCWSTR[MAX_ENDINGS];
        for (nNumEndings = 0; nNumEndings < cnNumEndingsInternal; nNumEndings++)
        {
            sFileEndings[nNumEndings] = csFileEndingsInternal[nNumEndings];
        }

        LPCWSTR sFileEndingsWIC =
            CSettingsProvider::This().FilesProcessedByWIC();
        if (wcslen(sFileEndingsWIC) > 2 && WICPresentGuarded())
        {
            ParseAndAddFileEndings(sFileEndingsWIC);
        }
        ParseAndAddFileEndings(CSettingsProvider::This().FileEndingsRAW());
    }
    return sFileEndings;
}

CFileList::CFileList(const CString& sInitialFile,
                     CDirectoryWatcher& directoryWatcher,
                     Helpers::ESorting eInitialSorting,
                     bool isSortedAscending,
                     bool bWrapAroundFolder,
                     int nLevel,
                     bool forceSorting)
    : m_directoryWatcher(directoryWatcher)
{
    CFileDesc::SetSorting(eInitialSorting, isSortedAscending);
    m_bDeleteHistory = true;
    m_bWrapAroundFolder = bWrapAroundFolder;
    m_sInitialFile = sInitialFile;
    m_nLevel = nLevel;
    m_next = m_prev = NULL;
    int nPos = sInitialFile.ReverseFind(L'\\');
    m_sDirectory = (nPos > 0) ? sInitialFile.Left(nPos)
                              : L"";  // the backslash is stripped away!
    nPos = sInitialFile.ReverseFind(L'.');
    DWORD dwAttrs = ::GetFileAttributes(sInitialFile);
    bool bIsDirectory = (dwAttrs != INVALID_FILE_ATTRIBUTES) &&
                        ((dwAttrs & FILE_ATTRIBUTE_DIRECTORY) != 0);
    CString sExtensionInitialFile =
        (nPos > 0) ? sInitialFile.Right(sInitialFile.GetLength() - nPos - 1)
                   : L"";
    sExtensionInitialFile.MakeLower();
    bool bImageFile = !bIsDirectory && IsImageFile(sExtensionInitialFile);
    if (!bIsDirectory && !bImageFile && !sExtensionInitialFile.IsEmpty() &&
        wcsstr(csFileEndingsRAW, L"*." + sExtensionInitialFile) != NULL)
    {
        // initial file is a supported camera raw file but was excluded in INI
        // file - add temporarily to file ending list
        ParseAndAddFileEndings(L"*." + sExtensionInitialFile);
        CSettingsProvider::This().AddTemporaryRAWFileEnding(
            sExtensionInitialFile);
        bImageFile = true;
    }
    m_bIsSlideShowList =
        !bIsDirectory && !bImageFile && TryReadingSlideShowList(sInitialFile);
    m_nMarkedIndexShow = -1;

    m_directoryWatcher.SetCurrentDirectory(m_sDirectory);

    if (!m_bIsSlideShowList)
    {
        if (bImageFile || bIsDirectory)
        {
            FindFiles();
            m_iter = FindFile(sInitialFile);
            m_iterStart = bWrapAroundFolder ? m_iter : m_fileList.begin();
        }
        else
        {
            // neither image file nor directory nor list of file names - try to
            // read anyway but normally will fail
            CFindFile fileFind;
            if (fileFind.FindFile(sInitialFile))
            {
                AddToFileList(m_fileList, fileFind, NULL);
            }
            m_iter = m_iterStart = m_fileList.begin();
        }
    }
    else
    {
        sm_eMode = Helpers::NM_LoopDirectory;
        if (forceSorting)
        {
            m_fileList.sort();
        }
        m_iter = m_iterStart = m_fileList.begin();
    }
}

CFileList::~CFileList()
{
    if (m_bDeleteHistory)
    {
        DeleteHistory();
    }
    m_fileList.clear();
}

CString CFileList::GetSupportedFileEndings()
{
    LPCWSTR* allFileEndings = GetSupportedFileEndingList();
    CString sList;
    for (int i = 0; i < nNumEndings; i++)
    {
        sList += L"*.";
        sList += allFileEndings[i];
        if (i + 1 < nNumEndings)
        {
            sList += L";";
        }
    }
    return sList;
}

void CFileList::Reload(LPCWSTR sFileName, bool clearForwardHistory)
{
    LPCWSTR sCurrent = sFileName;
    if (sCurrent == NULL)
    {
        sCurrent = Current();
        if (sCurrent == NULL)
        {
            m_fileList.clear();
            return;
        }
    }

    CString sCurrentFile = sCurrent;

    if (clearForwardHistory)
    {
        // delete the chain of CFileLists forward
        CFileList* pFileList = this->m_next;
        while (pFileList != NULL && pFileList->m_prev != NULL)
        {
            CFileList* thisList = pFileList;
            pFileList = pFileList->m_next;
            thisList->m_bDeleteHistory = false;
            delete thisList;
        }
        m_next = NULL;
    }

    if (!m_bIsSlideShowList)
    {
        FindFiles();
        m_iterStart =
            m_bWrapAroundFolder ? FindFile(m_sInitialFile) : m_fileList.begin();
    }
    else
    {
        VerifyFiles();  // maybe some of the files got deleted or moved
        m_iterStart = m_fileList.begin();
    }
    m_iter = FindFile(sCurrentFile);  // go again to current file
}

bool CFileList::CurrentFileExists() const
{
    if (Current() != NULL)
    {
        return ::GetFileAttributes(Current()) != INVALID_FILE_ATTRIBUTES;
    }
    return false;
}

bool CFileList::DriveHasRecycleBin(LPCWSTR filePath)
{
    WCHAR driveLetter[3];
    if (wcslen(filePath) < 3)
    {
        return false;
    }
    driveLetter[0] = filePath[0];
    driveLetter[1] = filePath[1];
    driveLetter[2] = 0;

    if (driveLetter[0] == L'\\' && driveLetter[1] == L'\\')
    {
        return false;  // remote drive, no recycle bin
    }

    CString recycleBin = CString((LPCWSTR(driveLetter))) + L"\\$Recycle.Bin\\";

    DWORD attributes = ::GetFileAttributes(recycleBin);
    if (attributes == INVALID_FILE_ATTRIBUTES)
    {
        return false;
    }
    if (attributes & FILE_ATTRIBUTE_DIRECTORY)
    {
        return true;  // this is a directory!
    }

    return false;  // this is not a directory!
}

bool CFileList::DeleteFile(LPCWSTR fileNameWithPath) const
{
    if (fileNameWithPath != NULL)
    {
        // append a double null character
        size_t len = wcslen(fileNameWithPath);
        std::vector<WCHAR> fileName(len + 2, 0);
        memcpy(fileName.data(), fileNameWithPath, len * sizeof(WCHAR));

        SHFILEOPSTRUCT fileOp{};
        fileOp.hwnd = NULL;
        fileOp.wFunc = FO_DELETE;
        fileOp.pFrom = fileName.data();
        fileOp.pTo = NULL;
        fileOp.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION;
        fileOp.hNameMappings = NULL;
        if (::SHFileOperation(&fileOp) == 0 && !fileOp.fAnyOperationsAborted)
        {
            return true;
        }
    }
    return false;
}

void CFileList::FileHasRenamed(LPCWSTR sOldFileName, LPCWSTR sNewFileName)
{
    if (_wcsicmp(sOldFileName, m_sInitialFile) == 0)
    {
        m_sInitialFile = sNewFileName;
    }
    std::list<CFileDesc>::iterator iter;
    for (iter = m_fileList.begin(); iter != m_fileList.end(); iter++)
    {
        if (_wcsicmp(sOldFileName, iter->GetName()) == 0)
        {
            iter->SetName(sNewFileName);
        }
    }
}

void CFileList::ModificationTimeChanged()
{
    if (m_iter != m_fileList.end())
    {
        LPCWSTR sName = m_iter->GetName();
        HANDLE hFile = ::CreateFile(sName, GENERIC_READ, FILE_SHARE_READ, NULL,
                                    OPEN_EXISTING, 0, NULL);
        if (hFile != INVALID_HANDLE_VALUE)
        {
            FILETIME lastModTime;
            if (::GetFileTime(hFile, NULL, NULL, &lastModTime))
            {
                m_iter->SetModificationDate(lastModTime);
            }
            ::CloseHandle(hFile);
        }
    }
}

CFileList* CFileList::Next()
{
    m_nMarkedIndexShow = -1;
    if (m_fileList.size() > 0)
    {
        std::list<CFileDesc>::iterator iterTemp = m_iter;
        if (iterTemp == m_fileList.end())
        {
            return this;
        }
        iterTemp++;
        if (iterTemp == m_fileList.end())
        {
            iterTemp = m_fileList.begin();
        }
        if (iterTemp == m_iterStart)
        {
            // we are finished with this folder
            if (!m_bWrapAroundFolder && sm_eMode == Helpers::NM_LoopDirectory)
            {
                return this;
            }
            CFileList* pNextList = WrapToNextImage();
            if (pNextList == NULL)
            {
                // no next found, go to source of the prev->prev chain
                pNextList = this;
                while (pNextList->m_prev != NULL)
                {
                    pNextList = pNextList->m_prev;
                }
                if (pNextList != this)
                {
                    return m_bWrapAroundFolder
                               ? GotoFirstShown()
                               : this;  // stop here, do not wrap around
                }
            }
            if (pNextList != this)
            {
                // leave current iterator on m_iterStart and return the new list
                return pNextList;
            }
        }
        NextInFolder();
    }
    else
    {
        // current filelist is empty, try to go to another folder
        CFileList* pNextList = WrapToNextImage();
        if (pNextList != NULL)
        {
            return pNextList;
        }
    }
    return this;
}

CFileList* CFileList::Prev()
{
    m_nMarkedIndexShow = -1;
    if (m_iter == m_iterStart)
    {
        if (sm_eMode == Helpers::NM_LoopDirectory)
        {
            if (!m_bWrapAroundFolder)
            {
                return this;
            }
            if (m_iter == m_fileList.begin())
            {
                MoveIterToLast();
            }
            else
            {
                m_iter--;
            }
            return this;
        }
        else
        {
            return WrapToPrevImage();
        }
    }
    if (m_fileList.size() > 0)
    {
        if (m_iter == m_fileList.begin())
        {
            m_iter = m_fileList.end();
            m_iter--;
        }
        else
        {
            m_iter--;
        }
    }
    return this;
}

void CFileList::First()
{
    m_nMarkedIndexShow = -1;
    m_iter = m_iterStart = m_fileList.begin();
}

void CFileList::Last()
{
    m_nMarkedIndexShow = -1;
    MoveIterToLast();
    m_iterStart = m_fileList.begin();
}

CFileList* CFileList::AwayFromCurrent()
{
    LPCWSTR sCurrentFile = Current();
    LPCWSTR sNextFile = PeekNextPrev(1, true, false);
    if (sCurrentFile == NULL || sNextFile == NULL ||
        wcscmp(sCurrentFile, sNextFile) == 0)
    {
        CFileList* pFileList = Prev();
        if (Current() != NULL && sCurrentFile != NULL &&
            wcscmp(sCurrentFile, Current()) == 0)
        {
            // not moved away, only one image
            m_iter = m_fileList.end();
        }
        return pFileList;
    }
    else
    {
        return Next();
    }
}

LPCWSTR CFileList::Current() const
{
    if (m_iter != m_fileList.end())
    {
        return m_iter->GetName();
    }
    else
    {
        return NULL;
    }
}

LPCWSTR CFileList::CurrentFileTitle() const
{
    LPCWSTR sCurrent = Current();
    if (sCurrent != NULL)
    {
        LPCWSTR sTitle = wcsrchr(sCurrent, L'\\');
        if (sTitle == NULL)
        {
            sTitle = sCurrent;
        }
        else
        {
            sTitle++;
        }
        return sTitle;
    }
    else
    {
        return NULL;
    }
}

LPCWSTR CFileList::CurrentDirectory() const
{
    if (m_sDirectory.GetLength() > 0)
    {
        return m_sDirectory;
    }
    else
    {
        return NULL;
    }
}

int CFileList::CurrentIndex() const
{
    int i = 0;
    std::list<CFileDesc>::const_iterator iter;
    for (iter = m_fileList.begin(); iter != m_fileList.end(); iter++)
    {
        if (iter == m_iter)
        {
            return i;
        }
        i++;
    }
    return -1;
}

const FILETIME* CFileList::CurrentModificationTime() const
{
    if (m_iter != m_fileList.end())
    {
        return &(m_iter->GetLastModTime());
    }
    else
    {
        return NULL;
    }
}

__int64 CFileList::CurrentFileSize() const
{
    if (m_iter != m_fileList.end())
    {
        return m_iter->GetFileSize();
    }
    else
    {
        return -1;
    }
}

LPCWSTR CFileList::PeekNextPrev(int nIndex, bool bForward, bool bToggle)
{
    if (bToggle)
    {
        return (m_nMarkedIndexShow == 0) ? m_sMarkedFile : m_sMarkedFileCurrent;
    }
    else
    {
        std::list<CFileDesc>::iterator thisIter = m_iter;
        LPCWSTR sFileName;
        if (nIndex != 0)
        {
            CFileList* pFL = bForward ? Next() : Prev();
            sFileName = pFL->PeekNextPrev(nIndex - 1, bForward, bToggle);
        }
        else
        {
            sFileName = Current();
        }
        m_iter = thisIter;
        return sFileName;
    }
}

void CFileList::SetSorting(Helpers::ESorting eSorting, bool sortAscending)
{
    if (eSorting != CFileDesc::GetSorting() ||
        sortAscending != CFileDesc::IsSortedAscending())
    {
        CString sThisFile =
            (m_iter != m_fileList.end()) ? m_iter->GetName() : "";
        CFileDesc::SetSorting(eSorting, sortAscending);
        m_fileList.sort();
        m_iter = FindFile(sThisFile);
        m_iterStart = m_bWrapAroundFolder ? m_iter : m_fileList.begin();
    }
}

Helpers::ESorting CFileList::GetSorting() const
{
    return CFileDesc::GetSorting();
}

bool CFileList::IsSortedAscending() const
{
    return CFileDesc::IsSortedAscending();
}

void CFileList::SetNavigationMode(Helpers::ENavigationMode eMode)
{
    if (m_bIsSlideShowList)
    {
        return;
    }

    sm_eMode = eMode;
    DeleteHistory();
    m_nLevel = 0;
    m_iterStart = m_bWrapAroundFolder ? m_iter : m_fileList.begin();
}

void CFileList::MarkCurrentFile()
{
    LPCWSTR sCurrent = Current();
    if (::GetFileAttributes(sCurrent) != INVALID_FILE_ATTRIBUTES)
    {
        m_sMarkedFile = CString(sCurrent);
        m_sMarkedFileCurrent = L"";
        m_nMarkedIndexShow = -1;
    }
}

bool CFileList::FileMarkedForToggle()
{
    return !m_sMarkedFile.IsEmpty();
}

void CFileList::ToggleBetweenMarkedAndCurrentFile()
{
    if (m_nMarkedIndexShow == -1)
    {
        m_nMarkedIndexShow = 0;
    }
    LPCWSTR sNewFile =
        (m_nMarkedIndexShow == 0) ? m_sMarkedFile : m_sMarkedFileCurrent;
    if (sNewFile[0] == 0)
    {
        return;
    }
    if (m_nMarkedIndexShow == 0)
    {
        m_sMarkedFileCurrent = Current();
    }

    m_sInitialFile = sNewFile;
    int nPos = m_sInitialFile.ReverseFind(L'\\');
    m_sDirectory = (nPos > 0) ? m_sInitialFile.Left(nPos)
                              : L"";  // the backslash is stripped away!

    DeleteHistory();
    Reload(m_sInitialFile);

    m_nMarkedIndexShow = (m_nMarkedIndexShow + 1) & 1;
}

bool CFileList::CanOpenCurrentFileForReading() const
{
    LPCWSTR sCurrentFile = Current();
    if (sCurrentFile != NULL && sCurrentFile[0] != 0)
    {
        HANDLE hFile = ::CreateFile(sCurrentFile, GENERIC_READ, FILE_SHARE_READ,
                                    NULL, OPEN_EXISTING, 0, NULL);
        if (hFile != INVALID_HANDLE_VALUE)
        {
            ::CloseHandle(hFile);
            return true;
        }
    }
    return false;
}

void CFileList::DeleteHistory(bool onlyForward)
{
    // delete the chain of CFileLists forward and backward and only leave the
    // current node alive
    CFileList* pFileList = this->m_next;
    while (pFileList != NULL && pFileList->m_prev != NULL)
    {
        CFileList* thisList = pFileList;
        pFileList = pFileList->m_next;
        thisList->m_bDeleteHistory = false;  // prevent multiple delete
        delete thisList;
    }
    if (!onlyForward)
    {
        pFileList = this->m_prev;
        while (pFileList != NULL)
        {
            CFileList* thisList = pFileList;
            pFileList = pFileList->m_prev;
            thisList->m_bDeleteHistory = false;  // prevent multiple delete
            delete thisList;
        }
        m_prev = NULL;
    }
    m_next = NULL;
}

///////////////////////////////////////////////////////////////////////////////////
// Private
///////////////////////////////////////////////////////////////////////////////////

void CFileList::MoveIterToLast()
{
    std::list<CFileDesc>::iterator lastIter = m_iter;
    while (m_iter != m_fileList.end())
    {
        lastIter = m_iter;
        m_iter++;
    }
    m_iter = lastIter;
}

std::list<CFileDesc>::iterator CFileList::FindFile(const CString& sName)
{
    int nStart = sName.ReverseFind(L'\\') + 1;
    if (nStart == sName.GetLength())
    {
        return m_fileList.begin();
    }
    std::list<CFileDesc>::iterator iter;
    for (iter = m_fileList.begin(); iter != m_fileList.end(); iter++)
    {
        if (_wcsicmp((LPCWSTR)sName + nStart, iter->GetTitle()) == 0)
        {
            return iter;
        }
    }
    return m_fileList.begin();  // in case the file was not found
}

CFileList* CFileList::WrapToNextImage()
{
    if (m_next != NULL)
    {
        assert(sm_eMode != Helpers::NM_LoopDirectory);
        return m_next;
    }

    if (sm_eMode == Helpers::NM_LoopDirectory)
    {
        return NULL;
    }
    else if (sm_eMode == Helpers::NM_LoopSameDirectoryLevel)
    {
        int nPos = m_sDirectory.ReverseFind(L'\\');
        if (nPos <= 0)
        {
            return NULL;  // root dir - no siblings
        }
        CString sNextDirRoot = m_sDirectory.Left(nPos);
        CString sThisDirTitle =
            m_sDirectory.Right(m_sDirectory.GetLength() - nPos - 1);
        // collect all sibling folders
        CFindFile fileFind;
        std::list<CString> dirList;
        if (fileFind.FindFile(sNextDirRoot + "\\*"))
        {
            if (fileFind.IsDirectory() && !fileFind.IsDots())
            {
                dirList.push_back(fileFind.GetFileName());
            }
            while (fileFind.FindNextFile())
            {
                if (fileFind.IsDirectory() && !fileFind.IsDots())
                {
                    dirList.push_back(fileFind.GetFileName());
                }
            }
        }
        if (dirList.size() == 0)
        {
            return NULL;  // no sibling folders
        }
        dirList.sort();  // sort is alphabetically

        // now find the current folder and take the next in list
        // to handle the wrap around, two iterations are needed (in case the
        // current folder is the last in the list)
        std::list<CString>::iterator iter;
        bool bFound = false;
        for (int nStep = 0; nStep < 2; nStep++)
        {
            for (iter = dirList.begin(); iter != dirList.end(); iter++)
            {
                if (iter->CompareNoCase(sThisDirTitle) == 0)
                {
                    bFound = true;
                }
                else if (bFound)
                {
                    CFileList* pNewList = TryCreateFileList(
                        sNextDirRoot + '\\' + *iter + '\\', 0);
                    if (pNewList != NULL)
                    {
                        return pNewList;
                    }
                }
            }
        }
    }
    else if (sm_eMode == Helpers::NM_LoopSubDirectories)
    {
        CFileList* pFileList =
            FindFileRecursively(m_sDirectory, L"", false, m_nLevel, 0);
        return pFileList;
    }
    return NULL;
}

CFileList* CFileList::FindFileRecursively(const CString& sDirectory,
                                          const CString& sFindAfter,
                                          bool bSearchThisFolder,
                                          int nLevel,
                                          int nRecursion)
{
    if (bSearchThisFolder)
    {
        CFileList* pFileList = TryCreateFileList(sDirectory + "\\", nLevel);
        if (pFileList != NULL)
        {
            return pFileList;
        }
    }
    // create a list of all child directories
    CFindFile fileFind;
    std::list<CString> dirList;
    if (fileFind.FindFile(sDirectory + "\\*"))
    {
        if (fileFind.IsDirectory() && !fileFind.IsDots())
        {
            dirList.push_back(fileFind.GetFileName());
        }
        while (fileFind.FindNextFile())
        {
            if (fileFind.IsDirectory() && !fileFind.IsDots())
            {
                dirList.push_back(fileFind.GetFileName());
            }
        }
    }

    if (dirList.size() > 0)
    {
        dirList.sort();

        bool bStart = sFindAfter.GetLength() == 0;
        std::list<CString>::iterator iter;
        for (iter = dirList.begin(); iter != dirList.end(); iter++)
        {
            if (bStart)
            {
                CFileList* pFileList =
                    FindFileRecursively(sDirectory + "\\" + *iter, L"", true,
                                        nLevel + 1, nRecursion + 1);
                if (pFileList != NULL)
                {
                    return pFileList;
                }
            }
            if (iter->CompareNoCase(sFindAfter) == 0)
            {
                bStart = true;
            }
        }
    }

    // terminate recursion if on start level
    if (nLevel == 0)
    {
        return NULL;
    }

    if (nRecursion > 0)
    {
        return NULL;  // this branch is not containing any images
    }
    else
    {
        // backtrack
        int nPos = sDirectory.ReverseFind(L'\\');
        CString sParentDir = (nPos > 0) ? sDirectory.Left(nPos) : L"";
        CString sThisDir = sDirectory.Right(sDirectory.GetLength() - nPos - 1);
        return FindFileRecursively(sParentDir, sThisDir, false, nLevel - 1,
                                   max(0, nRecursion - 1));
    }
}

CFileList* CFileList::WrapToPrevImage()
{
    // This is much easier than going to next image as we never go back to new
    // unknown folders
    if (m_prev != NULL)
    {
        return m_prev;
    }
    return this;
}

void CFileList::NextInFolder()
{
    if (m_fileList.size() > 0)
    {
        m_iter++;
        if (m_iter == m_fileList.end())
        {
            m_iter = m_fileList.begin();
        }
    }
}

CFileList* CFileList::GotoFirstShown()
{
    if (sm_eMode == Helpers::NM_LoopDirectory)
    {
        return this;
    }

    LPCWSTR thisFile, prevFile;
    LPCWSTR firstFile = Current();
    CFileList* pThis = this;
    do
    {
        thisFile = pThis->Current();
        CFileList* pPrev = pThis->Prev();
        pThis = pPrev;
        prevFile = pThis->Current();
    } while (thisFile != NULL && prevFile != NULL && firstFile != NULL &&
             wcscmp(thisFile, prevFile) != 0 &&
             wcscmp(prevFile, firstFile) != 0);

    return pThis;
}

CFileList* CFileList::TryCreateFileList(const CString& directory, int nNewLevel)
{
    // Check if we already had this directory in the loop, do not create a new
    // loop
    CFileList* pList = this;
    while (pList != NULL)
    {
        if (pList->m_sDirectory.CompareNoCase(
                directory.Left(directory.GetLength() - 1)) == 0)
        {
            return NULL;
        }
        pList = pList->m_prev;
    }

    CFileList* pNewList = new CFileList(
        directory, m_directoryWatcher, CFileDesc::GetSorting(),
        CFileDesc::IsSortedAscending(), m_bWrapAroundFolder, nNewLevel);
    if (pNewList->m_fileList.size() > 0)
    {
        pNewList->m_prev = this;
        m_next = pNewList;
        return pNewList;
    }
    else
    {
        delete pNewList;
        return NULL;
    }
}

void CFileList::FindFiles()
{
    m_fileList.clear();
    if (!m_sDirectory.IsEmpty())
    {
        CFindFile fileFind;
        LPCWSTR* allFileEndings = GetSupportedFileEndingList();
        for (int i = 0; i < nNumEndings; i++)
        {
            if (fileFind.FindFile(m_sDirectory + L"\\*." + allFileEndings[i]))
            {
                AddToFileList(m_fileList, fileFind, allFileEndings[i]);
                while (fileFind.FindNextFile())
                {
                    AddToFileList(m_fileList, fileFind, allFileEndings[i]);
                }
            }
        }
    }

    m_fileList.sort();
}

void CFileList::VerifyFiles()
{
    std::list<CFileDesc>::iterator iter = m_fileList.begin();
    while (iter != m_fileList.end())
    {
        if (::GetFileAttributes(iter->GetName()) == INVALID_FILE_ATTRIBUTES)
        {
            iter = m_fileList.erase(iter);
        }
        else
        {
            ++iter;
        }
    }
}

bool CFileList::IsImageFile(const CString& sEnding)
{
    CString sEndingLC = sEnding;
    sEndingLC.MakeLower();
    LPCWSTR* allFileEndings = GetSupportedFileEndingList();
    for (int i = 0; i < nNumEndings; i++)
    {
        if (allFileEndings[i] == sEndingLC)
        {
            return true;
        }
    }
    return false;
}

static bool DetectUTF16WithoutBOM(const uint8* buff, int nLen)
{
    int nGood = 0;
    for (int i = 0; i < nLen; i++)
    {
        if (i & 1)
        {
            if (buff[i] == 0)
            {
                nGood++;
            }
        }
        else
        {
            if (buff[i] != 0)
            {
                nGood++;
            }
        }
    }
    return nGood > nLen * 2 / 3;
}

static FILE* OpenSlideShowFileDetectEncoding(const CString& sSlideShowFile,
                                             bool& bUnicode,
                                             int& nSeekPos)
{
    FILE* fptr = _wfopen(sSlideShowFile, L"rb");
    if (fptr == NULL)
    {
        return NULL;
    }

    // Try to detect if this is a UTF16 Unicode text file or an ANSI or UTF-8
    // coded file
    const int NUMPROBE = 64;
    uint8 buff[NUMPROBE + 1];
    bUnicode = false;
    bool bUTF8Marker = false;
    nSeekPos = 0;
    int nRealProbe = (int)fread(buff, 1, NUMPROBE, fptr);
    buff[nRealProbe] = 0;

    if (nRealProbe >= 16)
    {
        if (buff[0] == 0xFF && buff[1] == 0xFE)
        {
            // Unicode byte order marker, only supporting little endian unicode
            // files
            bUnicode = true;
            nSeekPos = 2;
        }
        else if (buff[0] == 0xEF && buff[1] == 0xBB && buff[2] == 0xBF)
        {
            // UTF-8 encoded text file
            bUTF8Marker = true;
        }
        else
        {
            // Use a heuristic in case the BOM is missing
            bUnicode = DetectUTF16WithoutBOM(buff, nRealProbe);
        }
    }

    bool bIsUTF8EncodedXML = strstr((char*)buff, "encoding=\"utf-8\"") != NULL;
    if (bUTF8Marker || bIsUTF8EncodedXML)
    {
        // UTF-8 encoded text file, open the file in UTF-8 mode, it will be read
        // as Unicode
        fclose(fptr);
        fptr = _wfopen(sSlideShowFile, L"r, ccs=UTF-8");
        if (fptr == NULL)
        {
            return NULL;
        }
        if (bIsUTF8EncodedXML)
        {
            const char* pLt = strchr((char*)buff, '<');
            nSeekPos = (pLt != NULL) ? (int)(pLt - (char*)buff) : 0;
        }
        else
        {
            nSeekPos = 3;
        }
        bUnicode = true;
    }

    return fptr;
}

static bool ReadNextWideLine(const WCHAR*& pBuffer,
                             int& nTotalChars,
                             int nMaxChars,
                             WCHAR* lineBuff,
                             int nLineBuffSize,
                             int& nNumChars)
{
    const WCHAR* pRunning = pBuffer;
    bool bIsNull = false;
    nNumChars = 0;
    while (nTotalChars < nMaxChars && *pRunning != L'\n' &&
           nNumChars < nLineBuffSize)
    {
        if (*pRunning == 0)
        {
            bIsNull = true;
        }
        pRunning++;
        nNumChars++;
        nTotalChars++;
    }
    bool bValid = nNumChars < nLineBuffSize && !bIsNull;
    if (bValid)
    {
        memcpy(lineBuff, pBuffer, (size_t)(pRunning - pBuffer) * sizeof(WCHAR));
    }
    pBuffer = pRunning + 1;
    nTotalChars++;
    return bValid;
}

static bool ReadNextAnsiLine(const char*& pBuffer,
                             int& nTotalChars,
                             int nMaxChars,
                             WCHAR* lineBuff,
                             int nLineBuffSize,
                             int& nNumChars)
{
    const char* pRunning = pBuffer;
    bool bIsNull = false;
    nNumChars = 0;
    while (nTotalChars < nMaxChars && *pRunning != '\n' &&
           nNumChars < nLineBuffSize)
    {
        if (*pRunning == 0)
        {
            bIsNull = true;
        }
        pRunning++;
        nNumChars++;
        nTotalChars++;
    }
    bool bValid = nNumChars < nLineBuffSize && !bIsNull;
    if (bValid)
    {
        size_t nDummy;
        mbstowcs_s(&nDummy, lineBuff, (size_t)nLineBuffSize, pBuffer,
                   (size_t)(pRunning - pBuffer));
    }
    pBuffer = pRunning + 1;
    nTotalChars++;
    return bValid;
}

static WCHAR* FindFilePathStartInLine(WCHAR* lineBuff, bool& bRelativePath)
{
    bRelativePath = false;
    WCHAR* pStart = wcsstr(lineBuff, L"\\\\");
    if (pStart != NULL)
    {
        return pStart;
    }
    pStart = wcsstr(lineBuff + 1, L":\\");
    if (pStart != NULL)
    {
        return pStart - 1;
    }
    // try to find file name with relative path
    LPCWSTR* allFileEndings = GetSupportedFileEndingList();
    for (int i = 0; i < nNumEndings; i++)
    {
        pStart = Helpers::stristr(lineBuff,
                                  (LPCWSTR)(CString(L".") + allFileEndings[i]));
        if (pStart != NULL)
        {
            while (pStart >= lineBuff && *pStart != L'"' && *pStart != L'>')
            {
                pStart--;
            }
            bRelativePath = true;
            return pStart + 1;
        }
    }
    return NULL;
}

void CFileList::ParseAndAddSlideShowLine(WCHAR* lineBuff, int nNumChars)
{
    lineBuff[nNumChars] = L'\n';  // force end
    lineBuff[nNumChars + 1] = 0;  // terminate line string

    bool bRelativePath = false;
    WCHAR* pStart = FindFilePathStartInLine(lineBuff, bRelativePath);
    if (pStart == NULL)
    {
        return;
    }

    // extract file name and add to list of files to show
    WCHAR* pEnd = pStart;
    while (*pEnd != 0 && *pEnd != L'\r' && *pEnd != L'\n' && *pEnd != L'"' &&
           *pEnd != L'<')
    {
        pEnd++;
    }
    *pEnd = 0;

    CFindFile fileFind;
    CString sPath = bRelativePath ? (m_sDirectory + L'\\' + pStart) : pStart;
    if (fileFind.FindFile(sPath))
    {
        AddToFileList(m_fileList, fileFind, NULL);
    }
}

bool CFileList::TryReadingSlideShowList(const CString& sSlideShowFile)
{
    bool bUnicode = false;
    int nSeekPos = 0;
    FILE* fptr =
        OpenSlideShowFileDetectEncoding(sSlideShowFile, bUnicode, nSeekPos);
    if (fptr == NULL)
    {
        return false;
    }

    int FILE_BUFFER_SIZE =
        CSettingsProvider::This().MaxSlideShowFileListSize() * 1024;
    char* fileBuffOrig = new char[FILE_BUFFER_SIZE];
    const char* fileBuff = fileBuffOrig;
    const WCHAR* wideFileBuff =
        (const WCHAR*)fileBuffOrig;  // same buffer interpreted as Unicode
    fseek(fptr, nSeekPos, SEEK_SET);
    int nRealFileSizeChars =
        (int)fread(fileBuffOrig, 1, FILE_BUFFER_SIZE, fptr);
    if (bUnicode)
    {
        nRealFileSizeChars = nRealFileSizeChars / 2;
    }

    const int LINE_BUFF_SIZE = 512;
    WCHAR lineBuff[LINE_BUFF_SIZE + 1];
    bool bValid = true;
    int nTotalChars = 0;

    do
    {
        int nNumChars = 0;
        if (bUnicode)
        {
            bValid =
                ReadNextWideLine(wideFileBuff, nTotalChars, nRealFileSizeChars,
                                 lineBuff, LINE_BUFF_SIZE, nNumChars);
        }
        else
        {
            bValid = ReadNextAnsiLine(fileBuff, nTotalChars, nRealFileSizeChars,
                                      lineBuff, LINE_BUFF_SIZE, nNumChars);
        }
        if (!bValid)
        {
            // the file contains very long lines or null characters, it is most
            // likely not a text file
            break;
        }
        ParseAndAddSlideShowLine(lineBuff, nNumChars);
    } while (nTotalChars < nRealFileSizeChars);

    fclose(fptr);
    delete[] fileBuffOrig;
    return bValid;
}
