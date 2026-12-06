# libjpeg-turbo (TurboJPEG) dependency resolution:
# 1. Try find_package(libjpeg-turbo)
# 2. Fall back to ExternalProject_Add from extras/third_party/libjpeg-turbo
#    (upstream libjpeg-turbo explicitly forbids add_subdirectory()).

find_package(libjpeg-turbo QUIET)
if(libjpeg-turbo_FOUND AND (TARGET libjpeg-turbo::turbojpeg-static OR TARGET libjpeg-turbo::turbojpeg))
    add_library(JPEGView::turbojpeg INTERFACE IMPORTED)
    if(TARGET libjpeg-turbo::turbojpeg-static)
        target_link_libraries(JPEGView::turbojpeg INTERFACE libjpeg-turbo::turbojpeg-static)
    else()
        target_link_libraries(JPEGView::turbojpeg INTERFACE libjpeg-turbo::turbojpeg)
    endif()
    message(STATUS "JPEGView: Using system libjpeg-turbo")
    return()
endif()

set(_ljt_src "${CMAKE_SOURCE_DIR}/extras/third_party/libjpeg-turbo")
if(NOT EXISTS "${_ljt_src}/CMakeLists.txt")
    message(FATAL_ERROR "libjpeg-turbo not found via find_package and ${_ljt_src} is missing.")
endif()

include(ExternalProject)

set(_ljt_prefix "${CMAKE_BINARY_DIR}/deps/libjpeg-turbo")
set(_ljt_install "${_ljt_prefix}/install")
set(_ljt_lib "${_ljt_install}/lib/turbojpeg-static.lib")
set(_ljt_inc "${_ljt_install}/include")
file(MAKE_DIRECTORY "${_ljt_inc}")

if(JPEGVIEW_TARGET_ARCH MATCHES "^(AMD64|X86)$")
    find_program(_nasm_exe nasm)
    if(_nasm_exe)
        set(_ljt_simd ON)
    else()
        set(_ljt_simd OFF)
    endif()
elseif(JPEGVIEW_TARGET_ARCH STREQUAL "ARM64")
    set(_ljt_simd ON)
else()
    # MSVC ARM32 does not support GCC-style -mfpu=neon / vector indexing
    set(_ljt_simd OFF)
endif()

set(_ljt_deps)
if(TARGET zlibstatic)
    list(APPEND _ljt_deps zlibstatic)
    set(_ljt_zlib_inc "${CMAKE_SOURCE_DIR}/extras/third_party/libpng-apng.src-patch/zlib")
    set(_ljt_zlib_bin "${CMAKE_BINARY_DIR}/deps/zlib")
    set(_ljt_zlib_lib "$<TARGET_FILE:zlibstatic>")
    set(_ljt_c_flags "/I\"${_ljt_zlib_inc}\" /I\"${_ljt_zlib_bin}\"")
else()
    set(_ljt_zlib_inc "${ZLIB_INCLUDE_DIRS}")
    set(_ljt_zlib_lib "${ZLIB_LIBRARIES}")
    set(_ljt_c_flags "")
endif()

set(_ljt_cmake_args
    "-DCMAKE_SYSTEM_NAME=${CMAKE_SYSTEM_NAME}"
    "-DCMAKE_SYSTEM_PROCESSOR=${JPEGVIEW_TARGET_ARCH}"
    "-DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}"
    "-DCMAKE_INSTALL_PREFIX=${_ljt_install}"
    "-DCMAKE_INSTALL_LIBDIR=lib"
    "-DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}"
    "-DCMAKE_MSVC_RUNTIME_LIBRARY=${CMAKE_MSVC_RUNTIME_LIBRARY}"
    "-DENABLE_SHARED=OFF"
    "-DENABLE_STATIC=ON"
    "-DWITH_TURBOJPEG=ON"
    "-DWITH_TOOLS=OFF"
    "-DWITH_TESTS=OFF"
    "-DWITH_JAVA=OFF"
    "-DWITH_CRT_DLL=OFF"
    "-DWITH_SYSTEM_ZLIB=ON"
    "-DZLIB_INCLUDE_DIR=${_ljt_zlib_inc}"
    "-DZLIB_LIBRARY=${_ljt_zlib_lib}"
    "-DWITH_SIMD=${_ljt_simd}"
)
if(_ljt_c_flags)
    list(APPEND _ljt_cmake_args "-DCMAKE_C_FLAGS=${_ljt_c_flags}")
endif()
if(CMAKE_C_COMPILER_TARGET)
    list(APPEND _ljt_cmake_args "-DCMAKE_C_COMPILER_TARGET=${CMAKE_C_COMPILER_TARGET}")
endif()
if(CMAKE_LINKER)
    list(APPEND _ljt_cmake_args "-DCMAKE_LINKER=${CMAKE_LINKER}")
endif()
if(CMAKE_AR)
    list(APPEND _ljt_cmake_args "-DCMAKE_AR=${CMAKE_AR}")
endif()
if(CMAKE_RC_COMPILER)
    list(APPEND _ljt_cmake_args "-DCMAKE_RC_COMPILER=${CMAKE_RC_COMPILER}")
endif()

ExternalProject_Add(libjpeg_turbo_ext
    DEPENDS ${_ljt_deps}
    SOURCE_DIR "${_ljt_src}"
    BINARY_DIR "${_ljt_prefix}/build"
    INSTALL_DIR "${_ljt_install}"
    CMAKE_GENERATOR "${CMAKE_GENERATOR}"
    CMAKE_ARGS ${_ljt_cmake_args}
    BUILD_BYPRODUCTS "${_ljt_lib}"
    EXCLUDE_FROM_ALL TRUE
)

add_library(JPEGView::turbojpeg STATIC IMPORTED GLOBAL)
set_target_properties(JPEGView::turbojpeg PROPERTIES
    IMPORTED_LOCATION "${_ljt_lib}"
    INTERFACE_INCLUDE_DIRECTORIES "${_ljt_inc}"
)
add_dependencies(JPEGView::turbojpeg libjpeg_turbo_ext)
message(STATUS "JPEGView: Building vendored static libjpeg-turbo via ExternalProject from ${_ljt_src}")
