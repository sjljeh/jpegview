#include "stdafx.h"
#include "Clipboard.h"
#include "JPEGImage.h"
#include "Helpers.h"
#include "BasicProcessing.h"
#include "MaxImageDef.h"
#include <cstdint>
#include <gdiplus.h>

static void CopyOriginalFileNameToClipboard(LPCWSTR filename)
{
    if (filename == NULL)
    {
        return;
    }
    size_t fileNameLength = wcslen(filename);
    size_t fileNameLengthBytes = sizeof(wchar_t) * (fileNameLength + 1);
    DROPFILES df = {sizeof(DROPFILES), {0, 0}, 0, TRUE};
    HGLOBAL hMem = ::GlobalAlloc(GMEM_ZEROINIT | GMEM_MOVEABLE | GMEM_DDESHARE,
                                 sizeof(DROPFILES) + fileNameLengthBytes +
                                     sizeof(wchar_t));  // for double NULL char
    if (hMem == NULL)
    {
        return;
    }
    WCHAR* pGlobal = (WCHAR*)::GlobalLock(hMem);
    if (pGlobal == NULL)
    {
        ::GlobalFree(hMem);
        return;
    }
    size_t offset = sizeof(DROPFILES) / sizeof(wchar_t);
    ::CopyMemory(pGlobal, &df, sizeof(DROPFILES));
    ::CopyMemory(pGlobal + offset, filename,
                 fileNameLengthBytes);  // that's pGlobal + 20 bytes (the size
                                        // of DROPFILES);
    pGlobal[offset + fileNameLength + 1] = 0;  // add additional NULL character
    ::GlobalUnlock(hMem);
    if (::SetClipboardData(CF_HDROP, hMem) == NULL)
    {
        ::GlobalFree(hMem);
    }
}

static void CopyFileNameTextToClipboard(LPCWSTR filename)
{
    if (filename == NULL)
    {
        return;
    }
    size_t fileNameLength = wcslen(filename);
    size_t fileNameLengthBytes = sizeof(wchar_t) * (fileNameLength + 1);
    HGLOBAL hMem = ::GlobalAlloc(
        GMEM_ZEROINIT | GMEM_MOVEABLE | GMEM_DDESHARE,
        fileNameLengthBytes + sizeof(wchar_t));  // for double NULL char
    if (hMem == NULL)
    {
        return;
    }
    WCHAR* pGlobal = (WCHAR*)::GlobalLock(hMem);
    if (pGlobal == NULL)
    {
        ::GlobalFree(hMem);
        return;
    }
    ::CopyMemory(pGlobal, filename, fileNameLengthBytes);
    pGlobal[fileNameLength + 1] = 0;  // add additional NULL character
    ::GlobalUnlock(hMem);
    if (::SetClipboardData(CF_UNICODETEXT, hMem) == NULL)
    {
        ::GlobalFree(hMem);
    }
}

void CClipboard::CopyImageToClipboard(HWND hWnd,
                                      CJPEGImage* pImage,
                                      LPCWSTR fileName)
{
    if (pImage == NULL || pImage->DIBPixelsLastProcessed(true) == NULL)
    {
        return;
    }

    pImage->EnableDimming(false);
    DoCopy(hWnd, pImage->DIBWidth(), pImage->DIBHeight(),
           pImage->DIBPixelsLastProcessed(true),
           pImage->IsClipboardImage() ? NULL : fileName);
    pImage->EnableDimming(true);
}

void CClipboard::CopyFullImageToClipboard(
    HWND hWnd,
    CJPEGImage* pImage,
    const CImageProcessingParams& procParams,
    EProcessingFlags eFlags,
    LPCWSTR fileName)
{
    if (pImage == NULL)
    {
        return;
    }
    CopyFullImageToClipboard(
        hWnd, pImage, procParams, eFlags,
        CRect(0, 0, pImage->OrigWidth(), pImage->OrigHeight()), fileName);
}

