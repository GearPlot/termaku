/*****************************************************************/
/* FILE:    MainWindow.cpp                                       */
/* PROGRAM: Termaku                                              */
/* DESCR..: MainWindow (preserving TerminalLayout.cpp UI),       */
/*          dynamic BASH HISTORY menu, two-way browser/PTY sync, */
/*          TerminalApp lifecycle, and main() entry point.       */
/*****************************************************************/

#include "Termaku.h"

#include <cstdio>
#include <cstdlib>
#include <unistd.h>

// ---------------------------------------------------------------------------
// HistoryPopUpMenu
// ---------------------------------------------------------------------------

HistoryPopUpMenu::HistoryPopUpMenu(const char* name, const BMessenger& target)
	:
	BPopUpMenu(name, false, false),
	fTarget(target)
{
	SetLabelFromMarked(false);
	RefreshHistory();
}

void
HistoryPopUpMenu::RefreshHistory()
{
	RemoveItems(0, CountItems(), true);

	std::vector<BString> commands;
	TermakuUtil::LoadBashHistory(commands, kMaxHistoryItems);

	if (commands.empty()) {
		BMenuItem* emptyItem = new BMenuItem("(No bash history)", NULL);
		emptyItem->SetEnabled(false);
		AddItem(emptyItem);
	} else {
		for (size_t i = 0; i < commands.size(); ++i) {
			BMessage* msg = new BMessage(MSG_HISTORY_SELECTED);
			msg->AddString("command", commands[i]);
			BMenuItem* item = new BMenuItem(commands[i].String(), msg);
			item->SetTarget(fTarget);
			AddItem(item);
		}
	}
}

void
HistoryPopUpMenu::AttachedToWindow()
{
	RefreshHistory();
	BPopUpMenu::AttachedToWindow();
}

// ---------------------------------------------------------------------------
// MainWindow
// ---------------------------------------------------------------------------

