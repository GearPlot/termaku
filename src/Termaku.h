/*****************************************************************/
/* FILE:    Termaku.h                                            */
/* PROGRAM: Termaku                                              */
/* DESCR..: Shared constants, settings structures, utility       */
/*          declarations, and native Haiku class interfaces.     */
/*****************************************************************/

#ifndef TERMAKU_H
#define TERMAKU_H

#include <Application.h>
#include <Button.h>
#include <CheckBox.h>
#include <Clipboard.h>
#include <Directory.h>
#include <Entry.h>
#include <File.h>
#include <FindDirectory.h>
#include <Font.h>
#include <InterfaceDefs.h>
#include <LayoutBuilder.h>
#include <ListItem.h>
#include <ListView.h>
#include <Locker.h>
#include <Menu.h>
#include <MenuBar.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <Message.h>
#include <Messenger.h>
#include <OS.h>
#include <Path.h>
#include <PopUpMenu.h>
#include <Roster.h>
#include <ScrollBar.h>
#include <ScrollView.h>
#include <SeparatorView.h>
#include <SplitView.h>
#include <String.h>
#include <StringView.h>
#include <TextControl.h>
#include <Window.h>

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

// Application signature and constants
static const char* const kAppSignature = "application/x-vnd.Termaku-Terminal";
static const int32 kUserButtonCount = 7;
static const float kMinFontSize = 8.0f;
static const float kMaxFontSize = 36.0f;
static const float kDefaultFontSize = 12.0f;
static const int32 kMinScrollback = 100;
static const int32 kMaxScrollback = 50000;
static const int32 kDefaultScrollback = 2000;
static const int32 kMaxHistoryItems = 30;

// Color scheme identifiers
enum ColorScheme {
	SCHEME_DARK  = 0,
	SCHEME_LIGHT = 1,
	SCHEME_RETRO = 2
};

// BMessage command constants
enum {
	// Menu: MENU
	MSG_MENU_NEW_WINDOW       = 'mnnw',
	MSG_MENU_OPEN_TRACKER     = 'mnot',
	MSG_MENU_CLEAR_BUFFER     = 'mncb',
	MSG_MENU_ABOUT            = 'mnab',
	MSG_MENU_EXIT             = 'mnex',

	// Menu: EDIT
	MSG_MENU_COPY             = 'edcp',
	MSG_MENU_PASTE            = 'edps',
	MSG_MENU_SELECT_ALL       = 'edsa',

	// Menu: SETTINGS
	MSG_MENU_PREFERENCES      = 'stpr',
	MSG_MENU_USER_BUTTONS     = 'stub',

	// Menu: VIEW
	MSG_VIEW_TOGGLE_BROWSER   = 'vwtb',
	MSG_VIEW_TOGGLE_HIDDEN    = 'vwth',
	MSG_VIEW_REFRESH_BROWSER  = 'vwrf',
	MSG_VIEW_ZOOM_IN          = 'vwzi',
	MSG_VIEW_ZOOM_OUT         = 'vwzo',
	MSG_VIEW_ZOOM_RESET       = 'vwzr',

	// Toolbar & File Browser
	MSG_TOOLBAR_HOME          = 'tbhm',
	MSG_TOOLBAR_UP            = 'tbup',
	MSG_BROWSER_INVOKED       = 'brin',

	// Bottom Command Deck & History
	MSG_MACRO_COMMAND         = 'mcmd',
	MSG_USER_BUTTON_CLICKED   = 'ubcl',
	MSG_HISTORY_SELECTED      = 'hsel',

	// PTY -> UI notifications
	MSG_PTY_OUTPUT            = 'ptyo',
	MSG_PTY_EXITED            = 'ptyx',
	MSG_PTY_CWD_CHANGED       = 'ptyc',

	// Settings dialog notifications
	MSG_PREFS_SAVED           = 'prsv',
	MSG_PREFS_CANCELLED       = 'prcn',
	MSG_USER_BUTTONS_SAVED    = 'ubsv',
	MSG_USER_BUTTONS_CANCELLED= 'ubcn',
	MSG_USER_SLOT_SELECTED    = 'ussl',
	MSG_APPLY_PREFS_BROADCAST = 'apbr',
	MSG_APPLY_BUTTONS_BROADCAST = 'abbr',
	MSG_WINDOW_CLOSED         = 'wcls',
	MSG_ABOUT_OPEN_URL        = 'abul',
	MSG_ABOUT_CLOSE           = 'abcl'
};

