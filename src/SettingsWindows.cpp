/*****************************************************************/
/* FILE:    SettingsWindows.cpp                                  */
/* PROGRAM: Termaku                                              */
/* DESCR..: Native Haiku modal BWindow dialogs for Terminal      */
/*          Preferences and User Button slot configuration.      */
/*****************************************************************/

#include "Termaku.h"

#include <cstdio>
#include <cstdlib>
#include <Bitmap.h>
#include <IconUtils.h>
#include <Node.h>
#include <TranslationUtils.h>
#include <unistd.h>
#include <vector>

// ---------------------------------------------------------------------------
// PreferencesWindow
// ---------------------------------------------------------------------------

PreferencesWindow::PreferencesWindow(BWindow* parent,
	const TermPreferences& prefs)
	:
	BWindow(BRect(0, 0, 380, 240), "Terminal Preferences",
		B_TITLED_WINDOW_LOOK, B_MODAL_SUBSET_WINDOW_FEEL,
		B_NOT_RESIZABLE | B_NOT_ZOOMABLE | B_AUTO_UPDATE_SIZE_LIMITS),
	fParentMessenger(parent),
	fPrefs(prefs),
	fFontMenu(NULL),
	fFontField(NULL),
	fFontSizeControl(NULL),
	fSchemeMenu(NULL),
	fSchemeField(NULL),
	fScrollbackControl(NULL),
	fSyncCheckBox(NULL),
	fSaveButton(NULL),
	fCancelButton(NULL)
{
	// Font family menu
	fFontMenu = new BPopUpMenu("FontFamily");
	const char* fontOptions[] = {
		"Noto Sans Mono",
		"DejaVu Sans Mono",
		"be_fixed_font"
	};

	bool matchedFont = false;
	for (int32 i = 0; i < 3; ++i) {
		BMenuItem* item = new BMenuItem(fontOptions[i], NULL);
		fFontMenu->AddItem(item);
		if (fPrefs.fontFamily == fontOptions[i]) {
			item->SetMarked(true);
			matchedFont = true;
		}
	}
	if (!matchedFont) {
		BMenuItem* fallback = fFontMenu->FindItem("be_fixed_font");
		if (fallback != NULL)
			fallback->SetMarked(true);
	}
	fFontField = new BMenuField("font_field", "Font Family:", fFontMenu);

	// Font size
	char sizeBuf[32];
	snprintf(sizeBuf, sizeof(sizeBuf), "%.0f", fPrefs.fontSize);
	fFontSizeControl = new BTextControl("font_size", "Font Size (8-36):",
		sizeBuf, NULL);
	fFontSizeControl->SetAlignment(B_ALIGN_LEFT, B_ALIGN_LEFT);

	// Color scheme menu
	fSchemeMenu = new BPopUpMenu("ColorScheme");
	struct SchemeEntry {
		const char* label;
		int32       id;
	};
	const SchemeEntry schemes[] = {
		{ "Dark",  SCHEME_DARK },
		{ "Light", SCHEME_LIGHT },
		{ "Retro", SCHEME_RETRO }
	};
	for (int32 i = 0; i < 3; ++i) {
		BMenuItem* item = new BMenuItem(schemes[i].label, NULL);
		fSchemeMenu->AddItem(item);
		if (fPrefs.colorScheme == schemes[i].id)
			item->SetMarked(true);
	}
	if (fSchemeMenu->FindMarked() == NULL && fSchemeMenu->CountItems() > 0)
		fSchemeMenu->ItemAt(0)->SetMarked(true);

	fSchemeField = new BMenuField("scheme_field", "Color Scheme:", fSchemeMenu);

	// Scrollback lines
	char sbBuf[32];
	snprintf(sbBuf, sizeof(sbBuf), "%d", static_cast<int>(fPrefs.scrollbackLines));
	fScrollbackControl = new BTextControl("scrollback",
		"Scrollback Lines:", sbBuf, NULL);

	// Sync checkbox
	fSyncCheckBox = new BCheckBox("sync_browser",
		"Sync File Browser with Terminal", NULL);
	fSyncCheckBox->SetValue(fPrefs.syncBrowserWithTerminal
		? B_CONTROL_ON : B_CONTROL_OFF);

	// Buttons
	fCancelButton = new BButton("cancel", "Cancel",
		new BMessage(MSG_PREFS_CANCELLED));
	fSaveButton = new BButton("save", "Save",
		new BMessage(MSG_PREFS_SAVED));
	SetDefaultButton(fSaveButton);

	BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
		.SetInsets(B_USE_WINDOW_INSETS)
		.AddGrid(B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING)
			.Add(fFontField->CreateLabelLayoutItem(), 0, 0)
			.Add(fFontField->CreateMenuBarLayoutItem(), 1, 0)
			.Add(fFontSizeControl->CreateLabelLayoutItem(), 0, 1)
			.Add(fFontSizeControl->CreateTextViewLayoutItem(), 1, 1)
			.Add(fSchemeField->CreateLabelLayoutItem(), 0, 2)
			.Add(fSchemeField->CreateMenuBarLayoutItem(), 1, 2)
			.Add(fScrollbackControl->CreateLabelLayoutItem(), 0, 3)
			.Add(fScrollbackControl->CreateTextViewLayoutItem(), 1, 3)
		.End()
		.Add(fSyncCheckBox)
		.Add(new BSeparatorView(B_HORIZONTAL))
		.AddGroup(B_HORIZONTAL, B_USE_SMALL_SPACING)
			.AddGlue()
			.Add(fCancelButton)
			.Add(fSaveButton)
		.End();

	ResizeToPreferred();
	if (parent != NULL) {
		AddToSubset(parent);
		BRect pf = parent->Frame();
		BRect sf = Frame();
		MoveTo(pf.left + (pf.Width() - sf.Width()) * 0.5f,
			pf.top + (pf.Height() - sf.Height()) * 0.5f);
	} else {
		CenterOnScreen();
	}
}

