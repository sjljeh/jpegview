#include "stdafx.h"

#include "JXLWrapper.h"
#include "jxl/decode.h"
#include "jxl/decode_cxx.h"
#include "jxl/resizable_parallel_runner.h"
#include "jxl/resizable_parallel_runner_cxx.h"
#include "MaxImageDef.h"
#include "ICCProfileTransform.h"
#include "SettingsProvider.h"
#include <mutex>

struct JxlReader::jxl_cache
{
    JxlDecoderPtr decoder;
    JxlResizableParallelRunnerPtr runner;
    JxlBasicInfo info;
    uint8_t* data;
    size_t data_size;
    int prev_frame_timestamp;
    int width;
    int height;
    void* transform;
    std::vector<uint8_t> exif;
};

static std::recursive_mutex s_jxlMutex;
JxlReader::jxl_cache JxlReader::cache = {};

static const size_t kJxlExifChunkSize = 65536;
static const size_t kJxlMaxExifBuffer = 65536 * 2;

bool JxlReader::InitDecoder(const uint8_t* jxl, size_t size, bool& outOfMemory)
{
    if (jxl == NULL || size == 0)
    {
        return false;
    }
    cache.runner = JxlResizableParallelRunnerMake(nullptr);
    cache.decoder = JxlDecoderMake(nullptr);
    if (cache.runner.get() == NULL || cache.decoder.get() == NULL)
    {
        outOfMemory = true;
        DeleteCache();
        return false;
    }
    if (JXL_DEC_SUCCESS !=
        JxlDecoderSubscribeEvents(cache.decoder.get(),
                                  JXL_DEC_BASIC_INFO | JXL_DEC_COLOR_ENCODING |
                                      JXL_DEC_BOX | JXL_DEC_FRAME |
                                      JXL_DEC_FULL_IMAGE))
    {
        DeleteCache();
        return false;
    }
    if (JXL_DEC_SUCCESS !=
        JxlDecoderSetDecompressBoxes(cache.decoder.get(), JXL_TRUE))
    {
        DeleteCache();
        return false;
    }
    if (JXL_DEC_SUCCESS != JxlDecoderSetParallelRunner(
                               cache.decoder.get(), JxlResizableParallelRunner,
                               cache.runner.get()))
    {
        DeleteCache();
        return false;
    }

    cache.data = new (std::nothrow) uint8_t[size];
    if (cache.data == NULL)
    {
        outOfMemory = true;
        DeleteCache();
        return false;
    }
    memcpy(cache.data, jxl, size);
    cache.data_size = size;
    JxlDecoderSetInput(cache.decoder.get(), cache.data, cache.data_size);
    JxlDecoderCloseInput(cache.decoder.get());
    return true;
}

bool JxlReader::HandleBasicInfo(bool& outOfMemory)
{
    JxlBasicInfo info = {};
    if (JXL_DEC_SUCCESS != JxlDecoderGetBasicInfo(cache.decoder.get(), &info))
    {
        return false;
    }
    cache.info = info;
    if (cache.info.xsize == 0 || cache.info.ysize == 0 ||
        cache.info.xsize > MAX_IMAGE_DIMENSION ||
        cache.info.ysize > MAX_IMAGE_DIMENSION)
    {
        return false;
    }
    if ((double)cache.info.xsize * cache.info.ysize > MAX_IMAGE_PIXELS)
    {
        outOfMemory = true;
        return false;
    }
    JxlResizableParallelRunnerSetThreads(
        cache.runner.get(),
        JxlResizableParallelRunnerSuggestThreads(info.xsize, info.ysize));
    return true;
}

void JxlReader::HandleColorEncoding(std::vector<uint8_t>* icc_profile)
{
    if (CSettingsProvider::This().UseEmbeddedColorProfiles() &&
        !cache.info.uses_original_profile)
    {
        JxlColorEncoding srgb{};
        srgb.color_space = (cache.info.num_color_channels == 1)
                               ? JXL_COLOR_SPACE_GRAY
                               : JXL_COLOR_SPACE_RGB;
        srgb.white_point = JXL_WHITE_POINT_D65;
        srgb.primaries = JXL_PRIMARIES_SRGB;
        srgb.transfer_function = JXL_TRANSFER_FUNCTION_SRGB;
        srgb.rendering_intent = JXL_RENDERING_INTENT_RELATIVE;
        JxlDecoderSetPreferredColorProfile(cache.decoder.get(), &srgb);
    }
    // Get the ICC color profile of the pixel data (non-fatal if unavailable)
    size_t icc_size = 0;
    if (JXL_DEC_SUCCESS == JxlDecoderGetICCProfileSize(
                               cache.decoder.get(),
                               JXL_COLOR_PROFILE_TARGET_DATA, &icc_size) &&
        icc_size > 0)
    {
        icc_profile->resize(icc_size);
        if (JXL_DEC_SUCCESS != JxlDecoderGetColorAsICCProfile(
                                   cache.decoder.get(),
                                   JXL_COLOR_PROFILE_TARGET_DATA,
                                   icc_profile->data(), icc_profile->size()))
        {
            icc_profile->clear();
        }
    }
    else
    {
        icc_profile->clear();
    }
}

