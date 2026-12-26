#pragma once

#include "../agar.hpp"

#include <cstdint>
#include <string>
#include <vector>

struct KdxTransferItem {
	enum class Bar { Running, Done, Stopped };

	std::uint32_t id = 0;
	bool upload = false;
	std::string title;
	std::string status;
	double fraction = 0; // of the bar that is filled
	Bar bar = Bar::Running;
	bool failed = false; // the status line tells of a failure
};

// KDX transfer list: a block per transfer with an arrow and a title, a
// progress bar and a status line; a single selection and a scrollbar. Events
// with the index of the block as "%i": "transfer-context" on a right click or
// a click with Control, after selecting the block (-1 on empty space), then
// the pointer's x and y in the widget; "transfer-delete" for Delete or
// Backspace on the selected block.
struct KdxTransferList {
	struct State;

	AG_Widget wid;
	AG_Scrollbar *bar;
	int count;
	int offset, total, view; // in pixels: scrolled, of all blocks, shown
	State *state;
};

KdxTransferList *KdxTransferListNew(void *parent);
// Redraws only if something shown changed. The selection follows the id.
void KdxTransferListSet(KdxTransferList *list, std::vector<KdxTransferItem> items);
int KdxTransferListSelected(const KdxTransferList *list);
// Scrolls the block into view and posts no event; -1 selects nothing.
void KdxTransferListSelect(KdxTransferList *list, int index);
void KdxTransferListScrollTo(KdxTransferList *list, int index);
// In widget coordinates.
AG_Rect KdxTransferListBlockRect(const KdxTransferList *list, int index);
