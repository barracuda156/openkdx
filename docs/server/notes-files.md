# Server part: files

## What it does

`Share` (`core/src/server/share.{hpp,cpp}`) is the shared folder on disk.
`files_wire.{hpp,cpp}` reads and writes the file messages as a server sees
them. `handlers_files.cpp` answers 400 Get File List, 402 Create Folder, 403
Create Alias, 405 Move To Trash, 407 Move, 409 Get File Info, 411 Set File Info
(rename) and 421 Empty Trash. Everything else in 400 to 423 is left to the
session layer. Transfers (412 to 418) are the lead's; this part gives them
`openDownload()`, `beginUpload()`, `finishUpload()`, `abandonUpload()` and the
412, 413, 415 and 416 payloads.

The original client moves a whole folder over one transfer connection: 400
and 412 for a download, 402 and 415 for an upload, one after another. The
402 it sends there has no name, and its path is that of the new folder itself.
The same requests are answered on both kinds of connection, by the same rules.
When it uploads a folder again, it goes on after each 3/115 and so sends only
what is missing; any other error ends the upload.

## What it keeps on disk

Nothing but the shared folder itself, and two kinds of hidden item in it:

- `<root>/.Trash/`, made by the first 405, mode 0700. An item keeps its name
  there; when the name is taken, `.2`, `.3` and so on are added (the name is
  cut at a character boundary to stay within 255 bytes).
- A partial upload, in the destination folder: `.` + name + `.kdxpart`, or
  `.` + the SHA-1 of the name in hex + `.kdxpart` when that would pass 255
  bytes. A later attempt goes on from its size rounded down to a multiple of
  4096. The file is cut to that and the 416 says so, which suits both a client
  that rounds and one that does not.

## Paths and names

Names arriving off the network go through `wireText()`, so a Latin-1 name from
an old client is looked for, and created, under its UTF-8 spelling. kadex
refuses such a name instead. A name on disk that is not valid UTF-8 is not
listed.

A name is checked as decided (1 to 255 bytes, no `/`, no NUL, not `.` or
`..`, no leading dot). A bad name, a path of more than 64 names or 4096 bytes,
and a payload that does not parse are refused with 1/10, which is what the
original server answers a 409 with a malformed path (protocol.md §7.10);
kadex answers every file request that way and so does this. A path through a
hidden name is answered as not found. A new name that is bad or hidden is
refused with 1/10.

Each path is checked as decided: the path string is built under the root,
`realpath()` resolves it (for an item to be acted on or created, its folder),
and the result must be the root or inside it. In addition, no name below the
root in the result may begin with a dot, so a link cannot lead into `.Trash`
or onto a partial file. Only the end of the path is checked, so a path that
leaves the root through a link and comes back in through another is allowed;
whatever it reaches is inside. The root is resolved once in `open()`, which
also makes the root folder (one level) if it is missing.

A symbolic link is an alias. In a 401 it carries kind 4 or 0x44 and otherwise
the record its target would have; the type is taken from the target's name. A
link whose target is missing, hidden, or outside the root without
`followOutsideLinks` is not listed and cannot be passed through, but it can
still be renamed, moved or put in the trash by name. FIFOs, sockets and
devices are never listed or served.

## The replies, and where they come from

401: the original server's layout (§6.3 and the captures in kadex's
`files_srv.rs`). An empty folder gets a 401 with no payload, as the original
sends. A folder: size 4096, kind 2, `+0x2c` 0xffff, subtype 3, no type string.
A file: its size, kind 1, `+0x2c` 0, and the type code and type string the
original server gives:

- an extension of one to three characters that its table knows: the code from
  the table and no type string (`txt` 0x10, `c` 0x11, `htm` 0x12, `jpg` 0x1f,
  `tif` 0x20, `png` 0x23, `wav` 0x29, `mp3` 0x2c, `mpg` 0x33, `mp4` 0x36,
  `zip` 0x3d, `pdf` 0x4b, all measured by kadex against the 1.620 server);
- an extension of one to three characters it does not know: code 0 and
  `exttype/<ext>` padded with spaces to three characters (`exttype/md `);
- no extension, or one of four characters or more: code 1, no type string.

Extensions are compared without regard to ASCII case and the tag is written in
lower case; the original's handling of case is not known.

