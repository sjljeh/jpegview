cmake_minimum_required(VERSION 3.21)

project(JPEGView LANGUAGES C CXX)

if(NOT WIN32)
    message(FATAL_ERROR "JPEGView is a Windows application (Win32/WTL).")
endif()

# Detect actual target architecture (supports native builds, VS -A ARM/ARM64,
# MSVC vcvars cross-builds, and clang-cl --target= cross-builds).
if(CMAKE_C_COMPILER_ARCHITECTURE_ID)
    string(TOUPPER "${CMAKE_C_COMPILER_ARCHITECTURE_ID}" _raw_arch)
elseif(CMAKE_C_COMPILER_TARGET)
    string(TOUPPER "${CMAKE_C_COMPILER_TARGET}" _raw_arch)
elseif(CMAKE_GENERATOR_PLATFORM)
    string(TOUPPER "${CMAKE_GENERATOR_PLATFORM}" _raw_arch)
else()
    string(TOUPPER "${CMAKE_SYSTEM_PROCESSOR}" _raw_arch)
endif()
if(_raw_arch MATCHES "^(ARM64|AARCH64)")
    set(JPEGVIEW_TARGET_ARCH "ARM64")
elseif(_raw_arch MATCHES "^(ARM|THUMBV7)")
    set(JPEGVIEW_TARGET_ARCH "ARM")
elseif(_raw_arch MATCHES "^(X64|AMD64|X86_64)")
    set(JPEGVIEW_TARGET_ARCH "AMD64")
elseif(_raw_arch MATCHES "^(X86|WIN32|I[3-6]86)")
    set(JPEGVIEW_TARGET_ARCH "X86")
else()
    set(JPEGVIEW_TARGET_ARCH "${_raw_arch}")
endif()
# Normalize CMAKE_SYSTEM_PROCESSOR when cross-compiling via vcvars without
# explicitly passing -DCMAKE_SYSTEM_PROCESSOR so vendored subdirectories
# detect the target CPU instead of the x64 host.
if(NOT CMAKE_SYSTEM_PROCESSOR STREQUAL "${JPEGVIEW_TARGET_ARCH}")
    set(CMAKE_SYSTEM_PROCESSOR "${JPEGVIEW_TARGET_ARCH}")
endif()
message(STATUS "JPEGView: Target architecture = ${JPEGVIEW_TARGET_ARCH}")

