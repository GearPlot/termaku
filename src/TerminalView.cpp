/*****************************************************************/
/* FILE:    TerminalView.cpp                                     */
/* PROGRAM: Termaku                                              */
/* DESCR..: Native Haiku BView VT100/xterm-256color terminal     */
/*          emulator with UTF-8, scrollback, alternate screen,   */
/*          OSC 7 parsing, mouse selection, clipboard, and zoom. */
/*****************************************************************/

#include "Termaku.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

static const float kPadX = 4.0f;

static void
EncodeUtf8(uint32 cp, char out[5], int& outLen)
{
	if (cp == 0) {
		out[0] = ' ';
		out[1] = '\0';
		outLen = 1;
		return;
	}
	if (cp < 0x80) {
		out[0] = static_cast<char>(cp);
		out[1] = '\0';
		outLen = 1;
	} else if (cp < 0x800) {
		out[0] = static_cast<char>(0xC0 | (cp >> 6));
		out[1] = static_cast<char>(0x80 | (cp & 0x3F));
		out[2] = '\0';
		outLen = 2;
	} else if (cp < 0x10000) {
		out[0] = static_cast<char>(0xE0 | (cp >> 12));
		out[1] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
		out[2] = static_cast<char>(0x80 | (cp & 0x3F));
		out[3] = '\0';
		outLen = 3;
	} else if (cp <= 0x10FFFF) {
		out[0] = static_cast<char>(0xF0 | (cp >> 18));
		out[1] = static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
		out[2] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
		out[3] = static_cast<char>(0x80 | (cp & 0x3F));
		out[4] = '\0';
		outLen = 4;
	} else {
		out[0] = '?';
		out[1] = '\0';
		outLen = 1;
	}
}

static rgb_color
Xterm256ToRgb(uint32 idx, const TermPalette& palette)
{
	if (idx < 16)
		return palette.ansi16[idx];

	if (idx < 232) {
		uint32 n = idx - 16;
		uint32 r = n / 36;
		uint32 g = (n / 6) % 6;
		uint32 b = n % 6;
		auto toChan = [](uint32 v) -> uint8 {
			return v == 0 ? 0 : static_cast<uint8>(55 + v * 40);
		};
		return (rgb_color){ toChan(r), toChan(g), toChan(b), 255 };
	}

	uint8 gray = static_cast<uint8>(8 + (idx - 232) * 10);
	return (rgb_color){ gray, gray, gray, 255 };
}

static std::vector<int>
ParseCsiInts(const std::string& s, int defaultVal)
{
	std::vector<int> result;
	if (s.empty()) {
		result.push_back(defaultVal);
		return result;
	}

	size_t i = 0;
	while (i <= s.size()) {
		size_t sep = s.find(';', i);
		std::string token = (sep == std::string::npos)
			? s.substr(i) : s.substr(i, sep - i);
		if (token.empty())
			result.push_back(defaultVal);
		else
			result.push_back(atoi(token.c_str()));

		if (sep == std::string::npos)
			break;
		i = sep + 1;
	}
	return result;
}

static BString
UrlDecode(const std::string& input)
{
	BString out;
	for (size_t i = 0; i < input.size(); ++i) {
		if (input[i] == '%' && i + 2 < input.size()
			&& std::isxdigit(static_cast<unsigned char>(input[i + 1]))
			&& std::isxdigit(static_cast<unsigned char>(input[i + 2]))) {
			char hex[3] = { input[i + 1], input[i + 2], '\0' };
			char ch = static_cast<char>(strtol(hex, NULL, 16));
			out.Append(ch, 1);
			i += 2;
		} else {
			out.Append(input[i], 1);
		}
	}
	return out;
}

static bool
IsWordChar(uint32 cp)
{
	if (cp <= ' ')
		return false;
	if (cp < 128) {
		return std::isalnum(static_cast<unsigned char>(cp))
			|| cp == '_' || cp == '-' || cp == '.' || cp == '/' || cp == '~';
	}
	return true;
}

} // namespace

// ---------------------------------------------------------------------------
// TerminalView
// ---------------------------------------------------------------------------

TerminalView::TerminalView(const char* name, const TermPreferences& prefs,
	PtySession* pty, const BMessenger& windowTarget)
	:
	BView(name, B_WILL_DRAW | B_FRAME_EVENTS | B_NAVIGABLE),
	fPty(pty),
	fWindowTarget(windowTarget),
	fScrollView(NULL),
	fPrefs(prefs),
	fFontSize(prefs.fontSize),
	fCharWidth(8.0f),
	fLineHeight(15.0f),
	fFontAscent(12.0f),
	fCols(80),
	fRows(24),
	fCursorRow(0),
	fCursorCol(0),
	fScrollTop(0),
	fScrollBottom(23),
	fPendingWrap(false),
	fCursorVisible(true),
	fAppCursorKeys(false),
	fBracketedPaste(false),
	fAltScreenActive(false),
	fParseState(STATE_GROUND),
	fOscEscSeen(false),
	fUtf8Codepoint(0),
	fUtf8Remaining(0),
	fHasSelection(false),
	fSelecting(false),
	fSelStartLine(0),
	fSelStartCol(0),
	fSelEndLine(0),
	fSelEndCol(0)
{
	TermakuUtil::BuildPalette(fPrefs.colorScheme, fPalette);
	fFont = TermakuUtil::ResolveTerminalFont(fPrefs.fontFamily.String(),
		fFontSize);
	SetFont(&fFont);
	SetViewColor(B_TRANSPARENT_COLOR);
	SetLowColor(fPalette.background);

	_RecalcMetrics();
	_ResetTerminal(true);
}

TerminalView::~TerminalView()
{
}

void
TerminalView::TargetedByScrollView(BScrollView* scrollView)
{
	fScrollView = scrollView;
	BView::TargetedByScrollView(scrollView);
}

void
TerminalView::AttachedToWindow()
{
	BView::AttachedToWindow();
	SetFont(&fFont);
	_RecalcMetrics();
	_ResizeGrid(fCols, fRows);
	_UpdateScrollBar(true);
	MakeFocus(true);
}

void
TerminalView::DetachedFromWindow()
{
	BView::DetachedFromWindow();
}

void
TerminalView::MakeFocus(bool focusState)
{
	BView::MakeFocus(focusState);
	Invalidate();
}

void
TerminalView::FrameResized(float newWidth, float newHeight)
{
	BView::FrameResized(newWidth, newHeight);
	int prevCols = fCols;
	int prevRows = fRows;
	_RecalcMetrics();
	if (fCols != prevCols || fRows != prevRows) {
		_ResizeGrid(fCols, fRows);
		UpdatePtySize();
	}
	_UpdateScrollBar(false);
	Invalidate();
}

void
TerminalView::UpdatePtySize()
{
	if (fPty != NULL && fPty->IsRunning())
		fPty->Resize(fCols, fRows);
}

