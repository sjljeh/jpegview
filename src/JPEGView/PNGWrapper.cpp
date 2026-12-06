#include "stdafx.h"

#include "PNGWrapper.h"

#include "png.h"
#include <zlib.h>
#include "MaxImageDef.h"
#include "ICCProfileTransform.h"
#include "SettingsProvider.h"
#include <stdexcept>
#include <mutex>

// Uncomment to build without APNG support
// #undef PNG_APNG_SUPPORTED

/*
 * Modified from "load4apng.c"
 * Original: https://sourceforge.net/projects/apng/files/libpng/examples/
 *
 * loads APNG from memory one frame at a time (32bpp), restarts when done
 * including frames composition.
 *
 * needs apng-patched libpng.
 *
 * Copyright (c) 2012-2014 Max Stepin
 * maxst at users.sourceforge.net
 *
 * zlib license
 * ------------
 *
 * This software is provided 'as-is', without any express or implied
 * warranty.  In no event will the authors be held liable for any damages
 * arising from the use of this software.
 *
 * Permission is granted to anyone to use this software for any purpose,
 * including commercial applications, and to alter it and redistribute it
 * freely, subject to the following restrictions:
 *
 * 1. The origin of this software must not be misrepresented; you must not
 *    claim that you wrote the original software. If you use this software
 *    in a product, an acknowledgment in the product documentation would be
 *    appreciated but is not required.
 * 2. Altered source versions must be plainly marked as such, and must not be
 *    misrepresented as being the original software.
 * 3. This notice may not be removed or altered from any source distribution.
 *
 */

struct PngBufferView
{
    void* buffer;
    size_t buffer_size;
    size_t buffer_offset;
};

static void PNGCBAPI PngReadDataCallback(png_structp png_ptr,
                                         png_bytep outbuffer,
                                         size_t sizebytes)
{
    PngBufferView* pBuf = (PngBufferView*)png_get_io_ptr(png_ptr);
    if (pBuf == NULL || pBuf->buffer == NULL)
    {
        png_error(png_ptr, "png_get_io_ptr returned NULL");
    }
    else if (sizebytes > pBuf->buffer_size ||
             pBuf->buffer_offset > pBuf->buffer_size - sizebytes)
    {
        png_error(png_ptr, "Attempted to read out of bounds");
    }
    else
    {
        memcpy(outbuffer, (char*)pBuf->buffer + pBuf->buffer_offset, sizebytes);
        pBuf->buffer_offset += sizebytes;
    }
}

struct PngReader::png_cache
{
    png_structp png_ptr;
    png_infop info_ptr;
    png_uint_32 w0;
    png_uint_32 h0;
    png_uint_32 x0;
    png_uint_32 y0;
    unsigned short delay_num;
    unsigned short delay_den;
    unsigned char dop;
    unsigned char bop;
    unsigned int first;
    png_bytepp rows_image;
    png_bytepp rows_frame;
    unsigned char* p_image;
    unsigned char* p_frame;
    unsigned char* p_temp;
    size_t size;
    unsigned int width;
    unsigned int height;
    unsigned int channels;
    unsigned int frame_index;
    png_uint_32 frame_count;
    bool need_restart;
    void* transform;
    PngBufferView buf;
};

static std::recursive_mutex s_pngMutex;
PngReader::png_cache PngReader::cache = {};

#ifdef PNG_APNG_SUPPORTED
void BlendOver(unsigned char** rows_dst,
               unsigned char** rows_src,
               unsigned int x,
               unsigned int y,
               unsigned int w,
               unsigned int h)
{
    unsigned int i, j;
    int u, v, al;

    for (j = 0; j < h; j++)
    {
        unsigned char* sp = rows_src[j];
        unsigned char* dp = rows_dst[j + y] + (size_t)x * 4;

        for (i = 0; i < w; i++, sp += 4, dp += 4)
        {
            if (sp[3] == 255)
            {
                memcpy(dp, sp, 4);
            }
            else if (sp[3] != 0)
            {
                if (dp[3] != 0)
                {
                    u = sp[3] * 255;
                    v = (255 - sp[3]) * dp[3];
                    al = u + v;
                    dp[0] = (unsigned char)((sp[0] * u + dp[0] * v) / al);
                    dp[1] = (unsigned char)((sp[1] * u + dp[1] * v) / al);
                    dp[2] = (unsigned char)((sp[2] * u + dp[2] * v) / al);
                    dp[3] = (unsigned char)(al / 255);
                }
                else
                {
                    memcpy(dp, sp, 4);
                }
            }
        }
    }
}
#endif

