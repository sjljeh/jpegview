# ic-metrics (SSIMULACRA2 perceptual quality metric) dependency resolution:
# 1. Try find_path + find_library for a system installation
# 2. Fall back to building the vendored static library from
#    extras/third_party/ic-metrics

find_path(IC_METRICS_INCLUDE_DIR NAMES ic_metrics.h)
find_library(IC_METRICS_LIBRARY NAMES ic_metrics)
if(IC_METRICS_INCLUDE_DIR AND IC_METRICS_LIBRARY)
    add_library(JPEGView::ic_metrics INTERFACE IMPORTED)
    target_include_directories(JPEGView::ic_metrics SYSTEM INTERFACE "${IC_METRICS_INCLUDE_DIR}")
    target_link_libraries(JPEGView::ic_metrics INTERFACE "${IC_METRICS_LIBRARY}")
    message(STATUS "JPEGView: Using system ic-metrics from ${IC_METRICS_LIBRARY}")
    return()
endif()

set(_ic_metrics_src "${CMAKE_SOURCE_DIR}/extras/third_party/ic-metrics")
if(NOT EXISTS "${_ic_metrics_src}/ic_metrics.cpp")
    message(FATAL_ERROR "ic-metrics not found on system and ${_ic_metrics_src}/ic_metrics.cpp is missing.")
endif()

add_library(ic_metrics STATIC
    "${_ic_metrics_src}/ic_metrics.cpp"
    "${_ic_metrics_src}/ic_metrics.h"
    "${_ic_metrics_src}/ic_shared.h"
)
target_include_directories(ic_metrics PRIVATE "${_ic_metrics_src}")
target_compile_definitions(ic_metrics PRIVATE
    FINAL=1
    IC_DISABLE_VARS=1
    _CRT_SECURE_NO_WARNINGS
)
target_compile_options(ic_metrics PRIVATE /W0)

add_library(JPEGView::ic_metrics INTERFACE IMPORTED)
target_link_libraries(JPEGView::ic_metrics INTERFACE ic_metrics)
target_include_directories(JPEGView::ic_metrics SYSTEM INTERFACE "${_ic_metrics_src}")
message(STATUS "JPEGView: Building vendored static ic-metrics (SSIMULACRA2) from ${_ic_metrics_src}")