void
TerminalView::_RecalcMetrics()
{
	fFont = TermakuUtil::ResolveTerminalFont(fPrefs.fontFamily.String(),
		fFontSize);
	SetFont(&fFont);

	font_height fh;
	fFont.GetHeight(&fh);
	fFontAscent = ceilf(fh.ascent);
	fLineHeight = ceilf(fh.ascent + fh.descent + fh.leading);
	if (fLineHeight < 8.0f)
		fLineHeight = 8.0f;

	float w = fFont.StringWidth("M");
	if (w < 4.0f)
		w = 8.0f;
	fCharWidth = w;

	BRect bounds = Bounds();
	float availW = bounds.Width() - kPadX * 2.0f;
	float availH = bounds.Height();

	if (availW > fCharWidth * 2.0f && availH > fLineHeight * 2.0f) {
		int newCols = static_cast<int>(floorf(availW / fCharWidth));
		int newRows = static_cast<int>(floorf(availH / fLineHeight));
		if (newCols < 10)
			newCols = 10;
		if (newRows < 4)
			newRows = 4;
		fCols = newCols;
		fRows = newRows;
	}
}

void
TerminalView::_EnsureScreenSize()
{
	if (static_cast<int>(fPrimaryGrid.size()) != fRows) {
		fPrimaryGrid.resize(fRows, std::vector<TermCell>(fCols));
	} else {
		for (int r = 0; r < fRows; ++r) {
			if (static_cast<int>(fPrimaryGrid[r].size()) != fCols)
				fPrimaryGrid[r].resize(fCols);
		}
	}

	if (static_cast<int>(fAltGrid.size()) != fRows) {
		fAltGrid.resize(fRows, std::vector<TermCell>(fCols));
	} else {
		for (int r = 0; r < fRows; ++r) {
			if (static_cast<int>(fAltGrid[r].size()) != fCols)
				fAltGrid[r].resize(fCols);
		}
	}
}

void
TerminalView::_ResizeGrid(int newCols, int newRows)
{
	if (newCols < 2)
		newCols = 2;
	if (newRows < 2)
		newRows = 2;

	auto resizeOne = [&](std::vector<std::vector<TermCell> >& grid) {
		int oldRows = static_cast<int>(grid.size());
		if (oldRows > newRows) {
			// Push overflowing top rows into scrollback if primary
			if (&grid == &fPrimaryGrid && !fAltScreenActive) {
				int drop = oldRows - newRows;
				int keepBottom = std::max(fCursorRow + 1, newRows);
				int trimTop = std::min(drop, std::max(0, oldRows - keepBottom));
				for (int i = 0; i < trimTop; ++i) {
					fScrollback.push_back(grid[i]);
				}
				while (static_cast<int32>(fScrollback.size()) > fPrefs.scrollbackLines)
					fScrollback.pop_front();
				if (trimTop > 0) {
					grid.erase(grid.begin(), grid.begin() + trimTop);
					fCursorRow = std::max(0, fCursorRow - trimTop);
				}
			}
			grid.resize(newRows);
		} else if (oldRows < newRows) {
			grid.resize(newRows, std::vector<TermCell>(newCols));
		}

		for (int r = 0; r < newRows; ++r) {
			grid[r].resize(newCols, TermCell());
		}
	};

	fCols = newCols;
	fRows = newRows;
	resizeOne(fPrimaryGrid);
	resizeOne(fAltGrid);

	fScrollTop = 0;
	fScrollBottom = fRows - 1;
	if (fCursorRow >= fRows)
		fCursorRow = fRows - 1;
	if (fCursorCol >= fCols)
		fCursorCol = fCols - 1;
	fPendingWrap = false;
}

void
TerminalView::_ResetTerminal(bool clearScrollback)
{
	if (clearScrollback)
		fScrollback.clear();

	fAltScreenActive = false;
	fPrimaryGrid.assign(fRows, std::vector<TermCell>(fCols));
	fAltGrid.assign(fRows, std::vector<TermCell>(fCols));

	fCursorRow = 0;
	fCursorCol = 0;
	fScrollTop = 0;
	fScrollBottom = fRows - 1;
	fPendingWrap = false;
	fCursorVisible = true;
	fAppCursorKeys = false;
	fBracketedPaste = false;
	fCurrentAttr = TermCell();
	fSavedPrimary.row = 0;
	fSavedPrimary.col = 0;
	fSavedPrimary.templateCell = TermCell();
	fSavedAlt = fSavedPrimary;

	fParseState = STATE_GROUND;
	fCsiParams.clear();
	fOscBuffer.clear();
	fOscEscSeen = false;
	fUtf8Codepoint = 0;
	fUtf8Remaining = 0;

	fHasSelection = false;
	fSelecting = false;

	_UpdateScrollBar(true);
	Invalidate();
}

std::vector<TermCell>&
TerminalView::_ActiveRow(int row)
{
	_EnsureScreenSize();
	if (row < 0)
		row = 0;
	if (row >= fRows)
		row = fRows - 1;
	return fAltScreenActive ? fAltGrid[row] : fPrimaryGrid[row];
}

int32
TerminalView::_TotalLines() const
{
	if (fAltScreenActive)
		return fRows;
	return static_cast<int32>(fScrollback.size()) + fRows;
}

const std::vector<TermCell>&
TerminalView::_LineAt(int32 globalLine) const
{
	static const std::vector<TermCell> kEmptyRow;
	if (fAltScreenActive) {
		if (globalLine >= 0 && globalLine < static_cast<int32>(fAltGrid.size()))
			return fAltGrid[globalLine];
		return kEmptyRow;
	}

	int32 sbSize = static_cast<int32>(fScrollback.size());
	if (globalLine < sbSize) {
		if (globalLine >= 0)
			return fScrollback[globalLine];
		return kEmptyRow;
	}

	int32 row = globalLine - sbSize;
	if (row >= 0 && row < static_cast<int32>(fPrimaryGrid.size()))
		return fPrimaryGrid[row];
	return kEmptyRow;
}

void
TerminalView::FeedData(const char* data, ssize_t length)
{
	if (data == NULL || length <= 0)
		return;

	int32 sbCount = fAltScreenActive ? 0 : static_cast<int32>(fScrollback.size());
	float maxScrollY = sbCount * fLineHeight;
	bool wasAtBottom = (Bounds().top >= maxScrollY - fLineHeight * 0.75f);

	for (ssize_t i = 0; i < length; ++i)
		_ProcessByte(static_cast<unsigned char>(data[i]));

	_UpdateScrollBar(wasAtBottom);
	Invalidate();
}

