#include "app.hpp"

App::App(const Options &options) : options_(options)
{
	window_ = AG_WindowNew(AG_WINDOW_MAIN);
	AG_WindowSetCaptionS(window_, "KDX skin sample");
	AG_Box *body = AG_BoxNewVert(window_, AG_BOX_EXPAND);
	AG_SetPadding(body, "10");

	AG_LabelNewS(body, 0, "/downloads");
	AG_Table *table = AG_TableNew(body, AG_TABLE_EXPAND);
	AG_TableAddCol(table, "Name", "<XXXXXXXXXXXXXXXXXXXXXXXX>", nullptr);
	AG_TableAddCol(table, "Size", "<XXXXXX>", nullptr);
	AG_TableAddCol(table, "Modified", nullptr, nullptr);
	AG_TableBegin(table);
	for (int i = 0; i < 40; i++)
		AG_TableAddRow(table, "> folder %d:%s:%s", i, "1.7K", "2012-10-03");
	AG_TableEnd(table);
	AG_TableSelectRow(table, 2);

	AG_Textbox *text = AG_TextboxNewS(body, AG_TEXTBOX_HFILL, nullptr);
	AG_TextboxSetString(text, "Latin, \xc3\xa9\xc3\xbc\xc3\xb1\xc3\xb8, "
	                          "\xd0\xbf\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82");
	AG_Box *row = AG_BoxNewHoriz(body, AG_BOX_HFILL);
	for (const char *s : {"Up", "Refresh", "Open", "Download"})
		AG_WidgetFocus(AG_ButtonNewS(row, 0, s));

	AG_WindowSetGeometry(window_, 40, 40, 520, 360);
	AG_WindowShow(window_);
}
