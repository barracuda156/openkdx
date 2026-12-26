#include "kdx_text_input.hpp"

#include "kdx_draw.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <unordered_map>
#include <vector>

constexpr int kFrame = 1;
constexpr int kBarWidth = 14;
constexpr int kPadX = 4, kPadY = 3;
constexpr int kCaretWidth = 2;
constexpr int kWheelLines = 3;
constexpr int kLeastColumns = 12;

#ifdef __APPLE__
constexpr AG_KeyMod kCommand = AG_KEYMOD_META;
#else
constexpr AG_KeyMod kCommand = AG_KEYMOD_CTRL;
#endif

struct KdxTextInput::State {
	struct Line {
		int start, end; // a space the line was broken at is its last character
		int surface;
		std::u32string rendered; // what the surface shows
	};

	int rows = 3;
	std::u32string text;
	int caret = 0, anchor = 0; // the selection lies between them
	bool upstream = false;     // a caret at a wrap is shown at the end of the line above
	int goalX = -1;            // where Up and Down aim
	std::vector<Line> lines;
	std::unordered_map<char32_t, int> advances;
	int lineHeight = 1;
	int width = 0; // of the text, as laid out
	int laidOutW = -1, laidOutRows = -1;
	int barMax = 0, barVisible = 0;
	bool dragging = false;
	int lastClick = -1;
	Uint32 lastClickTime = 0;
	AG_Timer repeat;
	bool repeating = false;
	AG_KeySym repeatKey = AG_KEY_NONE;
	AG_KeyMod repeatMod = AG_KEYMOD_NONE;
	AG_Char repeatChar = 0;
	AG_Color color{}; // of the rendered lines
	int layouts = 0, renders = 0;
};

using State = KdxTextInput::State;
using Line = KdxTextInput::State::Line;

namespace {

struct Hit {
	int index;
	bool upstream;
};

} // namespace

static void appendUtf8(std::string &out, char32_t c)
{
	if (c < 0x80) {
		out += static_cast<char>(c);
	} else if (c < 0x800) {
		out += static_cast<char>(0xc0 | c >> 6);
		out += static_cast<char>(0x80 | (c & 0x3f));
	} else if (c < 0x10000) {
		out += static_cast<char>(0xe0 | c >> 12);
		out += static_cast<char>(0x80 | (c >> 6 & 0x3f));
		out += static_cast<char>(0x80 | (c & 0x3f));
	} else {
		out += static_cast<char>(0xf0 | c >> 18);
		out += static_cast<char>(0x80 | (c >> 12 & 0x3f));
		out += static_cast<char>(0x80 | (c >> 6 & 0x3f));
		out += static_cast<char>(0x80 | (c & 0x3f));
	}
}

static std::string toUtf8(const char32_t *s, std::size_t n)
{
	std::string out;
	for (std::size_t i = 0; i < n; i++)
		appendUtf8(out, s[i]);
	return out;
}

// Malformed bytes become U+FFFD.
static std::u32string fromUtf8(const std::string &s)
{
	std::u32string out;
	for (std::size_t i = 0; i < s.size();) {
		const unsigned char b = static_cast<unsigned char>(s[i]);
		const std::size_t more = b < 0x80 ? 0 : (b & 0xe0) == 0xc0 ? 1 : (b & 0xf0) == 0xe0 ? 2
		                       : (b & 0xf8) == 0xf0 ? 3 : 4;
		char32_t c = more == 0 ? b : more == 1 ? (b & 0x1f) : more == 2 ? (b & 0x0f) : (b & 0x07);
		std::size_t k = 1;
		while (more < 4 && k <= more && i + k < s.size() &&
		       (static_cast<unsigned char>(s[i + k]) & 0xc0) == 0x80)
			c = c << 6 | (static_cast<unsigned char>(s[i + k++]) & 0x3f);
		out += more < 4 && k == more + 1 && c <= 0x10ffff ? c : U'\ufffd';
		i += k;
	}
	return out;
}

// Line breaks, tabs and the other control characters become spaces; CR LF is one.
static std::u32string cleaned(const std::u32string &s)
{
	std::u32string out;
	out.reserve(s.size());
	for (std::size_t i = 0; i < s.size(); i++) {
		if (s[i] == U'\r' && i + 1 < s.size() && s[i + 1] == U'\n')
			continue;
		out += s[i] < 0x20 || s[i] == 0x7f ? U' ' : s[i];
	}
	return out;
}

