# ==============================================================================
# OpenJPEG (libopenjp2) dependency
#
# Resolves OpenJPEG via find_package(OpenJPEG QUIET) first. If not found on the
# system, falls back to building static openjp2 from the vendored submodule at
# extras/third_party/openjpeg (or a user-supplied JPEGVIEW_OPENJPEG_DIR).
# ==============================================================================

find_package(OpenJPEG QUIET)
if(OpenJPEG_FOUND AND (TARGET OpenJPEG::openjp2 OR TARGET openjp2))
    add_library(JPEGView::openjpeg INTERFACE IMPORTED)
    if(TARGET OpenJPEG::openjp2)
        target_link_libraries(JPEGView::openjpeg INTERFACE OpenJPEG::openjp2)
    else()
        target_link_libraries(JPEGView::openjpeg INTERFACE openjp2)
    endif()
    if(OPENJPEG_INCLUDE_DIRS)
        target_include_directories(JPEGView::openjpeg SYSTEM INTERFACE
            ${OPENJPEG_INCLUDE_DIRS}
        )
    endif()
    if(DEFINED OPENJPEG_BUILD_SHARED_LIBS AND NOT OPENJPEG_BUILD_SHARED_LIBS)
        target_compile_definitions(JPEGView::openjpeg INTERFACE OPJ_STATIC)
    endif()
    message(STATUS "JPEGView: Using system OpenJPEG")
else()
    set(JPEGVIEW_OPENJPEG_DIR "${_THIRD_PARTY_DIR}/openjpeg" CACHE PATH
        "Path to OpenJPEG source tree (defaults to vendored submodule)"
    )

    if(NOT JPEGVIEW_OPENJPEG_DIR OR NOT EXISTS "${JPEGVIEW_OPENJPEG_DIR}/CMakeLists.txt")
        message(FATAL_ERROR
            "OpenJPEG was not found via find_package(OpenJPEG) and "
            "'${JPEGVIEW_OPENJPEG_DIR}' is missing. Run "
            "'git submodule update --init --recursive' or set "
            "-DJPEGVIEW_OPENJPEG_DIR=<path>."
        )
    endif()

    set(BUILD_CODEC OFF CACHE BOOL "" FORCE)
    set(BUILD_THIRDPARTY OFF CACHE BOOL "" FORCE)
    set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(BUILD_STATIC_LIBS ON CACHE BOOL "" FORCE)
    set(BUILD_DOC OFF CACHE BOOL "" FORCE)
    set(BUILD_JPIP OFF CACHE BOOL "" FORCE)
    set(BUILD_VIEWER OFF CACHE BOOL "" FORCE)
    set(BUILD_JAVA OFF CACHE BOOL "" FORCE)
    set(BUILD_LUTS_GENERATOR OFF CACHE BOOL "" FORCE)
    set(BUILD_UNIT_TESTS OFF CACHE BOOL "" FORCE)
    set(OPENJPEG_INSTALL OFF CACHE BOOL "" FORCE)

    add_subdirectory("${JPEGVIEW_OPENJPEG_DIR}" "${CMAKE_BINARY_DIR}/deps/openjpeg" EXCLUDE_FROM_ALL)

    if(TARGET openjp2_static)
        set(_openjpeg_target openjp2_static)
    elseif(TARGET openjp2)
        set(_openjpeg_target openjp2)
    else()
        message(FATAL_ERROR "OpenJPEG subdirectory '${JPEGVIEW_OPENJPEG_DIR}' did not define target 'openjp2'.")
    endif()

    target_compile_options(${_openjpeg_target} PRIVATE /W0)

    add_library(JPEGView::openjpeg INTERFACE IMPORTED)
    target_link_libraries(JPEGView::openjpeg INTERFACE ${_openjpeg_target})
    target_compile_definitions(JPEGView::openjpeg INTERFACE OPJ_STATIC)
    target_include_directories(JPEGView::openjpeg SYSTEM INTERFACE
        "${JPEGVIEW_OPENJPEG_DIR}/src/lib/openjp2"
        "${CMAKE_BINARY_DIR}/deps/openjpeg/src/lib/openjp2"
    )
    message(STATUS "JPEGView: Building static OpenJPEG from ${JPEGVIEW_OPENJPEG_DIR}")
endif()
