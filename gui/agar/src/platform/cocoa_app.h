#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// What Agar's cocoa driver leaves out: becoming a foreground application that
// gets the keyboard without an application bundle, waiting when idle, and
// noticing modifier keys released in another program. Call this once after
// AG_InitGraphics("cocoa"). Returns -1 on failure.
int KdxCocoaInstall(void);

#ifdef __cplusplus
}
#endif
