#include "ui.hpp"

#include "widgets/kdx_list.hpp"
#include "widgets/kdx_resize_corner.hpp"
#include "widgets/kdx_titlebar.hpp"

#include <algorithm>
#include <cstdio>

constexpr int kLeastWidth = 160, kLeastHeight = 140;

void registerWidgets()
{
	KdxListRegister();
	KdxResizeCornerRegister();
	KdxTitlebarRegister();
}

WindowParts makeWindow(const char *caption, Uint flags)
{
	flags |= AG_WINDOW_NOTITLE | AG_WINDOW_NOBACKGROUND;
	if (agDriverOps->wm == AG_WM_MULTIPLE)
		flags |= AG_WINDOW_NOBORDERS;
	AG_Window *w = AG_WindowNew(flags);
	AG_WindowSetCaptionS(w, caption);
	AG_WindowSetBottomBorder(w, 0);
	KdxTitlebarNew(w);
	if (!(flags & AG_WINDOW_MAIN))
		AG_WindowSetCloseAction(w, AG_WINDOW_HIDE);
	AG_Box *body = AG_BoxNewVert(w, AG_BOX_EXPAND);
	AG_SetPadding(body, "4 7 4 7");
	// Agar's own window background starts one row above a window without a title.
	AG_BoxSetStyle(body, AG_BOX_STYLE_PLAIN);
	// Agar raises a window only for clicks that focus a widget.
	AG_SetEvent(body, "mouse-button-down", [](AG_Event *event) {
		AG_WindowFocus(static_cast<AG_Window *>(AG_PTR(1)));
	}, "%p", w);
	if (!(flags & AG_WINDOW_NORESIZE))
		KdxResizeCornerNew(w);
	return {w, body};
}

void placeWindow(AG_Window *window, int x, int y, int w, int h)
{
	const int menuBar = agDriverOps->wm == AG_WM_MULTIPLE ? 24 : 0;
	AG_WidgetCompileStyle(window); // sizes need the fonts
	if (!(window->flags & AG_WINDOW_NORESIZE)) {
		const AG_Widget *wid = AGWIDGET(window);
		AG_SizeReq least;
		AG_WidgetSizeReq(window, &least);
		AG_WindowSetMinSize(window,
		                    std::min(std::max(least.w, kLeastWidth), w) - wid->paddingLeft - wid->paddingRight,
		                    std::min(std::max(least.h, kLeastHeight), h) - wid->paddingTop - wid->paddingBottom);
	}
	AG_WindowSetGeometry(window, x, y + menuBar, w, h);
}

void showAndFocus(AG_Window *window)
{
	AG_WindowShow(window);
	AG_WindowFocus(window);
}

AG_Box *makeButtonRow(AG_Box *parent)
{
	return AG_BoxNewHoriz(parent, AG_BOX_HFILL);
}

// Agar sizes a label by its glyphs, so labels with descenders come out taller.
// Filling the row and aligning at the top keeps sizes and baselines equal.
AG_Button *makeButton(AG_Box *row, const char *label, AG_EventFn fn, void *arg)
{
	const Uint fill = row->type == AG_BOX_HORIZ ? AG_BUTTON_VFILL : AG_BUTTON_HFILL;
	const Uint flags = fill | AG_BUTTON_VALIGN_TOP;
	return fn != nullptr ? AG_ButtonNewFn(row, flags, label, fn, "%p", arg)
	                     : AG_ButtonNewS(row, flags, label);
}

void setLabel(AG_Label *label, const std::string &text)
{
	AG_LabelTextS(label, printable(text).c_str());
	AG_WidgetUpdate(label);
}

AG_Textbox *makeTextbox(void *parent, Uint flags)
{
	AG_Textbox *tb = AG_TextboxNewS(parent, flags, nullptr);
	AG_TextboxBindText(tb, AG_TextNew(0));
	return tb;
}

AG_Textbox *makeTextView(AG_Box *parent)
{
	AG_Box *frame = AG_BoxNewVert(parent, AG_BOX_EXPAND | AG_BOX_SHADING);
	AG_SetPadding(frame, "1");
	return makeTextbox(frame, AG_TEXTBOX_EXPAND | AG_TEXTBOX_MULTILINE | AG_TEXTBOX_WORDWRAP |
	                              AG_TEXTBOX_READONLY);
}

void setTextView(AG_Textbox *view, const std::string &text)
{
	// Agar wraps the last word only when a space follows it.
	AG_TextboxSetString(view, (printable(text) + " ").c_str());
}

std::string formatSize(std::uint64_t bytes)
{
	static const char units[] = "BKMGTPE";
	double value = static_cast<double>(bytes);
	int unit = 0;
	while (value >= 1024 && units[unit + 1] != '\0') {
		value /= 1024;
		unit++;
	}
	char buf[32];
	std::snprintf(buf, sizeof(buf), unit == 0 ? "%.0f%c" : "%.1f%c", value, units[unit]);
	return buf;
}

std::string printable(std::string text)
{
	for (char &c : text)
		if ((static_cast<unsigned char>(c) < 0x20 && c != '\n') || c == 0x7f)
			c = ' ';
	return text;
}