// Persistent user preferences
struct TermPreferences {
	BString fontFamily;
	float   fontSize;
	int32   colorScheme;
	int32   scrollbackLines;
	bool    syncBrowserWithTerminal;
	bool    showHiddenFiles;
	bool    showFileBrowser;

	TermPreferences();
};

// Persistent custom macro button slot
struct UserButtonConfig {
	BString label;
	BString command;
	bool    executeImmediately;

	UserButtonConfig();
};

// Terminal palette definition
struct TermPalette {
	rgb_color background;
	rgb_color foreground;
	rgb_color cursor;
	rgb_color selectionBg;
	rgb_color ansi16[16];
};

// Single cell in the terminal grid
struct TermCell {
	uint32 codepoint;
	uint32 fgRgb;
	uint32 bgRgb;
	uint8  fgMode; // 0 = default, 1 = 256-color index (stored in fgRgb), 2 = 24-bit RGB
	uint8  bgMode; // 0 = default, 1 = 256-color index (stored in bgRgb), 2 = 24-bit RGB
	uint8  attrs;  // bit 0 = bold, bit 1 = dim, bit 2 = underline, bit 3 = inverse

	TermCell();
};

// Utility & Settings functions (implemented in Settings.cpp)
namespace TermakuUtil {
	BString ShellQuote(const char* raw);
	BString ResolveUserHome();
	BString ResolveAppDir();
	BString NormalizePath(const char* path);
	bool    IsDirectoryPath(const char* path);
	void    BuildPalette(int32 scheme, TermPalette& outPalette);
	BFont   ResolveTerminalFont(const char* familyName, float size);
	void    LoadBashHistory(std::vector<BString>& outCommands, int32 maxCount);
}

class SettingsManager {
public:
	static status_t LoadPreferences(TermPreferences& outPrefs);
	static status_t SavePreferences(const TermPreferences& prefs);
	static status_t LoadUserButtons(UserButtonConfig outButtons[kUserButtonCount]);
	static status_t SaveUserButtons(const UserButtonConfig buttons[kUserButtonCount]);

private:
	static status_t _GetSettingsPath(const char* filename, BPath& outPath);
};

// PTY + background reader thread manager (implemented in PtySession.cpp)
class PtySession {
public:
							PtySession();
							~PtySession();

	status_t				Start(const char* workingDir, int cols, int rows,
								const BMessenger& target);
	void					Stop();

	ssize_t					Write(const char* data, ssize_t length);
	ssize_t					WriteString(const char* text);
	void					Resize(int cols, int rows);

	bool					IsRunning() const;
	pid_t					ChildPid() const { return fChildPid; }

private:
	static int32			_ReaderThreadEntry(void* arg);
	void					_ReaderLoop();
	status_t				_CreateBashRcFile(BString& outRcPath);

	mutable BLocker			fLock;
	int						fMasterFd;
	pid_t					fChildPid;
	thread_id				fReaderThread;
	volatile bool			fStopRequested;
	BMessenger				fTarget;
	BString					fTempRcPath;
};

// Native Haiku VT100/xterm-256color Terminal BView (implemented in TerminalView.cpp)
class TerminalView : public BView {
public:
							TerminalView(const char* name,
								const TermPreferences& prefs,
								PtySession* pty,
								const BMessenger& windowTarget);
	virtual					~TerminalView();

	virtual void			AttachedToWindow();
	virtual void			DetachedFromWindow();
	virtual void			Draw(BRect updateRect);
	virtual void			FrameResized(float newWidth, float newHeight);
	virtual void			KeyDown(const char* bytes, int32 numBytes);
	virtual void			MouseDown(BPoint where);
	virtual void			MouseMoved(BPoint where, uint32 code,
								const BMessage* dragMessage);
	virtual void			MouseUp(BPoint where);
	virtual void			MessageReceived(BMessage* message);
	virtual void			MakeFocus(bool focusState = true);
	virtual void			TargetedByScrollView(BScrollView* scrollView);

	void					FeedData(const char* data, ssize_t length);
	void					CopySelection();
	void					PasteClipboard();
	void					SelectAll();
	void					ClearBuffer();

	void					ApplyPreferences(const TermPreferences& prefs);
	void					ZoomIn();
	void					ZoomOut();
	void					ResetZoom();
	float					FontSize() const { return fFontSize; }

	void					UpdatePtySize();
	int						Cols() const { return fCols; }
	int						Rows() const { return fRows; }

private:
	enum ParseState {
		STATE_GROUND = 0,
		STATE_ESC,
		STATE_CSI,
		STATE_OSC,
		STATE_CHARSET
	};

