# libheif (+ libde265 HEVC decoder) dependency resolution:
# 1. Try find_package(libheif)
# 2. Fall back to ExternalProject_Add for static libde265 and static libheif
#    (libheif's install(EXPORT libheif-config) does not support in-tree static
#    dependencies via add_subdirectory()).

find_package(libheif QUIET)
if(libheif_FOUND AND TARGET heif)
    add_library(JPEGView::heif INTERFACE IMPORTED)
    target_link_libraries(JPEGView::heif INTERFACE heif)
    message(STATUS "JPEGView: Using system libheif")
    return()
endif()

set(_de265_src "${CMAKE_SOURCE_DIR}/extras/third_party/libheif/libde265")
set(_heif_src "${CMAKE_SOURCE_DIR}/extras/third_party/libheif/libheif")
if(NOT EXISTS "${_de265_src}/CMakeLists.txt" OR NOT EXISTS "${_heif_src}/CMakeLists.txt")
    message(FATAL_ERROR "libheif not found via find_package and vendored libde265/libheif submodules are missing.")
endif()

include(ExternalProject)

# 1) Build static libde265 via ExternalProject
set(_de265_prefix "${CMAKE_BINARY_DIR}/deps/libde265")
set(_de265_install "${_de265_prefix}/install")
set(_de265_lib "${_de265_install}/lib/libde265.lib")
set(_de265_inc "${_de265_install}/include")
file(MAKE_DIRECTORY "${_de265_inc}")

set(_de265_cmake_args
    "-DCMAKE_SYSTEM_NAME=${CMAKE_SYSTEM_NAME}"
    "-DCMAKE_SYSTEM_PROCESSOR=${JPEGVIEW_TARGET_ARCH}"
    "-DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}"
    "-DCMAKE_INSTALL_PREFIX=${_de265_install}"
    "-DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}"
    "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
    "-DCMAKE_MSVC_RUNTIME_LIBRARY=${CMAKE_MSVC_RUNTIME_LIBRARY}"
    "-DBUILD_SHARED_LIBS=OFF"
    "-DENABLE_SDL=OFF"
    "-DENABLE_DECODER=OFF"
    "-DENABLE_ENCODER=OFF"
)
if(JPEGVIEW_TARGET_ARCH STREQUAL "ARM")
    list(APPEND _de265_cmake_args "-DENABLE_SIMD=OFF")
endif()
if(JPEGVIEW_USING_CLANG_CL)
    if(JPEGVIEW_TARGET_ARCH MATCHES "^(AMD64|X86)$")
        list(APPEND _de265_cmake_args
            "-DCMAKE_C_FLAGS=-msse4.1 -Wno-everything"
            "-DCMAKE_CXX_FLAGS=/EHsc -msse4.1 -Wno-everything"
        )
    else()
        list(APPEND _de265_cmake_args
            "-DCMAKE_C_FLAGS=-Wno-everything"
            "-DCMAKE_CXX_FLAGS=/EHsc -Wno-everything"
        )
    endif()
else()
    list(APPEND _de265_cmake_args
        "-DCMAKE_C_FLAGS=/W0"
        "-DCMAKE_CXX_FLAGS=/EHsc /W0"
    )
endif()
if(CMAKE_C_COMPILER_TARGET)
    list(APPEND _de265_cmake_args "-DCMAKE_C_COMPILER_TARGET=${CMAKE_C_COMPILER_TARGET}")
endif()
if(CMAKE_CXX_COMPILER_TARGET)
    list(APPEND _de265_cmake_args "-DCMAKE_CXX_COMPILER_TARGET=${CMAKE_CXX_COMPILER_TARGET}")
endif()
if(CMAKE_LINKER)
    list(APPEND _de265_cmake_args "-DCMAKE_LINKER=${CMAKE_LINKER}")
endif()
if(CMAKE_AR)
    list(APPEND _de265_cmake_args "-DCMAKE_AR=${CMAKE_AR}")
endif()
if(CMAKE_RC_COMPILER)
    list(APPEND _de265_cmake_args "-DCMAKE_RC_COMPILER=${CMAKE_RC_COMPILER}")
endif()

ExternalProject_Add(libde265_ext
    SOURCE_DIR "${_de265_src}"
    BINARY_DIR "${_de265_prefix}/build"
    INSTALL_DIR "${_de265_install}"
    CMAKE_GENERATOR "${CMAKE_GENERATOR}"
    CMAKE_ARGS ${_de265_cmake_args}
    BUILD_BYPRODUCTS "${_de265_lib}"
    EXCLUDE_FROM_ALL TRUE
)

# 2) Build static libheif via ExternalProject (built-in libde265 + dav1d)
set(_heif_prefix "${CMAKE_BINARY_DIR}/deps/libheif")
set(_heif_install "${_heif_prefix}/install")
set(_heif_lib "${_heif_install}/lib/heif.lib")
set(_heif_inc "${_heif_install}/include")
file(MAKE_DIRECTORY "${_heif_inc}")

