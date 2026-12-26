# Agar GUI prototype: handover

Result of `docs/agar-gui-plan.md`, branch `agar-gui`, 2026-12-26.

The prototype works headless on the G5 and looks like the original client.
The user has run it on a real screen under `sdl2gl` and `cocoa`; nothing has
run on the G4.

## Milestones

| | State | Commit |
|---|---|---|
| M0 skeleton | done | a105f2a |
| M1 core and fake client | done; committed before M0, whose build needs it | 062a016 |
| M2 skin | done | b67c894 |
| M3 windows | done | 6027a1f |
| M4 title bar | done; dragging tested with synthetic events only | d3b30b6 |
| M5 list | done | 19f8fe5 |
| M6 Cocoa and timing | partly: there is no G4 timing because `ssh mini` refused the connection on each of three tries | b8f6393 |
| Stretch: News, File Transfers | done | bd2ff76 |
| M7 cleanup and handover | done | the commit with this file |

## Checked on screen by the user (2026-12-26)

- `sdl2gl`: looks fine.
- `cocoa`: windows have no system title bar, as intended. They could not be
  resized. A resize corner was added, not yet checked on screen.
- Cmd+C and Cmd+V did not work. After a first fix, pasting from the text
  field's menu worked, so the system clipboard can be read.
- Typed text went to Terminal instead of the program. After a second fix,
  described under the Agar findings, the user reports that it works.
- Cmd+Q was missing. Added; tested with `--script quit`, not yet on screen.
- `cocoa`: dragging works. CPU use is 4% with the simulated chat running.
- `cocoa`: the File Browser's title bar stayed red for seconds after a switch
  to the chat window. Fixed, not yet checked on screen.

## Not verified

- `cocoa`: the resize corner and the zoom box. Both now size the window through
  AppKit (`KdxCocoaSetGeometry()`), which has only been compiled. The rest of
  the resizing code is the same for all drivers and is tested by `--script
  windows`.
- `cocoa`: copying into other programs and typing after a return with Cmd+Tab
  were on the list for the check that the user answered with "it works", but
  not confirmed one by one.
- Speed on the 1.42 GHz G4, so the goal "runs acceptably on a G4" is open.
- Modern macOS and 10.5.8.

## Build and run

G5, from a copy of the repository in `~/kdx-agar`:

```
export PATH=/opt/local/bin:$PATH
cmake -S . -B build -DCMAKE_C_COMPILER=/opt/local/bin/gcc-mp-16 \
      -DCMAKE_CXX_COMPILER=/opt/local/bin/g++-mp-16
make -C build -j2
(cd build && ctest)
gui/agar/tools/run-headless.sh build 1280x900 --shot out.png
gui/agar/tools/run-headless.sh build 1280x900 --script NAME --shot-dir DIR
gui/agar/tools/run-headless.sh build 1280x900 --bench 200
```

Scripts: `browse`, `chat`, `windows`, `list` (with `--path "/downloads/big
list"`), `news`, `transfers`, `clipboard`, `quit`. They send pointer and key events through the
driver and write one capture per step. The last step of `windows` closes the
main window, so it ends without a capture. `quit` leaves one capture; more mean
that Cmd+Q failed.

Static build: the same with `-B build-static -DKDX_AGAR_STATIC=ON`.

Local machine, core only: `cmake -S . -B build && make -C build -j1`, then
`ctest`. Both tests pass here and on the G5. ThreadSanitizer was clean here.

Staged for the console user: `/Users/Shared/kdx-agar-20261226` on the G5 (the
static build and its assets). It was run headless from that path.
The binary contains Agar but still needs these from `/opt/local/lib`: SDL2,
freetype, fontconfig, jpeg 8, png16, z, intl, iconv. Whether the mini has all
of them was not checked.

```
cd /Users/Shared/kdx-agar-20261226
./kdx-agar --driver "sdl2gl(width=1280:height=900)"
./kdx-agar --driver cocoa
./kdx-agar --driver "sdl2gl(width=1280:height=900)" --bench 200
```

## Screenshots

In `docs/agar-gui/shots/`, all 1280x900 from the G5 under `sdl2fb`:

| File | Shows |
|---|---|
| `start.png` | the staged build after start |
| `browse-selected.png` | black text on the yellow selection |
| `chat.png` | messages sent with Return and with the button, word wrap, a user joining |
| `two-windows.png` | focused and unfocused title bar |
| `closed.png`, `reopened.png` | the close box hides a window, the toolbar shows it again |
| `zoomed.png` | the zoom box |
| `resized.png` | a window made larger with its corner |
| `list-5000.png` | the end of a list of 5000 rows |
| `cyrillic.png` | a Cyrillic file name |
| `news.png`, `transfers.png` | the stretch windows |

## Timing

On screen, run by the user from the staged folder on the G5 (2.3 GHz, GeForce
6600), `sdl2gl`, 1280x900, default folder: 24.91 ms per frame. This includes
the buffer swap; whether the swap waits for the display was not checked.

Headless with SDL's dummy driver, so without any cost of showing the picture.
`--bench 200`, G5, `sdl2fb`, 1280x900, four windows open:

| Case | ms per frame |
|---|---|
| 15 entries, 14 visible | 15.7 to 17 |
| 5000 entries, 14 visible | 17.9 |
| 4 entries | 11.1 |
| chat log of 50 lines (one full page) | 24.5 |
| chat log of 500 lines | 26.8 |

The cost follows the amount of visible text, not the number of rows. In a
sampling profile about 80% of the time was Agar's per-pixel text blit, 43% of
it in `AG_GetColor32`. `AG_SDL2_SoftBlit_NoColorkey` (`gui/drv_sdl2_common.c`,
line 381) converts every pixel through generic colour functions, so a direct
path for 32-bit surfaces in the port should help most. `sdl2gl` and `cocoa` do
not use this code.