	struct SavedCursor {
		int row;
		int col;
		TermCell templateCell;
	};

	void					_RecalcMetrics();
	void					_ResizeGrid(int newCols, int newRows);
	void					_ResetTerminal(bool clearScrollback);
	void					_EnsureScreenSize();
	std::vector<TermCell>&	_ActiveRow(int row);
	const std::vector<TermCell>& _LineAt(int32 globalLine) const;
	int32					_TotalLines() const;

	void					_ProcessCodepoint(uint32 cp);
	void					_ProcessByte(unsigned char ch);
	void					_HandleCSI(char finalChar);
	void					_HandleSGR(const std::vector<int>& params);
	void					_HandleOSC(const std::string& oscPayload);

	void					_PutChar(uint32 cp);
	void					_NewLine();
	void					_ReverseIndex();
	void					_ScrollUp(int top, int bottom, int count, bool pushScrollback);
	void					_ScrollDown(int top, int bottom, int count);
	void					_EraseInLine(int mode);
	void					_EraseInDisplay(int mode);
	void					_InsertChars(int count);
	void					_DeleteChars(int count);
	void					_InsertLines(int count);
	void					_DeleteLines(int count);
	void					_SwitchAltScreen(bool enable);

	void					_UpdateScrollBar(bool snapToBottom);
	void					_PointToCell(BPoint where, int32& outLine, int& outCol) const;
	bool					_IsCellSelected(int32 globalLine, int col) const;
	void					_NormalizedSelection(int32& sLine, int& sCol,
								int32& eLine, int& eCol) const;
	void					_ExpandWordSelection(int32 line, int col);
	rgb_color				_ResolveColor(uint8 mode, uint32 value, bool isFg,
								uint8 attrs) const;
	void					_InvalidateCellRange();

	PtySession*				fPty;
	BMessenger				fWindowTarget;
	BScrollView*			fScrollView;

	TermPreferences			fPrefs;
	TermPalette				fPalette;
	BFont					fFont;
	float					fFontSize;
	float					fCharWidth;
	float					fLineHeight;
	float					fFontAscent;

	int						fCols;
	int						fRows;
	int						fCursorRow;
	int						fCursorCol;
	int						fScrollTop;
	int						fScrollBottom;
	bool					fPendingWrap;
	bool					fCursorVisible;
	bool					fAppCursorKeys;
	bool					fBracketedPaste;
	bool					fAltScreenActive;

	TermCell				fCurrentAttr;
	SavedCursor				fSavedPrimary;
	SavedCursor				fSavedAlt;

	std::deque<std::vector<TermCell> >	fScrollback;
	std::vector<std::vector<TermCell> >	fPrimaryGrid;
	std::vector<std::vector<TermCell> >	fAltGrid;

	// Parser state
	ParseState				fParseState;
	std::string				fCsiParams;
	std::string				fOscBuffer;
	bool					fOscEscSeen;
	uint32					fUtf8Codepoint;
	int						fUtf8Remaining;

	// Mouse selection state
	bool					fHasSelection;
	bool					fSelecting;
	int32					fSelStartLine;
	int						fSelStartCol;
	int32					fSelEndLine;
	int						fSelEndCol;
};

// File browser item & list view (implemented in FileBrowserView.cpp)
class FileListItem : public BStringItem {
public:
							FileListItem(const char* name,
								const char* fullPath,
								bool isDirectory);

	virtual void			DrawItem(BView* owner, BRect frame,
								bool complete = false);

	const char*				Name() const { return fName.String(); }
	const char*				FullPath() const { return fFullPath.String(); }
	bool					IsDirectory() const { return fIsDirectory; }

private:
	BString					fName;
	BString					fFullPath;
	bool					fIsDirectory;
};

class FileBrowserView : public BListView {
public:
							FileBrowserView(const char* name);
	virtual					~FileBrowserView();

	status_t				LoadDirectory(const char* path, bool showHidden);
	const char*				CurrentPath() const { return fCurrentPath.String(); }
	bool					SelectedItemInfo(BString& outFullPath,
								bool& outIsDir) const;

private:
	void					_ClearItems();

	BString					fCurrentPath;
};

// Dynamic BASH HISTORY popup menu (implemented in MainWindow.cpp)
class HistoryPopUpMenu : public BPopUpMenu {
public:
							HistoryPopUpMenu(const char* name,
								const BMessenger& target);
	virtual void			AttachedToWindow();
	void					RefreshHistory();

private:
	BMessenger				fTarget;
};

