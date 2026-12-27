# Agar GUI prototype: handover

Result of `docs/agar-gui-plan.md`, branch `agar-gui`, 2026-12-26.

The program is called `openkdx` since 2026-12-27: the binary, the name in
the menu bar, its messages and the names the scripts use. Until then it was
`kdx-agar`, which the plan, the notes files and the names of some folders on
the test machines still say. The source stays in `gui/agar`.

The prototype works headless on the G5 and on the G4 mini and looks like the
original client. The user runs it on a real screen on the G5 under `cocoa`
beside the original and reports back; the last report, of 2026-12-27, was on
the build with the menus, the new File Browser, the transfer blocks, the
welcome window and Private Messages. That round was done by three agents at
once; their own accounts, with more detail than this file, are
`notes-menus.md`, `notes-files.md` and `notes-status.md` beside it, and
`notes-input.md` is the account of the chat input written after it. This file
has the merged state.

What the screen shows and the headless captures do not: the captures are
drawn by the software driver, the screen by OpenGL, and Agar's two sets of
drawing functions do not cover the same pixels (see the findings). Draw
through `widgets/kdx_draw.hpp` and nothing else.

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
| Real client only, Connect window, Address Book | done; used on screen by the user | c10904f, c4195ea |
| Menus, File Browser with a context menu, transfer blocks, counters, welcome window, Private Messages, User List in colours | done; used on screen by the user, who reported the faults fixed below | c4195ea |
| Faults from that report: close box, File Browser jumping when dragged, a new folder that would not open, chat without users and server, no menu bar, chat input that does not wrap | fixed; none of the fixes seen on a screen yet | bd9e14c, 0a35a79, 2dda3e2, 4af262e, 964f183, 5ac686b |
| Trackers: Type pop-up in the Connect and Bookmark windows, the tracker window | done headless against the original tracker program; not seen on a screen | 489d584, bad804e, ec40e07 |

## Checked on screen by the user (2026-12-26)

- `sdl2gl`: looks fine.
- `cocoa`: windows have no system title bar, as intended. They could not be
  resized. A resize corner was added; it works, and so does the zoom box.
- Cmd+C and Cmd+V did not work. After a first fix, pasting from the text
  field's menu worked, so the system clipboard can be read.
- Typed text went to Terminal instead of the program. After a second fix,
  described under the Agar findings, the user reports that it works.
- Cmd+Q was missing. Added; tested with `--script quit`, not yet on screen.
- `cocoa`: dragging works. CPU use is 4% with the simulated chat running.
- `cocoa`: the File Browser's title bar stayed red for seconds after a switch
  to the chat window. Fixed and confirmed.