void
TerminalView::_ProcessByte(unsigned char ch)
{
	if (fParseState == STATE_OSC) {
		if (fOscEscSeen) {
			fOscEscSeen = false;
			if (ch == '\\') {
				_HandleOSC(fOscBuffer);
				fOscBuffer.clear();
				fParseState = STATE_GROUND;
				return;
			}
			// False alarm; stray ESC inside OSC
		}
		if (ch == '\x07') {
			_HandleOSC(fOscBuffer);
			fOscBuffer.clear();
			fParseState = STATE_GROUND;
			return;
		}
		if (ch == '\x1b') {
			fOscEscSeen = true;
			return;
		}
		if (fOscBuffer.size() < 4096)
			fOscBuffer.push_back(static_cast<char>(ch));
		return;
	}

	if (fParseState == STATE_CHARSET) {
		// Consume charset designator byte (e.g. 'B', '0')
		fParseState = STATE_GROUND;
		return;
	}

	if (fParseState == STATE_ESC) {
		fUtf8Remaining = 0;
		switch (ch) {
			case '[':
				fParseState = STATE_CSI;
				fCsiParams.clear();
				break;
			case ']':
				fParseState = STATE_OSC;
				fOscBuffer.clear();
				fOscEscSeen = false;
				break;
			case '(':
			case ')':
			case '*':
			case '+':
				fParseState = STATE_CHARSET;
				break;
			case '7': {
				SavedCursor& sc = fAltScreenActive ? fSavedAlt : fSavedPrimary;
				sc.row = fCursorRow;
				sc.col = fCursorCol;
				sc.templateCell = fCurrentAttr;
				fParseState = STATE_GROUND;
				break;
			}
			case '8': {
				SavedCursor& sc = fAltScreenActive ? fSavedAlt : fSavedPrimary;
				fCursorRow = std::max(0, std::min(fRows - 1, sc.row));
				fCursorCol = std::max(0, std::min(fCols - 1, sc.col));
				fCurrentAttr = sc.templateCell;
				fPendingWrap = false;
				fParseState = STATE_GROUND;
				break;
			}
			case 'D': // IND
				_NewLine();
				fParseState = STATE_GROUND;
				break;
			case 'E': // NEL
				fCursorCol = 0;
				fPendingWrap = false;
				_NewLine();
				fParseState = STATE_GROUND;
				break;
			case 'M': // RI
				_ReverseIndex();
				fParseState = STATE_GROUND;
				break;
			case 'c': // RIS
				_ResetTerminal(false);
				fParseState = STATE_GROUND;
				break;
			default:
				fParseState = STATE_GROUND;
				break;
		}
		return;
	}

	if (fParseState == STATE_CSI) {
		// Control characters can interrupt inside CSI in real terminals
		if (ch == '\x1b') {
			fParseState = STATE_ESC;
			fCsiParams.clear();
			return;
		}
		if (ch >= 0x40 && ch <= 0x7E) {
			_HandleCSI(static_cast<char>(ch));
			fCsiParams.clear();
			fParseState = STATE_GROUND;
		} else if (fCsiParams.size() < 256) {
			fCsiParams.push_back(static_cast<char>(ch));
		}
		return;
	}

	// STATE_GROUND
	if (ch == '\x1b') {
		fParseState = STATE_ESC;
		fUtf8Remaining = 0;
		return;
	}

	// Handle C0 control characters
	if (ch < 0x20 || ch == 0x7F) {
		fUtf8Remaining = 0;
		switch (ch) {
			case '\a':
				break;
			case '\b':
				fPendingWrap = false;
				if (fCursorCol > 0)
					--fCursorCol;
				break;
			case '\t': {
				fPendingWrap = false;
				int nextTab = ((fCursorCol / 8) + 1) * 8;
				if (nextTab >= fCols)
					nextTab = fCols - 1;
				fCursorCol = nextTab;
				break;
			}
			case '\n':
			case '\v':
			case '\f':
				fPendingWrap = false;
				_NewLine();
				break;
			case '\r':
				fPendingWrap = false;
				fCursorCol = 0;
				break;
			default:
				break;
		}
		return;
	}

	// UTF-8 decoding
	if (ch < 0x80) {
		fUtf8Remaining = 0;
		_PutChar(static_cast<uint32>(ch));
	} else if ((ch & 0xE0) == 0xC0) {
		fUtf8Codepoint = ch & 0x1F;
		fUtf8Remaining = 1;
	} else if ((ch & 0xF0) == 0xE0) {
		fUtf8Codepoint = ch & 0x0F;
		fUtf8Remaining = 2;
	} else if ((ch & 0xF8) == 0xF0) {
		fUtf8Codepoint = ch & 0x07;
		fUtf8Remaining = 3;
	} else if ((ch & 0xC0) == 0x80) {
		if (fUtf8Remaining > 0) {
			fUtf8Codepoint = (fUtf8Codepoint << 6) | (ch & 0x3F);
			--fUtf8Remaining;
			if (fUtf8Remaining == 0)
				_PutChar(fUtf8Codepoint);
		}
	} else {
		fUtf8Remaining = 0;
	}
}

void
TerminalView::_PutChar(uint32 cp)
{
	if (fPendingWrap) {
		fCursorCol = 0;
		_NewLine();
		fPendingWrap = false;
	}

	if (fCursorCol >= fCols)
		fCursorCol = fCols - 1;
	if (fCursorRow >= fRows)
		fCursorRow = fRows - 1;

	std::vector<TermCell>& row = _ActiveRow(fCursorRow);
	TermCell cell = fCurrentAttr;
	cell.codepoint = cp;
	row[fCursorCol] = cell;

	if (fCursorCol == fCols - 1)
		fPendingWrap = true;
	else
		++fCursorCol;
}

void
TerminalView::_NewLine()
{
	if (fCursorRow == fScrollBottom) {
		_ScrollUp(fScrollTop, fScrollBottom, 1, !fAltScreenActive && fScrollTop == 0);
	} else if (fCursorRow < fRows - 1) {
		++fCursorRow;
	}
}

void
TerminalView::_ReverseIndex()
{
	if (fCursorRow == fScrollTop)
		_ScrollDown(fScrollTop, fScrollBottom, 1);
	else if (fCursorRow > 0)
		--fCursorRow;
}

void
TerminalView::_ScrollUp(int top, int bottom, int count, bool pushScrollback)
{
	if (top < 0)
		top = 0;
	if (bottom >= fRows)
		bottom = fRows - 1;
	if (top > bottom || count <= 0)
		return;

	_EnsureScreenSize();
	std::vector<std::vector<TermCell> >& grid
		= fAltScreenActive ? fAltGrid : fPrimaryGrid;

	int height = bottom - top + 1;
	if (count > height)
		count = height;

	if (pushScrollback && !fAltScreenActive) {
		for (int i = 0; i < count; ++i)
			fScrollback.push_back(grid[top + i]);
		while (static_cast<int32>(fScrollback.size()) > fPrefs.scrollbackLines)
			fScrollback.pop_front();
	}

	for (int r = top; r <= bottom - count; ++r)
		grid[r] = grid[r + count];

	for (int r = bottom - count + 1; r <= bottom; ++r)
		std::fill(grid[r].begin(), grid[r].end(), TermCell());
}

void
TerminalView::_ScrollDown(int top, int bottom, int count)
{
	if (top < 0)
		top = 0;
	if (bottom >= fRows)
		bottom = fRows - 1;
	if (top > bottom || count <= 0)
		return;

	_EnsureScreenSize();
	std::vector<std::vector<TermCell> >& grid
		= fAltScreenActive ? fAltGrid : fPrimaryGrid;

	int height = bottom - top + 1;
	if (count > height)
		count = height;

	for (int r = bottom; r >= top + count; --r)
		grid[r] = grid[r - count];

	for (int r = top; r < top + count; ++r)
		std::fill(grid[r].begin(), grid[r].end(), TermCell());
}

