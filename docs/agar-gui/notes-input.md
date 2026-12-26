# KdxTextInput: the wrapping text input

A text field of several lines for the chat and Private Messages, written
because Agar's multi-line editable cannot wrap the word being typed. It is not
yet used by any window; the coordinator puts it into the chat window.

Files: `gui/agar/src/widgets/kdx_text_input.hpp` and `.cpp`, class
`AG_Widget:KdxTextInput`, id `0x35000002`. The `input` script in `script.cpp`
tries it in a window of its own.

## What it does

- `KdxTextInputNew(parent, rows)` asks for `rows` lines of its font and fills
  the width (`AG_WIDGET_HFILL`). It can take the focus; a click focuses it.
- The text is one paragraph. A line breaks after the last space that fits; a
  word wider than the line breaks at the edge. The space of a break ends its
  line. Widths are measured per character, so any font works.
- More lines than rows: a vertical scrollbar as in `KdxTextPane`, and the
  caret's line is kept in view. Without it the text has the full width.
- Keys: Left, Right, Up, Down, Home, End, Backspace, Delete; Shift extends
  the selection. Select All, Copy, Cut, Paste with Command on the Mac and
  Control elsewhere, as `AG_Editable` (`keymap.c:766`). Typing replaces the
  selection. Held keys repeat.
- Mouse: a click places the caret, dragging selects, a double click selects a
  word, Shift with a click extends the selection, the wheel scrolls.
- Return and keypad Enter post `"input-return"` on key down and insert
  nothing. Tab and Escape are left to Agar.
- Line breaks, tabs and other control characters in pasted or set text become
  spaces; CR LF becomes one space.
- Look from `kdx.css` (`KdxTextInput`): the pane's font and colours, a one
  pixel frame in `line-color`, red (`line-color#focused`) while it has the
  focus, a red caret two pixels wide that does not blink, the selection filled
  in `selection-color`.
- Each wrapped line is rendered once. After a change, a line whose text is the
  same keeps its surface, whatever its position. Typing a character renders
  only the lines it changed.
- One layout per change; two when the scrollbar comes or goes, because it
  takes width.

For checks the header also has the caret, the selection, the start of a line,
the caret's and a character's rectangle, and counters of layouts and rendered
lines. `lineCount`, `visibleLines`, `offset` and `barShown` are public.

## Decisions where the brief was silent

- Spaces at a break may hang past the edge, as in most editors. A caret after
  them is drawn at the edge.
- End goes after the line's last character, space included, and the caret
  stays at the end of that line, not at the start of the next. A click right
  of a line's end and Up or Down onto a line's end do the same. Home goes to
  the start of the line.
- Up in the first line goes to the start of the text, Down in the last line
  to its end, as on the Mac.
- Without Shift, Left and Right with a selection go to its start or end; Up
  and Down start from its start or end.
- Shift with a click extends from the end of the selection farther from the
  click.
- The caret is hidden while there is a selection, as on the Mac. It would also
  vanish on the selection, which has the same red.
- The selection is `#9c1f14`, as `AG_Editable` in this skin. The text stays
  green on it.
- Frame and caret are red only while the widget has the focus and its window
  is the focused one (`AG_WidgetIsFocused()`), the same test as the title
  bar's. The `#focused` state alone stays set in a window in the background
  (`widget.c:1969`).
- A double click selects a run of one kind: letters, digits, `_` and anything
  outside ASCII; other ASCII; or spaces. So "dog," gives "dog".
- Return or Enter with Command or Control does nothing. Under Cocoa Control+M
  arrives as Return.
- On the Mac, Command or Control with Left or Right goes to the line's start
  or end, as in `AG_Editable` (`keymap.c:768`).
- The wheel scrolls three lines, the bar's arrows one. Clicks on the bar are
  left to the bar.
- A held key repeats with Agar's delay and rate. Any key that comes up ends
  the repeat, as `AG_Editable`'s main timer does, so a missed release cannot
  type on. Paste repeats; Select All, Copy, Cut, Home and End do not.
