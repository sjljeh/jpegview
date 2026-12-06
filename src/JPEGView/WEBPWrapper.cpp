#include "stdafx.h"

#include "WEBPWrapper.h"
#include "webp/decode.h"
#include "webp/encode.h"
#include "webp/demux.h"
#include "MaxImageDef.h"
#include "Helpers.h"
#include "ICCProfileTransform.h"
#include <mutex>

struct WebpReaderWriter::webp_cache
{
    WebPAnimDecoder* decoder;
    WebPData data;
    int prev_frame_timestamp;
    int next_frame_index;
    int frame_count;
    int width;
    int height;
    void* transform;
};

static std::recursive_mutex s_webpMutex;
WebpReaderWriter::webp_cache WebpReaderWriter::cache = {};

void* WebpReaderWriter::ReadImage(int& width,
                                  int& height,
                                  int& nchannels,
                                  bool& has_animation,
                                  int& frame_count,
                                  int& frame_time,
                                  void*& exif_chunk,
                                  bool& outOfMemory,
                                  const void* buffer,
                                  int sizebytes,
                                  int frame_index)
{
    std::lock_guard<std::recursive_mutex> lock(s_webpMutex);
    uint8* pPixelData = NULL;
    WebPBitstreamFeatures features;
    width = height = 0;
    nchannels = 4;
    outOfMemory = false;
    exif_chunk = NULL;

    if (!cache.decoder || !cache.data.bytes)
    {
        if (buffer == NULL || sizebytes <= 0)
        {
            return NULL;
        }
        if (!WebPGetInfo((const uint8_t*)buffer, (size_t)sizebytes, &width,
                         &height))
        {
            return NULL;
        }
        if (width <= 0 || height <= 0 ||
            (unsigned int)width > MAX_IMAGE_DIMENSION ||
            (unsigned int)height > MAX_IMAGE_DIMENSION)
        {
            return NULL;
        }
        if (WebPGetFeatures((const uint8_t*)buffer, (size_t)sizebytes,
                            &features) != VP8_STATUS_OK)
        {
            return NULL;
        }
        if ((double)width * height > MAX_IMAGE_PIXELS)
        {
            outOfMemory = true;
            return NULL;
        }

        // Check for ICCP chunk
        WebPData data;
        data.bytes = (const uint8_t*)buffer;
        data.size = (size_t)sizebytes;
        WebPDemuxer* demuxer = WebPDemux(&data);
        void* transform = NULL;
        if (demuxer != NULL)
        {
            WebPChunkIterator chunk_iter = {};
            if (WebPDemuxGetChunk(demuxer, "ICCP", 1, &chunk_iter))
            {
                transform = ICCProfileTransform::CreateTransform(
                    chunk_iter.chunk.bytes, (unsigned int)chunk_iter.chunk.size,
                    ICCProfileTransform::FORMAT_BGRA);
                WebPDemuxReleaseChunkIterator(&chunk_iter);
            }
            chunk_iter = {};
            if (WebPDemuxGetChunk(demuxer, "EXIF", 1, &chunk_iter))
            {
                WebPData exif = chunk_iter.chunk;
                if (exif.size >= 8 && exif.size < 65528 && exif.bytes != NULL)
                {
                    exif_chunk = malloc(exif.size + 10);
                    if (exif_chunk != NULL)
                    {
                        memcpy(exif_chunk, "\xFF\xE1\0\0Exif\0\0", 10);
                        *((unsigned short*)exif_chunk + 1) =
                            _byteswap_ushort((unsigned short)(exif.size + 8));
                        memcpy((uint8_t*)exif_chunk + 10, exif.bytes,
                               exif.size);
                    }
                }
                WebPDemuxReleaseChunkIterator(&chunk_iter);
            }
            WebPDemuxDelete(demuxer);
        }

        has_animation = features.has_animation;
        if (!has_animation)
        {
            int nStride = width * nchannels;
            size_t size = (size_t)height * (size_t)nStride;
            pPixelData = new (std::nothrow) unsigned char[size];
            if (pPixelData == NULL)
            {
                ICCProfileTransform::DeleteTransform(transform);
                free(exif_chunk);
                exif_chunk = NULL;
                outOfMemory = true;
                return NULL;
            }
            if (WebPDecodeBGRAInto((const uint8_t*)buffer, (size_t)sizebytes,
                                   pPixelData, size, nStride) == NULL)
            {
                delete[] pPixelData;
                ICCProfileTransform::DeleteTransform(transform);
                free(exif_chunk);
                exif_chunk = NULL;
                return NULL;
            }

            // ICCP transform in place
            ICCProfileTransform::DoTransform(transform, pPixelData, pPixelData,
                                             width, height);
            ICCProfileTransform::DeleteTransform(transform);

            return pPixelData;
        }

        // Cache WebP data and decoder to keep track of where we are in the file
        DeleteCache();
        WebPAnimDecoderOptions anim_config;
        WebPAnimDecoderOptionsInit(&anim_config);
        anim_config.color_mode = MODE_BGRA;
        uint8_t* cached_webp_bytes = (uint8_t*)WebPMalloc((size_t)sizebytes);
        if (cached_webp_bytes == NULL)
        {
            ICCProfileTransform::DeleteTransform(transform);
            free(exif_chunk);
            exif_chunk = NULL;
            outOfMemory = true;
            return NULL;
        }
        memcpy(cached_webp_bytes, buffer, (size_t)sizebytes);
        cache.data.bytes = cached_webp_bytes;
        cache.data.size = (size_t)sizebytes;
        cache.decoder = WebPAnimDecoderNew(&cache.data, &anim_config);
        cache.width = width;
        cache.height = height;
        cache.transform = transform;
        cache.prev_frame_timestamp = 0;
        cache.next_frame_index = 0;
        cache.frame_count = 1;
        if (cache.decoder != NULL)
        {
            WebPAnimInfo init_info = {};
            if (WebPAnimDecoderGetInfo(cache.decoder, &init_info))
            {
                uint32_t nFrames =
                    min(init_info.frame_count, (uint32_t)INT_MAX);
                cache.frame_count = max((int)nFrames, 1);
            }
        }
    }
    WebPAnimDecoder* decoder = cache.decoder;
    width = cache.width;
    height = cache.height;

    if (decoder == NULL)
    {
        DeleteCache();
        free(exif_chunk);
        exif_chunk = NULL;
        return NULL;
    }

    // Seek to requested frame index (resetting decoder if seeking backwards)
    frame_count = max(cache.frame_count, 1);
    int target_frame = max(0, min(frame_count - 1, frame_index));
    if (target_frame < cache.next_frame_index)
    {
        WebPAnimDecoderReset(decoder);
        cache.next_frame_index = 0;
        cache.prev_frame_timestamp = 0;
    }

    int timestamp = 0;
    uint8_t* buf = NULL;
    bool bResetOnce = false;
    while (cache.next_frame_index <= target_frame)
    {
        if (!WebPAnimDecoderHasMoreFrames(decoder))
        {
            if (bResetOnce)
            {
                break;
            }
            bResetOnce = true;
            WebPAnimDecoderReset(decoder);
            cache.next_frame_index = 0;
            cache.prev_frame_timestamp = 0;
        }
        if (!WebPAnimDecoderGetNext(decoder, &buf, &timestamp))
        {
            free(exif_chunk);
            exif_chunk = NULL;
            return NULL;
        }
        timestamp = max(timestamp, 0);
        if (timestamp < cache.prev_frame_timestamp)
        {
            cache.prev_frame_timestamp = 0;
        }
        frame_time = timestamp - cache.prev_frame_timestamp;
        cache.prev_frame_timestamp = timestamp;
        cache.next_frame_index++;
    }
    if (buf == NULL)
    {
        free(exif_chunk);
        exif_chunk = NULL;
        return NULL;
    }

    size_t frameSize = (size_t)width * (size_t)height * (size_t)nchannels;
    pPixelData = new (std::nothrow) unsigned char[frameSize];
    if (pPixelData == NULL)
    {
        free(exif_chunk);
        exif_chunk = NULL;
        outOfMemory = true;
        return NULL;
    }

    // Try copying with ICCP transform
    if (!ICCProfileTransform::DoTransform(cache.transform, buf, pPixelData,
                                          width, height))
    {
        // Copy frame to output buffer directly otherwise
        memcpy(pPixelData, buf, frameSize);
    }

    return pPixelData;
}