// The character twice less the character once: its advance, without the
// overhang and the extra pixel that AG_TextSize() counts.
static int advanceOf(KdxTextInput *t, char32_t c)
{
	State &st = *t->state;
	const auto found = st.advances.find(c);
	if (found != st.advances.end())
		return found->second;
	std::string one;
	appendUtf8(one, c);
	const std::string two = one + one;
	int once = 0, twice = 0, h = 0;
	AG_PushTextState();
	AG_TextFont(AGWIDGET_FONT(t));
	AG_TextSize(one.c_str(), &once, &h);
	AG_TextSize(two.c_str(), &twice, &h);
	AG_PopTextState();
	const int advance = std::max(0, twice - once);
	st.advances.emplace(c, advance);
	return advance;
}

static int xIn(KdxTextInput *t, const Line &l, int index)
{
	int x = 0;
	for (int i = l.start; i < index; i++)
		x += advanceOf(t, t->state->text[i]);
	return x;
}

static int lineOf(const State &st, int index, bool upstream)
{
	const auto after = std::upper_bound(st.lines.begin(), st.lines.end(), index,
	                                    [](int i, const Line &l) { return i < l.start; });
	int line = std::max(0, static_cast<int>(after - st.lines.begin()) - 1);
	if (upstream && line > 0 && st.lines[line].start == index)
		line--;
	return line;
}

static int caretLine(const KdxTextInput *t)
{
	return lineOf(*t->state, t->state->caret, t->state->upstream);
}

// From the start of the text; spaces hanging past the edge stop there.
static int caretX(KdxTextInput *t)
{
	const State &st = *t->state;
	return std::min(xIn(t, st.lines[caretLine(t)], st.caret), st.width);
}

static bool hasSelection(const State &st)
{
	return st.anchor != st.caret;
}

static int selStart(const State &st)
{
	return std::min(st.anchor, st.caret);
}

static int selEnd(const State &st)
{
	return std::max(st.anchor, st.caret);
}

static void dropSurfaces(KdxTextInput *t)
{
	for (Line &l : t->state->lines) {
		if (l.surface != -1)
			AG_WidgetUnmapSurface(t, l.surface);
		l.surface = -1;
		l.rendered.clear();
	}
}

static void clampOffset(KdxTextInput *t)
{
	t->offset = std::max(0, std::min(t->offset, t->lineCount - t->visibleLines));
}

// With "visible" at 0 Agar draws a square thumb, see KdxList.
static void updateRange(KdxTextInput *t)
{
	State &st = *t->state;
	const int track = t->wid.h - 2 * kFrame - 2 * kBarWidth;
	const bool tooSmall =
	    t->lineCount > t->visibleLines &&
	    static_cast<long long>(track) * t->visibleLines / t->lineCount < kBarWidth;
	st.barMax = tooSmall ? t->lineCount - t->visibleLines : t->lineCount;
	st.barVisible = tooSmall ? 0 : t->visibleLines;
	clampOffset(t);
}

// A hidden scrollbar gets no room, so that it neither draws nor takes clicks.
// Outside a window update nobody else sets its coordinates.
static void placeBar(KdxTextInput *t, bool updateCoords)
{
	AG_SizeAlloc a;
	a.x = t->wid.w - kFrame - kBarWidth;
	a.y = kFrame;
	a.w = t->barShown ? kBarWidth : 0;
	a.h = t->barShown ? t->wid.h - 2 * kFrame : 0;
	AG_WidgetSizeAlloc(t->bar, &a);
	if (updateCoords)
		AG_WidgetUpdateCoords(t->bar, t->wid.rView.x1 + a.x, t->wid.rView.y1 + a.y);
}

static int textWidth(const KdxTextInput *t, bool bar)
{
	return t->wid.w - 2 * kFrame - 2 * kPadX - (bar ? kBarWidth : 0);
}

