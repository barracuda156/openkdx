#include "script.hpp"

#include "app.hpp"
#include "headless.hpp"
#include "widgets/kdx_menu.hpp"
#include "widgets/kdx_text_input.hpp"
#include "widgets/kdx_titlebar.hpp"

#include <SDL.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include <sys/stat.h>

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
	AG_Mouse *ms = AGDRIVER(agDriverSw)->mouse;
	// The driver keeps the state before it hands the event on.
	const int bit = AG_MOUSE_BUTTON(which);
	const bool down = type == AG_DRIVER_MOUSE_BUTTON_DOWN;
	ms->btnState = static_cast<AG_MouseButton>(down ? ms->btnState | bit : ms->btnState & ~bit);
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

void rightClickAt(void *widget, int x, int y)
{
	const AG_Rect2 &r = AGWIDGET(widget)->rView;
	moveTo(r.x1 + x, r.y1 + y);
	button(AG_DRIVER_MOUSE_BUTTON_DOWN, AG_MOUSE_RIGHT);
	button(AG_DRIVER_MOUSE_BUTTON_UP, AG_MOUSE_RIGHT);
}

// A modifier as the driver reports it: the keyboard state first, then the key.
void modifier(enum ag_driver_event_type type, AG_KeySym sym)
{
	AG_KeyboardUpdate(AGDRIVER(agDriverSw)->kbd,
	                  type == AG_DRIVER_KEY_DOWN ? AG_KEY_PRESSED : AG_KEY_RELEASED, sym);
	AG_DriverEvent e{};
	e.type = type;
	e.key.ks = sym;
	dispatch(e);
}

void controlClickAt(void *widget, int x, int y)
{
	modifier(AG_DRIVER_KEY_DOWN, AG_KEY_LCTRL);
	clickAt(widget, x, y);
	modifier(AG_DRIVER_KEY_UP, AG_KEY_LCTRL);
}

// The empty part of a list with few rows.
void rightClickEmpty(KdxList *list)
{
	rightClickAt(list, 60, AGWIDGET(list)->h - 20);
}

void rightClickRow(KdxList *list, int row, int x = 40)
{
	const AG_Rect r = KdxListRowRect(list, row);
	rightClickAt(list, r.x + x, r.y + r.h / 2);
}

void clickMenuItem(const std::string &label)
{
	AG_Rect r;
	if (!KdxMenuItemRect(label, &r))
		AG_FatalErrorV("KDX", label.c_str());
	clickAt(KdxMenuWidget(), r.x + r.w / 2, r.y + r.h / 2);
}

void disconnectByMenu(AG_Window *toolbar)
{
	press(toolbar, "Commands");
	clickMenuItem("Disconnect");
}

// The first folder or the first file, scrolled into view.
void selectFirst(FileBrowser &f, bool folder)
{
	for (std::size_t i = 0; i < f.entries.size(); i++) {
		if (f.entries[i].isDir == folder) {
			KdxListSelect(f.list, static_cast<int>(i));
			return;
		}
	}
}

// A click on the entry with that name, scrolled into view first.
void clickEntry(FileBrowser &f, const std::string &name)
{
	for (std::size_t i = 0; i < f.entries.size(); i++) {
		if (f.entries[i].name == name) {
			KdxListScrollTo(f.list, static_cast<int>(i));
			clickRow(f.list, static_cast<int>(i));
			return;
		}
	}
	std::fprintf(stderr, "script: no entry \"%s\"\n", name.c_str());
}

// A key alone, with the modifier state the driver keeps for its events.
void keyEvent(enum ag_driver_event_type type, AG_KeySym sym)
{
	AG_KeyboardUpdate(AGDRIVER(agDriverSw)->kbd,
	                  type == AG_DRIVER_KEY_DOWN ? AG_KEY_PRESSED : AG_KEY_RELEASED, sym);
	AG_DriverEvent e{};
	e.type = type;
	e.key.ks = sym;
	dispatch(e);
}

// A right click, or a click with Control, at a point in the widget.
void contextClickAt(void *widget, int x, int y, bool control = false)
{
	const AG_Rect2 &r = AGWIDGET(widget)->rView;
	moveTo(r.x1 + x, r.y1 + y);
	if (control) {
		keyEvent(AG_DRIVER_KEY_DOWN, AG_KEY_LCTRL);
		click();
		keyEvent(AG_DRIVER_KEY_UP, AG_KEY_LCTRL);
	} else {
		button(AG_DRIVER_MOUSE_BUTTON_DOWN, AG_MOUSE_RIGHT);
		button(AG_DRIVER_MOUSE_BUTTON_UP, AG_MOUSE_RIGHT);
	}
}

void contextOnRow(KdxList *list, int row, bool control = false)
{
	KdxListScrollTo(list, row);
	const AG_Rect r = KdxListRowRect(list, row);
	contextClickAt(list, r.x + 40, r.y + r.h / 2, control);
}

void contextOnEntry(FileBrowser &f, const std::string &name, bool control = false)
{
	for (std::size_t i = 0; i < f.entries.size(); i++) {
		if (f.entries[i].name == name) {
			contextOnRow(f.list, static_cast<int>(i), control);
			return;
		}
	}
	AG_FatalErrorV("KDX", ("no entry " + name).c_str());
}

// Below the last row, in a list that does not fill its height.
void contextOnEmpty(KdxList *list)
{
	const AG_Rect r = KdxListRowRect(list, list->rowCount);
	contextClickAt(list, r.x + 40, r.y + r.h / 2);
}

void printMenu(const char *where)
{
	std::printf("menu %s:\n", where);
	if (!KdxMenuIsOpen())
		std::printf("  (none)\n");
	for (const KdxMenuItem &item : KdxMenuItems())
		std::printf("  %s%s%s\n", item.label.empty() ? "----" : item.label.c_str(),
		            item.enabled ? "" : " (disabled)", item.checked ? " (checked)" : "");
	std::fflush(stdout);
}

// As a click on the item, after which the driver applies focus changes.
void choose(const std::string &label)
{
	if (!KdxMenuChoose(label))
		AG_FatalErrorV("KDX", ("no enabled menu item " + label).c_str());
	AG_WindowProcessQueued();
}

std::string intoHere(const FileBrowser &f, const char *command, const char *tail = "")
{
	return std::string(command) + " into \"" + f.folderTitle(*f.path) + "\"" + tail;
}

std::string localFolder()
{
	const char *home = std::getenv("HOME");
	return std::string(home != nullptr ? home : ".") + "/kdx-fileops";
}

// For the chooser: a file, a hidden one, a folder and one that cannot be read.
void makeLocalFiles()
{
	const std::string dir = localFolder();
	for (const char *sub : {"", "/sub folder", "/locked"})
		mkdir((dir + sub).c_str(), 0755);
	chmod((dir + "/locked").c_str(), 0);
	for (const char *file : {"/upload-me.txt", "/.hidden"}) {
		if (std::FILE *out = std::fopen((dir + file).c_str(), "w")) {
			std::fputs("Uploaded by the fileops script.\n", out);
			std::fclose(out);
		}
	}
}

// What the test server cannot list: aliases and a drop box. Not from the network.
void showEveryKind(FileBrowser &f)
{
	kdx::DirListing listing{*f.requested, {}, ""};
	const struct {
		const char *name;
		bool isDir, isAlias;
	} kinds[] = {
	    {"folder", true, false},        {"uploads [UL]", true, false},
	    {"drop box [DB]", true, false}, {"alias to a folder", true, true},
	    {"file.txt", false, false},     {"alias to a file", false, true},
	};
	for (const auto &k : kinds) {
		kdx::DirEntry e;
		e.name = k.name;
		e.isDir = k.isDir;
		e.isAlias = k.isAlias;
		e.size = k.isDir ? 0 : 1234;
		listing.entries.push_back(e);
	}
	f.apply(listing);
}

void showAliasInfo(App &app)
{
	kdx::FileInfo info;
	info.path = {"downloads", "alias to a folder"};
	info.entry.name = "alias to a folder";
	info.entry.isDir = true;
	info.entry.isAlias = true;
	app.fileInfo.apply(info);
}

// Users in colours and with icons that kdx-cli cannot set. Not from the network.
void showEveryColour(App &app)
{
	const struct {
		const char *name;
		std::uint32_t text, background;
	} looks[] = {
	    {"white on red", 0xffffff, 0x9c1f14}, {"black on white", 0x000000, 0xffffff},
	    {"white on black", 0xffffff, 0x000000}, {"yellow on blue", 0xf7ce46, 0x1c3c9c},
	    {"no icon", 0x000000, 0xffcc00},
	};
	kdx::UserListChanged change;
	std::uint32_t id = 100;
	for (const auto &l : looks) {
		kdx::User u;
		u.id = id++;
		u.name = l.name;
		u.foreground = l.text;
		u.background = l.background;
		if (u.name != "no icon")
			for (int i = 0; i < kdx::kUserIconSide * kdx::kUserIconSide; i++)
				u.icon.push_back(((i / kdx::kUserIconSide + i) / 4) % 2 ? l.text : l.background);
		change.users.push_back(u);
	}
	app.users.apply(change);
	app.chat.apply(change);
}

