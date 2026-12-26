#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// One item of the menu bar. Items of one menu follow each other; a null
// title is a separator. key is a lower-case letter shown with Command, or 0.
struct KdxCocoaMenuItem {
	const char *menu;
	const char *title;
	char key;
	int command;
};

typedef void (*KdxCocoaMenuRun)(int command, void *arg);
typedef int (*KdxCocoaMenuEnabled)(int command, void *arg);

// Builds the menu bar: the application menu, with "About" calling
// run(aboutCommand) and Hide and Quit done here, then the given menus. The
// cocoa driver keeps key events from AppKit while one of our windows has the
// keyboard, so the keys shown are bound by the caller as well.
void KdxCocoaInstallMenus(const struct KdxCocoaMenuItem *items, int count, int aboutCommand,
                          KdxCocoaMenuRun run, KdxCocoaMenuEnabled enabled, void *arg);

void KdxCocoaHide(void);

#ifdef __cplusplus
}
#endif
