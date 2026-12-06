#include "stdafx.h"

#include "ICCProfileTransform.h"
#include "SettingsProvider.h"

#include <mutex>

// This define is necessary for 32-bit builds to work, for some reason
#define CMS_DLL
#include "lcms2.h"
#define TYPE_LabA_8 \
    (COLORSPACE_SH(PT_Lab) | EXTRA_SH(1) | CHANNELS_SH(3) | BYTES_SH(1))

static std::mutex s_iccMutex;
void* ICCProfileTransform::sRGBProfile = NULL;

void* ICCProfileTransform::CreateTransform(const void* profile,
                                           unsigned int size,
                                           PixelFormat format)
{
    if (profile == NULL || size == 0)
    {
        return NULL;  // No ICC Profile
    }
    std::lock_guard<std::mutex> lock(s_iccMutex);
    if (sRGBProfile == NULL)
    {
        try
        {
            sRGBProfile = cmsCreate_sRGBProfile();
        }
        catch (...)
        {
        }
    }
    if (sRGBProfile == NULL)
    {
        return NULL;  // lcms2.dll not found or out of memory
    }
    cmsHPROFILE hInProfile = cmsOpenProfileFromMem(profile, size);
    if (hInProfile == NULL)
    {
        return NULL;  // Invalid profile
    }

    // Create transform from embedded profile to sRGB
    cmsUInt32Number flags =
        cmsFLAGS_BLACKPOINTCOMPENSATION | cmsFLAGS_COPY_ALPHA;
    cmsUInt32Number inFormat, outFormat;
    switch (format)
    {
        case FORMAT_BGRA:
            inFormat = TYPE_BGRA_8;
            outFormat = TYPE_BGRA_8;
            break;
        case FORMAT_RGBA:
            inFormat = TYPE_RGBA_8;
            outFormat = TYPE_BGRA_8;
            break;
        case FORMAT_BGR:
            inFormat = TYPE_BGR_8;
            outFormat = TYPE_BGR_8;
            break;
        case FORMAT_RGB:
            inFormat = TYPE_RGB_8;
            outFormat = TYPE_BGR_8;
            break;
        default:
            cmsCloseProfile(hInProfile);
            return NULL;
    }
    cmsHTRANSFORM transform =
        cmsCreateTransform(hInProfile, inFormat, sRGBProfile, outFormat,
                           INTENT_RELATIVE_COLORIMETRIC, flags);
    cmsCloseProfile(hInProfile);
    return transform;
}

bool ICCProfileTransform::DoTransform(void* transform,
                                      const void* inputBuffer,
                                      void* outputBuffer,
                                      unsigned int width,
                                      unsigned int height,
                                      unsigned int stride)
{
    if (transform == NULL || inputBuffer == NULL || outputBuffer == NULL ||
        width == 0 || height == 0 ||
        !CSettingsProvider::This().UseEmbeddedColorProfiles())
    {
        return false;
    }
    cmsUInt32Number inFormat = cmsGetTransformInputFormat(transform);
    unsigned int nchannels;
    switch (inFormat)
    {
        case TYPE_BGRA_8:
        case TYPE_RGBA_8:
        case TYPE_LabA_8:
            nchannels = 4;
            break;
        case TYPE_BGR_8:
        case TYPE_RGB_8:
        case TYPE_Lab_8:
            nchannels = 3;
            break;
        default:
            return false;
    }
    uint64_t rawRowBytes = (uint64_t)width * (uint64_t)nchannels;
    if (rawRowBytes > UINT32_MAX - 3)
    {
        return false;
    }
    uint64_t inStride64 = (stride == 0) ? rawRowBytes : (uint64_t)stride;
    uint64_t outStride64 = (rawRowBytes + 3) & ~3ULL;
    uint64_t inPlane64 = inStride64 * (uint64_t)height;
    uint64_t outPlane64 = outStride64 * (uint64_t)height;
    if (inPlane64 <= UINT32_MAX && outPlane64 <= UINT32_MAX)
    {
        cmsDoTransformLineStride(
            transform, inputBuffer, outputBuffer, width, height,
            (cmsUInt32Number)inStride64, (cmsUInt32Number)outStride64,
            (cmsUInt32Number)inPlane64, (cmsUInt32Number)outPlane64);
    }
    else
    {
        uint64_t maxStride =
            (inStride64 > outStride64) ? inStride64 : outStride64;
        unsigned int chunkRows = (unsigned int)(UINT32_MAX / maxStride);
        if (chunkRows == 0)
        {
            return false;
        }
        const unsigned char* pIn = (const unsigned char*)inputBuffer;
        unsigned char* pOut = (unsigned char*)outputBuffer;
        unsigned int y = 0;
        while (y < height)
        {
            unsigned int rows = height - y;
            if (rows > chunkRows)
            {
                rows = chunkRows;
            }
            cmsDoTransformLineStride(transform, pIn, pOut, width, rows,
                                     (cmsUInt32Number)inStride64,
                                     (cmsUInt32Number)outStride64,
                                     (cmsUInt32Number)(inStride64 * rows),
                                     (cmsUInt32Number)(outStride64 * rows));
            pIn += (size_t)(inStride64 * rows);
            pOut += (size_t)(outStride64 * rows);
            y += rows;
        }
    }
    return true;
}

void ICCProfileTransform::DeleteTransform(void* transform)
{
    if (transform != NULL)
    {
        cmsDeleteTransform(transform);
    }
}

void* ICCProfileTransform::CreateLabTransform(PixelFormat format)
{
    std::lock_guard<std::mutex> lock(s_iccMutex);
    cmsHTRANSFORM transform = NULL;
    cmsHPROFILE hLabProfile = NULL;
    try
    {
        hLabProfile = cmsCreateLab4Profile(cmsD50_xyY());
        if (sRGBProfile == NULL)
        {
            sRGBProfile = cmsCreate_sRGBProfile();
        }
    }
    catch (...)
    {
    }

    if (hLabProfile == NULL || sRGBProfile == NULL)
    {
        if (hLabProfile != NULL)
        {
            cmsCloseProfile(hLabProfile);
        }
        return NULL;  // Could not create profile
    }

    // Create transform from CIELAB D50 (Photoshop "Lab mode") to sRGB
    cmsUInt32Number flags =
        cmsFLAGS_BLACKPOINTCOMPENSATION | cmsFLAGS_COPY_ALPHA;
    cmsUInt32Number inFormat, outFormat;
    switch (format)
    {
        case FORMAT_Lab:
            inFormat = TYPE_Lab_8;
            outFormat = TYPE_BGR_8;
            break;
        case FORMAT_LabA:
            inFormat = TYPE_LabA_8;
            outFormat = TYPE_BGRA_8;
            break;
        default:
            cmsCloseProfile(hLabProfile);
            return NULL;
    }
    transform =
        cmsCreateTransform(hLabProfile, inFormat, sRGBProfile, outFormat,
                           INTENT_RELATIVE_COLORIMETRIC, flags);
    cmsCloseProfile(hLabProfile);
    return transform;
}
