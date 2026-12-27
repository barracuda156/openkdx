# openkdx Agar GUI prototype: implementation plan

> The program this plan calls `kdx-agar` is named `openkdx` since 2026-12-27.

Written 2026-12-25. Executor: a fresh Claude session with no memory of the
assessment that led here. Reviewer: a later session that checks the result
against section 9. The user runs the on-screen checks in section 8.

Read sections 1 to 5 before writing code. Work through section 7 in order.

## 1. Goal

A runnable GUI client prototype for openkdx, in the look of the original
Haxial KDX client, built on the Agar toolkit, driven by a fake backend.

It must show that:

- the KDX skin can be reproduced in Agar closely enough to be recognisable;
- the GUI sits on a GUI-less core interface, with core events crossing to the
  GUI thread through a file descriptor;
- it runs acceptably on a 1.42 GHz G4.

Not in this plan: the real protocol core (Twofish, handshake, records), any
network code, sound, preferences storage, packaging as an .app bundle.

## 2. Decisions already made (do not reopen)

- Toolkit: Agar 1.7.1. GUI language: C++17 calling Agar's C API directly. No
  C++ wrapper class hierarchy over Agar widgets.
- Core is C++ and has no GUI dependency. More than one GUI may exist later, so
  nothing from Agar may appear in `core/`.
- Prototype under Agar's single-window drivers (`sdl2gl` on screen, `sdl2fb`
  headless). The shipping mode is borderless native windows under the `cocoa`
  driver with our own title bar widget. Milestone M6 prepares that; it is
  verified by the user, not by the executor.
- Primary target: macOS 10.6.8 PowerPC. Secondary: modern macOS, 10.5.8.

## 3. Environment

- Local machine (Linux x86_64) holds the repo at `/home/sgr/barracuda/kdx`.
  It has no SDL2, FreeType or Agar development files, so the GUI cannot be
  built here. `core/` and its tests must build and pass here.
- `ssh g5`: dual G5, 10.6.8 PPC. Agar is installed (`port agar @1.7.1`,
  drivers `cocoa`, `sdl2fb`, `sdl2gl`, `sdl2mw`; threads; kqueue). Compilers:
  `/opt/local/bin/gcc-mp-16`, `g++-mp-16`. Also cmake 3.31, GNU make 3.81,
  pkg-config. Build the GUI here, in `~/kdx-agar` (rsync the repo there,
  excluding `kadex/ sysroot/ dist/ run/ .git/`). `-j2` is allowed on this host.
- `ssh mini`: Mac mini G4 1.42 GHz, one core, 10.6.8. No Agar port. It has
  SDL2, FreeType, fontconfig, libpng, libjpeg-turbo, gettext-runtime, libiconv.
  Used only for timing, with a binary built on the G5 that links Agar statically.
- The ssh user is not the console user on either Mac, so nothing can open a
  window. All executor checks are headless (section 6). If `g5` is unreachable,
  finish what can be done locally, record it in the handover, and stop.
- Do not use sudo, do not install or modify ports, do not touch `mbp`.
- Local builds use `-j1`. Ask the user before any build expected to take more
  than a few minutes.
- Reference image of the original client: `/home/sgr/en11ordiy4kh1.png`
  (2x scale, do not commit it). Earlier renders of our test:
  `gui/agar/spike/out-default.png`, `gui/agar/spike/out-lucida.png`.
- Agar reference: 98 man pages are installed on the G5 (`man AG_Table`).
  The 1.7.1 source is `/opt/local/var/macports/distfiles/agar/agar-1.7.1.tar.gz`
  on the G5; unpack a copy in a scratch directory to read it.
- Starting material in `gui/agar/spike/`: `kdxlook.cpp` (working test: three
  windows, table, socket sink, capture), `cocoa_idle.m`, `cursorshim.c`.
  Move what is reused to its final place and delete `spike/` in M7.

## 4. Verified facts about Agar 1.7.1

All of these were checked on the G5 or in the 1.7.1 source on 2026-12-25.

Build and API
- `agar-config --cflags` / `--libs` give working flags. Static libraries
  `libag_gui.a` and `libag_core.a` are installed in `/opt/local/lib`.
- Define `_USE_AGAR_TYPES` before including Agar headers.
- Agar headers compile warning-free as C++17 with `-Wall -Wextra`.
- Event, timer and sink handlers must name their `AG_Event *` parameter
  `event`: the accessor macros (`AG_PTR(n)`, `AG_SELF()`) hardcode that name.
  Non-capturing lambdas work as handlers.
- C++ on 10.6 with gcc 16 needs `-static-libstdc++ -static-libgcc`.
- `agDriverOps` is the driver class; its name is `agDriverOps->name`.
- `AG_InitGraphics("sdl2fb(width=1060:height=760)")` selects driver and size.
- A window with `AG_WINDOW_MAIN` ends `AG_EventLoop()` when closed.

