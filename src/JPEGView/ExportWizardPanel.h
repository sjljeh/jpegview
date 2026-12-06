#pragma once

#include "Panel.h"
#include "ExportOptions.h"
#include "ExportEstimator.h"
#include <vector>

// Callback notified whenever any option changes inside CExportWizardPanel.
typedef void ExportOptionsChangedHandler(void* pContext, bool bGeometryChanged);

// Pure-GDI unified floating panel for Export Processed Image (Wizard).
// Displays format tabs at top, generic options on the left column, dynamic
// codec-specific options on the right column, an async size + SSIMULACRA2
// estimator strip, and action buttons at the bottom.
class CExportWizardPanel : public CPanel
{
public:
    enum
    {
        ID_btnFmtJPEG = 100,
        ID_btnFmtPNG,
        ID_btnFmtWEBP,
        ID_btnFmtJXL,
        ID_btnFmtTIFF,
        ID_btnFmtBMP,
        ID_btnFmtQOI,
        ID_txtCustomW,
        ID_txtCustomH,
        ID_btnEstimateNow,
        ID_btnResetDefaults,
        ID_btnExport,
        ID_btnCancel,
        ID_btnClose
    };

    CExportWizardPanel(HWND hWnd,
                       INotifiyMouseCapture* pNotifyMouseCapture,
                       CExportOptions* pOptions,
                       ExportOptionsChangedHandler* pOnChanged,
                       void* pContext);
    virtual ~CExportWizardPanel();

    CButtonCtrl* GetBtnFormat(EExportFormat eFmt)
    {
        return GetControl<CButtonCtrl*>(ID_btnFmtJPEG + (int)eFmt);
    }
    CButtonCtrl* GetBtnEstimateNow()
    {
        return GetControl<CButtonCtrl*>(ID_btnEstimateNow);
    }
    CButtonCtrl* GetBtnResetDefaults()
    {
        return GetControl<CButtonCtrl*>(ID_btnResetDefaults);
    }
    CButtonCtrl* GetBtnExport()
    {
        return GetControl<CButtonCtrl*>(ID_btnExport);
    }
    CButtonCtrl* GetBtnCancel()
    {
        return GetControl<CButtonCtrl*>(ID_btnCancel);
    }
    CButtonCtrl* GetBtnClose()
    {
        return GetControl<CButtonCtrl*>(ID_btnClose);
    }

    // Updates source image metadata shown in the header and option constraints.
    void SetSourceInfo(CSize origSize,
                       CSize screenSize,
                       __int64 nSourceFileBytes,
                       bool bSourceHasAlpha,
                       bool bSourceIsJpeg,
                       int nInputJpegQuality,
                       TJSAMP eInputJpegSubsampling,
                       bool bHasExif,
                       bool bHasComment);

    // Updates the async estimator readout strip.
    void SetEstimateDisplay(EExportEstimateStatus eStatus,
                            size_t nEstBytes,
                            bool bHasSSIM2,
                            bool bIsLossless,
                            double dSSIM2Score,
                            double dTotalMs);

    // Rebuilds row definitions from *m_pOptions and refreshes layout.
    void SyncFromOptions();

    // Commits any active inline text edit (custom width/height) before export.
    void CommitTextEdits();

    virtual CRect PanelRect();
    virtual void RequestRepositioning();
    virtual void OnPaint(CDC& dc, const CPoint& offset);
    virtual bool OnMouseLButton(EMouseEvent eMouseEvent, int nX, int nY);
    virtual bool OnMouseMove(int nX, int nY);
    virtual bool MouseCursorCaptured();

protected:
    virtual void RepositionAll();

private:
    enum ERowKind
    {
        RK_Header,
        RK_Toggle,
        RK_Cycler,
        RK_Slider,
        RK_CustomDimSlot,
        RK_Info
    };