void clickLocalEntry(LocalChooser &c, const std::string &name)
{
	for (std::size_t i = 0; i < c.entries.size(); i++) {
		if (c.entries[i].name == name) {
			KdxListScrollTo(c.list, static_cast<int>(i));
			clickRow(c.list, static_cast<int>(i));
			return;
		}
	}
	AG_FatalErrorV("KDX", ("no local entry " + name).c_str());
}

// The address book file without the passwords.
void printBook(const App &app, const char *when)
{
	std::printf("address book %s:\n", when);
	std::FILE *in = std::fopen(app.book().file().c_str(), "r");
	char line[512];
	while (in != nullptr && std::fgets(line, sizeof line, in) != nullptr)
		if (std::strncmp(line, "password=", 9) != 0)
			std::printf("  %s", line);
	if (in != nullptr)
		std::fclose(in);
	std::fflush(stdout);
}

void typeAddress(App &app, const std::string &address)
{
	AG_TextboxClearString(app.connectWindow.address);
	type(address.c_str());
}

// A right click on a block of the File Transfers, or a left one.
void clickBlock(KdxTransferList *list, int index, AG_MouseButton which = AG_MOUSE_LEFT)
{
	const AG_Rect r = KdxTransferListBlockRect(list, index);
	moveTo(list->wid.rView.x1 + r.x + 60, list->wid.rView.y1 + r.y + r.h / 2);
	button(AG_DRIVER_MOUSE_BUTTON_DOWN, which);
	button(AG_DRIVER_MOUSE_BUTTON_UP, which);
}

std::string homePath(const char *name)
{
	const char *home = std::getenv("HOME");
	return std::string(home != nullptr ? home : ".") + "/" + name;
}

// A file of size bytes in $HOME, made sparse.
std::string scratchFile(const char *name, long size)
{
	const std::string path = homePath(name);
	if (std::FILE *out = std::fopen(path.c_str(), "wb")) {
		std::fseek(out, size - 1, SEEK_SET);
		std::fputc(0, out);
		std::fclose(out);
	}
	return path;
}

void openPrivateMessageTo(App &app, const std::string &name)
{
	for (const kdx::User &u : app.users.rows.shown) {
		if (u.name == name) {
			app.openPrivateMessage(u);
			return;
		}
	}
	AG_FatalErrorV("KDX", ("no user " + name).c_str());
}

void mustBeShown(AG_Window *window, bool shown, const char *what)
{
	if ((window->visible != 0) != shown)
		AG_FatalErrorV("KDX", (std::string(what) + ": the window is " +
		                       (shown ? "not shown" : "still shown")).c_str());
}

void mustBeText(const std::string &text, const std::string &wanted, const char *what)
{
	if (text != wanted)
		AG_FatalErrorV("KDX", (std::string(what) + ": \"" + text + "\" instead of \"" +
		                       wanted + "\"").c_str());
}

struct Step {
	const char *name;
	std::function<void()> action;
	Uint32 settleMs = 300;
};

// A login to the test server takes about a second on the G5.
constexpr Uint32 kLogin = 3000;

// The input script: a KdxTextInput in a window of its own, a label with what
// the last Return carried, and a textbox to copy to and from.
struct InputScene {
	AG_Window *window = nullptr;
	KdxTextInput *input = nullptr;
	AG_Label *label = nullptr;
	AG_Textbox *textbox = nullptr;
	std::string returned;
	int returns = 0;
	int layouts = 0, renders = 0; // as inputRemember() found them
	int number = 0, x = 0;        // whatever a later step compares with
};

void inputCheck(bool ok, const std::string &what)
{
	if (ok)
		return;
	std::fprintf(stderr, "input: %s\n", what.c_str());
	std::fflush(stderr);
	AG_FatalErrorF("input: %s", what.c_str());
}

int inputLength(const std::string &utf8)
{
	int n = 0;
	for (const char c : utf8)
		n += (static_cast<unsigned char>(c) & 0xc0) != 0x80;
	return n;
}

// The text, the caret, the selection, and the caret's line in view unless the
// step scrolled it away.
void inputExpect(const InputScene &s, const char *step, const std::string &text, int caret,
                 int from, int to, bool shown = true)
{
	const std::string got = KdxTextInputText(s.input);
	const int at = KdxTextInputCaret(s.input);
	int a = 0, b = 0;
	KdxTextInputSelection(s.input, &a, &b);
	const std::string where = std::string(step) + ": ";
	inputCheck(got == text, where + "text \"" + got + "\", expected \"" + text + "\"");
	inputCheck(at == caret,
	           where + "caret " + std::to_string(at) + ", expected " + std::to_string(caret));
	inputCheck(a == from && b == to, where + "selection " + std::to_string(a) + "-" +
	                                     std::to_string(b) + ", expected " +
	                                     std::to_string(from) + "-" + std::to_string(to));
	const AG_Rect r = KdxTextInputCaretRect(s.input);
	inputCheck(!shown || (r.y >= 0 && r.y + r.h <= AGWIDGET(s.input)->h),
	           where + "the caret's line is not shown");
	std::printf("input %s: caret %d, selection %d-%d, %d lines from %d, %s, \"%s\"\n", step, at,
	            a, b, s.input->lineCount, s.input->offset,
	            s.input->barShown ? "scrollbar" : "no scrollbar",
	            got.size() > 200 ? (got.substr(0, 60) + "...").c_str() : got.c_str());
	std::fflush(stdout);
}

// The line the caret is drawn on.
int inputCaretLine(const InputScene &s)
{
	const AG_Rect caret = KdxTextInputCaretRect(s.input);
	for (int line = 0; line < s.input->lineCount; line++)
		if (KdxTextInputCharRect(s.input, KdxTextInputLineStart(s.input, line)).y == caret.y)
			return line;
	return -1;
}

void inputExpectLine(const InputScene &s, const char *step, int line)
{
	const int got = inputCaretLine(s);
	inputCheck(got == line, std::string(step) + ": caret on line " + std::to_string(got) +
	                            ", expected " + std::to_string(line));
}

// The caret's x against s.x, within one character.
void inputExpectColumn(const InputScene &s, const char *step)
{
	const int dx = KdxTextInputCaretRect(s.input).x - s.x;
	inputCheck(std::abs(dx) <= KdxTextInputCharRect(s.input, 0).w,
	           std::string(step) + ": caret moved sideways by " + std::to_string(dx));
}

void inputRemember(InputScene &s)
{
	KdxTextInputCounts(s.input, &s.layouts, &s.renders);
}

// Layouts and rendered lines since inputRemember(); -1 is not checked.
void inputExpectCounts(const InputScene &s, const char *step, int layouts, int renders)
{
	int l = 0, r = 0;
	KdxTextInputCounts(s.input, &l, &r);
	l -= s.layouts;
	r -= s.renders;
	std::printf("input %s: %d layouts, %d lines rendered\n", step, l, r);
	std::fflush(stdout);
	inputCheck(layouts < 0 || l == layouts, std::string(step) + ": " + std::to_string(l) +
	                                            " layouts, expected " + std::to_string(layouts));
	inputCheck(renders < 0 || r == renders, std::string(step) + ": " + std::to_string(r) +
	                                            " lines rendered, expected " +
	                                            std::to_string(renders));
}

void inputWith(AG_KeySym mod, AG_KeySym sym, Uint32 ch = 0)
{
	modifier(AG_DRIVER_KEY_DOWN, mod);
	key(sym, ch);
	modifier(AG_DRIVER_KEY_UP, mod);
}

// The modifier of AG_Editable's clipboard keys.
#ifdef __APPLE__
constexpr AG_KeySym inputCommandKey = AG_KEY_LMETA;
#else
constexpr AG_KeySym inputCommandKey = AG_KEY_LCTRL;
#endif

void inputCommand(AG_KeySym sym)
{
	inputWith(inputCommandKey, sym, static_cast<Uint32>(sym));
}

void inputKeys(AG_KeySym sym, int times, bool shift = false)
{
	for (int i = 0; i < times; i++) {
		if (shift)
			inputWith(AG_KEY_LSHIFT, sym);
		else
			key(sym);
	}
}

// Characters outside ASCII come without a key symbol, as Cocoa sends them.
void inputType(const std::string &utf8)
{
	for (std::size_t i = 0; i < utf8.size();) {
		const unsigned char b = static_cast<unsigned char>(utf8[i]);
		const int more = b < 0x80 ? 0 : b < 0xe0 ? 1 : b < 0xf0 ? 2 : 3;
		Uint32 c = more == 0 ? b : b & (0x3f >> more);
		for (int k = 1; k <= more; k++)
			c = c << 6 | (static_cast<unsigned char>(utf8[i + k]) & 0x3f);
		i += 1 + more;
		key(c < 0x80 ? static_cast<AG_KeySym>(c) : AG_KEY_NONE, c);
	}
}

