#include "stdafx.h"
#include "XMMImage.h"
#include "Helpers.h"
#include <malloc.h>
#include <string.h>
#if defined(JPEGVIEW_USE_HANDWRITTEN_SIMD) && JPEGVIEW_USE_HANDWRITTEN_SIMD && \
    (defined(_M_AMD64) || defined(_M_X64))
#include <emmintrin.h>
#endif

static void ConvertBGR32RowToPlanar16(const uint32* __restrict pSrcRow,
                                      uint16* __restrict pDstB,
                                      uint16* __restrict pDstG,
                                      uint16* __restrict pDstR,
                                      int nWidth)
{
    int i = 0;
#if defined(JPEGVIEW_USE_HANDWRITTEN_SIMD) && JPEGVIEW_USE_HANDWRITTEN_SIMD && \
    (defined(_M_AMD64) || defined(_M_X64))
    const __m128i maskFF = _mm_set1_epi32(0xFF);
    for (; i + 8 <= nWidth; i += 8)
    {
        __m128i p0 = _mm_loadu_si128((const __m128i*)(pSrcRow + i));
        __m128i p1 = _mm_loadu_si128((const __m128i*)(pSrcRow + i + 4));

        __m128i b0 = _mm_and_si128(p0, maskFF);
        __m128i b1 = _mm_and_si128(p1, maskFF);
        __m128i b16 = _mm_slli_epi16(_mm_packs_epi32(b0, b1), 6);
        _mm_storeu_si128((__m128i*)(pDstB + i), b16);

        __m128i g0 = _mm_and_si128(_mm_srli_epi32(p0, 8), maskFF);
        __m128i g1 = _mm_and_si128(_mm_srli_epi32(p1, 8), maskFF);
        __m128i g16 = _mm_slli_epi16(_mm_packs_epi32(g0, g1), 6);
        _mm_storeu_si128((__m128i*)(pDstG + i), g16);

        __m128i r0 = _mm_and_si128(_mm_srli_epi32(p0, 16), maskFF);
        __m128i r1 = _mm_and_si128(_mm_srli_epi32(p1, 16), maskFF);
        __m128i r16 = _mm_slli_epi16(_mm_packs_epi32(r0, r1), 6);
        _mm_storeu_si128((__m128i*)(pDstR + i), r16);
    }
#endif
    for (; i < nWidth; i++)
    {
        uint32 px = pSrcRow[i];
        pDstB[i] = (uint16)((px & 0xFFu) << 6);
        pDstG[i] = (uint16)(((px >> 8) & 0xFFu) << 6);
        pDstR[i] = (uint16)(((px >> 16) & 0xFFu) << 6);
    }
}

static void ConvertBGR24RowToPlanar16(const uint8* __restrict pSrcRow,
                                      uint16* __restrict pDstB,
                                      uint16* __restrict pDstG,
                                      uint16* __restrict pDstR,
                                      int nWidth)
{
    for (int i = 0; i < nWidth; i++)
    {
        size_t s = (size_t)i * 3;
        pDstB[i] = (uint16)((uint16)pSrcRow[s] << 6);
        pDstG[i] = (uint16)((uint16)pSrcRow[s + 1] << 6);
        pDstR[i] = (uint16)((uint16)pSrcRow[s + 2] << 6);
    }
}

static void ConvertPlanar16RowToBGRA32(const uint16* __restrict pSrcB,
                                       const uint16* __restrict pSrcG,
                                       const uint16* __restrict pSrcR,
                                       uint32* __restrict pDstRow,
                                       int nWidth)
{
    int i = 0;
#if defined(JPEGVIEW_USE_HANDWRITTEN_SIMD) && JPEGVIEW_USE_HANDWRITTEN_SIMD && \
    (defined(_M_AMD64) || defined(_M_X64))
    const __m128i zero = _mm_setzero_si128();
    const __m128i mask00FF = _mm_set1_epi16(0x00FF);
    const __m128i ff8 = _mm_set1_epi8(-1);
    for (; i + 8 <= nWidth; i += 8)
    {
        __m128i b16 = _mm_and_si128(
            _mm_srli_epi16(_mm_loadu_si128((const __m128i*)(pSrcB + i)), 6),
            mask00FF);
        __m128i g16 = _mm_and_si128(
            _mm_srli_epi16(_mm_loadu_si128((const __m128i*)(pSrcG + i)), 6),
            mask00FF);
        __m128i r16 = _mm_and_si128(
            _mm_srli_epi16(_mm_loadu_si128((const __m128i*)(pSrcR + i)), 6),
            mask00FF);
        __m128i b8 = _mm_packus_epi16(b16, zero);
        __m128i g8 = _mm_packus_epi16(g16, zero);
        __m128i r8 = _mm_packus_epi16(r16, zero);
        __m128i bg = _mm_unpacklo_epi8(b8, g8);
        __m128i ra = _mm_unpacklo_epi8(r8, ff8);
        _mm_storeu_si128((__m128i*)(pDstRow + i), _mm_unpacklo_epi16(bg, ra));
        _mm_storeu_si128((__m128i*)(pDstRow + i + 4),
                         _mm_unpackhi_epi16(bg, ra));
    }
#endif
    for (; i < nWidth; i++)
    {
        uint32 b = (uint32)(pSrcB[i] >> 6) & 0xFFu;
        uint32 g = (uint32)(pSrcG[i] >> 6) & 0xFFu;
        uint32 r = (uint32)(pSrcR[i] >> 6) & 0xFFu;
        pDstRow[i] = b | (g << 8) | (r << 16) | 0xFF000000u;
    }
}