// Breaks after the last space that fits, or at the edge in a word too wide
// alone. Spaces may hang past the edge. Lines whose text is unchanged keep
// their surfaces.
static void wrap(KdxTextInput *t, int width)
{
	State &st = *t->state;
	const std::u32string &s = st.text;
	const int n = static_cast<int>(s.size());
	std::unordered_multimap<std::u32string, int> kept;
	for (Line &l : st.lines)
		if (l.surface != -1)
			kept.emplace(std::move(l.rendered), l.surface);
	st.lines.clear();
	int i = 0;
	do {
		int x = 0, j = i, space = -1;
		for (; j < n; j++) {
			const int advance = advanceOf(t, s[j]);
			if (s[j] == U' ')
				space = j;
			else if (x + advance > width && j > i)
				break;
			x += advance;
		}
		const int end = j == n ? n : space != -1 ? space + 1 : j;
		Line l{i, end, -1, {}};
		if (!kept.empty()) {
			const auto found = kept.find(s.substr(i, end - i));
			if (found != kept.end()) {
				l.surface = found->second;
				l.rendered = found->first;
				kept.erase(found);
			}
		}
		st.lines.push_back(std::move(l));
		i = end;
	} while (i < n);
	for (const auto &k : kept)
		AG_WidgetUnmapSurface(t, k.second);
	st.width = width;
	st.layouts++;
	t->lineCount = static_cast<int>(st.lines.size());
}

// The scrollbar takes width, so the text is wrapped again when it comes or goes.
static void relayout(KdxTextInput *t, bool allocating)
{
	State &st = *t->state;
	if (t->wid.w <= 0 || AGWIDGET_FONT(t) == nullptr)
		return;
	const bool had = t->barShown;
	wrap(t, textWidth(t, had));
	if (had != (t->lineCount > t->visibleLines)) {
		t->barShown = !had;
		wrap(t, textWidth(t, t->barShown));
	}
	st.laidOutW = t->wid.w;
	st.laidOutRows = t->visibleLines;
	updateRange(t);
	if (t->barShown != had && !allocating)
		placeBar(t, true);
}

static void showCaret(KdxTextInput *t)
{
	const int line = caretLine(t);
	if (line < t->offset)
		t->offset = line;
	else if (line >= t->offset + t->visibleLines)
		t->offset = line - t->visibleLines + 1;
	clampOffset(t);
	AG_Redraw(t);
}

static void replaceSelection(KdxTextInput *t, const std::u32string &with)
{
	State &st = *t->state;
	const int from = selStart(st);
	st.text.replace(from, selEnd(st) - from, with);
	st.caret = st.anchor = from + static_cast<int>(with.size());
	st.upstream = false;
	st.goalX = -1;
	relayout(t, false);
	showCaret(t);
}

// With extend the selection runs from the anchor to the new caret.
static void moveCaret(KdxTextInput *t, int index, bool upstream, bool extend)
{
	State &st = *t->state;
	st.caret = std::max(0, std::min(index, static_cast<int>(st.text.size())));
	st.upstream = upstream;
	st.goalX = -1;
	if (!extend)
		st.anchor = st.caret;
	showCaret(t);
}

// x from the start of the text: the nearest place between two characters.
static Hit hitInLine(KdxTextInput *t, int line, int x)
{
	const State &st = *t->state;
	const Line &l = st.lines[line];
	int left = 0;
	for (int i = l.start; i < l.end; i++) {
		const int advance = advanceOf(t, st.text[i]);
		if (x < left + (advance + 1) / 2)
			return {i, false};
		left += advance;
	}
	return {l.end, line + 1 < t->lineCount};
}

// The character under x, or -1 in an empty line.
static int charAt(KdxTextInput *t, int line, int x)
{
	const State &st = *t->state;
	const Line &l = st.lines[line];
	int left = 0;
	for (int i = l.start; i < l.end; i++) {
		left += advanceOf(t, st.text[i]);
		if (x < left)
			return i;
	}
	return l.end > l.start ? l.end - 1 : -1;
}

// Above or below the text only one line further, so that dragging scrolls by lines.
static int lineAt(const KdxTextInput *t, int y)
{
	const int row = y - kFrame - kPadY;
	int line = t->offset + (row < 0 ? -1 : row / t->state->lineHeight);
	line = std::min(line, t->offset + t->visibleLines);
	return std::max(0, std::min(line, t->lineCount - 1));
}

