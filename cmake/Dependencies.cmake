# ==============================================================================
# JPEGView dependency resolution
#
# Resolves each dependency via find_package / find_path first so system or
# package-manager installations (e.g. via CMAKE_PREFIX_PATH) work out of the
# box. Missing dependencies fall back to the vendored / submodule sources under
# deps/ and extras/third_party/ built statically as subdirectories (or via
# Meson for dav1d).
# ==============================================================================

set(_THIRD_PARTY_DIR "${CMAKE_SOURCE_DIR}/extras/third_party")

# Save/restore BUILD_SHARED_LIBS around vendored static subdirectories
set(_SAVED_BUILD_SHARED_LIBS "${BUILD_SHARED_LIBS}")
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

# ------------------------------------------------------------------------------
# 1. WTL (header-only)
# ------------------------------------------------------------------------------
find_path(WTL_INCLUDE_DIR NAMES atlapp.h
    HINTS "${CMAKE_SOURCE_DIR}/deps/WTL-sf/Include"
)
if(NOT WTL_INCLUDE_DIR)
    message(FATAL_ERROR "WTL (atlapp.h) not found. Run git submodule update --init --recursive or set WTL_INCLUDE_DIR.")
endif()
add_library(JPEGView::WTL INTERFACE IMPORTED)
target_include_directories(JPEGView::WTL SYSTEM INTERFACE "${WTL_INCLUDE_DIR}")
message(STATUS "JPEGView: Using WTL from ${WTL_INCLUDE_DIR}")

# ------------------------------------------------------------------------------
# 2. QOI (header-only)
# ------------------------------------------------------------------------------
find_path(QOI_INCLUDE_DIR NAMES qoi.h
    HINTS "${_THIRD_PARTY_DIR}/qoi"
)
if(NOT QOI_INCLUDE_DIR)
    message(FATAL_ERROR "qoi.h not found. Run git submodule update --init --recursive or set QOI_INCLUDE_DIR.")
endif()
add_library(JPEGView::qoi INTERFACE IMPORTED)
target_include_directories(JPEGView::qoi SYSTEM INTERFACE "${QOI_INCLUDE_DIR}")
message(STATUS "JPEGView: Using QOI from ${QOI_INCLUDE_DIR}")

# ------------------------------------------------------------------------------
# 3. ZLIB
# ------------------------------------------------------------------------------
if(NOT JPEGVIEW_VENDORED_ZLIB)
    find_package(ZLIB QUIET)
endif()
if(ZLIB_FOUND AND NOT JPEGVIEW_VENDORED_ZLIB)
    add_library(JPEGView::zlib INTERFACE IMPORTED)
    target_link_libraries(JPEGView::zlib INTERFACE ZLIB::ZLIB)
    message(STATUS "JPEGView: Using system ZLIB")
else()
    set(JPEGVIEW_VENDORED_ZLIB TRUE CACHE INTERNAL "")
    set(_zlib_src "${_THIRD_PARTY_DIR}/libpng-apng.src-patch/zlib")
    if(NOT EXISTS "${_zlib_src}/CMakeLists.txt")
        message(FATAL_ERROR "ZLIB not found via find_package and ${_zlib_src} is missing.")
    endif()
    set(ZLIB_BUILD_TESTING OFF CACHE BOOL "" FORCE)
    set(ZLIB_BUILD_SHARED OFF CACHE BOOL "" FORCE)
    set(ZLIB_BUILD_STATIC ON CACHE BOOL "" FORCE)
    set(ZLIB_BUILD_MINIZIP OFF CACHE BOOL "" FORCE)
    set(ZLIB_INSTALL OFF CACHE BOOL "" FORCE)
    set(SKIP_INSTALL_ALL ON CACHE BOOL "" FORCE)
    add_subdirectory("${_zlib_src}" "${CMAKE_BINARY_DIR}/deps/zlib" EXCLUDE_FROM_ALL)
    if(TARGET zlibstatic)
        set(_zlib_target zlibstatic)
    else()
        set(_zlib_target zlib)
    endif()
    target_compile_options(${_zlib_target} PRIVATE /W0)
    add_library(JPEGView::zlib INTERFACE IMPORTED)
    target_link_libraries(JPEGView::zlib INTERFACE ${_zlib_target})
    target_include_directories(JPEGView::zlib SYSTEM INTERFACE
        "${_zlib_src}"
        "${CMAKE_BINARY_DIR}/deps/zlib"
    )
    # Expose to downstream vendored libpng
    set(ZLIB_ROOT "${CMAKE_BINARY_DIR}/deps/zlib" CACHE PATH "" FORCE)
    set(ZLIB_INCLUDE_DIR "${_zlib_src};${CMAKE_BINARY_DIR}/deps/zlib" CACHE STRING "" FORCE)
    set(ZLIB_LIBRARY_RELEASE ${_zlib_target} CACHE STRING "" FORCE)
    set(ZLIB_LIBRARY_DEBUG ${_zlib_target} CACHE STRING "" FORCE)
    set(ZLIB_LIBRARY ${_zlib_target} CACHE STRING "" FORCE)
    set(ZLIB_LIBRARIES ${_zlib_target} CACHE STRING "" FORCE)
    set(ZLIB_FOUND TRUE CACHE BOOL "" FORCE)
    if(NOT TARGET ZLIB::ZLIB)
        add_library(ZLIB::ZLIB ALIAS ${_zlib_target})
    endif()
    message(STATUS "JPEGView: Building vendored static ZLIB from ${_zlib_src}")
