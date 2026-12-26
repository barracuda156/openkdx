#include "server_window.hpp"

#include "widgets/kdx_menu.hpp"

#include <algorithm>
#include <vector>

namespace {

struct Form {
	AG_Box *body;
	std::vector<AG_Box *> captions;

	// Agar makes a label with descenders taller, so text is aligned at the top,
	// level with the text in a field.
	static AG_Box *textCell(AG_Box *row, const char *text)
	{
		AG_Box *cell = AG_BoxNewHoriz(row, 0);
		AG_SetPadding(cell, "3 0 0 0");
		makeFormLabel(cell, text);
		return cell;
	}

	AG_Box *row(const char *caption)
	{
		AG_Box *row = AG_BoxNewHoriz(body, AG_BOX_HFILL);
		AG_BoxSetSpacing(row, 16);
		captions.push_back(textCell(row, caption));
		return row;
	}

	AG_Textbox *field(const char *caption, Uint flags = 0)
	{
		AG_Textbox *tb = makeTextbox(row(caption), AG_TEXTBOX_HFILL | flags);
		AG_SetPadding(tb, "3 1 3 1"); // as tall as the original's fields
		return tb;
	}

	// Puts the fields in one column. Needs the fonts, so the window's style.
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

std::string trimmed(const std::string &text)
{
	const std::size_t start = text.find_first_not_of(" \t");
	if (start == std::string::npos)
		return "";
	return text.substr(start, text.find_last_not_of(" \t") - start + 1);
}

} // namespace

ServerWindow::ServerWindow(Kind kind, Submit submit) : submit_(std::move(submit))
{
	const bool connect = kind == Connect;
	auto [win, body] = makeWindow(connect ? "KDX Connect" : "KDX Bookmark");
	window = win;
	AG_SetPadding(body, "8 12 6 12");
	AG_BoxSetSpacing(body, 8);

	Form form{body, {}};
	AG_Box *typeRow = form.row("Type:");
	AG_Box *typeCell = AG_BoxNewHoriz(typeRow, 0);
	AG_BoxSizeHint(typeCell, 130, -1);
	type = KdxPopupButtonNew(typeCell);
	AG_SetEvent(type, "popup-pressed", call<&ServerWindow::showTypes>, "%p", this);
	name = form.field("Name:");
	address = form.field("Address:");
	login = form.field("Login:");
	password = form.field("Password:", AG_TEXTBOX_PASSWORD);
	for (AG_Textbox *tb : {name, address, login, password})
		onReturn<&ServerWindow::submit>(tb, this);
	first_ = connect ? address : name;

	AG_Box *row = makeDialogButtonRow(body);
	makeDialogButton(row, "Cancel", call<&ServerWindow::cancel>, this);
	makeDialogButton(row, connect ? "Connect" : "Save", call<&ServerWindow::submit>, this, true);
	onKey<&ServerWindow::cancel>(window, body, AG_KEY_ESCAPE, this);

	setTracker(false);
	form.alignCaptions(window);
	if (connect)
		placeWindow(window, 20, 290, 395, -1);
	else
		placeWindow(window, 40, 310, 395, -1);
}

void ServerWindow::open()
{
	showAndFocus(window);
	AG_WidgetFocus(first_->ed);
}

void ServerWindow::open(const kdx::Bookmark &values)
{
	fill(values);
	open();
}

void ServerWindow::showTypes()
{
	std::vector<KdxMenuItem> items;
	for (const bool tracker : {false, true})
		items.push_back({tracker ? "Tracker" : "Server", [this, tracker] { setTracker(tracker); },
		                 true, tracker == tracker_});
	KdxMenuPopup(type, 0, AGWIDGET(type)->h, std::move(items), AGWIDGET(type)->w);
}

void ServerWindow::setTracker(bool tracker)
{
	tracker_ = tracker;
	KdxPopupButtonSetText(type, tracker ? "Tracker" : "Server");
	for (AG_Textbox *tb : {login, password}) {
		if (tracker)
			AG_WidgetDisable(tb);
		else
			AG_WidgetEnable(tb);
	}
}

void ServerWindow::fill(const kdx::Bookmark &values)
{
	setTracker(values.tracker);
	setText(name, values.name);
	setText(address, values.address);
	setText(login, values.login);
	setText(password, values.password);
}

kdx::Bookmark ServerWindow::values() const
{
	kdx::Bookmark b;
	b.name = trimmed(textOf(name));
	b.address = trimmed(textOf(address));
	b.tracker = tracker_;
	if (!tracker_) {
		b.login = textOf(login);
		b.password = textOf(password);
	}
	return b;
}

void ServerWindow::submit()
{
	if (submit_(values()))
		AG_WindowHide(window);
}

void ServerWindow::cancel()
{
	AG_WindowHide(window);
}
