# lunasvg (+ bundled plutovg) dependency resolution:
# 1. Try find_package(lunasvg 3.0 QUIET)
# 2. Fall back to building vendored static plutovg + lunasvg via
#    add_subdirectory(... EXCLUDE_FROM_ALL) from extras/third_party/lunasvg

find_package(lunasvg 3.0 QUIET)
if(lunasvg_FOUND AND TARGET lunasvg::lunasvg)
    add_library(JPEGView::lunasvg INTERFACE IMPORTED)
    target_link_libraries(JPEGView::lunasvg INTERFACE lunasvg::lunasvg)
    message(STATUS "JPEGView: Using system lunasvg")
    return()
elseif(lunasvg_FOUND AND TARGET lunasvg)
    add_library(JPEGView::lunasvg INTERFACE IMPORTED)
    target_link_libraries(JPEGView::lunasvg INTERFACE lunasvg)
    message(STATUS "JPEGView: Using system lunasvg")
    return()
endif()

set(_lunasvg_src "${CMAKE_SOURCE_DIR}/extras/third_party/lunasvg")
if(NOT EXISTS "${_lunasvg_src}/CMakeLists.txt")
    message(FATAL_ERROR "lunasvg not found via find_package and ${_lunasvg_src} is missing.")
endif()

set(USE_SYSTEM_PLUTOVG OFF CACHE BOOL "" FORCE)
set(LUNASVG_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(PLUTOVG_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(LUNASVG_DISABLE_EXTERNAL_RESOURCES ON CACHE BOOL "" FORCE)
set(SKIP_INSTALL_ALL ON CACHE BOOL "" FORCE)

add_subdirectory("${_lunasvg_src}" "${CMAKE_BINARY_DIR}/deps/lunasvg" EXCLUDE_FROM_ALL)

if(TARGET plutovg)
    target_compile_options(plutovg PRIVATE /W0)
    target_compile_definitions(plutovg PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
if(TARGET lunasvg)
    target_compile_options(lunasvg PRIVATE /W0)
    target_compile_definitions(lunasvg PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

add_library(JPEGView::lunasvg INTERFACE IMPORTED)
target_link_libraries(JPEGView::lunasvg INTERFACE lunasvg)
target_include_directories(JPEGView::lunasvg SYSTEM INTERFACE "${_lunasvg_src}/include")
message(STATUS "JPEGView: Building vendored static lunasvg from ${_lunasvg_src}")
