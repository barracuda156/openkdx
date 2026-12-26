# Notes: File Browser, User List and list rows (task "files")

Written 2026-12-26 for the merge of the three GUI copies. The owner's complaint
was that the File Browser had many buttons lumped together
(`/home/sgr/kdxagar.png`). The secondary commands now sit on a context menu
modelled on the original's (`kdx5.png`), and they work.

## What changed and why

- `KdxList` (`widgets/kdx_list.*`) can show, per row, an icon before the first
  column's text and its own text and background colours. A list can have a
  taller least row height and no header. The old calls are unchanged:
  `KdxListSetRows(list, rows)` still works, the looks are a second, optional
  argument. Icons are mapped once per list (`KdxListAddIcon()`), so a row
  costs one more blit and no new surface. `KdxFitText()` is the old `fitted()`
  made public for the pop-up button and the info window.
- `icons.*`: our own 16-pixel pictures built from strings of characters in
  code: folder, upload folder (red up arrow), drop box (red down arrow over a
  black slot), file (a page with a folded corner), and the same with a black
  alias arrow at the bottom left. Yellow `#f7ce46` and red `#9c1f14` from the
  skin. `makeUserIcon()` turns `kdx::User::icon` into a surface.
- `widgets/kdx_popup_button.*`: a button with its text at the left, shortened
  to the width, and an arrow box at the right. `AG_Button` sizes itself by
  its whole label (`button.c:462`) and draws it uncut, so a long folder name
  would widen the window. The class is made on first use, so that `ui.cpp`
  (shared) is not touched; its id is `0x32000001`.
- File Browser (`file_browser.*`): titled "Files @ NAME" while connected and
  "KDX File Browser" otherwise. One row above the list: Parent, Refresh, the
  path pop-up, the item count as `[12]`, Download and Upload. The list shows
  an icon and the name, Size, Modified. Folders named `... [UL]` and
  `... [DB]` are shown without the mark and with their icon; every path still
  uses the real name. Double click and Return open a folder or download a
  file. The context menu has the original's commands except "Launch
  Program". A listing that fails is shown in the message window, and the
  browser stays on the folder it showed.
- The path pop-up lists the current folder (checked) and its ancestors down
  to the root, which is called by the connection's name, as in `kdx6.png`.
- `info_window.*` ("KDX File Info"): name (editable), kind, size, created,
  modified, where. Save renames when the name changed; Escape and Cancel
  close it. An alias reads "Alias to a file" or "Alias to a folder".
- `prompt_window.*`: one field over Cancel and a default button, for Rename...
  and Create Folder... The field starts with its text selected.