void
TerminalView::_EraseInLine(int mode)
{
	std::vector<TermCell>& row = _ActiveRow(fCursorRow);
	TermCell blank;
	blank.bgMode = fCurrentAttr.bgMode;
	blank.bgRgb = fCurrentAttr.bgRgb;

	if (mode == 0) {
		for (int c = fCursorCol; c < fCols; ++c)
			row[c] = blank;
	} else if (mode == 1) {
		for (int c = 0; c <= fCursorCol && c < fCols; ++c)
			row[c] = blank;
	} else if (mode == 2) {
		std::fill(row.begin(), row.end(), blank);
	}
}

void
TerminalView::_EraseInDisplay(int mode)
{
	_EnsureScreenSize();
	TermCell blank;
	blank.bgMode = fCurrentAttr.bgMode;
	blank.bgRgb = fCurrentAttr.bgRgb;

	if (mode == 0) {
		_EraseInLine(0);
		for (int r = fCursorRow + 1; r < fRows; ++r) {
			std::vector<TermCell>& row = _ActiveRow(r);
			std::fill(row.begin(), row.end(), blank);
		}
	} else if (mode == 1) {
		for (int r = 0; r < fCursorRow; ++r) {
			std::vector<TermCell>& row = _ActiveRow(r);
			std::fill(row.begin(), row.end(), blank);
		}
		_EraseInLine(1);
	} else if (mode == 2 || mode == 3) {
		for (int r = 0; r < fRows; ++r) {
			std::vector<TermCell>& row = _ActiveRow(r);
			std::fill(row.begin(), row.end(), blank);
		}
		if (mode == 3 && !fAltScreenActive)
			fScrollback.clear();
	}
}

void
TerminalView::_InsertChars(int count)
{
	if (count <= 0)
		return;
	std::vector<TermCell>& row = _ActiveRow(fCursorRow);
	if (fCursorCol >= fCols)
		return;
	if (count > fCols - fCursorCol)
		count = fCols - fCursorCol;

	for (int c = fCols - 1; c >= fCursorCol + count; --c)
		row[c] = row[c - count];

	TermCell blank;
	blank.bgMode = fCurrentAttr.bgMode;
	blank.bgRgb = fCurrentAttr.bgRgb;
	for (int c = fCursorCol; c < fCursorCol + count; ++c)
		row[c] = blank;
}

void
TerminalView::_DeleteChars(int count)
{
	if (count <= 0)
		return;
	std::vector<TermCell>& row = _ActiveRow(fCursorRow);
	if (fCursorCol >= fCols)
		return;
	if (count > fCols - fCursorCol)
		count = fCols - fCursorCol;

	for (int c = fCursorCol; c < fCols - count; ++c)
		row[c] = row[c + count];

	TermCell blank;
	blank.bgMode = fCurrentAttr.bgMode;
	blank.bgRgb = fCurrentAttr.bgRgb;
	for (int c = fCols - count; c < fCols; ++c)
		row[c] = blank;
}

void
TerminalView::_InsertLines(int count)
{
	if (fCursorRow < fScrollTop || fCursorRow > fScrollBottom)
		return;
	_ScrollDown(fCursorRow, fScrollBottom, count);
}

void
TerminalView::_DeleteLines(int count)
{
	if (fCursorRow < fScrollTop || fCursorRow > fScrollBottom)
		return;
	_ScrollUp(fCursorRow, fScrollBottom, count, false);
}

void
TerminalView::_SwitchAltScreen(bool enable)
{
	if (enable == fAltScreenActive)
		return;

	_EnsureScreenSize();
	if (enable) {
		fSavedPrimary.row = fCursorRow;
		fSavedPrimary.col = fCursorCol;
		fSavedPrimary.templateCell = fCurrentAttr;

		fAltScreenActive = true;
		for (int r = 0; r < fRows; ++r)
			std::fill(fAltGrid[r].begin(), fAltGrid[r].end(), TermCell());
		fCursorRow = 0;
		fCursorCol = 0;
		fScrollTop = 0;
		fScrollBottom = fRows - 1;
		fPendingWrap = false;
	} else {
		fAltScreenActive = false;
		fCursorRow = std::max(0, std::min(fRows - 1, fSavedPrimary.row));
		fCursorCol = std::max(0, std::min(fCols - 1, fSavedPrimary.col));
		fCurrentAttr = fSavedPrimary.templateCell;
		fScrollTop = 0;
		fScrollBottom = fRows - 1;
		fPendingWrap = false;
	}

	fHasSelection = false;
	fSelecting = false;
	_UpdateScrollBar(true);
}