bool PngReader::ReadNextFrame(void** exif_chunk,
                              png_uint_32* exif_size,
                              unsigned char** out_pixels)
{
    // All locals in ReadNextFrame are POD types; no C++ object destructors
    // cross setjmp/longjmp.
#pragma warning(push)
#pragma warning(disable : 4611)
    if (setjmp(png_jmpbuf(cache.png_ptr)))
#pragma warning(pop)
    {
        PngReader::DeleteCache();
        throw std::runtime_error("Image contains errors.");
    }

    unsigned int j;
    if (exif_chunk != NULL && exif_size != NULL)
    {
        png_get_eXIf_1(cache.png_ptr, cache.info_ptr, exif_size,
                       (png_bytep*)exif_chunk);
    }
#ifdef PNG_APNG_SUPPORTED
    if (png_get_valid(cache.png_ptr, cache.info_ptr, PNG_INFO_acTL))
    {
        png_read_frame_head(cache.png_ptr, cache.info_ptr);
        png_get_next_frame_fcTL(cache.png_ptr, cache.info_ptr, &cache.w0,
                                &cache.h0, &cache.x0, &cache.y0,
                                &cache.delay_num, &cache.delay_den, &cache.dop,
                                &cache.bop);
    }
    if (cache.frame_index == cache.first)
    {
        cache.bop = PNG_BLEND_OP_SOURCE;
        if (cache.dop == PNG_DISPOSE_OP_PREVIOUS)
        {
            cache.dop = PNG_DISPOSE_OP_BACKGROUND;
        }
    }
#endif
    if (cache.x0 > cache.width || cache.w0 > cache.width - cache.x0 ||
        cache.y0 > cache.height || cache.h0 > cache.height - cache.y0)
    {
        PngReader::DeleteCache();
        throw std::runtime_error("Image contains errors.");
    }
    png_read_image(cache.png_ptr, cache.rows_frame);

    bool bCopyFrame = true;
#ifdef PNG_APNG_SUPPORTED
    if (cache.dop == PNG_DISPOSE_OP_PREVIOUS)
    {
        memcpy(cache.p_temp, cache.p_image, cache.size);
    }

    if (cache.bop == PNG_BLEND_OP_OVER)
    {
        BlendOver(cache.rows_image, cache.rows_frame, cache.x0, cache.y0,
                  cache.w0, cache.h0);
        bCopyFrame = false;
    }
#endif
    if (bCopyFrame)
    {
        for (j = 0; j < cache.h0; j++)
        {
            memcpy(cache.rows_image[j + cache.y0] + (size_t)cache.x0 * 4,
                   cache.rows_frame[j], (size_t)cache.w0 * 4);
        }
    }

    if (out_pixels != NULL)
    {
        unsigned char* pixels =
            new (std::nothrow) unsigned char[(size_t)cache.width *
                                             cache.height * cache.channels];
        if (pixels == NULL)
        {
            *out_pixels = NULL;
            return false;
        }
        for (j = 0; j < cache.height; j++)
        {
            memcpy(pixels + (size_t)j * cache.width * cache.channels,
                   cache.rows_image[j], (size_t)cache.width * cache.channels);
        }
        *out_pixels = pixels;
    }

#ifdef PNG_APNG_SUPPORTED
    if (cache.dop == PNG_DISPOSE_OP_PREVIOUS)
    {
        memcpy(cache.p_image, cache.p_temp, cache.size);
    }
    else if (cache.dop == PNG_DISPOSE_OP_BACKGROUND)
    {
        for (j = 0; j < cache.h0; j++)
        {
            memset(cache.rows_image[j + cache.y0] + (size_t)cache.x0 * 4, 0,
                   (size_t)cache.w0 * 4);
        }
    }
#endif
    cache.frame_index++;
    uint64_t total_frames = (uint64_t)cache.frame_count + (uint64_t)cache.first;
    if (total_frames > 0 && (uint64_t)cache.frame_index >= total_frames)
    {
        cache.frame_index = 0;
        cache.need_restart = true;
    }
    return true;
}