## Deviations from the plan

- Selected text inside text fields is dark red, not yellow. `AG_Editable` has
  one text colour, and white on yellow is unreadable.
- The toolbar has a title bar like every other window, as the plan says. The
  original shows a server banner there.
- The resize corner has a faint mark; the original shows none. Without it there
  would be no hint under `cocoa`, which cannot change the pointer.
- Buttons have straight bevels; the original's are slightly irregular.
- News has only the two buttons that can be read in the reference image.
- Extra option `--path` (folder to open first), used for the long list.
- The chat log keeps the last 500 lines.

- System clipboard and Command shortcuts were added, although section 4 of the
  plan leaves the clipboard out, because the user reported them missing.

## Agar 1.7.1 findings

Line numbers are from the 1.7.1 source, directory `gui/`.

Bugs:

- `table.c:965`: `AG_TableClear()` is `AG_TableBegin()` and returns with the
  table locked. The program aborts later, in `AG_DestroyGraphics()`.
- `drv_sw.c:245`: moving a window to the right leaves one column of old
  pixels. `window.c:1431`: restoring a maximised window leaves most of it on
  screen. Our title bar repaints the desktop after both.
- `window.c:690`: the background of a window without a title bar starts one
  row above the window.
- `window.c:2196`: top padding of a window makes its children shorter but does
  not move them.
- `inline_primitive.h:937`: `AG_DrawRectOutline()` draws its right and bottom
  lines one pixel outside the rectangle.
- `drv_sdl2_common.c:1890` and `:1497`: all pending events are handled before
  queued focus changes are applied. If a click on an unfocused window arrives
  as one batch, for example during a slow redraw, the button release is lost
  and the button stays pressed. Seen with synthetic events only.
- `button.c:307`: `KeyDown()` locks the state variable twice and unlocks it
  once. Found by reading, not tested.
- `stylesheet.c:231`: wrong length when a comment is removed from a line, so
  `kdx.css` keeps comments on lines of their own. Found by reading.

- `drv_sdl2_common.c:905`: the SDL2 drivers report Command as `AG_KEY_LGUI`,
  which `AG_KeyboardUpdate()` does not count as a modifier, while the macOS key
  table in `keymap.c:767` expects Meta. Cmd+C types a "c". Our SDL event filter
  renames the key.
- `drv_cocoa.m:1752`, `drv_sdl2gl.c:769`, `drv_sdl2fb.c:1813`: no clipboard
  functions, so copy and paste stay inside the program. We fill these slots.

- `drv_cocoa.m:438`: the driver never makes the process a foreground
  application. Without an application bundle its windows take clicks, but the
  keyboard stays with the program that was active before. We call
  `TransformProcessType()` and activate the program at the start.
- `drv_cocoa.m:783`: modifier keys are tracked per window, from the events that
  window receives, so a key released in another program stays pressed. We post
  the current state whenever a window of ours gets the keyboard. Found by
  reading.

- `window.c:997`: a focus change does not mark the window for redraw, only
  tells its widgets. Under multi-window drivers a window that loses the focus
  keeps its old look until something else redraws it. Our title bar asks for
  the redraw.

- `drv_cocoa.m:1482`: `COCOA_MoveResizeWindow()` places the top left corner and
  then calls `setContentSize:`, which as far as we know keeps the bottom left
  one, so the window would move up when it grows. We set the whole frame.
- `drv_cocoa.m:474` and `window.c:1822`: maximising uses the full display from
  the top, so a borderless window ends up with its title bar behind the menu
  bar. We use the visible part of the screen. Both found by reading.
- `drv_cocoa.m:1587`: pointer shapes are not implemented.

Behaviour to know:

- `widget.c:1359`: a widget whose child has the focus counts as focused, so
  focusing it again does nothing. A scrollbar inside a custom widget must not
  be focusable.
- `window.c:1608`: under multi-window drivers `AG_WindowMove()` leaves wrong
  widget coordinates until the system reports the move, so a zero move must
  not be sent.
- `window.c:3093`: fonts set on `AG_Window` in a style sheet have no effect.
- `label.c:410`: a new label text does not redo the layout.
- A textbox without a binding holds 63 bytes.
- Agar recognises a widget by the high byte of its class ID, so custom classes
  need an ID between 0x31 and 0x35 there.
- A click raises a window only if it focuses a widget.

## Open issues, most important first

1. The rest of the on-screen checks, listed under "Not verified".
2. Timing on the G4. If `sdl2fb` or `sdl2gl` is too slow there, start with the
   text blit above.
3. Windows resize only from the bottom right corner, and under `cocoa` the
   pointer does not change there.
4. In Cocoa mode window positions assume a screen of about 1280x900, and Agar
   places windows relative to the main display only.
5. The path label is up to 2 pixels taller for some names, which shifts the
   list below it.
6. Buttons without a function yet: Commands, Address Book, Messages, Upload,
   New Folder, Rename, Delete, Search, Get Info, Move, Alias, Launch, Rooms,
   Topic, Post.
7. There is no menu bar, so no Edit or application menu.
8. A right click on the desktop of the single-window drivers opens Agar's own
   menu. `!bgPopup` in the driver options turns it off.

## Code map

`App` owns the client and the windows and turns core events into calls on
them. Each window is a struct with its widgets and an `apply()` per event. The
only place where the core's threads meet the GUI is `App::onNotify()`, which
Agar runs on the GUI thread when the client's descriptor is readable. `core/`
does not mention Agar.
