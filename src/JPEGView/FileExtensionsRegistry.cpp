#include "stdafx.h"
#include "FileExtensionsRegistry.h"
#include "Helpers.h"
#include "SettingsProvider.h"
#include "NLS.h"
#include "FileList.h"

#include <memory>

///////////////////////////////////////////////////////////////////////////////////
// Helpers
///////////////////////////////////////////////////////////////////////////////////

static RegResult ResetPermissionsForRegistryKey(LPCWSTR subKeyRelativeToHKCU);

// Auto closing registry key on destructor
class auto_hkey
{
public:
    auto_hkey(HKEY hKey)
    {
        m_hKey = hKey;
    }
    ~auto_hkey()
    {
        RegCloseKey(m_hKey);
    }

private:
    HKEY m_hKey;
};

// Gets a string value from the registry, given an open key and the name of the
// string value to get. If the name is NULL, the default value for the key is
// returned.
static bool GetRegistryStringValue(HKEY key, LPCWSTR name, CString& outValue)
{
    DWORD type = 0;
    const int buffsize = 512;
    WCHAR buff[buffsize + 1];
    DWORD size = buffsize * sizeof(WCHAR);
    bool bOk = RegQueryValueEx(key, name, NULL, &type, (LPBYTE)buff, &size) ==
               ERROR_SUCCESS;
    bOk = bOk && (type == REG_SZ || type == REG_EXPAND_SZ);
    if (bOk)
    {
        size_t charsRead = size / sizeof(WCHAR);
        if (charsRead > buffsize)
        {
            charsRead = buffsize;
        }
        buff[charsRead] = 0;
        outValue = buff;
    }
    return bOk;
}

// Checks if a registry key relative to HKEY_CURRENT_USER has the specified
// string value. If expectedValue is NULL, it is just checked if the keyName
// exists.
static bool ExistsAndHasStringValue(LPCWSTR path,
                                    LPCWSTR keyName,
                                    LPCWSTR expectedValue)
{
    HKEY key;
    if (RegOpenKeyEx(HKEY_CURRENT_USER, path, 0, KEY_READ, &key) ==
        ERROR_SUCCESS)
    {
        CString value;
        bool bOk = GetRegistryStringValue(key, keyName, value);
        bOk = bOk &&
              (expectedValue == NULL || _wcsicmp(value, expectedValue) == 0);
        RegCloseKey(key);
        return bOk;
    }
    return false;
}

// Sets a string value in the registry, given an open key and the name of the
// string value to set. If the name is NULL, the default value for the key is
// set.
static bool SetRegistryStringValue(HKEY key, LPCWSTR name, LPCWSTR stringValue)
{
    return RegSetValueEx(key, name, 0, REG_SZ, (const BYTE*)stringValue,
                         ((int)wcslen(stringValue) + 1) * sizeof(WCHAR)) ==
           ERROR_SUCCESS;
}

// Checks if JPEGView is registered as application in the registry
static bool IsRegistered()
{
    HKEY key;
    if (RegOpenKeyEx(HKEY_CURRENT_USER,
                     L"Software\\Classes\\Applications\\JPEGView."
                     L"exe\\shell\\open\\command",
                     0, KEY_READ, &key) == ERROR_SUCCESS)
    {
        CString value;
        bool bOk = GetRegistryStringValue(key, NULL, value);
        bOk = bOk && Helpers::stristr(
                         value, CSettingsProvider::This().GetEXEPath()) != NULL;
        RegCloseKey(key);
        return bOk;
    }
    return false;
}

// Gets the registry path for the registration of the given file extension,
// relative to HKCU
static CString GetRegKeyPathForExtension(LPCWSTR sExtension,
                                         bool bNewRegistryFormat)
{
    LPCWSTR sRegKeyPathFormat =
        bNewRegistryFormat ? L"Software\\Microsoft\\Windows\\CurrentVersion\\Ex"
                             L"plorer\\FileExts\\%s\\UserChoice"
                           : L"Software\\Microsoft\\Windows\\CurrentVersion\\Ex"
                             L"plorer\\FileExts\\%s";
    CString sRegKeyPath;
    sRegKeyPath.Format(sRegKeyPathFormat, sExtension);
    return sRegKeyPath;
}

