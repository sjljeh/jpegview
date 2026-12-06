#pragma once

#if defined(JPEGVIEW_USE_HANDWRITTEN_SIMD) && JPEGVIEW_USE_HANDWRITTEN_SIMD

class CXMMImage;
struct AVXFilterKernelBlock;

// Used by BasicProcessing.cpp: Applies a filter using AVX. Own compilation unit
// to be able to compile this with AVX compiler flag.
CXMMImage* ApplyFilter_AVX(int nSourceHeight,
                           int nTargetHeight,
                           int nWidth,
                           uint32 nStartY_FP,
                           int nStartX,
                           uint32 nIncrementY_FP,
                           const AVXFilterKernelBlock& filter,
                           int nFilterOffset,
                           const CXMMImage* pSourceImg);

#endif