static void moveVertically(KdxTextInput *t, int by, bool extend)
{
	State &st = *t->state;
	if (hasSelection(st) && !extend) {
		st.caret = st.anchor = by < 0 ? selStart(st) : selEnd(st);
		st.upstream = false;
	}
	const int x = st.goalX >= 0 ? st.goalX : caretX(t);
	const int line = caretLine(t) + by;
	if (line < 0) {
		moveCaret(t, 0, false, extend);
	} else if (line >= t->lineCount) {
		moveCaret(t, static_cast<int>(st.text.size()), false, extend);
	} else {
		const Hit hit = hitInLine(t, line, x);
		moveCaret(t, hit.index, hit.upstream, extend);
		st.goalX = x;
	}
}

static void moveHome(KdxTextInput *t, bool extend)
{
	moveCaret(t, t->state->lines[caretLine(t)].start, false, extend);
}

static void moveEnd(KdxTextInput *t, bool extend)
{
	const int line = caretLine(t);
	moveCaret(t, t->state->lines[line].end, line + 1 < t->lineCount, extend);
}

// Spaces, letters and digits, and other ASCII.
static int kindOf(char32_t c)
{
	if (c == U' ')
		return 0;
	if (c < 0x80 && !std::isalnum(static_cast<int>(c)) && c != U'_')
		return 1;
	return 2;
}

static void selectWord(KdxTextInput *t, int index)
{
	State &st = *t->state;
	const int n = static_cast<int>(st.text.size());
	const int kind = kindOf(st.text[index]);
	int from = index, to = index + 1;
	while (from > 0 && kindOf(st.text[from - 1]) == kind)
		from--;
	while (to < n && kindOf(st.text[to]) == kind)
		to++;
	st.anchor = from;
	moveCaret(t, to, true, true);
}

// The same clipboard as AG_Editable's: the system's if the driver has one.
static void copySelection(KdxTextInput *t)
{
	const State &st = *t->state;
	if (!hasSelection(st))
		return;
	const std::string text = toUtf8(st.text.data() + selStart(st), selEnd(st) - selStart(st));
	AG_Driver *drv = t->wid.drv;
	AG_DriverClass *ops = AGDRIVER_CLASS(drv);
	if (agClipboardIntegration && ops->setClipboardText != nullptr) {
		ops->setClipboardText(drv, text.c_str());
		return;
	}
	AG_Size length = 0;
	AG_Char *chars = AG_ImportUnicode("UTF-8", text.c_str(), &length, nullptr);
	if (chars == nullptr)
		return;
	AG_EditableClipboard &clipboard = agEditableClipbrd;
	AG_MutexLock(&clipboard.lock);
	std::free(clipboard.s);
	clipboard.s = chars;
	clipboard.len = length;
	std::snprintf(clipboard.encoding, sizeof clipboard.encoding, "UTF-8");
	AG_MutexUnlock(&clipboard.lock);
}

static std::u32string clipboardText(KdxTextInput *t)
{
	AG_Driver *drv = t->wid.drv;
	AG_DriverClass *ops = AGDRIVER_CLASS(drv);
	if (agClipboardIntegration && ops->getClipboardText != nullptr) {
		char *s = ops->getClipboardText(drv);
		if (s == nullptr)
			return {};
		const std::u32string text = fromUtf8(s);
		std::free(s);
		return text;
	}
	std::u32string text;
	AG_EditableClipboard &clipboard = agEditableClipbrd;
	AG_MutexLock(&clipboard.lock);
	if (clipboard.s != nullptr)
		text.assign(clipboard.s, clipboard.s + clipboard.len);
	AG_MutexUnlock(&clipboard.lock);
	return text;
}