bool PngReader::BeginReading(void*, size_t, bool& outOfMemory)
{
    unsigned int width, height, channels, j;
    size_t rowbytes, size;
    png_bytepp rows_image;
    png_bytepp rows_frame;
    unsigned char* p_image;
    unsigned char* p_frame;
    unsigned char* p_temp;

    png_structp png_ptr =
        png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    png_infop info_ptr = png_create_info_struct(png_ptr);

    if (png_ptr && info_ptr)
    {
        // don't cache ptrs until image is valid or else causes a double-free
        // later when destroying object in DeleteCacheInternal()

        // All locals in BeginReading are POD types; no C++ object destructors
        // cross setjmp/longjmp.
#pragma warning(push)
#pragma warning(disable : 4611)
        if (setjmp(png_jmpbuf(png_ptr)))
#pragma warning(pop)
        {
            png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
            PngReader::DeleteCache();
            throw std::runtime_error("Image contains errors.");
        }
        // skip png signature since we already checked it
        png_set_sig_bytes(png_ptr, 8);
        // custom read function so we can read from memory
        png_set_read_fn(png_ptr, &cache.buf, PngReadDataCallback);
        png_read_info(png_ptr, info_ptr);
        png_set_expand(png_ptr);
        png_set_strip_16(png_ptr);
        png_set_gray_to_rgb(png_ptr);
        png_set_add_alpha(png_ptr, 0xff, PNG_FILLER_AFTER);
        png_set_bgr(png_ptr);
        (void)png_set_interlace_handling(png_ptr);
        png_read_update_info(png_ptr, info_ptr);
        width = png_get_image_width(png_ptr, info_ptr);
        height = png_get_image_height(png_ptr, info_ptr);
        if (width == 0 || height == 0 || width > MAX_IMAGE_DIMENSION ||
            height > MAX_IMAGE_DIMENSION)
        {
            png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
            return false;
        }
        if ((double)width * height > MAX_IMAGE_PIXELS)
        {
            png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
            outOfMemory = true;
            return false;
        }
        channels = png_get_channels(png_ptr, info_ptr);
        if (channels != 4)
        {
            png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
            return false;
        }
        rowbytes = png_get_rowbytes(png_ptr, info_ptr);
        if (rowbytes == 0 || (size_t)height > SIZE_MAX / rowbytes)
        {
            png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
            outOfMemory = true;
            return false;
        }
        size = (size_t)height * rowbytes;

        png_uint_32 frames = 1;
        png_uint_32 x0 = 0;
        png_uint_32 y0 = 0;
        png_uint_32 w0 = width;
        png_uint_32 h0 = height;
#ifdef PNG_APNG_SUPPORTED
        png_uint_32 plays = 0;
        unsigned short delay_num = 1;
        unsigned short delay_den = 10;
        unsigned char dop = 0;
        unsigned char bop = 0;
        unsigned int first =
            (png_get_first_frame_is_hidden(png_ptr, info_ptr) != 0) ? 1 : 0;
        if (png_get_valid(png_ptr, info_ptr, PNG_INFO_acTL))
        {
            png_get_acTL(png_ptr, info_ptr, &frames, &plays);
        }
#endif
        if (frames == 0)
        {
            png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
            return false;
        }

        // Perform heap allocations after all libpng calls that may longjmp
        p_image = (unsigned char*)malloc(size);
        p_frame = (unsigned char*)malloc(size);
        p_temp = (unsigned char*)malloc(size);
        rows_image = (png_bytepp)malloc((size_t)height * sizeof(png_bytep));
        rows_frame = (png_bytepp)malloc((size_t)height * sizeof(png_bytep));
        if (p_image && p_frame && p_temp && rows_image && rows_frame)
        {
            for (j = 0; j < height; j++)
            {
                rows_image[j] = p_image + (size_t)j * rowbytes;
            }

            for (j = 0; j < height; j++)
            {
                rows_frame[j] = p_frame + (size_t)j * rowbytes;
            }

#ifdef PNG_APNG_SUPPORTED
            cache.bop = bop;
            // cache.plays = plays
            cache.delay_den = delay_den;
            cache.delay_num = delay_num;
            cache.dop = dop;
            cache.first = first;
#endif
            cache.channels = channels;
            cache.h0 = h0;
            cache.height = height;
            // cache ptrs here, only if valid
            cache.info_ptr = info_ptr;
            cache.png_ptr = png_ptr;
            cache.p_image = p_image;
            cache.p_frame = p_frame;
            cache.p_temp = p_temp;
            cache.rows_frame = rows_frame;
            cache.rows_image = rows_image;
            cache.size = size;
            cache.w0 = w0;
            cache.width = width;
            cache.x0 = x0;
            cache.y0 = y0;
            cache.frame_count = frames;
            cache.transform = NULL;
            if (CSettingsProvider::This().UseEmbeddedColorProfiles())
            {
                png_charp icc_name = NULL;
                int icc_compression = 0;
                png_bytep icc_profile = NULL;
                png_uint_32 icc_proflen = 0;
                if (png_get_iCCP(png_ptr, info_ptr, &icc_name, &icc_compression,
                                 &icc_profile, &icc_proflen) == PNG_INFO_iCCP)
                {
                    if (icc_profile != NULL && icc_proflen > 0)
                    {
                        cache.transform = ICCProfileTransform::CreateTransform(
                            icc_profile, (unsigned int)icc_proflen,
                            ICCProfileTransform::FORMAT_BGRA);
                    }
                }
            }
            return true;
        }
        outOfMemory = true;
        free(p_image);
        free(rows_image);
        free(rows_frame);
        free(p_frame);
        free(p_temp);
    }
    png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
    return false;
}