- 2026-12-27, `cocoa`, against a public server: the Connect window, a bookmark
  in the Address Book, the login, the chat with the server's welcome text, the
  user list, the file list and two finished downloads
  (`/home/sgr/kdxagar.png` on the owner's machine). The wishes that came back
  are the round described in the notes files: counters instead of the last
  transfer under the buttons, a cross in the close box, fewer buttons in the
  File Browser with the rest in a context menu, and transfers shown as the
  original shows them.

- 2026-12-27, `cocoa`, the build with the menus and the new windows, again
  against the public server and with the original beside it
  (`/home/sgr/kdxcompare.png`, `/home/sgr/kdx8.png`). What was wrong:
  - the close box had no cross (the zoom box had its plus, half as thick as
    in the captures): Agar's OpenGL fill, see the findings;
  - the File Browser jumped ahead of the pointer when dragged, other windows
    did not: the move was worked out from a position inside the window;
  - a folder made with Create Folder could not be opened, though the original
    client opened it: the original server's answer for an empty folder, see
    `docs/core.md`;
  - the chat window showed neither its users nor its server;
  - the menu bar had only the program's name where the original has File,
    Edit and Window;
  - a long line in the chat input scrolled sideways where the original's
    input wraps.
  The user did not report on the pop-up menus, the transfer blocks or the
  welcome window; the screenshots show them in use.

## Not verified

- Every fix for the report of 2026-12-27 has been seen only headless, and
  the OpenGL and AppKit parts cannot be run by the build user at all:
  - the cross in the close box, the thickness of the plus, and the small
    pictures drawn the same way: the arrows in File Transfers, the two icons
    under the buttons, the check mark in the path pop-up, the frames of the
    lists and menus;
  - dragging the File Browser, and every other window, by its title bar;
  - the menu bar: the four menus, each item, items greyed out (Disconnect
    without a connection, Close Window on the button bar), and the Command
    keys K, B, W, T, F, N, U and H with a window of ours in front;
  - Edit > Cut, Copy, Paste and Select All chosen with the pointer, in a text
    field and in the chat input;
  - the chat input (`KdxTextInput`; `notes-input.md` has the list of ten
    checks): frame, caret and selection under OpenGL, typing with a Russian
    layout, the system pasteboard, held keys, Return;
  - whether an ordinary text field takes Cyrillic from the keyboard under
    `cocoa` at all. By the source it does not (see the findings); the chat
    input does;
  - the tracker window against a real tracker: the groups, a click on a
    group, the servers with their dates, a double click on a server, the
    context menu, the tracker's welcome text in the welcome window, the
    window's close box; the Type pop-up in the Connect and Bookmark windows.

- `cocoa`: copying into other programs and typing after a return with Cmd+Tab
  were on the list for the check that the user answered with "it works", but
  not confirmed one by one.
- Speed on the 1.42 GHz G4 on a real screen. Headless it is measured, see
  Timing.
- Modern macOS and 10.5.8.
- In the Connect, Bookmark and message windows: Tab between fields, Escape,
  the password as asterisks. The windows were used on screen, but not reported
  on one by one.
- Everything of the round of 2026-12-27 has been seen only in headless
  captures under `sdl2fb`. Under `cocoa` these need checking; the notes files
  have the long lists:
  - menus: the Commands menu opens under its button and a context menu at the
    pointer, not first somewhere else; the pointer and the arrow keys
    highlight; Return and Escape act on the menu; a click elsewhere or Cmd+Tab
    closes it; a right click and a Control+click both open one in the Address
    Book, the File Browser, the User List and File Transfers; after a choice
    the keyboard is in the window that the choice opened;
  - File Browser: the path pop-up; typing, Return and Escape in Rename, Create
    Folder, the info window and the Delete question; Copy Name, then a paste
    into another program; the chooser on a real home folder, with names that
    have accents;
  - User List: icons and colours of other clients on a real server;
  - the welcome window appears without taking the keyboard from the window
    that has it;
  - title bars: the cross and the plus are sharp;
  - File Transfers: Delete and Backspace on a selected block, the wheel, the
    processor use during a large download;
  - Private Messages: Return sends, the Messages button counts unread
    messages, a double click in the User List opens the conversation;
  - the line under the buttons: the two counters, and "connecting..." while a
    slow server answers.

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

The program starts with only the button bar and nothing connected. The
`Connect...` button opens the Connect window; Disconnect is in the Commands
menu, under the connection's name. With Type set to Tracker the Connect
window opens the tracker window instead, which lists a tracker's groups and
servers over a connection of its own; a double click on a server there logs
in as a guest. Under `cocoa` there is a menu bar, and its Command keys work
under every driver. Chat, User List and File Browser appear
when a login succeeds, and the welcome window if the server has a text. They
stay, emptied, after a disconnect; every button opens its window without a
connection as well. A failed connection is shown in a message window titled
"KDX".

```
build/gui/agar/openkdx --driver cocoa
build/gui/agar/openkdx --driver cocoa --server kdx.example.org:10700 \
      --login NAME --password TEXT --name "Shown Name"
```

Options:

- `--server HOST[:PORT]` connects at start without asking, as if it had been
  typed into the Connect window, with `--login` and `--password`. It takes
  `HOST`, `HOST:PORT` or `[IPV6]:PORT` (`kdx::parseAddress`); the port
  defaults to 10700, an empty login means the guest account.
- `--name` is the name shown to other users, for every connection. Without it
  the core uses the login.
- `--address-book FILE` is the bookmarks file, loaded once at start and saved
  after every change. The default is `kdx::defaultAddressBookFile()`, on the
  Mac `~/Library/Application Support/openkdx/address-book.txt`. Headless runs
  must always give a scratch file.
- `--script-address HOST:PORT` is the address the scripts `connect` and
  `addressbook` type into the windows.

A connection is called by the Connect window's Name, or the bookmark's name,
and otherwise by `host:port` with the port always written, as the original
does. The line under the buttons shows the number of connections and of
running transfers, and "connecting..." while a login is under way.

### Headless scripts

They send pointer and key events through the driver and write one capture per
step.

| Script | Needs | Does |
|---|---|---|
| `windows` | nothing | opens windows from the button bar, focus, close, zoom, resize, drag; presses Refresh and Download in the empty File Browser and Refresh in News, opens Transfers and the Address Book; closes the main window, so the last step leaves no capture |
| `clipboard` | nothing | copy, cut and paste in the chat input |
| `input` | nothing | the chat input in a window of its own, 56 steps with checks of text, caret and selection: wrapping, the scrollbar, a word too wide, Cyrillic, every caret key, selection by keys and pointer, the clipboard to and from a text field, resizing, Return, focus, a held key, 3000 characters |
| `tracker` | `TRACKER=HOST:PORT` for `run-scripts.sh` (it passes `--script-address` and `KDX_SCRIPT_SERVER`); skipped without | the Type pop-up, a tracker's eight groups, an empty group, a fed list of servers, the context menu, Add Bookmark, a double click that logs in at the test server, a tracker bookmark, the close box, the tracker opened from the Address Book, a tracker that refuses |
| `quit` | nothing | Cmd+Q; one capture, more mean that it failed |
| `shortcuts` | nothing | Command with K, W, B, T, F, N and U, each checked by the window it opens or closes; Command+W on the button bar, which must stay; the Edit menu's commands called as the menu calls them |
| `connect` | `--script-address` | Connect..., types the address, Return, login, Disconnect from the Commands menu, opens the window again and closes it with Escape |
| `connect-fail` | nothing | 127.0.0.1:1, where nobody listens: message, closed with Escape; then `host:99999`: message over the Connect window, closed with Return, Connect window closed with Escape |
| `addressbook` | `--script-address` | New, fills the Bookmark window, Save, Edit, renames, Return saves, double click connects, Disconnect, Delete, Save of an empty bookmark (message). Prints the address book file without its passwords after the login and after the delete |
| `menus` | `--script-address` | the Commands menu by pointer and by keys, Escape, a click outside, a second click on the button; the Address Book's menu by right click and by Control+click, on a row and on the empty area; one menu replacing another; a connection made and ended through the menus; a menu over another window, at the screen edge and taller than the screen; Cmd+Q with a menu open, so the last step leaves no capture |
| `browse` | `--server` | selects `downloads`, Return opens it, double click on `mac`, Parent, downloads `index.html`, Refresh, Parent, opens the folder with the Cyrillic name with Return |
| `list` | `--server`, `--path "/downloads/big list"` | wheel, arrow keys, Page Down, End, Home, the scroll bar in 5000 rows; then the root and Return on `downloads` |
| `fileops` | `--server`, `--login admin --password adminpw` | the File Browser's context menu on a file, a folder and the empty area (it prints each menu's items); Create Folder, a refused one and its message, Rename, an upload folder and its mark, the chooser with an unreadable folder, an upload, Select for Move/Alias, Move into, Alias into, Get Info and a rename from it, Copy Name pasted into the chat, a download by double click, the path pop-up, a listing that fails, Delete with Cancel and confirmed. Two steps feed data that the test server cannot send (a drop box, aliases). The server's files end as they began |
| `users` | `--server`, a second user online | the User List with two users, selection, double click, the menu by right click and by Control+click; then rows fed with other colours |
| `chat` | `--server` | Return sends, a long line that wraps in the input and is sent, Disconnect, a line sent offline, the Connect window filled from `--server`, Return reconnects |
| `transfers` | `--server`, `--login admin --password adminpw` | a running download of the 256 MB `footage.mov`, a second one, the context menu, Cancel Transfer, Delete removes the block, an upload, a download that fails, a list long enough to scroll, Clear Finished |
| `greeting` | `--server` | the welcome window after the login, the wheel, a narrower window, typing in the chat meanwhile, Disconnect, a second login under another name, the close box |
| `messages` | `--server`, `--name openkdx`, three other users | a private message arrives and is counted on the Messages button, the window, a reply, a second sender, a conversation opened from the User List, nothing in the chat, sending offline, a new login |
| `news` | `--server`, newsgroups | opens News, a message, the other group |
| `real` | `--server` | only what works on any server: the first folder, the first file, a chat line, News, 12 seconds for whatever arrives, Disconnect, a line offline |