void inputKeyEvent(enum ag_driver_event_type type, AG_KeySym sym, Uint32 ch)
{
	AG_DriverEvent e{};
	e.type = type;
	e.key.ks = sym;
	e.key.ucs = ch;
	dispatch(e);
}

// Just right of the character's left edge.
void inputClickChar(const InputScene &s, int index, bool shift = false)
{
	const AG_Rect r = KdxTextInputCharRect(s.input, index);
	if (shift)
		modifier(AG_DRIVER_KEY_DOWN, AG_KEY_LSHIFT);
	clickAt(s.input, r.x + 1, r.y + r.h / 2);
	if (shift)
		modifier(AG_DRIVER_KEY_UP, AG_KEY_LSHIFT);
}

void inputPointAtChar(const InputScene &s, int index, int *x, int *y)
{
	const AG_Rect r = KdxTextInputCharRect(s.input, index);
	*x = s.input->wid.rView.x1 + r.x + 1;
	*y = s.input->wid.rView.y1 + r.y + r.h / 2;
}

void inputResize(const InputScene &s, int dx)
{
	const AG_Rect2 &r = AGWIDGET(s.window)->rView;
	moveTo(r.x2 - 3, r.y2 - 3);
	dragBy(dx, 0);
}

// The run of letters and digits, of other ASCII or of spaces around index, as
// a double click selects it.
void inputWordAround(const std::string &ascii, int index, int *from, int *to)
{
	const auto kind = [](char c) {
		if (c == ' ')
			return 0;
		const bool word = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
		                  (c >= '0' && c <= '9') || c == '_';
		return word ? 2 : 1;
	};
	const int n = static_cast<int>(ascii.size()), k = kind(ascii[index]);
	for (*from = index; *from > 0 && kind(ascii[*from - 1]) == k;)
		--*from;
	for (*to = index + 1; *to < n && kind(ascii[*to]) == k;)
		++*to;
}

std::string inputShort(const std::string &text)
{
	std::size_t end = 0;
	for (int chars = 0; end < text.size(); end++)
		if ((static_cast<unsigned char>(text[end]) & 0xc0) != 0x80 && chars++ == 32)
			break;
	return end < text.size() ? text.substr(0, end) + "..." : text;
}

void inputOpen(InputScene &s)
{
	auto [window, body] = makeWindow("Input");
	s.window = window;
	s.input = KdxTextInputNew(body, 3);
	s.label = makeFormLabel(body, "No Return yet");
	s.textbox = makeTextbox(body, AG_TEXTBOX_HFILL);
	AG_SetEvent(s.input, "input-return", [](AG_Event *event) {
		InputScene *scene = static_cast<InputScene *>(AG_PTR(1));
		scene->returned = KdxTextInputText(scene->input);
		scene->returns++;
		setLabel(scene->label, "Return: " + inputShort(scene->returned));
		KdxTextInputSetText(scene->input, "");
	}, "%p", &s);
	placeWindow(window, 420, 160, 346, -1);
	showAndFocus(window);
}