Event loop
- `AG_AddEventSink(AG_SINK_READ, fd, 0, fn, "%p", arg)` works for sockets and
  pipes in the standard `AG_EventLoop()`.
- The `cocoa` driver polls without sleeping (99% CPU idle, confirmed by the
  user). `cocoa_idle.m` adds a spinner that waits in AppKit up to 10 ms when
  nothing is pending; confirmed to bring idle to 2%. Install it only when the
  driver is `cocoa`.
- SDL2 drivers sleep 1 ms per idle iteration (about 3% of a G5 core).

Windows and styling
- Agar creates its own title bar (`AG_Titlebar`) only under single-window
  drivers. Its layout is fixed: caption at the left, three buttons at the
  right. It cannot give the KDX layout (close box left, centred caption).
- Title bar dragging: single-window drivers use `AG_WM_MoveBegin(win)` /
  `AG_WM_MoveEnd(win)` (`gui/drv_sw.h`); multi-window drivers must call
  `AG_WindowMove(win, dx, dy)`.
- `cocoa`: `AG_WINDOW_NOBORDERS` gives a borderless NSWindow.
- Styles: `AG_SetStyle(widget, "attr", "value")`, inherited by children for
  colours and fonts. `AG_LoadStyleSheet(NULL, path)` replaces the default
  sheet completely, so a custom sheet must be complete. The default sheet is
  `/opt/local/share/agar/style.css` (BSD licence); selectors are documented at
  its top. Lookup takes the first matching block.