MainWindow::MainWindow(const char* initialDir)
	:
	BWindow(BRect(0, 0, 849, 625), "Termaku", B_TITLED_WINDOW, 0),
	fMenuBar(NULL),
	fToggleBrowserItem(NULL),
	fShowHiddenItem(NULL),
	fSplitView(NULL),
	fFileScrollView(NULL),
	fFileBrowser(NULL),
	fTerminalScrollView(NULL),
	fTerminalView(NULL),
	fHistoryMenu(NULL)
{
	for (int32 i = 0; i < kUserButtonCount; ++i)
		fUserButtons[i] = NULL;

	TerminalApp* app = dynamic_cast<TerminalApp*>(be_app);
	if (app != NULL) {
		fPrefs = app->Preferences();
		for (int32 i = 0; i < kUserButtonCount; ++i)
			fUserButtonConfigs[i] = app->UserButtons()[i];
	} else {
		SettingsManager::LoadPreferences(fPrefs);
		SettingsManager::LoadUserButtons(fUserButtonConfigs);
	}

	if (initialDir != NULL && initialDir[0] != '\0'
		&& TermakuUtil::IsDirectoryPath(initialDir)) {
		fCurrentDir = TermakuUtil::NormalizePath(initialDir);
	} else {
		fCurrentDir = TermakuUtil::ResolveUserHome();
	}

	_BuildMenuBar();

	// Top toolbar buttons
	auto makeToolbarButton = [](const char* name, const char* label,
		uint32 what) -> BButton* {
		BButton* button = new BButton(name, label, new BMessage(what));
		button->SetExplicitMinSize(BSize(48, B_SIZE_UNSET));
		return button;
	};

	BButton* homeButton = makeToolbarButton("home", "~/", MSG_TOOLBAR_HOME);
	BButton* upButton = makeToolbarButton("up", "..", MSG_TOOLBAR_UP);
	BButton* copyButton = makeToolbarButton("copy", "COPY", MSG_MENU_COPY);
	BButton* pasteButton = makeToolbarButton("paste", "PASTE", MSG_MENU_PASTE);

	// Left panel: native Haiku file browser
	fFileBrowser = new FileBrowserView("file_browser");
	fFileScrollView = new BScrollView("file_scroll", fFileBrowser, 0,
		false, true, B_FANCY_BORDER);
	fFileScrollView->SetExplicitMinSize(BSize(150, 200));

	// Right panel: PTY-backed VT100/xterm-256color terminal view
	fTerminalView = new TerminalView("terminal", fPrefs, &fPty,
		BMessenger(this));
	fTerminalScrollView = new BScrollView("terminal_scroll", fTerminalView, 0,
		false, true, B_FANCY_BORDER);
	fTerminalScrollView->SetExplicitMinSize(BSize(300, 200));

	// Bottom panel: 7x3 action grid + dynamic BASH HISTORY menu
	auto makeMacroButton = [](const char* name, const char* label,
		const char* cmd, bool executeImmediately) -> BButton* {
		BMessage* msg = new BMessage(MSG_MACRO_COMMAND);
		msg->AddString("command", cmd);
		msg->AddBool("exec_immediately", executeImmediately);
		BButton* button = new BButton(name, label, msg);
		button->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
		return button;
	};

	for (int32 i = 0; i < kUserButtonCount; ++i) {
		char btnName[16];
		snprintf(btnName, sizeof(btnName), "user%d", static_cast<int>(i + 1));
		BMessage* msg = new BMessage(MSG_USER_BUTTON_CLICKED);
		msg->AddInt32("slot", i);
		fUserButtons[i] = new BButton(btnName,
			fUserButtonConfigs[i].label.String(), msg);
		fUserButtons[i]->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
	}

	fHistoryMenu = new HistoryPopUpMenu("BASH HISTORY", BMessenger(this));
	BMenuField* historyField = new BMenuField("bash_history", NULL,
		fHistoryMenu);
	historyField->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));

	// Build window layout matching TerminalLayout.cpp
	fSplitView = new BSplitView(B_HORIZONTAL, B_USE_HALF_ITEM_SPACING);
	BLayoutBuilder::Split<>(fSplitView)
		.SetInsets(B_USE_SMALL_SPACING)
		.Add(fFileScrollView, 0.30f)
		.Add(fTerminalScrollView, 0.70f);

	BLayoutBuilder::Group<>(this, B_VERTICAL, 0)
		.Add(fMenuBar)
		.AddGroup(B_HORIZONTAL, B_USE_SMALL_SPACING)
			.SetInsets(B_USE_SMALL_SPACING)
			.Add(homeButton)
			.Add(upButton)
			.Add(copyButton)
			.Add(pasteButton)
			.AddGlue()
		.End()
		.Add(new BSeparatorView(B_HORIZONTAL))
		.Add(fSplitView, 1.0f)
		.Add(new BSeparatorView(B_HORIZONTAL))
		.AddGrid(B_USE_SMALL_SPACING, B_USE_SMALL_SPACING)
			.SetInsets(B_USE_SMALL_SPACING)
			// Row 0
			.Add(makeMacroButton("pkg_update", "pkgman update",
				"pkgman update", true), 0, 0)
			.Add(makeMacroButton("pkg_sync", "pkgman full-sync",
				"pkgman full-sync", true), 1, 0)
			.Add(historyField, 2, 0, 5, 1)
			// Row 1
			.Add(makeMacroButton("nano", "nano", "nano", true), 0, 1)
			.Add(makeMacroButton("make_clean", "make clean",
				"make clean", true), 1, 1)
			.Add(makeMacroButton("make", "make", "make", true), 2, 1)
			.Add(makeMacroButton("make_install", "make install",
				"make install", true), 3, 1)
			.Add(makeMacroButton("chmod", "chmod +x",
				"chmod +x", false), 4, 1)
			.Add(makeMacroButton("mkdir", "mkdir", "mkdir", false), 5, 1)
			.Add(makeMacroButton("clear", "clear", "clear", true), 6, 1)
			// Row 2: 7 User-Defined slots
			.Add(fUserButtons[0], 0, 2)
			.Add(fUserButtons[1], 1, 2)
			.Add(fUserButtons[2], 2, 2)
			.Add(fUserButtons[3], 3, 2)
			.Add(fUserButtons[4], 4, 2)
			.Add(fUserButtons[5], 5, 2)
			.Add(fUserButtons[6], 6, 2)
		.End();

	CenterOnScreen();

	// Apply initial visibility and populate file browser
	_ToggleFileBrowser(fPrefs.showFileBrowser);
	_UpdateMenuStates();
	_UpdateUserButtonLabels();
	fFileBrowser->LoadDirectory(fCurrentDir.String(), fPrefs.showHiddenFiles);
	_UpdateWindowTitle();

	// Start PTY + bash session
	fPty.Start(fCurrentDir.String(), fTerminalView->Cols(),
		fTerminalView->Rows(), BMessenger(this));
	fTerminalView->MakeFocus(true);
}