`gui/agar/tools/run-scripts.sh BUILD_DIR OUT_DIR [SCRIPT...]` starts a test
server, runs all of them or the ones named, with the other users that `users`
and `messages` need, prints one line per script with its exit status and
leaves the captures and each log in `OUT_DIR/SCRIPT`. An exit status of 0
proves little: the captures are the evidence.

The test server: `gui/agar/tools/test-server.sh DIR [PORT]` fills `DIR/root`
the first time (folders, files of several sizes made sparse, `downloads/big
list` with `item 0001.dat` to `item 5000.dat`, a Cyrillic name) and starts
`$KADEXD` (default `~/kadextest/out/kadexd`) on 127.0.0.1, port 10777 unless
given, with the accounts `guest` (no password) and `admin` (password
`$ADMIN_PASSWORD`, default `adminpw`) and a welcome text of several lines.
A guest may list, get info and download there; creating, renaming, moving,
deleting and uploading need `admin`. It prints how to stop it. The server
starts without newsgroups and neither `kdx-cli` nor kadex's command-line
client can make one; for the `news` captures two were made with a helper
outside the repository (`~/kdx-agar/kadexd-test/mkgroup` on the G5) and filled
with `kdx-cli post`.

```
gui/agar/tools/test-server.sh ~/kdx-agar/srv 10777
S=~/kdx-agar/shots; mkdir -p $S/home
HOME=$S/home gui/agar/tools/run-headless.sh build 1280x900 --script connect \
      --shot-dir $S --address-book $S/book.txt --script-address 127.0.0.1:10777
HOME=$S/home gui/agar/tools/run-headless.sh build 1280x900 --script browse \
      --shot-dir $S --address-book $S/book.txt --server 127.0.0.1:10777
```

