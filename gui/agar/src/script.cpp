#include "script.hpp"

#include "app.hpp"
#include "headless.hpp"
#include "widgets/kdx_titlebar.hpp"

#include <SDL.h>

#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace {

// Input goes through the driver's event processing, as real events do. The
// driver applies queued focus changes after each batch of events.
void dispatch(AG_DriverEvent &e)
{
	AG_ProcessEvent(nullptr, &e);
	AG_WindowProcessQueued();
}

void moveTo(int x, int y)
{
	AG_Mouse *ms = AGDRIVER(agDriverSw)->mouse;
	ms->xRel = x - ms->x;
	ms->yRel = y - ms->y;
	ms->x = x;
	ms->y = y;
	AG_DriverEvent e{};
	e.type = AG_DRIVER_MOUSE_MOTION;
	e.motion.x = x;
	e.motion.y = y;
	dispatch(e);
}

void button(enum ag_driver_event_type type, AG_MouseButton which = AG_MOUSE_LEFT)
{
	const AG_Mouse *ms = AGDRIVER(agDriverSw)->mouse;
	AG_DriverEvent e{};
	e.type = type;
	e.button.which = which;
	e.button.x = ms->x;
	e.button.y = ms->y;
	dispatch(e);
}

void click()
{
	button(AG_DRIVER_MOUSE_BUTTON_DOWN);
	button(AG_DRIVER_MOUSE_BUTTON_UP);
}

void clickAt(void *widget, int x, int y)
{
	const AG_Rect2 &r = AGWIDGET(widget)->rView;
	moveTo(r.x1 + x, r.y1 + y);
	click();
}

void clickOn(void *widget)
{
	clickAt(widget, AGWIDGET(widget)->w / 2, AGWIDGET(widget)->h / 2);
}

void key(AG_KeySym sym, Uint32 ch = 0)
{
	AG_DriverEvent e{};
	e.type = AG_DRIVER_KEY_DOWN;
	e.key.ks = sym;
	e.key.ucs = ch;
	dispatch(e);
	e.type = AG_DRIVER_KEY_UP;
	dispatch(e);
}

void type(const char *text)
{
	for (; *text != '\0'; text++) {
		const unsigned char c = static_cast<unsigned char>(*text);
		key(static_cast<AG_KeySym>(c), c);
	}
}

// Through SDL's queue, to include what the driver does with modifier keys.
void sdlKey(Uint32 type, SDL_Scancode code)
{
	SDL_Event e{};
	e.type = type;
	e.key.keysym.scancode = code;
	e.key.keysym.sym = SDL_GetKeyFromScancode(code);
	SDL_PushEvent(&e);
}

void command(SDL_Scancode code)
{
	sdlKey(SDL_KEYDOWN, SDL_SCANCODE_LGUI);
	sdlKey(SDL_KEYDOWN, code);
	sdlKey(SDL_KEYUP, code);
	sdlKey(SDL_KEYUP, SDL_SCANCODE_LGUI);
}

AG_Button *findButton(void *parent, const std::string &label)
{
	AG_Widget *child;
	AGOBJECT_FOREACH_CHILD(child, parent, ag_widget) {
		if (AG_OfClass(child, "AG_Widget:AG_Button:*") &&
		    AGBUTTON(child)->label != nullptr && label == AGBUTTON(child)->label)
			return AGBUTTON(child);
		if (AG_Button *b = findButton(child, label))
			return b;
	}
	return nullptr;
}

KdxTitlebar *titlebar(AG_Window *window)
{
	AG_Widget *child;
	AGOBJECT_FOREACH_CHILD(child, window, ag_widget) {
		if (AG_OfClass(child, "AG_Widget:KdxTitlebar:*"))
			return reinterpret_cast<KdxTitlebar *>(child);
	}
	AG_FatalErrorV("KDX", "no title bar");
}

void clickBox(AG_Window *window, KdxTitlebar::Box box)
{
	KdxTitlebar *tb = titlebar(window);
	const AG_Rect r = KdxTitlebarBoxRect(tb, box);
	clickAt(tb, r.x + r.w / 2, r.y + r.h / 2);
}

