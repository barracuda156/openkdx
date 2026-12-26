#include "ui.hpp"

WindowParts makeWindow(const char *caption, Uint flags)
{
	AG_Window *w = AG_WindowNew(flags);
	AG_WindowSetCaptionS(w, caption);
	if (!(flags & AG_WINDOW_MAIN))
		AG_WindowSetCloseAction(w, AG_WINDOW_HIDE);
	AG_Box *body = AG_BoxNewVert(w, AG_BOX_EXPAND);
	AG_SetPadding(body, "4 7 4 7");
	return {w, body};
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

std::string printable(std::string text)
{
	for (char &c : text)
		if ((static_cast<unsigned char>(c) < 0x20 && c != '\n') || c == 0x7f)
			c = ' ';
	return text;
}
