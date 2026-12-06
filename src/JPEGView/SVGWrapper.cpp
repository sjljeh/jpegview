#include "stdafx.h"

#include "SVGWrapper.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <vector>

#pragma warning(push, 0)
#include <lunasvg.h>
#include <zlib.h>
#pragma warning(pop)

#include "Helpers.h"
#include "MaxImageDef.h"

namespace
{

const size_t kMaxDecompressedSvgSize = 64u * 1024u * 1024u;
const size_t kGzipInputChunkSize = 1024u * 1024u;
const size_t kGzipChunkSize = 64u * 1024u;
const unsigned int kPlutoVGMaxSurfaceDim = 32767u;
const unsigned int kSvgLogicalMaxDim = 4096u;
const double kSvgLogicalPixelCap = 16.0 * 1024.0 * 1024.0;
const double kSvgTinyDimThreshold = 16.0;
const double kSvgTinyTargetMaxDim = 256.0;

struct Affine2D
{
    // Maps (x, y) -> (a*x + c*y + e, b*x + d*y + f)
    double a;
    double b;
    double c;
    double d;
    double e;
    double f;
};

Affine2D MakeAffine(double a, double b, double c, double d, double e, double f)
{
    Affine2D m;
    m.a = a;
    m.b = b;
    m.c = c;
    m.d = d;
    m.e = e;
    m.f = f;
    return m;
}

// Composes outer(inner(p)).
Affine2D ComposeAffine(const Affine2D& outer, const Affine2D& inner)
{
    return MakeAffine(outer.a * inner.a + outer.c * inner.b,
                      outer.b * inner.a + outer.d * inner.b,
                      outer.a * inner.c + outer.c * inner.d,
                      outer.b * inner.c + outer.d * inner.d,
                      outer.a * inner.e + outer.c * inner.f + outer.e,
                      outer.b * inner.e + outer.d * inner.f + outer.f);
}

unsigned int MinUInt(unsigned int a, unsigned int b)
{
    return (a < b) ? a : b;
}

uint32_t MinUInt32(uint32_t a, uint32_t b)
{
    return (a < b) ? a : b;
}

double MinDouble(double a, double b)
{
    return (a < b) ? a : b;
}

double MaxDouble(double a, double b)
{
    return (a > b) ? a : b;
}

double ClampDouble(double v, double lo, double hi)
{
    if (v < lo)
    {
        return lo;
    }
    if (v > hi)
    {
        return hi;
    }
    return v;
}

bool IsFiniteAffine(const Affine2D& m)
{
    return std::isfinite(m.a) && std::isfinite(m.b) && std::isfinite(m.c) &&
           std::isfinite(m.d) && std::isfinite(m.e) && std::isfinite(m.f);
}

bool IsGzipBuffer(const unsigned char* pBytes, size_t nSize)
{
    return pBytes != NULL && nSize >= 2 && pBytes[0] == 0x1Fu &&
           pBytes[1] == 0x8Bu;
}

bool DecompressGzip(const unsigned char* pInput,
                    size_t nInputSize,
                    std::vector<char>& output,
                    bool& outOfMemory)
{
    output.clear();
    if (pInput == NULL || nInputSize == 0)
    {
        return false;
    }

    z_stream zs;
    memset(&zs, 0, sizeof(zs));
    zs.zalloc = Z_NULL;
    zs.zfree = Z_NULL;
    zs.opaque = Z_NULL;

    int initRet = inflateInit2(&zs, 16 + MAX_WBITS);
    if (initRet != Z_OK)
    {
        if (initRet == Z_MEM_ERROR)
        {
            outOfMemory = true;
        }
        return false;
    }

    size_t inOffset = 0;
    size_t outTotal = 0;

    for (;;)
    {
        if (zs.avail_in == 0 && inOffset < nInputSize)
        {
            size_t remainingIn = nInputSize - inOffset;
            size_t chunkBytes = (remainingIn > kGzipInputChunkSize)
                                    ? kGzipInputChunkSize
                                    : remainingIn;
            zs.next_in = const_cast<Bytef*>(
                reinterpret_cast<const Bytef*>(pInput + inOffset));
            zs.avail_in = (uInt)chunkBytes;
            inOffset += chunkBytes;
        }

        if (outTotal < kMaxDecompressedSvgSize)
        {
            size_t growBy = kGzipChunkSize;
            size_t remainingCap = kMaxDecompressedSvgSize - outTotal;
            if (growBy > remainingCap)
            {
                growBy = remainingCap;
            }

            try
            {
                output.resize(outTotal + growBy);
            }
            catch (const std::bad_alloc&)
            {
                outOfMemory = true;
                inflateEnd(&zs);
                return false;
            }

            zs.next_out = reinterpret_cast<Bytef*>(output.data() + outTotal);
            zs.avail_out = (uInt)growBy;

            int ret = inflate(&zs, Z_NO_FLUSH);
            size_t produced = growBy - (size_t)zs.avail_out;
            outTotal += produced;

            if (ret == Z_STREAM_END)
            {
                output.resize(outTotal);
                inflateEnd(&zs);
                return true;
            }
            if (ret == Z_MEM_ERROR)
            {
                outOfMemory = true;
                inflateEnd(&zs);
                return false;
            }
            if (ret != Z_OK)
            {
                inflateEnd(&zs);
                return false;
            }
            if (produced == 0 && zs.avail_in == 0 && inOffset >= nInputSize)
            {
                inflateEnd(&zs);
                return false;
            }
        }
        else
        {
            // Output reached the safety cap; verify whether only trailer bytes
            // remain or whether the stream tries to emit additional data.
            unsigned char probeByte = 0;
            zs.next_out = reinterpret_cast<Bytef*>(&probeByte);
            zs.avail_out = 1;

            int ret = inflate(&zs, Z_NO_FLUSH);
            if (ret == Z_STREAM_END && zs.avail_out == 1)
            {
                output.resize(outTotal);
                inflateEnd(&zs);
                return true;
            }
            if (ret == Z_OK && zs.avail_out == 1 &&
                (zs.avail_in > 0 || inOffset < nInputSize))
            {
                continue;
            }
            if (ret == Z_MEM_ERROR ||
                ((ret == Z_OK || ret == Z_STREAM_END) && zs.avail_out == 0))
            {
                outOfMemory = true;
            }
            inflateEnd(&zs);
            return false;
        }
    }
}

bool ComputeLogicalSvgSize(double docWidth,
                           double docHeight,
                           int& outWidth,
                           int& outHeight)
{
    outWidth = 0;
    outHeight = 0;
    if (!std::isfinite(docWidth) || !std::isfinite(docHeight) ||
        docWidth <= 0.0 || docHeight <= 0.0)
    {
        return false;
    }

    const unsigned int maxDimU = MinUInt(
        MinUInt(MAX_IMAGE_DIMENSION, kPlutoVGMaxSurfaceDim), kSvgLogicalMaxDim);
    const double maxDim = (double)maxDimU;
    const double maxPixels =
        MinDouble((double)MAX_IMAGE_PIXELS, kSvgLogicalPixelCap);

    double logicalW = docWidth;
    double logicalH = docHeight;

    // Normalize tiny fractional viewBoxes (e.g. viewBox="0 0 1 0.5") so
    // integer rounding of the logical pixel size preserves aspect ratio.
    if (logicalW < kSvgTinyDimThreshold || logicalH < kSvgTinyDimThreshold)
    {
        double largest = MaxDouble(logicalW, logicalH);
        if (largest > 0.0 && largest < kSvgTinyTargetMaxDim)
        {
            double upScale = kSvgTinyTargetMaxDim / largest;
            logicalW *= upScale;
            logicalH *= upScale;
        }
    }

    // Clamp oversized intrinsic dimensions proportionally to keep initial
    // rasterization memory bounded; vector zoom still scales crisply beyond.
    if (logicalW > maxDim || logicalH > maxDim)
    {
        double downScale = MinDouble(maxDim / logicalW, maxDim / logicalH);
        logicalW *= downScale;
        logicalH *= downScale;
    }

    double pixelCount = logicalW * logicalH;
    if (!std::isfinite(pixelCount) || pixelCount <= 0.0)
    {
        return false;
    }
    if (pixelCount > maxPixels)
    {
        double areaScale = std::sqrt(maxPixels / pixelCount);
        logicalW *= areaScale;
        logicalH *= areaScale;
    }

    int w = (int)ClampDouble(std::ceil(logicalW), 1.0, maxDim);
    int h = (int)ClampDouble(std::ceil(logicalH), 1.0, maxDim);

    while ((uint64_t)w * (uint64_t)h > (uint64_t)MAX_IMAGE_PIXELS)
    {
        if (w >= h && w > 1)
        {
            w--;
        }
        else if (h > 1)
        {
            h--;
        }
        else
        {
            return false;
        }
    }

    if ((size_t)w > (SIZE_MAX / 4u) / (size_t)h)
    {
        return false;
    }

    outWidth = w;
    outHeight = h;
    return true;
}

void* RasterizeDocumentToBGRA(const lunasvg::Document& doc,
                              int width,
                              int height,
                              const Affine2D& matrix,
                              COLORREF bgColor,
                              bool& outOfMemory,
                              bool bPreserveAlpha = false)
{
    outOfMemory = false;
    if (width <= 0 || height <= 0 ||
        (unsigned int)width > kPlutoVGMaxSurfaceDim ||
        (unsigned int)height > kPlutoVGMaxSurfaceDim ||
        (unsigned int)width > MAX_IMAGE_DIMENSION ||
        (unsigned int)height > MAX_IMAGE_DIMENSION ||
        (uint64_t)width * (uint64_t)height > (uint64_t)MAX_IMAGE_PIXELS ||
        !IsFiniteAffine(matrix))
    {
        return NULL;
    }

    if ((size_t)width > (SIZE_MAX / 4u) / (size_t)height)
    {
        outOfMemory = true;
        return NULL;
    }

    const size_t pixelCount = (size_t)width * (size_t)height;
    const size_t totalBytes = pixelCount * 4u;
    unsigned char* pPixelData = new (std::nothrow) unsigned char[totalBytes];
    if (pPixelData == NULL)
    {
        outOfMemory = true;
        return NULL;
    }

    const uint32_t bgR = (uint32_t)GetRValue(bgColor);
    const uint32_t bgG = (uint32_t)GetGValue(bgColor);
    const uint32_t bgB = (uint32_t)GetBValue(bgColor);
    // lunasvg::Bitmap::clear takes 0xRRGGBBAA; opaque alpha keeps the surface
    // non-zero even for pure black and composites SVG artwork directly onto
    // the background color. When preserving alpha, clear to fully transparent.
    const uint32_t lunaBgColor =
        bPreserveAlpha ? 0x00000000u
                       : ((bgR << 24) | (bgG << 16) | (bgB << 8) | 0xFFu);

    lunasvg::Bitmap bitmap(pPixelData, width, height, width * 4);
    if (bitmap.isNull())
    {
        delete[] pPixelData;
        outOfMemory = true;
        return NULL;
    }

    bitmap.clear(lunaBgColor);
    lunasvg::Matrix lunaMatrix((float)matrix.a, (float)matrix.b,
                               (float)matrix.c, (float)matrix.d,
                               (float)matrix.e, (float)matrix.f);
    doc.render(bitmap, lunaMatrix);

    // On little-endian Windows, lunasvg's ARGB32_Premultiplied uint32_t pixels
    // are already stored in memory as [B, G, R, A].
    if (bPreserveAlpha)
    {
        // Un-premultiply into straight BGRA.
        for (size_t i = 0; i < pixelCount; i++)
        {
            unsigned char* pPx = pPixelData + i * 4u;
            uint32_t a = pPx[3];
            if (a == 0u)
            {
                pPx[0] = 0u;
                pPx[1] = 0u;
                pPx[2] = 0u;
            }
            else if (a < 255u)
            {
                pPx[0] = (unsigned char)MinUInt32(
                    255u, ((uint32_t)pPx[0] * 255u + (a >> 1)) / a);
                pPx[1] = (unsigned char)MinUInt32(
                    255u, ((uint32_t)pPx[1] * 255u + (a >> 1)) / a);
                pPx[2] = (unsigned char)MinUInt32(
                    255u, ((uint32_t)pPx[2] * 255u + (a >> 1)) / a);
            }
        }
    }
    else
    {
        // Finalize any translucent pixels onto bgColor with opaque alpha for
        // JPEGView's 32bpp DIB layout.
        for (size_t i = 0; i < pixelCount; i++)
        {
            unsigned char* pPx = pPixelData + i * 4u;
            uint32_t a = pPx[3];
            if (a < 255u)
            {
                uint32_t b = pPx[0];
                uint32_t g = pPx[1];
                uint32_t r = pPx[2];
                uint32_t invA = 255u - a;
                pPx[0] = (unsigned char)MinUInt32(
                    255u, b + (bgB * invA + 127u) / 255u);
                pPx[1] = (unsigned char)MinUInt32(
                    255u, g + (bgG * invA + 127u) / 255u);
                pPx[2] = (unsigned char)MinUInt32(
                    255u, r + (bgR * invA + 127u) / 255u);
                pPx[3] = 0xFFu;
            }
        }
    }

    return pPixelData;
}

}  // namespace

