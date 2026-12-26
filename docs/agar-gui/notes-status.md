# Notes of the `status` task (2026-12-26)

Title bar boxes, File Transfers, the status line under the buttons, the
welcome window and Private Messages. Built and tested headless on the G5 with
the test server on port 10783.

## What changed and why

### Title bar boxes (`widgets/kdx_titlebar.cpp`)

The close box holds a white cross and the zoom box a white plus, as in
`kdx2.png`. The boxes grew from 9 to 14 pixels: a bevel, a margin of one pixel
and a glyph of 10 by 10 with strokes of 2 to 3 pixels, the same proportions as
the original's. The glyphs are rows of whole-pixel rectangles, so they stay
sharp under every driver. The zoom dash and the title bar's `line-color` in
`kdx.css` are gone; the glyphs use `text-color`.

### File Transfers (`transfers_window.*`, `widgets/kdx_transfer_list.*`)

A widget of our own, `KdxTransferList`, draws one block per transfer:

- first line: an arrow of our own (blue, down, for a download; amber, up, for
  an upload) and "NAME @ CONNECTION", where CONNECTION is `App::sessionName()`
  when the first event of the transfer arrived;
- a thin bar across the block: red fill on a dark trough; grey fill when the
  transfer failed or was cancelled;
- second line: "Waiting..." before the first byte, then "Downloading. 9.5M/sec,
  10.4M of 64.0M, 0:06 left" (or "Uploading."), "Finished. 2.1M/sec, 2.1M,
  0:01", "Failed: REASON" in light red, "Cancelled.".

Newest at the bottom; a new transfer is scrolled into view. The list scrolls
by pixels, so the last block can sit at the bottom edge; the wheel and the
scroll bar's arrows move one block. A click selects a block (yellow, black
text, as in `KdxList`); Up, Down, Home and End move the selection (keys and
scroll bar arrows not tried).

The context menu (right click, or click with Control) has Cancel Transfer
(while it runs), Remove From List (when it is over), a separator and Clear
Finished. The items act on the transfer that was under the pointer when the
menu opened. Delete or Backspace on the selected block cancels a running
transfer and removes one that is over. There are no buttons.

Rates and times are measured in the window, because `kdx::TransferProgress`
has none:

- while it runs: the bytes of the last 3 seconds; no rate in the first half
  second; with no bytes for 3 seconds the line says "Stalled" and gives no time
  left;
- at the end: the size over the time from the first event to the last, at
  least one second, as the original shows "0:01" for tiny files.

Cost: progress events only update the model. A timer of 250 ms, which runs only
while a transfer runs, hands the blocks to the widget, which redraws only if a
shown pixel changed (bar width, text, state, selection). The status text is
recomputed once a second. Text is fitted and rendered only when it changes;
the rendered surfaces are kept. Measured with a temporary counter during a
64 MB download with a stall: 17 text renders in 16 seconds, one per second at
most.

### Status under the buttons (`toolbar.*`, `widgets/kdx_status_line.*`, `widgets/kdx_icons.*`)

One line: a small server stack of our own with the number of connections (its
lights are green while connected) and two arrows of our own with the number of
running transfers. While a connection is being made the line reads
"connecting...". `Toolbar::setStatus()` is gone; `Toolbar::showStatus()`
replaces it, called from `App::updateStatus()`. The numbers are rendered only
when they change.

### Welcome window (`greeting_window.*`, `widgets/kdx_text_pane.*`)

`KdxTextPane` shows text in a fixed-width font, green on black, with a scroll
bar, the wheel and Up, Down, Page Up, Page Down, Home and End after a click.
Lines wider than the pane wrap at the last space of their second half, or else
at the edge; tabs become spaces to the next multiple of 8. Each line is
rendered once per width, and only when it is first shown.

The window is titled with the connection's name and opens 64 columns wide
(about 480 pixels) and 18 rows tall at (180, 40). It can be made narrower; the
text wraps again. It is emptied and hidden when a new connection logs in and
shown when that connection's greeting arrives, without taking the keyboard
focus. Greetings of a session that was given up are ignored. The greeting no
longer goes into the chat.