// Gets the registry path for the registration of the given file extension where
// the MRU list is stored, relative to HKCU
static CString GetMRURegistryPathForExtension(LPCWSTR sExtension)
{
    CString sRegKeyPath;
    sRegKeyPath.Format(
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\%"
        L"s\\OpenWithList",
        sExtension);
    return sRegKeyPath;
}

static bool CheckJPEGViewIsShellOpenHandler(LPCWSTR sClassesName)
{
    CString sRegKeyPathForExtension =
        CString(sClassesName) + L"\\shell\\open\\command";
    HKEY subKey;
    if (RegOpenKeyEx(HKEY_CURRENT_USER,
                     CString(L"Software\\Classes\\") + sRegKeyPathForExtension,
                     0, KEY_READ, &subKey) != ERROR_SUCCESS)
    {
        if (RegOpenKeyEx(HKEY_CLASSES_ROOT, sRegKeyPathForExtension, 0,
                         KEY_READ, &subKey) != ERROR_SUCCESS)
        {
            return false;
        }
    }
    CString value;
    bool isRegistered = GetRegistryStringValue(subKey, NULL, value);
    isRegistered =
        isRegistered &&
        Helpers::stristr(value, CSettingsProvider::This().GetEXEPath()) != NULL;
    RegCloseKey(subKey);
    return isRegistered;
}

// Checks if the given extension is registered for JPEGView in
// HKEY_CLASSES_ROOT\Extension or HKCU\Software\Classes\Extension
static bool CheckExtensionRegisteredInClasses(LPCWSTR sExtension)
{
    HKEY key;
    if (RegOpenKeyEx(HKEY_CURRENT_USER,
                     CString(L"Software\\Classes\\") + sExtension, 0, KEY_READ,
                     &key) != ERROR_SUCCESS)
    {
        if (RegOpenKeyEx(HKEY_CLASSES_ROOT, sExtension, 0, KEY_READ, &key) !=
            ERROR_SUCCESS)
        {
            return false;
        }
    }

    bool isRegistered = false;
    CString value;
    if (GetRegistryStringValue(key, NULL, value))
    {
        isRegistered = CheckJPEGViewIsShellOpenHandler(value);
    }
    RegCloseKey(key);
    return isRegistered;
}

// Checks if the given extension is registered for JPEGView
static bool CheckExtensionRegistered(LPCWSTR sExtension,
                                     bool bNewRegistryFormat,
                                     bool& outRegisteredInHKLM)
{
    outRegisteredInHKLM = CheckExtensionRegisteredInClasses(sExtension);

    HKEY key;
    CString sRegKeyPathForExtension =
        GetRegKeyPathForExtension(sExtension, bNewRegistryFormat);
    if (RegOpenKeyEx(HKEY_CURRENT_USER, sRegKeyPathForExtension, 0, KEY_READ,
                     &key) == ERROR_SUCCESS)
    {
        CString value;
        bool userChoiceExists = GetRegistryStringValue(
            key, bNewRegistryFormat ? L"Progid" : L"Application", value);
        bool isRegistered;
        if (userChoiceExists)
        {
            isRegistered = Helpers::stristr(value, L"JPEGView.exe") != NULL ||
                           CheckJPEGViewIsShellOpenHandler(value);
        }
        else
        {
            isRegistered = outRegisteredInHKLM;
        }
        RegCloseKey(key);
        return isRegistered;
    }
    return outRegisteredInHKLM;
}

// Checks if the given key relative to HKCU exists
static bool ExistsKey(LPCWSTR subKeyRelativeToHKCU)
{
    HKEY key;
    if (RegOpenKeyEx(HKEY_CURRENT_USER, subKeyRelativeToHKCU, 0, KEY_READ,
                     &key) == ERROR_SUCCESS)
    {
        RegCloseKey(key);
        return true;
    }
    return false;
}