void
TerminalView::_HandleCSI(char finalChar)
{
	bool isPrivate = (!fCsiParams.empty() && fCsiParams[0] == '?');
	std::string cleanParams = isPrivate ? fCsiParams.substr(1) : fCsiParams;

	// Strip intermediate modifier chars like '>' or '!' if present
	if (!cleanParams.empty() && !std::isdigit(static_cast<unsigned char>(cleanParams[0]))
		&& cleanParams[0] != ';') {
		return;
	}

	if (isPrivate) {
		std::vector<int> p = ParseCsiInts(cleanParams, 0);
		bool setMode = (finalChar == 'h');
		if (finalChar == 'h' || finalChar == 'l') {
			for (size_t i = 0; i < p.size(); ++i) {
				switch (p[i]) {
					case 1:
						fAppCursorKeys = setMode;
						break;
					case 25:
						fCursorVisible = setMode;
						break;
					case 47:
					case 1047:
					case 1049:
						_SwitchAltScreen(setMode);
						break;
					case 2004:
						fBracketedPaste = setMode;
						break;
					default:
						break;
				}
			}
		}
		return;
	}

	std::vector<int> p = ParseCsiInts(cleanParams, 0);
	auto arg = [&](size_t idx, int def) -> int {
		if (idx >= p.size() || p[idx] == 0)
			return def;
		return p[idx];
	};

	switch (finalChar) {
		case 'A': // CUU
			fPendingWrap = false;
			fCursorRow = std::max(fScrollTop, fCursorRow - arg(0, 1));
			break;
		case 'B': // CUD
			fPendingWrap = false;
			fCursorRow = std::min(fScrollBottom, fCursorRow + arg(0, 1));
			break;
		case 'C': // CUF
			fPendingWrap = false;
			fCursorCol = std::min(fCols - 1, fCursorCol + arg(0, 1));
			break;
		case 'D': // CUB
			fPendingWrap = false;
			fCursorCol = std::max(0, fCursorCol - arg(0, 1));
			break;
		case 'E': // CNL
			fPendingWrap = false;
			fCursorRow = std::min(fScrollBottom, fCursorRow + arg(0, 1));
			fCursorCol = 0;
			break;
		case 'F': // CPL
			fPendingWrap = false;
			fCursorRow = std::max(fScrollTop, fCursorRow - arg(0, 1));
			fCursorCol = 0;
			break;
		case 'G': // CHA
			fPendingWrap = false;
			fCursorCol = std::max(0, std::min(fCols - 1, arg(0, 1) - 1));
			break;
		case 'd': // VPA
			fPendingWrap = false;
			fCursorRow = std::max(0, std::min(fRows - 1, arg(0, 1) - 1));
			break;
		case 'H': // CUP
		case 'f': // HVP
			fPendingWrap = false;
			fCursorRow = std::max(0, std::min(fRows - 1, arg(0, 1) - 1));
			fCursorCol = std::max(0, std::min(fCols - 1, arg(1, 1) - 1));
			break;
		case 'J':
			_EraseInDisplay(p.empty() ? 0 : p[0]);
			break;
		case 'K':
			_EraseInLine(p.empty() ? 0 : p[0]);
			break;
		case 'X': { // ECH
			int count = arg(0, 1);
			std::vector<TermCell>& row = _ActiveRow(fCursorRow);
			TermCell blank;
			blank.bgMode = fCurrentAttr.bgMode;
			blank.bgRgb = fCurrentAttr.bgRgb;
			for (int c = fCursorCol; c < fCursorCol + count && c < fCols; ++c)
				row[c] = blank;
			break;
		}
		case '@':
			_InsertChars(arg(0, 1));
			break;
		case 'P':
			_DeleteChars(arg(0, 1));
			break;
		case 'L':
			_InsertLines(arg(0, 1));
			break;
		case 'M':
			_DeleteLines(arg(0, 1));
			break;
		case 'S':
			_ScrollUp(fScrollTop, fScrollBottom, arg(0, 1),
				!fAltScreenActive && fScrollTop == 0);
			break;
		case 'T':
			_ScrollDown(fScrollTop, fScrollBottom, arg(0, 1));
			break;
		case 'r': { // DECSTBM
			int top = arg(0, 1) - 1;
			int bot = (p.size() >= 2 && p[1] > 0) ? (p[1] - 1) : (fRows - 1);
			top = std::max(0, std::min(fRows - 2, top));
			bot = std::max(top + 1, std::min(fRows - 1, bot));
			fScrollTop = top;
			fScrollBottom = bot;
			fCursorRow = 0;
			fCursorCol = 0;
			fPendingWrap = false;
			break;
		}
		case 's': {
			SavedCursor& sc = fAltScreenActive ? fSavedAlt : fSavedPrimary;
			sc.row = fCursorRow;
			sc.col = fCursorCol;
			sc.templateCell = fCurrentAttr;
			break;
		}
		case 'u': {
			SavedCursor& sc = fAltScreenActive ? fSavedAlt : fSavedPrimary;
			fCursorRow = std::max(0, std::min(fRows - 1, sc.row));
			fCursorCol = std::max(0, std::min(fCols - 1, sc.col));
			fCurrentAttr = sc.templateCell;
			fPendingWrap = false;
			break;
		}
		case 'n': {
			if (fPty != NULL && fPty->IsRunning()) {
				int code = p.empty() ? 0 : p[0];
				if (code == 6) {
					char resp[32];
					snprintf(resp, sizeof(resp), "\033[%d;%dR",
						fCursorRow + 1, fCursorCol + 1);
					fPty->WriteString(resp);
				} else if (code == 5) {
					fPty->WriteString("\033[0n");
				}
			}
			break;
		}
		case 'c': {
			if (fPty != NULL && fPty->IsRunning())
				fPty->WriteString("\033[?1;2c");
			break;
		}
		case 'm':
			_HandleSGR(ParseCsiInts(cleanParams, 0));
			break;
		default:
			break;
	}
}

void
TerminalView::_HandleSGR(const std::vector<int>& params)
{
	if (params.empty()) {
		fCurrentAttr = TermCell();
		return;
	}

	for (size_t i = 0; i < params.size(); ++i) {
		int code = params[i];
		if (code == 0) {
			fCurrentAttr = TermCell();
		} else if (code == 1) {
			fCurrentAttr.attrs |= 0x01;
		} else if (code == 2) {
			fCurrentAttr.attrs |= 0x02;
		} else if (code == 4) {
			fCurrentAttr.attrs |= 0x04;
		} else if (code == 7) {
			fCurrentAttr.attrs |= 0x08;
		} else if (code == 22) {
			fCurrentAttr.attrs &= ~static_cast<uint8>(0x01 | 0x02);
		} else if (code == 24) {
			fCurrentAttr.attrs &= ~static_cast<uint8>(0x04);
		} else if (code == 27) {
			fCurrentAttr.attrs &= ~static_cast<uint8>(0x08);
		} else if (code >= 30 && code <= 37) {
			fCurrentAttr.fgMode = 1;
			fCurrentAttr.fgRgb = static_cast<uint32>(code - 30);
		} else if (code == 39) {
			fCurrentAttr.fgMode = 0;
			fCurrentAttr.fgRgb = 0;
		} else if (code >= 40 && code <= 47) {
			fCurrentAttr.bgMode = 1;
			fCurrentAttr.bgRgb = static_cast<uint32>(code - 40);
		} else if (code == 49) {
			fCurrentAttr.bgMode = 0;
			fCurrentAttr.bgRgb = 0;
		} else if (code >= 90 && code <= 97) {
			fCurrentAttr.fgMode = 1;
			fCurrentAttr.fgRgb = static_cast<uint32>(code - 90 + 8);
		} else if (code >= 100 && code <= 107) {
			fCurrentAttr.bgMode = 1;
			fCurrentAttr.bgRgb = static_cast<uint32>(code - 100 + 8);
		} else if (code == 38 || code == 48) {
			bool isFg = (code == 38);
			if (i + 1 < params.size()) {
				int mode = params[i + 1];
				if (mode == 5 && i + 2 < params.size()) {
					uint32 idx = static_cast<uint32>(
						std::max(0, std::min(255, params[i + 2])));
					if (isFg) {
						fCurrentAttr.fgMode = 1;
						fCurrentAttr.fgRgb = idx;
					} else {
						fCurrentAttr.bgMode = 1;
						fCurrentAttr.bgRgb = idx;
					}
					i += 2;
				} else if (mode == 2 && i + 4 < params.size()) {
					uint32 r = static_cast<uint32>(
						std::max(0, std::min(255, params[i + 2])));
					uint32 g = static_cast<uint32>(
						std::max(0, std::min(255, params[i + 3])));
					uint32 b = static_cast<uint32>(
						std::max(0, std::min(255, params[i + 4])));
					uint32 rgb = (r << 16) | (g << 8) | b;
					if (isFg) {
						fCurrentAttr.fgMode = 2;
						fCurrentAttr.fgRgb = rgb;
					} else {
						fCurrentAttr.bgMode = 2;
						fCurrentAttr.bgRgb = rgb;
					}
					i += 4;
				}
			}
		}
	}
}

