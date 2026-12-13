/*****************************************************************/
/* FILE:    Settings.cpp                                         */
/* PROGRAM: Termaku                                              */
/* DESCR..: Persistence (BMessage flat files), color palettes,   */
/*          font resolution, shell quoting, and bash history.    */
/*****************************************************************/

#include "Termaku.h"

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <set>
#include <string>
#include <sys/stat.h>

// ---------------------------------------------------------------------------
// Default Constructors
// ---------------------------------------------------------------------------

TermPreferences::TermPreferences()
	:
	fontFamily("Noto Sans Mono"),
	fontSize(kDefaultFontSize),
	colorScheme(SCHEME_DARK),
	scrollbackLines(kDefaultScrollback),
	syncBrowserWithTerminal(true),
	showHiddenFiles(true),
	showFileBrowser(true)
{
}

UserButtonConfig::UserButtonConfig()
	:
	label("user defined"),
	command(""),
	executeImmediately(true)
{
}

TermCell::TermCell()
	:
	codepoint(' '),
	fgRgb(0),
	bgRgb(0),
	fgMode(0),
	bgMode(0),
	attrs(0)
{
}

// ---------------------------------------------------------------------------
// Utility Functions
// ---------------------------------------------------------------------------

namespace TermakuUtil {

BString
ShellQuote(const char* raw)
{
	if (raw == NULL || raw[0] == '\0')
		return BString("''");

	BString result("'");
	for (const char* p = raw; *p != '\0'; ++p) {
		if (*p == '\'')
			result.Append("'\\''");
		else
			result.Append(*p, 1);
	}
	result.Append("'");
	return result;
}

BString
ResolveUserHome()
{
	BPath homePath;
	if (find_directory(B_USER_DIRECTORY, &homePath) == B_OK
		&& homePath.InitCheck() == B_OK) {
		return BString(homePath.Path());
	}

	const char* envHome = getenv("HOME");
	if (envHome != NULL && envHome[0] != '\0')
		return BString(envHome);

	return BString("/boot/home");
}

BString
ResolveAppDir()
{
	app_info info;
	if (be_app != NULL && be_app->GetAppInfo(&info) == B_OK) {
		BPath exePath(&info.ref);
		BPath parent;
		if (exePath.GetParent(&parent) == B_OK && parent.Path() != NULL)
			return BString(parent.Path());
	}
	return BString(".");
}

BString
NormalizePath(const char* path)
{
	if (path == NULL || path[0] == '\0')
		return ResolveUserHome();

	BPath normalized(path, NULL, true);
	if (normalized.InitCheck() == B_OK && normalized.Path() != NULL)
		return BString(normalized.Path());

	return BString(path);
}

bool
IsDirectoryPath(const char* path)
{
	if (path == NULL || path[0] == '\0')
		return false;

	BEntry entry(path, true); // traverse symlinks
	return entry.InitCheck() == B_OK && entry.Exists() && entry.IsDirectory();
}

void
BuildPalette(int32 scheme, TermPalette& outPalette)
{
	if (scheme == SCHEME_LIGHT) {
		outPalette.background  = (rgb_color){ 248, 248, 245, 255 };
		outPalette.foreground  = (rgb_color){  28,  28,  32, 255 };
		outPalette.cursor      = (rgb_color){   0, 102, 204, 255 };
		outPalette.selectionBg = (rgb_color){ 176, 208, 246, 255 };

		const rgb_color lightAnsi[16] = {
			{  32,  32,  36, 255 }, // 0: Black
			{ 185,  28,  28, 255 }, // 1: Red
			{  21, 128,  61, 255 }, // 2: Green
			{ 161,  98,   7, 255 }, // 3: Yellow/Brown
			{  29,  78, 216, 255 }, // 4: Blue
			{ 126,  34, 206, 255 }, // 5: Magenta
			{  14, 116, 144, 255 }, // 6: Cyan
			{ 110, 110, 118, 255 }, // 7: Light Gray
			{  82,  82,  91, 255 }, // 8: Bright Black
			{ 220,  38,  38, 255 }, // 9: Bright Red
			{  22, 163,  74, 255 }, // 10: Bright Green
			{ 202, 138,   4, 255 }, // 11: Bright Yellow
			{  37,  99, 235, 255 }, // 12: Bright Blue
			{ 147,  51, 234, 255 }, // 13: Bright Magenta
			{   8, 145, 178, 255 }, // 14: Bright Cyan
			{  15,  15,  18, 255 }  // 15: Bright White (high-contrast ink)
		};
		for (int i = 0; i < 16; ++i)
	                outPalette.ansi16[i] = lightAnsi[i];
	} else if (scheme == SCHEME_RETRO) {
		outPalette.background  = (rgb_color){  10,  16,  10, 255 };
		outPalette.foreground  = (rgb_color){  64, 240, 112, 255 };
		outPalette.cursor      = (rgb_color){ 140, 255, 165, 255 };
		outPalette.selectionBg = (rgb_color){  34,  92,  48, 255 };

		const rgb_color retroAnsi[16] = {
			{  12,  24,  12, 255 }, // 0
			{ 210, 115,  60, 255 }, // 1
			{  64, 240, 112, 255 }, // 2
			{ 220, 210,  80, 255 }, // 3
			{  70, 190, 170, 255 }, // 4
			{ 170, 200, 110, 255 }, // 5
			{  90, 235, 180, 255 }, // 6
			{ 150, 225, 160, 255 }, // 7
			{  55, 110,  65, 255 }, // 8
			{ 245, 145,  85, 255 }, // 9
			{ 115, 255, 145, 255 }, // 10
			{ 250, 238, 115, 255 }, // 11
			{ 110, 225, 205, 255 }, // 12
			{ 205, 235, 145, 255 }, // 13
			{ 130, 255, 210, 255 }, // 14
			{ 215, 255, 220, 255 }  // 15
		};
		for (int i = 0; i < 16; ++i)
	                outPalette.ansi16[i] = retroAnsi[i];
	} else {
		// SCHEME_DARK (Default)
		outPalette.background  = (rgb_color){  12,  12,  14, 255 };
		outPalette.foreground  = (rgb_color){ 224, 224, 224, 255 };
		outPalette.cursor      = (rgb_color){ 100, 210, 255, 255 };
		outPalette.selectionBg = (rgb_color){  48,  86, 130, 255 };

		const rgb_color darkAnsi[16] = {
			{  24,  24,  28, 255 }, // 0: Black
			{ 224,  92,  92, 255 }, // 1: Red
			{  98, 208, 122, 255 }, // 2: Green
			{ 228, 196,  94, 255 }, // 3: Yellow
			{  96, 165, 250, 255 }, // 4: Blue
			{ 196, 132, 240, 255 }, // 5: Magenta
			{  86, 208, 220, 255 }, // 6: Cyan
			{ 200, 200, 206, 255 }, // 7: Light Gray
			{ 104, 108, 118, 255 }, // 8: Bright Black
			{ 248, 124, 124, 255 }, // 9: Bright Red
			{ 134, 239, 152, 255 }, // 10: Bright Green
			{ 250, 224, 128, 255 }, // 11: Bright Yellow
			{ 138, 194, 255, 255 }, // 12: Bright Blue
			{ 220, 168, 255, 255 }, // 13: Bright Magenta
			{ 126, 234, 245, 255 }, // 14: Bright Cyan
			{ 248, 248, 250, 255 }  // 15: Bright White
		};
		for (int i = 0; i < 16; ++i)
	                outPalette.ansi16[i] = darkAnsi[i];
	}
}

BFont
ResolveTerminalFont(const char* familyName, float size)
{
	if (size < kMinFontSize)
		size = kMinFontSize;
	if (size > kMaxFontSize)
		size = kMaxFontSize;

	BFont font(be_fixed_font);

	if (familyName != NULL && familyName[0] != '\0'
		&& strcmp(familyName, "be_fixed_font") != 0) {
		int32 familyCount = count_font_families();
		for (int32 i = 0; i < familyCount; ++i) {
			font_family fam;
			uint32 flags = 0;
			if (get_font_family(i, &fam, &flags) == B_OK
				&& strcmp(fam, familyName) == 0) {
				font_style chosenStyle;
				chosenStyle[0] = '\0';

				int32 styleCount = count_font_styles(fam);
				for (int32 s = 0; s < styleCount; ++s) {
					font_style st;
					uint32 stFlags = 0;
					if (get_font_style(fam, s, &st, &stFlags) == B_OK) {
						if (chosenStyle[0] == '\0')
							strlcpy(chosenStyle, st, sizeof(chosenStyle));
						if (strcmp(st, "Regular") == 0
							|| strcmp(st, "Book") == 0
							|| strcmp(st, "Roman") == 0) {
							strlcpy(chosenStyle, st, sizeof(chosenStyle));
							break;
						}
					}
				}

				if (chosenStyle[0] != '\0')
					font.SetFamilyAndStyle(fam, chosenStyle);
				else
					font.SetFamilyAndStyle(fam, NULL);
				break;
			}
		}
	}

	font.SetSize(size);
	return font;
}

static bool
IsTimestampComment(const std::string& line)
{
	if (line.size() < 2 || line[0] != '#')
		return false;
	for (size_t i = 1; i < line.size(); ++i) {
		if (!std::isdigit(static_cast<unsigned char>(line[i])))
			return false;
	}
	return true;
}

void
LoadBashHistory(std::vector<BString>& outCommands, int32 maxCount)
{
	outCommands.clear();
	if (maxCount <= 0)
		return;

	std::vector<BString> candidates;

	const char* envHist = getenv("HISTFILE");
	if (envHist != NULL && envHist[0] != '\0')
		candidates.push_back(BString(envHist));

	BPath settingsHist;
	if (find_directory(B_USER_SETTINGS_DIRECTORY, &settingsHist) == B_OK
		&& settingsHist.Append("bash_history") == B_OK) {
		candidates.push_back(BString(settingsHist.Path()));
	}

	BString home = ResolveUserHome();
	candidates.push_back(BString(home).Append("/.bash_history"));
	candidates.push_back(BString(home).Append("/bash_history"));

	std::vector<std::string> rawLines;
	for (size_t i = 0; i < candidates.size(); ++i) {
		std::ifstream file(candidates[i].String());
		if (!file.is_open())
			continue;

		std::string line;
		while (std::getline(file, line)) {
			if (!line.empty() && line[line.size() - 1] == '\r')
				line.erase(line.size() - 1);

			size_t start = line.find_first_not_of(" \t");
			if (start == std::string::npos)
				continue;
			size_t end = line.find_last_not_of(" \t");
			std::string trimmed = line.substr(start, end - start + 1);

			if (trimmed.empty() || IsTimestampComment(trimmed))
				continue;

			rawLines.push_back(trimmed);
		}

		if (!rawLines.empty())
			break;
	}

	std::set<std::string> seen;
	for (std::vector<std::string>::reverse_iterator it = rawLines.rbegin();
		it != rawLines.rend(); ++it) {
		if (seen.insert(*it).second) {
			outCommands.push_back(BString(it->c_str()));
			if (static_cast<int32>(outCommands.size()) >= maxCount)
				break;
		}
	}
}

} // namespace TermakuUtil