// Checks if the given key relative to HKEY_CLASSES_ROOT exists
static bool ExistsKeyHKCR(LPCWSTR subKeyRelativeToHKCR, bool& hasDefaultValue)
{
    hasDefaultValue = false;
    HKEY key;
    if (RegOpenKeyEx(HKEY_CLASSES_ROOT, subKeyRelativeToHKCR, 0, KEY_READ,
                     &key) == ERROR_SUCCESS)
    {
        CString value;
        hasDefaultValue = GetRegistryStringValue(key, NULL, value);
        RegCloseKey(key);
        return true;
    }
    return false;
}

// Checks if under the given subkey (relative to HKCU) there is a 'Hash' key
static bool IsProtectedByHash(LPCWSTR subKeyRelativeToHKCU,
                              bool checkForRegistration)
{
    HKEY key;
    if (RegOpenKeyEx(HKEY_CURRENT_USER, subKeyRelativeToHKCU, 0, KEY_READ,
                     &key) == ERROR_SUCCESS)
    {
        CString value;
        bool hasHashValue = GetRegistryStringValue(key, L"Hash", value);
        bool hasProgId = GetRegistryStringValue(key, L"ProgId", value);
        RegCloseKey(key);
        return checkForRegistration
                   ? hasHashValue &&
                         !(hasProgId && value == L"Applications\\JPEGView.exe")
                   : hasHashValue;
    }
    return false;
}

// Registers JPEGView in the MRU list for the extension so that it appears in
// the 'Open with' list
static void RegisterInMRU(LPCWSTR sRegMRUPath)
{
    HKEY key;
    if (RegOpenKeyEx(HKEY_CURRENT_USER, sRegMRUPath, 0, KEY_READ | KEY_WRITE,
                     &key) != ERROR_SUCCESS)
    {
        return;
    }

    auto_hkey autoKey(key);

    CString mruList;
    if (!GetRegistryStringValue(key, L"MRUList", mruList) || mruList.IsEmpty())
    {
        // No MRU list yet, create new list containing JPEGView.exe
        if (SetRegistryStringValue(key, L"MRUList", L"a"))
        {
            SetRegistryStringValue(key, L"a", L"JPEGView.exe");
        }
        return;
    }

    for (int index = 0; index < mruList.GetLength(); index++)
    {
        CString mruEntry = CString(mruList.GetAt(index));
        CString mruValue;
        if (GetRegistryStringValue(key, mruEntry, mruValue))
        {
            if (mruValue == L"JPEGView.exe")
            {
                return;  // already in MRU list, do nothing
            }
        }
    }
    // append another entry to the MRU list with JPEGView.exe
    CString nextMRUEntry =
        CString(wchar_t(mruList.GetAt(mruList.GetLength() - 1) + 1));
    // another solution
    // https://stackoverflow.com/questions/12602526/how-can-i-convert-an-int-to-a-cstring
    // could not just cast CString(int), kept getting
    // error C2440: '<function-style-cast>': cannot convert from 'int' to
    // 'ATL::CString' CString nextMRUEntry; nextMRUEntry.Format(L"%d",
    // mruList.GetAt(mruList.GetLength() - 1) + 1);
    if (nextMRUEntry.GetAt(0) <= L'z' &&
        SetRegistryStringValue(key, L"MRUList", mruList + nextMRUEntry))
    {
        SetRegistryStringValue(key, nextMRUEntry, L"JPEGView.exe");
    }
}