std::vector<Step> inputSteps()
{
	InputScene *s = new InputScene;
	const std::string sentence = "The quick brown fox jumps over the lazy dog, then it runs across "
	                             "the wide green field to the old mill";
	const std::string full = sentence + ".";
	const std::string more = " It rests there until the evening, when the stars come out.";
	const std::string alphabet = "abcdefghijklmnopqrstuvwxyz";
	const std::string word = alphabet + alphabet + alphabet;
	const std::string cyrillic =
	    "Съешь же ещё этих мягких французских булок, да выпей же чаю. Ёлка!";
	const auto n = [](const std::string &text) { return inputLength(text); };
	const auto lineStart = [s](int line) { return KdxTextInputLineStart(s->input, line); };
	return {
	    {"opened", [s] { inputOpen(*s); }},
	    {"click-focuses",
	     [s] {
		     clickOn(s->input);
		     inputExpect(*s, "click-focuses", "", 0, 0, 0);
		     inputCheck(AG_WidgetIsFocused(s->input) && s->input->lineCount == 1 &&
		                    !s->input->barShown,
		                "click-focuses: not focused, or lines or a scrollbar in an empty field");
	     }},
	    {"three-lines",
	     [s, sentence, n, lineStart] {
		     inputRemember(*s);
		     inputType(sentence);
		     inputExpect(*s, "three-lines", sentence, n(sentence), n(sentence), n(sentence));
		     inputCheck(s->input->lineCount == 3 && !s->input->barShown && s->input->offset == 0,
		                "three-lines: not three lines without a scrollbar");
		     for (int line = 1; line < 3; line++)
			     inputCheck(sentence[lineStart(line) - 1] == ' ',
			                "three-lines: a line not broken at a space");
		     inputExpectCounts(*s, "three-lines", n(sentence), -1);
	     }},
	    {"one-key-one-render",
	     [s, full, n] {
		     inputExpectCounts(*s, "three-lines drawn", -1, 3);
		     inputRemember(*s);
		     key(static_cast<AG_KeySym>('.'), '.');
		     inputExpect(*s, "one-key-one-render", full, n(full), n(full), n(full));
		     inputCheck(s->input->lineCount == 3, "one-key-one-render: the line count changed");
	     }},
	    {"more-than-rows",
	     [s, full, more, n] {
		     inputExpectCounts(*s, "one-key-one-render drawn", 1, 1);
		     inputRemember(*s);
		     inputType(more);
		     const std::string text = full + more;
		     inputExpect(*s, "more-than-rows", text, n(text), n(text), n(text));
		     inputCheck(s->input->lineCount > 3 && s->input->barShown &&
		                    s->input->offset == s->input->lineCount - s->input->visibleLines,
		                "more-than-rows: no scrollbar or not scrolled to the end");
		     // Twice for the key that brought the scrollbar.
		     inputExpectCounts(*s, "more-than-rows", n(more) + 1, -1);
	     }},
	    {"wheel-up",
	     [s, full, more, n] {
		     const AG_Rect2 &r = s->input->wid.rView;
		     moveTo(r.x1 + 40, r.y1 + 20);
		     s->number = s->input->offset;
		     button(AG_DRIVER_MOUSE_BUTTON_DOWN, AG_MOUSE_WHEELUP);
		     const std::string text = full + more;
		     inputExpect(*s, "wheel-up", text, n(text), n(text), n(text), false);
		     inputCheck(s->input->offset == std::max(0, s->number - 3),
		                "wheel-up: did not scroll up by three lines");
	     }},
	    {"right-shows-caret",
	     [s, full, more, n] {
		     key(AG_KEY_RIGHT);
		     const std::string text = full + more;
		     inputExpect(*s, "right-shows-caret", text, n(text), n(text), n(text));
		     inputCheck(s->input->offset == s->input->lineCount - s->input->visibleLines,
		                "right-shows-caret: not scrolled back to the caret");
	     }},
	    {"scrollbar-arrow",
	     [s, full, more, n] {
		     const AG_Rect2 &r = s->input->bar->wid.rView;
		     s->number = s->input->offset;
		     moveTo(r.x1 + 7, r.y1 + 7);
		     click();
		     const std::string text = full + more;
		     inputExpect(*s, "scrollbar-arrow", text, n(text), n(text), n(text), false);
		     inputCheck(s->input->offset == s->number - 1,
		                "scrollbar-arrow: did not scroll up by one line");
	     }},
	    {"word-too-wide",
	     [s, word, n, lineStart] {
		     inputCommand(AG_KEY_A);
		     key(AG_KEY_BACKSPACE);
		     inputExpect(*s, "emptied", "", 0, 0, 0);
		     const std::string text = word + " and short words after it";
		     inputType(text);
		     inputExpect(*s, "word-too-wide", text, n(text), n(text), n(text));
		     const int start = lineStart(1);
		     inputCheck(s->input->lineCount >= 2 && start < n(word) && text[start - 1] != ' ',
		                "word-too-wide: the word is not broken at the edge");
	     }},
	    {"cyrillic",
	     [s, cyrillic, n] {
		     inputCommand(AG_KEY_A);
		     inputType(cyrillic);
		     inputExpect(*s, "cyrillic", cyrillic, n(cyrillic), n(cyrillic), n(cyrillic));
	     }},
	    {"set-text",
	     [s, full, n] {
		     KdxTextInputSetText(s->input, "The quick brown fox\r\njumps over\tthe lazy dog, "
		                                   "then it runs across the wide green field to the "
		                                   "old mill.");
		     inputExpect(*s, "set-text", full, n(full), n(full), n(full));
		     inputCheck(s->input->lineCount == 3, "set-text: not three lines");
	     }},
	    {"left",
	     [s, full, n] {
		     inputKeys(AG_KEY_LEFT, 3);
		     inputExpect(*s, "left", full, n(full) - 3, n(full) - 3, n(full) - 3);
		     inputExpectLine(*s, "left", 2);
		     s->x = KdxTextInputCaretRect(s->input).x;
	     }},
	    {"up",
	     [s, full, lineStart] {
		     key(AG_KEY_UP);
		     const int caret = KdxTextInputCaret(s->input);
		     inputExpect(*s, "up", full, caret, caret, caret);
		     inputExpectLine(*s, "up", 1);
		     inputCheck(caret >= lineStart(1) && caret <= lineStart(2), "up: not in line 1");
		     inputExpectColumn(*s, "up");
	     }},
	    {"up-again",
	     [s, full] {
		     key(AG_KEY_UP);
		     const int caret = KdxTextInputCaret(s->input);
		     inputExpect(*s, "up-again", full, caret, caret, caret);
		     inputExpectLine(*s, "up-again", 0);
		     inputExpectColumn(*s, "up-again");
	     }},
	    {"up-in-first-line",
	     [s, full] {
		     key(AG_KEY_UP);
		     inputExpect(*s, "up-in-first-line", full, 0, 0, 0);
	     }},
	    {"end",
	     [s, full, lineStart] {
		     key(AG_KEY_END);
		     const int end = lineStart(1);
		     inputExpect(*s, "end", full, end, end, end);
		     inputExpectLine(*s, "end", 0);
		     inputCheck(KdxTextInputCaretRect(s->input).x >
		                    KdxTextInputCharRect(s->input, end - 1).x,
		                "end: the caret is not after the line's last character");
	     }},
	    {"down",
	     [s, full, lineStart] {
		     key(AG_KEY_DOWN);
		     const int caret = KdxTextInputCaret(s->input);
		     inputExpect(*s, "down", full, caret, caret, caret);
		     inputExpectLine(*s, "down", 1);
		     inputCheck(caret >= lineStart(1) && caret <= lineStart(2), "down: not in line 1");
	     }},
	    {"home",
	     [s, full, lineStart] {
		     key(AG_KEY_HOME);
		     const int start = lineStart(1);
		     inputExpect(*s, "home", full, start, start, start);
		     inputExpectLine(*s, "home", 1);
	     }},
	    {"right",
	     [s, full, lineStart] {
		     inputKeys(AG_KEY_RIGHT, 2);
		     const int caret = lineStart(1) + 2;
		     inputExpect(*s, "right", full, caret, caret, caret);
		     s->x = KdxTextInputCaretRect(s->input).x;
	     }},
	    {"down-to-last-line",
	     [s, full, lineStart] {
		     key(AG_KEY_DOWN);
		     const int caret = KdxTextInputCaret(s->input);
		     inputExpect(*s, "down-to-last-line", full, caret, caret, caret);
		     inputExpectLine(*s, "down-to-last-line", 2);
		     inputCheck(caret >= lineStart(2), "down-to-last-line: not in line 2");
		     inputExpectColumn(*s, "down-to-last-line");
	     }},
	    {"down-in-last-line",
	     [s, full, n] {
		     key(AG_KEY_DOWN);
		     inputExpect(*s, "down-in-last-line", full, n(full), n(full), n(full));
	     }},
	    {"right-at-end",
	     [s, full, n] {
		     inputRemember(*s);
		     key(AG_KEY_RIGHT);
		     inputExpect(*s, "right-at-end", full, n(full), n(full), n(full));
		     inputExpectCounts(*s, "right-at-end", 0, -1);
	     }},
	    {"shift-left",
	     [s, full, n] {
		     inputExpectCounts(*s, "caret moves drawn", 0, 0);
		     inputKeys(AG_KEY_LEFT, 4, true);
		     inputExpect(*s, "shift-left", full, n(full) - 4, n(full) - 4, n(full));
	     }},
	    {"shift-up",
	     [s, full, n] {
		     inputWith(AG_KEY_LSHIFT, AG_KEY_UP);
		     const int caret = KdxTextInputCaret(s->input);
		     inputExpect(*s, "shift-up", full, caret, caret, n(full));
		     inputExpectLine(*s, "shift-up", 1);
	     }},
	    {"shift-home",
	     [s, full, n, lineStart] {
		     inputWith(AG_KEY_LSHIFT, AG_KEY_HOME);
		     inputExpect(*s, "shift-home", full, lineStart(1), lineStart(1), n(full));
	     }},
	    {"left-collapses",
	     [s, full, lineStart] {
		     key(AG_KEY_LEFT);
		     const int start = lineStart(1);
		     inputExpect(*s, "left-collapses", full, start, start, start);
	     }},
	    {"shift-end",
	     [s, full, lineStart] {
		     inputWith(AG_KEY_LSHIFT, AG_KEY_END);
		     inputExpect(*s, "shift-end", full, lineStart(2), lineStart(1), lineStart(2));
		     inputExpectLine(*s, "shift-end", 1);
	     }},
	    {"click-places",
	     [s, full] {
		     inputClickChar(*s, 10);
		     inputExpect(*s, "click-places", full, 10, 10, 10);
	     }},
	    {"drag-selects",
	     [s, full, lineStart] {
		     const int to = lineStart(1) + 6;
		     int x1, y1, x2, y2;
		     inputPointAtChar(*s, 4, &x1, &y1);
		     inputPointAtChar(*s, to, &x2, &y2);
		     moveTo(x1, y1);
		     dragBy(x2 - x1, y2 - y1);
		     inputExpect(*s, "drag-selects", full, to, 4, to);
	     }},
	    {"double-click-word",
	     [s, full, lineStart] {
		     const int at = lineStart(1) + 1;
		     int from, to;
		     inputWordAround(full, at, &from, &to);
		     inputClickChar(*s, at);
		     inputClickChar(*s, at);
		     inputExpect(*s, "double-click-word", full, to, from, to);
		     s->number = to;
	     }},
	    {"shift-click-extends",
	     [s, full] {
		     inputClickChar(*s, 2, true);
		     inputExpect(*s, "shift-click-extends", full, 2, 2, s->number);
	     }},
	    {"select-all",
	     [s, full, n] {
		     inputCommand(AG_KEY_A);
		     inputExpect(*s, "select-all", full, n(full), 0, n(full));
	     }},
	    {"copied-to-textbox",
	     [s, full] {
		     inputCommand(AG_KEY_C);
		     clickOn(s->textbox);
		     inputCommand(AG_KEY_A);
		     inputCommand(AG_KEY_V);
		     inputCheck(textOf(s->textbox) == full,
		                "copied-to-textbox: the textbox has \"" + textOf(s->textbox) + "\"");
		     inputCheck(!AG_WidgetIsFocused(s->input),
		                "copied-to-textbox: the input has the focus");
	     }},
	    {"copied-from-textbox",
	     [s] {
		     const std::string text = "pasted from the textbox";
		     inputCommand(AG_KEY_A);
		     inputType(text);
		     inputCommand(AG_KEY_A);
		     inputCommand(AG_KEY_C);
		     clickOn(s->input);
		     inputCommand(AG_KEY_A);
		     inputCommand(AG_KEY_V);
		     inputExpect(*s, "copied-from-textbox", text, 23, 23, 23);
	     }},
	    {"cut-word",
	     [s] {
		     inputClickChar(*s, 2);
		     inputClickChar(*s, 2);
		     inputExpect(*s, "word-selected", "pasted from the textbox", 6, 0, 6);
		     inputCommand(AG_KEY_X);
		     inputExpect(*s, "cut-word", " from the textbox", 0, 0, 0);
	     }},
	    {"paste-at-end",
	     [s] {
		     key(AG_KEY_END);
		     inputCommand(AG_KEY_V);
		     inputExpect(*s, "paste-at-end", " from the textboxpasted", 23, 23, 23);
	     }},
	    // Command through SDL and our renaming of the key, handled after this step.
	    {"paste-through-sdl", [] { command(SDL_SCANCODE_V); }},
	    {"backspace-at-end",
	     [s] {
		     inputExpect(*s, "paste-through-sdl", " from the textboxpastedpasted", 29, 29, 29);
		     key(AG_KEY_BACKSPACE);
		     inputExpect(*s, "backspace-at-end", " from the textboxpastedpaste", 28, 28, 28);
	     }},
	    {"delete-at-end",
	     [s] {
		     key(AG_KEY_DELETE);
		     inputExpect(*s, "delete-at-end", " from the textboxpastedpaste", 28, 28, 28);
	     }},
	    {"backspace-at-start",
	     [s] {
		     key(AG_KEY_HOME);
		     key(AG_KEY_BACKSPACE);
		     inputExpect(*s, "backspace-at-start", " from the textboxpastedpaste", 0, 0, 0);
	     }},
	    {"delete-at-start",
	     [s] {
		     key(AG_KEY_DELETE);
		     inputExpect(*s, "delete-at-start", "from the textboxpastedpaste", 0, 0, 0);
	     }},
	    {"type-over-selection",
	     [s] {
		     inputKeys(AG_KEY_RIGHT, 5);
		     inputKeys(AG_KEY_RIGHT, 3, true);
		     inputExpect(*s, "the-selected", "from the textboxpastedpaste", 8, 5, 8);
		     inputType("a");
		     inputExpect(*s, "type-over-selection", "from a textboxpastedpaste", 6, 6, 6);
	     }},
	    {"narrower",
	     [s, full, n] {
		     KdxTextInputSetText(s->input, full);
		     s->number = s->input->lineCount;
		     s->x = s->input->wid.w;
		     inputResize(*s, -90);
		     inputExpect(*s, "narrower", full, n(full), n(full), n(full));
		     inputCheck(s->input->wid.w < s->x && s->input->lineCount > s->number,
		                "narrower: " + std::to_string(s->input->wid.w) + " pixels, " +
		                    std::to_string(s->input->lineCount) + " lines");
		     s->number = s->input->lineCount;
		     s->x = s->input->wid.w;
	     }},
	    {"wider",
	     [s, full, n] {
		     inputResize(*s, 250);
		     inputExpect(*s, "wider", full, n(full), n(full), n(full));
		     inputCheck(s->input->wid.w > s->x && s->input->lineCount < s->number &&
		                    s->input->barShown == (s->input->lineCount > s->input->visibleLines),
		                "wider: " + std::to_string(s->input->wid.w) + " pixels, " +
		                    std::to_string(s->input->lineCount) + " lines");
	     }},
	    {"return-posts",
	     [s, full] {
		     clickOn(s->input);
		     key(AG_KEY_RETURN, '\r');
		     inputCheck(s->returns == 1 && s->returned == full,
		                "return-posts: \"" + s->returned + "\", " + std::to_string(s->returns));
		     inputExpect(*s, "return-posts", "", 0, 0, 0);
	     }},
	    {"keypad-enter",
	     [s] {
		     inputType("second message");
		     key(AG_KEY_KP_ENTER, '\r');
		     inputCheck(s->returns == 2 && s->returned == "second message",
		                "keypad-enter: \"" + s->returned + "\", " + std::to_string(s->returns));
		     inputExpect(*s, "keypad-enter", "", 0, 0, 0);
	     }},
	    {"command-return-ignored",
	     [s] {
		     inputType("x");
		     inputWith(inputCommandKey, AG_KEY_RETURN, '\r');
		     inputCheck(s->returns == 2, "command-return-ignored: reported");
		     inputExpect(*s, "command-return-ignored", "x", 1, 1, 1);
	     }},
	    {"tab-escape-ignored",
	     [s] {
		     key(AG_KEY_TAB, '\t');
		     key(AG_KEY_ESCAPE, 0x1b);
		     inputExpect(*s, "tab-escape-ignored", "x", 1, 1, 1);
		     inputCheck(s->window->visible, "tab-escape-ignored: the window closed");
	     }},
	    {"focus-textbox",
	     [s] {
		     clickOn(s->textbox);
		     inputCheck(!AG_WidgetIsFocused(s->input), "focus-textbox: the input has the focus");
		     inputExpect(*s, "focus-textbox", "x", 1, 1, 1);
	     }},
	    {"focus-back",
	     [s] {
		     clickOn(s->input);
		     inputCheck(AG_WidgetIsFocused(s->input), "focus-back: the input has no focus");
		     inputExpect(*s, "focus-back", "x", 1, 1, 1);
	     }},
	    {"repeat-held", [] { inputKeyEvent(AG_DRIVER_KEY_DOWN, AG_KEY_Z, 'z'); }, 800},
	    {"repeat-released",
	     [s] {
		     s->number = inputLength(KdxTextInputText(s->input));
		     inputKeyEvent(AG_DRIVER_KEY_UP, AG_KEY_Z, 'z');
		     std::printf("input repeat-released: %d characters\n", s->number);
		     std::fflush(stdout);
		     inputCheck(s->number >= 4, "repeat-released: the key did not repeat");
	     }},
	    {"repeat-stopped",
	     [s] {
		     const int now = inputLength(KdxTextInputText(s->input));
		     inputCheck(now == s->number, "repeat-stopped: still repeating, " +
		                                      std::to_string(now) + " characters");
	     }},
	    {"thousands",
	     [s, full] {
		     std::string text;
		     while (text.size() < 3000)
			     text += full + " ";
		     text.resize(3000);
		     KdxTextInputSetText(s->input, text);
		     inputExpect(*s, "thousands-set", text, 3000, 3000, 3000);
		     inputKeys(AG_KEY_UP, s->input->lineCount / 2);
		     const int caret = KdxTextInputCaret(s->input);
		     inputRemember(*s);
		     const Uint32 start = AG_GetTicks();
		     inputType(std::string(40, 'k'));
		     const Uint32 took = AG_GetTicks() - start;
		     std::printf("input thousands: 40 keys in %u ms in %d lines\n",
		                 static_cast<unsigned>(took), s->input->lineCount);
		     inputExpect(*s, "thousands", text.substr(0, caret) + std::string(40, 'k') +
		                                      text.substr(caret),
		                 caret + 40, caret + 40, caret + 40);
		     inputExpectCounts(*s, "thousands", 40, -1);
	     }},
	    {"thousands-drawn",
	     [s] {
		     int layouts = 0, renders = 0;
		     KdxTextInputCounts(s->input, &layouts, &renders);
		     inputExpectCounts(*s, "thousands drawn", 40, -1);
		     inputCheck(renders - s->renders <= s->input->visibleLines,
		                "thousands-drawn: lines out of view were rendered");
	     }},
	    {"closed",
	     [s] {
		     clickBox(s->window, KdxTitlebar::CloseBox);
		     inputCheck(!s->window->visible, "closed: still visible");
	     }},
	};
}

