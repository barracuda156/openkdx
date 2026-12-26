# Pop-up menus: notes of the "menus" task

2026-12-26. Builds without warnings on the G5 (gcc-mp-16). Everything below
was seen headless under `sdl2fb`; nothing was run under `sdl2gl` or `cocoa`.

## What changed

- `widgets/kdx_menu.cpp`: the real pop-up menu (it was a placeholder).
  `kdx_menu.hpp` keeps every old declaration and gains three things: an
  overload `KdxMenuPopup(..., minWidth)`, and for the scripts `KdxMenuWidget()`
  and `KdxMenuItemRect(label, &rect)`.
- `commands_menu.cpp`: `App::showCommands()` opens the Commands menu under the
  Commands button, at least as wide as the button.
- `address_book_window.cpp`: a right click, or a click with Control, on the
  list opens a menu. On a row it has Connect, Edit..., Delete, a separator and
  New Bookmark...; on the empty area only New Bookmark.... Each item calls the
  same `App` function as the button of that name. The buttons stay.
- `app.hpp`: `App::linked()`, true while a connection exists or is being made.
- `kdx.css`: a `KdxMenu` block right after `KdxResizeCorner`.
- `script.cpp`: helpers, the four disconnect steps, and the new script `menus`.
  `button()` now keeps the driver's button state (`AG_Mouse::btnState`) up to
  date, as the real drivers do before they hand an event on. The menu needs it
  to tell a press from a release (see "A button toggles its menu").

## The Commands menu

From the top: the connection, a separator, Connect..., Address Book, Messages,
File Transfers, File Browser, Chat, News, User List, a separator, About, Exit.
The connection line is "(not connected)" (disabled). With a connection, or
while one is being made, it is the connection's name (disabled, as a heading)
followed by Disconnect. Each window item does what its button does. About
shows a three-line text in the "KDX" message window.

## How the menu works

One Agar window with one `KdxMenu` widget. The window has `NOTITLE`,
`NOBORDERS`, `NORESIZE`, `NOMOVE`, `NOBACKGROUND` and `KEEPABOVE`; under
`cocoa` that makes it a borderless native window. It is made at the first
pop-up and is only hidden after that, never destroyed. Every menu reuses it.

Why one window that is kept:

- The `cocoa` driver queues focus events with a pointer to the Agar window
  (`drv_cocoa.m:351` and `:364`). `COCOA_CloseWindow()` (`drv_cocoa.m:1180`)
  does not remove the queued events of the window it closes, and Agar frees the
  window right after (`window.c:2517`). A new window per menu would leave such
  pointers behind. Agar's own pop-ups avoid this only because they never take
  the focus.
- It costs nothing to show again. Under `cocoa` each Agar window is an
  NSWindow with its own OpenGL context.

Why not Agar's `AG_PopupMenu` (`menu.c:333`): its windows are `MODAL` and
`DENYFOCUS`. Without the focus they get no keys, so there is no arrow-key
navigation. They are also styled through `AG_MenuView`, so the frame,
separators and check column would need restyling. Finally, Agar keeps a hidden
one cached until the next pop-up. A hidden `MODAL` window still makes
`AG_WindowFocus()` refuse every other window under multi-window drivers (see
the findings). That last point was found by reading, not tested.

Opening a menu (`KdxMenuPopup`):

1. A new pop-up closes the open one.
2. The items are measured with the widget's font. Labels wider than 360
   pixels are shortened with "...".
3. The position is the widget's corner plus (x, y), in Agar's screen
   coordinates. Under multi-window drivers that is the window position plus
   `rView`. The menu is then moved left and up as far as needed to stay inside
   the usable screen. Under `cocoa` that is `KdxCocoaUsableScreen()`, the
   visible frame of the owner's screen, without the menu bar and the Dock;
   otherwise it is the display size. A menu taller than the screen starts at
   the top and is cut at the bottom.
4. Geometry: the first time, `AG_WindowSetGeometryRect()` before the native
   window exists, so that the window opens at that place. After that,
   `setWindowGeometry()` sets the whole frame under `cocoa`, because
   `COCOA_MoveResizeWindow()` would move it (handover, `drv_cocoa.m:1482`).
5. The owner's window is focused first if it is not focused yet. See "The
   click that opens a menu" below.
6. The window gets `AG_WINDOW_MODAL` and is raised, shown and focused. The
   menu widget takes the focus inside it.

