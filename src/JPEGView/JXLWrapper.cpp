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

struct JxlReader::jxl_cache {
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

// based on https://github.com/libjxl/libjxl/blob/main/examples/decode_oneshot.cc
// and https://github.com/libjxl/libjxl/blob/main/examples/decode_exif_metadata.cc
bool JxlReader::DecodeJpegXlOneShot(const uint8_t* jxl, size_t size, std::vector<uint8_t>* pixels, int& xsize,
	int& ysize, bool& have_animation, int& frame_count, int& frame_time, std::vector<uint8_t>* icc_profile, bool& outOfMemory) {

	if (cache.decoder.get() == NULL) {
		if (jxl == NULL || size == 0) {
			return false;
		}
		cache.runner = JxlResizableParallelRunnerMake(nullptr);
		cache.decoder = JxlDecoderMake(nullptr);
		if (cache.runner.get() == NULL || cache.decoder.get() == NULL) {
			outOfMemory = true;
			DeleteCache();
			return false;
		}
		if (JXL_DEC_SUCCESS !=
			JxlDecoderSubscribeEvents(cache.decoder.get(), JXL_DEC_BASIC_INFO |
				JXL_DEC_COLOR_ENCODING |
				JXL_DEC_BOX |
				JXL_DEC_FRAME |
				JXL_DEC_FULL_IMAGE)) {
			DeleteCache();
			return false;
		}

		if (JXL_DEC_SUCCESS != JxlDecoderSetDecompressBoxes(cache.decoder.get(), JXL_TRUE)) {
			DeleteCache();
			return false;
		}

		if (JXL_DEC_SUCCESS != JxlDecoderSetParallelRunner(cache.decoder.get(),
			JxlResizableParallelRunner,
			cache.runner.get())) {
			DeleteCache();
			return false;
		}

		cache.data = new(std::nothrow) uint8_t[size];
		if (cache.data == NULL) {
			outOfMemory = true;
			DeleteCache();
			return false;
		}
		memcpy(cache.data, jxl, size);
		cache.data_size = size;
		JxlDecoderSetInput(cache.decoder.get(), cache.data, cache.data_size);
		JxlDecoderCloseInput(cache.decoder.get());
	}

	JxlBasicInfo info;
	JxlPixelFormat format = { 4, JXL_TYPE_UINT8, JXL_NATIVE_ENDIAN, 0 };
	const constexpr size_t kChunkSize = 65536;
	const constexpr size_t kMaxExifBuffer = 65536 * 2;
	size_t output_pos = 0;
	bool reading_exif = false;
	bool exif_too_large = false;

	bool loop_check = false;
	for (;;) {
		JxlDecoderStatus status = JxlDecoderProcessInput(cache.decoder.get());

		if (status == JXL_DEC_ERROR) {
			return false;
		} else if (status == JXL_DEC_NEED_MORE_INPUT) {
			return false;
		} else if (status == JXL_DEC_BASIC_INFO) {
			if (JXL_DEC_SUCCESS != JxlDecoderGetBasicInfo(cache.decoder.get(), &info)) {
				return false;
			}
			cache.info = info;
			if (cache.info.xsize == 0 || cache.info.ysize == 0 ||
				cache.info.xsize > MAX_IMAGE_DIMENSION || cache.info.ysize > MAX_IMAGE_DIMENSION)
				return false;
			if ((double)cache.info.xsize * cache.info.ysize > MAX_IMAGE_PIXELS) {
				outOfMemory = true;
				return false;
			}
			JxlResizableParallelRunnerSetThreads(
				cache.runner.get(),
				JxlResizableParallelRunnerSuggestThreads(info.xsize, info.ysize));
		} else if (status == JXL_DEC_COLOR_ENCODING) {
			if (CSettingsProvider::This().UseEmbeddedColorProfiles() && !cache.info.uses_original_profile) {
				JxlColorEncoding srgb{};
				srgb.color_space = (cache.info.num_color_channels == 1) ? JXL_COLOR_SPACE_GRAY : JXL_COLOR_SPACE_RGB;
				srgb.white_point = JXL_WHITE_POINT_D65;
				srgb.primaries = JXL_PRIMARIES_SRGB;
				srgb.transfer_function = JXL_TRANSFER_FUNCTION_SRGB;
				srgb.rendering_intent = JXL_RENDERING_INTENT_RELATIVE;
				JxlDecoderSetPreferredColorProfile(cache.decoder.get(), &srgb);
			}
			// Get the ICC color profile of the pixel data (non-fatal if unavailable)
			size_t icc_size = 0;
			if (JXL_DEC_SUCCESS ==
				JxlDecoderGetICCProfileSize(
					cache.decoder.get(), JXL_COLOR_PROFILE_TARGET_DATA, &icc_size) &&
				icc_size > 0) {
				icc_profile->resize(icc_size);
				if (JXL_DEC_SUCCESS != JxlDecoderGetColorAsICCProfile(
					cache.decoder.get(),
					JXL_COLOR_PROFILE_TARGET_DATA,
					icc_profile->data(), icc_profile->size())) {
					icc_profile->clear();
				}
			} else {
				icc_profile->clear();
			}
		} else if (status == JXL_DEC_FRAME) {
			JxlFrameHeader header;
			JxlDecoderGetFrameHeader(cache.decoder.get(), &header);
			JxlAnimationHeader animation = cache.info.animation;
			if (animation.tps_numerator)
				frame_time = (int)(1000.0 * header.duration * animation.tps_denominator / animation.tps_numerator);
			else
				frame_time = 0;
		} else if (status == JXL_DEC_NEED_IMAGE_OUT_BUFFER) {
			size_t buffer_size;
			if (JXL_DEC_SUCCESS !=
				JxlDecoderImageOutBufferSize(cache.decoder.get(), &format, &buffer_size)) {
				return false;
			}
			size_t expected_size = (size_t)cache.info.xsize * (size_t)cache.info.ysize * 4;
			if (buffer_size != expected_size) {
				return false;
			}
			pixels->resize(expected_size);
			void* pixels_buffer = (void*)pixels->data();
			size_t pixels_buffer_size = pixels->size() * sizeof(uint8_t);
			if (JXL_DEC_SUCCESS != JxlDecoderSetImageOutBuffer(cache.decoder.get(), &format,
				pixels_buffer,
				pixels_buffer_size)) {
				return false;
			}
		} else if (status == JXL_DEC_FULL_IMAGE) {
			// Full frame has been decoded
			if (reading_exif) {
				size_t remaining = JxlDecoderReleaseBoxBuffer(cache.decoder.get());
				if (remaining <= cache.exif.size())
					cache.exif.resize(cache.exif.size() - remaining);
				else
					cache.exif.clear();
				reading_exif = false;
			}

			xsize = (int)cache.info.xsize;
			ysize = (int)cache.info.ysize;
			have_animation = cache.info.have_animation;
			if (have_animation) {
				// TODO: Find a better way to indicate unknown frame count. JPEG XL images do not store number of frames.
				frame_count = 2;
			} else {
				frame_count = 1;
			}
			return true;
		} else if (status == JXL_DEC_SUCCESS) {
			// All decoding successfully finished, we are at the end of the file.
			// We must rewind the decoder to get a new frame.
			if (reading_exif) {
				size_t remaining = JxlDecoderReleaseBoxBuffer(cache.decoder.get());
				if (remaining <= cache.exif.size())
					cache.exif.resize(cache.exif.size() - remaining);
				else
					cache.exif.clear();
				reading_exif = false;
			}
			if (loop_check)
				return false; // escape infinite loop
			loop_check = true;
			JxlDecoderRewind(cache.decoder.get());
			JxlDecoderSubscribeEvents(cache.decoder.get(), JXL_DEC_FRAME | JXL_DEC_FULL_IMAGE);
			JxlDecoderSetInput(cache.decoder.get(), cache.data, cache.data_size);
			JxlDecoderCloseInput(cache.decoder.get());
		} else if (status == JXL_DEC_BOX) {
			if (reading_exif) {
				size_t remaining = JxlDecoderReleaseBoxBuffer(cache.decoder.get());
				if (remaining <= cache.exif.size())
					cache.exif.resize(cache.exif.size() - remaining);
				else
					cache.exif.clear();
				reading_exif = false;
			}
			if (cache.exif.empty() && !exif_too_large) {
				JxlBoxType type;
				if (JXL_DEC_SUCCESS !=
					JxlDecoderGetBoxType(cache.decoder.get(), type, true)) {
					return false;
				}
				if (!memcmp(type, "Exif", 4)) {
					output_pos = 0;
					cache.exif.resize(kChunkSize);
					JxlDecoderSetBoxBuffer(cache.decoder.get(), cache.exif.data(), cache.exif.size());
					reading_exif = true;
				}
			}
		} else if (status == JXL_DEC_BOX_NEED_MORE_OUTPUT) {
			if (!reading_exif) {
				return false;
			}
			size_t remaining = JxlDecoderReleaseBoxBuffer(cache.decoder.get());
			output_pos = (remaining <= cache.exif.size()) ? (cache.exif.size() - remaining) : cache.exif.size();
			if (output_pos >= 65532 || cache.exif.size() >= kMaxExifBuffer) {
				// Exif box exceeds the 16-bit APP1 limit; stop buffering to prevent brotli decompression bombs
				cache.exif.clear();
				reading_exif = false;
				exif_too_large = true;
			} else {
				cache.exif.resize(cache.exif.size() + kChunkSize);
				JxlDecoderSetBoxBuffer(cache.decoder.get(), cache.exif.data() + output_pos, cache.exif.size() - output_pos);
			}
		} else {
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


	if (cache.decoder.get() == NULL && (buffer == NULL || sizebytes <= 0)) {
		return NULL;
	}

	std::vector<uint8_t> pixels;
	std::vector<uint8_t> icc_profile;
	if (!DecodeJpegXlOneShot((const uint8_t*)buffer, sizebytes > 0 ? (size_t)sizebytes : 0, &pixels, width, height,
		has_animation, frame_count, frame_time, &icc_profile, outOfMemory)) {
		DeleteCache();
		return NULL;
	}
	size_t size = (size_t)width * (size_t)height * (size_t)nchannels;
	pPixelData = new(std::nothrow) unsigned char[size];
	if (pPixelData == NULL) {
		DeleteCache();
		outOfMemory = true;
		return NULL;
	}
	if (cache.transform == NULL)
		cache.transform = ICCProfileTransform::CreateTransform(icc_profile.data(), (unsigned int)icc_profile.size(), ICCProfileTransform::FORMAT_RGBA);
	if (!ICCProfileTransform::DoTransform(cache.transform, pixels.data(), pPixelData, width, height)) {
		// RGBA -> BGRA conversion (with little-endian integers)
		uint32_t* data = (uint32_t*)pixels.data();
		size_t numPixels = (size_t)width * (size_t)height;
		for (size_t i = 0; i < numPixels; i++) {
			((uint32_t*)pPixelData)[i] = _rotr(_byteswap_ulong(data[i]), 8);
		}
	}

	// Copy Exif data into the format understood by CEXIFReader
	if (cache.exif.size() >= 12 && cache.exif.size() < 65532) {
		exif_chunk = malloc(cache.exif.size() + 6);
		if (exif_chunk != NULL) {
			memcpy(exif_chunk, "\xFF\xE1\0\0Exif\0\0", 10);
			*((unsigned short*)exif_chunk + 1) = _byteswap_ushort((unsigned short)(cache.exif.size() + 4));
			memcpy((uint8_t*)exif_chunk + 10, cache.exif.data() + 4, cache.exif.size() - 4);
		}
	}

	if (!has_animation)
		DeleteCache();

	return pPixelData;
}

void JxlReader::DeleteCache() {
	std::lock_guard<std::recursive_mutex> lock(s_jxlMutex);
	delete[] cache.data;
	ICCProfileTransform::DeleteTransform(cache.transform);
	// Setting the decoder and runner to 0 (NULL) will automatically destroy them
	cache = {};
}