std::vector<Step> steps(App &app, const std::string &script)
{
	FileBrowser &f = app.files;
	AG_Window *toolbar = app.toolbar.window;
	const std::string address = app.options().scriptAddress;
	if (script == "browse")
		return {
		    {"start", [] {}, kLogin},
		    {"select", [&f] { clickEntry(f, "downloads"); }},
		    {"return-opens", [] { key(AG_KEY_RETURN, '\r'); }},
		    {"double-click", [&f] { clickEntry(f, "mac"); clickEntry(f, "mac"); }},
		    {"parent", [&f] { press(f.window, "Parent"); }},
		    {"download", [&f] { clickEntry(f, "index.html"); press(f.window, "Download"); }, 1500},
		    {"refresh", [&f] { press(f.window, "Refresh"); }},
		    {"parent-to-root", [&f] { press(f.window, "Parent"); }},
		    {"cyrillic", [&f] { clickEntry(f, "hotline and kdx archive"); key(AG_KEY_RETURN, '\r'); }},
		};
	// With an account that may change files: --login admin on the test server.
	if (script == "fileops")
		return {
		    {"start", [] { makeLocalFiles(); }, kLogin},
		    {"menu-on-file", [&f] { contextOnEntry(f, "readme.txt"); }},
		    {"create-prompt",
		     [&f] {
			     contextOnEmpty(f.list);
			     printMenu("on the empty area");
			     choose("Create Folder...");
			     type("fileops test");
		     }},
		    {"created", [] { key(AG_KEY_RETURN, '\r'); }, 1000},
		    {"refused",
		     [&f] {
			     contextOnEmpty(f.list);
			     choose("Create Folder...");
			     type("downloads");
			     key(AG_KEY_RETURN, '\r');
		     },
		     1000},
		    {"rename-prompt",
		     [&f] {
			     key(AG_KEY_ESCAPE);
			     contextOnEntry(f, "fileops test", true);
			     printMenu("on a folder, with Control");
			     choose("Rename...");
		     }},
		    {"rename-typed", [] { type("fileops renamed"); }},
		    {"renamed", [&app] { press(app.prompt.window, "Rename"); }, 1000},
		    {"upload-folder",
		     [&f] {
			     contextOnEmpty(f.list);
			     choose("Create Folder...");
			     type("--- Uploads --- [UL]");
			     key(AG_KEY_RETURN, '\r');
		     },
		     1000},
		    {"upload-folder-prompt",
		     [&f] {
			     contextOnEntry(f, "--- Uploads --- [UL]");
			     choose("Rename...");
		     }},
		    {"upload-folder-renamed",
		     [] {
			     type("Incoming");
			     key(AG_KEY_RETURN, '\r');
		     },
		     1000},
		    {"chooser",
		     [&f] {
			     contextOnEmpty(f.list);
			     choose(intoHere(f, "Upload", "..."));
		     }},
		    {"chooser-folder",
		     [&app] {
			     clickLocalEntry(app.localChooser, "kdx-fileops");
			     clickLocalEntry(app.localChooser, "kdx-fileops");
		     }},
		    {"chooser-unreadable",
		     [&app] {
			     clickLocalEntry(app.localChooser, "locked");
			     clickLocalEntry(app.localChooser, "locked");
		     }},
		    {"uploaded",
		     [&app] {
			     key(AG_KEY_ESCAPE);
			     clickLocalEntry(app.localChooser, "upload-me.txt");
			     press(app.localChooser.window, "Upload");
		     },
		     2000},
		    {"marked",
		     [&f] {
			     contextOnEntry(f, "upload-me.txt");
			     printMenu("on a file");
			     choose("Select for Move/Alias");
			     contextOnEmpty(f.list);
			     printMenu("on the empty area of the same folder");
			     KdxMenuClose();
		     }},
		    {"folder-opened",
		     [&f] {
			     clickEntry(f, "fileops renamed");
			     clickEntry(f, "fileops renamed");
		     },
		     1000},
		    {"moved",
		     [&f] {
			     contextOnEmpty(f.list);
			     printMenu("on the empty area of another folder");
			     choose(intoHere(f, "Move"));
		     },
		     1000},
		    {"parent",
		     [&f] {
			     contextOnEntry(f, "upload-me.txt");
			     choose("Select for Move/Alias");
			     press(f.window, "Parent");
		     },
		     1000},
		    {"alias-made",
		     [&f] {
			     contextOnEmpty(f.list);
			     choose(intoHere(f, "Alias"));
		     },
		     1000},
		    {"info",
		     [&f] {
			     contextOnEntry(f, "upload-me.txt");
			     choose("Get Info");
		     },
		     1000},
		    {"info-renamed",
		     [&app] {
			     AG_TextboxClearString(app.fileInfo.name);
			     type("alias of upload");
			     press(app.fileInfo.window, "Save");
		     },
		     1000},
		    {"every-kind", [&f] { showEveryKind(f); }},
		    {"alias-info", [&app] { showAliasInfo(app); }},
		    {"refreshed",
		     [&f] {
			     key(AG_KEY_ESCAPE);
			     press(f.window, "Refresh");
		     },
		     1000},
		    {"listing-failed", [&f] { f.openPath({"no such folder"}); }, 1000},
		    {"name-pasted",
		     [&app, &f] {
			     key(AG_KEY_ESCAPE);
			     contextOnEntry(f, "readme.txt");
			     choose("Copy Name To Clipboard");
			     app.showChat();
			     clickOn(app.chat.input);
			     command(SDL_SCANCODE_V);
		     }},
		    {"double-click-downloads",
		     [&app, &f] {
			     KdxTextInputSetText(app.chat.input, "");
			     app.showTransfers();
			     app.showFileBrowser();
			     clickEntry(f, "readme.txt");
			     clickEntry(f, "readme.txt");
		     },
		     1500},
		    {"downloads",
		     [&f] {
			     clickEntry(f, "downloads");
			     clickEntry(f, "downloads");
		     },
		     1000},
		    {"mac",
		     [&f] {
			     clickEntry(f, "mac");
			     clickEntry(f, "mac");
		     },
		     1000},
		    {"path-chosen",
		     [&f] {
			     clickOn(f.pathPopup);
			     printMenu("of the path");
			     choose("downloads");
		     },
		     1000},
		    {"root", [&f] { press(f.window, "Parent"); }, 1000},
		    {"delete-asks",
		     [&f] {
			     contextOnEntry(f, "alias of upload");
			     printMenu("on an alias");
			     choose("Delete");
		     }},
		    {"delete-cancelled", [&app] { press(app.confirm.window, "Cancel"); }, 1000},
		    {"deleted",
		     [&f] {
			     contextOnEntry(f, "alias of upload");
			     choose("Delete");
			     key(AG_KEY_RETURN, '\r');
		     },
		     1000},
		    {"folder-asks",
		     [&f] {
			     contextOnEntry(f, "fileops renamed");
			     choose("Delete");
		     }},
		    {"folder-deleted", [] { key(AG_KEY_RETURN, '\r'); }, 1000},
		    {"upload-folder-deleted",
		     [&f] {
			     contextOnEntry(f, "Incoming [UL]");
			     choose("Delete");
			     key(AG_KEY_RETURN, '\r');
			     chmod((localFolder() + "/locked").c_str(), 0755);
		     },
		     1000},
		};
	// With a second user online.
	if (script == "users")
		return {
		    {"start", [&app] { app.showUserList(); }, kLogin},
		    {"select",
		     [&app] {
			     for (const kdx::User &u : app.users.rows.shown)
				     std::printf("user %u \"%s\" text %06x background %06x icon %zu pixels\n",
				                 static_cast<unsigned>(u.id), u.name.c_str(),
				                 static_cast<unsigned>(u.foreground),
				                 static_cast<unsigned>(u.background), u.icon.size());
			     std::fflush(stdout);
			     clickRow(app.users.rows.list, 0);
		     }},
		    {"double-click",
		     [&app] {
			     clickRow(app.users.rows.list, 1);
			     clickRow(app.users.rows.list, 1);
		     }},
		    {"context",
		     [&app] {
			     contextOnRow(app.users.rows.list, 0);
			     printMenu("on a user");
			     choose("Private Message...");
		     }},
		    {"context-control",
		     [&app] {
			     contextOnRow(app.users.rows.list, 1, true);
			     printMenu("on a user, with Control");
			     KdxMenuClose();
		     }},
		    {"context-empty",
		     [&app] {
			     contextOnEmpty(app.users.rows.list);
			     printMenu("on the empty area");
		     }},
		    {"every-colour",
		     [&app] {
			     showEveryColour(app);
			     clickRow(app.users.rows.list, 1);
		     }},
		    {"selected-on-black", [&app] { clickRow(app.users.rows.list, 2); }},
		};
	if (script == "list")
		return {
		    {"start", [] {}, kLogin},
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
		    {"root", [&f] { f.openPath({}); }, 1000},
		    {"return-opens", [&f] { clickEntry(f, "downloads"); key(AG_KEY_RETURN, '\r'); }},
		};
	if (script == "news")
		return {
		    {"start", [] {}, kLogin},
		    {"open", [&app] { press(app.toolbar.window, "News"); }, 1000},
		    {"message", [&app] { clickRow(app.news.messageList, 0); }, 1000},
		    {"other-group", [&app] { clickRow(app.news.groupList, 1); }, 1000},
		    {"key-in-messages",
		     [&app] {
			     clickRow(app.news.messageList, 0);
			     key(AG_KEY_DOWN);
		     },
		     1000},
		};
	// With --login admin the upload is allowed; as guest it fails.
	if (script == "transfers")
		return {
		    {"start", [] {}, kLogin},
		    {"open", [&app] { press(app.toolbar.window, "File Transfers"); }},
		    {"running", [&f] { clickEntry(f, "footage.mov"); press(f.window, "Download"); }, 1500},
		    {"second", [&f] { clickEntry(f, "KDXClient.sit"); press(f.window, "Download"); }, 1500},
		    {"context-menu", [&app] { clickBlock(app.transfers.list, 0, AG_MOUSE_RIGHT); }},
		    {"cancel", [] { choose("Cancel Transfer"); }, 1000},
		    {"delete-removes", [&app] { clickBlock(app.transfers.list, 0); key(AG_KEY_DELETE); }},
		    {"upload", [&f] { f.client.upload(scratchFile("upload test.bin", 3 << 20), {}); }, 3000},
		    {"failed",
		     [&f] {
			     f.client.download({"no such file.bin"}, homePath("no such file.bin"));
		     },
		     1500},
		    {"third", [&f] { clickEntry(f, "readme.txt"); press(f.window, "Download"); }, 1500},
		    {"scrolled-up",
		     [&app] {
			     clickBlock(app.transfers.list, 3);
			     for (int i = 0; i < 3; i++)
				     button(AG_DRIVER_MOUSE_BUTTON_DOWN, AG_MOUSE_WHEELUP);
		     }},
		    {"clear-finished",
		     [&app] {
			     clickBlock(app.transfers.list, 0, AG_MOUSE_RIGHT);
			     choose("Clear Finished");
		     }},
		};
	if (script == "greeting")
		return {
		    {"start", [] {}, kLogin},
		    {"wheel",
		     [&app] {
			     clickOn(app.greeting.text);
			     for (int i = 0; i < 2; i++)
				     button(AG_DRIVER_MOUSE_BUTTON_DOWN, AG_MOUSE_WHEELDOWN);
		     }},
		    {"narrower",
		     [&app] {
			     const AG_Rect2 &r = AGWIDGET(app.greeting.window)->rView;
			     moveTo(r.x2 - 3, r.y2 - 3);
			     dragBy(-170, 0);
		     }},
		    {"type-in-chat", [&app] { clickOn(app.chat.input); type("typed before "); }},
		    {"disconnect", [&app] { app.disconnect(); }, 1000},
		    {"connect-named",
		     [&app] {
			     app.showConnect();
			     clickOn(app.connectWindow.name);
			     type("Second Name");
		     }},
		    // The chat gets the keys back when the Connect window closes.
		    {"reconnect", [] { key(AG_KEY_RETURN, '\r'); }, kLogin},
		    {"typing-goes-on", [] { type("and after"); }},
		    {"close", [&app] { clickBox(app.greeting.window, KdxTitlebar::CloseBox); }},
		};
	// Beside kdx-cli: alice and bob each send a message, carol only listens.
	if (script == "messages")
		return {
		    {"start", [] {}, kLogin},
		    {"incoming", [] {}, 5000},
		    {"open-button", [toolbar] { press(toolbar, "Messages (1)"); }},
		    {"reply", [] { type("hi alice"); key(AG_KEY_RETURN, '\r'); }, 1000},
		    {"other-incoming", [] {}, 6000},
		    {"select-other", [&app] { clickRow(app.privateMessages.list, 1); }},
		    {"from-user-list",
		     [&app] {
			     openPrivateMessageTo(app, "carol");
			     type("hello carol");
			     key(AG_KEY_RETURN, '\r');
		     },
		     1000},
		    {"chat-has-none", [&app] { app.showChat(); }},
		    {"offline",
		     [&app] {
			     app.disconnect();
			     app.showMessages();
			     type("are you there?");
			     key(AG_KEY_RETURN, '\r');
		     },
		     1000},
		    {"connect-window", [toolbar] { press(toolbar, "Connect..."); }},
		    {"reconnect", [] { key(AG_KEY_RETURN, '\r'); }, kLogin},
		    {"conversations-dropped", [&app] { app.showMessages(); }},
		};
	if (script == "chat")
		return {
		    {"start", [&app] { app.showChat(); }, kLogin},
		    {"type", [&app] { clickOn(app.chat.input); type("hello there"); }},
		    {"return-sends", [] { key(AG_KEY_RETURN, '\r'); }, 1000},
		    {"long-line-wraps",
		     [&app] {
			     clickOn(app.chat.input);
			     type("Well, I am still checking if an open-source client is compatible "
			          "with the old proprietary one");
		     }},
		    {"long-line-sent", [] { key(AG_KEY_RETURN, '\r'); }, 1000},
		    {"disconnect", [toolbar] { disconnectByMenu(toolbar); }, 1000},
		    {"send-offline",
		     [&app] {
			     clickOn(app.chat.input);
			     type("nobody hears this");
			     key(AG_KEY_RETURN, '\r');
		     }},
		    {"connect-window", [toolbar] { press(toolbar, "Connect..."); }},
		    {"reconnect", [] { key(AG_KEY_RETURN, '\r'); }, kLogin},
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
	// For any server: nothing here depends on its contents.
	if (script == "real")
		return {
		    {"start", [] {}, kLogin},
		    {"first-folder",
		     [&f] {
			     selectFirst(f, true);
			     clickRow(f.list, KdxListSelected(f.list));
			     clickRow(f.list, KdxListSelected(f.list));
		     },
		     1500},
		    {"parent", [&f] { press(f.window, "Parent"); }, 1500},
		    {"download",
		     [&app, &f] {
			     app.showTransfers();
			     selectFirst(f, false);
			     press(f.window, "Download");
		     },
		     3000},
		    {"chat",
		     [&app] {
			     app.showChat();
			     clickOn(app.chat.input);
			     type("hello from kdx-agar");
			     key(AG_KEY_RETURN, '\r');
		     },
		     1500},
		    {"news", [&app] { press(app.toolbar.window, "News"); }, 1500},
		    {"news-message", [&app] { clickRow(app.news.messageList, 0); }, 1500},
		    {"incoming", [] {}, 12000},
		    {"disconnect", [toolbar] { disconnectByMenu(toolbar); }, 1500},
		    {"chat-offline",
		     [&app] {
			     app.showChat();
			     clickOn(app.chat.input);
			     type("nobody hears this");
			     key(AG_KEY_RETURN, '\r');
		     },
		     1500},
		};
	// The rest start with nothing connected.
	if (script == "connect")
		return {
		    {"start", [] {}},
		    {"connect-window", [toolbar] { press(toolbar, "Connect..."); }},
		    {"typed", [address] { type(address.c_str()); }},
		    {"return-connects", [] { key(AG_KEY_RETURN, '\r'); }, kLogin},
		    {"disconnect", [toolbar] { disconnectByMenu(toolbar); }, 1000},
		    {"window-again", [toolbar] { press(toolbar, "Connect..."); }},
		    {"escape-cancels", [] { key(AG_KEY_ESCAPE); }},
		};
	if (script == "connect-fail")
		return {
		    {"nobody-listens",
		     [&app, toolbar] {
			     press(toolbar, "Connect...");
			     typeAddress(app, "127.0.0.1:1");
			     key(AG_KEY_RETURN, '\r');
		     },
		     2000},
		    {"escape-closes", [] { key(AG_KEY_ESCAPE); }},
		    {"unreadable",
		     [&app, toolbar] {
			     press(toolbar, "Connect...");
			     typeAddress(app, "host:99999");
			     key(AG_KEY_RETURN, '\r');
		     }},
		    // The Connect window must not take the Return for itself.
		    {"return-closes-message", [] { key(AG_KEY_RETURN, '\r'); }},
		    {"escape-closes-connect", [] { key(AG_KEY_ESCAPE); }},
		};
	if (script == "addressbook")
		return {
		    {"open", [toolbar] { press(toolbar, "Address Book"); }},
		    {"new",
		     [&app, address] {
			     press(app.addressBook.window, "New");
			     type("Test Server");
			     clickOn(app.bookmarkWindow.address);
			     type(address.c_str());
		     }},
		    {"saved", [&app] { press(app.bookmarkWindow.window, "Save"); }},
		    {"edit",
		     [&app] {
			     clickRow(app.addressBook.list, 0);
			     press(app.addressBook.window, "Edit");
			     clickOn(app.bookmarkWindow.name);
			     key(AG_KEY_END);
			     type(" renamed");
		     }},
		    {"return-saves", [] { key(AG_KEY_RETURN, '\r'); }},
		    {"double-click-connects",
		     [&app] {
			     clickRow(app.addressBook.list, 0);
			     clickRow(app.addressBook.list, 0);
		     },
		     kLogin},
		    {"disconnect",
		     [&app, toolbar] {
			     printBook(app, "after the login");
			     disconnectByMenu(toolbar);
		     },
		     1000},
		    {"delete",
		     [&app] {
			     app.showAddressBook();
			     clickRow(app.addressBook.list, 0);
			     press(app.addressBook.window, "Delete");
		     }},
		    {"empty-name",
		     [&app] {
			     printBook(app, "after the delete");
			     press(app.addressBook.window, "New");
			     press(app.bookmarkWindow.window, "Save");
		     }},
		};
	if (script == "menus") {
		KdxList *book = app.addressBook.list;
		return {
		    {"commands", [toolbar] { press(toolbar, "Commands"); }},
		    {"escape-closes", [] { key(AG_KEY_ESCAPE); }},
		    {"arrow-keys",
		     [toolbar] {
			     press(toolbar, "Commands");
			     for (int i = 0; i < 5; i++)
				     key(AG_KEY_DOWN);
			     key(AG_KEY_UP);
		     }},
		    {"return-chooses", [] { key(AG_KEY_RETURN, '\r'); }},
		    {"pointer-chooses",
		     [toolbar] {
			     press(toolbar, "Commands");
			     clickMenuItem("Chat");
		     }},
		    {"hover",
		     [toolbar] {
			     press(toolbar, "Commands");
			     AG_Rect r;
			     KdxMenuItemRect("News", &r);
			     const AG_Rect2 &m = AGWIDGET(KdxMenuWidget())->rView;
			     moveTo(m.x1 + r.x + 30, m.y1 + r.y + r.h / 2);
		     }},
		    {"disabled-click", [] { clickMenuItem("(not connected)"); }},
		    {"click-outside",
		     [&app] {
			     const AG_Rect2 &r = AGWIDGET(app.transfers.window)->rView;
			     moveTo(r.x1 + 200, r.y2 - 30);
			     click();
		     }},
		    {"button-toggles",
		     [toolbar] {
			     press(toolbar, "Commands");
			     press(toolbar, "Commands");
		     }},
		    {"empty-area",
		     [toolbar, book] {
			     press(toolbar, "Address Book");
			     rightClickEmpty(book);
		     }},
		    {"new-bookmark",
		     [&app, address] {
			     clickMenuItem("New Bookmark...");
			     type("Test Server");
			     clickOn(app.bookmarkWindow.address);
			     type(address.c_str());
		     }},
		    {"saved", [&app] { press(app.bookmarkWindow.window, "Save"); }},
		    {"row", [book] { rightClickRow(book, 0); }},
		    {"second-menu", [toolbar] { press(toolbar, "Commands"); }},
		    {"replaced-by-context", [book] { rightClickEmpty(book); }},
		    {"control-click-row",
		     [book] {
			     key(AG_KEY_ESCAPE);
			     const AG_Rect r = KdxListRowRect(book, 0);
			     controlClickAt(book, r.x + 40, r.y + r.h / 2);
		     }},
		    {"edit-chosen", [] { clickMenuItem("Edit..."); }},
		    {"control-click-empty",
		     [book] {
			     key(AG_KEY_ESCAPE);
			     controlClickAt(book, 60, AGWIDGET(book)->h - 20);
		     }},
		    {"connect-chosen",
		     [book] {
			     key(AG_KEY_ESCAPE);
			     rightClickRow(book, 0);
			     clickMenuItem("Connect");
		     }},
		    {"return-connects", [] { key(AG_KEY_RETURN, '\r'); }, kLogin},
		    {"connected", [toolbar] { press(toolbar, "Commands"); }},
		    {"disconnect-chosen", [] { clickMenuItem("Disconnect"); }, 1000},
		    {"over-other-window",
		     [toolbar, book] {
			     press(toolbar, "News");
			     rightClickRow(book, 0);
		     }},
		    {"screen-edge",
		     [&app, book] {
			     key(AG_KEY_ESCAPE);
			     const AG_Rect2 &r = titlebar(app.addressBook.window)->wid.rView;
			     moveTo(r.x1 + 60, r.y1 + 9);
			     dragBy(920, 750);
			     rightClickRow(book, 0, 100);
		     }},
		    {"taller-than-screen",
		     [toolbar] {
			     key(AG_KEY_ESCAPE);
			     std::vector<KdxMenuItem> items;
			     for (int i = 1; i <= 80; i++) {
				     const std::string label = "Item " + std::to_string(i);
				     items.push_back({label, [] {}, i % 4 != 0, i == 2});
			     }
			     KdxMenuPopup(findButton(toolbar, "Commands"), 0, 0, std::move(items));
		     }},
		    {"quit-with-menu-open", [] { command(SDL_SCANCODE_Q); }},
		    {"still-running", [] {}},
		};
	}
	// --script-address is a tracker; KDX_SCRIPT_SERVER, HOST:PORT, is a server
	// that the fed list names, so that a double click can log in.
	if (script == "tracker") {
		const char *listed = std::getenv("KDX_SCRIPT_SERVER");
		kdx::ConnectOptions server;
		if (listed == nullptr || !kdx::parseAddress(listed, server))
			AG_FatalErrorV("KDX", "KDX_SCRIPT_SERVER is not HOST:PORT");
		// The tracker may be far away: the scripts reach it through a tunnel.
		constexpr Uint32 kTracker = 9000;
		return {
		    {"type-menu", [&app] { app.showConnect(); AG_WindowProcessQueued(); clickOn(app.connectWindow.type); }},
		    {"tracker-chosen", [] { choose("Tracker"); }},
		    {"groups",
		     [&app, address] {
			     clickOn(app.connectWindow.address);
			     type(address.c_str());
			     key(AG_KEY_RETURN, '\r');
		     },
		     kTracker},
		    {"empty-group",
		     [&app] {
			     mustBeShown(app.tracker.window, true, "the tracker window");
			     if (app.tracker.groupItems.size() != 8 || app.tracker.groupItems[4].name != "General")
				     AG_FatalErrorV("KDX", "the tracker did not list its eight groups");
			     clickRow(app.tracker.groups, 4);
		     },
		     kTracker / 2},
		    {"fed-servers",
		     [&app, server] {
			     kdx::TrackerServerList list;
			     list.group = "General";
			     list.servers.push_back({"kdx-agar test", "the server of the scripts", server.host,
			                             server.port, 1, 1798761600});
			     list.servers.push_back(
			         {"A Server With A Rather Long Name Indeed", "", "192.0.2.7", 10700, 12, 0});
			     list.servers.push_back({"\xd0\xa1\xd0\xb5\xd1\x80\xd0\xb2\xd0\xb5\xd1\x80",
			                             "caf\xc3\xa9 :: a description that is wider than its column "
			                             "and has to be cut at the edge of the list",
			                             "198.51.100.20", 10701, 300, 1766000000});
			     app.tracker.apply(list);
		     }},
		    {"server-menu", [&app] { contextOnRow(app.tracker.servers, 0); }},
		    {"bookmark-filled", [] { choose("Add Bookmark..."); }},
		    {"bookmark-saved",
		     [&app] {
			     press(app.bookmarkWindow.window, "Save");
			     app.showAddressBook();
		     }},
		    {"double-click-connects",
		     [&app] {
			     showAndFocus(app.tracker.window);
			     AG_WindowProcessQueued();
			     clickRow(app.tracker.servers, 0);
			     clickRow(app.tracker.servers, 0);
		     },
		     kLogin},
		    {"tracker-bookmark",
		     [&app, address] {
			     if (!app.connected())
				     AG_FatalErrorV("KDX", "no login at the listed server");
			     app.newBookmark();
			     AG_WindowProcessQueued();
			     clickOn(app.bookmarkWindow.type);
			     choose("Tracker");
			     clickOn(app.bookmarkWindow.name);
			     type("My Tracker");
			     clickOn(app.bookmarkWindow.address);
			     type(address.c_str());
			     key(AG_KEY_RETURN, '\r');
		     }},
		    {"closed", [&app] { clickBox(app.tracker.window, KdxTitlebar::CloseBox); }},
		    {"opened-from-the-book",
		     [&app] {
			     printBook(app, "with a tracker");
			     mustBeShown(app.tracker.window, false, "the tracker window after its close box");
			     app.showAddressBook();
			     AG_WindowProcessQueued();
			     clickRow(app.addressBook.list, 1);
			     clickRow(app.addressBook.list, 1);
		     },
		     kTracker},
		    {"nobody-there",
		     [&app] {
			     mustBeShown(app.tracker.window, true, "the tracker window from the bookmark");
			     if (app.tracker.groupItems.size() != 8)
				     AG_FatalErrorV("KDX", "no groups after the bookmark");
			     app.showConnect();
			     AG_WindowProcessQueued();
			     clickOn(app.connectWindow.type);
			     choose("Tracker");
			     clickOn(app.connectWindow.address);
			     command(SDL_SCANCODE_A);
		     }},
		    {"refused",
		     [] {
			     type("127.0.0.1:1");
			     key(AG_KEY_RETURN, '\r');
		     },
		     1500},
		};
	}
	if (script == "shortcuts")
		return {
		    {"command-k", [] { command(SDL_SCANCODE_K); }},
		    {"command-w-closes-it",
		     [&app] {
			     mustBeShown(app.connectWindow.window, true, "KDX Connect after Command+K");
			     command(SDL_SCANCODE_W);
		     }},
		    {"command-b",
		     [&app] {
			     mustBeShown(app.connectWindow.window, false, "KDX Connect after Command+W");
			     command(SDL_SCANCODE_B);
		     }},
		    {"windows",
		     [&app] {
			     mustBeShown(app.addressBook.window, true, "Address Book after Command+B");
			     for (SDL_Scancode code :
			          {SDL_SCANCODE_T, SDL_SCANCODE_F, SDL_SCANCODE_N, SDL_SCANCODE_U})
				     command(code);
		     }},
		    {"button-bar-stays",
		     [&app, toolbar] {
			     for (AG_Window *w : {app.transfers.window, app.files.window, app.news.window,
			                          app.users.window})
				     mustBeShown(w, true, "a window after its Command key");
			     AG_WindowFocus(toolbar);
			     AG_WindowProcessQueued();
			     command(SDL_SCANCODE_W);
		     }},
		    {"edit-commands",
		     [&app, toolbar] {
			     mustBeShown(toolbar, true, "the button bar after Command+W");
			     app.showChat();
			     AG_WindowProcessQueued();
			     clickOn(app.chat.input);
			     type("one two");
			     app.editSelectAll();
			     app.editCopy();
			     key(AG_KEY_END);
			     app.editPaste();
			     mustBeText(KdxTextInputText(app.chat.input), "one twoone two", "Select All, Copy, Paste");
			     app.editSelectAll();
			     app.editCut();
			     mustBeText(KdxTextInputText(app.chat.input), "", "Select All, Cut");
			     app.editPaste();
			     mustBeText(KdxTextInputText(app.chat.input), "one twoone two", "Paste after Cut");
		     }},
		};
	if (script == "quit")
		return {
		    {"start", [] {}},
		    {"command-q", [] { command(SDL_SCANCODE_Q); }},
		    {"still-running", [] {}},
		};
	if (script == "input")
		return inputSteps();
	if (script == "windows")
		return {
		    {"start", [] {}},
		    {"opened-by-toolbar",
		     [toolbar] {
			     press(toolbar, "User List");
			     press(toolbar, "Chat");
			     press(toolbar, "File Browser");
		     }},
		    {"focus-by-body-click",
		     [&app] {
			     const AG_Rect2 &r = AGWIDGET(app.chat.window)->rView;
			     moveTo(r.x1 + 200, r.y2 - 20);
			     click();
		     }},
		    {"close-hides",
		     [&f] { clickBox(f.window, KdxTitlebar::CloseBox); }},
		    {"toolbar-shows", [toolbar] { press(toolbar, "File Browser"); }},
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
		    {"empty-windows",
		     [&app, &f, toolbar] {
			     press(f.window, "Refresh");
			     press(f.window, "Download");
			     press(toolbar, "News");
			     press(app.news.window, "Refresh");
			     press(toolbar, "File Transfers");
			     press(toolbar, "Address Book");
		     }},
		    {"close-main-quits", [toolbar] { clickBox(toolbar, KdxTitlebar::CloseBox); }},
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