void JxlReader::HandleFrameHeader(int& frame_time)
{
    JxlFrameHeader header = {};
    JxlDecoderGetFrameHeader(cache.decoder.get(), &header);
    JxlAnimationHeader animation = cache.info.animation;
    if (animation.tps_numerator)
    {
        frame_time = (int)(1000.0 * header.duration *
                           animation.tps_denominator / animation.tps_numerator);
    }
    else
    {
        frame_time = 0;
    }
}

bool JxlReader::HandleNeedImageOutBuffer(std::vector<uint8_t>* pixels)
{
    JxlPixelFormat format = {4, JXL_TYPE_UINT8, JXL_NATIVE_ENDIAN, 0};
    size_t buffer_size = 0;
    if (JXL_DEC_SUCCESS != JxlDecoderImageOutBufferSize(cache.decoder.get(),
                                                        &format, &buffer_size))
    {
        return false;
    }
    size_t expected_size =
        (size_t)cache.info.xsize * (size_t)cache.info.ysize * 4;
    if (buffer_size != expected_size)
    {
        return false;
    }
    pixels->resize(expected_size);
    return JXL_DEC_SUCCESS == JxlDecoderSetImageOutBuffer(
                                  cache.decoder.get(), &format, pixels->data(),
                                  pixels->size() * sizeof(uint8_t));
}

void JxlReader::FinishExifBox(bool& reading_exif)
{
    if (!reading_exif)
    {
        return;
    }
    size_t remaining = JxlDecoderReleaseBoxBuffer(cache.decoder.get());
    if (remaining <= cache.exif.size())
    {
        cache.exif.resize(cache.exif.size() - remaining);
    }
    else
    {
        cache.exif.clear();
    }
    reading_exif = false;
}

bool JxlReader::HandleBoxStart(bool& reading_exif, bool& exif_too_large)
{
    FinishExifBox(reading_exif);
    if (!cache.exif.empty() || exif_too_large)
    {
        return true;
    }
    JxlBoxType type = {};
    if (JXL_DEC_SUCCESS !=
        JxlDecoderGetBoxType(cache.decoder.get(), type, JXL_TRUE))
    {
        return false;
    }
    if (memcmp(type, "Exif", 4) == 0)
    {
        cache.exif.resize(kJxlExifChunkSize);
        JxlDecoderSetBoxBuffer(cache.decoder.get(), cache.exif.data(),
                               cache.exif.size());
        reading_exif = true;
    }
    return true;
}

bool JxlReader::HandleBoxNeedMoreOutput(bool& reading_exif,
                                        bool& exif_too_large)
{
    if (!reading_exif)
    {
        return false;
    }
    size_t remaining = JxlDecoderReleaseBoxBuffer(cache.decoder.get());
    size_t output_pos = (remaining <= cache.exif.size())
                            ? (cache.exif.size() - remaining)
                            : cache.exif.size();
    if (output_pos >= 65532 || cache.exif.size() >= kJxlMaxExifBuffer)
    {
        // Exif box exceeds the 16-bit APP1 limit; stop buffering to prevent
        // brotli decompression bombs
        cache.exif.clear();
        reading_exif = false;
        exif_too_large = true;
    }
    else
    {
        cache.exif.resize(cache.exif.size() + kJxlExifChunkSize);
        JxlDecoderSetBoxBuffer(cache.decoder.get(),
                               cache.exif.data() + output_pos,
                               cache.exif.size() - output_pos);
    }
    return true;
}

void JxlReader::HandleFullImage(bool& reading_exif,
                                int& xsize,
                                int& ysize,
                                bool& have_animation,
                                int& frame_count)
{
    FinishExifBox(reading_exif);
    xsize = (int)cache.info.xsize;
    ysize = (int)cache.info.ysize;
    have_animation = (cache.info.have_animation != JXL_FALSE);
    // TODO: Find a better way to indicate unknown frame count. JPEG XL images
    // do not store number of frames.
    frame_count = have_animation ? 2 : 1;
}

bool JxlReader::HandleDecodeSuccess(bool& reading_exif, bool& loop_check)
{
    FinishExifBox(reading_exif);
    if (loop_check)
    {
        return false;  // escape infinite loop
    }
    loop_check = true;
    JxlDecoderRewind(cache.decoder.get());
    JxlDecoderSubscribeEvents(cache.decoder.get(),
                              JXL_DEC_FRAME | JXL_DEC_FULL_IMAGE);
    JxlDecoderSetInput(cache.decoder.get(), cache.data, cache.data_size);
    JxlDecoderCloseInput(cache.decoder.get());
    return true;
}