- `message_window.*`: `ConfirmWindow` asks before Delete, with Cancel and a
  default button named for the action. `failureMessage()` turns a
  `kdx::Failure` into a sentence for a person ("The folder could not be
  created." and the server's reason); `App` shows it in the message window
  instead of the chat. `showFitted()` is the message window's resizing, shared.
- `local_chooser.*` ("Upload into "FOLDER""): a folder of this computer in our
  skin, folders first, no names that start with a dot, sorted without regard
  to case. Parent, the folder (with `~` for `$HOME`), Cancel and Upload. It
  starts in `$HOME` and later in the folder it showed last. A folder that
  cannot be read gives a message and the chooser stays where it was.
- User List (`user_list.*`): no header; each user on a row of their own
  colours with their 32x32 icon; rows 35 pixels high with a line of the list
  between them. The selection is a black, white and black frame, which shows
  on any colour. A double click, or "Private Message..." on the context menu
  of a row, calls `App::openPrivateMessage()`. The window is 230 pixels wide
  instead of 200, for names with an icon beside them.

## Shared files

- `app.hpp`: three includes; after `FileBrowser files;` the members
  `confirm`, `fileInfo{*this}`, `localChooser{*this}`, `prompt` and
  `listLinks{*this}`.
- `app.cpp`: `files.setSessionName(sessionName_)` in the `Connected` handler;
  the `FileInfo` handler calls `fileInfo.apply(e)`; the `Failure` handler
  calls `showMessage(failureMessage(e))`. The name is forgotten on
  `Disconnected` by `files.clear()`, which that handler already calls.
- `kdx.css`: a `KdxPopupButton` block after `KdxList`.
- `CMakeLists.txt`: five sources.
- `script.cpp`: helpers after `clickEntry()`; `browse` and `real` use Return,
  a double click and Parent where they pressed Open and Up; new scripts
  `fileops` and `users` before `list`.

`ListLinks` needs a word. `App` builds the File Browser in its initialiser
list with the client only, and the User List with nothing, and `app.cpp`
was not to be changed beyond the handlers. A member placed after `files`
gives the File Browser a pointer to `App`, and sets the static `UserList::app`
(the User List is built after it, so a member pointer would be overwritten).
If the merge may touch those lines, `FileBrowser(App &)` and `UserList(App &)`
would be cleaner.

## Deviations from the original

- No folder tree on the left of the file window; the list has the width.
- Rows stay compact (16-pixel icons) where the original's are tall.
- The selection stays our yellow fill; the original frames the row in red.
- Download and Upload are buttons at the right end of the control row.
- "Launch Program" is left out. "Copy Name To Clipboard" copies the name as
  shown, without " [UL]". Rename keeps the " [UL]" or " [DB]" mark, so a
  folder keeps its kind; typing the mark does not add it twice.
- Delete asks first; Return deletes, Escape cancels.
- The chooser is our window, not the system's open dialog.
- The User List has no row for the connection, no "Show All Servers" pop-up
  and no class colour bar. Icons are drawn as received, without a
  transparent colour; the core's own default icon is a yellow disc on white.
- Get Info is a window of its own with Cancel and Save.

## Agar findings

- `drv_sdl2_common.c:1096` and `:1125`: the SDL2 drivers update the modifier
  state while they convert SDL events, not in `AG_ProcessEvent()`. A script
  that sends Control through `AG_ProcessEvent()` must call
  `AG_KeyboardUpdate()` itself, or `AG_GetModState()` stays empty.
- `core/string.c:1030`: `AG_ImportUnicode()` takes the length of each UTF-8
  sequence from its first byte and reads on, so malformed text reads past its
  end. The core's names are valid UTF-8. Found by reading.
- `editable.c:2168` and `:2241`: without the driver's clipboard functions
  Agar copies and pastes through `agEditableClipbrd`. "Copy Name To
  Clipboard" uses the driver's `setClipboardText` where there is one (the
  Mac, through `platform/mac_clipboard.m`) and that buffer otherwise.
- The info window, measured with `placeWindow(..., -1)` while its value labels
  were empty, came out too short once they were filled: the button row was
  squeezed. It is now measured each time it is shown, as the message window
  is. The cause was not found.
- A window shown and focused from outside an event (a menu choice made by
  the script) takes the focus only at the next `AG_WindowProcessQueued()`.
  The scripts' `choose()` calls it, as a click would.

## Accounts on the test server

Tried with `build/core/kdx-cli` on 127.0.0.1:10782:

- `guest`: lists folders, gets information, downloads. Create folder,
  upload, rename, alias, move and delete are refused with "Access Denied".
- `admin` (password `adminpw`): all of these.

kadexd makes an alias as a symbolic link and lists it as a plain file, so
the test server never sends an entry with `isAlias`. It also answers
"Access Denied" when a folder of that name exists. Deleted items go to
`root/.trash`, which it does not list.

## Verified headless on the G5

All against my test server, sdl2fb, 1280x900. The captures were looked at and
not kept; `gui/agar/tools/run-scripts.sh` makes them again.

