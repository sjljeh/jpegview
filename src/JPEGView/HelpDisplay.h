#pragma once

// Class to display the help screen (when F1 is pressed)
class CHelpDisplay
{
public:
	// The paint DC is used to draw the help screen
	CHelpDisplay(CDC & dc);
	~CHelpDisplay();

	// Methods to create the help text lines
	void AddLine(LPCTSTR sLine);
	bool AddLine(LPCTSTR sKey, LPCTSTR sHelp);
	bool AddLineInfo(LPCTSTR sKey, LPCTSTR sInfo, LPCTSTR sHelp);
	bool AddLineInfo(LPCTSTR sKey, bool bInfo, LPCTSTR sHelp);

	// Call Show() to render the help screen on the given screen rectangle (it is centered there)
	void Show();

	// Gets the size of the help screen
	CSize GetSize();

private:

	struct TextLine {
		TextLine(COLORREF color, COLORREF colorinfo, LPCTSTR key, LPCTSTR info, LPCTSTR help)
			: Color(color), ColorInfo(colorinfo),
			  Key(key != NULL ? key : _T("")),
			  Info(info != NULL ? info : _T("")),
			  Help(help != NULL ? help : _T("")),
			  HasInfo(info != NULL),
			  HasHelp(help != NULL) {
		}

		COLORREF Color;
		COLORREF ColorInfo;
		CString Key;
		CString Info;
		CString Help;
		bool HasInfo;
		bool HasHelp;
	};

	void AddTextLine(COLORREF color, COLORREF colorinfo, LPCTSTR key, LPCTSTR info, LPCTSTR help);

	float m_fScaling;
	int m_nTab1, m_nTab2;
	CDC & m_dc;
	std::list<TextLine> m_lines;
	int m_nSizeX;
	int m_nSizeY;
	int m_nIncY;
};