- Setting a font family or bold weight on a whole window breaks the title bar
  button and scrollbar arrow glyphs (they come from Agar's own font). Set fonts
  per widget class in the sheet and leave `AG_Scrollbar` on the default font.
- State suffixes: `color#focused`, `color#disabled`, `color#hover`. An
  unfocused window's title bar uses the `#disabled` colour. A widget can ask
  `AG_WindowIsFocused(win)`; windows get `window-gainfocus` and
  `window-lostfocus` events.

Text
- The bundled font `algue` has no Cyrillic. Agar has no per-glyph fallback.
- Fonts are found by file name in the font path: `<family>.ttf`,
  `<family>-bold.ttf`, `<family>-italic.ttf` (also `.otf`). Add a directory
  with `AG_ConfigAddPathS(AG_CONFIG_PATH_FONTS, dir)`. Otherwise fontconfig is
  queried by family name (`"Lucida Grande"` bold renders Cyrillic on the G5).

Widgets
- `AG_Table`: columns, sorting, popup menu, polling mode, and row
  double-click through `AG_TableSetFn(t, AG_TABLE_FN_ROW_DBLCLICK, ...)`.
  Cell text is rendered once and cached, in one colour: there is no separate
  colour for selected rows.
- `AG_Console` does not word-wrap. Use a multi-line read-only `AG_Textbox`
  with `AG_TEXTBOX_WORDWRAP` for the chat log.
- No system clipboard in the `cocoa` and SDL2 drivers (copy and paste work
  inside the app only). No native menu bar, no drag-and-drop, no Retina
  handling, no dead keys or input methods in `cocoa`. Leave all of these.

## 5. Layout and architecture

```
CMakeLists.txt
core/include/kdx/      client.hpp, events.hpp, event_queue.hpp
core/src/              event_queue.cpp, fake_client.cpp
core/tests/            plain executables registered with CTest
gui/agar/src/          main.cpp, app, skin, one file per window
gui/agar/src/widgets/  kdx_titlebar (M4), kdx_list (M5)
gui/agar/src/platform/ cocoa_idle.m
gui/agar/assets/       kdx.css, fonts/
gui/agar/tools/        cursorshim.c, run-headless.sh
docs/agar-gui/         handover.md, shots/*.png
```

Targets: static library `kdxcore`; executable `kdx-agar`, built only when
`agar-config` is found. Option `KDX_AGAR_STATIC=ON` links the Agar `.a` files.
No dependencies beyond Agar and what it already pulls in. No test framework.

Core interface (provisional, keep it small):

- `kdx::Client` is an abstract class. Commands (`connect`, `disconnect`,
  `sendChat`, `listDir`, and what the windows need) return at once.
- Results arrive as `kdx::Event` values (a `std::variant` of plain structs
  such as `ChatLine`, `DirListing`, `UserListChanged`, `TransferProgress`,
  `Disconnected`) on a thread-safe queue.
- `notifyFd()` returns the read end of a non-blocking pipe that becomes
  readable when events are queued. `poll(Event &)` pops one without blocking.
- `kdx::makeFakeClient()` returns an implementation with its own worker
  thread: a small fake folder tree, a user list, chat lines arriving on a
  timer, one simulated transfer. No real network.
- Core threads never call Agar. The GUI registers `notifyFd()` as a read sink,
  drains the queue on the GUI thread and updates widgets there.

GUI structure: one `App` object owns the client and the windows. Each window
is a plain struct with its widgets and a function that applies an event. No
global state other than what Agar requires.

## 6. Headless verification

Build on the G5 and run under SDL's dummy video driver:

```
gcc-mp-16 -O2 -dynamiclib $(sdl2-config --cflags) cursorshim.c \
    $(sdl2-config --libs) -o cursorshim.dylib
SDL_VIDEODRIVER=dummy DYLD_INSERT_LIBRARIES=$PWD/cursorshim.dylib \
    ./kdx-agar --driver "sdl2fb(width=1060:height=760)" --shot out.png
```

The shim is needed because the dummy driver has no cursor, which Agar treats
as fatal. It is a test tool; never load it in a normal run.

Capture, as in `kdxlook.cpp`:
`AGDRIVER_SW_CLASS(agDriverSw)->videoCapture(agDriverSw)` then
`AG_SurfaceExportPNG()`. Copy PNGs back and look at them with the Read tool.

`kdx-agar` options to implement:

- `--driver SPEC`: Agar driver string. Default: Agar's own choice.
- `--shot FILE [--after MS]`: capture after MS (default 1500) and exit.
- `--script NAME`: run a fixed scenario through the same code paths the
  widgets call (open a folder, select a row, send a chat line, close a
  window), capturing a numbered PNG after each step into `--shot-dir DIR`.
- `--bench N`: render N full frames back to back and print milliseconds per
  frame. `AG_WindowDrawQueued()` is frame-paced and skips clean windows, so
  it cannot be timed. Do what it does internally (`gui/window.c`):
  `AG_BeginRendering(drv)`, `AG_WindowDraw(win)` for each window,
  `AG_EndRendering(drv)`.

`gui/agar/tools/run-headless.sh` wraps the environment variables.

No window may be opened by the executor. Do not try to reach the window server.

## 7. Milestones

Each milestone ends with its checks passing and one commit (section 10).

### M0. Skeleton
- CMake project as in section 5. `core/` builds locally and on the G5.
- G5 configure line:
  `cmake -S . -B build -DCMAKE_C_COMPILER=/opt/local/bin/gcc-mp-16 -DCMAKE_CXX_COMPILER=/opt/local/bin/g++-mp-16`.
  The `.m` file is Objective-C compiled by `gcc-mp-16`; if CMake's OBJC
  language support misbehaves on 10.6, compile it as a C source with
  `-x objective-c`.
- `kdx-agar` opens one empty window under `sdl2fb`.
- Check: local `ctest` passes (may be empty); G5 build has no warnings;
  `--shot` writes a PNG.

### M1. Core interface and fake client
- `event_queue`, `Client`, events, `makeFakeClient()` as in section 5.
- Tests: queue ordering across threads; the pipe becomes readable on push and
  is drained by `poll`; the fake client answers `listDir` and emits chat.
- Check: `ctest` passes locally and on the G5. No Agar include under `core/`.

### M2. Skin
- Bundle DejaVu Sans regular and bold from the upstream release
  (dejavu-fonts 2.37) as `gui/agar/assets/fonts/dejavu-sans.ttf` and
  `dejavu-sans-bold.ttf`, with their licence file. Register the directory.
- `kdx.css`: complete sheet based on Agar's default. Bold DejaVu for labels,
  buttons, tables and text fields. Starting palette, to be refined by eye
  against the reference image: desktop black; window background about
  rgb(48,48,48); list and chat panes slightly darker with a dark border;
  focused title bar about rgb(158,32,20); unfocused title bar dark grey;
  selection about rgb(248,208,64); text near white; beveled grey buttons.
- The assets directory is found relative to the executable, with an
  `--assets DIR` override.
- Check: screenshot with a button, a table with a selected row, a text field
  holding Latin, accented and Cyrillic text. All glyphs render; scrollbar
  arrows are not boxes.

### M3. Windows on the fake client
Required windows, laid out as in the reference image:
- Toolbar: the command buttons (Commands, Connect..., Address Book,
  Messages, File Transfers, File Browser, Chat, News, User List, Exit) and a
  status line. Buttons show or raise the matching window; Exit quits.
- File Browser: path label; table Name / Size / Modified; folders marked as
  in the reference; Up, Refresh, Open work against the fake tree
  (double-click opens too); the other buttons exist and do nothing.
- Public Chat: wrapped read-only log, input field, Send (Return also sends),
  lines from the fake client appear as they arrive, newest visible.
- User List: one column of names from the fake client, updated on change.

Use `AG_Table` here; light text on the yellow selection is accepted until M5.
- Check: `--script browse` and `--script chat` produce step screenshots that
  show the listing changing and chat lines arriving through the notify pipe.

### M4. KDX title bar
- Custom widget `KdxTitlebar`: close box at the left, centred bold caption,
  zoom box at the right, red when its window has focus, dark grey otherwise.
- All windows are created with `AG_WINDOW_NOTITLE` and get this widget as
  their first child. Close box hides the window (the Toolbar can show it
  again); for the main window it quits. Zoom box toggles maximise.
- Dragging moves the window under single-window drivers.
- Check: screenshot with two windows, one focused; `--script windows`
  shows hide and re-show working. Dragging is a user check (section 8).

### M5. KDX list
Black text on the yellow selection cannot be had from `AG_Table`.
- Write `KdxList`, a custom widget for the file, user and (later) news
  lists: header row, columns with fixed or fill width, rows of strings, single
  selection drawn yellow with black text, keyboard up/down/page, mouse wheel,
  double-click and Return events, a vertical `AG_Scrollbar`. Cache rendered
  text; draw only visible rows.
- Replace `AG_Table` in the File Browser and User List.
- If this exceeds a reasonable share of the session, stop, keep `AG_Table`,
  and record the state in the handover. M6 and M7 do not depend on it.
- Check: `--script browse` screenshots show black text on the selected row;
  a 5000-row listing scrolls and `--bench` time does not grow with row count.

### M6. Cocoa mode and timing
- When the driver is `cocoa`: install `cocoa_idle`, create windows with
  `AG_WINDOW_NOBORDERS` as well, and make `KdxTitlebar` drag by calling
  `AG_WindowMove()` with the pointer delta from the press position. The
  executor cannot run this; keep the driver-specific code small and isolated.
- `--bench 200` headless (`sdl2fb`) on the G5, then on the mini with a
  `KDX_AGAR_STATIC=ON` build copied over (check `otool -L` against what the
  mini has before copying). Record milliseconds per frame for both.
- Stage a console build for the user in `/Users/Shared/kdx-agar-YYYYMMDD` on
  the G5 (binary, assets, world-readable).
- Check: both timings recorded; staged folder runs headless from that path.

### M7. Cleanup and handover
- Delete `gui/agar/spike/`. Update the Layout table in `README.md`.
- Add build artefacts to `.gitignore`.
- Write `docs/agar-gui/handover.md` (section 9) and commit the final
  screenshots under `docs/agar-gui/shots/`.

Stretch, only if everything above is done: News window (groups, messages,
body) and File Transfers window (progress bars from the simulated transfer).

## 8. On-screen checks for the user

From the staged folder on the G5 console:

```
./kdx-agar --driver "sdl2gl(width=1280:height=900)"
./kdx-agar --driver cocoa
```

1. `sdl2gl`: windows look like the reference; title bars drag; lists select,
   scroll and open folders; chat lines arrive; typing and Return send.
2. `cocoa`: borderless windows with KDX title bars; dragging by the title
   bar works; idle CPU in Activity Monitor stays in low single digits.
3. Report `--bench 200` under `sdl2gl` on the G5 and, if convenient, the mini.

## 9. Handover for review

`docs/agar-gui/handover.md`, short, containing:

- per milestone: done, partly done or not done, with the reason;
- exact build and run commands used on each host;
- the list of screenshots and what each shows;
- bench numbers (host, driver, window size, ms per frame);
- every deviation from this plan and why;
- Agar bugs or surprises found, with file and line in the 1.7.1 source;
- open issues, ordered by importance.

The review will check: the acceptance checks of each milestone against the
screenshots and commands; that `core/` has no Agar dependency and builds
locally; thread discipline (no Agar calls off the GUI thread); code size and
structure; that claims in the handover are backed by a command or an image.
State plainly what was not verified.

## 10. Working rules

- Follow the user's global instructions (minimal comments, `-j1` locally,
  commit trailer `Assisted-by: <your model name> <noreply@anthropic.com>`).
- Work on a new branch `agar-gui`. One commit per milestone. Do not push.
  Stage files by explicit path; `kadex/` must stay untracked.
- Do not edit `kdxproto/`, `tools/`, `research/`, `tests/` or the protocol docs.
- Keep commit bodies for explanation; keep source comments minimal.
- If a milestone is blocked, write down what blocks it and move to the next
  one that does not depend on it. Do not work around a blocker by changing a
  decision in section 2.

## 11. Defaults chosen in this plan (the user may change before the run)

- CMake as the build system.
- DejaVu Sans font files committed to the repo (about 1.4 MB).
- Commits on branch `agar-gui`, one per milestone, not pushed.
- Our own screenshots committed under `docs/agar-gui/shots/`.
- Required windows: Toolbar, File Browser, Public Chat, User List. News and
  File Transfers are stretch.
- Executable name `kdx-agar`, namespace `kdx`, library `kdxcore`.