Downloads go to `$HOME/Downloads`, which is made if it is missing; set `HOME`
to keep test runs out of the real one.

Static build: the same with `-B build-static -DKDX_AGAR_STATIC=ON`.

Local machine, core only: `cmake -S . -B build && make -C build -j1`, then
`ctest`. The core and its tests are described in `docs/core.md`.

Staged for the console user: `/Users/Shared/openkdx-20261227` on the G5
holds the current static build, its assets and `kdx-cli`. Older folders were
left as they were: `/Users/Shared/kdx-agar-20261227b`, the last build under
the old name, `/Users/Shared/kdx-agar-20261227`, the build the user reported
on on 2026-12-27, `/Users/Shared/kdx-core-20261226`, from before the
menus, and `/Users/Shared/kdx-agar-20261226`, the one with the simulated
server.
The binary contains Agar but still needs these from `/opt/local/lib`: SDL2,
freetype, fontconfig, jpeg 8, png16, z, intl, iconv. The mini has all of them.

```
cd /Users/Shared/openkdx-20261227
./openkdx --driver "sdl2gl(width=1280:height=900)"
./openkdx --driver cocoa
./openkdx --driver "sdl2gl(width=1280:height=900)" --bench 200
```

## Screenshots

In `docs/agar-gui/shots/`, all 1280x900 from the G5 under `sdl2fb`. They were
taken with the simulated server, before the program started without a
connection; none shows the Connect window or the Address Book.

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

The same on the G4 mini (1.42 GHz), with the static build made on the G5 and
the real client connected to a test server on the same machine:

