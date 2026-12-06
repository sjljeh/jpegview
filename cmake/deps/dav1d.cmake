# dav1d dependency resolution:
# 1. Try find_package(dav1d) or existing DAV1D_INCLUDE_DIR / DAV1D_LIBRARY
# 2. Fall back to building static dav1d via Meson + Ninja from
#    extras/third_party/libheif/dav1d into ${CMAKE_BINARY_DIR}/deps/dav1d-install

if(NOT JPEGVIEW_VENDORED_DAV1D)
    find_package(dav1d QUIET)
    if(TARGET dav1d::dav1d)
        message(STATUS "JPEGView: Using system dav1d")
        return()
    endif()

    find_path(_sys_dav1d_inc NAMES dav1d/dav1d.h)
    find_library(_sys_dav1d_lib NAMES dav1d libdav1d)
    if(_sys_dav1d_inc AND _sys_dav1d_lib)
        set(DAV1D_INCLUDE_DIR "${_sys_dav1d_inc}" CACHE PATH "" FORCE)
        set(DAV1D_LIBRARY "${_sys_dav1d_lib}" CACHE FILEPATH "" FORCE)
        set(DAV1D_LIBRARIES "${_sys_dav1d_lib}" CACHE STRING "" FORCE)
        add_library(dav1d::dav1d UNKNOWN IMPORTED GLOBAL)
        set_target_properties(dav1d::dav1d PROPERTIES
            IMPORTED_LOCATION "${_sys_dav1d_lib}"
            INTERFACE_INCLUDE_DIRECTORIES "${_sys_dav1d_inc}"
        )
        message(STATUS "JPEGView: Using system dav1d (${_sys_dav1d_lib})")
        return()
    endif()
endif()
set(JPEGVIEW_VENDORED_DAV1D TRUE CACHE INTERNAL "")

set(_dav1d_src "${CMAKE_SOURCE_DIR}/extras/third_party/libheif/dav1d")
if(NOT EXISTS "${_dav1d_src}/meson.build")
    message(FATAL_ERROR "dav1d not found via find_package and ${_dav1d_src} is missing (run git submodule update --init --recursive)")
endif()

set(_dav1d_build "${CMAKE_BINARY_DIR}/deps/dav1d-build")
set(_dav1d_install "${CMAKE_BINARY_DIR}/deps/dav1d-install")
set(_dav1d_lib_a "${_dav1d_install}/lib/libdav1d.a")
set(_dav1d_lib_lib "${_dav1d_install}/lib/dav1d.lib")