struct CSvgDocument::Impl
{
    std::unique_ptr<lunasvg::Document> doc;
    double docWidth;
    double docHeight;
    int origWidth;
    int origHeight;
    COLORREF bgColor;
    Affine2D docToLogical;
    double lastRenderMs;
};

CSvgDocument::CSvgDocument(Impl* pImpl) : m_pImpl(pImpl)
{
}

CSvgDocument::~CSvgDocument()
{
    delete m_pImpl;
    m_pImpl = NULL;
}

CSvgDocument* CSvgDocument::CreateFromBuffer(const void* buffer,
                                             int sizebytes,
                                             COLORREF bgColor,
                                             bool& outOfMemory)
{
    outOfMemory = false;
    if (buffer == NULL || sizebytes <= 0)
    {
        return NULL;
    }

    const unsigned char* pRawBytes = static_cast<const unsigned char*>(buffer);
    size_t nRawSize = (size_t)sizebytes;

    std::vector<char> decompressed;
    const char* pSvgData = static_cast<const char*>(buffer);
    size_t nSvgLength = nRawSize;

    if (IsGzipBuffer(pRawBytes, nRawSize))
    {
        if (!DecompressGzip(pRawBytes, nRawSize, decompressed, outOfMemory))
        {
            return NULL;
        }
        if (decompressed.empty())
        {
            return NULL;
        }
        pSvgData = decompressed.data();
        nSvgLength = decompressed.size();
    }

    std::unique_ptr<lunasvg::Document> doc =
        lunasvg::Document::loadFromData(pSvgData, nSvgLength);
    if (!doc)
    {
        return NULL;
    }

    doc->updateLayout();

    double docW = (double)doc->width();
    double docH = (double)doc->height();
    int origW = 0;
    int origH = 0;
    if (!ComputeLogicalSvgSize(docW, docH, origW, origH))
    {
        return NULL;
    }

    Impl* pImpl = new (std::nothrow) Impl();
    if (pImpl == NULL)
    {
        outOfMemory = true;
        return NULL;
    }

    pImpl->doc = std::move(doc);
    pImpl->docWidth = docW;
    pImpl->docHeight = docH;
    pImpl->origWidth = origW;
    pImpl->origHeight = origH;
    pImpl->bgColor = bgColor;
    pImpl->docToLogical = MakeAffine((double)origW / docW, 0.0, 0.0,
                                     (double)origH / docH, 0.0, 0.0);
    pImpl->lastRenderMs = 0.0;

    CSvgDocument* pResult = new (std::nothrow) CSvgDocument(pImpl);
    if (pResult == NULL)
    {
        delete pImpl;
        outOfMemory = true;
        return NULL;
    }
    return pResult;
}