// ---------------------------------------------------------------------------
// SettingsManager
// ---------------------------------------------------------------------------

status_t
SettingsManager::_GetSettingsPath(const char* filename, BPath& outPath)
{
	status_t status = find_directory(B_USER_SETTINGS_DIRECTORY, &outPath);
	if (status != B_OK)
		return status;

	status = outPath.Append("Termaku");
	if (status != B_OK)
		return status;

	status = create_directory(outPath.Path(), 0755);
	if (status != B_OK)
		return status;

	return outPath.Append(filename);
}

status_t
SettingsManager::LoadPreferences(TermPreferences& outPrefs)
{
	outPrefs = TermPreferences();

	BPath path;
	status_t status = _GetSettingsPath("TerminalLayout_prefs.cfg", path);
	if (status != B_OK)
		return status;

	BFile file(path.Path(), B_READ_ONLY);
	if (file.InitCheck() != B_OK)
		return file.InitCheck();

	BMessage msg;
	status = msg.Unflatten(&file);
	if (status != B_OK)
		return status;

	BString fontFamily;
	if (msg.FindString("font_family", &fontFamily) == B_OK && !fontFamily.IsEmpty())
		outPrefs.fontFamily = fontFamily;

	float fontSize = kDefaultFontSize;
	if (msg.FindFloat("font_size", &fontSize) == B_OK) {
		if (fontSize < kMinFontSize)
			fontSize = kMinFontSize;
		if (fontSize > kMaxFontSize)
			fontSize = kMaxFontSize;
		outPrefs.fontSize = fontSize;
	}

	int32 scheme = SCHEME_DARK;
	if (msg.FindInt32("color_scheme", &scheme) == B_OK) {
		if (scheme < SCHEME_DARK || scheme > SCHEME_RETRO)
			scheme = SCHEME_DARK;
		outPrefs.colorScheme = scheme;
	}

	int32 scrollback = kDefaultScrollback;
	if (msg.FindInt32("scrollback_lines", &scrollback) == B_OK) {
		if (scrollback < kMinScrollback)
			scrollback = kMinScrollback;
		if (scrollback > kMaxScrollback)
			scrollback = kMaxScrollback;
		outPrefs.scrollbackLines = scrollback;
	}

	bool flag = true;
	if (msg.FindBool("sync_browser", &flag) == B_OK)
		outPrefs.syncBrowserWithTerminal = flag;
	if (msg.FindBool("show_hidden", &flag) == B_OK)
		outPrefs.showHiddenFiles = flag;
	if (msg.FindBool("show_browser", &flag) == B_OK)
		outPrefs.showFileBrowser = flag;

	return B_OK;
}