void
TerminalView::_HandleOSC(const std::string& oscPayload)
{
	size_t semi = oscPayload.find(';');
	if (semi == std::string::npos)
		return;

	int oscNum = atoi(oscPayload.substr(0, semi).c_str());
	std::string body = oscPayload.substr(semi + 1);

	if (oscNum == 7) {
		// Format: file://[hostname]/path
		const std::string prefix = "file://";
		if (body.compare(0, prefix.size(), prefix) == 0) {
			size_t slashPos = body.find('/', prefix.size());
			if (slashPos != std::string::npos) {
				BString rawPath = UrlDecode(body.substr(slashPos));
				BString normPath = TermakuUtil::NormalizePath(rawPath.String());
				BMessage msg(MSG_PTY_CWD_CHANGED);
				msg.AddString("cwd", normPath);
				fWindowTarget.SendMessage(&msg);
			}
		}
	}
}

rgb_color
TerminalView::_ResolveColor(uint8 mode, uint32 value, bool isFg, uint8 attrs) const
{
	if (mode == 0)
		return isFg ? fPalette.foreground : fPalette.background;

	if (mode == 1) {
		uint32 idx = value;
		if (isFg && (attrs & 0x01) && idx < 8)
			idx += 8;
		return Xterm256ToRgb(idx, fPalette);
	}

	return (rgb_color){
		static_cast<uint8>((value >> 16) & 0xFF),
		static_cast<uint8>((value >> 8) & 0xFF),
		static_cast<uint8>(value & 0xFF),
		255
	};
}

void
TerminalView::_NormalizedSelection(int32& sLine, int& sCol,
	int32& eLine, int& eCol) const
{
	sLine = fSelStartLine;
	sCol = fSelStartCol;
	eLine = fSelEndLine;
	eCol = fSelEndCol;

	if (sLine > eLine || (sLine == eLine && sCol > eCol)) {
		std::swap(sLine, eLine);
		std::swap(sCol, eCol);
	}
}

bool
TerminalView::_IsCellSelected(int32 globalLine, int col) const
{
	if (!fHasSelection)
		return false;

	int32 sLine, eLine;
	int sCol, eCol;
	_NormalizedSelection(sLine, sCol, eLine, eCol);

	if (globalLine < sLine || globalLine > eLine)
		return false;
	if (sLine == eLine)
		return col >= sCol && col <= eCol;
	if (globalLine == sLine)
		return col >= sCol;
	if (globalLine == eLine)
		return col <= eCol;
	return true;
}

void
TerminalView::Draw(BRect updateRect)
{
	SetLowColor(fPalette.background);
	FillRect(updateRect, B_SOLID_LOW);

	int32 totalLines = _TotalLines();
	int32 firstLine = static_cast<int32>(floorf(updateRect.top / fLineHeight));
	int32 lastLine = static_cast<int32>(ceilf(updateRect.bottom / fLineHeight));
	if (firstLine < 0)
		firstLine = 0;
	if (lastLine >= totalLines)
		lastLine = totalLines - 1;

	int32 sbCount = fAltScreenActive ? 0 : static_cast<int32>(fScrollback.size());
	int32 cursorGlobalLine = sbCount + fCursorRow;
	bool focused = IsFocus();

	SetDrawingMode(B_OP_COPY);
	SetFont(&fFont);

	for (int32 line = firstLine; line <= lastLine; ++line) {
		const std::vector<TermCell>& row = _LineAt(line);
		float yTop = line * fLineHeight;
		float yBot = yTop + fLineHeight - 1.0f;
		float baseline = yTop + fFontAscent;
		int rowCols = static_cast<int>(row.size());

		for (int c = 0; c < rowCols; ++c) {
			const TermCell& cell = row[c];
			bool selected = _IsCellSelected(line, c);
			bool isCursor = fCursorVisible && (line == cursorGlobalLine)
				&& (c == fCursorCol);

			rgb_color fg = _ResolveColor(cell.fgMode, cell.fgRgb, true, cell.attrs);
			rgb_color bg = _ResolveColor(cell.bgMode, cell.bgRgb, false, cell.attrs);

			if (cell.attrs & 0x08) // inverse
				std::swap(fg, bg);

			if (cell.attrs & 0x02) { // dim
				fg.red = static_cast<uint8>((fg.red + bg.red) / 2);
				fg.green = static_cast<uint8>((fg.green + bg.green) / 2);
				fg.blue = static_cast<uint8>((fg.blue + bg.blue) / 2);
			}

			if (selected)
				bg = fPalette.selectionBg;

			if (isCursor && focused) {
				bg = fPalette.cursor;
				fg = fPalette.background;
			}

			float xLeft = kPadX + c * fCharWidth;
			float xRight = xLeft + fCharWidth;

			// Draw cell background when non-default
			if (bg.red != fPalette.background.red
				|| bg.green != fPalette.background.green
				|| bg.blue != fPalette.background.blue) {
				SetHighColor(bg);
				FillRect(BRect(xLeft, yTop, xRight, yBot));
			}

			// Draw hollow cursor when unfocused
			if (isCursor && !focused) {
				SetHighColor(fPalette.cursor);
				StrokeRect(BRect(xLeft, yTop, xRight - 1.0f, yBot));
			}

			// Draw glyph
			if (cell.codepoint != ' ' && cell.codepoint != 0) {
				char utf8[5];
				int utf8Len = 0;
				EncodeUtf8(cell.codepoint, utf8, utf8Len);
				SetHighColor(fg);
				SetLowColor(bg);
				DrawString(utf8, utf8Len, BPoint(xLeft, baseline));
			}

			// Draw underline
			if (cell.attrs & 0x04) {
				SetHighColor(fg);
				float uy = baseline + 1.5f;
				if (uy > yBot)
					uy = yBot;
				StrokeLine(BPoint(xLeft, uy), BPoint(xRight - 0.5f, uy));
			}
		}
	}
}

void
TerminalView::_UpdateScrollBar(bool snapToBottom)
{
	if (fScrollView == NULL)
		return;

	BScrollBar* sb = fScrollView->ScrollBar(B_VERTICAL);
	if (sb == NULL)
		return;

	int32 sbCount = fAltScreenActive ? 0 : static_cast<int32>(fScrollback.size());
	float maxScrollY = sbCount * fLineHeight;
	if (maxScrollY < 0.0f)
		maxScrollY = 0.0f;

	sb->SetRange(0.0f, maxScrollY);
	sb->SetSteps(fLineHeight, std::max(fLineHeight, (fRows - 1) * fLineHeight));

	float totalHeight = (sbCount + fRows) * fLineHeight;
	float viewHeight = Bounds().Height() + 1.0f;
	float proportion = (totalHeight > 0.0f)
		? std::min(1.0f, viewHeight / totalHeight) : 1.0f;
	sb->SetProportion(proportion);

	if (snapToBottom) {
		sb->SetValue(maxScrollY);
		ScrollTo(0.0f, maxScrollY);
	} else if (Bounds().top > maxScrollY) {
		sb->SetValue(maxScrollY);
		ScrollTo(0.0f, maxScrollY);
	}
}