int CSvgDocument::OrigWidth() const
{
    return (m_pImpl != NULL) ? m_pImpl->origWidth : 0;
}

int CSvgDocument::OrigHeight() const
{
    return (m_pImpl != NULL) ? m_pImpl->origHeight : 0;
}

double CSvgDocument::DocWidth() const
{
    return (m_pImpl != NULL) ? m_pImpl->docWidth : 0.0;
}

double CSvgDocument::DocHeight() const
{
    return (m_pImpl != NULL) ? m_pImpl->docHeight : 0.0;
}

double CSvgDocument::LastRenderTimeMs() const
{
    return (m_pImpl != NULL) ? m_pImpl->lastRenderMs : 0.0;
}

void* CSvgDocument::RenderFull(bool& outOfMemory)
{
    outOfMemory = false;
    if (m_pImpl == NULL || !m_pImpl->doc || m_pImpl->origWidth <= 0 ||
        m_pImpl->origHeight <= 0)
    {
        return NULL;
    }

    double dStart = Helpers::GetExactTickCount();
    void* pPixels = RasterizeDocumentToBGRA(
        *m_pImpl->doc, m_pImpl->origWidth, m_pImpl->origHeight,
        m_pImpl->docToLogical, m_pImpl->bgColor, outOfMemory);
    double dElapsed = Helpers::GetExactTickCount() - dStart;
    if (pPixels != NULL &&
        (uint64_t)m_pImpl->origWidth * (uint64_t)m_pImpl->origHeight >= 65536u)
    {
        m_pImpl->lastRenderMs = dElapsed;
    }
    return pPixels;
}

