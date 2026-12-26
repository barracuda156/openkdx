#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Agar's cocoa driver polls without sleeping. Call this once after
// AG_InitGraphics("cocoa") to wait in AppKit when idle. Returns -1 on failure.
int KdxCocoaIdleInstall(void);

#ifdef __cplusplus
}
#endif