void* PngReader::ReadImage(int& width,
                           int& height,
                           int& nchannels,
                           bool& has_animation,
                           int& frame_count,
                           int& frame_time,
                           void*& exif_chunk,
                           bool& outOfMemory,
                           void* buffer,
                           size_t sizebytes,
                           int frame_index)
{
    std::lock_guard<std::recursive_mutex> lock(s_pngMutex);
    exif_chunk = NULL;
    if (!cache.buf.buffer)
    {
        if (buffer == NULL || sizebytes <= 8)
        {
            return NULL;
        }
        cache.buf.buffer = malloc(sizebytes - 8);
        if (!cache.buf.buffer)
        {
            outOfMemory = true;
            return NULL;
        }
        // copy everything except the PNG signature (first 8 bytes)
        memcpy(cache.buf.buffer, (char*)buffer + 8, sizebytes - 8);
        cache.buf.buffer_size = sizebytes - 8;
        cache.buf.buffer_offset = 0;
    }
    buffer = cache.buf.buffer;
    sizebytes = cache.buf.buffer_size;

    bool bNeedBegin = (!cache.png_ptr || cache.need_restart);
    if (!bNeedBegin && cache.frame_count > 1)
    {
        unsigned int nMaxFrames = (cache.frame_count > (png_uint_32)INT_MAX)
                                      ? (unsigned int)INT_MAX
                                      : (unsigned int)cache.frame_count;
        int target_frame = max(0, min((int)(nMaxFrames - 1), frame_index));
        unsigned int target_raw = (unsigned int)target_frame + cache.first;
        if (cache.frame_index > target_raw)
        {
            bNeedBegin = true;
        }
    }
    if (bNeedBegin)
    {
        DeleteCacheInternal(false);
        if (!buffer || !BeginReading(buffer, sizebytes, outOfMemory))
        {
            return NULL;
        }
    }

    int target_frame = 0;
    if (cache.frame_count > 1)
    {
        unsigned int nMaxFrames = (cache.frame_count > (png_uint_32)INT_MAX)
                                      ? (unsigned int)INT_MAX
                                      : (unsigned int)cache.frame_count;
        target_frame = max(0, min((int)(nMaxFrames - 1), frame_index));
    }
    unsigned int target_raw = (unsigned int)target_frame + cache.first;

    void* exif = NULL;
    unsigned int exif_size = 0;
    while (cache.frame_index < target_raw)
    {
        if (!ReadNextFrame(&exif, &exif_size, NULL))
        {
            outOfMemory = true;
            return NULL;
        }
    }
    unsigned char* pixels = NULL;
    if (!ReadNextFrame(&exif, &exif_size, &pixels) || pixels == NULL)
    {
        outOfMemory = true;
        return NULL;
    }
    if (cache.transform != NULL)
    {
        ICCProfileTransform::DoTransform(cache.transform, pixels, pixels,
                                         cache.width, cache.height);
    }

    width = cache.width;
    height = cache.height;
    nchannels = cache.channels;
    has_animation = (cache.frame_count > 1);
    frame_count = cache.frame_count;

    // https://wiki.mozilla.org/APNG_Specification
    // "If the denominator is 0, it is to be treated as if it were 100"
    if (!cache.delay_den)
    {
        cache.delay_den = 100;
    }
    frame_time = (int)(1000.0 * cache.delay_num / cache.delay_den);

    if (exif_size > 8 && exif_size < 65528 && exif != NULL)
    {
        exif_chunk = malloc(exif_size + 10);
        if (exif_chunk != NULL)
        {
            memcpy(exif_chunk, "\xFF\xE1\0\0Exif\0\0", 10);
            *((unsigned short*)exif_chunk + 1) =
                _byteswap_ushort((unsigned short)(exif_size + 8));
            memcpy((uint8_t*)exif_chunk + 10, exif, exif_size);
        }
    }
    if (!has_animation)
    {
        DeleteCache();
    }
    return pixels;
}