Closing: the menu is hidden and `MODAL` is cleared. After a choice or Escape,
the window the menu came from gets the focus back; then the item's action
runs, so an action that opens a window gives the focus to that window. Under
single-window drivers the closing marks the screen for a full redraw
(`AG_DRIVER_SW_REDRAW`). Otherwise `sdl2gl` would keep showing the menu until
something else redraws: `OnHide()` clears the area only for frame-buffer
drivers (`window.c:896`).

Input:

- The pointer highlights the enabled item under it with a `#9c1f14` bar.
  Disabled items and separators get no highlight.
- An item is chosen when a click that went down inside the menu comes up on
  an enabled item. The release of the click that opened a menu is therefore
  ignored, even if the menu opened under the pointer after being moved to
  stay on screen. Any button but the wheel chooses.
- Up and Down move the highlight over enabled items. They stop at the ends and
  do not wrap. With nothing highlighted, Down goes to the first item and Up to
  the last.
- Return and keypad Enter choose the highlighted item; they do nothing when
  nothing is highlighted. Escape closes. The menu acts on key down; the key's
  release does not reach the window that gets the focus back (`sdl2fb` drops
  it, `drv_sdl2_common.c:1541`). `onReturn()` in `ui.hpp` ignores it under
  `cocoa`.
- Disabled items and separators do nothing and leave the menu open.

How the menu notices a click elsewhere, three ways:

1. `MODAL`: when a click lands in any other Agar window,
   `AG_ProcessMouseButtonDown()` posts "window-close" to every visible modal
   window before that window's widgets see the click (`mouse.c:271`). It walks
   the windows of all drivers, so it works under `cocoa` too. The menu
   window's "window-close" handler closes the menu.
2. Under single-window drivers the widget has `UNFOCUSED_BUTTONDOWN`, and the
   driver hands every click to the windows above the one that was hit
   (`drv_sdl2_common.c:1438`). This catches clicks on the empty desktop.
3. The loss of the focus. Under `cocoa` this is a click on the desktop or in
   another program, or Cmd+Tab. A focus loss that was queued before the menu
   opened is ignored: the menu closes on focus loss only after it has gained
   the focus at least once. Under `cocoa`, when a menu replaces another one in
   the same window, the old menu's focus-out event can arrive after the new
   menu is shown.

A click elsewhere also acts on what it lands on, under every driver. That is
simple, and it is what the `cocoa` driver does anyway: each native window gets
its own clicks, so the menu cannot swallow one. Examples: a right click on
another list row moves the menu there, and a click on another window focuses
that window.

A button toggles its menu. A click on the Commands button while its menu is
open closes the menu on the press. The button then reports the release and
asks for the menu again; that request is refused. The rule: if a menu was
closed by a press with the pointer over the widget it came from, the next
request from that widget is refused, provided it comes within a second and no
mouse button is held. A press on the list asks for its menu during the press
itself (button held), so a right click on the same list reopens the menu at
the new place.

The click that opens a menu: `AG_Box` focuses its window on every button press
in it (`box.c:154`). For a click on a list inside a window body, this happens
after the list has handled the click and opened the menu, so it took the focus
from the menu. Under `sdl2fb` the menu then also sank behind the window. So
before showing a menu, `KdxMenuPopup` focuses the owner's window if it is not
focused yet: with `AG_WM_CommitWindowFocus()` under single-window drivers,
`AG_WindowRaise()` under multi-window ones. A click would give that window the
focus anyway. Under multi-window drivers the `MODAL` flag also makes Agar
refuse the box's later `AG_WindowFocus()` (`window.c:1339`).

## Deviations from the original

- The frame is one dark red pixel, as the brief asked. The original's is about
  three pixels of red and dark red, with a light inner line on the top and
  left.
- Text starts 10 pixels inside the frame. The original keeps about 19 pixels
  free on the left, which is where its icons and check marks go. Ours makes
  room for the check mark only when some item has one.
- A separator takes one row with a two-pixel groove in its middle (`#131313`
  over `#656565`), as measured in `kdx2.png` and `kdx5.png`.
- The Commands menu has no Connect To, Voice Controls, Settings or Show My
  Address, no icons and no shortcut column. It shows one connection, not a
  list of connections with submenus.