// Whether the key did something that repeats while it is held.
static bool handleKey(KdxTextInput *t, AG_KeySym key, AG_KeyMod mod, AG_Char ch)
{
	State &st = *t->state;
	const bool shift = (mod & AG_KEYMOD_SHIFT) != 0;
	const int n = static_cast<int>(st.text.size());
#ifdef __APPLE__
	// As in AG_Editable.
	if ((mod & (AG_KEYMOD_META | AG_KEYMOD_CTRL)) && (key == AG_KEY_LEFT || key == AG_KEY_RIGHT)) {
		(key == AG_KEY_LEFT ? moveHome : moveEnd)(t, shift);
		return false;
	}
#endif
	if (mod & kCommand) {
		switch (key) {
		case AG_KEY_A:
			st.anchor = 0;
			moveCaret(t, n, false, true);
			break;
		case AG_KEY_C:
			copySelection(t);
			break;
		case AG_KEY_X:
			if (hasSelection(st)) {
				copySelection(t);
				replaceSelection(t, {});
			}
			break;
		case AG_KEY_V: {
			const std::u32string text = cleaned(clipboardText(t));
			if (!text.empty() || hasSelection(st))
				replaceSelection(t, text);
			return true;
		}
		default:
			break;
		}
		return false;
	}
	switch (key) {
	case AG_KEY_LEFT:
		if (hasSelection(st) && !shift)
			moveCaret(t, selStart(st), false, false);
		else
			moveCaret(t, st.caret - 1, false, shift);
		return true;
	case AG_KEY_RIGHT:
		if (hasSelection(st) && !shift)
			moveCaret(t, selEnd(st), false, false);
		else
			moveCaret(t, st.caret + 1, false, shift);
		return true;
	case AG_KEY_UP:
	case AG_KEY_DOWN:
		moveVertically(t, key == AG_KEY_UP ? -1 : 1, shift);
		return true;
	case AG_KEY_HOME:
		moveHome(t, shift);
		return false;
	case AG_KEY_END:
		moveEnd(t, shift);
		return false;
	case AG_KEY_BACKSPACE:
	case AG_KEY_DELETE:
		if (!hasSelection(st)) {
			const int other = st.caret + (key == AG_KEY_BACKSPACE ? -1 : 1);
			if (other < 0 || other > n)
				return true;
			st.anchor = other;
		}
		replaceSelection(t, {});
		return true;
	default:
		break;
	}
	if (ch < 0x20 || ch == 0x7f || (mod & (AG_KEYMOD_CTRL | AG_KEYMOD_META)))
		return false;
	replaceSelection(t, std::u32string(1, static_cast<char32_t>(ch)));
	return true;
}

// As AG_Editable: the widget repeats a held key itself, the drivers drop the
// system's repeats. Agar may still run a tick that fired before the repeat
// was stopped, and would then restart it for good (see notes-input.md).
static Uint32 repeatTick(AG_Timer *, AG_Event *event)
{
	KdxTextInput *t = static_cast<KdxTextInput *>(AG_PTR(1));
	const State &st = *t->state;
	if (!st.repeating || !handleKey(t, st.repeatKey, st.repeatMod, st.repeatChar))
		return 0;
	return static_cast<Uint32>(agKbdRepeat);
}

static void stopRepeat(KdxTextInput *t)
{
	t->state->repeating = false;
	AG_DelTimer(t, &t->state->repeat);
}

static void keyDown(void *obj, AG_KeySym key, AG_KeyMod mod, AG_Char ch)
{
	KdxTextInput *t = static_cast<KdxTextInput *>(obj);
	State &st = *t->state;
	switch (key) {
	case AG_KEY_LSHIFT:
	case AG_KEY_RSHIFT:
	case AG_KEY_LCTRL:
	case AG_KEY_RCTRL:
	case AG_KEY_LALT:
	case AG_KEY_RALT:
	case AG_KEY_LMETA:
	case AG_KEY_RMETA:
	case AG_KEY_LGUI:
	case AG_KEY_RGUI:
		return;
	case AG_KEY_RETURN:
	case AG_KEY_KP_ENTER:
		stopRepeat(t);
		if (!(mod & (AG_KEYMOD_CTRL | AG_KEYMOD_META)))
			AG_PostEvent(t, "input-return", nullptr);
		return;
	default:
		break;
	}
	if (handleKey(t, key, mod, ch)) {
		st.repeating = true;
		st.repeatKey = key;
		st.repeatMod = mod;
		st.repeatChar = ch;
		AG_AddTimer(t, &st.repeat, static_cast<Uint32>(agKbdDelay), repeatTick, "%p", t);
	} else {
		stopRepeat(t);
	}
}