void PngReader::DeleteCacheInternal(bool free_buffer)
{
    // png_read_end(cache.png_ptr, cache.info_ptr);
    free(cache.rows_frame);
    free(cache.rows_image);
    free(cache.p_temp);
    free(cache.p_frame);
    free(cache.p_image);
    png_destroy_read_struct(&cache.png_ptr, &cache.info_ptr, NULL);
    ICCProfileTransform::DeleteTransform(cache.transform);
    void* temp_buffer = cache.buf.buffer;
    size_t temp_buffer_size = cache.buf.buffer_size;
    cache = {};
    if (free_buffer)
    {
        free(temp_buffer);
    }
    else
    {
        cache.buf.buffer = temp_buffer;
        cache.buf.buffer_size = temp_buffer_size;
        cache.buf.buffer_offset = 0;
    }
}

void PngReader::DeleteCache()
{
    std::lock_guard<std::recursive_mutex> lock(s_pngMutex);
    DeleteCacheInternal(true);
}

static unsigned int ReadBEUInt32(const void* ptr)
{
    unsigned int val = 0;
    memcpy(&val, ptr, sizeof(val));
    return _byteswap_ulong(val);
}

bool PngReader::MustUseLibpng(const void* bufferIn, size_t sizebytes)
{
    const char* buffer = (const char*)bufferIn;

    // GDI+ fails if the uncompressed image size is over INT_MAX
    if (buffer == NULL || sizebytes < 24)
    {
        return false;
    }
    unsigned int width = ReadBEUInt32(buffer + 16);
    unsigned int height = ReadBEUInt32(buffer + 20);
    if (4.0 * width * height > INT_MAX)
    {
        return true;
    }

    // GDI+ does not support APNG
    // Valid APNGs must have an acTL chunk before the first IDAT chunk, this
    // lets us quickly determine if a PNG is animated
    size_t offset = 8;  // skip PNG signature
    while (sizebytes - offset >= 8)
    {
        if (memcmp(buffer + offset + 4, "acTL", 4) == 0)
        {
            return true;
        }
        if (memcmp(buffer + offset + 4, "IDAT", 4) == 0)
        {
            return false;
        }
        // PNG chunk sizes are big-endian and must be converted to little-endian
        unsigned int chunksize = ReadBEUInt32(buffer + offset);

        // Prevent infinite loop / wraparound
        if (chunksize > PNG_UINT_31_MAX ||
            (size_t)chunksize + 12 > sizebytes - offset)
        {
            return false;
        }

        // 12 comes from 4 bytes for chunk size, 4 for chunk name, and 4 for
        // CRC32
        offset += (size_t)chunksize + 12;
    }
    return false;
}