endif()

# ------------------------------------------------------------------------------
# 4. libpng (requires APNG support: PNG_APNG_SUPPORTED / png_get_acTL)
# ------------------------------------------------------------------------------
set(_use_system_png FALSE)
find_package(PNG QUIET)
if(PNG_FOUND)
    include(CheckSymbolExists)
    set(CMAKE_REQUIRED_INCLUDES ${PNG_INCLUDE_DIRS} ${ZLIB_INCLUDE_DIRS})
    set(CMAKE_REQUIRED_LIBRARIES PNG::PNG)
    check_symbol_exists(png_get_acTL "png.h" _PNG_HAS_APNG)
    unset(CMAKE_REQUIRED_INCLUDES)
    unset(CMAKE_REQUIRED_LIBRARIES)
    if(_PNG_HAS_APNG)
        set(_use_system_png TRUE)
    else()
        message(STATUS "JPEGView: System libpng lacks APNG support; falling back to vendored libpng-apng")
    endif()
endif()

if(_use_system_png)
    add_library(JPEGView::png INTERFACE IMPORTED)
    target_link_libraries(JPEGView::png INTERFACE PNG::PNG)
    message(STATUS "JPEGView: Using system libpng with APNG support")
else()
    set(_png_src "${_THIRD_PARTY_DIR}/libpng-apng.src-patch/libpng")
    if(NOT EXISTS "${_png_src}/CMakeLists.txt")
        message(FATAL_ERROR "Vendored libpng-apng at ${_png_src} is missing.")
    endif()
    set(PNG_SHARED OFF CACHE BOOL "" FORCE)
    set(PNG_STATIC ON CACHE BOOL "" FORCE)
    set(PNG_TESTS OFF CACHE BOOL "" FORCE)
    set(PNG_TOOLS OFF CACHE BOOL "" FORCE)
    set(PNG_FRAMEWORK OFF CACHE BOOL "" FORCE)
    set(PNG_HARDWARE_OPTIMIZATIONS ON CACHE BOOL "" FORCE)
    set(SKIP_INSTALL_ALL ON CACHE BOOL "" FORCE)
    add_subdirectory("${_png_src}" "${CMAKE_BINARY_DIR}/deps/libpng" EXCLUDE_FROM_ALL)
    target_compile_options(png_static PRIVATE /W0)
    add_library(JPEGView::png INTERFACE IMPORTED)
    target_link_libraries(JPEGView::png INTERFACE png_static JPEGView::zlib)
    target_include_directories(JPEGView::png SYSTEM INTERFACE
        "${_png_src}"
        "${CMAKE_BINARY_DIR}/deps/libpng"
    )
    message(STATUS "JPEGView: Building vendored static libpng-apng from ${_png_src}")
endif()

# ------------------------------------------------------------------------------
# 5. libjpeg-turbo (TurboJPEG)
# ------------------------------------------------------------------------------
include("${CMAKE_CURRENT_LIST_DIR}/deps/libjpeg_turbo.cmake")

# ------------------------------------------------------------------------------
# 6. libwebp (webp + webpdemux + sharpyuv)
# ------------------------------------------------------------------------------
find_package(WebP QUIET)
if(WebP_FOUND AND TARGET WebP::webp AND TARGET WebP::webpdemux)
    add_library(JPEGView::webp INTERFACE IMPORTED)
    target_link_libraries(JPEGView::webp INTERFACE WebP::webp WebP::webpdemux)
    message(STATUS "JPEGView: Using system libwebp")
