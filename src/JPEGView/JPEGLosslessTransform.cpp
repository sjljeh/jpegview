#include "stdafx.h"
#include "JPEGLosslessTransform.h"
#include "Helpers.h"
#include "libjpeg-turbo\include\turbojpeg.h"

static CJPEGLosslessTransform::EResult _DoTransformation(
    LPCWSTR sInputFile,
    LPCWSTR sOutputFile,
    tjtransform& transform);
static unsigned char* _ReadFile(LPCWSTR sFileName, unsigned int& nLengthBytes);
static bool _WriteFile(LPCWSTR sFileName,
                       unsigned char* pBuffer,
                       unsigned int nLengthBytes);
static int _TransformationEnumToOpCode(
    CJPEGLosslessTransform::ETransformation transformation);

// Performs a lossless JPEG transformation, transforming the input file and
// writing the result to the output file. Input and output file can be
// identical, then the input file is overwritten by the resulting output file.
CJPEGLosslessTransform::EResult CJPEGLosslessTransform::PerformTransformation(
    LPCWSTR sInputFile,
    LPCWSTR sOutputFile,
    CJPEGLosslessTransform::ETransformation transformation,
    bool bAllowTrim)
{
    tjtransform transform{};
    transform.op = _TransformationEnumToOpCode(transformation);
    transform.options = bAllowTrim ? TJXOPT_TRIM : TJXOPT_PERFECT;

    return _DoTransformation(sInputFile, sOutputFile, transform);
}

// Performs a lossless JPEG crop, using the input file and writing the result to
// the output file. Input and output file can be identical, then the input file
// is overwritten by the resulting output file.
CJPEGLosslessTransform::EResult CJPEGLosslessTransform::PerformCrop(
    LPCWSTR sInputFile,
    LPCWSTR sOutputFile,
    const CRect& cropRect)
{
    tjtransform transform{};
    transform.op = TJXOP_NONE;
    transform.options = TJXOPT_PERFECT | TJXOPT_CROP;
    transform.r.x = cropRect.left;
    transform.r.y = cropRect.top;
    transform.r.w = cropRect.Width();
    transform.r.h = cropRect.Height();

    return _DoTransformation(sInputFile, sOutputFile, transform);
}

static CJPEGLosslessTransform::EResult _DoTransformation(LPCWSTR sInputFile,
                                                         LPCWSTR sOutputFile,
                                                         tjtransform& transform)
{
    CJPEGLosslessTransform::EResult eResult = CJPEGLosslessTransform::Success;

    tjhandle hTransform = tj3Init(TJINIT_TRANSFORM);
    if (hTransform == NULL)
    {
        return CJPEGLosslessTransform::TransformationFailed;
    }

    unsigned int nNumBytesInput;
    unsigned char* pInputJPEGBytes = _ReadFile(sInputFile, nNumBytesInput);
    if (pInputJPEGBytes != NULL)
    {
        unsigned char* pOutputJPEGBytes = NULL;
        size_t nNumBytesOutput = 0;
        if (0 == tj3Transform(hTransform, pInputJPEGBytes, nNumBytesInput, 1,
                              &pOutputJPEGBytes, &nNumBytesOutput,
                              &transform) &&
            pOutputJPEGBytes != NULL)
        {
            if (nNumBytesOutput != (size_t)(unsigned int)nNumBytesOutput ||
                !_WriteFile(sOutputFile, pOutputJPEGBytes,
                            (unsigned int)nNumBytesOutput))
            {
                eResult = CJPEGLosslessTransform::WriteFileFailed;
            }
        }
        else
        {
            eResult = CJPEGLosslessTransform::TransformationFailed;
        }
        if (pOutputJPEGBytes != NULL)
        {
            tj3Free(pOutputJPEGBytes);
        }
    }
    else
    {
        eResult = CJPEGLosslessTransform::ReadFileFailed;
    }

    delete[] pInputJPEGBytes;

    tj3Destroy(hTransform);

    return eResult;
}

