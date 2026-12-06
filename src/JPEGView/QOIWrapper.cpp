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

void* QoiReaderWriter::Compress(const void* source,
                                int width,
                                int height,
                                int& len)
{
    len = 0;
    if (source == NULL || width <= 0 || height <= 0 ||
        (unsigned int)width > MAX_IMAGE_DIMENSION ||
        (unsigned int)height > MAX_IMAGE_DIMENSION ||
        (size_t)width * (size_t)height >= QOI_PIXELS_MAX)
    {
        return NULL;
    }

    int nchannels = 3;
    void* pOutput = NULL;

    qoi_desc desc;
    desc.width = (unsigned int)width;
    desc.height = (unsigned int)height;
    desc.channels = (unsigned char)nchannels;
    desc.colorspace = QOI_SRGB;
    size_t input_stride = (size_t)width * (size_t)nchannels;
    size_t padded_stride = (size_t)Helpers::DoPadding(width * nchannels, 4);
    size_t size = input_stride * (size_t)height;
    unsigned char* pPixelData = new (std::nothrow) unsigned char[size];
    const unsigned char* pSourcePixels = (const unsigned char*)source;
    if (pPixelData != NULL)
    {
        // Copy from BGR to RGB
        for (size_t i = 0; i < size; i += (size_t)nchannels)
        {
            size_t j = (i / input_stride) * padded_stride + (i % input_stride);
            pPixelData[i] = pSourcePixels[j + 2];
            pPixelData[i + 1] = pSourcePixels[j + 1];
            pPixelData[i + 2] = pSourcePixels[j];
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
