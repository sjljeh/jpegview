cmake_minimum_required(VERSION 3.20)

project(JPEGView LANGUAGES C CXX RC)

if(NOT WIN32)
    message(FATAL_ERROR "JPEGView only supports Windows.")
endif()

# When building with LLVM, use clang-cl + lld-link exclusively (MSVC-compatible driver)
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND NOT CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC")
    message(FATAL_ERROR "LLVM builds must use clang-cl (MSVC-compatible driver) and lld-link.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Use static CRT (/MT in Release, /MTd in Debug) matching the vendored static libs
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Remove default /EHsc globally so each target can specify /EHsc or /EHa cleanly without D9025
string(REPLACE "/EHsc" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")

# Determine architecture subdirectory for prebuilt libraries/DLLs
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(JPEGVIEW_LIB_SUBDIR "lib64")
    set(JPEGVIEW_BIN_SUBDIR "bin64")
else()
    set(JPEGVIEW_LIB_SUBDIR "lib")
    set(JPEGVIEW_BIN_SUBDIR "bin")
endif()

set(JPEGVIEW_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/JPEGView")
set(WICLOADER_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/WICLoader")
set(WTL_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/deps/WTL-sf/Include")

# Put all executables and DLLs in the same output directory
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

# ==============================================================================
# WICLoader.dll
# ==============================================================================
add_library(WICLoader SHARED
    "${WICLOADER_SRC_DIR}/dllmain.cpp"
    "${WICLOADER_SRC_DIR}/WICLoader.cpp"
    "${WICLOADER_SRC_DIR}/WICLoader.rc"
)

target_compile_definitions(WICLoader PRIVATE
    WIN32
    _WINDOWS
    _USRDLL
    WICLOADER_EXPORTS
    UNICODE
    _UNICODE
    $<$<CONFIG:Debug>:_DEBUG>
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
    "${JPEGVIEW_SRC_DIR}/ApplyFilterAVX.cpp"
    "${JPEGVIEW_SRC_DIR}/AVIFWrapper.cpp"
    "${JPEGVIEW_SRC_DIR}/BasicProcessing.cpp"
    "${JPEGVIEW_SRC_DIR}/BatchCopyDlg.cpp"
    "${JPEGVIEW_SRC_DIR}/Clipboard.cpp"
    "${JPEGVIEW_SRC_DIR}/CropCtl.cpp"
    "${JPEGVIEW_SRC_DIR}/CropSizeDlg.cpp"
    "${JPEGVIEW_SRC_DIR}/dcraw_mod.cpp"
    "${JPEGVIEW_SRC_DIR}/DesktopWallpaper.cpp"
    "${JPEGVIEW_SRC_DIR}/DirectoryWatcher.cpp"
    "${JPEGVIEW_SRC_DIR}/EXIFDisplay.cpp"
    "${JPEGVIEW_SRC_DIR}/EXIFDisplayCtl.cpp"
    "${JPEGVIEW_SRC_DIR}/EXIFHelpers.cpp"
    "${JPEGVIEW_SRC_DIR}/EXIFReader.cpp"
    "${JPEGVIEW_SRC_DIR}/FileExtensionsDlg.cpp"
    "${JPEGVIEW_SRC_DIR}/FileExtensionsRegistry.cpp"
    "${JPEGVIEW_SRC_DIR}/FileList.cpp"
    "${JPEGVIEW_SRC_DIR}/FileOpenDialog.cpp"
    "${JPEGVIEW_SRC_DIR}/GUIControls.cpp"
    "${JPEGVIEW_SRC_DIR}/HashCompareLPCTSTR.cpp"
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
    "${JPEGVIEW_SRC_DIR}/JPEGImage.cpp"
    "${JPEGVIEW_SRC_DIR}/JPEGLosslessTransform.cpp"
    "${JPEGVIEW_SRC_DIR}/JPEGProvider.cpp"
    "${JPEGVIEW_SRC_DIR}/JPEGView.cpp"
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
    "${JPEGVIEW_SRC_DIR}/RAWWrapper.cpp"
    "${JPEGVIEW_SRC_DIR}/ReaderBMP.cpp"
    "${JPEGVIEW_SRC_DIR}/ReaderTGA.cpp"
    "${JPEGVIEW_SRC_DIR}/ResizeDlg.cpp"
    "${JPEGVIEW_SRC_DIR}/ResizeFilter.cpp"
    "${JPEGVIEW_SRC_DIR}/RotationPanel.cpp"
    "${JPEGVIEW_SRC_DIR}/RotationPanelCtl.cpp"
    "${JPEGVIEW_SRC_DIR}/SaveImage.cpp"
    "${JPEGVIEW_SRC_DIR}/SettingsProvider.cpp"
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

target_include_directories(JPEGView PRIVATE
    "${JPEGVIEW_SRC_DIR}"
)

target_include_directories(JPEGView SYSTEM PRIVATE
    "${WTL_INCLUDE_DIR}"
    "${JPEGVIEW_SRC_DIR}/libpng-apng/include"
    "${JPEGVIEW_SRC_DIR}/libjxl/include"
    "${JPEGVIEW_SRC_DIR}/libheif/include"
    "${JPEGVIEW_SRC_DIR}/libwebp/include"
    "${JPEGVIEW_SRC_DIR}/libavif/include"
    "${JPEGVIEW_SRC_DIR}/lcms2/include"
    "${JPEGVIEW_SRC_DIR}/libraw/include"
)

target_compile_definitions(JPEGView PRIVATE
    WIN32
    _WINDOWS
    STRICT
    UNICODE
    _UNICODE
    $<$<CONFIG:Debug>:_DEBUG>
)

# Async SEH exceptions (/EHa) are required for catching delay-load / decoder faults
target_compile_options(JPEGView PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:/W4>
    $<$<COMPILE_LANGUAGE:CXX>:/WX>
    $<$<COMPILE_LANGUAGE:CXX>:/EHa>
    $<$<COMPILE_LANGUAGE:CXX>:/GR>
)

# ApplyFilterAVX.cpp uses AVX2 intrinsics on x64 and must not inherit non-AVX2 PCH
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set_source_files_properties("${JPEGVIEW_SRC_DIR}/ApplyFilterAVX.cpp" PROPERTIES
        COMPILE_OPTIONS "/arch:AVX2"
        SKIP_PRECOMPILE_HEADERS ON
    )
endif()

target_precompile_headers(JPEGView PRIVATE "${JPEGVIEW_SRC_DIR}/stdafx.h")

target_link_libraries(JPEGView PRIVATE
    WICLoader
    delayimp
    gdiplus
    comctl32
    shlwapi
    shell32
    ole32
    oleaut32
    uuid
    comdlg32
    winspool
    ws2_32
    version
    $<$<CONFIG:Debug>:Dbghelp>
    "${JPEGVIEW_SRC_DIR}/libjpeg-turbo/${JPEGVIEW_LIB_SUBDIR}/turbojpeg-static.lib"
    "${JPEGVIEW_SRC_DIR}/libpng-apng/${JPEGVIEW_LIB_SUBDIR}/libpng16.lib"
    "${JPEGVIEW_SRC_DIR}/libpng-apng/${JPEGVIEW_LIB_SUBDIR}/zlib.lib"
    "${JPEGVIEW_SRC_DIR}/libwebp/${JPEGVIEW_LIB_SUBDIR}/libwebp.lib"
    "${JPEGVIEW_SRC_DIR}/libwebp/${JPEGVIEW_LIB_SUBDIR}/libwebpdemux.lib"
    "${JPEGVIEW_SRC_DIR}/libwebp/${JPEGVIEW_LIB_SUBDIR}/libsharpyuv.lib"
    "${JPEGVIEW_SRC_DIR}/libjxl/${JPEGVIEW_LIB_SUBDIR}/jxl_dec.lib"
    "${JPEGVIEW_SRC_DIR}/libjxl/${JPEGVIEW_LIB_SUBDIR}/jxl_threads.lib"
    "${JPEGVIEW_SRC_DIR}/libheif/${JPEGVIEW_LIB_SUBDIR}/heif.lib"
    "${JPEGVIEW_SRC_DIR}/libavif/${JPEGVIEW_LIB_SUBDIR}/avif.lib"
    "${JPEGVIEW_SRC_DIR}/lcms2/${JPEGVIEW_LIB_SUBDIR}/lcms2.lib"
    "${JPEGVIEW_SRC_DIR}/libraw/${JPEGVIEW_LIB_SUBDIR}/libraw.lib"
)

# Manifest is embedded directly via JPEGView.rc (RT_MANIFEST)
target_link_options(JPEGView PRIVATE
    /MANIFEST:NO
    /IGNORE:4099
    /DELAYLOAD:WICLoader.dll
    /DELAYLOAD:jxl_dec.dll
    /DELAYLOAD:jxl_threads.dll
    /DELAYLOAD:heif.dll
    /DELAYLOAD:avif.dll
    /DELAYLOAD:lcms2.dll
    /DELAYLOAD:libraw.dll
    $<$<CONFIG:Debug>:/NODEFAULTLIB:LIBCMT>
)

# Stage config files, license, and runtime DLLs alongside JPEGView.exe
set(JPEGVIEW_RUNTIME_DLLS
    "${JPEGVIEW_SRC_DIR}/libjxl/${JPEGVIEW_BIN_SUBDIR}/brotlicommon.dll"
    "${JPEGVIEW_SRC_DIR}/libjxl/${JPEGVIEW_BIN_SUBDIR}/brotlidec.dll"
    "${JPEGVIEW_SRC_DIR}/libjxl/${JPEGVIEW_BIN_SUBDIR}/jxl_dec.dll"
    "${JPEGVIEW_SRC_DIR}/libjxl/${JPEGVIEW_BIN_SUBDIR}/jxl_threads.dll"
    "${JPEGVIEW_SRC_DIR}/libheif/${JPEGVIEW_BIN_SUBDIR}/heif.dll"
    "${JPEGVIEW_SRC_DIR}/libheif/${JPEGVIEW_BIN_SUBDIR}/libde265.dll"
    "${JPEGVIEW_SRC_DIR}/libavif/${JPEGVIEW_BIN_SUBDIR}/avif.dll"
    "${JPEGVIEW_SRC_DIR}/libavif/${JPEGVIEW_BIN_SUBDIR}/dav1d.dll"
    "${JPEGVIEW_SRC_DIR}/lcms2/${JPEGVIEW_BIN_SUBDIR}/lcms2.dll"
    "${JPEGVIEW_SRC_DIR}/libraw/${JPEGVIEW_BIN_SUBDIR}/libraw.dll"
)

add_custom_command(TARGET JPEGView POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${JPEGVIEW_SRC_DIR}/Config"
        "$<TARGET_FILE_DIR:JPEGView>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE.txt"
        "$<TARGET_FILE_DIR:JPEGView>/LICENSE.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${JPEGVIEW_RUNTIME_DLLS}
        "$<TARGET_FILE_DIR:JPEGView>"
    COMMENT "Staging JPEGView config files, license, and runtime DLLs"
)