void CClipboard::CopyFullImageToClipboard(
    HWND hWnd,
    CJPEGImage* pImage,
    const CImageProcessingParams& procParams,
    EProcessingFlags eFlags,
    CRect clipRect,
    LPCWSTR fileName)
{
    if (pImage == NULL)
    {
        return;
    }

    clipRect.left = max(0, clipRect.left);
    clipRect.top = max(0, clipRect.top);
    clipRect.right = min(pImage->OrigWidth(), clipRect.right);
    clipRect.bottom = min(pImage->OrigHeight(), clipRect.bottom);
    if (clipRect.Width() <= 0 || clipRect.Height() <= 0)
    {
        return;
    }

    pImage->EnableDimming(false);
    void* pDIB = pImage->GetDIB(pImage->OrigSize(), clipRect.Size(),
                                clipRect.TopLeft(), procParams, eFlags);
    if (pDIB != NULL)
    {
        DoCopy(hWnd, clipRect.Width(), clipRect.Height(), pDIB,
               pImage->IsClipboardImage() ? NULL : fileName);
    }
    pImage->EnableDimming(true);
}

void CClipboard::CopyPathToClipboard(HWND hWnd,
                                     CJPEGImage* pImage,
                                     LPCWSTR fileName)
{
    if (pImage == NULL || pImage->DIBPixelsLastProcessed(true) == NULL ||
        fileName == NULL)
    {
        return;
    }
    pImage->EnableDimming(false);
    DoCopyFileNameText(hWnd, fileName);
    pImage->EnableDimming(true);
}

CJPEGImage* CClipboard::PasteImageFromClipboard(
    HWND hWnd,
    const CImageProcessingParams& /*procParams*/,
    EProcessingFlags /*eFlags*/)
{
    if (!::OpenClipboard(hWnd))
    {
        return NULL;
    }

    CJPEGImage* pImage = NULL;
    HANDLE handle = ::GetClipboardData(CF_DIB);
    if (handle != NULL)
    {
        SIZE_T cbSize = ::GlobalSize(handle);
        BITMAPINFO* pbmInfo = (BITMAPINFO*)::GlobalLock(handle);
        if (pbmInfo != NULL)
        {
            if (cbSize >= sizeof(BITMAPINFOHEADER) &&
                pbmInfo->bmiHeader.biSize >= sizeof(BITMAPINFOHEADER) &&
                pbmInfo->bmiHeader.biSize <= cbSize)
            {
                uint64_t nNumColors = pbmInfo->bmiHeader.biClrUsed;
                if (nNumColors == 0 && pbmInfo->bmiHeader.biBitCount > 0 &&
                    pbmInfo->bmiHeader.biBitCount <= 8)
                {
                    nNumColors = 1ULL << pbmInfo->bmiHeader.biBitCount;
                }
                if (pbmInfo->bmiHeader.biCompression == BI_BITFIELDS &&
                    pbmInfo->bmiHeader.biSize == sizeof(BITMAPINFOHEADER))
                {
                    nNumColors = 3;
                }
                uint64_t bitsOffset = (uint64_t)pbmInfo->bmiHeader.biSize +
                                      nNumColors * sizeof(RGBQUAD);

                LONG biWidth = pbmInfo->bmiHeader.biWidth;
                LONG biHeight = pbmInfo->bmiHeader.biHeight;
                int64_t absHeight =
                    (biHeight < 0) ? -(int64_t)biHeight : (int64_t)biHeight;
                if (bitsOffset < cbSize && biWidth > 0 &&
                    biWidth <= (LONG)MAX_IMAGE_DIMENSION && absHeight > 0 &&
                    absHeight <= (int64_t)MAX_IMAGE_DIMENSION)
                {
                    bool bSizeOk = true;
                    if (pbmInfo->bmiHeader.biCompression == BI_RGB ||
                        pbmInfo->bmiHeader.biCompression == BI_BITFIELDS)
                    {
                        if (pbmInfo->bmiHeader.biBitCount == 0)
                        {
                            bSizeOk = false;
                        }
                        else
                        {
                            uint64_t stride =
                                (((uint64_t)biWidth *
                                      pbmInfo->bmiHeader.biBitCount +
                                  31) /
                                 32) *
                                4;
                            uint64_t requiredBytes =
                                stride * (uint64_t)absHeight;
                            bSizeOk = (requiredBytes <= cbSize - bitsOffset);
                        }
                    }
                    if (bSizeOk)
                    {
                        char* pDIBBits = (char*)pbmInfo + (size_t)bitsOffset;
                        Gdiplus::Bitmap* pBitmap =
                            new Gdiplus::Bitmap(pbmInfo, pDIBBits);
                        if (pBitmap->GetLastStatus() == Gdiplus::Ok)
                        {
                            Gdiplus::Rect bmRect(0, 0, pBitmap->GetWidth(),
                                                 pBitmap->GetHeight());
                            Gdiplus::BitmapData bmData;
                            if (pBitmap->LockBits(&bmRect,
                                                  Gdiplus::ImageLockModeRead,
                                                  PixelFormat32bppRGB,
                                                  &bmData) == Gdiplus::Ok)
                            {
                                assert(bmData.PixelFormat ==
                                       PixelFormat32bppRGB);
                                void* pDIB =
                                    CBasicProcessing::ConvertGdiplus32bppRGB(
                                        bmRect.Width, bmRect.Height,
                                        bmData.Stride, bmData.Scan0);
                                pImage = (pDIB == NULL)
                                             ? NULL
                                             : new CJPEGImage(bmRect.Width,
                                                              bmRect.Height,
                                                              pDIB, NULL, 4, 0,
                                                              IF_CLIPBOARD,
                                                              false, 0, 1, 0);
                                pBitmap->UnlockBits(&bmData);
                            }
                        }
                        delete pBitmap;
                    }
                }
            }

            ::GlobalUnlock(handle);
        }
    }

    ::CloseClipboard();

    return pImage;
}