Font: `monoalgue-bold` at 11 pt, 7 pixels per column. Compared with monoalgue
at 10 and 12 pt and with the regular weight, it is the closest to the
original's bold bitmap font. monoalgue covers ASCII, Latin-1 except U+00B5,
Latin Extended-A and a few symbols. Other characters, Cyrillic, box drawing and
blocks among them, show as an empty box one column wide, so columns stay
aligned (capture `greeting-01-start.png`, last text line).

`tools/test-server.sh` gives kadexd a greeting: block letters, a line of
exactly 64 columns, a line of 89 columns, and accented, Cyrillic, box-drawing
and block characters.

### Private Messages (`messages_window.*`)

"KDX Private Messages": a list of conversations at the left, the conversation
at the top right, a one-line input under it. `App::showMessages()` opens it
with the cursor in the input; if no conversation is selected it picks the
first with unread messages. `App::openPrivateMessage(user)` opens the
conversation with that user, made if needed, with the cursor in the input.
Return sends with `Client::sendPrivateMessage()`; the own line appears as
"You: TEXT".

An incoming message goes into the conversation with its sender (made if
needed; the name is updated) and neither opens the window nor takes the focus.
A message counts as unread unless its conversation is the selected one while
the window is open. The unread count shows in the list ("bob (1)") and on the
button ("Messages (2)"), and is cleared when the conversation is shown in the
open window. Messages of a session that was given up are ignored.

Connections: user ids belong to a connection. When a connection ends, its
conversations stay readable; Return then writes "* not sent: not connected *"
into the conversation and keeps the typed text. When the next connection logs
in, all conversations are dropped and the count goes to zero.

### Chat

The Rooms... and Topic... buttons are gone. Neither the greeting nor private
messages go into the chat any more.

## Deviations from the original

- Title bar boxes: grey face with our bevel; the original's are darker with a
  black ring.
- Transfers: no file-type icon and no blue ball; the arrow is on the first line
  (the original has it on the second); no picture at the start of the bar. The
  selection is yellow as in our lists. Failed and cancelled bars turn grey and
  a failure is in light red. Clear Finished also removes failed and cancelled
  transfers.
- Status line: icons of our own (server stack, two arrows), not the original's
  balls and arrows.
- Welcome window: about 55 pixels wider than the original's for the same 64
  columns, because monoalgue at a readable size has 7-pixel columns. Its text
  cannot be selected or copied.
