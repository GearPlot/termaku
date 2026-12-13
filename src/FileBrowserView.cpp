/*****************************************************************/
/* FILE:    FileBrowserView.cpp                                  */
/* PROGRAM: Termaku                                              */
/* DESCR..: Native Haiku BListView file browser with directory   */
/*          first sorting, hidden-file filtering, and themed     */
/*          folder/file item rendering.                          */
/*****************************************************************/

#include "Termaku.h"

#include <algorithm>
#include <cstring>
#include <strings.h>
#include <vector>

// ---------------------------------------------------------------------------
// FileListItem
// ---------------------------------------------------------------------------

FileListItem::FileListItem(const char* name, const char* fullPath,
	bool isDirectory)
	:
	BStringItem(isDirectory ? BString(name).Append("/").String() : name),
	fName(name),
	fFullPath(fullPath),
	fIsDirectory(isDirectory)
{
}

void
FileListItem::DrawItem(BView* owner, BRect frame, bool complete)
{
	rgb_color bgColor;
	rgb_color textColor;

	if (IsSelected()) {
		bgColor = ui_color(B_LIST_SELECTED_BACKGROUND_COLOR);
		textColor = ui_color(B_LIST_SELECTED_ITEM_TEXT_COLOR);
	} else {
		bgColor = ui_color(B_LIST_BACKGROUND_COLOR);
		textColor = fIsDirectory
			? ui_color(B_LINK_TEXT_COLOR)
			: ui_color(B_LIST_ITEM_TEXT_COLOR);
	}

	if (IsSelected() || complete) {
		owner->SetHighColor(bgColor);
		owner->FillRect(frame);
	}

	BFont itemFont(fIsDirectory ? be_bold_font : be_plain_font);
	owner->SetFont(&itemFont);

	font_height fh;
	itemFont.GetHeight(&fh);
	float textY = frame.top
		+ (frame.Height() - (fh.ascent + fh.descent)) * 0.5f + fh.ascent;

	float textX = frame.left + 6.0f;

	if (fIsDirectory) {
		// Small native folder indicator glyph
		float iconSize = 10.0f;
		float iconTop = frame.top + (frame.Height() - iconSize) * 0.5f;
		rgb_color folderColor = IsSelected()
			? textColor
			: (rgb_color){ 214, 158, 46, 255 };
		owner->SetHighColor(folderColor);
		owner->FillRect(BRect(textX, iconTop, textX + 4.5f, iconTop + 2.0f));
		owner->FillRect(BRect(textX, iconTop + 2.0f,
			textX + iconSize, iconTop + iconSize - 1.0f));
		textX += iconSize + 5.0f;
	} else {
		textX += 15.0f;
	}

	owner->SetHighColor(textColor);
	owner->SetLowColor(bgColor);
	owner->DrawString(Text(), BPoint(textX, textY));
}

// ---------------------------------------------------------------------------
// FileBrowserView
// ---------------------------------------------------------------------------

FileBrowserView::FileBrowserView(const char* name)
	:
	BListView(name, B_SINGLE_SELECTION_LIST)
{
	SetInvocationMessage(new BMessage(MSG_BROWSER_INVOKED));
}

FileBrowserView::~FileBrowserView()
{
	_ClearItems();
}

void
FileBrowserView::_ClearItems()
{
	int32 count = CountItems();
	for (int32 i = 0; i < count; ++i) {
		BListItem* item = ItemAt(i);
		delete item;
	}
	MakeEmpty();
}

status_t
FileBrowserView::LoadDirectory(const char* path, bool showHidden)
{
	BString normPath = TermakuUtil::NormalizePath(path);
	BDirectory dir(normPath.String());
	status_t status = dir.InitCheck();
	if (status != B_OK)
		return status;

	struct RawEntry {
		BString name;
		BString fullPath;
		bool    isDir;
	};

	std::vector<RawEntry> entries;
	BEntry entry;
	char nameBuf[B_FILE_NAME_LENGTH];

	while (dir.GetNextEntry(&entry, false) == B_OK) {
		if (entry.GetName(nameBuf) != B_OK)
			continue;
		if (strcmp(nameBuf, ".") == 0 || strcmp(nameBuf, "..") == 0)
			continue;
		if (!showHidden && nameBuf[0] == '.')
			continue;

		BPath itemPath(&dir, nameBuf);
		if (itemPath.InitCheck() != B_OK)
			continue;

		RawEntry re;
		re.name = nameBuf;
		re.fullPath = itemPath.Path();
		re.isDir = TermakuUtil::IsDirectoryPath(re.fullPath.String());
		entries.push_back(re);
	}

	std::sort(entries.begin(), entries.end(),
		[](const RawEntry& a, const RawEntry& b) {
			if (a.isDir != b.isDir)
				return a.isDir > b.isDir;
			int cmp = strcasecmp(a.name.String(), b.name.String());
			if (cmp != 0)
				return cmp < 0;
			return strcmp(a.name.String(), b.name.String()) < 0;
		});

	_ClearItems();
	for (size_t i = 0; i < entries.size(); ++i) {
		AddItem(new FileListItem(entries[i].name.String(),
			entries[i].fullPath.String(), entries[i].isDir));
	}

	fCurrentPath = normPath;
	ScrollTo(0.0f, 0.0f);
	Invalidate();
	return B_OK;
}

bool
FileBrowserView::SelectedItemInfo(BString& outFullPath, bool& outIsDir) const
{
	int32 idx = CurrentSelection();
	if (idx < 0)
		return false;

	FileListItem* item = dynamic_cast<FileListItem*>(ItemAt(idx));
	if (item == NULL)
		return false;

	outFullPath = item->FullPath();
	outIsDir = item->IsDirectory();
	return true;
}
