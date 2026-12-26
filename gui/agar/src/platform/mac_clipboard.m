#import <Cocoa/Cocoa.h>

#include "mac_clipboard.h"

#include <SDL.h>
#include <agar/core.h>
#include <agar/gui.h>

#include <string.h>

static int SDLCALL
CommandToMeta(void *unused, SDL_Event *e)
{
	if (e->type == SDL_KEYDOWN || e->type == SDL_KEYUP) {
		if (e->key.keysym.scancode == SDL_SCANCODE_LGUI)
			e->key.keysym.sym = AG_KEY_LMETA;
		else if (e->key.keysym.scancode == SDL_SCANCODE_RGUI)
			e->key.keysym.sym = AG_KEY_RMETA;
	}
	return (1);
}

void
KdxCommandKeyInstall(void)
{
	SDL_SetEventFilter(CommandToMeta, NULL);
}

/* Agar frees the result with free(). */
static char *
GetText(void *drv)
{
	NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
	NSString *s = [[NSPasteboard generalPasteboard] stringForType:NSStringPboardType];
	const char *utf8 = [s UTF8String];
	char *text = (utf8 != NULL) ? strdup(utf8) : NULL;
	char *c;

	[pool release];
	/* Agar interprets control characters. */
	for (c = text; c != NULL && *c != '\0'; c++) {
		if (*c == '\r')
			*c = '\n';
		else if (((unsigned char)*c < 0x20 && *c != '\n') || *c == 0x7f)
			*c = ' ';
	}
	return (text);
}

static int
SetText(void *drv, const char *text)
{
	NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
	NSPasteboard *pb = [NSPasteboard generalPasteboard];
	NSString *s = [NSString stringWithUTF8String:text];
	int rv = -1;

	if (s != nil) {
		[pb declareTypes:[NSArray arrayWithObject:NSStringPboardType] owner:nil];
		if ([pb setString:s forType:NSStringPboardType])
			rv = 0;
	}
	[pool release];
	return (rv);
}

int
KdxClipboardInstall(void)
{
	NSAutoreleasePool *pool;
	int found;

	if (agDriverOps->getClipboardText != NULL)
		return (0);
	pool = [[NSAutoreleasePool alloc] init];
	found = ([NSPasteboard generalPasteboard] != nil);
	[pool release];
	if (!found)
		return (-1);
	agDriverOps->getClipboardText = GetText;
	agDriverOps->setClipboardText = SetText;
	return (0);
}
