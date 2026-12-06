#include "stdafx.h"

#include "JXLWrapper.h"
#include "jxl/decode.h"
#include "jxl/decode_cxx.h"
#include "jxl/encode.h"
#include "jxl/encode_cxx.h"
#include "jxl/resizable_parallel_runner.h"
#include "jxl/resizable_parallel_runner_cxx.h"
#include "jxl/thread_parallel_runner.h"
#include "jxl/thread_parallel_runner_cxx.h"
#include "MaxImageDef.h"
#include "ICCProfileTransform.h"
#include "SettingsProvider.h"
#include <cstdint>
#include <cstring>
#include <mutex>
#include <new>

struct JxlReader::jxl_cache
{
    JxlDecoderPtr decoder;
    JxlResizableParallelRunnerPtr runner;
    JxlBasicInfo info;
    uint8_t* data;
    size_t data_size;
    int prev_frame_timestamp;
    int next_frame_index;
    int frame_count;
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
    cache.next_frame_index = 0;
    cache.frame_count = 1;
    JxlDecoderSetInput(cache.decoder.get(), cache.data, cache.data_size);
    JxlDecoderCloseInput(cache.decoder.get());
    return true;
}

int JxlReader::CountAnimationFrames(const uint8_t* jxl, size_t size)
{
    if (jxl == NULL || size == 0)
    {
        return 2;
    }
    JxlDecoderPtr dec = JxlDecoderMake(nullptr);
    if (dec.get() == NULL)
    {
        return 2;
    }
    if (JXL_DEC_SUCCESS != JxlDecoderSubscribeEvents(dec.get(), JXL_DEC_FRAME))
    {
        return 2;
    }
    if (JXL_DEC_SUCCESS != JxlDecoderSetInput(dec.get(), jxl, size))
    {
        return 2;
    }
    JxlDecoderCloseInput(dec.get());

    int nFrames = 0;
    const int kMaxScannedFrames = 100000;
    for (;;)
    {
        JxlDecoderStatus status = JxlDecoderProcessInput(dec.get());
        if (status == JXL_DEC_FRAME)
        {
            nFrames++;
            if (nFrames >= kMaxScannedFrames)
            {
                break;
            }
        }
        else if (status == JXL_DEC_SUCCESS)
        {
            break;
        }
        else
        {
            break;
        }
    }
    return nFrames > 0 ? nFrames : 2;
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
    if (cache.info.have_animation != JXL_FALSE)
    {
        cache.frame_count = CountAnimationFrames(cache.data, cache.data_size);
    }
    else
    {
        cache.frame_count = 1;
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
    frame_count = max(1, cache.frame_count);
    have_animation =
        (cache.info.have_animation != JXL_FALSE) && (frame_count > 1);
    cache.next_frame_index++;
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
    cache.next_frame_index = 0;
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
                           int sizebytes,
                           int frame_index)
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

    int target_frame = max(0, frame_index);
    if (cache.decoder.get() != NULL && cache.frame_count > 1)
    {
        target_frame = max(0, min(cache.frame_count - 1, frame_index));
        if (target_frame < cache.next_frame_index)
        {
            JxlDecoderRewind(cache.decoder.get());
            JxlDecoderSubscribeEvents(cache.decoder.get(),
                                      JXL_DEC_FRAME | JXL_DEC_FULL_IMAGE);
            JxlDecoderSetInput(cache.decoder.get(), cache.data,
                               cache.data_size);
            JxlDecoderCloseInput(cache.decoder.get());
            cache.next_frame_index = 0;
        }
    }

    std::vector<uint8_t> pixels;
    std::vector<uint8_t> icc_profile;
    int maxSteps = max(1, (cache.frame_count > 0 ? cache.frame_count : 1) + 1);
    int steps = 0;
    do
    {
        if (!DecodeJpegXlOneShot((const uint8_t*)buffer,
                                 sizebytes > 0 ? (size_t)sizebytes : 0, &pixels,
                                 width, height, has_animation, frame_count,
                                 frame_time, &icc_profile, outOfMemory))
        {
            DeleteCache();
            return NULL;
        }
        if (cache.frame_count > 1)
        {
            target_frame = max(0, min(cache.frame_count - 1, frame_index));
            maxSteps = cache.frame_count + 1;
        }
        else
        {
            target_frame = 0;
        }
        steps++;
    } while (has_animation && cache.next_frame_index <= target_frame &&
             steps < maxSteps);
    size_t size = (size_t)width * (size_t)height * (size_t)nchannels;
    pPixelData = new (std::nothrow) unsigned char[size];
    if (pPixelData == NULL)
    {
        DeleteCache();
        outOfMemory = true;
        return NULL;
    }
    if (cache.transform == NULL && !icc_profile.empty())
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

static bool ConvertBgrDibToRgb(const void* pPixels,
                               int width,
                               int height,
                               int nChannels,
                               size_t nSrcStride,
                               bool bFlipVertical,
                               std::vector<uint8_t>& outRgb)
{
    const size_t nRowBytes = (size_t)width * (size_t)nChannels;
    if ((size_t)height > SIZE_MAX / nRowBytes)
    {
        return false;
    }
    const size_t nDstSize = nRowBytes * (size_t)height;
    try
    {
        outRgb.resize(nDstSize);
    }
    catch (const std::bad_alloc&)
    {
        outRgb.clear();
        return false;
    }

    const uint8_t* pSrcBase = static_cast<const uint8_t*>(pPixels);
    for (int y = 0; y < height; ++y)
    {
        const size_t nSrcRowIdx =
            bFlipVertical ? (size_t)(height - 1 - y) : (size_t)y;
        const uint8_t* pSrcRow = pSrcBase + nSrcRowIdx * nSrcStride;
        uint8_t* pDstRow = outRgb.data() + (size_t)y * nRowBytes;
        if (nChannels == 3)
        {
            for (int x = 0; x < width; ++x)
            {
                const size_t idx = (size_t)x * 3;
                pDstRow[idx] = pSrcRow[idx + 2];
                pDstRow[idx + 1] = pSrcRow[idx + 1];
                pDstRow[idx + 2] = pSrcRow[idx];
            }
        }
        else
        {
            for (int x = 0; x < width; ++x)
            {
                const size_t idx = (size_t)x * 4;
                pDstRow[idx] = pSrcRow[idx + 2];
                pDstRow[idx + 1] = pSrcRow[idx + 1];
                pDstRow[idx + 2] = pSrcRow[idx];
                pDstRow[idx + 3] = pSrcRow[idx + 3];
            }
        }
    }
    return true;
}

static bool ConfigureJxlEncoderFrame(JxlEncoder* enc,
                                     int nQuality,
                                     int nEffort,
                                     bool bLossless,
                                     const JxlEncodeOptions& options,
                                     JxlEncoderFrameSettings*& outFrameSettings)
{
    if (nEffort >= 10)
    {
        JxlEncoderAllowExpertOptions(enc);
    }
    outFrameSettings = JxlEncoderFrameSettingsCreate(enc, nullptr);
    if (outFrameSettings == NULL)
    {
        return false;
    }
    if (bLossless)
    {
        if (JXL_ENC_SUCCESS !=
            JxlEncoderSetFrameLossless(outFrameSettings, JXL_TRUE))
        {
            return false;
        }
    }
    else
    {
        float distance = JxlEncoderDistanceFromQuality((float)nQuality);
        if (distance <= 0.0f)
        {
            distance = 0.01f;
        }
        else if (distance > 25.0f)
        {
            distance = 25.0f;
        }
        if (JXL_ENC_SUCCESS !=
            JxlEncoderSetFrameDistance(outFrameSettings, distance))
        {
            return false;
        }
        if (options.modularMode == 0 || options.modularMode == 1)
        {
            JxlEncoderFrameSettingsSetOption(outFrameSettings,
                                             JXL_ENC_FRAME_SETTING_MODULAR,
                                             (int64_t)options.modularMode);
        }
    }
    if (JXL_ENC_SUCCESS !=
        JxlEncoderFrameSettingsSetOption(
            outFrameSettings, JXL_ENC_FRAME_SETTING_EFFORT, (int64_t)nEffort))
    {
        return false;
    }
    if (options.decodingSpeed >= 0 && options.decodingSpeed <= 4)
    {
        JxlEncoderFrameSettingsSetOption(outFrameSettings,
                                         JXL_ENC_FRAME_SETTING_DECODING_SPEED,
                                         (int64_t)options.decodingSpeed);
    }
    if (options.progressiveAC)
    {
        JxlEncoderFrameSettingsSetOption(
            outFrameSettings, JXL_ENC_FRAME_SETTING_PROGRESSIVE_AC, 1);
    }
    if (options.epf >= 0 && options.epf <= 3)
    {
        JxlEncoderFrameSettingsSetOption(
            outFrameSettings, JXL_ENC_FRAME_SETTING_EPF, (int64_t)options.epf);
    }
    if (options.gaborish == 0 || options.gaborish == 1)
    {
        JxlEncoderFrameSettingsSetOption(outFrameSettings,
                                         JXL_ENC_FRAME_SETTING_GABORISH,
                                         (int64_t)options.gaborish);
    }
    if (options.brotliEffort >= 0 && options.brotliEffort <= 11)
    {
        JxlEncoderFrameSettingsSetOption(outFrameSettings,
                                         JXL_ENC_FRAME_SETTING_BROTLI_EFFORT,
                                         (int64_t)options.brotliEffort);
    }
    if (options.keepInvisible)
    {
        JxlEncoderFrameSettingsSetOption(
            outFrameSettings, JXL_ENC_FRAME_SETTING_KEEP_INVISIBLE, 1);
    }
    return true;
}

static bool DrainJxlEncoderOutput(JxlEncoder* enc,
                                  std::vector<uint8_t>& outEncoded)
{
    const size_t kInitialChunkSize = 65536;
    try
    {
        outEncoded.resize(kInitialChunkSize);
    }
    catch (const std::bad_alloc&)
    {
        outEncoded.clear();
        return false;
    }

    uint8_t* nextOut = outEncoded.data();
    size_t availOut = outEncoded.size();
    JxlEncoderStatus status = JXL_ENC_NEED_MORE_OUTPUT;
    while (status == JXL_ENC_NEED_MORE_OUTPUT)
    {
        status = JxlEncoderProcessOutput(enc, &nextOut, &availOut);
        if (status == JXL_ENC_NEED_MORE_OUTPUT)
        {
            const size_t offset = (size_t)(nextOut - outEncoded.data());
            if (outEncoded.size() > SIZE_MAX / 2)
            {
                outEncoded.clear();
                return false;
            }
            const size_t newSize = outEncoded.size() * 2;
            try
            {
                outEncoded.resize(newSize);
            }
            catch (const std::bad_alloc&)
            {
                outEncoded.clear();
                return false;
            }
            nextOut = outEncoded.data() + offset;
            availOut = outEncoded.size() - offset;
        }
    }
    if (status != JXL_ENC_SUCCESS)
    {
        outEncoded.clear();
        return false;
    }
    outEncoded.resize((size_t)(nextOut - outEncoded.data()));
    return !outEncoded.empty();
}

bool JxlReader::EncodeImage(const void* pPixels,
                            int width,
                            int height,
                            int nChannels,
                            const JxlEncodeOptions& options,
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

    const size_t nRowBytes = (size_t)width * (size_t)nChannels;
    if (nRowBytes / (size_t)nChannels != (size_t)width)
    {
        return false;
    }
    size_t nSrcStride = options.strideBytes;
    if (nSrcStride == 0)
    {
        nSrcStride =
            (nChannels == 3) ? ((nRowBytes + 3u) & ~(size_t)3u) : nRowBytes;
    }
    if (nSrcStride < nRowBytes || (size_t)height > SIZE_MAX / nSrcStride)
    {
        return false;
    }

    std::vector<uint8_t> rgbPixels;
    if (!ConvertBgrDibToRgb(pPixels, width, height, nChannels, nSrcStride,
                            options.flipVertical, rgbPixels))
    {
        return false;
    }

    int nQuality = options.quality;
    if (nQuality < 0)
    {
        nQuality = 0;
    }
    else if (nQuality > 100)
    {
        nQuality = 100;
    }
    int nEffort = options.effort;
    if (nEffort < 1)
    {
        nEffort = 1;
    }
    else if (nEffort > 10)
    {
        nEffort = 10;
    }
    const bool bLossless = options.lossless || (nQuality >= 100);

    JxlEncoderPtr enc = JxlEncoderMake(nullptr);
    if (!enc)
    {
        return false;
    }
    size_t nThreads = JxlThreadParallelRunnerDefaultNumWorkerThreads();
    if (nThreads < 1)
    {
        nThreads = 1;
    }
    JxlThreadParallelRunnerPtr runner =
        JxlThreadParallelRunnerMake(nullptr, nThreads);
    if (!runner)
    {
        return false;
    }
    if (JXL_ENC_SUCCESS != JxlEncoderSetParallelRunner(enc.get(),
                                                       JxlThreadParallelRunner,
                                                       runner.get()))
    {
        return false;
    }

    const bool bHasExif = (options.exifData != NULL && options.exifSize > 0 &&
                           options.exifSize <= (SIZE_MAX - 4));
    if (bHasExif)
    {
        if (JXL_ENC_SUCCESS != JxlEncoderUseBoxes(enc.get()))
        {
            return false;
        }
    }

    JxlBasicInfo basicInfo;
    JxlEncoderInitBasicInfo(&basicInfo);
    basicInfo.xsize = (uint32_t)width;
    basicInfo.ysize = (uint32_t)height;
    basicInfo.bits_per_sample = 8;
    basicInfo.exponent_bits_per_sample = 0;
    basicInfo.num_color_channels = 3;
    if (nChannels == 4)
    {
        basicInfo.num_extra_channels = 1;
        basicInfo.alpha_bits = 8;
        basicInfo.alpha_exponent_bits = 0;
    }
    else
    {
        basicInfo.num_extra_channels = 0;
        basicInfo.alpha_bits = 0;
        basicInfo.alpha_exponent_bits = 0;
    }
    basicInfo.uses_original_profile = bLossless ? JXL_TRUE : JXL_FALSE;
    if (JXL_ENC_SUCCESS != JxlEncoderSetBasicInfo(enc.get(), &basicInfo))
    {
        return false;
    }

    if (JxlEncoderGetRequiredCodestreamLevel(enc.get()) == 10)
    {
        if (JXL_ENC_SUCCESS != JxlEncoderSetCodestreamLevel(enc.get(), 10))
        {
            return false;
        }
    }

    bool bColorSet = false;
    if (options.iccProfile != NULL && options.iccProfileSize > 0)
    {
        bColorSet = (JXL_ENC_SUCCESS ==
                     JxlEncoderSetICCProfile(enc.get(), options.iccProfile,
                                             options.iccProfileSize));
    }
    if (!bColorSet)
    {
        JxlColorEncoding colorEncoding = {};
        JxlColorEncodingSetToSRGB(&colorEncoding, JXL_FALSE);
        if (JXL_ENC_SUCCESS !=
            JxlEncoderSetColorEncoding(enc.get(), &colorEncoding))
        {
            return false;
        }
    }

    JxlEncoderFrameSettings* frameSettings = NULL;
    if (!ConfigureJxlEncoderFrame(enc.get(), nQuality, nEffort, bLossless,
                                  options, frameSettings))
    {
        return false;
    }

    JxlPixelFormat pixelFormat = {(uint32_t)nChannels, JXL_TYPE_UINT8,
                                  JXL_NATIVE_ENDIAN, 0};
    if (JXL_ENC_SUCCESS != JxlEncoderAddImageFrame(frameSettings, &pixelFormat,
                                                   rgbPixels.data(),
                                                   rgbPixels.size()))
    {
        return false;
    }
    rgbPixels.clear();
    rgbPixels.shrink_to_fit();

    if (bHasExif)
    {
        std::vector<uint8_t> exifBox;
        try
        {
            exifBox.assign(4 + options.exifSize, 0);
        }
        catch (const std::bad_alloc&)
        {
            return false;
        }
        memcpy(exifBox.data() + 4, options.exifData, options.exifSize);
        const JxlBoxType kExifBoxType = {'E', 'x', 'i', 'f'};
        if (JXL_ENC_SUCCESS != JxlEncoderAddBox(enc.get(), kExifBoxType,
                                                exifBox.data(), exifBox.size(),
                                                JXL_FALSE))
        {
            return false;
        }
    }

    JxlEncoderCloseInput(enc.get());
    return DrainJxlEncoderOutput(enc.get(), outEncoded);
}

float JxlReader::DistanceFromQuality(int quality)
{
    if (quality >= 100)
    {
        return 0.0f;
    }
    if (quality < 0)
    {
        quality = 0;
    }
    return JxlEncoderDistanceFromQuality((float)quality);
}