413 type: the table's media type, `exttype/<ext>` (padded as in a 401) for an
unknown short extension, and `data` for the rest, as kadex measured. The table
holds only what has been seen: `text/plain`, `text/source`, `text/html`,
`image/jpeg`, `archive/zip` and `app/pdf` are measured; the media types for
`tif`, `png`, `wav`, `mp3`, `mpg` and `mp4` are guesses (`image/png` is at
least among the strings in the vendor's binary). Whether the original pads
`exttype/md ` in a 413 as it does in a 401 is not known.

410: the original server's layout, read from the answers in
`core/tests/test_files.cpp`: the eight bytes `00000039 000000bf`, then the
record with no padding. Their meaning is not known and they are sent as
captured. Kind 1, 2, 4 or 0x44; subtype 0; `+0x2c` is 0 for a file and, for a
folder, the number of items a listing of it shows (inferred from the four
captured folders, which give 4, 2, 6 and 3); the type string is `folder`,
`alias/folder` or the 413 type of the file. The root is named `Default`.

The writes answer 0/0, as the original 1.620 does. The error codes were read
off the same server, on loopback, with requests of each kind:

| Error | When |
|---|---|
| 3/102 | a missing item; a missing destination of a 402 or a 415 |
| 3/103 | a missing file in a 412 |
| 3/104 | a missing folder in a 400, 403, 405 or 407 |
| 3/106 | a 412 for a folder |
| 3/107 | a file where a folder belongs |
| 3/115 | a name in use, for a 402, 407, 411 and 415 |
| 3/118 | a name that cannot be, for a 402 and 411 |
| 1/2 | a folder moved into itself |

An alias whose name is in use is made as `name alias`, and only a third is
refused with 3/115. A `/` in the name of an upload becomes `-`. Both are the
original's behaviour. Not read off it, and chosen here: 1/2 for a rename of the
root, 0/0 for a rename to the same name (the original answers 3/115), 1/10 for
a path that cannot be, 3/118 for a name that begins with a dot, and 1/20 for
what the file system refuses, for a move across volumes, and for a folder
that holds an upload in progress.

No 401 is pushed after a change. kadex's server pushes one; its own comments
say that this copies its earlier Python server and that nothing about the
original's answers to the writes was recorded. `docs/core.md` notes the push
as kadex's alone.

## Decisions that were mine

- 402 needs `kUpload`. kadex's code says no sweep has found the bit the
  original asks for, and chooses *Can Upload Files/Folders*; so do I.
- 403, 405 and 407 check every name (it exists, the new place is free, a
  folder is not moved into itself) before touching any, then act in order and
  stop at the first failure. kadex acts on each, ignores failures and always
  answers 0/0.
- At most 4096 names in one block of a request.
- A listing examines at most 65536 directory entries and is cut to fit 1 MiB.
  Order: folders first, then names compared without ASCII case, as kadex.
- 421 removes at most 20000 entries per request and 256 levels deep, so one
  request cannot hold the server's one thread for long; what is left goes with
  the next 421. It never follows a link.
- `finishUpload()` refuses (1/2) a partial whose size is not the declared
  size, and keeps it for a later attempt; kadex does the same. It also refuses
  (3/115) when the target appeared meanwhile. An upload never overwrites
  anything, for anybody, as on the original. The modification time is set with
  `utimes()`; the creation time of an upload cannot be set portably and is not.
- A second `beginUpload()` of the same file is refused with 3/115. Files are
  compared by device and inode, so two spellings of one name count as one.
- Moving, renaming or trashing a folder that holds an upload in progress is
  refused with 1/20.
- Times: the creation time is the birth time on Mac OS X when the system has
  it, else the modification time, as kadex does on Linux.
- Download and upload descriptors are opened with `O_NONBLOCK` so that a FIFO
  put in place of a file cannot hang the server, then made blocking and
  close-on-exec. A partial is opened with `O_NOFOLLOW` where the system has it.

## What a folder allows

`folder_rules.hpp` has the three folder access items a fresh original server
has (protocol.md §7.8), and `Share::rightsIn()` finds the one that holds for a
folder: the tag in square brackets at the end of its name, `[UL]` or `[DB]`
without regard to ASCII case, else that of the nearest folder around it, else
the default. Class 0 may do everything everywhere. Each request asks for:

| Request | Needs, by the bits of §7.8 |
|---|---|
| 400 | see and see content in the folder around it, see in the folder itself; without see content there the list is empty |
| 409 | see and see content in the folder around it; a folder whose content may not be seen counts 0 items |
| 412 | read in the item's folder and, for an alias, also in its target's |
| 415 | create files |
| 402 | create folders |
| 403 | alias out of the source, alias into the destination |
| 407 | move out of the source, move into the destination |
| 405 | delete |
| 411 | rename |

A refusal is 1/20. The original refused a 402 at the root with 3/118.

- The rule goes by where a path leads after links are resolved, so an alias to
  a drop box does not open it. A place outside the root, with
  `follow_outside_links`, has the default rule.
- A path that does not exist is judged by the deepest folder on it that does.
  A drop box therefore answers the same for a name in it that exists and one
  that does not.
- On Mac OS X names are compared as the volume has them, not as the request
  spells them: HFS+ also opens a file under another case or with characters it
  ignores, and `.Trash` or a tag could be reached around the check.
- In a 401 a `[UL]` folder has the subtype 5 and the id 0x2b and a `[DB]`
  folder 4 and 0x2c, from which the original client draws its icons. The
  original gives its own two folders the kind word 0x01000002; they are sent
  with the plain 2 here.
- The owner of a drop box, who on the original sees into it, is not recorded.
- The rules cannot be changed: requests 1100 to 1107 are not answered.

## Not verified

The original Linux client (1.620) lists, shows the info of a file and of an
alias, renames, creates folders, deletes, and uploads and downloads files and
whole folders with this server, and a guest sees an empty drop box. Not tried
with it: moving, aliases, emptying the trash. Not known: the meaning of the
410 lead bytes and of `+0x2c`; the guessed media types; the padding of
`exttype/` in a 413; the case rule for extensions; what the original does with
a Latin-1 name; and its listing order. The behaviour on Mac OS X (birth
time, case-insensitive renames, `/tmp` behind a link, names on disk) is
tested on 10.6.8 PowerPC with the unit tests and `kdx-cli` only.

## Interface notes for the lead

- `parseDownloadRequest()` returns nothing both for a payload shorter than the
  24-byte header, which the original drops silently, and for one whose path
  does not parse, which it refuses with a type-1 (§7.4). To tell them apart,
  check the length before calling it.
- `Share` owns no descriptors: the caller closes the ones it is given.