| Case | ms per frame |
|---|---|
| button bar only, nothing connected | 3.9 |
| Chat, User List and File Browser, 7 entries | 24.5 |
| the same with 5000 entries, 14 visible | 33.4 |

After the round of 2026-12-27, the same machine and build method, every
window redrawn in every frame:

| Case | ms per frame |
|---|---|
| button bar only, nothing connected | 3.8 |
| connected, server without a welcome text: Chat, User List, File Browser, 7 entries | 23.9 |
| the same with 5000 entries, 18 visible, with icons | 36.9 |
| connected, with the test server's welcome window (11 lines of 64 columns) | 45.2 |
| the same with 5000 entries | 57.9 |

The welcome window alone costs about 21 ms there: it is all text, and text is
what the software path is slow at (below). A window is redrawn only when
something in it changes, so this is the cost of a frame in which everything
changed, not of every frame.

With the chat window as it is since 2026-12-27 (users on its right, the
wrapping input, text in the fixed-width face), same machine and method:

| Case | ms per frame |
|---|---|
| button bar only, nothing connected | 3.8 |
| connected, with the test server's welcome window | 46.6 |
| the same with 5000 entries | 59.5 |

All twenty scripts ran on the G4 without error (`run-scripts.sh`, with the
binary that is staged for the user). The `tracker` script reaches the
original tracker program on the development host through an ssh tunnel
between the two loopback interfaces; a listing takes 1.2 to 2.5 seconds from
the G5 that way and 2.5 to 4.2 from the G4, which is the tunnel, not the
program, and is why that script waits nine seconds for a tracker.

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

Against the original (`/home/sgr/kdx.png`, `kdx2.png`, `kdx3.png`, `kdx5.png`
and `kdx6.png` on the owner's machine). The owner's rule: the overall feel
counts, the original's choices are preferred where usability does not suffer,
and an exact copy is not required. The notes files list more, with reasons.

- The Commands menu shows one connection, with Welcome Text and Disconnect
  under its name; the original lists connections, each with a submenu. It has
  no Connect To, Voice Controls, Settings or Show My Address, no icons and no
  shortcuts.
- Menus: a one-pixel red frame where the original's is heavier; the item under
  the pointer is highlighted in the red of the focused title bar. The click
  that closes a menu also acts on what it lands on.
- The Connect window's `Type:` pop-up has Server and Tracker; the original's
  has more kinds, which the core cannot reach. The Bookmark window has the
  pop-up too.
- The tracker window: the groups take a fixed part at the top, where the
  original has a divider to drag; a click on a group lists its servers; a
  double click on a server logs in as a guest at once, and the context menu
  offers the Connect window and a bookmark instead. What the original does
  on those clicks was not seen. The tracker's welcome text shares the one
  welcome window with the server's.
- The menu bar's contents are ours: only the titles of the original's menus
  (File, Edit, Window) are known. The keys are Command with the letters the
  original's Commands menu shows with Control.
- The chat window has no Chat List button and no Topic; the core has only
  the public chat.
- The Address Book has New, Edit, Connect and Delete as buttons under the list
  as well as in a context menu; the original has only the menu.
- In the original a single click on a bookmark connects. Here a single click
  selects, because the buttons act on the selection; a double click or Return
  connects. `Connect` opens the Connect window filled from the bookmark, as the
  original's Connect command does, and a login from there counts for the
  bookmark.
- The Address Book shows only Name and Type. The original has Connects and
  Last Connect further right, reached with a horizontal scroll bar; `KdxList`
  cannot scroll sideways, and both columns do not fit in the original's
  width. The file keeps both values.
- The Bookmark window has only Name, Address, Login and Password; the
  original's has more options (windows to show, connect at startup,
  encryption of file transfers).
- The Connect window keeps what was typed in it, so that a failed attempt can
  be corrected; `--server` fills it as if typed.
- The line under the buttons has the original's two counters, with icons of
  our own, and says "connecting..." during a login, which the original does
  not.
- The file window has no folder tree; its rows are compact, where the
  original's are tall; Download and Upload are buttons at the right of the
  control row; Delete asks first; "Launch Program" is left out; files to
  upload are chosen in a window of ours, not the system's.