// Registers the given extension for JPEGView
static RegResult RegisterExtension(LPCWSTR sExtension,
                                   bool bNewRegistryFormat,
                                   bool bIsWindows8,
                                   bool bChangeDACLIfRequired)
{
    bool hasDefaultValue;
    bool existsKeyHKCR = ExistsKeyHKCR(sExtension, hasDefaultValue);
    if (!existsKeyHKCR || !hasDefaultValue)
    {
        // The extension is not registered globally in HKEY_CLASSES_ROOT. Create
        // the registration in HKEY_CURRENT_USER.
        CString keyPath = CString(L"Software\\Classes\\") + sExtension;
        bool existsHKCU = ExistsKey(keyPath);
        HKEY key;
        if (!existsHKCU)
        {
            if (RegCreateKeyEx(HKEY_CURRENT_USER, keyPath, 0, NULL, 0,
                               KEY_WRITE | KEY_READ, NULL, &key,
                               NULL) != ERROR_SUCCESS)
            {
                return Reg_ErrorWriteKey;
            }
        }
        else if (RegOpenKeyEx(HKEY_CURRENT_USER, keyPath, 0,
                              KEY_WRITE | KEY_READ, &key) != ERROR_SUCCESS)
        {
            return Reg_ErrorWriteKey;
        }
        CString autoFile = CString(sExtension + 1) + L"_auto_file";
        CString notUsed;
        if (!GetRegistryStringValue(key, NULL, notUsed))
        {
            // write the default value as "xxx_auto_file" if none exist yet
            if (!SetRegistryStringValue(key, NULL, autoFile))
            {
                RegCloseKey(key);
                return Reg_ErrorWriteKey;
            }
        }
        RegCloseKey(key);

        CString shellOpenPath = CString(L"Software\\Classes\\") + autoFile +
                                L"\\shell\\open\\command";
        if (!ExistsKey(shellOpenPath))
        {
            if (RegCreateKeyEx(HKEY_CURRENT_USER, shellOpenPath, 0, NULL, 0,
                               KEY_WRITE | KEY_READ, NULL, &key,
                               NULL) != ERROR_SUCCESS)
            {
                return Reg_ErrorWriteKey;
            }
            CString startupCommand;
            startupCommand.Format(L"\"%sJPEGView.exe\" \"%%1\"",
                                  CSettingsProvider::This().GetEXEPath());
            if (!SetRegistryStringValue(key, NULL, startupCommand))
            {
                RegCloseKey(key);
                return Reg_ErrorWriteKey;
            }
            RegCloseKey(key);
        }
    }

    CString sRegKeyPathForExtension =
        GetRegKeyPathForExtension(sExtension, bNewRegistryFormat);
    CString sRegMRUPathForExtension =
        GetMRURegistryPathForExtension(sExtension);

    if (bIsWindows8 && IsProtectedByHash(sRegKeyPathForExtension, true))
    {
        RegisterInMRU(sRegMRUPathForExtension);
        return Reg_ErrorProtectedByHash;
    }

    HKEY key = NULL;
    bool bCanWriteKey =
        (RegCreateKeyEx(HKEY_CURRENT_USER, sRegKeyPathForExtension, 0, NULL, 0,
                        KEY_WRITE | KEY_READ, NULL, &key,
                        NULL) == ERROR_SUCCESS);
    if (!bCanWriteKey)
    {
        if (ExistsKey(sRegKeyPathForExtension))
        {
            // no rights to write to the key
            if (!bChangeDACLIfRequired)
            {
                return Reg_WarningNeedsChangeDACL;
            }
            // try to change the DACL to get the rights
            RegResult result =
                ResetPermissionsForRegistryKey(sRegKeyPathForExtension);
            if (result != Reg_Success)
            {
                return result;
            }
            bCanWriteKey =
                (RegCreateKeyEx(HKEY_CURRENT_USER, sRegKeyPathForExtension, 0,
                                NULL, 0, KEY_WRITE | KEY_READ, NULL, &key,
                                NULL) == ERROR_SUCCESS);
        }
        else
        {
            return Reg_ErrorWriteKey;
        }
    }

    if (bCanWriteKey)
    {
        auto_hkey autoKey(key);
        LPCWSTR sKeyName = bNewRegistryFormat ? L"Progid" : L"Application";
        CString value;
        bool bOk = GetRegistryStringValue(key, sKeyName, value);
        if (bOk)
        {
            if (Helpers::stristr(value, L"JPEGView.exe") == NULL)
            {
                // another application is set as default viewer, backup this
                if (!SetRegistryStringValue(key, CString(sKeyName) + L"_backup",
                                            value))
                {
                    return Reg_ErrorWriteKey;
                }
            }
            else
            {
                // already registered for JPEGView
                return Reg_Success;
            }
        }
        bOk = SetRegistryStringValue(key, sKeyName,
                                     bNewRegistryFormat
                                         ? L"Applications\\JPEGView.exe"
                                         : L"JPEGView.exe");

        if (bOk && bNewRegistryFormat)
        {
            RegisterInMRU(sRegMRUPathForExtension);
        }

        return bOk ? Reg_Success : Reg_ErrorWriteKey;
    }
    return Reg_ErrorWriteKey;
}