- The original's highlight colour is not visible in any of the pictures.
  `#9c1f14`, the colour of our focused title bar, is used.
- A right click on a window behind others brings it to the front before its
  menu opens. Native Mac menus leave the window where it is. Here every click,
  right ones included, focuses its window (`AG_Box`), and it is simpler to keep
  that true.
- While a menu is open, the window it came from shows an unfocused title bar,
  because the menu has the keyboard.

## Agar 1.7.1 findings

- `box.c:154`: `AG_Box` has its own `mouse_button_down` operation, which
  focuses the box's window. Agar posts "mouse-button-down" only to widgets
  without such an operation (`mouse.c:311`). So the handler that
  `makeWindow()` in `ui.cpp` sets on the window body never runs: raising a
  window by a click on its body works because of `AG_Box`. The box also runs
  after its child widget has handled the click, which matters for anything a
  click opens. I tried a check in that handler, saw it never run, and took it
  out again. `ui.cpp` is unchanged; the dead handler could be removed.
- `window.c:1339`: under multi-window drivers `AG_WindowFocus()` refuses every
  window while any other window has `AG_WINDOW_MODAL`, and it does not check
  whether that window is shown. The menu clears the flag when it hides. Agar's
  own cached pop-up windows probably cause this (found by reading).
- `mouse.c:271`: a press in a window that is not modal posts "window-close" to
  every visible modal window of every driver, before the press is handled.
  This is how the menu learns of clicks in other windows under `cocoa`.
- `drv_cocoa.m:875`: processing a queued focus-in sets `agWindowFocused`, even
  if another window has become key since. For a short while after quick focus
  changes, Agar's idea of the focused window can be wrong. The menu's "gained
  the focus at least once" rule is for this.
- `drv_cocoa.m:760`: the driver turns the characters of a key event into key
  symbols. Control+M arrives as Return (`'\r'`), Control+H as Backspace, and
  Control+K as 0x0b, not as the letter with Control held. Found by reading.
  This is why the original's Control shortcuts were not added (see Open
  issues).
- A trap, not a bug: surface sizes are unsigned (`AG_Surface::h` is `Uint`), so
  `int - surface->h` wraps. A label with a descender ("Messages") was drawn
  far outside its row until this was fixed.

## Verified, and how

Every script below was run on the G5 against my test server on port 10781
(`127.0.0.1`) and exited 0: `menus`, `connect`, `connect-fail`,
`addressbook`, `chat`, `windows`, `clipboard`, `quit`, `real`, and because
`button()` changed also `list` and `browse`. I looked at the captures of every
step I added or changed. The `menus` captures show:

- 01 the Commands menu, not connected;
- 02 Escape closes it, and the button bar has the focus again;
- 03 Down five times and Up once highlight File Transfers;
- 04 Return opens File Transfers;
- 05 a click on Chat opens it;
- 06 hovering highlights News;
- 07 a click on the disabled "(not connected)" leaves the menu open;
- 08 a click in File Transfers closes the menu and focuses that window;
- 09 a second click on Commands closes the menu, which stays closed;
- 10 a right click on the empty list shows only New Bookmark...;
- 11 and 12 the bookmark is made through that item;
- 13 a right click on the row shows the row menu;
- 14 Commands replaces it;
- 15 a right click on the empty area replaces Commands;
- 16 Control+click on the row;
- 17 Edit... opens the Bookmark window filled in;
- 18 Control+click on the empty area;
- 19 Connect opens the Connect window filled from the bookmark;
- 20 Return connects;
- 21 the Commands menu shows "Test Server" as a heading and Disconnect;
- 22 Disconnect disconnects;
- 23 a right click in the Address Book while News covers part of it;
- 24 the Address Book dragged to the bottom right corner and partly off
  screen: the menu ends exactly at the right and bottom edges;
- 25 an 80-item menu with a checked and some disabled items: it starts at the
  top of the screen and is cut at the bottom.

After 25, Cmd+Q with that menu open ends the program with status 0 and no
further capture.

## For the owner to check under `cocoa`

- The menu appears as a borderless window right under the Commands button,
  and at the pointer for a right click in the Address Book. It does not appear
  first somewhere else or with the previous menu's contents for a moment.
- It does not appear under the system menu bar or the Dock near the screen
  edges, and it stays on the screen of the window it came from.
- The pointer highlights items. The highlight goes away when the pointer
  leaves the menu.