- The User List has no row for the connection and no "Show All Servers".
- File Transfers: an arrow of our own on the first line instead of a file
  icon and a ball; a failure in light red; Clear Finished also removes failed
  and cancelled transfers.
- The welcome window is wider than the original's for the same 64 columns, and
  its text cannot be selected.
- Private Messages: unread messages are counted in the Messages button's
  label where the original has a light; the input is two lines; own lines
  say "You".
- Title bars have the cross and the plus, not the original's minus and striped
  box.
- A refused command is shown where the user is looking: in a message window
  for what they asked for in a window (folder commands, a private message, a
  news post), in the News window for its lists, and as a notice in the chat
  for the rest, which includes what the program asks for by itself at a login.
- If the address book cannot be read at start, it is not saved during that
  run, so that the file is not replaced by an empty book; the message says so.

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
- `drv_gl_common.c:1410` and `:1428`: the OpenGL drivers (`cocoa`, `sdl2gl`)
  fill a rectangle as a polygon from `x` to `x + w - 1` and from `y` to
  `y + h - 1`, and the projection has no half-pixel shift
  (`drv_gl_common.c:164`). The last column and row are left out, and a
  rectangle one pixel wide or high is not drawn at all. The software drivers
  fill what was asked. `drv_gl_common.c:931`: lines go from one whole
  coordinate to another, on the edges between pixels, so the row they light
  is the graphics card's choice. `widgets/kdx_draw` fills one pixel more
  under OpenGL and makes lines and frames of such fills. Blits of surfaces
  are exact under both.
- `editable.c:741`: `WrapAtChar()` wraps at a space only if the word after it
  ends in another space or a line break and does not fit. The last word of a
  text is never wrapped and a word longer than the line is never broken, so
  a multi-line `AG_Textbox` cannot serve as a wrapping input; in read-only
  views `setTextView()` appends a space.
- `drv_sdl2_common.c:1890` and `:1497`: all pending events are handled before
  queued focus changes are applied. If a click on an unfocused window arrives
  as one batch, for example during a slow redraw, the button release is lost
  and the button stays pressed. Seen with synthetic events only.
- `button.c:307`: `KeyDown()` locks the state variable twice and unlocks it
  once. Found by reading, not tested.
- `stylesheet.c:231`: wrong length when a comment is removed from a line, so
  `kdx.css` keeps comments on lines of their own. Found by reading.
- `editable.c:1519`: Return is reported when the key comes up, and the field
  reports it whether or not the key went down in it. When a Return closes the
  message window, the field under it that gets the focus reports the Return
  again, so the Connect window connected again and the message came back.
  `onReturn()` in `ui.hpp` ignores a Return that did not go down in the field.
  Seen headless; with the check the message closes.
- `label.c:217`: `AG_LabelSizeHint()` has no effect on a label with fixed text.
  The caption column of the Connect window is a box with a size hint instead.
- `box.c:529`: a homogeneous box gives its children their width without the
  spacing and then adds it, so with spacing the last child sticks out. Found by
  reading; the dialog buttons use boxes of fixed width instead.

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
- `drv_sdl2_common.c:1513`, `keyboard.c:537`: the single-window drivers hand
  every key to every visible window, and widgets with
  `AG_WIDGET_UNFOCUSED_KEYDOWN` get it whether or not their window has the
  focus. `onKey()` checks the focus.
- `stylesheet.c:517`: `AG_Box > "name"` matches a widget by its object name and
  its parent's class. `kdx.css` styles the dialog captions (`form-label`) and
  the default button's frame (`default-button`) that way.
- Not Agar: `std::ifstream` in the program made the G5 print "pointer being
  freed was not allocated" several times, presumably GCC's static libstdc++
  meeting the system one that Cocoa loads. The program uses stdio.

Behaviours to know:

