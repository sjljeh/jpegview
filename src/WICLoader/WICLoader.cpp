// Exported methods of the WICLoader DLL

#include "stdafx.h"
#include "MaxImageDef.h"
#include <climits>
#include <cstdint>

#pragma comment(lib, "WindowsCodecs.lib")

#define IFS(fn)            \
    {                      \
        if (SUCCEEDED(hr)) \
        {                  \
            hr = (fn);     \
        }                  \
    }

#define RELEASE_INTERFACE(pi) \
    {                         \
        if (pi)               \
        {                     \
            pi->Release();    \
            pi = NULL;        \
        }                     \
    }

// forward declaration
static HRESULT CopyWICBitmapToBuffer(IWICBitmapSource* piBitmapSource,
                                     byte* pBuffer,
                                     UINT targetBufferSize);

typedef byte* Allocator(size_t sizeInBytes);
typedef void Deallocator(byte* buffer);

// Checks if WIC is installed by asking for the WIC imaging factory.
// WIC is integral part of Windows Vista and Windows 7 and can be installed for
// XP
__declspec(dllexport) bool __stdcall WICPresent(void)
{
    bool wicPresent = false;
    IWICImagingFactory* piImagingFactory = NULL;
    HRESULT hr =
        CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                         IID_IWICImagingFactory, (LPVOID*)&piImagingFactory);
    if (SUCCEEDED(hr))
    {
        wicPresent = true;
    }
    RELEASE_INTERFACE(piImagingFactory);

    return wicPresent;
}

// Loads the given image file with WIC. Returns NULL if loading fails. Memory is
// allocated and deallocated by the given function pointers be decouple from CRT
// version
__declspec(dllexport) byte* __stdcall LoadImageWithWIC(LPCWSTR fileName,
                                                       Allocator* allocator,
                                                       Deallocator* deallocator,
                                                       unsigned int* width,
                                                       unsigned int* height)
{
    if (fileName == NULL || allocator == NULL || deallocator == NULL ||
        width == NULL || height == NULL)
    {
        return NULL;
    }
    *width = 0;
    *height = 0;

    IWICImagingFactory* piImagingFactory = NULL;
    IWICBitmapDecoder* piDecoder = NULL;
    IWICBitmapFrameDecode* piBitmapFrame = NULL;
    UINT frameCount = 0;
    HRESULT hr = S_OK;

    IFS(CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                         IID_IWICImagingFactory, (LPVOID*)&piImagingFactory));
    IFS(piImagingFactory->CreateDecoderFromFilename(
        fileName, NULL, GENERIC_READ, WICDecodeMetadataCacheOnDemand,
        &piDecoder));
    IFS(piDecoder->GetFrameCount(&frameCount));

    byte* bitmapBuffer = NULL;

    if (SUCCEEDED(hr) && frameCount > 0)
    {
        IFS(piDecoder->GetFrame(0, &piBitmapFrame));
        if (SUCCEEDED(hr))
        {
            IFS(piBitmapFrame->GetSize(width, height));
            if (SUCCEEDED(hr) && *width > 0 && *height > 0 &&
                *width <= MAX_IMAGE_DIMENSION && *height <= MAX_IMAGE_DIMENSION)
            {
                uint64_t numPixels = (uint64_t)(*width) * (uint64_t)(*height);
                uint64_t bufferSize = numPixels * 4;
                if (numPixels <= (uint64_t)MAX_IMAGE_PIXELS &&
                    bufferSize <= (uint64_t)UINT_MAX)
                {
                    bitmapBuffer = allocator((size_t)bufferSize);
                    if (bitmapBuffer != NULL)
                    {
                        hr = CopyWICBitmapToBuffer(piBitmapFrame, bitmapBuffer,
                                                   (UINT)bufferSize);
                        if (!SUCCEEDED(hr))
                        {
                            deallocator(bitmapBuffer);
                            bitmapBuffer = NULL;
                        }
                    }
                }
            }
            piBitmapFrame->Release();
            piBitmapFrame = NULL;
        }
    }

    RELEASE_INTERFACE(piDecoder);
    RELEASE_INTERFACE(piImagingFactory);

    return bitmapBuffer;
}

static HRESULT CopyWICBitmapToBuffer(IWICBitmapSource* piBitmapSource,
                                     byte* targetBuffer,
                                     UINT targetBufferSize)
{
    HRESULT hr = S_OK;
    UINT width = 0;
    UINT height = 0;
    IWICImagingFactory* piImagingFactory = NULL;
    IWICFormatConverter* piFormatConverter = NULL;

    IFS(CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                         IID_IWICImagingFactory, (LPVOID*)&piImagingFactory));
    IFS(piImagingFactory->CreateFormatConverter(&piFormatConverter));
    IFS(piFormatConverter->Initialize(
        piBitmapSource, GUID_WICPixelFormat32bppBGR, WICBitmapDitherTypeNone,
        NULL, 0.0, WICBitmapPaletteTypeCustom));
    IFS(piFormatConverter->GetSize(&width, &height));

    if (SUCCEEDED(hr))
    {
        uint64_t stride64 = (uint64_t)width * 4;
        uint64_t totalSize64 = stride64 * (uint64_t)height;
        if (width == 0 || height == 0 || width > (UINT)INT_MAX ||
            height > (UINT)INT_MAX || stride64 > (uint64_t)UINT_MAX ||
            totalSize64 > (uint64_t)targetBufferSize)
        {
            hr = E_INVALIDARG;
        }
        else
        {
            UINT stride = (UINT)stride64;
            WICRect rc = {0, 0, (int)width, (int)height};
            IFS(piFormatConverter->CopyPixels(&rc, stride, (UINT)totalSize64,
                                              targetBuffer));
        }
    }

    RELEASE_INTERFACE(piFormatConverter);
    RELEASE_INTERFACE(piImagingFactory);

    return hr;
}