void
TerminalView::_PointToCell(BPoint where, int32& outLine, int& outCol) const
{
	int32 totalLines = _TotalLines();
	int32 line = static_cast<int32>(floorf(where.y / fLineHeight));
	if (line < 0)
		line = 0;
	if (line >= totalLines)
		line = totalLines - 1;

	int col = static_cast<int>(floorf((where.x - kPadX) / fCharWidth));
	if (col < 0)
		col = 0;
	if (col >= fCols)
		col = fCols - 1;

	outLine = line;
	outCol = col;
}

void
TerminalView::_ExpandWordSelection(int32 line, int col)
{
	const std::vector<TermCell>& row = _LineAt(line);
	if (row.empty() || col >= static_cast<int>(row.size()))
		return;

	int left = col;
	int right = col;
	bool targetIsWord = IsWordChar(row[col].codepoint);
	if (!targetIsWord) {
		fSelStartLine = fSelEndLine = line;
		fSelStartCol = fSelEndCol = col;
		fHasSelection = true;
		return;
	}

	while (left > 0 && IsWordChar(row[left - 1].codepoint))
		--left;
	while (right + 1 < static_cast<int>(row.size())
		&& IsWordChar(row[right + 1].codepoint)) {
		++right;
	}

	fSelStartLine = fSelEndLine = line;
	fSelStartCol = left;
	fSelEndCol = right;
	fHasSelection = true;
}

void
TerminalView::MouseDown(BPoint where)
{
	MakeFocus(true);

	BMessage* currentMsg = Window() != NULL ? Window()->CurrentMessage() : NULL;
	uint32 buttons = B_PRIMARY_MOUSE_BUTTON;
	int32 clicks = 1;
	if (currentMsg != NULL) {
		currentMsg->FindInt32("buttons", reinterpret_cast<int32*>(&buttons));
		currentMsg->FindInt32("clicks", &clicks);
	}

	if (buttons & B_SECONDARY_MOUSE_BUTTON) {
		PasteClipboard();
		return;
	}

	if (!(buttons & B_PRIMARY_MOUSE_BUTTON))
		return;

	int32 line = 0;
	int col = 0;
	_PointToCell(where, line, col);

	if (clicks == 2) {
		_ExpandWordSelection(line, col);
		fSelecting = false;
		Invalidate();
		return;
	}

	if (clicks >= 3) {
		fSelStartLine = fSelEndLine = line;
		fSelStartCol = 0;
		fSelEndCol = fCols - 1;
		fHasSelection = true;
		fSelecting = false;
		Invalidate();
		return;
	}

	fSelStartLine = fSelEndLine = line;
	fSelStartCol = fSelEndCol = col;
	fHasSelection = false;
	fSelecting = true;
	SetMouseEventMask(B_POINTER_EVENTS, B_NO_POINTER_HISTORY);
	Invalidate();
}

void
TerminalView::MouseMoved(BPoint where, uint32 code, const BMessage* dragMessage)
{
	BView::MouseMoved(where, code, dragMessage);
	if (!fSelecting)
		return;

	int32 line = 0;
	int col = 0;
	_PointToCell(where, line, col);

	if (line != fSelEndLine || col != fSelEndCol || !fHasSelection) {
		fSelEndLine = line;
		fSelEndCol = col;
		fHasSelection = (fSelStartLine != fSelEndLine || fSelStartCol != fSelEndCol);
		Invalidate();
	}
}

void
TerminalView::MouseUp(BPoint where)
{
	if (fSelecting) {
		int32 line = 0;
		int col = 0;
		_PointToCell(where, line, col);
		fSelEndLine = line;
		fSelEndCol = col;
		fHasSelection = (fSelStartLine != fSelEndLine || fSelStartCol != fSelEndCol);
		fSelecting = false;
		Invalidate();
	}
	BView::MouseUp(where);
}

void
TerminalView::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case B_MOUSE_WHEEL_CHANGED: {
			if (!fAltScreenActive && fScrollView != NULL) {
				BScrollBar* sb = fScrollView->ScrollBar(B_VERTICAL);
				if (sb != NULL) {
					float dy = 0.0f;
					if (message->FindFloat("be:wheel_delta_y", &dy) == B_OK && dy != 0.0f) {
						float newVal = sb->Value() + dy * 3.0f * fLineHeight;
						float minV = 0.0f, maxV = 0.0f;
						sb->GetRange(&minV, &maxV);
						if (newVal < minV)
							newVal = minV;
						if (newVal > maxV)
							newVal = maxV;
						sb->SetValue(newVal);
					}
					return;
				}
			}
			break;
		}
		default:
			BView::MessageReceived(message);
			break;
	}
}

void
TerminalView::KeyDown(const char* bytes, int32 numBytes)
{
	if (bytes == NULL || numBytes <= 0)
		return;

	uint32 mods = modifiers();
	int32 rawKey = 0;
	if (Window() != NULL && Window()->CurrentMessage() != NULL)
		Window()->CurrentMessage()->FindInt32("key", &rawKey);

	unsigned char ch = static_cast<unsigned char>(bytes[0]);

	// Shift+PageUp / Shift+PageDown for scrollback navigation
	if ((mods & B_SHIFT_KEY) && !fAltScreenActive && fScrollView != NULL) {
		BScrollBar* sb = fScrollView->ScrollBar(B_VERTICAL);
		if (sb != NULL && (ch == B_PAGE_UP || ch == B_PAGE_DOWN)) {
			float step = std::max(fLineHeight, (fRows - 2) * fLineHeight);
			float val = sb->Value() + (ch == B_PAGE_UP ? -step : step);
			float minV = 0.0f, maxV = 0.0f;
			sb->GetRange(&minV, &maxV);
			val = std::max(minV, std::min(maxV, val));
			sb->SetValue(val);
			return;
		}
	}

	if (fPty == NULL || !fPty->IsRunning())
		return;

	auto sendSeq = [&](const char* seq) {
		if (fHasSelection) {
			fHasSelection = false;
			Invalidate();
		}
		_UpdateScrollBar(true);
		fPty->WriteString(seq);
	};

	if (numBytes == 1) {
		switch (ch) {
			case B_RETURN:
				sendSeq("\r");
				return;
			case B_BACKSPACE:
				sendSeq("\x7f");
				return;
			case B_TAB:
				sendSeq((mods & B_SHIFT_KEY) ? "\033[Z" : "\t");
				return;
			case B_ESCAPE:
				sendSeq("\x1b");
				return;
			case B_UP_ARROW:
				sendSeq(fAppCursorKeys ? "\033OA" : "\033[A");
				return;
			case B_DOWN_ARROW:
				sendSeq(fAppCursorKeys ? "\033OB" : "\033[B");
				return;
			case B_RIGHT_ARROW:
				sendSeq(fAppCursorKeys ? "\033OC" : "\033[C");
				return;
			case B_LEFT_ARROW:
				sendSeq(fAppCursorKeys ? "\033OD" : "\033[D");
				return;
			case B_HOME:
				sendSeq(fAppCursorKeys ? "\033OH" : "\033[H");
				return;
			case B_END:
				sendSeq(fAppCursorKeys ? "\033OF" : "\033[F");
				return;
			case B_INSERT:
				sendSeq("\033[2~");
				return;
			case B_DELETE:
				sendSeq("\033[3~");
				return;
			case B_PAGE_UP:
				sendSeq("\033[5~");
				return;
			case B_PAGE_DOWN:
				sendSeq("\033[6~");
				return;
			case B_FUNCTION_KEY: {
				switch (rawKey) {
					case B_F1_KEY:  sendSeq("\033OP"); return;
					case B_F2_KEY:  sendSeq("\033OQ"); return;
					case B_F3_KEY:  sendSeq("\033OR"); return;
					case B_F4_KEY:  sendSeq("\033OS"); return;
					case B_F5_KEY:  sendSeq("\033[15~"); return;
					case B_F6_KEY:  sendSeq("\033[17~"); return;
					case B_F7_KEY:  sendSeq("\033[18~"); return;
					case B_F8_KEY:  sendSeq("\033[19~"); return;
					case B_F9_KEY:  sendSeq("\033[20~"); return;
					case B_F10_KEY: sendSeq("\033[21~"); return;
					case B_F11_KEY: sendSeq("\033[23~"); return;
					case B_F12_KEY: sendSeq("\033[24~"); return;
					default: return;
				}
			}
			default:
				break;
		}
	}

	if (fHasSelection) {
		fHasSelection = false;
		Invalidate();
	}
	_UpdateScrollBar(true);

	fPty->Write(bytes, numBytes);
}