void* PngReader::GetEXIFBlock(void* buffer, size_t sizebytes)
{
    if (buffer == NULL || sizebytes < 20)
    {
        return NULL;
    }
    size_t offset = 8;  // skip PNG signature
    while (sizebytes - offset >= 8)
    {
        // PNG chunk sizes are big-endian and must be converted to little-endian
        unsigned int chunksize = ReadBEUInt32((const char*)buffer + offset);

        // Prevent infinite loop / wraparound
        if (chunksize > PNG_UINT_31_MAX)
        {
            return NULL;
        }

        if (memcmp((char*)buffer + offset + 4, "eXIf", 4) == 0 &&
            chunksize >= 8 && chunksize < 65528 &&
            (size_t)chunksize + 8 <= sizebytes - offset)
        {
            void* exif_chunk = malloc((size_t)chunksize + 10);
            if (exif_chunk != NULL)
            {
                memcpy(exif_chunk, "\xFF\xE1\0\0Exif\0\0", 10);
                *((unsigned short*)exif_chunk + 1) =
                    _byteswap_ushort((unsigned short)(chunksize + 8));
                memcpy((char*)exif_chunk + 10, (char*)buffer + offset + 8,
                       chunksize);
            }
            return exif_chunk;
        }

        // 12 comes from 4 bytes for chunk size, 4 for chunk name, and 4 for
        // CRC32
        if ((size_t)chunksize + 12 > sizebytes - offset)
        {
            return NULL;
        }
        offset += (size_t)chunksize + 12;
    }
    return NULL;
}

struct PngWriteState
{
    std::vector<uint8_t>* pOut;
    bool bOom;
};

static void PNGCBAPI PngWriteDataCallback(png_structp png_ptr,
                                          png_bytep data,
                                          size_t length)
{
    PngWriteState* pState = (PngWriteState*)png_get_io_ptr(png_ptr);
    if (pState == NULL || pState->pOut == NULL)
    {
        png_error(png_ptr, "NULL PNG write state");
        return;
    }
    try
    {
        size_t oldSize = pState->pOut->size();
        pState->pOut->resize(oldSize + length);
        if (length > 0)
        {
            memcpy(pState->pOut->data() + oldSize, data, length);
        }
    }
    catch (...)
    {
        pState->bOom = true;
        png_error(png_ptr, "Out of memory during PNG encode");
    }
}

static void PNGCBAPI PngFlushDataCallback(png_structp /*png_ptr*/)
{
}

static void PNGCBAPI PngEncodeWarningCallback(png_structp /*png_ptr*/,
                                              png_const_charp /*msg*/)
{
}

struct PngEncodeContext
{
    png_structp png_ptr;
    png_infop info_ptr;
    png_bytepp rows;
    PngWriteState writeState;
};