MainWindow::~MainWindow()
{
	fPty.Stop();
}

void
MainWindow::_BuildMenuBar()
{
	fMenuBar = new BMenuBar("menu_bar");

	BMenu* menuMenu = new BMenu("MENU");
	menuMenu->AddItem(new BMenuItem("New Window",
		new BMessage(MSG_MENU_NEW_WINDOW), 'N'));
	menuMenu->AddItem(new BMenuItem("Open Current Folder in Tracker",
		new BMessage(MSG_MENU_OPEN_TRACKER), 'O'));
	menuMenu->AddSeparatorItem();
	menuMenu->AddItem(new BMenuItem("Clear Buffer",
		new BMessage(MSG_MENU_CLEAR_BUFFER), 'K'));
	menuMenu->AddSeparatorItem();
	menuMenu->AddItem(new BMenuItem("About",
		new BMessage(MSG_MENU_ABOUT)));
	menuMenu->AddSeparatorItem();
	menuMenu->AddItem(new BMenuItem("Exit",
		new BMessage(MSG_MENU_EXIT), 'Q'));

	BMenu* editMenu = new BMenu("EDIT");
	editMenu->AddItem(new BMenuItem("Copy",
		new BMessage(MSG_MENU_COPY), 'C'));
	editMenu->AddItem(new BMenuItem("Paste",
		new BMessage(MSG_MENU_PASTE), 'V'));
	editMenu->AddSeparatorItem();
	editMenu->AddItem(new BMenuItem("Select All",
		new BMessage(MSG_MENU_SELECT_ALL), 'A'));

	BMenu* settingsMenu = new BMenu("SETTINGS");
	settingsMenu->AddItem(new BMenuItem("Terminal Preferences...",
		new BMessage(MSG_MENU_PREFERENCES)));
	settingsMenu->AddItem(new BMenuItem("Configure User Buttons...",
		new BMessage(MSG_MENU_USER_BUTTONS)));

	BMenu* viewMenu = new BMenu("VIEW");
	fToggleBrowserItem = new BMenuItem("Toggle File Browser",
		new BMessage(MSG_VIEW_TOGGLE_BROWSER), 'B');
	fShowHiddenItem = new BMenuItem("Show Hidden Files",
		new BMessage(MSG_VIEW_TOGGLE_HIDDEN), 'H');
	viewMenu->AddItem(fToggleBrowserItem);
	viewMenu->AddItem(fShowHiddenItem);
	viewMenu->AddItem(new BMenuItem("Refresh File Browser",
		new BMessage(MSG_VIEW_REFRESH_BROWSER), 'R'));
	viewMenu->AddSeparatorItem();
	viewMenu->AddItem(new BMenuItem("Zoom In",
		new BMessage(MSG_VIEW_ZOOM_IN), '+'));
	viewMenu->AddItem(new BMenuItem("Zoom Out",
		new BMessage(MSG_VIEW_ZOOM_OUT), '-'));
	viewMenu->AddItem(new BMenuItem("Reset Zoom",
		new BMessage(MSG_VIEW_ZOOM_RESET), '0'));

	fMenuBar->AddItem(menuMenu);
	fMenuBar->AddItem(editMenu);
	fMenuBar->AddItem(settingsMenu);
	fMenuBar->AddItem(viewMenu);
}

void
MainWindow::_UpdateMenuStates()
{
	if (fToggleBrowserItem != NULL)
		fToggleBrowserItem->SetMarked(fPrefs.showFileBrowser);
	if (fShowHiddenItem != NULL)
		fShowHiddenItem->SetMarked(fPrefs.showHiddenFiles);
}

void
MainWindow::_UpdateUserButtonLabels()
{
	for (int32 i = 0; i < kUserButtonCount; ++i) {
		if (fUserButtons[i] == NULL)
			continue;
		BString label = fUserButtonConfigs[i].label;
		label.Trim();
		if (label.IsEmpty())
			label = "user defined";
		fUserButtons[i]->SetLabel(label.String());
	}
}

void
MainWindow::_UpdateWindowTitle()
{
	BString title("Termaku - ");
	title.Append(fCurrentDir);
	SetTitle(title.String());
}