- Paste with an empty clipboard does nothing; with a selection it deletes it,
  as `AG_Editable`.
- Copy and paste use the driver's clipboard if `agClipboardIntegration` is
  set and the driver has the functions, otherwise `agEditableClipbrd`, as
  `copyToClipboard()` and `AG_Editable` do. So text moves both ways between
  this field and the textboxes.
- The scrollbar's thumb is square when a proportional one would be shorter
  than the bar is wide, as in `KdxList`. With three rows its track is 17
  pixels, so it moves only a few pixels. The original's field has the same
  short bar.
- The hidden scrollbar gets a zero size instead of `AG_WidgetHide()`, which
  would update the whole window (`widget.c:1717`).
- The field asks for the width of 12 digits plus the bar.
- No length limit. The caller cuts what the protocol cannot take.

## Agar 1.7.1 findings

Line numbers are from the 1.7.1 source, in `gui/` unless the path says `core/`.

- Key repeat: the drivers drop the system's repeats (`drv_cocoa.m:709`,
  `drv_sdl2_common.c:1071`). `AG_Editable` repeats a key itself with widget
  timers: `agKbdDelay` (250 ms), then every `agKbdRepeat` (30 ms)
  (`gui.c:191`, `editable.c:1373` to `1395`, `editable.c:638`). The widget
  does the same.
- `editable.c:1387`: the arrow keys fall through into `default` without a
  `break`, so a held arrow has two repeat timers and moves twice as fast as
  other keys. Found by reading.
- `core/event.c:1152` to `1169` (the kqueue event loop, used on the Mac): all
  timers that fired are run one after the other. If one of them deletes
  another that fired in the same batch, that one still runs, and if it
  returns an interval it is armed again. `AG_DelTimer()` has already taken it
  off its object's list (`core/timeout.c:258`), so nothing can stop it after
  that. Seen once in a run of all scripts: the `input` script's step timer
  released a held key, and the repeat went on typing. The widget's tick now
  does nothing once the repeat was stopped. `AG_Editable`'s tick has no such
  check.
- `keymap.c:54`: `Insert()` gives up when the key symbol is 0. Cocoa sends
  every character outside ASCII with `AG_KEY_NONE` (`drv_cocoa.m:765`). So
  under `cocoa` a textbox should take no Cyrillic or accented letters from the
  keyboard. This widget inserts the character whatever the key. Found by
  reading; not tried on a screen.
- The SDL2 drivers take the character from the key symbol through X11 tables
  (`drv_sdl2_common.c:1099`, `drv_sdl_keysyms.c:333`) and ignore
  `SDL_TEXTINPUT`. A non-Latin layout cannot type under `sdl2fb` or `sdl2gl`,
  in this widget or in a textbox. Found by reading.
- Cocoa reports Command, Control, Option and Shift as the right-hand keys
  (`drv_cocoa_keymap.h:97` to `100`). Keypad Enter arrives as
  `AG_KEY_RETURN` (`drv_cocoa_keymap.h:83`), Backspace as 0x7f mapped to
  `AG_KEY_BACKSPACE`.
- `drv_cocoa.m:878`: on `FOCUS_OUT` the driver leaves `agWindowFocused` as it
  was. After a switch to another program the focused look (title bar, and now
  this frame and caret) may stay. Found by reading.
- `font_ft.c:684` and `:913`: rendering applies kerning, measuring does not,
  and `AG_TextSize()` adds one pixel and any overhang. The widget measures a
  character's advance as the width of it twice less the width of it once.
  With a font that kerns, the caret would drift from the drawn glyphs.
- `mouse.c:303` to `311`: a button press goes to the children under the
  pointer first, and then to the parent as well. A widget with a scrollbar
  inside must ignore presses on it. `KdxList` does; `KdxTextPane` does not,
  see below.
- `editable.c:1190`: when the caret is left of the view, a single-line
  textbox scrolls only until the caret is at its left edge. After a long text
  is replaced by a short one at once, the field looks empty. Seen in the
  test textbox in `input-34` to `input-42`; the cause found by reading.

## Verified, and how

