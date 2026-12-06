
#include "stdafx.h"
#include "TJPEGWrapper.h"
#include "libjpeg-turbo\include\turbojpeg.h"
#include "MaxImageDef.h"

void* TurboJpeg::ReadImage(int& width,
                           int& height,
                           int& nchannels,
                           TJSAMP& chromoSubsampling,
                           bool& outOfMemory,
                           const void* buffer,
                           int sizebytes,
                           int* pDensityUnits,
                           int* pXDensity,
                           int* pYDensity)
{
    outOfMemory = false;
    width = height = 0;
    nchannels = 3;
    chromoSubsampling = TJSAMP_420;
    if (pDensityUnits != NULL)
    {
        *pDensityUnits = 0;
    }
    if (pXDensity != NULL)
    {
        *pXDensity = 1;
    }
    if (pYDensity != NULL)
    {
        *pYDensity = 1;
    }

    if (buffer == NULL || sizebytes <= 0)
    {
        return NULL;
    }

    tjhandle hDecoder = tj3Init(TJINIT_DECOMPRESS);
    if (hDecoder == NULL)
    {
        return NULL;
    }

    unsigned char* pPixelData = NULL;
    int nResult = tj3DecompressHeader(hDecoder, (const unsigned char*)buffer,
                                      (size_t)sizebytes);
    if (nResult == 0)
    {
        width = tj3Get(hDecoder, TJPARAM_JPEGWIDTH);
        height = tj3Get(hDecoder, TJPARAM_JPEGHEIGHT);
        chromoSubsampling = (TJSAMP)tj3Get(hDecoder, TJPARAM_SUBSAMP);
        if (pDensityUnits != NULL)
        {
            int units = tj3Get(hDecoder, TJPARAM_DENSITYUNITS);
            *pDensityUnits = (units >= 0 && units <= 2) ? units : 0;
        }
        if (pXDensity != NULL)
        {
            int xDens = tj3Get(hDecoder, TJPARAM_XDENSITY);
            *pXDensity = (xDens >= 1 && xDens <= 65535) ? xDens : 1;
        }
        if (pYDensity != NULL)
        {
            int yDens = tj3Get(hDecoder, TJPARAM_YDENSITY);
            *pYDensity = (yDens >= 1 && yDens <= 65535) ? yDens : 1;
        }
        if (abs((double)width * height) > MAX_IMAGE_PIXELS)
        {
            outOfMemory = true;
        }
        else if (width > 0 && height > 0 &&
                 (unsigned int)width <= MAX_IMAGE_DIMENSION &&
                 (unsigned int)height <= MAX_IMAGE_DIMENSION &&
                 chromoSubsampling != TJSAMP_UNKNOWN)
        {
            pPixelData =
                new (std::nothrow) unsigned char[(size_t)TJPAD(width * 3) *
                                                 (size_t)height];
            if (pPixelData != NULL)
            {
                nResult = tj3Decompress8(hDecoder, (const unsigned char*)buffer,
                                         (size_t)sizebytes, pPixelData,
                                         TJPAD(width * 3), TJPF_BGR);
                if (nResult != 0)
                {
                    delete[] pPixelData;
                    pPixelData = NULL;
                }
            }
            else
            {
                outOfMemory = true;
            }
        }
    }

    tj3Destroy(hDecoder);

    return pPixelData;
}

void* TurboJpeg::Compress(const void* source,
                          int width,
                          int height,
                          int& len,
                          bool& outOfMemory,
                          int quality,
                          int densityUnits,
                          int xDensity,
                          int yDensity)
{
    outOfMemory = false;
    len = 0;
    if (source == NULL || width <= 0 || height <= 0)
    {
        return NULL;
    }
    tjhandle hEncoder = tj3Init(TJINIT_COMPRESS);
    if (hEncoder == NULL)
    {
        return NULL;
    }

    unsigned char* pJPEGCompressed = NULL;
    size_t nCompressedLen = 0;
    tj3Set(hEncoder, TJPARAM_SUBSAMP, TJSAMP_420);
    tj3Set(hEncoder, TJPARAM_QUALITY, quality);
    if (densityUnits >= 0 && densityUnits <= 2)
    {
        tj3Set(hEncoder, TJPARAM_DENSITYUNITS, densityUnits);
    }
    if (xDensity >= 1 && xDensity <= 65535)
    {
        tj3Set(hEncoder, TJPARAM_XDENSITY, xDensity);
    }
    if (yDensity >= 1 && yDensity <= 65535)
    {
        tj3Set(hEncoder, TJPARAM_YDENSITY, yDensity);
    }
    int nResult =
        tj3Compress8(hEncoder, (unsigned char*)source, width, TJPAD(width * 3),
                     height, TJPF_BGR, &pJPEGCompressed, &nCompressedLen);
    if (nResult != 0 || nCompressedLen > INT_MAX)
    {
        if (pJPEGCompressed == NULL)
        {
            outOfMemory = true;
        }
        Free(pJPEGCompressed);
        pJPEGCompressed = NULL;
    }
    else
    {
        len = (int)nCompressedLen;
    }

    tj3Destroy(hEncoder);

    return pJPEGCompressed;
}

void TurboJpeg::Free(void* buffer)
{
    tj3Free(buffer);
}