- `fileops` (admin): the menus are printed to stdout and checked: on the empty
  area, on a folder (Control+click), on a file, on an alias, and Move into
  disabled in the marked item's own folder. Create Folder with the prompt and
  Return; a refused create shows "The folder could not be created. Access
  Denied."; rename with the prompt; an upload folder `--- Uploads --- [UL]`
  is shown as "--- Uploads ---" with its icon, renamed to "Incoming" and kept
  as an upload folder; the chooser at `~`, into a folder, hidden file left
  out, an unreadable folder gives "Permission denied."; the upload appears in
  the list by itself; Select for Move/Alias, Move into another folder, Alias
  into the root; Get Info, and rename from the info window; Copy Name, pasted
  with Cmd+V into the chat field; a double click downloads; the path pop-up
  goes from `mac` to `downloads`; a listing that fails gives a message; Delete
  with Cancel, with Return, and of a folder. The tree is as before at the end.
  Two steps are not from the network: `every-kind` feeds a listing with a
  drop box and aliases, and `alias-info` an alias's information, because
  kadexd cannot send them.
- `users` with `kdx-cli --name "Second User" ... listen 40` beside it: two
  rows in the default colours with the core's default icon, selection by
  click, a double click, the menu by right click and by Control+click, none on
  the empty area. `every-colour` (not from the network) shows white on red,
  black on white, white on black, yellow on blue and a user without an icon,
  with the frame on white and on black.
- `browse`, `list`, `real`, `windows`, `transfers`, `connect`, `addressbook`
  exit 0 and their captures look as before apart from the new control row.

## Timing

`--bench`, G5, sdl2fb, 1280x900, `--path "/downloads/big list"`, the base
build (the tree before this task) and this one run in turns. The G5 was busy (load
3 to 4 on two processors, other agents' tests), so both are well above the
handover's 17.9 ms:

| Case | Base, ms per frame | This copy, ms per frame |
|---|---|---|
| 5000 entries, 300 frames, five runs each | 31.2, 30.4, 27.9, 25.5, 24.2 | 35.2, 34.0, 30.4, 26.4, 29.4 |
| root, 7 entries in both, 300 frames, four runs each | 18.1, 19.1, 17.5, 19.1 | 17.6, 18.1, 18.5, 18.5 |

With the same rows the cost is the same. In the 5000-entry folder this copy
shows 18 rows where the base shows 14, because the two button rows and the
path line below and above the list are gone; four more rows of text cost
about 3 ms here. The handover's figure could not be checked on an idle
machine.

## Only a real screen can show (`cocoa`)

- A right click and a Control+click on a File Browser row, on its empty area
  and on a User List row open the menu (the real `KdxMenuPopup()` from the
  menus task; in this copy it shows nothing).
- The path pop-up: the menu opens under it and the choice opens the folder.
- The icons and the user rows' colours under `cocoa` and `sdl2gl`, whose
  surfaces become textures.
- "Copy Name To Clipboard", then a paste into another program.
- Typing, Return and Escape in Rename..., Create Folder..., the info window
  and the Delete question; where the focus goes when each closes.
- The chooser on a real home folder: names with accents (HFS+ gives them
  decomposed, and Agar may draw the accent as a glyph of its own), aliases
  and packages such as `.app`, which show as folders.
- User icons and colours from other clients on a real server.

## Open issues

- Every `kdx::Failure` now opens the message window, also for requests the
  user did not make: a server that refuses the newsgroups at login, a name
  or the public chat would show a message at every login. Pressing News'
  Refresh while not connected now says "Not connected." (`windows`), and a
  chat line sent offline gives "Your chat message was not sent." (`chat`,
  `real`), where both used to be chat notices. The core does not tell
  commands of the user from its own.
- `kdx::Failure` does not say which item a command was about, so the message
  cannot name the file.
- One item at a time for Move, Alias and Delete; no folder downloads or
  uploads (the core has neither).
- No keyboard shortcuts for Get Info, Rename or Delete.
- The chooser's folder line is shortened to a fixed width, not to the
  window's.
- The User List makes all its icon surfaces again on every change of the list.
- In the base, `makeDialogButton()` (`ui.cpp`) centres the label, so a label
  with a descender asks for a taller button: the chooser's "Upload" stands
  3 pixels above "Cancel". `AG_BUTTON_VALIGN_TOP` there, as `makeButton()`
  has, would line them up; `ui.cpp` is shared and was left alone.