static RegResult UnregisterExtension(LPCWSTR sExtension,
                                     bool bNewRegistryFormat,
                                     bool bIsWindows8,
                                     bool bChangeDACLIfRequired)
{
    bool bRegisteredInHKLM;
    bool bRegistered = CheckExtensionRegistered(sExtension, bNewRegistryFormat,
                                                bRegisteredInHKLM);
    if (!bRegistered || bRegisteredInHKLM)
    {
        return Reg_Success;
    }

    CString sRegKeyPathForExtension =
        GetRegKeyPathForExtension(sExtension, bNewRegistryFormat);

    if (bIsWindows8 && IsProtectedByHash(sRegKeyPathForExtension, false))
    {
        return Reg_ErrorProtectedByHash;
    }

    HKEY key = NULL;
    bool bCanWriteKey =
        (RegOpenKeyEx(HKEY_CURRENT_USER, sRegKeyPathForExtension, 0,
                      DELETE | KEY_WRITE | KEY_READ, &key) == ERROR_SUCCESS);
    if (!bCanWriteKey)
    {
        if (ExistsKey(sRegKeyPathForExtension))
        {
            // no rights to write to the key
            if (!bChangeDACLIfRequired)
            {
                return Reg_WarningNeedsChangeDACL;
            }
            // try to change the DACL to get the rights
            RegResult result =
                ResetPermissionsForRegistryKey(sRegKeyPathForExtension);
            if (result != Reg_Success)
            {
                return result;
            }
            bCanWriteKey =
                (RegOpenKeyEx(HKEY_CURRENT_USER, sRegKeyPathForExtension, 0,
                              DELETE | KEY_WRITE | KEY_READ,
                              &key) == ERROR_SUCCESS);
        }
        else
        {
            return Reg_ErrorWriteKey;
        }
    }

    if (bCanWriteKey)
    {
        auto_hkey autoKey(key);
        LPCWSTR sKeyName = bNewRegistryFormat ? L"Progid" : L"Application";
        bool bOk = RegDeleteValue(key, sKeyName) == ERROR_SUCCESS;
        if (bOk)
        {
            // if deletion succeeded, check if there is a backup value and
            // restore if yes
            CString sBackupValue;
            if (GetRegistryStringValue(key, CString(sKeyName) + L"_backup",
                                       sBackupValue))
            {
                if (SetRegistryStringValue(key, sKeyName, sBackupValue))
                {
                    RegDeleteValue(key, CString(sKeyName) + L"_backup");
                }
            }
        }
        return bOk ? Reg_Success : Reg_ErrorWriteKey;
    }
    return Reg_ErrorWriteKey;
}