void WebpReaderWriter::DeleteCache()
{
    std::lock_guard<std::recursive_mutex> lock(s_webpMutex);
    WebPAnimDecoderDelete(cache.decoder);
    WebPDataClear(&cache.data);
    ICCProfileTransform::DeleteTransform(cache.transform);
    cache = {};
}

void* WebpReaderWriter::Compress(const void* source,
                                 int width,
                                 int height,
                                 size_t& len,
                                 int quality,
                                 bool lossless)
{
    uint8* pOutput = NULL;
    if (lossless)
    {
        len = WebPEncodeLosslessBGR((uint8*)source, width, height,
                                    Helpers::DoPadding(width * 3, 4), &pOutput);
    }
    else
    {
        len = WebPEncodeBGR((uint8*)source, width, height,
                            Helpers::DoPadding(width * 3, 4), (float)quality,
                            &pOutput);
    }
    return pOutput;
}

bool WebpReaderWriter::EncodeImage(const void* buffer,
                                   int width,
                                   int height,
                                   int nChannels,
                                   size_t strideBytes,
                                   const WebpEncodeOptions& options,
                                   std::vector<uint8_t>& outEncoded)
{
    outEncoded.clear();
    if (buffer == NULL || width <= 0 || height <= 0 ||
        (nChannels != 3 && nChannels != 4))
    {
        return false;
    }
    if (width > WEBP_MAX_DIMENSION || height > WEBP_MAX_DIMENSION)
    {
        return false;
    }
    size_t minStride = (size_t)width * (size_t)nChannels;
    if (strideBytes == 0)
    {
        strideBytes = (nChannels == 3)
                          ? (size_t)Helpers::DoPadding(width * 3, 4)
                          : minStride;
    }
    if (strideBytes < minStride)
    {
        return false;
    }

    WebPPreset preset = WEBP_PRESET_DEFAULT;
    switch (options.preset)
    {
        case 1:
            preset = WEBP_PRESET_PICTURE;
            break;
        case 2:
            preset = WEBP_PRESET_PHOTO;
            break;
        case 3:
            preset = WEBP_PRESET_DRAWING;
            break;
        case 4:
            preset = WEBP_PRESET_ICON;
            break;
        case 5:
            preset = WEBP_PRESET_TEXT;
            break;
        default:
            preset = WEBP_PRESET_DEFAULT;
            break;
    }

    int quality = max(0, min(100, options.quality));
    int method = max(0, min(6, options.method));

    WebPConfig config;
    if (!WebPConfigPreset(&config, preset, (float)quality))
    {
        return false;
    }

    if (options.mode == 1)
    {
        // Lossless
        config.lossless = 1;
        config.quality = (float)quality;
        config.method = method;
        config.near_lossless = 100;
        config.exact = options.exact ? 1 : 0;
    }
    else if (options.mode == 2)
    {
        // Near-lossless
        config.lossless = 1;
        config.quality = (float)quality;
        config.method = method;
        config.near_lossless = max(0, min(100, options.nearLossless));
        config.exact = options.exact ? 1 : 0;
    }
    else
    {
        // Lossy
        config.lossless = 0;
        config.quality = (float)quality;
        config.method = method;
        config.alpha_quality = max(0, min(100, options.alphaQuality));
        config.sns_strength = max(0, min(100, options.snsStrength));
        config.filter_strength = max(0, min(100, options.filterStrength));
        config.autofilter = options.autofilter ? 1 : 0;
        config.pass = max(1, min(10, options.passes));
        config.use_sharp_yuv = options.sharpYUV ? 1 : 0;
        config.exact = options.exact ? 1 : 0;
    }
    config.thread_level = 1;

    if (!WebPValidateConfig(&config))
    {
        return false;
    }

    WebPPicture pic;
    if (!WebPPictureInit(&pic))
    {
        return false;
    }
    pic.width = width;
    pic.height = height;
    pic.use_argb = (config.lossless != 0 || nChannels == 4) ? 1 : 0;

    int imported = 0;
    if (nChannels == 4)
    {
        imported = WebPPictureImportBGRA(&pic, (const uint8_t*)buffer,
                                         (int)strideBytes);
    }
    else
    {
        imported = WebPPictureImportBGR(&pic, (const uint8_t*)buffer,
                                        (int)strideBytes);
    }
    if (!imported)
    {
        WebPPictureFree(&pic);
        return false;
    }

    WebPMemoryWriter writer;
    WebPMemoryWriterInit(&writer);
    pic.writer = WebPMemoryWrite;
    pic.custom_ptr = &writer;

    int ok = WebPEncode(&config, &pic);
    WebPPictureFree(&pic);

    bool bSuccess = false;
    if (ok && writer.mem != NULL && writer.size > 0)
    {
        try
        {
            outEncoded.assign(writer.mem, writer.mem + writer.size);
            bSuccess = true;
        }
        catch (...)
        {
            outEncoded.clear();
            bSuccess = false;
        }
    }
    WebPMemoryWriterClear(&writer);
    return bSuccess;
}

void WebpReaderWriter::FreeMemory(void* pointer)
{
    WebPFree(pointer);
}