if(NOT EXISTS "${_dav1d_lib_a}" AND NOT EXISTS "${_dav1d_lib_lib}")
    find_program(_meson_exe meson REQUIRED)
    find_program(_ninja_exe ninja REQUIRED)

    if(CMAKE_BUILD_TYPE STREQUAL "Debug")
        set(_dav1d_buildtype "debug")
        set(_dav1d_vscrt "mtd")
    else()
        set(_dav1d_buildtype "release")
        set(_dav1d_vscrt "mt")
    endif()

    # Check whether NASM is available for dav1d x86/x64 assembly.
    # On ARM/ARM64 MSVC builds, disable assembly (no gas-preprocessor).
    if(JPEGVIEW_TARGET_ARCH MATCHES "^(AMD64|X86)$")
        find_program(_nasm_exe nasm)
        if(_nasm_exe)
            set(_dav1d_asm "true")
        else()
            set(_dav1d_asm "false")
        endif()
    else()
        set(_dav1d_asm "false")
    endif()

    set(_dav1d_cross_args)
    string(TOUPPER "${CMAKE_HOST_SYSTEM_PROCESSOR}" _host_arch)
    if(_host_arch MATCHES "^(X64|AMD64|X86_64)$")
        set(_host_arch "AMD64")
    elseif(_host_arch MATCHES "^(ARM64|AARCH64)$")
        set(_host_arch "ARM64")
    endif()
    if(NOT JPEGVIEW_TARGET_ARCH STREQUAL "${_host_arch}")
        if(JPEGVIEW_TARGET_ARCH STREQUAL "ARM64")
            set(_meson_cpu_family "aarch64")
            set(_meson_cpu "aarch64")
        elseif(JPEGVIEW_TARGET_ARCH STREQUAL "ARM")
            set(_meson_cpu_family "arm")
            set(_meson_cpu "armv7")
        elseif(JPEGVIEW_TARGET_ARCH STREQUAL "X86")
            set(_meson_cpu_family "x86")
            set(_meson_cpu "i686")
        else()
            set(_meson_cpu_family "x86_64")
            set(_meson_cpu "x86_64")
        endif()
        set(_dav1d_cross_file "${CMAKE_BINARY_DIR}/deps/dav1d-cross.txt")
        if(CMAKE_C_COMPILER_TARGET)
            set(_meson_c_entry "['${CMAKE_C_COMPILER}', '--target=${CMAKE_C_COMPILER_TARGET}']")
        else()
            set(_meson_c_entry "'${CMAKE_C_COMPILER}'")
        endif()
        if(CMAKE_CXX_COMPILER_TARGET)
            set(_meson_cpp_entry "['${CMAKE_CXX_COMPILER}', '--target=${CMAKE_CXX_COMPILER_TARGET}']")
        else()
            set(_meson_cpp_entry "'${CMAKE_CXX_COMPILER}'")
        endif()
        set(_meson_extra_bins "")
        if(CMAKE_AR)
            string(APPEND _meson_extra_bins "ar = '${CMAKE_AR}'\n")
        endif()
        if(CMAKE_LINKER MATCHES "lld-link")
            string(APPEND _meson_extra_bins "c_ld = 'lld-link'\n")
            string(APPEND _meson_extra_bins "cpp_ld = 'lld-link'\n")
        endif()
        file(WRITE "${_dav1d_cross_file}"
            "[binaries]\n"
            "c = ${_meson_c_entry}\n"
            "cpp = ${_meson_cpp_entry}\n"
            "${_meson_extra_bins}"
            "\n"
            "[host_machine]\n"
            "system = 'windows'\n"
            "cpu_family = '${_meson_cpu_family}'\n"
            "cpu = '${_meson_cpu}'\n"
            "endian = 'little'\n"
        )
        list(APPEND _dav1d_cross_args --cross-file "${_dav1d_cross_file}")
    endif()

    message(STATUS "JPEGView: Building vendored static dav1d via Meson (${JPEGVIEW_TARGET_ARCH}, ${_dav1d_buildtype}, ${_dav1d_vscrt}, asm=${_dav1d_asm})...")
    file(REMOVE_RECURSE "${_dav1d_build}")
    if(_dav1d_cross_args)
        execute_process(
            COMMAND "${_meson_exe}" setup "${_dav1d_build}" "${_dav1d_src}"
                ${_dav1d_cross_args}
                --prefix "${_dav1d_install}"
                --libdir lib
                --default-library=static
                --buildtype=${_dav1d_buildtype}
                -Db_vscrt=${_dav1d_vscrt}
                -Denable_asm=${_dav1d_asm}
                -Denable_tools=false
                -Denable_tests=false
                -Denable_examples=false
                -Denable_docs=false
            RESULT_VARIABLE _dav1d_cfg_rc
        )
    else()
        execute_process(
            COMMAND "${CMAKE_COMMAND}" -E env
                "CC=${CMAKE_C_COMPILER}"
                "CXX=${CMAKE_CXX_COMPILER}"
                "${_meson_exe}" setup "${_dav1d_build}" "${_dav1d_src}"
                --prefix "${_dav1d_install}"
                --libdir lib
                --default-library=static
                --buildtype=${_dav1d_buildtype}
                -Db_vscrt=${_dav1d_vscrt}
                -Denable_asm=${_dav1d_asm}
                -Denable_tools=false
                -Denable_tests=false
                -Denable_examples=false
                -Denable_docs=false
            RESULT_VARIABLE _dav1d_cfg_rc
        )
    endif()
    if(NOT _dav1d_cfg_rc EQUAL 0)
        message(FATAL_ERROR "Failed to configure dav1d with Meson (exit ${_dav1d_cfg_rc})")
    endif()

    execute_process(
        COMMAND "${_ninja_exe}" -C "${_dav1d_build}" install
        RESULT_VARIABLE _dav1d_bld_rc
    )
    if(NOT _dav1d_bld_rc EQUAL 0)
        message(FATAL_ERROR "Failed to build/install dav1d with Ninja (exit ${_dav1d_bld_rc})")
    endif()
endif()

if(EXISTS "${_dav1d_lib_lib}")
    set(_dav1d_lib "${_dav1d_lib_lib}")
elseif(EXISTS "${_dav1d_lib_a}")
    set(_dav1d_lib "${_dav1d_lib_a}")
else()
    message(FATAL_ERROR "dav1d build succeeded but neither ${_dav1d_lib_lib} nor ${_dav1d_lib_a} was produced")
endif()

set(DAV1D_INCLUDE_DIR "${_dav1d_install}/include" CACHE PATH "" FORCE)
set(DAV1D_LIBRARY "${_dav1d_lib}" CACHE FILEPATH "" FORCE)
unset(DAV1D_FOUND CACHE)
unset(DAV1D_LIBRARIES CACHE)
unset(DAV1D_INCLUDE_DIRS CACHE)

add_library(dav1d::dav1d STATIC IMPORTED GLOBAL)
set_target_properties(dav1d::dav1d PROPERTIES
    IMPORTED_LOCATION "${_dav1d_lib}"
    INTERFACE_INCLUDE_DIRECTORIES "${_dav1d_install}/include"
)
message(STATUS "JPEGView: Using vendored static dav1d (${_dav1d_lib})")
