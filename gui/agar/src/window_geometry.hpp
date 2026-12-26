#pragma once

#include "agar.hpp"

void setWindowGeometry(AG_Window *window, const AG_Rect &r);

// Fills the screen, without the menu bar and the Dock, or undoes that.
void toggleZoom(AG_Window *window);

// The pointer in coordinates that do not move with the window.
void pointerOnScreen(AG_Window *window, int *x, int *y);

// Agar's framebuffer drivers clear only part of the desktop that a moved or
// shrunk window used to cover.
void repaintDesktop(AG_Driver *drv);
