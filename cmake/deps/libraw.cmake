# LibRaw dependency resolution:
# 1. Try find_package(LibRaw)
# 2. Fall back to building static LibRaw from extras/third_party/LibRaw

find_package(LibRaw QUIET)
if(LibRaw_FOUND)
    add_library(JPEGView::libraw INTERFACE IMPORTED)
    if(TARGET libraw::raw)
        target_link_libraries(JPEGView::libraw INTERFACE libraw::raw)
    elseif(TARGET LibRaw::raw)
        target_link_libraries(JPEGView::libraw INTERFACE LibRaw::raw)
    else()
        target_link_libraries(JPEGView::libraw INTERFACE ${LibRaw_LIBRARIES})
        target_include_directories(JPEGView::libraw SYSTEM INTERFACE ${LibRaw_INCLUDE_DIRS})
    endif()
    message(STATUS "JPEGView: Using system LibRaw")
    return()
endif()

set(_libraw_root "${CMAKE_SOURCE_DIR}/extras/third_party/LibRaw")
if(NOT EXISTS "${_libraw_root}/libraw/libraw.h")
    message(FATAL_ERROR "LibRaw not found via find_package and ${_libraw_root} is missing (run git submodule update --init --recursive)")
endif()

add_library(libraw_vendored STATIC EXCLUDE_FROM_ALL
    "${_libraw_root}/src/decoders/canon_600.cpp"
    "${_libraw_root}/src/decoders/crx.cpp"
    "${_libraw_root}/src/decoders/pana8.cpp"
    "${_libraw_root}/src/decoders/olympus14.cpp"
    "${_libraw_root}/src/decoders/sonycc.cpp"
    "${_libraw_root}/src/decompressors/losslessjpeg.cpp"
    "${_libraw_root}/src/decoders/decoders_dcraw.cpp"
    "${_libraw_root}/src/decoders/decoders_libraw_dcrdefs.cpp"
    "${_libraw_root}/src/decoders/decoders_libraw.cpp"
    "${_libraw_root}/src/decoders/dng.cpp"
    "${_libraw_root}/src/decoders/fp_dng.cpp"
    "${_libraw_root}/src/decoders/fuji_compressed.cpp"
    "${_libraw_root}/src/decoders/generic.cpp"
    "${_libraw_root}/src/decoders/kodak_decoders.cpp"
    "${_libraw_root}/src/decoders/load_mfbacks.cpp"
    "${_libraw_root}/src/decoders/smal.cpp"
    "${_libraw_root}/src/decoders/unpack_thumb.cpp"
    "${_libraw_root}/src/decoders/unpack.cpp"
    "${_libraw_root}/src/demosaic/aahd_demosaic.cpp"
    "${_libraw_root}/src/demosaic/ahd_demosaic.cpp"
    "${_libraw_root}/src/demosaic/dcb_demosaic.cpp"
    "${_libraw_root}/src/demosaic/dht_demosaic.cpp"
    "${_libraw_root}/src/demosaic/misc_demosaic.cpp"
    "${_libraw_root}/src/demosaic/xtrans_demosaic.cpp"
    "${_libraw_root}/src/integration/dngsdk_glue.cpp"
    "${_libraw_root}/src/integration/rawspeed_glue.cpp"
    "${_libraw_root}/src/metadata/adobepano.cpp"
    "${_libraw_root}/src/metadata/canon.cpp"
    "${_libraw_root}/src/metadata/ciff.cpp"
    "${_libraw_root}/src/metadata/cr3_parser.cpp"
    "${_libraw_root}/src/metadata/epson.cpp"
    "${_libraw_root}/src/metadata/exif_gps.cpp"
    "${_libraw_root}/src/metadata/fuji.cpp"
    "${_libraw_root}/src/metadata/identify_tools.cpp"
    "${_libraw_root}/src/metadata/identify.cpp"
    "${_libraw_root}/src/metadata/kodak.cpp"
    "${_libraw_root}/src/metadata/leica.cpp"
    "${_libraw_root}/src/metadata/makernotes.cpp"
    "${_libraw_root}/src/metadata/mediumformat.cpp"
    "${_libraw_root}/src/metadata/minolta.cpp"
    "${_libraw_root}/src/metadata/misc_parsers.cpp"
    "${_libraw_root}/src/metadata/nikon.cpp"
    "${_libraw_root}/src/metadata/hasselblad_model.cpp"
    "${_libraw_root}/src/metadata/normalize_model.cpp"
    "${_libraw_root}/src/metadata/olympus.cpp"
    "${_libraw_root}/src/metadata/p1.cpp"
    "${_libraw_root}/src/metadata/pentax.cpp"
    "${_libraw_root}/src/metadata/samsung.cpp"
    "${_libraw_root}/src/metadata/sony.cpp"
    "${_libraw_root}/src/metadata/tiff.cpp"
    "${_libraw_root}/src/postprocessing/aspect_ratio.cpp"
    "${_libraw_root}/src/postprocessing/dcraw_process.cpp"
    "${_libraw_root}/src/postprocessing/mem_image.cpp"
    "${_libraw_root}/src/postprocessing/postprocessing_aux.cpp"
    "${_libraw_root}/src/postprocessing/postprocessing_utils_dcrdefs.cpp"
    "${_libraw_root}/src/postprocessing/postprocessing_utils.cpp"
    "${_libraw_root}/src/preprocessing/ext_preprocess.cpp"
    "${_libraw_root}/src/preprocessing/raw2image.cpp"
    "${_libraw_root}/src/preprocessing/subtract_black.cpp"
    "${_libraw_root}/src/tables/cameralist.cpp"
    "${_libraw_root}/src/tables/colorconst.cpp"
    "${_libraw_root}/src/tables/colordata.cpp"
    "${_libraw_root}/src/tables/wblists.cpp"
    "${_libraw_root}/src/utils/curves.cpp"
    "${_libraw_root}/src/utils/decoder_info.cpp"
    "${_libraw_root}/src/utils/init_close_utils.cpp"
    "${_libraw_root}/src/utils/open.cpp"
    "${_libraw_root}/src/utils/phaseone_processing.cpp"
    "${_libraw_root}/src/utils/read_utils.cpp"
    "${_libraw_root}/src/utils/thumb_utils.cpp"
    "${_libraw_root}/src/utils/utils_dcraw.cpp"
    "${_libraw_root}/src/utils/utils_libraw.cpp"
    "${_libraw_root}/src/write/apply_profile.cpp"
    "${_libraw_root}/src/write/file_write.cpp"
    "${_libraw_root}/src/write/tiff_writer.cpp"
    "${_libraw_root}/src/x3f/x3f_parse_process.cpp"
    "${_libraw_root}/src/x3f/x3f_utils_patched.cpp"
    "${_libraw_root}/src/libraw_c_api.cpp"
    "${_libraw_root}/src/libraw_datastream.cpp"
)
target_include_directories(libraw_vendored SYSTEM PUBLIC "${_libraw_root}")
target_compile_definitions(libraw_vendored
    PUBLIC LIBRAW_NODLL
    PRIVATE LIBRAW_BUILDLIB WIN32 _CRT_SECURE_NO_WARNINGS
)
target_compile_options(libraw_vendored PRIVATE /W0 /EHsc)
target_link_libraries(libraw_vendored PUBLIC ws2_32)

add_library(JPEGView::libraw ALIAS libraw_vendored)
message(STATUS "JPEGView: Building vendored static LibRaw from ${_libraw_root}")