void
MainWindow::_SendCommandToPty(const char* command, bool executeImmediately,
	bool focusTerminal)
{
	if (command == NULL || command[0] == '\0' || !fPty.IsRunning())
		return;

	BString payload(command);
	if (executeImmediately) {
		if (!payload.EndsWith("\n"))
			payload.Append("\n");
	} else {
		if (!payload.EndsWith(" "))
			payload.Append(" ");
	}

	fPty.Write(payload.String(), payload.Length());
	if (focusTerminal && fTerminalView != NULL)
		fTerminalView->MakeFocus(true);
}

void
MainWindow::_ChangeDirectoryFromBrowser(const char* path)
{
	if (path == NULL || path[0] == '\0')
		return;

	BString normPath = TermakuUtil::NormalizePath(path);
	if (!TermakuUtil::IsDirectoryPath(normPath.String()))
		return;

	fCurrentDir = normPath;
	fSuppressNextOsc7Dir = normPath;
	fFileBrowser->LoadDirectory(fCurrentDir.String(), fPrefs.showHiddenFiles);
	_UpdateWindowTitle();

	if (fPty.IsRunning()) {
		BString cmd("cd ");
		cmd.Append(TermakuUtil::ShellQuote(normPath.String()));
		cmd.Append("\n");
		fPty.WriteString(cmd.String());
	}
}

void
MainWindow::_OpenFileNative(const char* fullPath)
{
	if (fullPath == NULL || fullPath[0] == '\0')
		return;

	entry_ref ref;
	if (get_ref_for_path(fullPath, &ref) == B_OK) {
		status_t res = be_roster->Launch(&ref);
		if (res == B_OK || res == B_ALREADY_RUNNING)
			return;
	}

	// Fallback to Haiku /bin/open asynchronously without polluting PTY input
	pid_t pid = fork();
	if (pid == 0) {
		execl("/bin/open", "open", fullPath, static_cast<char*>(NULL));
		_exit(127);
	}
}

void
MainWindow::_OpenFolderInTracker(const char* path)
{
	if (path == NULL || path[0] == '\0')
		return;

	entry_ref ref;
	if (get_ref_for_path(path, &ref) == B_OK) {
		status_t res = be_roster->Launch(&ref);
		if (res == B_OK || res == B_ALREADY_RUNNING)
			return;
	}

	pid_t pid = fork();
	if (pid == 0) {
		execl("/bin/open", "open", path, static_cast<char*>(NULL));
		_exit(127);
	}
}

void
MainWindow::_ToggleFileBrowser(bool show)
{
	if (fFileScrollView == NULL)
		return;

	if (show) {
		if (fFileScrollView->IsHidden())
			fFileScrollView->Show();
	} else {
		if (!fFileScrollView->IsHidden())
			fFileScrollView->Hide();
	}

	if (fSplitView != NULL)
		fSplitView->InvalidateLayout();
	Layout(true);

	if (fTerminalView != NULL)
		fTerminalView->UpdatePtySize();
}

void
MainWindow::_CloseChildWindows()
{
	if (fPrefsWindow.IsValid())
		fPrefsWindow.SendMessage(B_QUIT_REQUESTED);
	if (fUserButtonsWindow.IsValid())
		fUserButtonsWindow.SendMessage(B_QUIT_REQUESTED);
	if (fAboutWindow.IsValid())
		fAboutWindow.SendMessage(B_QUIT_REQUESTED);
}

void
MainWindow::ApplyPreferences(const TermPreferences& prefs)
{
	bool hiddenChanged = (fPrefs.showHiddenFiles != prefs.showHiddenFiles);
	bool browserChanged = (fPrefs.showFileBrowser != prefs.showFileBrowser);
	bool syncTurnedOn = (!fPrefs.syncBrowserWithTerminal
		&& prefs.syncBrowserWithTerminal);

	fPrefs = prefs;
	if (fTerminalView != NULL)
		fTerminalView->ApplyPreferences(fPrefs);

	if (browserChanged)
		_ToggleFileBrowser(fPrefs.showFileBrowser);
	if (hiddenChanged || syncTurnedOn)
		fFileBrowser->LoadDirectory(fCurrentDir.String(), fPrefs.showHiddenFiles);

	_UpdateMenuStates();
}

void
MainWindow::ApplyUserButtons(const UserButtonConfig buttons[kUserButtonCount])
{
	for (int32 i = 0; i < kUserButtonCount; ++i)
		fUserButtonConfigs[i] = buttons[i];
	_UpdateUserButtonLabels();
}