status_t
SettingsManager::SavePreferences(const TermPreferences& prefs)
{
	BPath path;
	status_t status = _GetSettingsPath("TerminalLayout_prefs.cfg", path);
	if (status != B_OK)
		return status;

	BFile file(path.Path(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
	if (file.InitCheck() != B_OK)
		return file.InitCheck();

	BMessage msg('TPRF');
	msg.AddString("font_family", prefs.fontFamily);
	msg.AddFloat("font_size", prefs.fontSize);
	msg.AddInt32("color_scheme", prefs.colorScheme);
	msg.AddInt32("scrollback_lines", prefs.scrollbackLines);
	msg.AddBool("sync_browser", prefs.syncBrowserWithTerminal);
	msg.AddBool("show_hidden", prefs.showHiddenFiles);
	msg.AddBool("show_browser", prefs.showFileBrowser);

	return msg.Flatten(&file);
}

status_t
SettingsManager::LoadUserButtons(UserButtonConfig outButtons[kUserButtonCount])
{
	for (int32 i = 0; i < kUserButtonCount; ++i)
		outButtons[i] = UserButtonConfig();

	BPath path;
	status_t status = _GetSettingsPath("TerminalLayout_buttons.cfg", path);
	if (status != B_OK)
		return status;

	BFile file(path.Path(), B_READ_ONLY);
	if (file.InitCheck() != B_OK)
		return file.InitCheck();

	BMessage msg;
	status = msg.Unflatten(&file);
	if (status != B_OK)
		return status;

	for (int32 i = 0; i < kUserButtonCount; ++i) {
		BString label;
		if (msg.FindString("label", i, &label) == B_OK && !label.IsEmpty())
			outButtons[i].label = label;

		BString command;
		if (msg.FindString("command", i, &command) == B_OK)
			outButtons[i].command = command;

		bool exec = true;
		if (msg.FindBool("exec_immediately", i, &exec) == B_OK)
			outButtons[i].executeImmediately = exec;
	}

	return B_OK;
}

status_t
SettingsManager::SaveUserButtons(const UserButtonConfig buttons[kUserButtonCount])
{
	BPath path;
	status_t status = _GetSettingsPath("TerminalLayout_buttons.cfg", path);
	if (status != B_OK)
		return status;

	BFile file(path.Path(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
	if (file.InitCheck() != B_OK)
		return file.InitCheck();

	BMessage msg('TBTN');
	for (int32 i = 0; i < kUserButtonCount; ++i) {
		BString label = buttons[i].label;
		label.Trim();
		if (label.IsEmpty())
			label = "user defined";

		msg.AddString("label", label);
		msg.AddString("command", buttons[i].command);
		msg.AddBool("exec_immediately", buttons[i].executeImmediately);
	}

	return msg.Flatten(&file);
}
