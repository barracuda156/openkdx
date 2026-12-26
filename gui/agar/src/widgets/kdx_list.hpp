#pragma once

#include "../agar.hpp"

#include <string>
#include <vector>

// KDX list: a header, rows of strings, a single selection and a scrollbar.
// Events, both with the row as "%i": "list-selected" when the user moves the
// selection, "list-activated" on double click and Return.
struct KdxList {
	struct State;

	AG_Widget wid;
	AG_Scrollbar *bar;
	int rowCount, visibleRows, offset;
	int barMax, barVisible; // the scrollbar's view of the first two
	State *state;
};

using KdxListRow = std::vector<std::string>;

void KdxListRegister();
KdxList *KdxListNew(void *parent);

// Width 0 takes the space left by the other columns.
void KdxListAddColumn(KdxList *list, const char *title, int width);

// Drops the selection and keeps the scroll position where possible.
void KdxListSetRows(KdxList *list, std::vector<KdxListRow> rows);

// Row -1 selects nothing. Scrolls the row into view and posts no event.
void KdxListSelect(KdxList *list, int row);
int KdxListSelected(const KdxList *list);
void KdxListScrollTo(KdxList *list, int row);

// In widget coordinates.
AG_Rect KdxListRowRect(const KdxList *list, int row);
