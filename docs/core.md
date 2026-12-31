# The C++ core

`core/` is the KDX client without any user interface: the protocol, its
ciphers, the connections and the file transfers. A GUI or a command-line tool
sits on top through two headers, `kdx/client.hpp` and `kdx/events.hpp`.
Written 2026-12-26.

## What it does

| Area | State |
|---|---|
| Login as guest or with an account and password | done |
| User list, with joins, changes and departures; each user's colours and icon | done |
| The server's welcome text | done |
| Public chat, private messages | done |
| Folder listing | done |
| Download, upload (uploads resume where the server says) | done |
| Create folder, rename, move, move to trash, alias, file and folder info | done |
| News: groups, message list, read, post | done |
| Keeping an idle connection alive (a ping every two minutes) | done |
| Trackers: the groups of a tracker and the servers of a group | done |
| Chat rooms other than the public one, topics, invitations | not started |
| File search | not started |
| Accounts and other administration, voice, client-to-client links | not started |

The server is a library of its own beside this one, see [server.md](server.md).

## The interface

`kdx::makeClient()` returns a `kdx::Client`. Every command returns at once.
What comes of it arrives later as a `kdx::Event`, taken with `poll()`;
`notifyFd()` is readable while events wait, so any event loop can watch it.
The core's threads never call into the caller.

`kdx/address_book.hpp` keeps a user's bookmarks (name, address, login,
password, how often and when last connected) in a text file, by default
`~/Library/Application Support/openkdx/address-book.txt` on a Mac and
`~/.config/openkdx/address-book.txt` elsewhere. Passwords are stored as they
are, as the original client's address book did; the file is readable by its
owner only.

The simulated client that the GUI was first written against is kept in
`fake_client.cpp` with its own header and test. The build leaves it out
unless it is configured with `-DKDX_BUILD_FAKE_CLIENT=ON`.

Things a caller should know:

- A remote path is a list of names (`kdx::Path`), never a string with
  separators, because a name may contain a slash. `parsePath` and `formatPath`
  are for display and for typed input only.
- `download()` writes to the local path it is given and to nothing else. The
  data goes to `<file>.part` first, which is renamed when the transfer is
  complete and removed when it fails. A caller that builds the local path from
  a remote name must pass the name through `localFileName()`; a server can
  send any bytes as a name.
- Names in listings, and so in paths, are the bytes that the server sent. Only
  they name the item to it. For display pass them through `displayName()`,
  which reads what is not UTF-8 as Latin-1. The name in a `TransferProgress` is
  for display already.
- After a folder change succeeds the core lists the affected folder again, so a
  `DirListing` arrives that nobody asked for. After uploads it does so when no
  more are waiting for the same folder, and every 30 seconds until then.
- There is one queue for downloads and one for uploads, as in the original
  client, and each runs one transfer at a time in the order they were asked
  for. Until its turn comes a transfer reports `waiting`; so does one asked for
  before the server's `ServerInfo` has arrived. Transfers end when the session
  ends.
- Servers limit connections (see [protocol.md](protocol.md)), so a transfer
  uses the connection of an earlier one when there is one. It is kept for 30
  seconds and replaced when the server has closed it or serves only one
  transfer on each. After 25 new connections within five minutes the next
  transfer waits. Cancelling a transfer that runs costs a connection.
- On a Mac the core asks for the resource fork of a file and saves it with the
  file. When the fork does not arrive whole or cannot be written, the file is
  kept without it. Elsewhere forks are not asked for. Uploads send the data
  fork only.
- `Disconnected` with an empty reason answers `disconnect()`. Any other reason
  is a sentence that can be shown to the user.
- All other text in events is UTF-8 with `\n` as the only line ending. Text from
  old clients that is not UTF-8 is read as Latin-1.
- The welcome text is the `Greeting` event, sent by the servers that have
  one soon after the login. It is not a chat line.
- `getInfo()` is answered by one `FileInfo`, which carries an error text when
  the server refused. An empty path asks about the shared volume.
- An alias (`DirEntry::isAlias`) is listed as what it points to: a file with
  the target's size that can be downloaded, or a folder that can be opened.
- `User::icon` holds 32 rows of 32 pixels, or nothing when the user has no
  icon or it cannot be read.
- A tracker is reached with the same `Client`: `ConnectOptions::tracker`
  makes the connection one to a tracker, where there is no login and only
  `listTrackerGroups()` and `listTrackerServers()` mean anything. They are
  answered by a `TrackerGroupList` and a `TrackerServerList`, each with an
  error text when it failed. `Connected`, `Greeting` (a tracker may have a
  welcome text too) and `Disconnected` come as for a server; `ServerInfo` and
  the user list do not. A program that shows a tracker beside a server makes
  a second `Client` for it. The usual port is `kTrackerPort`, 10800, which
  `parseAddress()` takes when `tracker` is set and the text names none.