void CClipboard::DoCopy(HWND hWnd,
                        int nWidth,
                        int nHeight,
                        const void* pSourceImageDIB32,
                        LPCWSTR fileName)
{
    if (nWidth <= 0 || nHeight <= 0 || pSourceImageDIB32 == NULL)
    {
        return;
    }

    // get needed size of memory block
    size_t nSizeLinePadded = (size_t)Helpers::DoPadding(nWidth * 3, 4);
    if ((uint64_t)nSizeLinePadded * (uint64_t)nHeight >
        (uint64_t)SIZE_MAX - sizeof(BITMAPINFO))
    {
        return;
    }
    size_t nSizeBytes = sizeof(BITMAPINFO) + nSizeLinePadded * (size_t)nHeight;

    if (!::OpenClipboard(hWnd))
    {
        return;
    }
    ::EmptyClipboard();

    // Allocate memory
    HGLOBAL hMem = ::GlobalAlloc(GMEM_MOVEABLE, nSizeBytes);
    if (hMem == NULL)
    {
        ::CloseClipboard();
        return;
    }
    void* pMemory = ::GlobalLock(hMem);
    if (pMemory == NULL)
    {
        ::GlobalFree(hMem);
        ::CloseClipboard();
        return;
    }

    BITMAPINFO* pBMInfo = (BITMAPINFO*)pMemory;
    memset(pBMInfo, 0, sizeof(BITMAPINFO));

    pBMInfo->bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    pBMInfo->bmiHeader.biWidth = nWidth;
    pBMInfo->bmiHeader.biHeight = nHeight;
    pBMInfo->bmiHeader.biPlanes = 1;
    pBMInfo->bmiHeader.biBitCount = 24;
    pBMInfo->bmiHeader.biCompression = BI_RGB;
    pBMInfo->bmiHeader.biXPelsPerMeter = 10000;
    pBMInfo->bmiHeader.biYPelsPerMeter = 10000;
    pBMInfo->bmiHeader.biClrUsed = 0;

    uint8* pDIBPixelsTarget =
        (uint8*)pMemory + sizeof(BITMAPINFO) - sizeof(RGBQUAD);
    CBasicProcessing::Convert32bppTo24bppDIB(nWidth, nHeight, pDIBPixelsTarget,
                                             pSourceImageDIB32, true);

    ::GlobalUnlock(hMem);
    if (::SetClipboardData(CF_DIB, hMem) == NULL)
    {
        ::GlobalFree(hMem);
    }

    if (fileName != NULL)
    {
        CopyOriginalFileNameToClipboard(fileName);
    }

    ::CloseClipboard();
}

void CClipboard::DoCopyFileNameText(HWND hWnd, LPCWSTR fileName)
{
    if (!::OpenClipboard(hWnd))
    {
        return;
    }
    ::EmptyClipboard();

    CopyFileNameTextToClipboard(fileName);

    ::CloseClipboard();
}