// Removes all 'Deny' access control entries from the DACL of the given subkey
// relative to HKCU and adds the 'Interactive User' to have full access
static RegResult ResetPermissionsForRegistryKey(LPCWSTR subKeyRelativeToHKCU)
{
    HKEY hKey = NULL;
    if (ERROR_SUCCESS != ::RegOpenKeyEx(HKEY_CURRENT_USER, subKeyRelativeToHKCU,
                                        0, WRITE_DAC | READ_CONTROL, &hKey))
    {
        return Reg_ErrorNeedsWriteDACLRights;
    }

    auto_hkey autoKey(hKey);

    const int MAX_SIZE_SEC_DESC = 1024;
    std::unique_ptr<char[]> auto_ptr_sec_desc(new char[MAX_SIZE_SEC_DESC]);
    SECURITY_DESCRIPTOR* pExistingSecDesc =
        (SECURITY_DESCRIPTOR*)auto_ptr_sec_desc.get();

    // Get the existing DACL of the registry key
    DWORD sizeDecDesc = MAX_SIZE_SEC_DESC;
    if (ERROR_SUCCESS !=
        ::RegGetKeySecurity(hKey,
                            (SECURITY_INFORMATION)DACL_SECURITY_INFORMATION,
                            pExistingSecDesc, &sizeDecDesc))
    {
        return Reg_ErrorChangeDACL;
    }
    BOOL hasDACL = FALSE, aclDefaulted;
    PACL pACL = NULL;
    if (!::GetSecurityDescriptorDacl(pExistingSecDesc, &hasDACL, &pACL,
                                     &aclDefaulted))
    {
        return Reg_ErrorChangeDACL;
    }

    // Obtain DACL information.
    ACL_SIZE_INFORMATION asi{};
    if (pACL != NULL &&
        !::GetAclInformation(pACL, (LPVOID)&asi,
                             (DWORD)sizeof(ACL_SIZE_INFORMATION),
                             AclSizeInformation))
    {
        return Reg_ErrorChangeDACL;
    }

    // Prepare SID for interactive user
    SID_IDENTIFIER_AUTHORITY SecIA = SECURITY_NT_AUTHORITY;
    PSID pSid = NULL;
    if (FALSE == ::AllocateAndInitializeSid(&SecIA, 1, SECURITY_INTERACTIVE_RID,
                                            0, 0, 0, 0, 0, 0, 0, &pSid))
    {
        return Reg_ErrorChangeDACL;
    }

    BOOL bSuccess = FALSE;

    DWORD dwAclSize = 2048;  // that should be enough...
    PACL pDacl = (PACL) new BYTE[dwAclSize];

    if (TRUE == ::InitializeAcl(pDacl, dwAclSize, ACL_REVISION))
    {
        if (TRUE ==
            ::AddAccessAllowedAce(pDacl, ACL_REVISION, KEY_ALL_ACCESS, pSid))
        {
            // Loop through all the existing ACEs to copy over but exclude the
            // ACCESS_DENIED_ACE_TYPE ACEs
            if (hasDACL && pACL != NULL)
            {
                for (int i = 0; i < (int)asi.AceCount; i++)
                {
                    // Get current ACE.
                    ACCESS_ALLOWED_ACE* pace;
                    if (::GetAce(pACL, i, (LPVOID*)&pace))
                    {
                        // Build the new ACL but exclude the access denied ACEs
                        if (pace->Header.AceType != ACCESS_DENIED_ACE_TYPE)
                        {
                            ::AddAce(pDacl, ACL_REVISION, MAXDWORD, pace,
                                     ((PACE_HEADER)pace)->AceSize);
                        }
                    }
                }
            }

            // Add the new DACL for the registry key
            SECURITY_DESCRIPTOR SecDesc;
            if (TRUE == ::InitializeSecurityDescriptor(
                            &SecDesc, SECURITY_DESCRIPTOR_REVISION))
            {
                if (TRUE ==
                    ::SetSecurityDescriptorDacl(&SecDesc, TRUE, pDacl, FALSE))
                {
                    bSuccess =
                        (ERROR_SUCCESS ==
                         ::RegSetKeySecurity(
                             hKey,
                             (SECURITY_INFORMATION)DACL_SECURITY_INFORMATION,
                             &SecDesc));
                }
            }
        }
    }

    delete[] (BYTE*)pDacl;
    if (pSid != NULL)
    {
        ::FreeSid(pSid);
    }

    return bSuccess ? Reg_Success : Reg_ErrorChangeDACL;
}

///////////////////////////////////////////////////////////////////////////////////
// Class definition
///////////////////////////////////////////////////////////////////////////////////

CFileExtensionsRegistry::CFileExtensionsRegistry()
{
    int version = Helpers::GetWindowsVersion();
    // Starting with Windows Vista, the Windows Explorer uses a different
    // location to register file extensions
    m_bNewRegistryFormat = version >= 600;
    m_bIsWindows8 = version >= 602;
    m_bIsJPEGViewRegistered = IsRegistered();
}

