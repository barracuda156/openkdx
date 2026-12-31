#include "info_window.hpp"

#include "app.hpp"
#include "widgets/kdx_text.hpp"

#include <algorithm>
#include <vector>

constexpr int kLeft = 480, kTop = 200, kWidth = 380;
constexpr int kValueWidth = 250;

namespace {

// Captions in one column, the values beside them; see server_window.cpp.
struct Form {
	AG_Box *body;
	std::vector<AG_Box *> captions;

	AG_Box *row(const char *caption)
	{
		AG_Box *row = AG_BoxNewHoriz(body, AG_BOX_HFILL);
		AG_BoxSetSpacing(row, 16);
		AG_Box *cell = AG_BoxNewHoriz(row, 0);
		AG_SetPadding(cell, "3 0 0 0");
		makeFormLabel(cell, caption);
		captions.push_back(cell);
		return row;
	}

	AG_Label *value(const char *caption)
	{
		AG_Box *cell = AG_BoxNewHoriz(row(caption), 0);
		AG_SetPadding(cell, "3 0 0 0");
		return makeFormLabel(cell, "");
	}

	void alignCaptions(AG_Window *window)
	{
		AG_WidgetCompileStyle(window);
		int width = 0;
		for (AG_Box *cell : captions) {
			AG_SizeReq r;
			AG_WidgetSizeReq(cell, &r);
			width = std::max(width, r.w);
		}
		for (AG_Box *cell : captions)
			AG_BoxSizeHint(cell, width, -1);
	}
};

// One line, shortened to the room beside the captions.
void setValue(AG_Label *label, const std::string &text)
{
	AG_PushTextState();
	AG_TextFont(AGWIDGET_FONT(label));
	const std::string fitted = KdxFitText(printable(text), kValueWidth);
	AG_PopTextState();
	setLabel(label, fitted);
}

std::string groupedDigits(std::uint64_t n)
{
	std::string digits = std::to_string(n);
	for (int i = static_cast<int>(digits.size()) - 3; i > 0; i -= 3)
		digits.insert(static_cast<std::size_t>(i), ",");
	return digits;
}

std::string kindOf(const kdx::DirEntry &e)
{
	if (e.isAlias)
		return e.isDir ? "Alias to a folder" : "Alias to a file";
	switch (iconOf(e)) {
	case FileIcon::Folder:
		return "Folder";
	case FileIcon::UploadFolder:
		return "Upload folder";
	case FileIcon::DropBox:
		return "Drop box";
	case FileIcon::File:
		break;
	}
	return e.type.empty() ? "File" : "File (" + e.type + ")";
}

std::string orUnknown(const std::string &text)
{
	return text.empty() ? "unknown" : text;
}

} // namespace

InfoWindow::InfoWindow(App &a) : app(a)
{
	auto [win, body] = makeWindow("KDX File Info", AG_WINDOW_NORESIZE);
	window = win;
	AG_SetPadding(body, "8 12 6 12");
	AG_BoxSetSpacing(body, 6);

	Form form{body, {}};
	name = makeTextbox(form.row("Name:"), AG_TEXTBOX_HFILL);
	AG_SetPadding(name, "3 1 3 1");
	onReturn<&InfoWindow::save>(name, this);
	kind = form.value("Kind:");
	size = form.value("Size:");
	created = form.value("Created:");
	modified = form.value("Modified:");
	where = form.value("Where:");

	AG_Box *row = makeDialogButtonRow(body);
	makeDialogButton(row, "Cancel", call<&InfoWindow::cancel>, this);
	makeDialogButton(row, "Save", call<&InfoWindow::save>, this, true);
	onKey<&InfoWindow::cancel>(window, body, AG_KEY_ESCAPE, this);

	form.alignCaptions(window);
	placeWindow(window, kLeft, kTop, kWidth, -1);
}

void InfoWindow::apply(const kdx::FileInfo &info)
{
	const std::string itemName =
	    info.entry.name.empty() && !info.path.empty() ? info.path.back() : info.entry.name;
	if (!info.error.empty()) {
		app.showMessage("Could not get the information on \"" + kdx::displayName(itemName) +
		                "\".\n\n" + asSentence(info.error));
		return;
	}
	shown_ = info;
	shown_.entry.name = itemName;
	const kdx::DirEntry &e = shown_.entry;

	setText(name, shownName(e));
	setValue(kind, kindOf(e));
	setValue(size, e.isDir ? "-" : formatSize(e.size) + " (" + groupedDigits(e.size) + " bytes)");
	setValue(created, orUnknown(formatFileTime(info.created)));
	setValue(modified, orUnknown(formatFileTime(e.modified)));
	std::string folder;
	for (std::size_t i = 0; i + 1 < info.path.size(); i++)
		folder += "/" + shownFolderName(info.path[i]);
	setValue(where, folder.empty() ? "/" : folder);
	showFitted(window, opened_, kLeft, kTop, kWidth);
	AG_WidgetFocus(name->ed);
}

void InfoWindow::save()
{
	const std::string typed = textOf(name);
	if (typed.find_first_not_of(' ') == std::string::npos) {
		app.showMessage("Type a name.");
		return;
	}
	const std::string newName = markedName(shown_.entry, typed);
	if (!shown_.path.empty() && newName != kdx::displayName(shown_.entry.name))
		app.files.client.rename(shown_.path, newName);
	AG_WindowHide(window);
}

void InfoWindow::cancel()
{
	AG_WindowHide(window);
}