On the G5, built with gcc-mp-16 without warnings. Headless under `sdl2fb`,
1280x900.

`input` script: 56 steps, exit 0, and every capture looked at. Each step
that changes the text or the caret checks the text, the caret, the
selection and that the caret's line is in view, and aborts on a mismatch.
`out.log` prints every check. What the checks and the captures show:

- a sentence typed into three lines, each break after a space, one layout
  per key, three lines rendered;
- one more character: one layout, one line rendered;
- more lines than rows: the scrollbar, scrolled to the caret; one extra layout
  for the key that brought the bar;
- the wheel scrolls up three lines, Right brings the caret back into view, the
  bar's up arrow scrolls one line;
- a word wider than the field breaks at the edge;
- Cyrillic typed as Cocoa sends it, over a Select All;
- `KdxTextInputSetText()` with CR LF and a tab: spaces, caret at the end;
- Left, Up, Up, Up in the first line, End (the caret stays at the end of the
  first line), Down, Home, Right, Down, Down in the last line, Right at the
  end; Up and Down keep the column within one character; caret moves render
  nothing;
- Shift with Left, Up, Home and End, Left collapsing, a click, a drag over two
  lines, a double click on a word, Shift with a click;
- Select All, Copy into the textbox, Copy in the textbox and Paste here, Cut a
  word, Paste at the end, Paste with Command through SDL and the renaming of
  the key in `mac_clipboard.m`;
- Backspace and Delete at both ends, typing over a selection;
- the window 90 pixels narrower (four lines, bar) and 250 wider (two lines,
  no bar);
- Return and keypad Enter: the label shows the text, the handler empties the
  field; Command+Return does nothing; Tab and Escape change nothing;
- focus to the textbox (black frame, no caret) and back;
- a key held for 800 ms: 15 letters (the key down and 14 repeats), none after
  the release;
- 3000 characters: 40 keys typed in the middle took 5 to 19 ms in all on the
  busy G5, one layout each, and at most three lines were rendered.

Headless there is no system clipboard ("kdx-agar: no system clipboard"), so
copy and paste went through `agEditableClipbrd`. The pasteboard functions in
`mac_clipboard.m` were not run by these tests.

With the final build, `run-scripts.sh` with a test server on port 10781 ran
`windows`, `clipboard`, `input`, `chat` and `messages`. All exited 0, and
their captures show what `handover.md` says the scripts do.

## What only a real screen can show

Under `cocoa` (OpenGL), which could not be run here:

1. The frame is one pixel on all four sides, black, and red with the focus,
   with no corner missing. The caret is two pixels wide and a full line high.
   Selection blocks of adjacent lines meet without a gap, and nothing shows
   below the last row.
2. The text sits where the caret and the selection expect it; the selection
   lies under the selected characters.
3. Typing Cyrillic with a Russian layout. Typing it into a textbox, to see
   whether the finding above is right.
4. Command+A, C, X, V; text copied here pastes into another program and the
   other way round. Command+C and V with the Russian layout (probably like
   the textboxes: they arrive as Cyrillic letters).
5. A held letter, Backspace and arrow repeat, and stop on release and on
   Command+Tab.
6. Return and keypad Enter; Tab moves the focus on; Escape.
7. After Command+Tab to another program: does the red frame stay, like the
   title bar?
8. Double click speed: Agar's limit is 250 ms (`gui.c:193`).
9. The wheel and the bar's arrows; dragging a selection past the top or the
   bottom scrolls a line per pointer move.
10. Speed on the G4 with a long text.

## Open issues

- With a font that kerns, positions drift (see the findings). The first
  glyph's negative left bearing, if any, is not allowed for.
- Under the SDL2 drivers non-Latin layouts cannot type (Agar).
- No undo, no moves by word, no Page Up and Page Down, no context menu.
- The selection keeps its colour when the field loses the focus; the Mac greys
  it.
- Not timed on the G4.

## Found in the base

- `KdxTextPane` handles the wheel without checking where the pointer is, so
  over its scrollbar one notch scrolls four lines: one by the bar, three by
  the pane (`mouse.c:303`). Found by reading.