set(_heif_cmake_args
    "-DCMAKE_SYSTEM_NAME=${CMAKE_SYSTEM_NAME}"
    "-DCMAKE_SYSTEM_PROCESSOR=${JPEGVIEW_TARGET_ARCH}"
    "-DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}"
    "-DCMAKE_INSTALL_PREFIX=${_heif_install}"
    "-DCMAKE_INSTALL_LIBDIR=lib"
    "-DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}"
    "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
    "-DCMAKE_MSVC_RUNTIME_LIBRARY=${CMAKE_MSVC_RUNTIME_LIBRARY}"
    "-DBUILD_SHARED_LIBS=OFF"
    "-DBUILD_TESTING=OFF"
    "-DWITH_EXAMPLES=OFF"
    "-DWITH_GDK_PIXBUF=OFF"
    "-DENABLE_PLUGIN_LOADING=OFF"
    "-DWITH_LIBDE265=ON"
    "-DWITH_LIBDE265_PLUGIN=OFF"
    "-DLIBDE265_INCLUDE_DIR=${_de265_inc}"
    "-DLIBDE265_LIBRARY=${_de265_lib}"
    "-DWITH_DAV1D=ON"
    "-DWITH_DAV1D_PLUGIN=OFF"
    "-DDAV1D_INCLUDE_DIR=${DAV1D_INCLUDE_DIR}"
    "-DDAV1D_LIBRARY=${DAV1D_LIBRARY}"
    "-DWITH_AOM_DECODER=OFF"
    "-DWITH_AOM_ENCODER=OFF"
    "-DWITH_X265=OFF"
    "-DWITH_X264=OFF"
    "-DWITH_OpenH264_DECODER=OFF"
    "-DWITH_KVAZAAR=OFF"
    "-DWITH_RAV1E=OFF"
    "-DWITH_SvtEnc=OFF"
    "-DWITH_JPEG_DECODER=OFF"
    "-DWITH_JPEG_ENCODER=OFF"
    "-DWITH_OpenJPEG_DECODER=OFF"
    "-DWITH_OpenJPEG_ENCODER=OFF"
    "-DWITH_FFMPEG_DECODER=OFF"
    "-DWITH_LIBSHARPYUV=OFF"
    "-DWITH_UNCOMPRESSED_CODEC=OFF"
    "-DWITH_HEADER_COMPRESSION=OFF"
    "-DBUILD_DOCUMENTATION=OFF"
    "-DCMAKE_CXX_FLAGS=/EHsc /DLIBDE265_STATIC_BUILD /W0"
    "-DCMAKE_C_FLAGS=/DLIBDE265_STATIC_BUILD /W0"
)
if(CMAKE_C_COMPILER_TARGET)
    list(APPEND _heif_cmake_args "-DCMAKE_C_COMPILER_TARGET=${CMAKE_C_COMPILER_TARGET}")
endif()
if(CMAKE_CXX_COMPILER_TARGET)
    list(APPEND _heif_cmake_args "-DCMAKE_CXX_COMPILER_TARGET=${CMAKE_CXX_COMPILER_TARGET}")
endif()
if(CMAKE_LINKER)
    list(APPEND _heif_cmake_args "-DCMAKE_LINKER=${CMAKE_LINKER}")
endif()
if(CMAKE_AR)
    list(APPEND _heif_cmake_args "-DCMAKE_AR=${CMAKE_AR}")
endif()
if(CMAKE_RC_COMPILER)
    list(APPEND _heif_cmake_args "-DCMAKE_RC_COMPILER=${CMAKE_RC_COMPILER}")
endif()

ExternalProject_Add(libheif_ext
    DEPENDS libde265_ext
    SOURCE_DIR "${_heif_src}"
    BINARY_DIR "${_heif_prefix}/build"
    INSTALL_DIR "${_heif_install}"
    CMAKE_GENERATOR "${CMAKE_GENERATOR}"
    CMAKE_ARGS ${_heif_cmake_args}
    BUILD_BYPRODUCTS "${_heif_lib}"
    EXCLUDE_FROM_ALL TRUE
)

add_library(JPEGView::de265 STATIC IMPORTED GLOBAL)
set_target_properties(JPEGView::de265 PROPERTIES
    IMPORTED_LOCATION "${_de265_lib}"
)
add_dependencies(JPEGView::de265 libde265_ext)

add_library(JPEGView::heif STATIC IMPORTED GLOBAL)
set_target_properties(JPEGView::heif PROPERTIES
    IMPORTED_LOCATION "${_heif_lib}"
    INTERFACE_INCLUDE_DIRECTORIES "${_heif_inc}"
    INTERFACE_COMPILE_DEFINITIONS "LIBHEIF_STATIC_BUILD"
)
target_link_libraries(JPEGView::heif INTERFACE JPEGView::de265 dav1d::dav1d)
add_dependencies(JPEGView::heif libheif_ext)

message(STATUS "JPEGView: Building vendored static libde265 + libheif via ExternalProject")