CXMMImage::CXMMImage(int nWidth, int nHeight, int padding)
{
    Init(nWidth, nHeight, false, padding);
}

CXMMImage::CXMMImage(int nWidth, int nHeight, bool bPadHeight, int padding)
{
    Init(nWidth, nHeight, bPadHeight, padding);
}

CXMMImage::CXMMImage(int nWidth,
                     int nHeight,
                     int nFirstX,
                     int nLastX,
                     int nFirstY,
                     int nLastY,
                     const void* pDIB,
                     int nChannels,
                     int padding)
{
    if (pDIB == NULL || nWidth <= 0 || nHeight <= 0 || nFirstX < 0 ||
        nLastX < nFirstX || nLastX >= nWidth || nFirstY < 0 ||
        nLastY < nFirstY || nLastY >= nHeight ||
        (nChannels != 3 && nChannels != 4))
    {
        m_pMemory = NULL;
        m_nWidth = m_nHeight = m_nPaddedWidth = m_nPaddedHeight = 0;
        return;
    }
    int nSectionWidth = nLastX - nFirstX + 1;
    int nSectionHeight = nLastY - nFirstY + 1;
    Init(nSectionWidth, nSectionHeight, false, padding);

    if (m_pMemory != NULL)
    {
        const size_t nSrcLineWidthPadded =
            (size_t)Helpers::DoPadding(nWidth * nChannels, 4);
        const uint8* pSrc = (const uint8*)pDIB +
                            (size_t)nFirstY * nSrcLineWidthPadded +
                            (size_t)nFirstX * (size_t)nChannels;
        uint16* pDst = (uint16*)m_pMemory;
        const size_t stride = (size_t)m_nPaddedWidth;
        const size_t tailCount = stride - (size_t)nSectionWidth;
        for (int j = 0; j < nSectionHeight; j++)
        {
            uint16* pDstB = pDst;
            uint16* pDstG = pDst + stride;
            uint16* pDstR = pDst + stride * 2;
            if (nChannels == 4)
            {
                ConvertBGR32RowToPlanar16((const uint32*)pSrc, pDstB, pDstG,
                                          pDstR, nSectionWidth);
            }
            else
            {
                ConvertBGR24RowToPlanar16(pSrc, pDstB, pDstG, pDstR,
                                          nSectionWidth);
            }
            if (tailCount > 0)
            {
                memset(pDstB + nSectionWidth, 0, tailCount * sizeof(uint16));
                memset(pDstG + nSectionWidth, 0, tailCount * sizeof(uint16));
                memset(pDstR + nSectionWidth, 0, tailCount * sizeof(uint16));
            }
            pDst += stride * 3;
            pSrc += nSrcLineWidthPadded;
        }
    }
}

CXMMImage::~CXMMImage(void)
{
    if (m_pMemory != NULL)
    {
        _aligned_free(m_pMemory);
        m_pMemory = NULL;
    }
}

void* CXMMImage::ConvertToDIBRGBA() const
{
    if (m_pMemory == NULL || m_nWidth <= 0 || m_nHeight <= 0)
    {
        return NULL;
    }
    if ((size_t)m_nHeight > SIZE_MAX / ((size_t)m_nWidth * 4))
    {
        return NULL;
    }
    uint8* pDIB =
        new (std::nothrow) uint8[(size_t)m_nWidth * 4 * (size_t)m_nHeight];
    if (pDIB == NULL)
    {
        return NULL;
    }

    const uint16* pSrc = (const uint16*)m_pMemory;
    uint32* pDst = (uint32*)pDIB;
    const size_t stride = (size_t)m_nPaddedWidth;
    const size_t dstStride = (size_t)m_nWidth;
    for (int j = 0; j < m_nHeight; j++)
    {
        ConvertPlanar16RowToBGRA32(pSrc, pSrc + stride, pSrc + stride * 2, pDst,
                                   m_nWidth);
        pSrc += stride * 3;
        pDst += dstStride;
    }

    return pDIB;
}

/////////////////////////////////////////////////////////////////////////////////////////
// Private
/////////////////////////////////////////////////////////////////////////////////////////

void CXMMImage::Init(int nWidth, int nHeight, bool bPadHeight, int padding)
{
    if (nWidth <= 0 || nHeight <= 0 || padding <= 0)
    {
        m_pMemory = NULL;
        m_nWidth = m_nHeight = m_nPaddedWidth = m_nPaddedHeight = 0;
        return;
    }
    // pad scanlines
    m_nPaddedWidth = Helpers::DoPadding(nWidth, padding);
    if (bPadHeight)
    {
        m_nPaddedHeight = Helpers::DoPadding(nHeight, padding);
    }
    else
    {
        m_nPaddedHeight = nHeight;
    }
    m_nWidth = nWidth;
    m_nHeight = nHeight;
    if (m_nPaddedWidth <= 0 || m_nPaddedHeight <= 0 ||
        (size_t)m_nPaddedWidth > SIZE_MAX / 6 ||
        (size_t)m_nPaddedHeight > SIZE_MAX / ((size_t)m_nPaddedWidth * 6))
    {
        m_pMemory = NULL;
        return;
    }
    size_t nMemSize = GetMemSize();

    // Allocate 64-byte aligned memory (cache-line, SSE2, and AVX2 aligned)
    m_pMemory = _aligned_malloc(nMemSize, 64);
}