PreferencesWindow::~PreferencesWindow()
{
}

void
PreferencesWindow::_GatherAndSave()
{
	BMenuItem* fontItem = fFontMenu->FindMarked();
	if (fontItem != NULL)
		fPrefs.fontFamily = fontItem->Label();

	float parsedSize = static_cast<float>(atof(fFontSizeControl->Text()));
	if (parsedSize < kMinFontSize)
		parsedSize = kMinFontSize;
	if (parsedSize > kMaxFontSize)
		parsedSize = kMaxFontSize;
	fPrefs.fontSize = parsedSize;

	BMenuItem* schemeItem = fSchemeMenu->FindMarked();
	if (schemeItem != NULL)
		fPrefs.colorScheme = fSchemeMenu->IndexOf(schemeItem);
	if (fPrefs.colorScheme < SCHEME_DARK || fPrefs.colorScheme > SCHEME_RETRO)
		fPrefs.colorScheme = SCHEME_DARK;

	int32 sbLines = static_cast<int32>(atoi(fScrollbackControl->Text()));
	if (sbLines < kMinScrollback)
		sbLines = kMinScrollback;
	if (sbLines > kMaxScrollback)
		sbLines = kMaxScrollback;
	fPrefs.scrollbackLines = sbLines;

	fPrefs.syncBrowserWithTerminal = (fSyncCheckBox->Value() == B_CONTROL_ON);

	SettingsManager::SavePreferences(fPrefs);

	BMessage msg(MSG_APPLY_PREFS_BROADCAST);
	msg.AddString("font_family", fPrefs.fontFamily);
	msg.AddFloat("font_size", fPrefs.fontSize);
	msg.AddInt32("color_scheme", fPrefs.colorScheme);
	msg.AddInt32("scrollback_lines", fPrefs.scrollbackLines);
	msg.AddBool("sync_browser", fPrefs.syncBrowserWithTerminal);
	be_app->PostMessage(&msg);
}

void
PreferencesWindow::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case MSG_PREFS_SAVED:
			_GatherAndSave();
			PostMessage(B_QUIT_REQUESTED);
			break;

		case MSG_PREFS_CANCELLED:
			PostMessage(B_QUIT_REQUESTED);
			break;

		default:
			BWindow::MessageReceived(message);
			break;
	}
}

bool
PreferencesWindow::QuitRequested()
{
	return true;
}

// ---------------------------------------------------------------------------
// UserButtonsWindow
// ---------------------------------------------------------------------------