# Ensure CMAKE_MSVC_RUNTIME_LIBRARY applies consistently to all targets and
# vendored subdirectories (static CRT /MT or /MTd).
cmake_policy(SET CMP0091 NEW)
if(NOT DEFINED CMAKE_MSVC_RUNTIME_LIBRARY)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# Support MSVC (cl.exe + link.exe) and LLVM clang-cl + lld-link.
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    if(NOT CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC")
        message(FATAL_ERROR "LLVM builds must use clang-cl (MSVC-compatible driver).")
    endif()
    set(JPEGVIEW_USING_CLANG_CL TRUE)
    set(JPEGVIEW_USING_MSVC_LIKE TRUE)
elseif(MSVC)
    set(JPEGVIEW_USING_CLANG_CL FALSE)
    set(JPEGVIEW_USING_MSVC_LIKE TRUE)
else()
    message(FATAL_ERROR "JPEGView requires MSVC or LLVM clang-cl on Windows.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Place built binaries in a consistent layout for both single- and multi-config
# generators.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

set(JPEGVIEW_SRC_DIR "${CMAKE_SOURCE_DIR}/src/JPEGView")
set(WICLOADER_SRC_DIR "${CMAKE_SOURCE_DIR}/src/WICLoader")

option(JPEGVIEW_USE_HANDWRITTEN_SIMD "Use legacy handwritten SSE/AVX2 intrinsic compute kernels" OFF)

# ==============================================================================
# Third-party dependencies (find_package first, vendored/submodule fallback)
# ==============================================================================
include("${CMAKE_SOURCE_DIR}/cmake/Dependencies.cmake")

# Strip default /W3 and /EHsc from CMAKE_CXX_FLAGS for our own targets so
# /W4 /WX and /EHa do not emit D9025 override warnings on MSVC.
string(REGEX REPLACE "/W[0-4]" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
string(REGEX REPLACE "/EH[a-z]+" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")

# ==============================================================================
# WICLoader.dll
# ==============================================================================
add_library(WICLoader SHARED
    "${WICLOADER_SRC_DIR}/dllmain.cpp"
    "${WICLOADER_SRC_DIR}/WICLoader.cpp"
)

target_compile_definitions(WICLoader PRIVATE
    WIN32
    _WINDOWS
    _USRDLL
    WICLOADER_EXPORTS
    UNICODE
    _UNICODE
)

target_compile_options(WICLoader PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:/W4>
    $<$<COMPILE_LANGUAGE:CXX>:/WX>
    $<$<COMPILE_LANGUAGE:CXX>:/EHsc>
    $<$<COMPILE_LANGUAGE:CXX>:/GR>
)

target_link_libraries(WICLoader PRIVATE
    windowscodecs
    ole32
)

target_precompile_headers(WICLoader PRIVATE "${WICLOADER_SRC_DIR}/stdafx.h")

# ==============================================================================
# JPEGView.exe
# ==============================================================================
set(JPEGVIEW_SOURCES
    "${JPEGVIEW_SRC_DIR}/AboutDlg.cpp"
    "${JPEGVIEW_SRC_DIR}/AnimationPanel.cpp"
    "${JPEGVIEW_SRC_DIR}/AnimationPanelCtl.cpp"
    "${JPEGVIEW_SRC_DIR}/ApplyFilterAVX.cpp"
    "${JPEGVIEW_SRC_DIR}/AVIFWrapper.cpp"
    "${JPEGVIEW_SRC_DIR}/BasicProcessing.cpp"
    "${JPEGVIEW_SRC_DIR}/BatchCopyDlg.cpp"
    "${JPEGVIEW_SRC_DIR}/Clipboard.cpp"
    "${JPEGVIEW_SRC_DIR}/CropCtl.cpp"
    "${JPEGVIEW_SRC_DIR}/CropSizeDlg.cpp"
    "${JPEGVIEW_SRC_DIR}/DarkMode.cpp"
    "${JPEGVIEW_SRC_DIR}/dcraw_mod.cpp"
    "${JPEGVIEW_SRC_DIR}/DesktopWallpaper.cpp"
    "${JPEGVIEW_SRC_DIR}/DirectoryWatcher.cpp"
    "${JPEGVIEW_SRC_DIR}/EXIFDisplay.cpp"
    "${JPEGVIEW_SRC_DIR}/EXIFDisplayCtl.cpp"
    "${JPEGVIEW_SRC_DIR}/EXIFHelpers.cpp"
    "${JPEGVIEW_SRC_DIR}/EXIFReader.cpp"
    "${JPEGVIEW_SRC_DIR}/ExportEstimator.cpp"
    "${JPEGVIEW_SRC_DIR}/ExportWizardPanel.cpp"
    "${JPEGVIEW_SRC_DIR}/ExportWizardPanelCtl.cpp"
    "${JPEGVIEW_SRC_DIR}/FileExtensionsDlg.cpp"
    "${JPEGVIEW_SRC_DIR}/FileExtensionsRegistry.cpp"
    "${JPEGVIEW_SRC_DIR}/FileList.cpp"
    "${JPEGVIEW_SRC_DIR}/FileOpenDialog.cpp"
    "${JPEGVIEW_SRC_DIR}/GUIControls.cpp"
    "${JPEGVIEW_SRC_DIR}/HashCompareLPCWSTR.cpp"
    "${JPEGVIEW_SRC_DIR}/HEIFWrapper.cpp"
    "${JPEGVIEW_SRC_DIR}/HelpDisplay.cpp"
    "${JPEGVIEW_SRC_DIR}/HelpDisplayCtl.cpp"
    "${JPEGVIEW_SRC_DIR}/HelpDlg.cpp"
    "${JPEGVIEW_SRC_DIR}/Helpers.cpp"
    "${JPEGVIEW_SRC_DIR}/HelpersGUI.cpp"
    "${JPEGVIEW_SRC_DIR}/HistogramCorr.cpp"
    "${JPEGVIEW_SRC_DIR}/ICCProfileTransform.cpp"
    "${JPEGVIEW_SRC_DIR}/ImageLoadThread.cpp"
    "${JPEGVIEW_SRC_DIR}/ImageProcessingPanel.cpp"
    "${JPEGVIEW_SRC_DIR}/ImageProcPanelCtl.cpp"
    "${JPEGVIEW_SRC_DIR}/InfoButtonPanel.cpp"
    "${JPEGVIEW_SRC_DIR}/InfoButtonPanelCtl.cpp"
    "${JPEGVIEW_SRC_DIR}/JP2Wrapper.cpp"
    "${JPEGVIEW_SRC_DIR}/JPEGImage.cpp"
    "${JPEGVIEW_SRC_DIR}/JPEGLosslessTransform.cpp"
    "${JPEGVIEW_SRC_DIR}/JPEGProvider.cpp"
    "${JPEGVIEW_SRC_DIR}/JPEGView.cpp"
    "${JPEGVIEW_SRC_DIR}/JXLHEIFLosslessTransform.cpp"
    "${JPEGVIEW_SRC_DIR}/JXLWrapper.cpp"
    "${JPEGVIEW_SRC_DIR}/KeyMap.cpp"
    "${JPEGVIEW_SRC_DIR}/LocalDensityCorr.cpp"
    "${JPEGVIEW_SRC_DIR}/MainDlg.cpp"
    "${JPEGVIEW_SRC_DIR}/ManageOpenWithDlg.cpp"
    "${JPEGVIEW_SRC_DIR}/MultiMonitorSupport.cpp"
    "${JPEGVIEW_SRC_DIR}/NavigationPanel.cpp"
    "${JPEGVIEW_SRC_DIR}/NavigationPanelCtl.cpp"
    "${JPEGVIEW_SRC_DIR}/NLS.cpp"
    "${JPEGVIEW_SRC_DIR}/PaintMemDCMgr.cpp"
    "${JPEGVIEW_SRC_DIR}/Panel.cpp"
    "${JPEGVIEW_SRC_DIR}/PanelController.cpp"
    "${JPEGVIEW_SRC_DIR}/PanelMgr.cpp"
    "${JPEGVIEW_SRC_DIR}/ParameterDB.cpp"
    "${JPEGVIEW_SRC_DIR}/PNGWrapper.cpp"
    "${JPEGVIEW_SRC_DIR}/PrintDlg.cpp"
    "${JPEGVIEW_SRC_DIR}/PrintImage.cpp"
    "${JPEGVIEW_SRC_DIR}/ProcessingThreadPool.cpp"
    "${JPEGVIEW_SRC_DIR}/PSDWrapper.cpp"
    "${JPEGVIEW_SRC_DIR}/QOIWrapper.cpp"
    "${JPEGVIEW_SRC_DIR}/QualityCompare.cpp"
    "${JPEGVIEW_SRC_DIR}/QualityComparePanel.cpp"
    "${JPEGVIEW_SRC_DIR}/QualityComparePanelCtl.cpp"
    "${JPEGVIEW_SRC_DIR}/RAWWrapper.cpp"
    "${JPEGVIEW_SRC_DIR}/ReaderBMP.cpp"
    "${JPEGVIEW_SRC_DIR}/ReaderDDS.cpp"
    "${JPEGVIEW_SRC_DIR}/ReaderICO.cpp"
    "${JPEGVIEW_SRC_DIR}/ReaderTGA.cpp"
    "${JPEGVIEW_SRC_DIR}/ResizeDlg.cpp"
    "${JPEGVIEW_SRC_DIR}/ResizeFilter.cpp"
    "${JPEGVIEW_SRC_DIR}/RotationPanel.cpp"
    "${JPEGVIEW_SRC_DIR}/RotationPanelCtl.cpp"
    "${JPEGVIEW_SRC_DIR}/SaveImage.cpp"
    "${JPEGVIEW_SRC_DIR}/SettingsProvider.cpp"
    "${JPEGVIEW_SRC_DIR}/SVGWrapper.cpp"
    "${JPEGVIEW_SRC_DIR}/TiltCorrectionPanel.cpp"
    "${JPEGVIEW_SRC_DIR}/TiltCorrectionPanelCtl.cpp"
    "${JPEGVIEW_SRC_DIR}/TJPEGWrapper.cpp"
    "${JPEGVIEW_SRC_DIR}/Tooltip.cpp"
    "${JPEGVIEW_SRC_DIR}/TransformPanel.cpp"
    "${JPEGVIEW_SRC_DIR}/TransformPanelCtl.cpp"
    "${JPEGVIEW_SRC_DIR}/UnsharpMaskPanel.cpp"
    "${JPEGVIEW_SRC_DIR}/UnsharpMaskPanelCtl.cpp"
    "${JPEGVIEW_SRC_DIR}/UserCommand.cpp"
    "${JPEGVIEW_SRC_DIR}/WEBPWrapper.cpp"
    "${JPEGVIEW_SRC_DIR}/WndButtonPanel.cpp"
    "${JPEGVIEW_SRC_DIR}/WndButtonPanelCtl.cpp"
    "${JPEGVIEW_SRC_DIR}/WorkThread.cpp"
    "${JPEGVIEW_SRC_DIR}/XMMImage.cpp"
    "${JPEGVIEW_SRC_DIR}/ZoomNavigator.cpp"
    "${JPEGVIEW_SRC_DIR}/ZoomNavigatorCtl.cpp"
    "${JPEGVIEW_SRC_DIR}/JPEGView.rc"
)

add_executable(JPEGView WIN32 ${JPEGVIEW_SOURCES})
add_dependencies(JPEGView WICLoader)

target_include_directories(JPEGView PRIVATE "${JPEGVIEW_SRC_DIR}")

target_compile_definitions(JPEGView PRIVATE
    WIN32
    _WINDOWS
    STRICT
    UNICODE
    _UNICODE
    JPEGVIEW_USE_HANDWRITTEN_SIMD=$<IF:$<BOOL:${JPEGVIEW_USE_HANDWRITTEN_SIMD}>,1,0>
)

target_compile_options(JPEGView PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:/W4>
    $<$<COMPILE_LANGUAGE:CXX>:/WX>
    $<$<COMPILE_LANGUAGE:CXX>:/EHa>
    $<$<COMPILE_LANGUAGE:CXX>:/GR>
)

# ApplyFilterAVX.cpp uses AVX2 integer intrinsics and does not use the PCH.
if(JPEGVIEW_USE_HANDWRITTEN_SIMD AND JPEGVIEW_TARGET_ARCH MATCHES "^(AMD64|X86)$")
    set_source_files_properties("${JPEGVIEW_SRC_DIR}/ApplyFilterAVX.cpp" PROPERTIES
        SKIP_PRECOMPILE_HEADERS ON
        COMPILE_OPTIONS "/arch:AVX2"
    )
else()
    set_source_files_properties("${JPEGVIEW_SRC_DIR}/ApplyFilterAVX.cpp" PROPERTIES
        SKIP_PRECOMPILE_HEADERS ON
    )
endif()

target_precompile_headers(JPEGView PRIVATE "${JPEGVIEW_SRC_DIR}/stdafx.h")

target_link_libraries(JPEGView PRIVATE
    WICLoader
    JPEGView::WTL
    JPEGView::qoi
    JPEGView::zlib
    JPEGView::png
    JPEGView::turbojpeg
    JPEGView::webp
    JPEGView::lcms2
    JPEGView::libraw
    JPEGView::heif
    JPEGView::avif
    JPEGView::jxl
    JPEGView::lunasvg
    JPEGView::openjpeg
    JPEGView::ic_metrics
    gdiplus
    comctl32
    winmm
    version
    delayimp
    shlwapi
    imm32
    uxtheme
    dwmapi
    shell32
    ole32
    uuid
    advapi32
    user32
    gdi32
    comdlg32
    winspool
)

target_link_options(JPEGView PRIVATE
    /MANIFEST:NO
    /IGNORE:4099
    /DELAYLOAD:WICLoader.dll
    $<$<CONFIG:Debug>:/INCREMENTAL:NO>
    $<$<CONFIG:Debug>:/NODEFAULTLIB:LIBCMT>
)

# ==============================================================================
# Build-tree staging (so build/bin/JPEGView.exe can be launched directly)
# ==============================================================================
add_custom_command(TARGET JPEGView POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${JPEGVIEW_SRC_DIR}/Config"
        "$<TARGET_FILE_DIR:JPEGView>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_SOURCE_DIR}/LICENSE.txt"
        "$<TARGET_FILE_DIR:JPEGView>/LICENSE.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:WICLoader>"
        "$<TARGET_FILE_DIR:JPEGView>/WICLoader.dll"
    COMMENT "Staging JPEGView config files, license, and WICLoader.dll"
)

# Stage any runtime DLLs brought in via system find_package() shared libs.
add_custom_command(TARGET JPEGView POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E
        $<IF:$<BOOL:$<TARGET_RUNTIME_DLLS:JPEGView>>,copy_if_different,true>
        $<TARGET_RUNTIME_DLLS:JPEGView>
        $<TARGET_FILE_DIR:JPEGView>
    COMMAND_EXPAND_LISTS
)

# ==============================================================================
# Install rules (cmake --install <build> --prefix <install>)
# ==============================================================================
install(TARGETS JPEGView WICLoader
    RUNTIME DESTINATION .
)
install(DIRECTORY "${JPEGVIEW_SRC_DIR}/Config/"
    DESTINATION .
)
install(FILES "${CMAKE_SOURCE_DIR}/LICENSE.txt"
    DESTINATION .
)
install(FILES $<TARGET_RUNTIME_DLLS:JPEGView>
    DESTINATION .
    OPTIONAL
)
