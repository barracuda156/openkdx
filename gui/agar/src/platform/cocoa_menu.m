#import <Cocoa/Cocoa.h>

#include "cocoa_menu.h"

@interface KdxMenuTarget : NSObject {
@public
	KdxCocoaMenuRun run;
	KdxCocoaMenuEnabled enabled;
	void *arg;
}
- (void)choose:(id)sender;
- (BOOL)validateMenuItem:(NSMenuItem *)item;
@end

@implementation KdxMenuTarget
- (void)choose:(id)sender
{
	run((int)[sender tag], arg);
}

- (BOOL)validateMenuItem:(NSMenuItem *)item
{
	return (enabled == NULL || enabled((int)[item tag], arg)) ? YES : NO;
}
@end

static NSMenuItem *
AddItem(NSMenu *menu, NSString *title, SEL action, NSString *key, id target, int tag)
{
	NSMenuItem *item = [menu addItemWithTitle:title action:action keyEquivalent:key];

	[item setTarget:target];
	[item setTag:tag];
	return (item);
}

static NSMenu *
AddMenu(NSMenu *bar, NSString *title)
{
	NSMenu *menu = [[[NSMenu alloc] initWithTitle:title] autorelease];
	NSMenuItem *item = [bar addItemWithTitle:title action:NULL keyEquivalent:@""];

	[item setSubmenu:menu];
	return (menu);
}

void
KdxCocoaInstallMenus(const struct KdxCocoaMenuItem *items, int count, int aboutCommand,
    KdxCocoaMenuRun run, KdxCocoaMenuEnabled enabled, void *arg)
{
	NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
	NSString *name = [[NSProcessInfo processInfo] processName];
	NSMenu *bar = [[[NSMenu alloc] initWithTitle:@""] autorelease];
	NSMenu *menu = AddMenu(bar, @"");
	KdxMenuTarget *target = [[KdxMenuTarget alloc] init];
	const char *current = NULL;
	int i;

	target->run = run;
	target->enabled = enabled;
	target->arg = arg;

	AddItem(menu, [@"About " stringByAppendingString:name], @selector(choose:), @"", target,
	    aboutCommand);
	[menu addItem:[NSMenuItem separatorItem]];
	AddItem(menu, [@"Hide " stringByAppendingString:name], @selector(hide:), @"h", NSApp, 0);
	AddItem(menu, @"Hide Others", @selector(hideOtherApplications:), @"", NSApp, 0);
	AddItem(menu, @"Show All", @selector(unhideAllApplications:), @"", NSApp, 0);
	[menu addItem:[NSMenuItem separatorItem]];
	AddItem(menu, [@"Quit " stringByAppendingString:name], @selector(terminate:), @"q", NSApp, 0);
	/* Before 10.6 the application menu has to be named. */
	if ([NSApp respondsToSelector:@selector(setAppleMenu:)])
		[NSApp performSelector:@selector(setAppleMenu:) withObject:menu];

	for (i = 0; i < count; i++) {
		const struct KdxCocoaMenuItem *it = &items[i];
		const char key[2] = { it->key, '\0' };

		if (current == NULL || strcmp(current, it->menu) != 0) {
			menu = AddMenu(bar, [NSString stringWithUTF8String:it->menu]);
			current = it->menu;
		}
		if (it->title == NULL)
			[menu addItem:[NSMenuItem separatorItem]];
		else
			AddItem(menu, [NSString stringWithUTF8String:it->title], @selector(choose:),
			    [NSString stringWithUTF8String:key], target, it->command);
	}
	[NSApp setMainMenu:bar];
	[pool release];
}

void
KdxCocoaHide(void)
{
	[NSApp hide:nil];
}