// Any key that comes up ends the repeat, as AG_Editable's does: a key whose
// release went unnoticed must not type on and on.
static void keyUp(void *obj, AG_KeySym, AG_KeyMod, AG_Char)
{
	stopRepeat(static_cast<KdxTextInput *>(obj));
}

static void mouseButtonDown(void *obj, AG_MouseButton button, int x, int y)
{
	KdxTextInput *t = static_cast<KdxTextInput *>(obj);
	State &st = *t->state;
	// Agar hands the click to the scrollbar first, and then to us.
	if (t->barShown && x >= t->wid.w - kFrame - kBarWidth)
		return;
	if (button == AG_MOUSE_WHEELUP || button == AG_MOUSE_WHEELDOWN) {
		t->offset += button == AG_MOUSE_WHEELUP ? -kWheelLines : kWheelLines;
		clampOffset(t);
		AG_Redraw(t);
		return;
	}
	if (button != AG_MOUSE_LEFT)
		return;
	AG_WidgetFocus(t);
	const int line = lineAt(t, y);
	const Hit hit = hitInLine(t, line, x - kFrame - kPadX);
	const Uint32 now = AG_GetTicks();
	if (st.lastClick != -1 && std::abs(hit.index - st.lastClick) <= 1 &&
	    now - st.lastClickTime < static_cast<Uint32>(agMouseDblclickDelay)) {
		st.lastClick = -1;
		st.dragging = false;
		const int c = charAt(t, line, x - kFrame - kPadX);
		if (c != -1)
			selectWord(t, c);
		return;
	}
	st.lastClick = hit.index;
	st.lastClickTime = now;
	const bool shift = (AG_GetModState(t) & AG_KEYMOD_SHIFT) != 0;
	if (shift && hasSelection(st)) {
		const int from = selStart(st), to = selEnd(st);
		if (hit.index <= from)
			st.anchor = to;
		else if (hit.index >= to)
			st.anchor = from;
	}
	moveCaret(t, hit.index, hit.upstream, shift);
	st.dragging = true;
}

static void mouseButtonUp(void *obj, AG_MouseButton button, int, int)
{
	if (button == AG_MOUSE_LEFT)
		static_cast<KdxTextInput *>(obj)->state->dragging = false;
}

static void mouseMotion(void *obj, int x, int y, int, int)
{
	KdxTextInput *t = static_cast<KdxTextInput *>(obj);
	const State &st = *t->state;
	if (!st.dragging)
		return;
	const Hit hit = hitInLine(t, lineAt(t, y), x - kFrame - kPadX);
	if (hit.index != st.caret || hit.upstream != st.upstream)
		moveCaret(t, hit.index, hit.upstream, true);
}

static int lineHeightOf(const KdxTextInput *t)
{
	return std::max(1, AGWIDGET_FONT(t)->lineskip);
}

static void sizeRequest(void *obj, AG_SizeReq *r)
{
	KdxTextInput *t = static_cast<KdxTextInput *>(obj);
	int w = 0, h = 0;
	AG_PushTextState();
	AG_TextFont(AGWIDGET_FONT(t));
	AG_TextSize("0123456789", &w, &h);
	AG_PopTextState();
	r->w = 2 * kFrame + 2 * kPadX + kBarWidth + kLeastColumns * std::max(1, w / 10);
	r->h = 2 * kFrame + 2 * kPadY + t->state->rows * lineHeightOf(t);
}

static int sizeAllocate(void *obj, const AG_SizeAlloc *a)
{
	KdxTextInput *t = static_cast<KdxTextInput *>(obj);
	State &st = *t->state;
	if (a->w <= 2 * kFrame + 2 * kPadX + kBarWidth || a->h <= 2 * kFrame)
		return -1;
	st.lineHeight = lineHeightOf(t);
	t->visibleLines = std::max(1, (a->h - 2 * kFrame - 2 * kPadY) / st.lineHeight);
	if (a->w != st.laidOutW || t->visibleLines != st.laidOutRows) {
		relayout(t, true);
		showCaret(t);
	} else {
		updateRange(t);
	}
	placeBar(t, false);
	return 0;
}

