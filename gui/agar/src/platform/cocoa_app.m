#import <Cocoa/Cocoa.h>

#import <objc/runtime.h>

#include "cocoa_app.h"

#define IDLE_SLICE 0.010

static int
WorkPending(void)
{
	AG_Driver *drv;
	int rv = 0;

	if (AG_GetEventSource()->breakReq || agWindowToFocus != NULL ||
	    !AG_TAILQ_EMPTY(&agWindowShowQ) ||
	    !AG_TAILQ_EMPTY(&agWindowHideQ) ||
	    !AG_TAILQ_EMPTY(&agWindowDetachQ))
		return (1);
	if (agDriverOps->pendingEvents(agDriverMw))
		return (1);

	AG_LockVFS(&agDrivers);
	AGOBJECT_FOREACH_CHILD(drv, &agDrivers, ag_driver) {
		AG_Window *win;

		if (!AGDRIVER_MULTIPLE(drv))
			continue;
		win = AGDRIVERMW(drv)->win;
		if (win != NULL && win->visible && win->dirty) {
			rv = 1;
			break;
		}
	}
	AG_UnlockVFS(&agDrivers);
	return (rv);
}

/*
 * Agar tracks modifier keys per window, from the events that window receives.
 * After Cmd-Tab it would keep Command pressed and refuse typed text.
 */
static void
SyncModifiers(void)
{
	static NSWindow *last = nil;
	NSWindow *key = [NSApp isActive] ? [NSApp keyWindow] : nil;
	NSUInteger flags;

	if (key == last)
		return;
	last = key;
	if (key == nil)
		return;
	flags = CGEventSourceFlagsState(kCGEventSourceStateCombinedSessionState) &
	    NSDeviceIndependentModifierFlagsMask;
	[NSApp postEvent:[NSEvent keyEventWithType:NSFlagsChanged
	                          location:NSZeroPoint
	                          modifierFlags:flags
	                          timestamp:0
	                          windowNumber:[key windowNumber]
	                          context:nil
	                          characters:@""
	                          charactersIgnoringModifiers:@""
	                          isARepeat:NO
	                          keyCode:0]
	       atStart:YES];
}

/*
 * Runs after the driver's own spinner. When nothing is pending, wait in AppKit
 * for at most IDLE_SLICE seconds, so Agar's timers and fd sinks still run.
 */
static int
Spin(AG_EventSink *es, AG_Event *event)
{
	NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

	SyncModifiers();
	if (!WorkPending())
		[NSApp nextEventMatchingMask:NSAnyEventMask
		       untilDate:[NSDate dateWithTimeIntervalSinceNow:IDLE_SLICE]
		       inMode:NSDefaultRunLoopMode
		       dequeue:NO];
	[pool release];
	return (0);
}

int
KdxCocoaInstall(void)
{
	/* setActivationPolicy: would need 10.6. */
	const ProcessSerialNumber self = { 0, kCurrentProcess };
	NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
	const OSStatus rv =
	    TransformProcessType(&self, kProcessTransformToForegroundApplication);

	[NSApp activateIgnoringOtherApps:YES];
	[pool release];
	if (rv != noErr)
		AG_SetError("TransformProcessType: %d", (int)rv);
	return (AG_AddEventSpinner(Spin, NULL) != NULL && rv == noErr) ? 0 : -1;
}

static NSWindow *
NativeWindow(AG_Window *win)
{
	NSArray *windows = [NSApp windows];
	NSUInteger i;

	for (i = 0; i < [windows count]; i++) {
		NSWindow *w = [windows objectAtIndex:i];
		void *owner = NULL;

		if (object_getInstanceVariable(w, "_agarWindow", &owner) != NULL &&
		    owner == win)
			return (w);
	}
	return (nil);
}

/* Between Agar's and Cocoa's vertical axis. */
static int
FlipY(CGFloat y)
{
	return ((int)CGDisplayPixelsHigh(kCGDirectMainDisplay) - (int)y);
}

/* Agar follows through the window's resize notification, which also redraws. */
void
KdxCocoaSetGeometry(AG_Window *win, const AG_Rect *r)
{
	NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

	[NativeWindow(win) setFrame:NSMakeRect(r->x, FlipY(r->y + r->h), r->w, r->h)
	                   display:YES];
	[pool release];
}

/* Agar follows through the window's move notification. */
void
KdxCocoaMoveTo(AG_Window *win, int x, int y)
{
	NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

	[NativeWindow(win) setFrameTopLeftPoint:NSMakePoint(x, FlipY(y))];
	[pool release];
}

int
KdxCocoaUsableScreen(AG_Window *win, AG_Rect *r)
{
	NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
	NSScreen *screen = [NativeWindow(win) screen];

	if (screen != nil) {
		const NSRect area = [screen visibleFrame];

		r->x = (int)area.origin.x;
		r->y = FlipY(area.origin.y + area.size.height);
		r->w = (int)area.size.width;
		r->h = (int)area.size.height;
	}
	[pool release];
	return (screen != nil) ? 0 : -1;
}

void
KdxCocoaPointer(int *x, int *y)
{
	const NSPoint p = [NSEvent mouseLocation];

	*x = (int)p.x;
	*y = FlipY(p.y);
}
