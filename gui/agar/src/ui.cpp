#include "ui.hpp"

#include "widgets/kdx_list.hpp"
#include "widgets/kdx_menu.hpp"
#include "widgets/kdx_resize_corner.hpp"
#include "widgets/kdx_text_input.hpp"
#include "widgets/kdx_titlebar.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

constexpr int kLeastWidth = 160, kLeastHeight = 140;

void registerWidgets()
{
	KdxListRegister();
	KdxMenuRegister();
	KdxResizeCornerRegister();
	KdxTextInputRegister();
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
	AG_SizeReq least;
	AG_WidgetSizeReq(window, &least);
	if (w < 0)
		w = least.w;
	if (h < 0)
		h = least.h;
	if (!(window->flags & AG_WINDOW_NORESIZE)) {
		const AG_Widget *wid = AGWIDGET(window);
		AG_WindowSetMinSize(window,
		                    std::min(std::max(least.w, kLeastWidth), w) - wid->paddingLeft - wid->paddingRight,
		                    std::min(std::max(least.h, kLeastHeight), h) - wid->paddingTop - wid->paddingBottom);
	}
	AG_WindowSetGeometry(window, x, y + menuBar, w, h);
}

void setCaption(AG_Window *window, const std::string &text)
{
	AG_WindowSetCaptionS(window, printable(text).c_str());
	window->dirty = 1;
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

AG_Label *makeFormLabel(void *parent, const char *text)
{
	AG_Label *label = AG_LabelNewS(parent, 0, text);
	AG_ObjectSetNameS(label, "form-label"); // see kdx.css
	return label;
}

AG_Box *makeDialogButtonRow(AG_Box *body)
{
	AG_Box *row = AG_BoxNewHoriz(body, AG_BOX_HFILL | AG_BOX_VFILL);
	AG_BoxSetHorizAlign(row, AG_BOX_RIGHT);
	AG_BoxSetVertAlign(row, AG_BOX_BOTTOM); // a taller window adds room above it
	AG_SetPadding(row, "0 24 0 0");
	AG_BoxSetSpacing(row, 20);
	return row;
}

AG_Button *makeDialogButton(AG_Box *row, const char *label, AG_EventFn fn, void *arg,
                            bool isDefault)
{
	// Every button gets the box, so that they line up; only the default one's shows.
	AG_Box *frame = AG_BoxNewHoriz(row, 0);
	AG_BoxSizeHint(frame, 92, -1);
	AG_SetPadding(frame, "2");
	if (isDefault) {
		AG_ObjectSetNameS(frame, "default-button"); // see kdx.css
		AG_BoxSetStyle(frame, AG_BOX_STYLE_PLAIN);
	}
	return AG_ButtonNewFn(frame, AG_BUTTON_HFILL | AG_BUTTON_VFILL | AG_BUTTON_VALIGN_TOP, label,
	                      fn, "%p", arg);
}

static bool insideChar(const std::string &s, std::size_t i)
{
	return i < s.size() && (static_cast<unsigned char>(s[i]) & 0xc0) == 0x80;
}

std::string wrapText(const std::string &text, int width, AG_Font *font)
{
	const auto fits = [width](const std::string &s) {
		int w, h;
		AG_TextSize(s.c_str(), &w, &h);
		return w <= width;
	};
	AG_PushTextState();
	AG_TextFont(font);
	std::string out, line;
	for (std::size_t start = 0;;) {
		std::size_t end = text.find_first_of(" \n", start);
		if (end == std::string::npos)
			end = text.size();
		std::string word = text.substr(start, end - start);
		const std::string joined = line.empty() ? word : line + " " + word;
		if (fits(joined)) {
			line = joined;
		} else {
			if (!line.empty())
				out += line + "\n";
			while (!fits(word)) {
				std::size_t cut = 0;
				for (std::size_t next = 1; next <= word.size(); next++) {
					if (insideChar(word, next))
						continue;
					if (!fits(word.substr(0, next)))
						break;
					cut = next;
				}
				if (cut == 0)
					for (cut = 1; insideChar(word, cut);)
						cut++;
				out += word.substr(0, cut) + "\n";
				word.erase(0, cut);
			}
			line = word;
		}
		if (end == text.size())
			break;
		if (text[end] == '\n') {
			out += line + "\n";
			line.clear();
		}
		start = end + 1;
	}
	AG_PopTextState();
	return out + line;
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

std::string textOf(AG_Textbox *textbox)
{
	char *text = AG_TextboxDupString(textbox);
	const std::string s = text != nullptr ? text : "";
	std::free(text);
	return s;
}

void setText(AG_Textbox *textbox, const std::string &text)
{
	AG_TextboxSetString(textbox, text.c_str());
	AG_TextboxSetCursorPos(textbox, -1);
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
