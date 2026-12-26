#pragma once

#include "../agar.hpp"

#include <string>
#include <vector>

// KDX list: a header, rows of strings, a single selection and a scrollbar.
// Events with the row as "%i": "list-selected" when the user moves the
// selection, "list-activated" on double click and Return. "list-context", on
// a right click or a click with Control, has the row or -1 and then the
// pointer's x and y in the widget; the row is selected first.
struct KdxList {
	struct State;

	AG_Widget wid;
	AG_Scrollbar *bar;
	int rowCount, visibleRows, offset;
	int barMax, barVisible; // the scrollbar's view of the first two
	State *state;
};

using KdxListRow = std::vector<std::string>;

// What a row shows besides its text. Colours are 0xRRGGBB.
struct KdxListLook {
	int icon = -1; // from KdxListAddIcon(), drawn before the first column's text
	// A row in its own colours shows its selection as a black and white frame.
	bool ownColors = false;
	Uint32 text = 0;
	Uint32 background = 0;
};

void KdxListRegister();
KdxList *KdxListNew(void *parent);

// Width 0 takes the space left by the other columns.
void KdxListAddColumn(KdxList *list, const char *title, int width);
void KdxListHideHeader(KdxList *list);
// The least height of a row; a taller font asks for more.
void KdxListSetRowHeight(KdxList *list, int height);

// The list keeps the surface. Returns the index for KdxListLook::icon.
int KdxListAddIcon(KdxList *list, AG_Surface *icon);
void KdxListClearIcons(KdxList *list);

// Drops the selection and keeps the scroll position where possible. looks has
// one entry per row, or none.
void KdxListSetRows(KdxList *list, std::vector<KdxListRow> rows);
void KdxListSetRows(KdxList *list, std::vector<KdxListRow> rows, std::vector<KdxListLook> looks);

// Row -1 selects nothing. Scrolls the row into view and posts no event.
void KdxListSelect(KdxList *list, int row);
int KdxListSelected(const KdxList *list);
void KdxListScrollTo(KdxList *list, int row);

// In widget coordinates.
AG_Rect KdxListRowRect(const KdxList *list, int row);