void
TerminalView::CopySelection()
{
	if (!fHasSelection)
		return;

	int32 sLine, eLine;
	int sCol, eCol;
	_NormalizedSelection(sLine, sCol, eLine, eCol);

	BString text;
	for (int32 line = sLine; line <= eLine; ++line) {
		const std::vector<TermCell>& row = _LineAt(line);
		int colStart = (line == sLine) ? sCol : 0;
		int colEnd = (line == eLine) ? eCol : static_cast<int>(row.size()) - 1;
		if (colStart < 0)
			colStart = 0;
		if (colEnd >= static_cast<int>(row.size()))
			colEnd = static_cast<int>(row.size()) - 1;

		BString lineStr;
		for (int c = colStart; c <= colEnd; ++c) {
			uint32 cp = row[c].codepoint;
			if (cp == 0)
				cp = ' ';
			char utf8[5];
			int utf8Len = 0;
			EncodeUtf8(cp, utf8, utf8Len);
			lineStr.Append(utf8, utf8Len);
		}

		// Trim trailing spaces on each selected line
		int32 len = lineStr.Length();
		while (len > 0 && lineStr[len - 1] == ' ')
			--len;
		lineStr.Truncate(len);

		text.Append(lineStr);
		if (line < eLine)
			text.Append("\n");
	}

	if (text.IsEmpty())
		return;

	if (be_clipboard->Lock()) {
		be_clipboard->Clear();
		BMessage* clip = be_clipboard->Data();
		if (clip != NULL) {
			clip->AddData("text/plain", B_MIME_TYPE, text.String(),
				text.Length());
			be_clipboard->Commit();
		}
		be_clipboard->Unlock();
	}
}

void
TerminalView::PasteClipboard()
{
	if (fPty == NULL || !fPty->IsRunning())
		return;

	BString pasted;
	if (be_clipboard->Lock()) {
		BMessage* clip = be_clipboard->Data();
		if (clip != NULL) {
			const char* data = NULL;
			ssize_t dataLen = 0;
			if (clip->FindData("text/plain", B_MIME_TYPE,
					reinterpret_cast<const void**>(&data), &dataLen) == B_OK
				&& data != NULL && dataLen > 0) {
				pasted.SetTo(data, static_cast<int32>(dataLen));
			}
		}
		be_clipboard->Unlock();
	}

	if (pasted.IsEmpty())
		return;

	if (fHasSelection) {
		fHasSelection = false;
		Invalidate();
	}
	_UpdateScrollBar(true);

	if (fBracketedPaste)
		fPty->WriteString("\033[200~");
	fPty->Write(pasted.String(), pasted.Length());
	if (fBracketedPaste)
		fPty->WriteString("\033[201~");
}

void
TerminalView::SelectAll()
{
	int32 total = _TotalLines();
	if (total <= 0)
		return;

	fSelStartLine = 0;
	fSelStartCol = 0;
	fSelEndLine = total - 1;
	fSelEndCol = fCols - 1;
	fHasSelection = true;
	Invalidate();
}

void
TerminalView::ClearBuffer()
{
	fScrollback.clear();
	for (int r = 0; r < fRows; ++r) {
		std::vector<TermCell>& row = _ActiveRow(r);
		std::fill(row.begin(), row.end(), TermCell());
	}
	fCursorRow = 0;
	fCursorCol = 0;
	fPendingWrap = false;
	fHasSelection = false;
	_UpdateScrollBar(true);
	Invalidate();

	// Ask shell to redraw prompt cleanly
	if (fPty != NULL && fPty->IsRunning())
		fPty->WriteString("\x0c"); // Ctrl+L
}

void
TerminalView::ApplyPreferences(const TermPreferences& prefs)
{
	fPrefs = prefs;
	fFontSize = prefs.fontSize;
	TermakuUtil::BuildPalette(fPrefs.colorScheme, fPalette);

	while (static_cast<int32>(fScrollback.size()) > fPrefs.scrollbackLines)
		fScrollback.pop_front();

	int prevCols = fCols;
	int prevRows = fRows;
	_RecalcMetrics();
	if (fCols != prevCols || fRows != prevRows) {
		_ResizeGrid(fCols, fRows);
		UpdatePtySize();
	}
	_UpdateScrollBar(true);
	Invalidate();
}

void
TerminalView::ZoomIn()
{
	if (fFontSize >= kMaxFontSize)
		return;
	fFontSize = std::min(kMaxFontSize, fFontSize + 1.0f);
	fPrefs.fontSize = fFontSize;

	int prevCols = fCols;
	int prevRows = fRows;
	_RecalcMetrics();
	if (fCols != prevCols || fRows != prevRows) {
		_ResizeGrid(fCols, fRows);
		UpdatePtySize();
	}
	_UpdateScrollBar(true);
	Invalidate();
}

void
TerminalView::ZoomOut()
{
	if (fFontSize <= kMinFontSize)
		return;
	fFontSize = std::max(kMinFontSize, fFontSize - 1.0f);
	fPrefs.fontSize = fFontSize;

	int prevCols = fCols;
	int prevRows = fRows;
	_RecalcMetrics();
	if (fCols != prevCols || fRows != prevRows) {
		_ResizeGrid(fCols, fRows);
		UpdatePtySize();
	}
	_UpdateScrollBar(true);
	Invalidate();
}

void
TerminalView::ResetZoom()
{
	fFontSize = kDefaultFontSize;
	fPrefs.fontSize = fFontSize;

	int prevCols = fCols;
	int prevRows = fRows;
	_RecalcMetrics();
	if (fCols != prevCols || fRows != prevRows) {
		_ResizeGrid(fCols, fRows);
		UpdatePtySize();
	}
	_UpdateScrollBar(true);
	Invalidate();
}