bool CFileExtensionsRegistry::RegisterJPEGView()
{
    if (!m_bIsJPEGViewRegistered)
    {
        HKEY key;
        if (RegCreateKeyEx(HKEY_CURRENT_USER,
                           L"Software\\Classes\\Applications\\JPEGView."
                           L"exe\\shell\\open\\command",
                           0, NULL, 0, KEY_WRITE, NULL, &key,
                           NULL) == ERROR_SUCCESS)
        {
            CString value;
            value.Format(L"\"%sJPEGView.exe\" \"%%1\"",
                         CSettingsProvider::This().GetEXEPath());

            bool bOk = SetRegistryStringValue(key, NULL, value);
            RegCloseKey(key);
            return bOk;
        }
        return false;
    }
    return true;
}

bool CFileExtensionsRegistry::CheckIfOpenedByJPEGView(LPCWSTR sExtensionList,
                                                      bool& outRegisteredInHKLM)
{
    bool bOk = false;
    int nNumChars = (int)wcslen(sExtensionList);
    int nStart = 0;
    outRegisteredInHKLM = false;
    for (int i = 0; i <= nNumChars; i++)
    {
        if (sExtensionList[i] == L';' || sExtensionList[i] == 0)
        {
            CString sExtension(&sExtensionList[nStart], i - nStart);
            if (sExtension.GetLength() >= 3)
            {
                CString sExtensionStripped(&((LPCWSTR)sExtension)[1]);
                sExtensionStripped.MakeLower();
                if (sExtensionStripped.GetAt(0) == L'.')
                {
                    bool bThisExtRegisteredInHKLM;
                    if (!CheckExtensionRegistered(sExtensionStripped,
                                                  m_bNewRegistryFormat,
                                                  bThisExtRegisteredInHKLM))
                    {
                        return false;
                    }
                    if (bThisExtRegisteredInHKLM)
                    {
                        outRegisteredInHKLM = true;
                    }
                    bOk = true;
                }
            }
            nStart = i + 1;
        }
    }
    return bOk;
}

RegResult CFileExtensionsRegistry::RegisterFileExtension(
    LPCWSTR sExtension,
    bool bChangeDACLIfRequired)
{
    int nNumChars = (int)wcslen(sExtension);
    if (nNumChars >= 3)
    {
        CString sExtensionStripped(&((LPCWSTR)sExtension)[1]);
        sExtensionStripped.MakeLower();
        if (sExtensionStripped.GetAt(0) == L'.')
        {
            return RegisterExtension(sExtensionStripped, m_bNewRegistryFormat,
                                     m_bIsWindows8, bChangeDACLIfRequired);
        }
    }
    return Reg_Internal;
}

RegResult CFileExtensionsRegistry::UnregisterFileExtension(
    LPCWSTR sExtension,
    bool bChangeDACLIfRequired)
{
    int nNumChars = (int)wcslen(sExtension);
    if (nNumChars >= 3)
    {
        CString sExtensionStripped(&((LPCWSTR)sExtension)[1]);
        sExtensionStripped.MakeLower();
        if (sExtensionStripped.GetAt(0) == L'.')
        {
            return UnregisterExtension(sExtensionStripped, m_bNewRegistryFormat,
                                       m_bIsWindows8, bChangeDACLIfRequired);
        }
    }
    return Reg_Internal;
}

CFileExtensionsRegistrationWindows8::CFileExtensionsRegistrationWindows8()
{
}