static unsigned char* _ReadFile(LPCWSTR sFileName, unsigned int& nLengthBytes)
{
    const unsigned int MAX_JPEG_FILE_SIZE = 1024 * 1024 * 50;  // 50 MB

    nLengthBytes = 0;
    HANDLE hFile = ::CreateFile(sFileName, GENERIC_READ, FILE_SHARE_READ, NULL,
                                OPEN_EXISTING, 0, NULL);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        return NULL;
    }

    long long nFileSize = Helpers::GetFileSize(hFile);
    if (nFileSize <= 0 || nFileSize > MAX_JPEG_FILE_SIZE)
    {
        ::CloseHandle(hFile);
        return NULL;
    }

    unsigned int nFileSize32 = (unsigned int)nFileSize;
    unsigned char* pBuffer = new (std::nothrow) unsigned char[nFileSize32];
    if (pBuffer == NULL)
    {
        ::CloseHandle(hFile);
        return NULL;
    }

    DWORD nNumBytesRead = 0;
    if (::ReadFile(hFile, pBuffer, nFileSize32, &nNumBytesRead, NULL) &&
        nNumBytesRead == nFileSize32)
    {
        ::CloseHandle(hFile);
        nLengthBytes = nFileSize32;
        return pBuffer;
    }
    delete[] pBuffer;
    ::CloseHandle(hFile);
    return NULL;
}

static HANDLE _CreateSiblingTempFile(LPCWSTR sTargetFileName,
                                     CString& sTempFileName)
{
    DWORD pid = ::GetCurrentProcessId();
    DWORD tick = ::GetTickCount();
    for (unsigned int attempt = 0; attempt < 100; ++attempt)
    {
        sTempFileName.Format(L"%s.%x.%u.tmp", sTargetFileName,
                             (unsigned int)(pid ^ tick), attempt);
        HANDLE hFile = ::CreateFile(sTempFileName, GENERIC_WRITE, 0, NULL,
                                    CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile != INVALID_HANDLE_VALUE)
        {
            return hFile;
        }
        if (::GetLastError() != ERROR_FILE_EXISTS)
        {
            break;
        }
    }
    sTempFileName.Empty();
    return INVALID_HANDLE_VALUE;
}

static bool _WriteFile(LPCWSTR sFileName,
                       unsigned char* pBuffer,
                       unsigned int nLengthBytes)
{
    if (pBuffer == NULL || nLengthBytes == 0)
    {
        return false;
    }

    FILETIME lastWriteTime{};
    bool bRestoreWriteTime = false;
    HANDLE hExisting = ::CreateFile(sFileName, GENERIC_READ,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                    OPEN_EXISTING, 0, NULL);
    if (hExisting != INVALID_HANDLE_VALUE)
    {
        bRestoreWriteTime =
            (::GetFileTime(hExisting, NULL, NULL, &lastWriteTime) != FALSE);
        ::CloseHandle(hExisting);
    }

    // Write to a unique sibling temporary file in the same directory, then
    // atomically replace the target.
    CString sTempFileName;
    HANDLE hFile = _CreateSiblingTempFile(sFileName, sTempFileName);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        return false;
    }

    DWORD nNumBytesWritten = 0;
    bool bOk = (::WriteFile(hFile, pBuffer, nLengthBytes, &nNumBytesWritten,
                            NULL) != FALSE) &&
               (nNumBytesWritten == nLengthBytes);

    if (bOk && bRestoreWriteTime)
    {
        ::SetFileTime(hFile, NULL, NULL, &lastWriteTime);
    }

    ::CloseHandle(hFile);

    if (bOk)
    {
        if (!::MoveFileEx(sTempFileName, sFileName,
                          MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        {
            bOk = false;
        }
    }

    if (!bOk)
    {
        ::DeleteFile(sTempFileName);
    }

    return bOk;
}

static int _TransformationEnumToOpCode(
    CJPEGLosslessTransform::ETransformation transformation)
{
    switch (transformation)
    {
        case CJPEGLosslessTransform::Rotate90:
            return TJXOP_ROT90;
        case CJPEGLosslessTransform::Rotate270:
            return TJXOP_ROT270;
        case CJPEGLosslessTransform::Rotate180:
            return TJXOP_ROT180;
        case CJPEGLosslessTransform::MirrorH:
            return TJXOP_HFLIP;
        case CJPEGLosslessTransform::MirrorV:
            return TJXOP_VFLIP;
        default:
            return TJXOP_NONE;
    }
}