void* CSvgDocument::RenderFullWithAlpha(bool& outOfMemory)
{
    outOfMemory = false;
    if (m_pImpl == NULL || !m_pImpl->doc || m_pImpl->origWidth <= 0 ||
        m_pImpl->origHeight <= 0)
    {
        return NULL;
    }

    return RasterizeDocumentToBGRA(*m_pImpl->doc, m_pImpl->origWidth,
                                   m_pImpl->origHeight, m_pImpl->docToLogical,
                                   m_pImpl->bgColor, outOfMemory, true);
}

void* CSvgDocument::RenderScaled(CSize targetSize)
{
    if (m_pImpl == NULL || !m_pImpl->doc || m_pImpl->origWidth <= 0 ||
        m_pImpl->origHeight <= 0 || targetSize.cx <= 0 || targetSize.cy <= 0)
    {
        return NULL;
    }

    double scaleX = (double)targetSize.cx / (double)m_pImpl->origWidth;
    double scaleY = (double)targetSize.cy / (double)m_pImpl->origHeight;
    Affine2D view = MakeAffine(scaleX, 0.0, 0.0, scaleY, 0.0, 0.0);
    Affine2D total = ComposeAffine(view, m_pImpl->docToLogical);

    bool bOutOfMemory = false;
    return RasterizeDocumentToBGRA(*m_pImpl->doc, targetSize.cx, targetSize.cy,
                                   total, m_pImpl->bgColor, bOutOfMemory,
                                   false);
}