// based on
// https://github.com/libjxl/libjxl/blob/main/examples/decode_oneshot.cc and
// https://github.com/libjxl/libjxl/blob/main/examples/decode_exif_metadata.cc
bool JxlReader::DecodeJpegXlOneShot(const uint8_t* jxl,
                                    size_t size,
                                    std::vector<uint8_t>* pixels,
                                    int& xsize,
                                    int& ysize,
                                    bool& have_animation,
                                    int& frame_count,
                                    int& frame_time,
                                    std::vector<uint8_t>* icc_profile,
                                    bool& outOfMemory)
{
    if (cache.decoder.get() == NULL && !InitDecoder(jxl, size, outOfMemory))
    {
        return false;
    }

    bool reading_exif = false;
    bool exif_too_large = false;
    bool loop_check = false;

    for (;;)
    {
        JxlDecoderStatus status = JxlDecoderProcessInput(cache.decoder.get());
        switch (status)
        {
            case JXL_DEC_BASIC_INFO:
                if (!HandleBasicInfo(outOfMemory))
                {
                    return false;
                }
                break;
            case JXL_DEC_COLOR_ENCODING:
                HandleColorEncoding(icc_profile);
                break;
            case JXL_DEC_FRAME:
                HandleFrameHeader(frame_time);
                break;
            case JXL_DEC_NEED_IMAGE_OUT_BUFFER:
                if (!HandleNeedImageOutBuffer(pixels))
                {
                    return false;
                }
                break;
            case JXL_DEC_FULL_IMAGE:
                HandleFullImage(reading_exif, xsize, ysize, have_animation,
                                frame_count);
                return true;
            case JXL_DEC_SUCCESS:
                // All decoding successfully finished, rewind to get a new
                // frame.
                if (!HandleDecodeSuccess(reading_exif, loop_check))
                {
                    return false;
                }
                break;
            case JXL_DEC_BOX:
                if (!HandleBoxStart(reading_exif, exif_too_large))
                {
                    return false;
                }
                break;
            case JXL_DEC_BOX_NEED_MORE_OUTPUT:
                if (!HandleBoxNeedMoreOutput(reading_exif, exif_too_large))
                {
                    return false;
                }
                break;
            default:
                return false;
        }
    }
}

void* JxlReader::ReadImage(int& width,
                           int& height,
                           int& nchannels,
                           bool& has_animation,
                           int& frame_count,
                           int& frame_time,
                           void*& exif_chunk,
                           bool& outOfMemory,
                           const void* buffer,
                           int sizebytes)
{
    std::lock_guard<std::recursive_mutex> lock(s_jxlMutex);
    outOfMemory = false;
    width = height = 0;
    nchannels = 4;
    has_animation = false;
    unsigned char* pPixelData = NULL;
    exif_chunk = NULL;

    if (cache.decoder.get() == NULL && (buffer == NULL || sizebytes <= 0))
    {
        return NULL;
    }

    std::vector<uint8_t> pixels;
    std::vector<uint8_t> icc_profile;
    if (!DecodeJpegXlOneShot((const uint8_t*)buffer,
                             sizebytes > 0 ? (size_t)sizebytes : 0, &pixels,
                             width, height, has_animation, frame_count,
                             frame_time, &icc_profile, outOfMemory))
    {
        DeleteCache();
        return NULL;
    }
    size_t size = (size_t)width * (size_t)height * (size_t)nchannels;
    pPixelData = new (std::nothrow) unsigned char[size];
    if (pPixelData == NULL)
    {
        DeleteCache();
        outOfMemory = true;
        return NULL;
    }
    if (cache.transform == NULL)
    {
        cache.transform = ICCProfileTransform::CreateTransform(
            icc_profile.data(), (unsigned int)icc_profile.size(),
            ICCProfileTransform::FORMAT_RGBA);
    }
    if (!ICCProfileTransform::DoTransform(cache.transform, pixels.data(),
                                          pPixelData, width, height))
    {
        // RGBA -> BGRA conversion (with little-endian integers)
        uint32_t* data = (uint32_t*)pixels.data();
        size_t numPixels = (size_t)width * (size_t)height;
        for (size_t i = 0; i < numPixels; i++)
        {
            ((uint32_t*)pPixelData)[i] = _rotr(_byteswap_ulong(data[i]), 8);
        }
    }

    // Copy Exif data into the format understood by CEXIFReader
    if (cache.exif.size() >= 12 && cache.exif.size() < 65532)
    {
        exif_chunk = malloc(cache.exif.size() + 6);
        if (exif_chunk != NULL)
        {
            memcpy(exif_chunk, "\xFF\xE1\0\0Exif\0\0", 10);
            *((unsigned short*)exif_chunk + 1) =
                _byteswap_ushort((unsigned short)(cache.exif.size() + 4));
            memcpy((uint8_t*)exif_chunk + 10, cache.exif.data() + 4,
                   cache.exif.size() - 4);
        }
    }

    if (!has_animation)
    {
        DeleteCache();
    }

    return pPixelData;
}

void JxlReader::DeleteCache()
{
    std::lock_guard<std::recursive_mutex> lock(s_jxlMutex);
    delete[] cache.data;
    ICCProfileTransform::DeleteTransform(cache.transform);
    // Setting the decoder and runner to 0 (NULL) will automatically destroy
    // them
    cache = {};
}