    enum EFieldId
    {
        FLD_None = 0,
        // Generic
        FLD_Scope,
        FLD_CustomDims,
        FLD_LockAR,
        FLD_ResizeFilter,
        FLD_ApplyProcessing,
        FLD_PreserveAlpha,
        FLD_FlattenBg,
        FLD_KeepEXIF,
        FLD_StripGPS,
        FLD_UpdateThumb,
        FLD_KeepComment,
        FLD_CreateParamDB,
        // JPEG
        FLD_JpegMatchInput,
        FLD_JpegQuality,
        FLD_JpegSubsampling,
        FLD_JpegProgressive,
        FLD_JpegOptimizeHuffman,
        FLD_JpegArithmetic,
        FLD_JpegFastDCT,
        FLD_JpegKeepJFIF,
        // PNG
        FLD_PngCompression,
        FLD_PngFilter,
        FLD_PngStrategy,
        FLD_PngInterlaced,
        // WebP
        FLD_WebpMode,
        FLD_WebpQuality,
        FLD_WebpNearLossless,
        FLD_WebpMethod,
        FLD_WebpPreset,
        FLD_WebpAlphaQuality,
        FLD_WebpSnsStrength,
        FLD_WebpFilterStrength,
        FLD_WebpPasses,
        FLD_WebpSharpYUV,
        FLD_WebpAutofilter,
        FLD_WebpExact,
        // JXL
        FLD_JxlMode,
        FLD_JxlQuality,
        FLD_JxlEffort,
        FLD_JxlDecodingSpeed,
        FLD_JxlModularMode,
        FLD_JxlEpf,
        FLD_JxlGaborish,
        FLD_JxlProgressiveAC,
        FLD_JxlBrotliEffort,
        FLD_JxlKeepInvisible,
        // TIFF
        FLD_TiffCompression,
        // BMP
        FLD_BmpBitDepth,
        // QOI
        FLD_QoiColorspace
    };

    struct RowItem
    {
        ERowKind Kind;
        EFieldId Field;
        CString Label;
        CString ValueText;
        bool BoolVal;
        int IntVal;
        int MinVal;
        int MaxVal;
        int DefaultVal;
        bool Enabled;
        CRect Rect;
        CRect InteractiveRect;
    };

    void RebuildRows();
    void LayoutRows();
    bool ApplySliderX(RowItem& row, int nX);
    void HandleRowClick(RowItem& row, int nX, bool bDoubleClick);
    void CycleField(EFieldId field, int nDelta);
    void ToggleField(EFieldId field);
    bool SetSliderField(EFieldId field, int nNewValue);
    void NotifyChanged(bool bGeometryChanged);

    void DrawBorderedText(CDC& dc,
                          LPCWSTR sText,
                          const CRect& rect,
                          COLORREF color,
                          UINT nFlags) const;
    void DrawRow(CDC& dc,
                 const RowItem& row,
                 const CPoint& offset,
                 bool bHovered,
                 bool bDragging) const;
    void DrawCheckbox(CDC& dc,
                      const CRect& box,
                      bool bChecked,
                      bool bHighlight,
                      bool bEnabled) const;

    static void PaintCloseBtn(void* pContext, const CRect& rect, CDC& dc);
    static bool OnCustomWidthChanged(void* pContext,
                                     CTextCtrl& sender,
                                     LPCWSTR sChangedText);
    static bool OnCustomHeightChanged(void* pContext,
                                      CTextCtrl& sender,
                                      LPCWSTR sChangedText);
    static void OnFormatBtnPressed(void* pContext,
                                   int nParameter,
                                   CButtonCtrl& sender);

    CExportOptions* m_pOptions;
    ExportOptionsChangedHandler* m_pOnChanged;
    void* m_pContext;

    CSize m_origSize;
    CSize m_screenSize;
    __int64 m_nSourceFileBytes;
    bool m_bSourceHasAlpha;
    bool m_bSourceIsJpeg;
    int m_nInputJpegQuality;
    TJSAMP m_eInputJpegSubsampling;
    bool m_bHasExif;
    bool m_bHasComment;

    EExportEstimateStatus m_eEstStatus;
    size_t m_nEstBytes;
    bool m_bEstHasSSIM2;
    bool m_bEstIsLossless;
    double m_dEstSSIM2Score;
    double m_dEstTotalMs;

    CRect m_clientRect;
    CRect m_panelRect;
    CRect m_headerRect;
    CRect m_leftColRect;
    CRect m_rightColRect;
    CRect m_estBarRect;
    CRect m_footerRect;

    std::vector<RowItem> m_leftRows;
    std::vector<RowItem> m_rightRows;

    int m_nHoverCol;  // -1 none, 0 left, 1 right
    int m_nHoverRow;
    int m_nDragCol;  // -1 none, 0 left, 1 right
    int m_nDragRow;
    bool m_bDragChanged;

    int m_nBorder;
    int m_nGap;
    int m_nRowH;
    int m_nHeaderH;
    int m_nFormatBarH;
    int m_nEstBarH;
    int m_nFooterH;
    mutable HFONT m_hBoldFont;
};