static bool sameColor(const AG_Color &a, const AG_Color &b)
{
	return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

static void render(KdxTextInput *t, Line &l)
{
	State &st = *t->state;
	const std::u32string shown = st.text.substr(l.start, l.end - l.start);
	if (shown.find_first_not_of(U' ') == std::u32string::npos)
		return;
	AG_TextColor(&st.color);
	if (AG_Surface *s = AG_TextRender(toUtf8(shown.data(), shown.size()).c_str())) {
		l.surface = AG_WidgetMapSurface(t, s);
		l.rendered = shown;
		st.renders++;
	}
}

static void draw(void *obj)
{
	KdxTextInput *t = static_cast<KdxTextInput *>(obj);
	State &st = *t->state;
	clampOffset(t);
	KdxFill(t, t->wid.r, &AG_WCOLOR(t, AG_BG_COLOR));

	const int textX = kFrame + kPadX, textY = kFrame + kPadY;
	const int last = std::min(t->lineCount, t->offset + t->visibleLines);
	const AG_Rect inside = {kFrame, kFrame, t->wid.w - 2 * kFrame - (t->barShown ? kBarWidth : 0),
	                        t->wid.h - 2 * kFrame};
	AG_PushClipRect(t, &inside);

	const int from = selStart(st), to = selEnd(st);
	for (int i = t->offset; i < last && from != to; i++) {
		const Line &l = st.lines[i];
		if (to <= l.start || from >= l.end)
			continue;
		const int x1 = xIn(t, l, std::max(from, l.start)), x2 = xIn(t, l, std::min(to, l.end));
		KdxFill(t, textX + x1, textY + (i - t->offset) * st.lineHeight, x2 - x1, st.lineHeight,
		        &AG_WCOLOR(t, AG_SELECTION_COLOR));
	}

	const AG_Color &ink = AG_WCOLOR(t, AG_TEXT_COLOR);
	if (!sameColor(ink, st.color)) {
		dropSurfaces(t);
		st.color = ink;
	}
	AG_PushBlendingMode(t, AG_ALPHA_SRC, AG_ALPHA_ONE_MINUS_SRC);
	for (int i = t->offset; i < last; i++) {
		Line &l = st.lines[i];
		if (l.surface == -1)
			render(t, l);
		if (l.surface != -1)
			AG_WidgetBlitSurface(t, l.surface, textX, textY + (i - t->offset) * st.lineHeight);
	}
	AG_PopBlendingMode(t);

	// The focus shows only while the window has it as well.
	const bool focused = AG_WidgetIsFocused(t);
	const AG_Color *red = &AG_WCOLOR_FOCUSED(t, AG_LINE_COLOR);
	const int line = caretLine(t);
	if (focused && from == to && line >= t->offset && line < last)
		KdxFill(t, textX + caretX(t) - 1, textY + (line - t->offset) * st.lineHeight, kCaretWidth,
		        st.lineHeight, red);
	AG_PopClipRect(t);

	KdxFrame(t, t->wid.r, focused ? red : &AG_WCOLOR_DEFAULT(t, AG_LINE_COLOR));
	if (t->barShown)
		AG_WidgetDraw(t->bar);
}

static void init(void *obj)
{
	KdxTextInput *t = static_cast<KdxTextInput *>(obj);
	t->wid.flags |= AG_WIDGET_HFILL | AG_WIDGET_FOCUSABLE | AG_WIDGET_USE_TEXT;
	t->lineCount = t->visibleLines = 1;
	t->offset = 0;
	t->barShown = false;
	t->state = new KdxTextInput::State;
	t->state->lines.push_back({0, 0, -1, {}});
	AG_InitTimer(&t->state->repeat, "repeat", 0);
	t->bar = AG_ScrollbarNew(t, AG_SCROLLBAR_VERT, AG_SCROLLBAR_EXCL);
	t->bar->wid.flags &= ~AG_WIDGET_FOCUSABLE; // see KdxList
	AG_SetInt(t->bar, "min", 0);
	AG_BindInt(t->bar, "max", &t->state->barMax);
	AG_BindInt(t->bar, "visible", &t->state->barVisible);
	AG_BindInt(t->bar, "value", &t->offset);
	AG_SetEvent(t, "font-changed", [](AG_Event *event) {
		KdxTextInput *self = static_cast<KdxTextInput *>(AG_SELF());
		dropSurfaces(self);
		self->state->advances.clear();
		self->state->lineHeight = lineHeightOf(self);
		self->state->laidOutW = -1;
		relayout(self, false);
	}, nullptr);
	AG_AddEvent(t, "widget-gainfocus", [](AG_Event *event) { AG_Redraw(AG_SELF()); }, nullptr);
	AG_AddEvent(t, "widget-lostfocus", [](AG_Event *event) {
		KdxTextInput *self = static_cast<KdxTextInput *>(AG_SELF());
		stopRepeat(self);
		self->state->dragging = false;
		AG_Redraw(self);
	}, nullptr);
}

static void destroy(void *obj)
{
	delete static_cast<KdxTextInput *>(obj)->state;
}

static AG_WidgetClass *inputClass;

void KdxTextInputRegister()
{
	if (inputClass != nullptr)
		return;
	AG_WidgetClass *c = static_cast<AG_WidgetClass *>(AG_CreateClass(
	    "AG_Widget:KdxTextInput", sizeof(KdxTextInput), sizeof(AG_WidgetClass), 1, 0));
	c->_inherit.ver.cid = 0x35000002; // see KdxTitlebarRegister()
	c->_inherit.init = init;
	c->_inherit.destroy = destroy;
	c->draw = draw;
	c->size_request = sizeRequest;
	c->size_allocate = sizeAllocate;
	c->mouse_button_down = mouseButtonDown;
	c->mouse_button_up = mouseButtonUp;
	c->mouse_motion = mouseMotion;
	c->key_down = keyDown;
	c->key_up = keyUp;
	inputClass = c;
}

KdxTextInput *KdxTextInputNew(void *parent, int rows)
{
	KdxTextInputRegister();
	KdxTextInput *t =
	    static_cast<KdxTextInput *>(AG_ObjectNew(parent, nullptr, &inputClass->_inherit));
	t->state->rows = std::max(1, rows);
	return t;
}

std::string KdxTextInputText(const KdxTextInput *t)
{
	const std::u32string &s = t->state->text;
	return toUtf8(s.data(), s.size());
}

void KdxTextInputSetText(KdxTextInput *t, const std::string &utf8)
{
	State &st = *t->state;
	st.text = cleaned(fromUtf8(utf8));
	st.caret = st.anchor = static_cast<int>(st.text.size());
	st.upstream = false;
	st.goalX = -1;
	st.dragging = false;
	relayout(t, false);
	showCaret(t);
}

int KdxTextInputCaret(const KdxTextInput *t)
{
	return t->state->caret;
}

void KdxTextInputSelection(const KdxTextInput *t, int *start, int *end)
{
	*start = selStart(*t->state);
	*end = selEnd(*t->state);
}

int KdxTextInputLineStart(const KdxTextInput *t, int line)
{
	const State &st = *t->state;
	if (line < 0 || line >= static_cast<int>(st.lines.size()))
		return static_cast<int>(st.text.size());
	return st.lines[line].start;
}

AG_Rect KdxTextInputCaretRect(const KdxTextInput *t)
{
	KdxTextInput *self = const_cast<KdxTextInput *>(t); // advances are cached
	const State &st = *t->state;
	AG_Rect r;
	r.x = kFrame + kPadX + caretX(self) - 1;
	r.y = kFrame + kPadY + (caretLine(t) - t->offset) * st.lineHeight;
	r.w = kCaretWidth;
	r.h = st.lineHeight;
	return r;
}

AG_Rect KdxTextInputCharRect(const KdxTextInput *t, int index)
{
	KdxTextInput *self = const_cast<KdxTextInput *>(t);
	const State &st = *t->state;
	const int n = static_cast<int>(st.text.size());
	index = std::max(0, std::min(index, n));
	const int line = lineOf(st, index, false);
	AG_Rect r;
	r.x = kFrame + kPadX + xIn(self, st.lines[line], index);
	r.y = kFrame + kPadY + (line - t->offset) * st.lineHeight;
	r.w = index < n ? advanceOf(self, st.text[index]) : 0;
	r.h = st.lineHeight;
	return r;
}

void KdxTextInputCounts(const KdxTextInput *t, int *layouts, int *renders)
{
	*layouts = t->state->layouts;
	*renders = t->state->renders;
}
