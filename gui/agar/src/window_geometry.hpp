#pragma once

#include "agar.hpp"

void setWindowGeometry(AG_Window *window, const AG_Rect &r);

// Top left corner on the screen, for drivers with a window of their own each.
void moveWindowTo(AG_Window *window, int x, int y);

// The screen without the menu bar and the Dock, in window coordinates.
AG_Rect usableScreen(AG_Window *window);

// Fills that, or undoes it.
void toggleZoom(AG_Window *window);

// The pointer in coordinates that do not move with the window.
void pointerOnScreen(AG_Window *window, int *x, int *y);

// Agar's framebuffer drivers clear only part of the desktop that a moved or
// shrunk window used to cover.
void repaintDesktop(AG_Driver *drv);
