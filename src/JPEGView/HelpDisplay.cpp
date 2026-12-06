#include "stdafx.h"
#include "HelpDisplay.h"
#include "HelpersGUI.h"
#include "NLS.h"

static const COLORREF colorLines = RGB(0, 0, 0);
static const COLORREF colorInfo = RGB(0, 128, 0);
static const COLORREF colorInfoLight = RGB(160, 0, 0);

CHelpDisplay::CHelpDisplay(CDC& dc) : m_dc(dc)
{
    m_fScaling = HelpersGUI::ScreenScaling;
    CSize size;
    HelpersGUI::SelectDefaultGUIFont(dc);
    dc.GetTextExtent(L"teststring", 10, &size);
    m_nTab1 = (int)(size.cx * 2.1f);
    m_nTab2 = (int)(size.cx * 4.2f);
    m_nSizeX = m_nSizeY = m_nIncY = 0;
}

CHelpDisplay::~CHelpDisplay()
{
}

void CHelpDisplay::AddLine(LPCWSTR sLine)
{
    AddTextLine(colorLines, colorInfo, sLine, NULL, NULL);
}

bool CHelpDisplay::AddLine(LPCWSTR sKey, LPCWSTR sHelp)
{
    if (sKey != NULL && wcscmp(sKey, L"n.a.") != 0)
    {
        AddTextLine(colorLines, colorInfo, sKey, NULL, sHelp);
        return true;
    }
    return false;
}

bool CHelpDisplay::AddLineInfo(LPCWSTR sKey, LPCWSTR sInfo, LPCWSTR sHelp)
{
    if (sKey != NULL && wcscmp(sKey, L"n.a.") != 0)
    {
        AddTextLine(colorLines, colorInfo, sKey, sInfo, sHelp);
        return true;
    }
    return false;
}

bool CHelpDisplay::AddLineInfo(LPCWSTR sKey, bool bInfo, LPCWSTR sHelp)
{
    if (sKey != NULL && wcscmp(sKey, L"n.a.") != 0)
    {
        AddTextLine(colorLines, bInfo ? colorInfoLight : colorInfo, sKey,
                    bInfo ? CNLS::GetString(L"on") : CNLS::GetString(L"off"),
                    sHelp);
        return true;
    }
    return false;
}

CSize CHelpDisplay::GetSize()
{
    // Measure
    HelpersGUI::SelectDefaultGUIFont(m_dc);
    m_nSizeX = 0;
    m_nSizeY = 0;
    m_nIncY = 0;
    std::list<TextLine>::iterator iter;
    for (iter = m_lines.begin(); iter != m_lines.end(); iter++)
    {
        CSize size;
        m_dc.GetTextExtent(iter->Key, iter->Key.GetLength(), &size);
        m_nSizeX = max(m_nSizeX, size.cx);
        if (m_nIncY == 0)
        {
            m_nIncY = size.cy;
        }
        m_nSizeY += m_nIncY;
        if (iter->HasInfo)
        {
            m_dc.GetTextExtent(iter->Info, iter->Info.GetLength(), &size);
            m_nSizeX = max(m_nSizeX, size.cx + m_nTab1);
        }
        if (iter->HasHelp)
        {
            m_dc.GetTextExtent(iter->Help, iter->Help.GetLength(), &size);
            m_nSizeX = max(m_nSizeX, size.cx + m_nTab2);
        }
    }
    m_nSizeX += 10;
    m_nSizeY += 7;
    return CSize(m_nSizeX, m_nSizeY);
}

void CHelpDisplay::Show()
{
    // Measure
    if (m_nSizeX == 0)
    {
        GetSize();
    }

    // Paint
    HelpersGUI::SelectDefaultGUIFont(m_dc);
    CBrush brushBk1;
    brushBk1.CreateSolidBrush(::GetSysColor(COLOR_3DFACE) - 0x000A0A0A);
    CBrush brushBk2;
    brushBk2.CreateSolidBrush(::GetSysColor(COLOR_3DFACE));

    CRect fullRect(CPoint(0, 0), CSize(m_nSizeX, m_nSizeY));
    m_dc.SetBkMode(TRANSPARENT);
    int nStartX = fullRect.left + 5;
    int nStartY = fullRect.top;
    int nI = 0;
    std::list<TextLine>::iterator iter;
    for (iter = m_lines.begin(); iter != m_lines.end(); iter++)
    {
        m_dc.FillRect(
            CRect(fullRect.left, nStartY, fullRect.right, nStartY + m_nIncY),
            ((nI++ & 1) == 0) ? brushBk1 : brushBk2);

        int nKeyLen = iter->Key.GetLength();
        m_dc.SetTextColor(iter->Color);
        m_dc.TextOut(nStartX, nStartY, iter->Key, nKeyLen);
        CSize textLenKey;
        m_dc.GetTextExtent(iter->Key, nKeyLen, &textLenKey);
        if (iter->HasInfo)
        {
            m_dc.SetTextColor(iter->ColorInfo);
            m_dc.TextOut(max(nStartX + m_nTab1, nStartX + textLenKey.cx + 2),
                         nStartY, iter->Info, iter->Info.GetLength());
        }
        if (iter->HasHelp)
        {
            m_dc.SetTextColor(iter->Color);
            m_dc.TextOut(nStartX + m_nTab2, nStartY, iter->Help,
                         iter->Help.GetLength());
        }
        nStartY += m_nIncY;
    }
    m_dc.FillRect(
        CRect(fullRect.left, nStartY, fullRect.right, nStartY + m_nIncY),
        brushBk1);
}

void CHelpDisplay::AddTextLine(COLORREF color,
                               COLORREF colorinfo,
                               LPCWSTR key,
                               LPCWSTR info,
                               LPCWSTR help)
{
    m_nSizeX = 0;
    m_lines.push_back(TextLine(color, colorinfo, key, info, help));
}