- Private Messages: the input is one line (the original's is a taller box);
  the conversation is grey like our chat, not black; the unread count is in
  the button's label instead of a light. Own lines say "You", because the GUI
  does not know the name the server shows for us.

## Agar findings

- `window.c:834`: `AG_WindowShow()` always asks for the focus unless the window
  has `AG_WINDOW_DENYFOCUS`. To show a window without the focus,
  `GreetingWindow::show()` puts `agWindowToFocus` back to what it was, or to
  the focused window. Under `cocoa`, `COCOA_MapWindow()` (`drv_cocoa.m:1222`)
  makes the new window key at once; the restored request makes
  `AG_WindowProcessFocusChange()` (`window.c:2401`) raise the old window and
  make it key again. Under `sdl2fb` it works (captures below); under `cocoa`
  it is untested.
- `editable.c:750`: word wrap breaks only at spaces; a word longer than the line
  is not broken. One reason for `KdxTextPane`.
- `font-weight: bold` with `font-family: monoalgue` renders the regular face;
  the bold file is used with the family `monoalgue-bold` (alias at
  `font.c:272`). Seen in captures, not traced in the source.
- A font family that cannot be found falls back silently to a proportional
  font; the greeting then loses its columns.
- Class IDs: the new widgets use 0x33000002 to 0x33000004. Agar checks only the
  high byte; the classes are made when the first widget is, so `ui.cpp` is
  unchanged.
- Not Agar: `rsync -a`, as in the brief, keeps the source's times. A file
  edited here while a build ran on the G5 kept a time older than its object, so
  `make` did not rebuild it. Syncing with `rsync -rlpD --checksum` gives changed
  files the time of the copy.

## Verified, and how

Headless on the G5, `sdl2fb` 1280x900, test server on 127.0.0.1:10783. Exit
codes of the last runs, all 0: `windows`, `transfers` (with `--login admin
--password adminpw`), `chat`, `connect`, `browse`, `greeting`, `messages`, and
also `clipboard`, `quit` (one capture), `connect-fail`, `addressbook`, `list`,
`news`.

- Title bar: zoomed captures of `windows-02` show the cross and the plus.
- `transfers`: a running download with its rate and time left; a second one
  finished; right click on the first; Cancel Transfer through the menu (the
  placeholder menu shows nothing, `KdxMenuChoose()` chose); Delete removes the
  cancelled block; an upload (as admin; in a run as guest the server refused
  it and the block said "Failed: Access Denied"); a download of a missing file
  fails; a
  fourth block makes the list scroll; the wheel; Clear Finished. The script
  fails if a menu item it chooses is missing or disabled.
- Stall: a temporary script (removed again) started the 64 MB download and the
  server was stopped with `kill -STOP` for 8 seconds: the line went from
  "2.4M/sec" over "1.3M/sec" to "Downloading. Stalled, 3.2M of 64.0M", and
  back to a rate after `kill -CONT`.
- "connecting...": the server was stopped with `kill -STOP` and kdx-agar started
  with `--server`; the capture after 2.5 s shows the line.
- `greeting`: shown after the login while the File Browser keeps the focus;
  the wheel; narrower window, text wrapped again; text typed into the chat;
  Disconnect (the window stays); the Connect window with the name "Second
  Name"; after the login the window is titled "Second Name" and the chat still
  has the keys ("typed before and after"); the close box.
- `messages`: run beside three `kdx-cli` users (see below). alice's message
  sets the button to "Messages (1)" and does not open the window; the button
  opens alice's conversation and clears the count; "hi alice" typed without a
  click reached alice (her `listen` printed it); bob's message while alice's
  conversation is open shows "bob (1)"; a click shows bob's; carol's
  conversation opened with `openPrivateMessage()` takes "hello carol" without a
  click, and carol received it; the chat has no private lines; after
  Disconnect the conversations stay and sending says "not sent"; after the next
  login the list is empty.
- Build on the G5 with gcc-mp-16: no warnings.

The `messages` script needs the other users. On the G5, with the GUI started
first:

```
./run.sh messages --server 127.0.0.1:10783 --name kdx-agar &
sleep 4
id=$(build/core/kdx-cli 127.0.0.1:10783 users | awk '$2 == "kdx-agar" { print $1 }')
build/core/kdx-cli --name alice 127.0.0.1:10783 sleep 1 -- pm $id "hello from alice" -- listen 22 &
build/core/kdx-cli --name bob 127.0.0.1:10783 sleep 8 -- pm $id "bob here, are you there?" -- listen 14 &
build/core/kdx-cli --name carol 127.0.0.1:10783 listen 24 &
```

Without them the step "open-button" stops the script, because there is no
"Messages (1)" button. The step "from-user-list" picks carol from
`UserList::shown`.

## To check on a real screen (`cocoa`)

1. Connect: the welcome window appears without taking the keyboard. Type into
   the chat right after connecting; the keys must stay there. Watch whether
   title bars flicker when it appears.
2. The cross and the plus look sharp, not blurred.
3. File Transfers: right click and Control+click on a block open the menu;
   Delete and Backspace on a selected block; the wheel and the scroll bar.
4. CPU use while a large download runs: the window is redrawn at most four
   times a second and its text once a second.
5. Private Messages: Return sends; the button's label changes to
   "Messages (N)" and back; a click on a conversation clears its count;
   `openPrivateMessage()` from the User List puts the cursor in the input.
6. The status line's icons are readable; "connecting..." shows while a slow
   server answers.
7. The welcome window's font: the program finds `monoalgue-bold.ttf` in
   `/opt/local/share/agar/fonts`. On a Mac without Agar installed it would
   fall back to a proportional font.

## Open issues

- The welcome window's font comes from Agar's installation. To make the static
  build independent of it, `monoalgue-bold.ttf` (and its licence) would go into
  `gui/agar/assets/fonts`; not done, it adds a file the owner should decide on.
- The core gives no times for transfers. The GUI starts its clock when it reads
  the first event, so a GUI busy at that moment (a headless capture, say)
  shortens the measured time of short transfers. A start time or an elapsed
  time in `kdx::TransferProgress` would fix it.
- There is no way to open the welcome window again after closing it, other
  than a new connection; the original has a command for it in the Commands
  menu, which is another task's.
- The own name in private conversations is "You"; with the user id from
  `ServerInfo` and the user list the real name could be shown.
- The Private Messages window counts a conversation as read when it is selected
  in the open window, even if other windows cover it.