void* CSvgDocument::RenderScaledWithAlpha(CSize targetSize)
{
    if (m_pImpl == NULL || !m_pImpl->doc || m_pImpl->origWidth <= 0 ||
        m_pImpl->origHeight <= 0 || targetSize.cx <= 0 || targetSize.cy <= 0)
    {
        return NULL;
    }

    double scaleX = (double)targetSize.cx / (double)m_pImpl->origWidth;
    double scaleY = (double)targetSize.cy / (double)m_pImpl->origHeight;
    Affine2D view = MakeAffine(scaleX, 0.0, 0.0, scaleY, 0.0, 0.0);
    Affine2D total = ComposeAffine(view, m_pImpl->docToLogical);

    bool bOutOfMemory = false;
    return RasterizeDocumentToBGRA(*m_pImpl->doc, targetSize.cx, targetSize.cy,
                                   total, m_pImpl->bgColor, bOutOfMemory, true);
}

void* CSvgDocument::RenderRegionWithAlpha(CSize fullTargetSize,
                                          CSize clippingSize,
                                          CPoint targetOffset,
                                          double dRotation)
{
    if (m_pImpl == NULL || !m_pImpl->doc || m_pImpl->origWidth <= 0 ||
        m_pImpl->origHeight <= 0 || fullTargetSize.cx <= 0 ||
        fullTargetSize.cy <= 0 || clippingSize.cx <= 0 || clippingSize.cy <= 0)
    {
        return NULL;
    }

    double scaleX = (double)fullTargetSize.cx / (double)m_pImpl->origWidth;
    double scaleY = (double)fullTargetSize.cy / (double)m_pImpl->origHeight;

    Affine2D view;
    if (fabs(dRotation) <= 1e-6)
    {
        view = MakeAffine(scaleX, 0.0, 0.0, scaleY, -(double)targetOffset.x,
                          -(double)targetOffset.y);
    }
    else
    {
        double cx = (double)fullTargetSize.cx * 0.5;
        double cy = (double)fullTargetSize.cy * 0.5;
        double cosA = cos(dRotation);
        double sinA = sin(dRotation);
        Affine2D toCenter = MakeAffine(scaleX, 0.0, 0.0, scaleY, -cx, -cy);
        Affine2D rot =
            MakeAffine(cosA, sinA, -sinA, cosA, cx - (double)targetOffset.x,
                       cy - (double)targetOffset.y);
        view = ComposeAffine(rot, toCenter);
    }

    Affine2D total = ComposeAffine(view, m_pImpl->docToLogical);
    bool bOutOfMemory = false;
    return RasterizeDocumentToBGRA(*m_pImpl->doc, clippingSize.cx,
                                   clippingSize.cy, total, m_pImpl->bgColor,
                                   bOutOfMemory, true);
}