// SETTINGS -> Terminal Preferences... modal window (implemented in SettingsWindows.cpp)
class PreferencesWindow : public BWindow {
public:
							PreferencesWindow(BWindow* parent,
								const TermPreferences& prefs);
	virtual					~PreferencesWindow();

	virtual void			MessageReceived(BMessage* message);
	virtual bool			QuitRequested();

private:
	void					_GatherAndSave();

	BMessenger				fParentMessenger;
	TermPreferences			fPrefs;

	BPopUpMenu*				fFontMenu;
	BMenuField*				fFontField;
	BTextControl*			fFontSizeControl;
	BPopUpMenu*				fSchemeMenu;
	BMenuField*				fSchemeField;
	BTextControl*			fScrollbackControl;
	BCheckBox*				fSyncCheckBox;
	BButton*				fSaveButton;
	BButton*				fCancelButton;
};

// SETTINGS -> Configure User Buttons... modal window (implemented in SettingsWindows.cpp)
class UserButtonsWindow : public BWindow {
public:
							UserButtonsWindow(BWindow* parent,
								const UserButtonConfig buttons[kUserButtonCount]);
	virtual					~UserButtonsWindow();

	virtual void			MessageReceived(BMessage* message);
	virtual bool			QuitRequested();

private:
	void					_LoadSlotIntoFields(int32 slotIndex);
	void					_StoreFieldsIntoSlot(int32 slotIndex);

	BMessenger				fParentMessenger;
	UserButtonConfig		fButtons[kUserButtonCount];
	int32					fCurrentSlot;

	BPopUpMenu*				fSlotMenu;
	BMenuField*				fSlotField;
	BTextControl*			fLabelControl;
	BTextControl*			fCommandControl;
	BCheckBox*				fExecImmediatelyCheck;
	BButton*				fSaveButton;
	BButton*				fCancelButton;
};

// MENU -> About Termaku... modal window (implemented in SettingsWindows.cpp)
class AboutWindow : public BWindow {
public:
							AboutWindow(BWindow* parent);
	virtual					~AboutWindow();

	virtual void			MessageReceived(BMessage* message);
	virtual bool			QuitRequested();
};

// Main application window (implemented in MainWindow.cpp)
class MainWindow : public BWindow {
public:
							MainWindow(const char* initialDir = NULL);
	virtual					~MainWindow();

	virtual void			MessageReceived(BMessage* message);
	virtual bool			QuitRequested();

	void					ApplyPreferences(const TermPreferences& prefs);
	void					ApplyUserButtons(
								const UserButtonConfig buttons[kUserButtonCount]);

private:
	void					_BuildMenuBar();
	void					_UpdateMenuStates();
	void					_UpdateUserButtonLabels();
	void					_UpdateWindowTitle();
	void					_SendCommandToPty(const char* command,
								bool executeImmediately, bool focusTerminal);
	void					_ChangeDirectoryFromBrowser(const char* path);
	void					_OpenFileNative(const char* fullPath);
	void					_OpenFolderInTracker(const char* path);
	void					_ToggleFileBrowser(bool show);
	void					_CloseChildWindows();

	BMenuBar*				fMenuBar;
	BMenuItem*				fToggleBrowserItem;
	BMenuItem*				fShowHiddenItem;

	BSplitView*				fSplitView;
	BScrollView*			fFileScrollView;
	FileBrowserView*		fFileBrowser;
	BScrollView*			fTerminalScrollView;
	TerminalView*			fTerminalView;

	HistoryPopUpMenu*		fHistoryMenu;
	BButton*				fUserButtons[kUserButtonCount];

	PtySession				fPty;
	TermPreferences			fPrefs;
	UserButtonConfig		fUserButtonConfigs[kUserButtonCount];

	BString					fCurrentDir;
	BString					fSuppressNextOsc7Dir;

	BMessenger				fPrefsWindow;
	BMessenger				fUserButtonsWindow;
	BMessenger				fAboutWindow;
};

// Application class (implemented in MainWindow.cpp)
class TerminalApp : public BApplication {
public:
							TerminalApp();
	virtual					~TerminalApp();

	virtual void			MessageReceived(BMessage* message);
	virtual bool			QuitRequested();

	const TermPreferences&	Preferences() const { return fPrefs; }
	const UserButtonConfig*	UserButtons() const { return fUserButtons; }
	void					OpenNewWindow(const char* initialDir = NULL);

private:
	void					_BroadcastMessage(uint32 what);

	TermPreferences			fPrefs;
	UserButtonConfig		fUserButtons[kUserButtonCount];
	int32					fWindowCount;
};

#endif // TERMAKU_H