void
MainWindow::MessageReceived(BMessage* message)
{
	switch (message->what) {
		// PTY reader notifications
		case MSG_PTY_OUTPUT: {
			const char* data = NULL;
			ssize_t length = 0;
			if (message->FindData("data", B_RAW_TYPE,
					reinterpret_cast<const void**>(&data), &length) == B_OK
				&& data != NULL && length > 0 && fTerminalView != NULL) {
				fTerminalView->FeedData(data, length);
			}
			break;
		}

		case MSG_PTY_EXITED:
			PostMessage(B_QUIT_REQUESTED);
			break;
			
		case MSG_MENU_ABOUT: {
			if (fAboutWindow.IsValid()) {
				BLooper* looper = NULL;
				BHandler* handler = fAboutWindow.Target(&looper);
				BWindow* win = dynamic_cast<BWindow*>(handler);
				if (win != NULL && win->Lock()) {
					win->Activate(true);
					win->Unlock();
					break;
				}
			}
			AboutWindow* win = new AboutWindow(this);
			fAboutWindow = BMessenger(win);
			win->Show();
			break;
		}

		case MSG_PTY_CWD_CHANGED: {
			BString cwd;
			if (fHistoryMenu != NULL) fHistoryMenu->RefreshHistory();
			if (message->FindString("cwd", &cwd) == B_OK && !cwd.IsEmpty()) {
				BString norm = TermakuUtil::NormalizePath(cwd.String());
				if (fSuppressNextOsc7Dir == norm) {
					fSuppressNextOsc7Dir = "";
					break;
				}
				fSuppressNextOsc7Dir = "";
				if (TermakuUtil::IsDirectoryPath(norm.String())) {
					fCurrentDir = norm;
					_UpdateWindowTitle();
					if (fPrefs.syncBrowserWithTerminal) {
						fFileBrowser->LoadDirectory(fCurrentDir.String(),
							fPrefs.showHiddenFiles);
					}
				}
			}
			break;
		}

		// MENU
		case MSG_MENU_NEW_WINDOW: {
			BMessage msg(MSG_MENU_NEW_WINDOW);
			msg.AddString("cwd", fCurrentDir);
			be_app->PostMessage(&msg);
			break;
		}

		case MSG_MENU_OPEN_TRACKER:
			_OpenFolderInTracker(fCurrentDir.String());
			break;

		case MSG_MENU_CLEAR_BUFFER:
			if (fTerminalView != NULL) {
				fTerminalView->ClearBuffer();
				fTerminalView->MakeFocus(true);
			}
			break;

		case MSG_MENU_EXIT:
			be_app->PostMessage(B_QUIT_REQUESTED);
			break;

		// EDIT
		case MSG_MENU_COPY:
			if (fTerminalView != NULL) {
				fTerminalView->CopySelection();
				fTerminalView->MakeFocus(true);
			}
			break;

		case MSG_MENU_PASTE:
			if (fTerminalView != NULL) {
				fTerminalView->PasteClipboard();
				fTerminalView->MakeFocus(true);
			}
			break;

		case MSG_MENU_SELECT_ALL:
			if (fTerminalView != NULL) {
				fTerminalView->SelectAll();
				fTerminalView->MakeFocus(true);
			}
			break;

		// SETTINGS
		case MSG_MENU_PREFERENCES: {
			if (fPrefsWindow.IsValid()) {
				BLooper* looper = NULL;
				BHandler* handler = fPrefsWindow.Target(&looper);
				BWindow* win = dynamic_cast<BWindow*>(handler);
				if (win != NULL && win->Lock()) {
					win->Activate(true);
					win->Unlock();
					break;
				}
			}
			PreferencesWindow* win = new PreferencesWindow(this, fPrefs);
			fPrefsWindow = BMessenger(win);
			win->Show();
			break;
		}

		case MSG_MENU_USER_BUTTONS: {
			if (fUserButtonsWindow.IsValid()) {
				BLooper* looper = NULL;
				BHandler* handler = fUserButtonsWindow.Target(&looper);
				BWindow* win = dynamic_cast<BWindow*>(handler);
				if (win != NULL && win->Lock()) {
					win->Activate(true);
					win->Unlock();
					break;
				}
			}
			UserButtonsWindow* win = new UserButtonsWindow(this,
				fUserButtonConfigs);
			fUserButtonsWindow = BMessenger(win);
			win->Show();
			break;
		}

		// VIEW
		case MSG_VIEW_TOGGLE_BROWSER:
			fPrefs.showFileBrowser = !fPrefs.showFileBrowser;
			_ToggleFileBrowser(fPrefs.showFileBrowser);
			_UpdateMenuStates();
			SettingsManager::SavePreferences(fPrefs);
			break;

		case MSG_VIEW_TOGGLE_HIDDEN:
			fPrefs.showHiddenFiles = !fPrefs.showHiddenFiles;
			_UpdateMenuStates();
			fFileBrowser->LoadDirectory(fCurrentDir.String(),
				fPrefs.showHiddenFiles);
			SettingsManager::SavePreferences(fPrefs);
			break;

		case MSG_VIEW_REFRESH_BROWSER:
			fFileBrowser->LoadDirectory(fCurrentDir.String(),
				fPrefs.showHiddenFiles);
			break;

		case MSG_VIEW_ZOOM_IN:
			if (fTerminalView != NULL) {
				fTerminalView->ZoomIn();
				fPrefs.fontSize = fTerminalView->FontSize();
				SettingsManager::SavePreferences(fPrefs);
			}
			break;

		case MSG_VIEW_ZOOM_OUT:
			if (fTerminalView != NULL) {
				fTerminalView->ZoomOut();
				fPrefs.fontSize = fTerminalView->FontSize();
				SettingsManager::SavePreferences(fPrefs);
			}
			break;

		case MSG_VIEW_ZOOM_RESET:
			if (fTerminalView != NULL) {
				fTerminalView->ResetZoom();
				fPrefs.fontSize = fTerminalView->FontSize();
				SettingsManager::SavePreferences(fPrefs);
			}
			break;

		// Toolbar & File Browser
		case MSG_TOOLBAR_HOME: {
			BString home = TermakuUtil::ResolveUserHome();
			fCurrentDir = home;
			fSuppressNextOsc7Dir = home;
			fFileBrowser->LoadDirectory(fCurrentDir.String(),
				fPrefs.showHiddenFiles);
			_UpdateWindowTitle();
			if (fPty.IsRunning())
				fPty.WriteString("cd ~\n");
			if (fTerminalView != NULL)
				fTerminalView->MakeFocus(true);
			break;
		}

		case MSG_TOOLBAR_UP: {
			BPath cur(fCurrentDir.String());
			BPath parent;
			if (cur.GetParent(&parent) == B_OK && parent.Path() != NULL) {
				BString parentStr = TermakuUtil::NormalizePath(parent.Path());
				fCurrentDir = parentStr;
				fSuppressNextOsc7Dir = parentStr;
				fFileBrowser->LoadDirectory(fCurrentDir.String(),
					fPrefs.showHiddenFiles);
				_UpdateWindowTitle();
			}
			if (fPty.IsRunning())
				fPty.WriteString("cd ..\n");
			if (fTerminalView != NULL)
				fTerminalView->MakeFocus(true);
			break;
		}

		case MSG_BROWSER_INVOKED: {
			BString fullPath;
			bool isDir = false;
			if (fFileBrowser->SelectedItemInfo(fullPath, isDir)) {
				if (isDir)
					_ChangeDirectoryFromBrowser(fullPath.String());
				else
					_OpenFileNative(fullPath.String());
			}
			break;
		}

		// Bottom Command Deck & Dynamic History
		case MSG_MACRO_COMMAND: {
			BString cmd;
			bool execNow = true;
			if (message->FindString("command", &cmd) == B_OK) {
				message->FindBool("exec_immediately", &execNow);
				_SendCommandToPty(cmd.String(), execNow, true);
			}
			break;
		}

		case MSG_USER_BUTTON_CLICKED: {
			int32 slot = -1;
			if (message->FindInt32("slot", &slot) == B_OK
				&& slot >= 0 && slot < kUserButtonCount) {
				const UserButtonConfig& cfg = fUserButtonConfigs[slot];
				if (!cfg.command.IsEmpty()) {
					_SendCommandToPty(cfg.command.String(),
						cfg.executeImmediately, true);
				} else {
					// Open configuration dialog if button is unconfigured
					PostMessage(MSG_MENU_USER_BUTTONS);
				}
			}
			break;
		}

		case MSG_HISTORY_SELECTED: {
			BString cmd;
			if (message->FindString("command", &cmd) == B_OK && !cmd.IsEmpty()) {
				if (fPty.IsRunning())
					fPty.WriteString(cmd.String());
				if (fTerminalView != NULL)
					fTerminalView->MakeFocus(true);
			}
			break;
		}

		default:
			BWindow::MessageReceived(message);
			break;
	}
}

