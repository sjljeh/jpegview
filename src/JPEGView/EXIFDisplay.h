#pragma once

#include "EXIFReader.h"
#include "Panel.h"

class CHistogram;

// Displays EXIF information on the screen (used when F2 is pressed)
class CEXIFDisplay : public CPanel
{
public:
    // IDs of the controls on this panel
    enum
    {
        ID_btnShowHideHistogram,
        ID_btnClose,
        ID_urlLocation
    };

public:
    CEXIFDisplay(HWND hWnd, INotifiyMouseCapture* pNotifyMouseCapture);
    ~CEXIFDisplay();

    // Methods to create the image and EXIF data information lines
    void ClearTexts();
    void AddPrefix(LPCWSTR sPrefix);
    void AddTitle(LPCWSTR sTitle);
    void SetComment(LPCWSTR sComment);
    void SetGPSLocation(LPCWSTR sLocation, LPCWSTR sURL);
    void AddLine(LPCWSTR sDescription, LPCWSTR sValue, bool valueIsURL = false);
    void AddLine(LPCWSTR sDescription, double dValue, int nDigits);
    void AddLine(LPCWSTR sDescription, int nValue);
    void AddLine(LPCWSTR sDescription,
                 const SYSTEMTIME& time);  // time is in local time
    void AddLine(LPCWSTR sDescription,
                 const FILETIME& time);  // file time is in UTC
    void AddLine(LPCWSTR sDescription, const Rational& number);

    void SetPosition(CPoint pos)
    {
        m_pos = pos;
        RepositionAll();
    }
    virtual CRect PanelRect();
    virtual void RequestRepositioning();
    virtual void OnPaint(CDC& dc, const CPoint& offset);

    void SetShowHistogram(bool bShow)
    {
        m_bShowHistogram = bShow;
        RepositionAll();
    }
    bool GetShowHistogram()
    {
        return m_bShowHistogram;
    }

    // Note: The histogram is now owned by the panel
    void SetHistogram(const CHistogram* pHistogram)
    {
        m_pHistogram = pHistogram;
    }

protected:
    virtual void RepositionAll();

private:
    struct TextLine
    {
        TextLine(LPCWSTR desc, LPCWSTR value, bool valueIsURL = false)
        {
            Desc = desc;
            Value = value;
            ValueIsURL = valueIsURL;
        }

        LPCWSTR Desc;
        LPCWSTR Value;
        bool ValueIsURL;
    };

    bool m_bShowHistogram;
    int m_nGap;
    int m_nTab1;
    int m_nLineHeight;
    int m_nTitleWidth;
    int m_nTitleHeight;
    int m_nPrefixLength;
    CSize m_nNoHistogramSize;
    CPoint m_pos;
    CSize m_size;
    HFONT m_hTitleFont;
    WCHAR* m_sPrefix;
    WCHAR* m_sTitle;
    WCHAR* m_sComment;
    int m_nCommentHeight;
    int m_nVisibleLines;
    std::list<TextLine> m_lines;
    const CHistogram* m_pHistogram;
    bool m_titleIsSingleLine;

    void PaintHistogram(CDC& dc, int nXStart, int nYBaseLine);

    static void PaintShowHistogramBtn(void* pContext,
                                      const CRect& rect,
                                      CDC& dc);
    static void PaintCloseBtn(void* pContext, const CRect& rect, CDC& dc);
    static LPCWSTR ShowHistogramTooltip(void* pContext);
};
