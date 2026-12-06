#pragma once

class CSvgDocument
{
public:
    ~CSvgDocument();

    // Parses an SVG or gzip-compressed SVGZ buffer and computes its logical
    // pixel dimensions. Returns NULL on failure.
    static CSvgDocument* CreateFromBuffer(const void* buffer,
                                          int sizebytes,
                                          COLORREF bgColor,
                                          bool& outOfMemory);

    int OrigWidth() const;
    int OrigHeight() const;
    double DocWidth() const;
    double DocHeight() const;

    // Last vector rasterization time in milliseconds (used to decide whether
    // interactive low-Q zoom previews can render vectors live).
    double LastRenderTimeMs() const;

    // Renders the full logical image (OrigWidth() x OrigHeight()) into a new
    // top-down 32bpp BGRA pixel buffer (allocated with new[]).
    void* RenderFull(bool& outOfMemory);
    void* RenderFullWithAlpha(bool& outOfMemory);

    // Renders the full logical image scaled cleanly to targetSize into a new
    // top-down 32bpp BGRA pixel buffer (allocated with new[]).
    void* RenderScaled(CSize targetSize);
    void* RenderScaledWithAlpha(CSize targetSize);

    // Renders a clipped sub-rectangle of the logical image scaled to
    // fullTargetSize into a new top-down 32bpp BGRA pixel buffer (allocated
    // with new[]). Optional dRotation is in radians clockwise around the
    // center of fullTargetSize.
    void* RenderRegion(CSize fullTargetSize,
                       CSize clippingSize,
                       CPoint targetOffset,
                       double dRotation = 0.0);
    void* RenderRegionWithAlpha(CSize fullTargetSize,
                                CSize clippingSize,
                                CPoint targetOffset,
                                double dRotation = 0.0);

    // Updates the vector-space transform to stay in sync with CJPEGImage
    // operations on original pixels.
    void ApplyRotate90(int nRotation);
    void ApplyMirror(bool bHorizontally);
    void ApplyCrop(const CRect& cropRect);
    void ApplyResize(CSize newSize);

private:
    struct Impl;

    explicit CSvgDocument(Impl* pImpl);
    CSvgDocument(const CSvgDocument&);
    CSvgDocument& operator=(const CSvgDocument&);

    Impl* m_pImpl;
};
