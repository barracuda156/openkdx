#pragma once

#include "../agar.hpp"

#include <functional>
#include <string>
#include <vector>

// KDX pop-up menu: one at a time, closed by a choice, Escape, a click
// elsewhere or the loss of the focus. A click elsewhere also acts on what it
// lands on; a widget that asks for its menu again on the release of the click
// that closed it gets none, so a button toggles its menu.
struct KdxMenuItem {
	std::string label; // empty for a separator
	std::function<void()> action;
	bool enabled = true;
	bool checked = false;
};

void KdxMenuRegister();

// The top left corner goes to (x, y) in the coordinates of the widget, moved
// as far as it takes to stay on screen. The action of the chosen item runs
// after the menu has closed.
void KdxMenuPopup(void *widget, int x, int y, std::vector<KdxMenuItem> items);
// The same at least minWidth wide, as a menu under a button is.
void KdxMenuPopup(void *widget, int x, int y, std::vector<KdxMenuItem> items, int minWidth);
bool KdxMenuIsOpen();
void KdxMenuClose();

// For the scripts: what the open menu shows, and a choice by label, as a
// click on the item makes it. False if no enabled item has the label.
const std::vector<KdxMenuItem> &KdxMenuItems();
bool KdxMenuChoose(const std::string &label);
// The open menu's widget, or null, and where the first item with the label is
// in it, enabled or not.
void *KdxMenuWidget();
bool KdxMenuItemRect(const std::string &label, AG_Rect *r);