- `drv_cocoa.m:597`: the cocoa driver takes events from AppKit itself. One
  without a window, a click in the menu bar among them, is passed on with
  `[NSApp sendEvent:]`, so menus track normally (and block Agar's loop while
  open). A key event for one of our windows is not passed on (`:725`), so
  AppKit never sees a key equivalent of a menu item: every key a menu shows
  is bound with `AG_BindGlobalKey()` as well (`top_menu.cpp`).
  `global_keys.c:189` matches a binding if any of its modifier bits is
  held, so Command+Option+H would run the Command+H binding too.
- `drv_cocoa.m:286`: Agar learns of a moved window from AppKit's
  notification, and a position in a mouse event is relative to the window as
  it was when the event was made. A window must not be moved by such a
  position: see `mouseMotion()` in `kdx_titlebar.cpp`.

- `keymap.c:54` with `drv_cocoa.m:765`: the cocoa driver sends a character
  outside ASCII without a key symbol, and the text field's insert gives up
  without one. By the source, then, `AG_Textbox` takes no Cyrillic or
  accented letter from the keyboard under `cocoa`; not tried on a screen.
  `KdxTextInput` inserts the character whatever the key. If the finding
  holds, the Connect, Bookmark, Rename and Create Folder fields need the same
  treatment (see the open issues).
- A window made by a member of `App` outlives `App`: Agar hides it in
  `AG_DestroyGraphics()`. A handler on the window's own events must not
  reach the member then; `TrackerWindow` clears a pointer in its destructor.

More findings from the round of 2026-12-27 are in the notes files, with file
and line: Agar refuses to focus any window while a modal one exists, shown or
not (`window.c:1339`); `AG_Box` handles button presses itself, so the handler
that `makeWindow()` puts on a window's body never runs (`box.c:154`); Control
with M or H arrives as Return or Backspace under `cocoa` (`drv_cocoa.m:760`)
and Control+K is bound to "kill" in text fields (`keymap.c:790`), which is why
the menus show no shortcuts.

Fonts: `assets/fonts` holds DejaVu Sans, regular and bold, for everything, and
DejaVu Sans Mono Bold for the welcome window, the chat text and the chat
input, with their licence. The notes of
the `status` task describe an earlier state with Agar's `monoalgue`, which has
Latin only and is found only where Agar is installed; the bundled face also
has Cyrillic, Greek, box-drawing and shade characters.

## Open issues, most important first

1. Timing on the G4 on a real screen. The headless figures are under Timing;
   if `sdl2fb` or `sdl2gl` is too slow there, start with the text blit above.
2. Windows resize only from the bottom right corner, and under `cocoa` the
   pointer does not change there.
3. In Cocoa mode window positions assume a screen of about 1280x900, and Agar
   places windows relative to the main display only.
4. One connection at a time: `App` owns one client, and Connect while
   connected replaces the connection. The original keeps several, each with
   its own chat and file windows, which is why its windows name the
   connection. Ours name it too, but the windows are single.
5. Text fields other than the chat input are Agar's. If they take no
   Cyrillic under `cocoa` (see the findings), a field of one line built on
   `KdxTextInput` should replace them; a name with such letters can be
   pasted meanwhile.
6. A right click on the desktop of the single-window drivers opens Agar's own
   menu. `!bgPopup` in the driver options turns it off.
7. The Commands menu has no submenus and no shortcuts (see the findings), and
   no Settings: the core cannot yet set the user's name, colours or icon after
   the login.
8. Of the original we still lack: the chat list with rooms and topics (the
   core has only the public chat); the folder tree of the file window; the server's picture at the top of the
   button bar (the core does not read message 106); the minus and striped
   boxes in the title bars; "Show All Servers" in the User List.
9. The core gives no times for transfers. The GUI measures from the first
   event it reads, so a transfer that is over before the GUI looks shows at
   least one second, as the original does.
10. `kdx::Failure` does not say which item a command was about, so a message
    cannot name the file.
11. Move, Alias and Delete take one item at a time; folders cannot be
    downloaded or uploaded (the core has neither).
12. No keyboard shortcuts for Get Info, Rename or Delete in the File Browser.
13. News' Post button does nothing yet.
14. Private Messages counts a conversation as read when it is selected in the
    open window, even if other windows cover it.