- What a tracker lists is whatever the tracker says. A name, a description
  and above all an address and a port are to be treated as text from a
  stranger: shown, and dialled only when the user asks.

## Layout

| File in `core/src` | Contents |
|---|---|
| `twofish.c` | Twofish from the specification, 98 MB/s on the G5 |
| `sha1.cpp`, `cipher.cpp` | SHA-1, the key of an account, the cipher wrapper |
| `frame.cpp` | frames: header scrambling, padding, a streaming decoder and encoder |
| `handshake.cpp` | the four messages that open a connection, both sides |
| `link.cpp` | one connection without its socket: bytes in, bytes out |
| `channel.cpp` | a non-blocking socket around a link |
| `messages.cpp`, `files.cpp`, `news.cpp` | the payloads of the messages |
| `transfer.cpp` | one download or upload |
| `client.cpp` | the client: one thread, one `select()` loop over all its sockets |
| `address_book.cpp` | the bookmark file |
| `fake_client.cpp` | the simulated client, not built by default |

`kdxwire` (cipher, frames, handshake) and `kdxcore` (the rest) are the two
libraries the build makes; a program links `kdxcore`.

One thread per client does all the work. It never blocks on the network: name
lookup runs on a short-lived helper thread, sockets are non-blocking, and a
transfer is one more socket in the same loop. File data is deciphered and
written 64 KB at a time, so memory use does not depend on the size of a file
or of a frame. Nothing received from a server sizes an allocation before it
has been checked.

## The story text

Both ends of a handshake prove that they hold a 1739-byte text from the
original programs by quoting 20 bytes of it. Without it no login is possible.
The build compiles it in from `core/data/story.bin`; another file can be named
with `-DKDX_STORY_FILE=...`. The text is Haxial's and opens with a notice
that forbids reproduction. It is in the repository by the owner's decision of
2026-12-27: no client can log in without it, and Haxial Software no longer
exists.

## Building

```
cmake -S . -B build -DKDX_BUILD_GUI=OFF      # leave the option out to build the GUI, openkdx, too
make -C build -j1
(cd build && ctest)
```

On the G5 add `-DCMAKE_C_COMPILER=/opt/local/bin/gcc-mp-16
-DCMAKE_CXX_COMPILER=/opt/local/bin/g++-mp-16`. The programs then need
nothing but `libSystem`.

## Tests

- `test_address_book` covers the bookmark file and the address parser.
- `test_crypto`, `test_handshake`, `test_messages`, `test_files`, `test_news`
  check the code against the vector files of kadex in `core/tests/data`, which
  come from an implementation that was verified against the original
  programs.
- `test_tracker` checks the tracker messages against records built from
  kadex's description; its request for a group is byte for byte what kadex
  recorded from the original client.
- `test_client` runs the client against a small server inside the test
  (`test_server.hpp`): logins and refusals, two clients talking, listings,
  folder changes, transfers of many sizes with queues, cancelling, resuming and
  failures, news, a tracker, and servers that misbehave.
- `kdx-cli` (`core/tools`) is a command-line client for tests against real
  servers; `kdx-cli --help` lists its commands. With `KDX_TRACE=1` in the
  environment the core prints every frame it sends and receives, with
  `KDX_TRACE=2` also the first 256 bytes of what the server sent.
- `core/tools/live-test.sh KDX_CLI KADEXD WORKDIR` starts kadex's server on
  127.0.0.1, transfers files of several sizes in both directions, compares
  them and tries the folder commands.

Run on 2026-12-26, and again with the later additions (welcome text, file
info, aliases, user icons) on 2026-12-27:

| | Linux x86-64 | G5, 10.6.8 | G4 mini, 10.6.8 |
|---|---|---|---|
| the client's nine tests | pass; all but `test_tracker` also under the address, undefined-behaviour and thread sanitizers | pass | all but `test_tracker` run, pass |
| original server 1.620 (guest and account) | all commands above, files of 0 B to 5 MB identical both ways | not run | not run |
| kadex's server | not run | `live-test.sh` passes, 20 MB both ways | `live-test.sh` passes, 20 MB both ways |

The transfers were rewritten on 2026-12-31 and tested again. On Linux the tests
pass, those of the client and of the server's engine also under the three
sanitizers; on the G5 the tests, `live-test.sh`, `server-test.sh` and the
scripts of the GUI pass, and a file of 4,294,972,296 bytes went through
`openkdxd` both ways unchanged. With the original server 1.620: 60 uploads and
40 downloads in one queue each, both queues at once, resumed uploads, names
that are not UTF-8, and a separate port for transfers. The G4 was not used for
this.

The G4 ran the programs built on the G5. With the server on the same single
1.42 GHz processor a 20 MB file moves at 6 to 7 MB/s in either direction;
the client's own share of that is 0.6 s of processor time, about 0.3 s of it
the cipher.

A public server (`kdx.erb.pw`) was read once as a guest: its name, its user
list with a name outside ASCII, and its root folder came out as the original
client shows them.

