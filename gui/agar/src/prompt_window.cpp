#include "prompt_window.hpp"

#include <utility>

PromptWindow::PromptWindow()
{
	auto [win, body] = makeWindow("KDX", AG_WINDOW_NORESIZE);
	window = win;
	AG_SetPadding(body, "8 12 6 12");
	AG_BoxSetSpacing(body, 8);

	AG_Box *row = AG_BoxNewHoriz(body, AG_BOX_HFILL);
	AG_BoxSetSpacing(row, 16);
	// Level with the text in the field; see server_window.cpp.
	AG_Box *cell = AG_BoxNewHoriz(row, 0);
	AG_SetPadding(cell, "3 0 0 0");
	caption = makeFormLabel(cell, "Name:");
	field = makeTextbox(row, AG_TEXTBOX_HFILL);
	AG_SetPadding(field, "3 1 3 1");
	onReturn<&PromptWindow::submit>(field, this);

	AG_Box *buttons = makeDialogButtonRow(body);
	makeDialogButton(buttons, "Cancel", call<&PromptWindow::cancel>, this);
	okButton = makeDialogButton(buttons, "OK", call<&PromptWindow::submit>, this, true);
	onKey<&PromptWindow::cancel>(window, body, AG_KEY_ESCAPE, this);
	placeWindow(window, 450, 330, 360, -1);
}

void PromptWindow::ask(const std::string &title, const std::string &captionText,
                       const std::string &text, const std::string &action, Submit submit)
{
	submit_ = std::move(submit);
	setCaption(window, title);
	setLabel(caption, captionText);
	AG_ButtonTextS(okButton, action.c_str());
	setText(field, text);
	showAndFocus(window);
	AG_WidgetFocus(field->ed);
	if (AG_EditableBuffer *buf = AG_EditableGetBuffer(field->ed)) {
		AG_EditableSelectAll(field->ed, buf);
		AG_EditableReleaseBuffer(field->ed, buf);
	}
}

void PromptWindow::submit()
{
	if (submit_ && !submit_(textOf(field)))
		return;
	cancel();
}

void PromptWindow::cancel()
{
	AG_WindowHide(window);
	submit_ = nullptr;
}