UserButtonsWindow::UserButtonsWindow(BWindow* parent,
	const UserButtonConfig buttons[kUserButtonCount])
	:
	BWindow(BRect(0, 0, 420, 220), "Configure User Buttons",
		B_TITLED_WINDOW_LOOK, B_MODAL_SUBSET_WINDOW_FEEL,
		B_NOT_RESIZABLE | B_NOT_ZOOMABLE | B_AUTO_UPDATE_SIZE_LIMITS),
	fParentMessenger(parent),
	fCurrentSlot(0),
	fSlotMenu(NULL),
	fSlotField(NULL),
	fLabelControl(NULL),
	fCommandControl(NULL),
	fExecImmediatelyCheck(NULL),
	fSaveButton(NULL),
	fCancelButton(NULL)
{
	for (int32 i = 0; i < kUserButtonCount; ++i)
		fButtons[i] = buttons[i];

	fSlotMenu = new BPopUpMenu("ButtonSlot");
	for (int32 i = 0; i < kUserButtonCount; ++i) {
		char slotName[32];
		snprintf(slotName, sizeof(slotName), "Slot %d", static_cast<int>(i + 1));
		BMessage* msg = new BMessage(MSG_USER_SLOT_SELECTED);
		msg->AddInt32("slot", i);
		BMenuItem* item = new BMenuItem(slotName, msg);
		fSlotMenu->AddItem(item);
		if (i == 0)
			item->SetMarked(true);
	}

	fSlotField = new BMenuField("slot_field", "Button Slot:", fSlotMenu);
	fLabelControl = new BTextControl("button_label", "Button Label:",
		"", NULL);
	fCommandControl = new BTextControl("button_cmd", "Command String:",
		"", NULL);
	fExecImmediatelyCheck = new BCheckBox("exec_immediately",
		"Execute immediately on click", NULL);

	fCancelButton = new BButton("cancel", "Cancel",
		new BMessage(MSG_USER_BUTTONS_CANCELLED));
	fSaveButton = new BButton("save", "Save",
		new BMessage(MSG_USER_BUTTONS_SAVED));
	SetDefaultButton(fSaveButton);

	BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
		.SetInsets(B_USE_WINDOW_INSETS)
		.AddGrid(B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING)
			.Add(fSlotField->CreateLabelLayoutItem(), 0, 0)
			.Add(fSlotField->CreateMenuBarLayoutItem(), 1, 0)
			.Add(fLabelControl->CreateLabelLayoutItem(), 0, 1)
			.Add(fLabelControl->CreateTextViewLayoutItem(), 1, 1)
			.Add(fCommandControl->CreateLabelLayoutItem(), 0, 2)
			.Add(fCommandControl->CreateTextViewLayoutItem(), 1, 2)
		.End()
		.Add(fExecImmediatelyCheck)
		.Add(new BSeparatorView(B_HORIZONTAL))
		.AddGroup(B_HORIZONTAL, B_USE_SMALL_SPACING)
			.AddGlue()
			.Add(fCancelButton)
			.Add(fSaveButton)
		.End();

	_LoadSlotIntoFields(0);

	ResizeToPreferred();
	if (parent != NULL) {
		AddToSubset(parent);
		BRect pf = parent->Frame();
		BRect sf = Frame();
		MoveTo(pf.left + (pf.Width() - sf.Width()) * 0.5f,
			pf.top + (pf.Height() - sf.Height()) * 0.5f);
	} else {
		CenterOnScreen();
	}
}

UserButtonsWindow::~UserButtonsWindow()
{
}

void
UserButtonsWindow::_LoadSlotIntoFields(int32 slotIndex)
{
	if (slotIndex < 0 || slotIndex >= kUserButtonCount)
		return;

	fCurrentSlot = slotIndex;
	fLabelControl->SetText(fButtons[slotIndex].label.String());
	fCommandControl->SetText(fButtons[slotIndex].command.String());
	fExecImmediatelyCheck->SetValue(fButtons[slotIndex].executeImmediately
		? B_CONTROL_ON : B_CONTROL_OFF);
}

void
UserButtonsWindow::_StoreFieldsIntoSlot(int32 slotIndex)
{
	if (slotIndex < 0 || slotIndex >= kUserButtonCount)
		return;

	BString label(fLabelControl->Text());
	label.Trim();
	if (label.IsEmpty())
		label = "user defined";

	fButtons[slotIndex].label = label;
	fButtons[slotIndex].command = fCommandControl->Text();
	fButtons[slotIndex].executeImmediately
		= (fExecImmediatelyCheck->Value() == B_CONTROL_ON);
}

