#pragma once

#include <agar/core.h>
#include <agar/gui.h>

#ifdef __cplusplus
extern "C" {
#endif

// What Agar's cocoa driver leaves out: becoming a foreground application that
// gets the keyboard without an application bundle, waiting when idle, and
// noticing modifier keys released in another program. Call this once after
// AG_InitGraphics("cocoa"). Returns -1 on failure.
int KdxCocoaInstall(void);

// Coordinates as in Agar: from the top left of the main display.
// Agar's own resizing may keep the bottom of the window in place.
void KdxCocoaSetGeometry(AG_Window *window, const AG_Rect *r);
void KdxCocoaMoveTo(AG_Window *window, int x, int y);
int KdxCocoaUsableScreen(AG_Window *window, AG_Rect *r);
void KdxCocoaPointer(int *x, int *y);

#ifdef __cplusplus
}
#endif