bool
MainWindow::QuitRequested()
{
	_CloseChildWindows();
	fPty.Stop();
	be_app->PostMessage(MSG_WINDOW_CLOSED);
	return true;
}

// ---------------------------------------------------------------------------
// TerminalApp
// ---------------------------------------------------------------------------

TerminalApp::TerminalApp()
	:
	BApplication(kAppSignature),
	fWindowCount(0)
{
	SettingsManager::LoadPreferences(fPrefs);
	SettingsManager::LoadUserButtons(fUserButtons);
	OpenNewWindow(NULL);
}

TerminalApp::~TerminalApp()
{
}

void
TerminalApp::OpenNewWindow(const char* initialDir)
{
	MainWindow* window = new MainWindow(initialDir);
	++fWindowCount;
	window->Show();
}

void
TerminalApp::_BroadcastMessage(uint32 what)
{
	int32 count = CountWindows();
	for (int32 i = 0; i < count; ++i) {
		MainWindow* mw = dynamic_cast<MainWindow*>(WindowAt(i));
		if (mw != NULL && mw->LockLooper()) {
			if (what == MSG_APPLY_PREFS_BROADCAST)
				mw->ApplyPreferences(fPrefs);
			else if (what == MSG_APPLY_BUTTONS_BROADCAST)
				mw->ApplyUserButtons(fUserButtons);
			mw->UnlockLooper();
		}
	}
}