void
UserButtonsWindow::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case MSG_USER_SLOT_SELECTED: {
			int32 newSlot = 0;
			if (message->FindInt32("slot", &newSlot) == B_OK
				&& newSlot >= 0 && newSlot < kUserButtonCount
				&& newSlot != fCurrentSlot) {
				_StoreFieldsIntoSlot(fCurrentSlot);
				_LoadSlotIntoFields(newSlot);
			}
			break;
		}

		case MSG_USER_BUTTONS_SAVED: {
			_StoreFieldsIntoSlot(fCurrentSlot);
			SettingsManager::SaveUserButtons(fButtons);

			BMessage msg(MSG_APPLY_BUTTONS_BROADCAST);
			for (int32 i = 0; i < kUserButtonCount; ++i) {
				msg.AddString("label", fButtons[i].label);
				msg.AddString("command", fButtons[i].command);
				msg.AddBool("exec_immediately", fButtons[i].executeImmediately);
			}
			be_app->PostMessage(&msg);
			PostMessage(B_QUIT_REQUESTED);
			break;
		}

		case MSG_USER_BUTTONS_CANCELLED:
			PostMessage(B_QUIT_REQUESTED);
			break;

		default:
			BWindow::MessageReceived(message);
			break;
	}
}

bool
UserButtonsWindow::QuitRequested()
{
	return true;
}

// ---------------------------------------------------------------------------
// AboutIconView & AboutWindow
// ---------------------------------------------------------------------------

namespace {

static const char* const kGitHubUrl = "https://github.com/GearPlot";

class AboutIconView : public BView {
public:
	AboutIconView()
		:
		BView("about_icon", B_WILL_DRAW),
		fBitmap(NULL)
	{
		SetExplicitMinSize(BSize(48, 48));
		SetExplicitMaxSize(BSize(48, 48));
		SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
		_LoadIcon();
	}

	virtual ~AboutIconView()
	{
		delete fBitmap;
	}

	virtual void Draw(BRect updateRect)
	{
		SetLowColor(ui_color(B_PANEL_BACKGROUND_COLOR));
		FillRect(updateRect, B_SOLID_LOW);

		if (fBitmap != NULL) {
			SetDrawingMode(B_OP_ALPHA);
			DrawBitmap(fBitmap, fBitmap->Bounds(), BRect(0, 0, 47, 47));
		} else {
			// Crisp 48x48 fallback terminal badge if icon.hvif / icon.png isn't exported yet
			SetDrawingMode(B_OP_COPY);
			SetHighColor(24, 28, 34, 255);
			FillRoundRect(BRect(2, 2, 45, 45), 6, 6);
			SetHighColor(120, 130, 145, 255);
			StrokeRoundRect(BRect(2, 2, 45, 45), 6, 6);
			BFont font(be_bold_font);
			font.SetSize(18);
			SetFont(&font);
			SetHighColor(80, 220, 120, 255);
			DrawString(">_", BPoint(12, 30));
		}
	}

private:
	bool _TryLoadHvif(const char* path)
	{
		BFile file(path, B_READ_ONLY);
		if (file.InitCheck() != B_OK)
			return false;

		off_t size = 0;
		if (file.GetSize(&size) != B_OK || size <= 0 || size > 1024 * 1024)
			return false;

		std::vector<uint8> buf(static_cast<size_t>(size));
		if (file.Read(&buf[0], static_cast<size_t>(size)) != size)
			return false;

		BBitmap* bmp = new BBitmap(BRect(0, 0, 47, 47), B_RGBA32);
		if (BIconUtils::GetVectorIcon(&buf[0], buf.size(), bmp) == B_OK) {
			fBitmap = bmp;
			return true;
		}
		delete bmp;
		return false;
	}

	bool _TryLoadPng(const char* path)
	{
		BBitmap* bmp = BTranslationUtils::GetBitmapFile(path);
		if (bmp != NULL && bmp->IsValid()) {
			fBitmap = bmp;
			return true;
		}
		delete bmp;
		return false;
	}

	bool _TryLoadAttr(const char* path)
	{
		BNode node(path);
		if (node.InitCheck() != B_OK)
			return false;

		BBitmap* bmp = new BBitmap(BRect(0, 0, 47, 47), B_RGBA32);
		if (BIconUtils::GetVectorIcon(&node, "BEOS:ICON", bmp) == B_OK) {
			fBitmap = bmp;
			return true;
		}
		delete bmp;
		return false;
	}