else()
    set(_webp_src "${_THIRD_PARTY_DIR}/libwebp")
    if(NOT EXISTS "${_webp_src}/CMakeLists.txt")
        message(FATAL_ERROR "WebP not found via find_package and ${_webp_src} is missing.")
    endif()
    set(WEBP_BUILD_ANIM_UTILS OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_CWEBP OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_DWEBP OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_GIF2WEBP OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_IMG2WEBP OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_VWEBP OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_WEBPINFO OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_LIBWEBPMUX OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_WEBPMUX OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_EXTRAS OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_WEBP_JS OFF CACHE BOOL "" FORCE)
    add_subdirectory("${_webp_src}" "${CMAKE_BINARY_DIR}/deps/libwebp" EXCLUDE_FROM_ALL)
    # Upstream libwebp/cmake/cpu.cmake appends -mfpu=neon to *_neon.c under
    # clang-cl even on ARM64, where Clang rejects -mfpu=. Strip it on ARM64.
    if(JPEGVIEW_USING_CLANG_CL AND JPEGVIEW_TARGET_ARCH STREQUAL "ARM64")
        file(GLOB _webp_neon_srcs
            "${_webp_src}/sharpyuv/*_neon.c"
            "${_webp_src}/src/dsp/*_neon.c"
        )
        foreach(_f IN LISTS _webp_neon_srcs)
            get_source_file_property(_flags "${_f}" DIRECTORY "${_webp_src}" COMPILE_FLAGS)
            if(_flags)
                string(REPLACE "-mfpu=neon" "" _flags "${_flags}")
                set_source_files_properties("${_f}" DIRECTORY "${_webp_src}" PROPERTIES COMPILE_FLAGS "${_flags}")
            endif()
        endforeach()
    endif()
    add_library(JPEGView::webp INTERFACE IMPORTED)
    target_link_libraries(JPEGView::webp INTERFACE webp webpdemux)
    target_include_directories(JPEGView::webp SYSTEM INTERFACE "${_webp_src}/src")
    message(STATUS "JPEGView: Building vendored static libwebp from ${_webp_src}")
endif()

# ------------------------------------------------------------------------------
# 7. Little-CMS (lcms2)
# ------------------------------------------------------------------------------
include("${CMAKE_CURRENT_LIST_DIR}/deps/lcms2.cmake")

# ------------------------------------------------------------------------------
# 8. LibRaw
# ------------------------------------------------------------------------------
include("${CMAKE_CURRENT_LIST_DIR}/deps/libraw.cmake")

# ------------------------------------------------------------------------------
# 9. dav1d (AV1 decoder used by libavif and libheif)
# ------------------------------------------------------------------------------
include("${CMAKE_CURRENT_LIST_DIR}/deps/dav1d.cmake")

# ------------------------------------------------------------------------------
# 10 & 11. libde265 + libheif
# ------------------------------------------------------------------------------
include("${CMAKE_CURRENT_LIST_DIR}/deps/libheif.cmake")

# ------------------------------------------------------------------------------
# 12. libavif
# ------------------------------------------------------------------------------
find_package(libavif QUIET)
if(libavif_FOUND AND TARGET avif)
    add_library(JPEGView::avif INTERFACE IMPORTED)
    target_link_libraries(JPEGView::avif INTERFACE avif)
    message(STATUS "JPEGView: Using system libavif")