- Up, Down, Return and Escape act on the menu, not on the window behind it.
- After Escape, or after choosing an item that opens no window, the keyboard
  is back in the window the menu came from. Typing into, for example, the
  Connect window's field works right after choosing Connect....
- A click on another of our windows closes the menu and acts there. A click on
  the desktop or another program closes it, and so does Cmd+Tab.
- A second click on Commands closes its menu, and the menu stays closed.
- A right click on a row of the Address Book while its menu is open moves the
  menu. A right click in a window that is behind another one brings the window
  forward and opens the menu over it, and the menu does not close on its own.
- Control+click on a row works like a right click.
- Cmd+Q with a menu open quits.
- The menu window never shows up in Cmd+` cycling, and nothing can be typed
  into it.

## Open issues

- `usableScreen()` in `kdx_menu.cpp` repeats the static function of the same
  name in `window_geometry.cpp`, which is not one of my files. Exporting that
  one would remove the copy.
- No submenus. No scrolling for a menu taller than the screen. No type-ahead,
  Home or End in a menu.
- The original's Control shortcuts (^K, ^B, ^M, ^T, ^F, ^H, ^N, ^U, ^Q) are not
  added. Under `cocoa` they need their own key mapping (see the findings);
  under SDL a global binding would also take Control+K from text fields (Agar
  binds it to "kill", `keymap.c:790`). That is not small, so the menu shows no
  shortcuts.
- Under `cocoa` the first menu creates its native window when it first opens,
  which may take a moment on the G4.

## Scripts

New script `menus`, placed right after `addressbook` in `script.cpp`. It needs
`--script-address`, the address of a test server, because it makes a bookmark
and connects through the menus.

| Step | Does |
|---|---|
| `commands` | Commands opens its menu |
| `escape-closes` | Escape |
| `arrow-keys` | opens it again, Down five times, Up once |
| `return-chooses` | Return opens File Transfers |
| `pointer-chooses` | opens it, clicks Chat |
| `hover` | opens it, moves the pointer over News |
| `disabled-click` | clicks "(not connected)"; the menu stays |
| `click-outside` | clicks in File Transfers; the menu closes, that window gets the focus |
| `button-toggles` | Commands twice; no menu |
| `empty-area` | opens the Address Book, right click on its empty list |
| `new-bookmark` | chooses New Bookmark..., types name and address |
| `saved` | Save |
| `row` | right click on the row |
| `second-menu` | Commands while the row menu is open |
| `replaced-by-context` | right click on the empty area while Commands is open |
| `control-click-row` | Escape, Control+click on the row |
| `edit-chosen` | Edit... |
| `control-click-empty` | Escape, Control+click on the empty area |
| `connect-chosen` | Escape, right click on the row, Connect |
| `return-connects` | Return in the Connect window |
| `connected` | Commands while connected |
| `disconnect-chosen` | Disconnect |
| `over-other-window` | opens News over the Address Book, right click on the row's visible part |
| `screen-edge` | Escape, drags the Address Book to the bottom right, right click on the row |
| `taller-than-screen` | Escape, an 80-item menu with a checked and disabled items |
| `quit-with-menu-open` | Cmd+Q with that menu open; no capture after this |
| `still-running` | must never be captured |

```
HOME=$S/home gui/agar/tools/run-headless.sh build 1280x900 --script menus \
      --shot-dir $S --address-book $S/book.txt --script-address 127.0.0.1:10777
```

Changed steps in other scripts: the `disconnect` step of `connect`, `chat`,
`addressbook` and `real` now presses Commands and clicks Disconnect in the
menu with pointer events, instead of calling `App::disconnect()`.

For the handover's script table:

- `menus`: needs `--script-address`. The Commands menu by pointer and keys, a
  click outside, the toggle, the Address Book's menu by right click and
  Control+click on a row and on the empty area, a menu replacing another, a
  connection made and ended through the menus, a menu over another window and
  at the screen edge, a menu taller than the screen, Cmd+Q with a menu open.
- `connect`, `chat`, `addressbook`, `real`: Disconnect is now chosen in the
  Commands menu.

New script helpers in `script.cpp`: `rightClickAt`, `rightClickRow`,
`rightClickEmpty`, `controlClickAt` (it reports Control to the keyboard the
way the driver does), `clickMenuItem(label)` and `disconnectByMenu(toolbar)`.