void dragBy(int dx, int dy)
{
	const AG_Mouse *ms = AGDRIVER(agDriverSw)->mouse;
	const int x = ms->x, y = ms->y;
	button(AG_DRIVER_MOUSE_BUTTON_DOWN);
	moveTo(x + dx / 2, y + dy / 2);
	moveTo(x + dx, y + dy);
	button(AG_DRIVER_MOUSE_BUTTON_UP);
}

void press(AG_Window *window, const char *label)
{
	AG_Button *b = findButton(window, label);
	if (b == nullptr)
		AG_FatalErrorV("KDX", label);
	clickOn(b);
}

void clickRow(KdxList *list, int row)
{
	const AG_Rect r = KdxListRowRect(list, row);
	clickAt(list, r.x + 40, r.y + r.h / 2);
}

struct Step {
	const char *name;
	std::function<void()> action;
	Uint32 settleMs = 300;
};

std::vector<Step> steps(App &app, const std::string &script)
{
	FileBrowser &f = app.files;
	if (script == "browse")
		return {
		    {"start", [] {}},
		    {"select", [&f] { clickRow(f.list, 7); }},
		    {"open-button", [&f] { press(f.window, "Open"); }},
		    {"double-click", [&f] { clickRow(f.list, 1); clickRow(f.list, 1); }},
		    {"up", [&f] { press(f.window, "Up"); }},
		    {"download", [&f] { clickRow(f.list, 3); press(f.window, "Download"); }, 1500},
		    {"refresh", [&f] { press(f.window, "Refresh"); }},
		    {"up-to-root", [&f] { press(f.window, "Up"); }},
		};
	if (script == "list")
		return {
		    {"start", [] {}},
		    {"wheel-down",
		     [&f] {
			     clickRow(f.list, 2);
			     for (int i = 0; i < 4; i++)
				     button(AG_DRIVER_MOUSE_BUTTON_DOWN, AG_MOUSE_WHEELDOWN);
		     }},
		    {"key-down", [] { key(AG_KEY_DOWN); }},
		    {"page-down", [] { key(AG_KEY_PAGEDOWN); key(AG_KEY_PAGEDOWN); }},
		    {"end", [] { key(AG_KEY_END); }},
		    {"up", [] { key(AG_KEY_UP); key(AG_KEY_UP); }},
		    {"home", [] { key(AG_KEY_HOME); }},
		    {"scrollbar-drag",
		     [&f] {
			     moveTo(f.list->bar->wid.rView.x1 + 7, f.list->bar->wid.rView.y1 + 20);
			     dragBy(0, 100);
		     }},
		    {"root", [&f] { f.openPath("/"); }},
		    {"return-opens", [&f] { clickRow(f.list, 7); key(AG_KEY_RETURN, '\r'); }},
		};
	if (script == "news")
		return {
		    {"open", [&app] { press(app.toolbar.window, "News"); }},
		    {"message", [&app] { clickRow(app.news.messageList, 0); }},
		    {"other-group", [&app] { clickRow(app.news.groupList, 1); }},
		    {"key-in-messages",
		     [&app] {
			     clickRow(app.news.messageList, 0);
			     key(AG_KEY_DOWN);
		     }},
		};
	if (script == "transfers")
		return {
		    {"open", [&app] { press(app.toolbar.window, "File Transfers"); }},
		    {"running",
		     [&f] {
			     clickRow(f.list, 0);
			     key(AG_KEY_END);
			     press(f.window, "Download");
		     },
		     1500},
		    {"finished", [] {}, 9000},
		};
	if (script == "chat")
		return {
		    {"start", [&app] { app.showChat(); }},
		    {"type", [&app] { clickOn(app.chat.input); type("hello there"); }},
		    {"return-sends", [] { key(AG_KEY_RETURN, '\r'); }},
		    {"send-button",
		     [&app] {
			     clickOn(app.chat.input);
			     type("sent with the button");
			     press(app.chat.window, "Send");
		     }},
		    {"incoming", [] {}, 9000},
		    {"disconnect", [&app] { press(app.toolbar.window, "Connect..."); }},
		    {"reconnect", [&app] { press(app.toolbar.window, "Connect..."); }},
		};
	if (script == "clipboard")
		return {
		    {"type", [&app] { app.showChat(); clickOn(app.chat.input); type("one two "); }},
		    {"copy-all", [] { command(SDL_SCANCODE_A); command(SDL_SCANCODE_C); }},
		    {"paste-twice",
		     [] {
			     key(AG_KEY_END);
			     command(SDL_SCANCODE_V);
			     command(SDL_SCANCODE_V);
		     }},
		    {"cut-all", [] { command(SDL_SCANCODE_A); command(SDL_SCANCODE_X); }},
		    {"paste-cut-text", [] { command(SDL_SCANCODE_V); }},
		    {"plain-v",
		     [] {
			     sdlKey(SDL_KEYDOWN, SDL_SCANCODE_V);
			     sdlKey(SDL_KEYUP, SDL_SCANCODE_V);
		     }},
		};
	if (script == "quit")
		return {
		    {"start", [] {}},
		    {"command-q", [] { command(SDL_SCANCODE_Q); }},
		    {"still-running", [] {}},
		};
	if (script == "windows")
		return {
		    {"start", [] {}},
		    {"focus-by-body-click",
		     [&app] {
			     const AG_Rect2 &r = AGWIDGET(app.chat.window)->rView;
			     moveTo(r.x1 + 200, r.y2 - 20);
			     click();
		     }},
		    {"close-hides",
		     [&f] { clickBox(f.window, KdxTitlebar::CloseBox); }},
		    {"toolbar-shows", [&app] { press(app.toolbar.window, "File Browser"); }},
		    {"zoom", [&f] { clickBox(f.window, KdxTitlebar::ZoomBox); }},
		    {"unzoom", [&f] { clickBox(f.window, KdxTitlebar::ZoomBox); }},
		    {"resize",
		     [&f] {
			     const AG_Rect2 &r = AGWIDGET(f.window)->rView;
			     moveTo(r.x2 - 3, r.y2 - 3);
			     dragBy(120, 60);
		     }},
		    {"resize-to-least",
		     [&f] {
			     const AG_Rect2 &r = AGWIDGET(f.window)->rView;
			     moveTo(r.x2 - 1, r.y2 - 1);
			     dragBy(-600, -500);
		     }},
		    {"drag",
		     [&app] {
			     const AG_Rect2 &r = titlebar(app.chat.window)->wid.rView;
			     moveTo(r.x1 + 60, r.y1 + 9);
			     dragBy(120, -80);
		     }},
		    {"close-main-quits",
		     [&app] { clickBox(app.toolbar.window, KdxTitlebar::CloseBox); }},
		};
	return {};
}

struct Runner {
	std::vector<Step> steps;
	std::string prefix;
	std::size_t next = 0;
};

Uint32 runnerTick(AG_Timer *, AG_Event *event)
{
	Runner *r = static_cast<Runner *>(AG_PTR(1));
	if (r->next > 0) {
		char number[8];
		std::snprintf(number, sizeof(number), "%02d-", static_cast<int>(r->next));
		if (!captureScreen(r->prefix + number + r->steps[r->next - 1].name + ".png")) {
			AG_Terminate(1);
			return 0;
		}
	}
	if (r->next == r->steps.size()) {
		delete r;
		AG_Terminate(0);
		return 0;
	}
	const Step &step = r->steps[r->next++];
	step.action();
	return step.settleMs;
}

} // namespace

bool startScript(App &app)
{
	const Options &o = app.options();
	std::vector<Step> list = steps(app, o.script);
	if (list.empty()) {
		std::fprintf(stderr, "unknown script: %s\n", o.script.c_str());
		return false;
	}
	Runner *r = new Runner{std::move(list), o.shotDir + "/" + o.script + "-"};
	AG_AddTimerAuto(nullptr, 1000, runnerTick, "%p", r);
	return true;
}