else()
    set(_avif_src "${_THIRD_PARTY_DIR}/libavif")
    if(NOT EXISTS "${_avif_src}/CMakeLists.txt")
        message(FATAL_ERROR "libavif not found via find_package and ${_avif_src} is missing.")
    endif()
    set(AVIF_CODEC_DAV1D SYSTEM CACHE STRING "" FORCE)
    set(AVIF_LIBYUV OFF CACHE STRING "" FORCE)
    set(AVIF_LIBSHARPYUV OFF CACHE STRING "" FORCE)
    set(AVIF_BUILD_APPS OFF CACHE BOOL "" FORCE)
    set(AVIF_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(AVIF_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(AVIF_ENABLE_GTEST OFF CACHE BOOL "" FORCE)
    add_subdirectory("${_avif_src}" "${CMAKE_BINARY_DIR}/deps/libavif" EXCLUDE_FROM_ALL)
    if(TARGET avif_obj)
        target_compile_options(avif_obj PRIVATE /W0)
    endif()
    add_library(JPEGView::avif INTERFACE IMPORTED)
    target_link_libraries(JPEGView::avif INTERFACE avif)
    target_include_directories(JPEGView::avif SYSTEM INTERFACE "${_avif_src}/include")
    message(STATUS "JPEGView: Building vendored static libavif from ${_avif_src}")
endif()

# ------------------------------------------------------------------------------
# 13. libjxl (encoder + decoder + threads)
# ------------------------------------------------------------------------------
find_package(libjxl QUIET)
if(libjxl_FOUND AND TARGET jxl::jxl AND TARGET jxl::jxl_threads)
    add_library(JPEGView::jxl INTERFACE IMPORTED)
    target_link_libraries(JPEGView::jxl INTERFACE jxl::jxl jxl::jxl_threads)
    message(STATUS "JPEGView: Using system libjxl")
else()
    set(_jxl_src "${_THIRD_PARTY_DIR}/libjxl")
    if(NOT EXISTS "${_jxl_src}/CMakeLists.txt")
        message(FATAL_ERROR "libjxl not found via find_package and ${_jxl_src} is missing.")
    endif()
    set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
    set(JPEGXL_STATIC ON CACHE BOOL "" FORCE)
    set(JPEGXL_ENABLE_TOOLS OFF CACHE BOOL "" FORCE)
    set(JPEGXL_ENABLE_MANPAGES OFF CACHE BOOL "" FORCE)
    set(JPEGXL_ENABLE_BENCHMARK OFF CACHE BOOL "" FORCE)
    set(JPEGXL_ENABLE_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(JPEGXL_ENABLE_JNI OFF CACHE BOOL "" FORCE)
    set(JPEGXL_ENABLE_SJPEG OFF CACHE BOOL "" FORCE)
    set(JPEGXL_ENABLE_OPENEXR OFF CACHE BOOL "" FORCE)
    set(JPEGXL_ENABLE_SKCMS ON CACHE BOOL "" FORCE)
    set(JPEGXL_ENABLE_VIEWERS OFF CACHE BOOL "" FORCE)
    set(JPEGXL_ENABLE_PLUGINS OFF CACHE BOOL "" FORCE)
    set(JPEGXL_ENABLE_DEVTOOLS OFF CACHE BOOL "" FORCE)
    set(JPEGXL_ENABLE_FUZZERS OFF CACHE BOOL "" FORCE)
    set(JPEGXL_ENABLE_DOXYGEN OFF CACHE BOOL "" FORCE)
    set(JPEGXL_ENABLE_TCMALLOC OFF CACHE BOOL "" FORCE)
    set(JPEGXL_ENABLE_JPEGLI OFF CACHE BOOL "" FORCE)
    set(JPEGXL_ENABLE_JPEGLI_LIBJPEG OFF CACHE BOOL "" FORCE)
    set(JPEGXL_BUNDLE_LIBPNG OFF CACHE BOOL "" FORCE)
    set(JPEGXL_ENABLE_TRANSCODE_JPEG ON CACHE BOOL "" FORCE)
    set(JPEGXL_ENABLE_BOXES ON CACHE BOOL "" FORCE)
    add_subdirectory("${_jxl_src}" "${CMAKE_BINARY_DIR}/deps/libjxl" EXCLUDE_FROM_ALL)
    add_library(JPEGView::jxl INTERFACE IMPORTED)
    if(TARGET jxl-static)
        set(_jxl_target jxl-static)
    else()
        set(_jxl_target jxl)
    endif()
    if(TARGET jxl_threads-static)
        set(_jxl_threads_target jxl_threads-static)
    else()
        set(_jxl_threads_target jxl_threads)
    endif()
    target_link_libraries(JPEGView::jxl INTERFACE ${_jxl_target} ${_jxl_threads_target})
    target_include_directories(JPEGView::jxl SYSTEM INTERFACE
        "${_jxl_src}/lib/include"
        "${CMAKE_BINARY_DIR}/deps/libjxl/lib/include"
    )
    message(STATUS "JPEGView: Building vendored static libjxl from ${_jxl_src}")
endif()

# ------------------------------------------------------------------------------
# 14. lunasvg (+ bundled plutovg)
# ------------------------------------------------------------------------------
include("${CMAKE_CURRENT_LIST_DIR}/deps/lunasvg.cmake")

# ------------------------------------------------------------------------------
# 15. OpenJPEG (JPEG 2000 decoder)
# ------------------------------------------------------------------------------
include("${CMAKE_CURRENT_LIST_DIR}/deps/openjpeg.cmake")

# ------------------------------------------------------------------------------
# 16. ic-metrics (SSIMULACRA2 perceptual quality metric)
# ------------------------------------------------------------------------------
include("${CMAKE_CURRENT_LIST_DIR}/deps/ic_metrics.cmake")

# Restore BUILD_SHARED_LIBS
set(BUILD_SHARED_LIBS "${_SAVED_BUILD_SHARED_LIBS}" CACHE BOOL "" FORCE)
