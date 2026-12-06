#include "stdafx.h"
#include "XMMImage.h"
#include "Helpers.h"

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
        size_t nSrcLineWidthPadded =
            (size_t)Helpers::DoPadding(nWidth * nChannels, 4);
        const uint8* pSrc = (const uint8*)pDIB +
                            (size_t)nFirstY * nSrcLineWidthPadded +
                            (size_t)nFirstX * (size_t)nChannels;
        uint16* pDst = (unsigned short*)m_pMemory;
        for (int j = 0; j < nSectionHeight; j++)
        {
            if (nChannels == 4)
            {
                for (int i = 0; i < nSectionWidth; i++)
                {
                    uint32 sourcePixel = ((const uint32*)pSrc)[i];
                    int d = i;
                    uint32 nBlue = sourcePixel & 0xFF;
                    uint32 nGreen = (sourcePixel >> 8) & 0xFF;
                    uint32 nRed = (sourcePixel >> 16) & 0xFF;
                    // The commented out code actually is worse than the simple
                    // shift for precision of the fixed point arithmetic
                    pDst[d] = ((uint16)nBlue
                               << 6);  // ((((uint16)nBlue) << 8) + nBlue) >> 2;
                    d += m_nPaddedWidth;
                    pDst[d] =
                        ((uint16)nGreen
                         << 6);  //((((uint16) nGreen) << 8) + nGreen) >> 2;
                    d += m_nPaddedWidth;
                    pDst[d] = ((uint16)nRed
                               << 6);  //((((uint16) nRed) << 8) + nRed) >> 2;
                }
            }
            else
            {
                for (int i = 0; i < nSectionWidth; i++)
                {
                    int s = i * 3;
                    int d = i;
                    pDst[d] =
                        ((uint16)pSrc[s]
                         << 6);  //((((uint16) pSrc[s]) << 8) + pSrc[s]) >> 2;
                    d += m_nPaddedWidth;
                    pDst[d] =
                        ((uint16)pSrc[s + 1] << 6);  //((((uint16) pSrc[s+1]) <<
                                                     //8) + pSrc[s+1]) >> 2;
                    d += m_nPaddedWidth;
                    pDst[d] =
                        ((uint16)pSrc[s + 2] << 6);  //((((uint16) pSrc[s+2]) <<
                                                     //8) + pSrc[s+2]) >> 2;
                }
            }
            pDst += (size_t)3 * (size_t)m_nPaddedWidth;
            pSrc += nSrcLineWidthPadded;
        }
    }
}

CXMMImage::~CXMMImage(void)
{
    if (m_pMemory != NULL)
    {
        // free the memory pages
        ::VirtualFree(m_pMemory, 0, MEM_RELEASE);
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
    uint8* pDst = pDIB;
    for (int j = 0; j < m_nHeight; j++)
    {
        for (int i = 0; i < m_nWidth; i++)
        {
            int d = i * 4;
            int s = i;
            pDst[d] = (uint8)(pSrc[s] >> 6);
            s += m_nPaddedWidth;
            pDst[d + 1] = (uint8)(pSrc[s] >> 6);
            s += m_nPaddedWidth;
            pDst[d + 2] = (uint8)(pSrc[s] >> 6);
            pDst[d + 3] = 0xFF;
        }
        pSrc += (size_t)3 * (size_t)m_nPaddedWidth;
        pDst += (size_t)m_nWidth * 4;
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

    // Allocate memory aligned on page boundaries
    m_pMemory =
        ::VirtualAlloc(NULL,      // let the call determine the start address
                       nMemSize,  // the size
                       MEM_RESERVE | MEM_COMMIT,  // I want that memory, now
                       PAGE_READWRITE);           // need both read and write
}