void
TerminalApp::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case MSG_MENU_NEW_WINDOW: {
			BString cwd;
			message->FindString("cwd", &cwd);
			OpenNewWindow(cwd.IsEmpty() ? NULL : cwd.String());
			break;
		}

		case MSG_WINDOW_CLOSED:
			if (fWindowCount > 0)
				--fWindowCount;
			if (fWindowCount <= 0)
				PostMessage(B_QUIT_REQUESTED);
			break;

		case MSG_APPLY_PREFS_BROADCAST: {
			BString fontFamily;
			if (message->FindString("font_family", &fontFamily) == B_OK)
				fPrefs.fontFamily = fontFamily;
			float fontSize = fPrefs.fontSize;
			if (message->FindFloat("font_size", &fontSize) == B_OK)
				fPrefs.fontSize = fontSize;
			int32 scheme = fPrefs.colorScheme;
			if (message->FindInt32("color_scheme", &scheme) == B_OK)
				fPrefs.colorScheme = scheme;
			int32 sbLines = fPrefs.scrollbackLines;
			if (message->FindInt32("scrollback_lines", &sbLines) == B_OK)
				fPrefs.scrollbackLines = sbLines;
			bool sync = fPrefs.syncBrowserWithTerminal;
			if (message->FindBool("sync_browser", &sync) == B_OK)
				fPrefs.syncBrowserWithTerminal = sync;

			_BroadcastMessage(MSG_APPLY_PREFS_BROADCAST);
			break;
		}

		case MSG_APPLY_BUTTONS_BROADCAST: {
			for (int32 i = 0; i < kUserButtonCount; ++i) {
				BString label;
				if (message->FindString("label", i, &label) == B_OK)
					fUserButtons[i].label = label;
				BString command;
				if (message->FindString("command", i, &command) == B_OK)
					fUserButtons[i].command = command;
				bool exec = true;
				if (message->FindBool("exec_immediately", i, &exec) == B_OK)
					fUserButtons[i].executeImmediately = exec;
			}
			_BroadcastMessage(MSG_APPLY_BUTTONS_BROADCAST);
			break;
		}

		default:
			BApplication::MessageReceived(message);
			break;
	}
}

bool
TerminalApp::QuitRequested()
{
	// Close all windows cleanly before quitting
	for (int32 i = CountWindows() - 1; i >= 0; --i) {
		BWindow* win = WindowAt(i);
		if (win != NULL && win->LockLooper()) {
			win->Quit();
		}
	}
	return true;
}

// ---------------------------------------------------------------------------
// Entry Point
// ---------------------------------------------------------------------------

int
main()
{
	TerminalApp app;
	app.Run();
	return 0;
}
