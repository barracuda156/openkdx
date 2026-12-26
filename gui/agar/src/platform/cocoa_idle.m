/*
 * Idle wait for Agar's cocoa driver, which otherwise polls without sleeping.
 * Runs as an event spinner after the driver's own: when nothing is pending,
 * wait in AppKit for the next event, at most IDLE_SLICE seconds, so Agar's
 * timers and fd sinks are still serviced.
 */
#import <Cocoa/Cocoa.h>

#include "cocoa_idle.h"

#include <agar/core.h>
#include <agar/gui.h>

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

static int
IdleWait(AG_EventSink *es, AG_Event *event)
{
	NSAutoreleasePool *pool;

	if (WorkPending())
		return (0);

	pool = [[NSAutoreleasePool alloc] init];
	[NSApp nextEventMatchingMask:NSAnyEventMask
	       untilDate:[NSDate dateWithTimeIntervalSinceNow:IDLE_SLICE]
	       inMode:NSDefaultRunLoopMode
	       dequeue:NO];
	[pool release];
	return (0);
}

int
KdxCocoaIdleInstall(void)
{
	return (AG_AddEventSpinner(IdleWait, NULL) != NULL) ? 0 : -1;
}