void* CSvgDocument::RenderRegion(CSize fullTargetSize,
                                 CSize clippingSize,
                                 CPoint targetOffset,
                                 double dRotation)
{
    if (m_pImpl == NULL || !m_pImpl->doc || m_pImpl->origWidth <= 0 ||
        m_pImpl->origHeight <= 0 || fullTargetSize.cx <= 0 ||
        fullTargetSize.cy <= 0 || clippingSize.cx <= 0 || clippingSize.cy <= 0)
    {
        return NULL;
    }

    double scaleX = (double)fullTargetSize.cx / (double)m_pImpl->origWidth;
    double scaleY = (double)fullTargetSize.cy / (double)m_pImpl->origHeight;

    Affine2D view;
    if (fabs(dRotation) <= 1e-6)
    {
        view = MakeAffine(scaleX, 0.0, 0.0, scaleY, -(double)targetOffset.x,
                          -(double)targetOffset.y);
    }
    else
    {
        double cx = (double)fullTargetSize.cx * 0.5;
        double cy = (double)fullTargetSize.cy * 0.5;
        double cosA = cos(dRotation);
        double sinA = sin(dRotation);
        Affine2D toCenter = MakeAffine(scaleX, 0.0, 0.0, scaleY, -cx, -cy);
        Affine2D rot =
            MakeAffine(cosA, sinA, -sinA, cosA, cx - (double)targetOffset.x,
                       cy - (double)targetOffset.y);
        view = ComposeAffine(rot, toCenter);
    }

    Affine2D total = ComposeAffine(view, m_pImpl->docToLogical);

    double dStart = Helpers::GetExactTickCount();
    bool bOutOfMemory = false;
    void* pPixels =
        RasterizeDocumentToBGRA(*m_pImpl->doc, clippingSize.cx, clippingSize.cy,
                                total, m_pImpl->bgColor, bOutOfMemory);
    double dElapsed = Helpers::GetExactTickCount() - dStart;
    if (pPixels != NULL &&
        (uint64_t)clippingSize.cx * (uint64_t)clippingSize.cy >= 65536u)
    {
        m_pImpl->lastRenderMs = dElapsed;
    }
    return pPixels;
}

