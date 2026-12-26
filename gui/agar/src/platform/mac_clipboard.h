#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Agar's SDL2 drivers do not treat Command as a modifier. Call this before
// AG_InitGraphics(): setting an SDL event filter discards pending events.
void KdxCommandKeyInstall(void);

// Agar's cocoa and SDL2 drivers have no clipboard functions. Call this after
// AG_InitGraphics(). Returns -1 when there is no pasteboard, as over ssh; copy
// and paste then stay inside the program.
int KdxClipboardInstall(void);

#ifdef __cplusplus
}
#endif