To run the original server for such a test, see `research/README.md`; it
binds every interface, and `research/bindlo.c` keeps it on 127.0.0.1.

Not tested by anything automatic, because they take too long: the login
timeout (30 s), the stalled-transfer timeout (60 s) and the ping (seen once by
hand against the original server).

## Open

- There is no event for "connecting". A front end cannot show the state
  between `connect()` and `Connected`, and a second `connect()` in that time
  starts over.
- A move makes the core list two folders, so two `DirListing` events follow
  one command.
- Resource forks are not uploaded: the original Linux server hangs up on them,
  and what a Mac server does has not been tried. Downloading them has met only
  our own test server, which follows our reading of the 412. The type and the
  creator of a file are not carried over in either direction.
- The client does not resume downloads.
- An upload cannot get past an unfinished file on the server that is longer
  than the one being sent. The original server would keep the longer one and
  report success, so the core gives up instead.
- An upload to kadex's server that broke off cannot be finished unless the
  server holds a multiple of 4096 bytes. It counts from the exact size, takes
  what we send for too much, hangs up and keeps the unfinished file, every time.
  The original does not accept the exact size.
- The user's own colours and icon cannot be set; every login sends black on
  amber and the core's default icon.

## Protocol notes from this work

The original programs decide what is right. [protocol.md](protocol.md)
describes what the core does; kadex (`protocol.md` and its Rust code) covers
more of the protocol, but is wrong or silent in places. What follows was found
or confirmed against the original programs while writing the core. "kadex"
means its state of December 2026 (commit b90d79c).

- A reply repeats the reference of its request and has the header counter 1.
  The core matches replies by that and by nothing else. kadex's server sends a
  file list unasked after every folder change, with its own reference; taking
  it for an answer attributes it to the wrong folder.
- The original server sends no acknowledgement for a Set Identity or for a
  list request, only the data. kadex's server sends both.
- The original server answers a list request for an empty folder with a 401
  that has no payload at all, not a count of zero. kadex's server sends the
  count, and its parser takes the empty payload for a broken answer. The core
  reads both as an empty folder.
- Trackers, checked on 2026-12-27 against the original `KDXTrackerServ`
  1.110 for Linux on this host and, in one short session, against a public
  tracker of long standing. kadex's description of the client's side holds:
  the 36-byte opener without a login field, version `0x01100000`, the guest
  key, then 700/701 and 702/703. Added here:
  - The tracker sends its welcome text as a 107 of its own accord, right
    after the handshake, and nothing else: no 105 and no user list. The
    original client shows the text in a window, as for a server.
  - The time at the start of a server's record is weeks or months old for
    servers that are up and counted users minutes ago, and several servers
    share one value to within minutes. It is the time since which the tracker
    has listed the server, not its last registration; the original client's
    column is headed "Date Online". The core calls it `online`.
  - The core does not send its ping to a tracker; nothing shows that the
    original does, and a tracker owes us no answer to it.
- The length in a frame header has 48 bits. Checked with a sparse file of
  4,294,972,296 bytes on the original server 1.620: one 414 declares that
  length and carries all of it. kadex reads 32 bits and concludes that the
  server cuts the length off.
- The frame after the data of a download or an upload belongs to the resource
  fork; it is empty on Linux. kadex takes it for an end marker. The core
  finishes a download without it when a server does not send it within three
  seconds.
- Resuming, refusals on a kept connection, the port for transfers in the 105
  and the limits on connections and downloads were checked on 2026-12-31
  against the same server; [protocol.md](protocol.md) has the rules. The
  pointers to most of them came from
  [scottanderson/kdx](https://github.com/scottanderson/kdx), a description of
  the protocol made independently of kadex.
- A private message to a user who is not there is refused with error 1/12.
- The answer to Get Info (410) differs between the two servers. The original
  server puts eight bytes before the record of a file list and no padding
  after it; kadex's server sends the record alone, padded to four bytes, and
  kadex's parser reads only that. The core takes the first reading when the
  lengths fit it exactly and the second otherwise. `test_files` holds answers
  captured from both.
- The kind word of a record is 1 for a file, 2 for a folder, 4 for an alias to
  a file and 0x44 for an alias to a folder, whose type reads `alias/folder`
  (original server 1.620). kadex counts every even value as a folder, which
  makes an alias to a file a folder.
- The original server refuses Get Info on a missing item with error 3/102,
  which the core words as "No such file or folder"; the wording is ours.
- A Create Alias (403) with the body of a Move puts an alias into the
  destination; deleting the alias leaves the target.
- Downloads are always asked for with the flag byte 0, so the file travels
  under the frame cipher. With bit 0 set the server deciphers the file with
  the connection's key before the frame layer enciphers it with the same key,
  so the two cancel and the file bytes cross the network in the clear. This
  follows from kadex's description and code; it was not measured here.