static bool RunLibpngEncode(PngEncodeContext* ctx,
                            const uint8_t* pPixels,
                            int width,
                            int height,
                            int nChannels,
                            size_t strideBytes,
                            const PngEncodeOptions& options)
{
    // All locals in RunLibpngEncode are POD types; no C++ object destructors
    // cross setjmp/longjmp.
#pragma warning(push)
#pragma warning(disable : 4611)
    if (setjmp(png_jmpbuf(ctx->png_ptr)))
#pragma warning(pop)
    {
        return false;
    }

    png_set_write_fn(ctx->png_ptr, &ctx->writeState, PngWriteDataCallback,
                     PngFlushDataCallback);

    int compLevel = options.compressionLevel;
    if (compLevel < 0)
    {
        compLevel = 0;
    }
    else if (compLevel > 9)
    {
        compLevel = 9;
    }
    png_set_compression_level(ctx->png_ptr, compLevel);

    int zStrategy = Z_DEFAULT_STRATEGY;
    switch (options.zlibStrategy)
    {
        case 1:
            zStrategy = Z_FILTERED;
            break;
        case 2:
            zStrategy = Z_HUFFMAN_ONLY;
            break;
        case 3:
            zStrategy = Z_RLE;
            break;
        case 4:
            zStrategy = Z_FIXED;
            break;
        default:
            zStrategy = Z_DEFAULT_STRATEGY;
            break;
    }
    png_set_compression_strategy(ctx->png_ptr, zStrategy);

    int filterMask =
        (options.filterMask < 0) ? PNG_ALL_FILTERS : options.filterMask;
    png_set_filter(ctx->png_ptr, PNG_FILTER_TYPE_BASE, filterMask);

    int colorType = (nChannels == 4) ? PNG_COLOR_TYPE_RGBA : PNG_COLOR_TYPE_RGB;
    int interlaceType =
        options.interlaced ? PNG_INTERLACE_ADAM7 : PNG_INTERLACE_NONE;

    png_set_IHDR(ctx->png_ptr, ctx->info_ptr, (png_uint_32)width,
                 (png_uint_32)height, 8, colorType, interlaceType,
                 PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);

#ifdef PNG_eXIf_SUPPORTED
    if (options.exifData != NULL && options.exifSize >= 8 &&
        options.exifSize <= PNG_UINT_31_MAX)
    {
        png_set_eXIf_1(ctx->png_ptr, ctx->info_ptr,
                       (png_uint_32)options.exifSize,
                       const_cast<png_bytep>(options.exifData));
    }
#endif

    png_write_info(ctx->png_ptr, ctx->info_ptr);
    png_set_bgr(ctx->png_ptr);

    for (int y = 0; y < height; ++y)
    {
        ctx->rows[y] = const_cast<png_bytep>(pPixels + (size_t)y * strideBytes);
    }

    png_write_image(ctx->png_ptr, ctx->rows);
    png_write_end(ctx->png_ptr, ctx->info_ptr);
    return true;
}

bool PngReader::EncodeImage(const void* pPixels,
                            int width,
                            int height,
                            int nChannels,
                            const PngEncodeOptions& options,
                            std::vector<uint8_t>& outEncoded)
{
    outEncoded.clear();
    if (pPixels == NULL || width <= 0 || height <= 0 ||
        (nChannels != 3 && nChannels != 4))
    {
        return false;
    }
    if ((unsigned int)width > MAX_IMAGE_DIMENSION ||
        (unsigned int)height > MAX_IMAGE_DIMENSION ||
        (double)width * (double)height > MAX_IMAGE_PIXELS)
    {
        return false;
    }

    size_t rowBytes = (size_t)width * (size_t)nChannels;
    size_t strideBytes = options.strideBytes;
    if (strideBytes == 0)
    {
        strideBytes =
            (nChannels == 3) ? ((rowBytes + 3u) & ~(size_t)3u) : rowBytes;
    }
    if (strideBytes < rowBytes)
    {
        return false;
    }

    PngEncodeContext ctx = {};
    ctx.writeState.pOut = &outEncoded;
    ctx.writeState.bOom = false;

    ctx.png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL,
                                          PngEncodeWarningCallback);
    if (ctx.png_ptr == NULL)
    {
        return false;
    }
    ctx.info_ptr = png_create_info_struct(ctx.png_ptr);
    if (ctx.info_ptr == NULL)
    {
        png_destroy_write_struct(&ctx.png_ptr, NULL);
        return false;
    }
    ctx.rows = new (std::nothrow) png_bytep[(size_t)height];
    if (ctx.rows == NULL)
    {
        png_destroy_write_struct(&ctx.png_ptr, &ctx.info_ptr);
        return false;
    }

    bool bOk = RunLibpngEncode(&ctx, (const uint8_t*)pPixels, width, height,
                               nChannels, strideBytes, options);

    delete[] ctx.rows;
    png_destroy_write_struct(&ctx.png_ptr, &ctx.info_ptr);

    if (!bOk || ctx.writeState.bOom || outEncoded.empty())
    {
        outEncoded.clear();
        return false;
    }
    return true;
}
