#include "stdafx.h"

#include "QOIWrapper.h"
#define QOI_IMPLEMENTATION
#define QOI_NO_STDIO
#pragma warning(push, 0)
#include <qoi.h>
#pragma warning(pop)
#include "MaxImageDef.h"
#include "Helpers.h"

#define LINEAR_TO_SRGB(rgb)                                                 \
    ((rgb) > 0                                                              \
         ? ((rgb) < 255                                                     \
                ? (255.0 * (1.055 * pow((rgb) / 255.0, 1.0 / 2.4) - 0.055)) \
                : 255)                                                      \
         : 0)

void* QoiReaderWriter::ReadImage(int& width,
                                 int& height,
                                 int& nchannels,
                                 bool& outOfMemory,
                                 const void* buffer,
                                 int sizebytes)
{
    outOfMemory = false;
    width = height = 0;
    nchannels = 0;
    if (buffer == NULL || sizebytes <= 0)
    {
        return NULL;
    }

    qoi_desc desc = {};
    unsigned char* pDecodedPixels =
        (unsigned char*)qoi_decode(buffer, sizebytes, &desc, 0);
    if (pDecodedPixels == NULL)
    {
        return NULL;
    }
    width = (int)desc.width;
    height = (int)desc.height;
    nchannels = desc.channels;
    if ((double)desc.width * desc.height > MAX_IMAGE_PIXELS)
    {
        outOfMemory = true;
    }
    if (outOfMemory || desc.width == 0 || desc.height == 0 ||
        desc.width > MAX_IMAGE_DIMENSION || desc.height > MAX_IMAGE_DIMENSION ||
        (nchannels != 3 && nchannels != 4))
    {
        QOI_FREE(pDecodedPixels);
        return NULL;
    }
    size_t decoded_stride = (size_t)width * (size_t)nchannels;
    size_t padded_stride = (size_t)Helpers::DoPadding(width * nchannels, 4);
    size_t size = decoded_stride * (size_t)height;
    unsigned char* pPixelData =
        new (std::nothrow) unsigned char[padded_stride * (size_t)height];
    if (pPixelData != NULL)
    {
        // Copy from RGB(A) to BGR(A)
        for (size_t i = 0; i < size; i += (size_t)nchannels)
        {
            size_t j =
                (i / decoded_stride) * padded_stride + (i % decoded_stride);
            if (desc.colorspace == QOI_LINEAR)
            {
                pPixelData[j] =
                    (unsigned char)LINEAR_TO_SRGB(pDecodedPixels[i + 2]);
                pPixelData[j + 1] =
                    (unsigned char)LINEAR_TO_SRGB(pDecodedPixels[i + 1]);
                pPixelData[j + 2] =
                    (unsigned char)LINEAR_TO_SRGB(pDecodedPixels[i]);
            }
            else
            {
                pPixelData[j] = pDecodedPixels[i + 2];
                pPixelData[j + 1] = pDecodedPixels[i + 1];
                pPixelData[j + 2] = pDecodedPixels[i];
            }
            if (nchannels == 4)
            {
                pPixelData[j + 3] = pDecodedPixels[i + 3];
            }
        }
    }
    else
    {
        outOfMemory = true;
    }
    QOI_FREE(pDecodedPixels);
    return (void*)pPixelData;
}

static unsigned char SrgbByteToLinear(unsigned char v)
{
    double s = (double)v / 255.0;
    double lin = (s <= 0.04045) ? (s / 12.92) : pow((s + 0.055) / 1.055, 2.4);
    int out = (int)(lin * 255.0 + 0.5);
    if (out < 0)
    {
        out = 0;
    }
    else if (out > 255)
    {
        out = 255;
    }
    return (unsigned char)out;
}

void* QoiReaderWriter::Compress(const void* source,
                                int width,
                                int height,
                                int& len)
{
    return Compress(source, width, height, 3, 0, false, len);
}

void* QoiReaderWriter::Compress(const void* source,
                                int width,
                                int height,
                                int nChannels,
                                size_t strideBytes,
                                bool linearColorspace,
                                int& len)
{
    len = 0;
    if (source == NULL || width <= 0 || height <= 0 ||
        (nChannels != 3 && nChannels != 4) ||
        (unsigned int)width > MAX_IMAGE_DIMENSION ||
        (unsigned int)height > MAX_IMAGE_DIMENSION ||
        (size_t)width * (size_t)height >= QOI_PIXELS_MAX)
    {
        return NULL;
    }

    void* pOutput = NULL;

    qoi_desc desc;
    desc.width = (unsigned int)width;
    desc.height = (unsigned int)height;
    desc.channels = (unsigned char)nChannels;
    desc.colorspace = linearColorspace ? QOI_LINEAR : QOI_SRGB;

    size_t rowBytes = (size_t)width * (size_t)nChannels;
    size_t srcStride = strideBytes;
    if (srcStride == 0)
    {
        srcStride = (nChannels == 3)
                        ? (size_t)Helpers::DoPadding(width * nChannels, 4)
                        : rowBytes;
    }
    if (srcStride < rowBytes)
    {
        return NULL;
    }

    size_t size = rowBytes * (size_t)height;
    unsigned char* pPixelData = new (std::nothrow) unsigned char[size];
    const unsigned char* pSourcePixels = (const unsigned char*)source;
    if (pPixelData != NULL)
    {
        // Copy from BGR(A) to RGB(A)
        for (int y = 0; y < height; ++y)
        {
            const unsigned char* pSrcRow =
                pSourcePixels + (size_t)y * srcStride;
            unsigned char* pDstRow = pPixelData + (size_t)y * rowBytes;
            for (int x = 0; x < width; ++x)
            {
                size_t off = (size_t)x * (size_t)nChannels;
                unsigned char r = pSrcRow[off + 2];
                unsigned char g = pSrcRow[off + 1];
                unsigned char b = pSrcRow[off];
                if (linearColorspace)
                {
                    r = SrgbByteToLinear(r);
                    g = SrgbByteToLinear(g);
                    b = SrgbByteToLinear(b);
                }
                pDstRow[off] = r;
                pDstRow[off + 1] = g;
                pDstRow[off + 2] = b;
                if (nChannels == 4)
                {
                    pDstRow[off + 3] = pSrcRow[off + 3];
                }
            }
        }
        pOutput = qoi_encode(pPixelData, &desc, &len);
        delete[] pPixelData;
    }
    return pOutput;
}

void QoiReaderWriter::FreeMemory(void* pointer)
{
    QOI_FREE(pointer);
}