15. kadexd lists an alias as a plain file, so the alias icons and the alias
    info were checked with data fed by the script; the core's side was checked
    against the original server (`docs/core.md`).
16. The handler on the window body in `makeWindow()` is dead code (see the
    findings) and can go once the focus behaviour has been seen on screen.
17. The tracker window: the tracker's welcome text replaces the server's in
    the one welcome window; the groups' part cannot be made taller; a
    bookmark made from a listed server keeps its number, not a name.
18. `KdxTextPane` does not skip its own scrollbar when it handles the wheel
    (`notes-input.md`), so a notch over the bar scrolls four lines.

## Code map

`App` owns the client and the windows and turns core events into calls on
them. Each window is a struct with its widgets and an `apply()` per event. The
only place where the core's threads meet the GUI is `App::onNotify()`, which
Agar runs on the GUI thread when the client's descriptor is readable. `core/`
does not mention Agar.

`Options` holds the command line. `App` always makes the real client
(`kdx::makeClient()`); the simulated one is left out of the build (core option
`KDX_BUILD_FAKE_CLIENT`). Remote paths stay `kdx::Path`, a list of names;
`kdx::formatPath()` is used only for the path label, because a name may
contain a slash.

Refused commands (`kdx::Failure`) go through `App::report()`, which decides
where each kind is shown.

The core has no event for "connecting", so `App` keeps the state of the
connection itself: idle, connecting or connected, and the number of sessions
it gave up (Disconnect, or a new connection over an old one) whose
`Disconnected` has not arrived yet. A session's events come in order and each
session that began ends with exactly one `Disconnected`, so while that number
is above zero the events belong to an old session: a `Connected` is ignored
and a `Disconnected` only empties the windows. `App` also remembers which
bookmark the session, the Connect window and the Bookmark window came from,
and corrects those indices when a bookmark is deleted.

| File | Contents |
|---|---|
| `app.cpp` | the client, the address book (`kdx::AddressBook`), the connection state, where events and refusals go, the Address Book's actions |
| `toolbar.cpp` | the button bar and the line with the counters |
| `commands_menu.cpp` | the Commands menu |
| `top_menu.cpp` | the commands of the menu bar and their Command keys, one table for both |
| `server_window.cpp` | the Connect and the Bookmark window, one struct with a `Kind` |
| `address_book_window.cpp` | the Address Book and its context menu |
| `message_window.cpp` | the "KDX" message window (`App::showMessage()`), the question with Cancel, the wording of refusals |
| `file_browser.cpp` | the file window: control row, list, context menu and its commands |
| `info_window.cpp`, `prompt_window.cpp`, `local_chooser.cpp` | Get Info, the one-field dialog of Rename and Create Folder, the chooser of a local file to upload |
| `user_list.cpp` | `UserRows`, users in their colours with their icons, used by the User List window and by the chat window |
| `transfers_window.cpp` | File Transfers: rates, times and the wording of each block |
| `greeting_window.cpp` | the welcome window |
| `tracker_window.cpp` | the tracker window; `App` keeps a second client for it |
| `messages_window.cpp` | Private Messages |
| `chat_window.cpp`, `news_window.cpp` | the other windows |
| `icons.cpp` | the list icons and a surface from a user's icon |
| `ui.cpp` | window, button and dialog helpers; `onKey()` and `onReturn()`; text wrapping |
| `script.cpp`, `headless.cpp` | the headless scripts, captures and `--bench` |
| `widgets/` | `KdxList` (rows with icons and colours), `KdxMenu`, `KdxPopupButton`, `KdxTransferList`, `KdxTextPane`, `KdxTextInput` (the chat input), `KdxStatusLine`, `KdxTitlebar`, `KdxResizeCorner`; `kdx_text` caches rendered text, `kdx_icons` holds the arrows and the server icon, `kdx_draw` has the fills, lines and frames that are the same under every driver |
| `platform/` | Cocoa glue for the Mac: activation and idle waiting, window frames, the menu bar, the clipboard |
| `tools/test-server.sh`, `tools/run-scripts.sh` | kadexd with a test tree, and all scripts in one run |