bool CFileExtensionsRegistrationWindows8::RegisterJPEGView()
{
    // ProgId
    CString startupCommand;
    startupCommand.Format(L"\"%sJPEGView.exe\" \"%%1\"",
                          CSettingsProvider::This().GetEXEPath());
    if (!WriteStringValue(
            L"Software\\Classes\\JPEGViewImageFile\\shell\\open\\command", NULL,
            startupCommand))
    {
        return false;
    }

    // Set as RegisteredApplications and declare capabilities
    if (!WriteStringValue(L"Software\\RegisteredApplications", L"JPEGView",
                          L"Software\\JPEGView\\Capabilities"))
    {
        return false;
    }
    if (!WriteStringValue(
            L"Software\\JPEGView\\Capabilities", L"ApplicationDescription",
            CNLS::GetString(L"JPEGView is a lean, fast and highly configurable "
                            L"viewer/editor for JPEG, BMP, PNG, WEBP, TGA, GIF "
                            L"and TIFF images with a minimal GUI.")))
    {
        return false;
    }
    if (!WriteStringValue(L"Software\\JPEGView\\Capabilities",
                          L"ApplicationName", L"JPEGView"))
    {
        return false;
    }

    // Declare all supported file endings
    CString fileEndings = CFileList::GetSupportedFileEndings();
    int length = fileEndings.GetLength();
    LPWSTR buffer = fileEndings.GetBuffer(length + 1);
    LPCWSTR fileEnding = buffer;
    for (int i = 0; i <= length; i++)
    {
        if (buffer[i] == L';' || buffer[i] == 0)
        {
            fileEnding++;  // strip the *
            buffer[i] = 0;
            if (!WriteStringValue(
                    L"Software\\JPEGView\\Capabilities\\FileAssociations",
                    fileEnding, L"JPEGViewImageFile"))
            {
                return false;
            }
            fileEnding = &(buffer[i + 1]);
        }
    }
    fileEndings.ReleaseBuffer();

    return true;
}

// Redefined because WINVER is set to Windows XP to make JPEGView running under
// XP, therefore these interface is not defined
MIDL_INTERFACE("1f76a169-f994-40ac-8fc8-0959e8874710")
IApplicationAssociationRegistrationUI_ : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE LaunchAdvancedAssociationUI(
        /* [string][in] */ __RPC__in_string LPCWSTR pszAppRegistryName) = 0;
};

void CFileExtensionsRegistrationWindows8::LaunchApplicationAssociationDialog()
{
    const GUID CLSID_ApplicationAssociationRegistrationUI_ = {
        0x1968106d,
        0xf3b5,
        0x44cf,
        {0x89, 0x0e, 0x11, 0x6f, 0xcb, 0x9e, 0xce, 0xf1}};

    IApplicationAssociationRegistrationUI_*
        applicationAssociationRegistrationUI = NULL;

    HRESULT hr = ::CoCreateInstance(
        CLSID_ApplicationAssociationRegistrationUI_, NULL, CLSCTX_INPROC_SERVER,
        __uuidof(IApplicationAssociationRegistrationUI_),
        (LPVOID*)&applicationAssociationRegistrationUI);

    if (SUCCEEDED(hr) && applicationAssociationRegistrationUI != NULL)
    {
        applicationAssociationRegistrationUI->LaunchAdvancedAssociationUI(
            L"JPEGView");
        applicationAssociationRegistrationUI->Release();
    }
}

bool CFileExtensionsRegistrationWindows8::WriteStringValue(LPCWSTR path,
                                                           LPCWSTR keyName,
                                                           LPCWSTR value)
{
    if (!ExistsAndHasStringValue(path, keyName, value))
    {
        HKEY key;
        if (RegOpenKeyEx(HKEY_CURRENT_USER, path, 0, KEY_WRITE, &key) !=
            ERROR_SUCCESS)
        {
            if (RegCreateKeyEx(HKEY_CURRENT_USER, path, 0, NULL, 0,
                               KEY_WRITE | KEY_READ, NULL, &key,
                               NULL) != ERROR_SUCCESS)
            {
                m_lastFailedRegistryKey = path;
                return false;
            }
        }

        bool canWrite = SetRegistryStringValue(key, keyName, value);
        if (!canWrite)
        {
            m_lastFailedRegistryKey =
                CString(path) + L'-' +
                ((keyName == NULL) ? L"[Default]" : keyName);
        }

        RegCloseKey(key);

        return canWrite;
    }
    // String value already exists and has the correct value
    return true;
}