	void _LoadIcon()
	{
		BString appDir = TermakuUtil::ResolveAppDir();
		const BString hvifApp = BString(appDir).Append("/icon.iom");
		const BString pngApp = BString(appDir).Append("/icon.png");

		if (_TryLoadHvif(hvifApp.String()) || _TryLoadHvif("icon.iom"))
			return;
		if (_TryLoadPng(pngApp.String()) || _TryLoadPng("icon.png"))
			return;

		// Check BEOS:ICON attribute on executable
		app_info info;
		if (be_app != NULL && be_app->GetAppInfo(&info) == B_OK) {
			BPath exePath(&info.ref);
			if (exePath.Path() != NULL && _TryLoadAttr(exePath.Path()))
				return;
		}
	}

	BBitmap* fBitmap;
};

} // namespace

AboutWindow::AboutWindow(BWindow* parent)
	:
	BWindow(BRect(0, 0, 420, 260), "About Termaku",
		B_TITLED_WINDOW_LOOK, B_MODAL_SUBSET_WINDOW_FEEL,
		B_NOT_RESIZABLE | B_NOT_ZOOMABLE | B_AUTO_UPDATE_SIZE_LIMITS)
{
	AboutIconView* iconView = new AboutIconView();

	BStringView* titleView = new BStringView("about_title", "Termaku");
	BFont titleFont(be_bold_font);
	titleFont.SetSize(titleFont.Size() + 5.0f);
	titleView->SetFont(&titleFont);

	BStringView* descLine1 = new BStringView("about_desc1",
		"Desktop terminal application with a syncing file browser");
	BStringView* descLine2 = new BStringView("about_desc2",
		"and customizable quick-action macro buttons.");

	BStringView* licenseView = new BStringView("about_license",
		"License: Public Domain");
	BStringView* authorView = new BStringView("about_author",
		"Created by GearPlot -rjq 2026");
	BStringView* thanksView = new BStringView("about_thanks",
		"Special thanks to Gemini AI");

	BButton* githubButton = new BButton("github_link", kGitHubUrl,
		new BMessage(MSG_ABOUT_OPEN_URL));

	BButton* closeButton = new BButton("about_close", "OK",
		new BMessage(MSG_ABOUT_CLOSE));
	SetDefaultButton(closeButton);

	BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
		.SetInsets(B_USE_WINDOW_INSETS)
		.AddGroup(B_HORIZONTAL, B_USE_DEFAULT_SPACING)
			.Add(iconView, 0.0f)
			.AddGroup(B_VERTICAL, 2.0f)
				.Add(titleView)
				.Add(descLine1)
				.Add(descLine2)
			.End()
			.AddGlue()
		.End()
		.Add(new BSeparatorView(B_HORIZONTAL))
		.AddGroup(B_VERTICAL, 4.0f)
			.Add(licenseView)
			.Add(authorView)
			.Add(thanksView)
			.AddGroup(B_HORIZONTAL, B_USE_SMALL_SPACING)
				.Add(new BStringView("gh_label", "GitHub:"))
				.Add(githubButton)
				.AddGlue()
			.End()
		.End()
		.Add(new BSeparatorView(B_HORIZONTAL))
		.AddGroup(B_HORIZONTAL, B_USE_SMALL_SPACING)
			.AddGlue()
			.Add(closeButton)
		.End();

	ResizeToPreferred();
	if (parent != NULL) {
		AddToSubset(parent);
		BRect pf = parent->Frame();
		BRect sf = Frame();
		MoveTo(pf.left + (pf.Width() - sf.Width()) * 0.5f,
			pf.top + (pf.Height() - sf.Height()) * 0.5f);
	} else {
		CenterOnScreen();
	}
}

AboutWindow::~AboutWindow()
{
}

void
AboutWindow::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case MSG_ABOUT_OPEN_URL: {
			char* argv[] = { const_cast<char*>(kGitHubUrl) };
			status_t res = be_roster->Launch("application/x-vnd.Be.URL.https",
				1, argv);
			if (res != B_OK && res != B_ALREADY_RUNNING) {
				pid_t pid = fork();
				if (pid == 0) {
					execl("/bin/open", "open", kGitHubUrl,
						static_cast<char*>(NULL));
					_exit(127);
				}
			}
			break;
		}

		case MSG_ABOUT_CLOSE:
			PostMessage(B_QUIT_REQUESTED);
			break;

		default:
			BWindow::MessageReceived(message);
			break;
	}
}

bool
AboutWindow::QuitRequested()
{
	return true;
}

