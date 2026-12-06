# Little-CMS (lcms2) dependency resolution:
# 1. Try find_package(lcms2) / find_package(LCMS2)
# 2. Fall back to building static lcms2 from extras/third_party/Little-CMS

find_package(lcms2 QUIET)
if(lcms2_FOUND)
    add_library(JPEGView::lcms2 INTERFACE IMPORTED)
    if(TARGET lcms2::lcms2)
        target_link_libraries(JPEGView::lcms2 INTERFACE lcms2::lcms2)
    else()
        target_link_libraries(JPEGView::lcms2 INTERFACE ${LCMS2_LIBRARIES})
        target_include_directories(JPEGView::lcms2 SYSTEM INTERFACE ${LCMS2_INCLUDE_DIRS})
    endif()
    message(STATUS "JPEGView: Using system lcms2")
    return()
endif()

set(_lcms2_root "${CMAKE_SOURCE_DIR}/extras/third_party/Little-CMS")
if(NOT EXISTS "${_lcms2_root}/include/lcms2.h")
    message(FATAL_ERROR "lcms2 not found via find_package and ${_lcms2_root} is missing (run git submodule update --init --recursive)")
endif()

add_library(lcms2_vendored STATIC EXCLUDE_FROM_ALL
    "${_lcms2_root}/src/cmsalpha.c"
    "${_lcms2_root}/src/cmscam02.c"
    "${_lcms2_root}/src/cmscgats.c"
    "${_lcms2_root}/src/cmscnvrt.c"
    "${_lcms2_root}/src/cmserr.c"
    "${_lcms2_root}/src/cmsgamma.c"
    "${_lcms2_root}/src/cmsgmt.c"
    "${_lcms2_root}/src/cmshalf.c"
    "${_lcms2_root}/src/cmsintrp.c"
    "${_lcms2_root}/src/cmsio0.c"
    "${_lcms2_root}/src/cmsio1.c"
    "${_lcms2_root}/src/cmslut.c"
    "${_lcms2_root}/src/cmsmd5.c"
    "${_lcms2_root}/src/cmsmtrx.c"
    "${_lcms2_root}/src/cmsnamed.c"
    "${_lcms2_root}/src/cmsopt.c"
    "${_lcms2_root}/src/cmspack.c"
    "${_lcms2_root}/src/cmspcs.c"
    "${_lcms2_root}/src/cmsplugin.c"
    "${_lcms2_root}/src/cmsps2.c"
    "${_lcms2_root}/src/cmssamp.c"
    "${_lcms2_root}/src/cmssm.c"
    "${_lcms2_root}/src/cmstypes.c"
    "${_lcms2_root}/src/cmsvirt.c"
    "${_lcms2_root}/src/cmswtpnt.c"
    "${_lcms2_root}/src/cmsxform.c"
)
target_include_directories(lcms2_vendored SYSTEM PUBLIC "${_lcms2_root}/include")
target_compile_definitions(lcms2_vendored PRIVATE _CRT_SECURE_NO_WARNINGS)
target_compile_options(lcms2_vendored PRIVATE /W0)

add_library(JPEGView::lcms2 ALIAS lcms2_vendored)
message(STATUS "JPEGView: Building vendored static lcms2 from ${_lcms2_root}")