void CSvgDocument::ApplyRotate90(int nRotation)
{
    if (m_pImpl == NULL)
    {
        return;
    }
    int norm = ((nRotation % 360) + 360) % 360;
    double w = (double)m_pImpl->origWidth;
    double h = (double)m_pImpl->origHeight;
    if (norm == 90)
    {
        Affine2D xform = MakeAffine(0.0, 1.0, -1.0, 0.0, h, 0.0);
        m_pImpl->docToLogical = ComposeAffine(xform, m_pImpl->docToLogical);
        int tmp = m_pImpl->origWidth;
        m_pImpl->origWidth = m_pImpl->origHeight;
        m_pImpl->origHeight = tmp;
    }
    else if (norm == 180)
    {
        Affine2D xform = MakeAffine(-1.0, 0.0, 0.0, -1.0, w, h);
        m_pImpl->docToLogical = ComposeAffine(xform, m_pImpl->docToLogical);
    }
    else if (norm == 270)
    {
        Affine2D xform = MakeAffine(0.0, -1.0, 1.0, 0.0, 0.0, w);
        m_pImpl->docToLogical = ComposeAffine(xform, m_pImpl->docToLogical);
        int tmp = m_pImpl->origWidth;
        m_pImpl->origWidth = m_pImpl->origHeight;
        m_pImpl->origHeight = tmp;
    }
}

void CSvgDocument::ApplyMirror(bool bHorizontally)
{
    if (m_pImpl == NULL)
    {
        return;
    }
    Affine2D xform =
        bHorizontally
            ? MakeAffine(-1.0, 0.0, 0.0, 1.0, (double)m_pImpl->origWidth, 0.0)
            : MakeAffine(1.0, 0.0, 0.0, -1.0, 0.0, (double)m_pImpl->origHeight);
    m_pImpl->docToLogical = ComposeAffine(xform, m_pImpl->docToLogical);
}

void CSvgDocument::ApplyCrop(const CRect& cropRect)
{
    if (m_pImpl == NULL || cropRect.Width() <= 0 || cropRect.Height() <= 0)
    {
        return;
    }
    Affine2D xform = MakeAffine(1.0, 0.0, 0.0, 1.0, -(double)cropRect.left,
                                -(double)cropRect.top);
    m_pImpl->docToLogical = ComposeAffine(xform, m_pImpl->docToLogical);
    m_pImpl->origWidth = cropRect.Width();
    m_pImpl->origHeight = cropRect.Height();
}

void CSvgDocument::ApplyResize(CSize newSize)
{
    if (m_pImpl == NULL || m_pImpl->origWidth <= 0 ||
        m_pImpl->origHeight <= 0 || newSize.cx <= 0 || newSize.cy <= 0)
    {
        return;
    }
    double scaleX = (double)newSize.cx / (double)m_pImpl->origWidth;
    double scaleY = (double)newSize.cy / (double)m_pImpl->origHeight;
    Affine2D xform = MakeAffine(scaleX, 0.0, 0.0, scaleY, 0.0, 0.0);
    m_pImpl->docToLogical = ComposeAffine(xform, m_pImpl->docToLogical);
    m_pImpl->origWidth = newSize.cx;
    m_pImpl->origHeight = newSize.cy;
}
