# openkdx

A free client and server for the **Haxial KDX** protocol.

KDX is a chat and bulletin-board system from the early 2000s: text and voice
chat, private messages, news, file transfer, and trackers that list servers,
all over an enciphered connection. The programs by Haxial Software for Mac,
Windows and Linux were closed source, and the company is gone. The programs
here talk to the original ones and to each other.

| Program | What it is |
|---|---|
| `openkdx` | a graphical client that follows the original's look, on the Agar toolkit |
| `openkdxd` | a server |
| `kdx-cli` | a command-line client, for scripts and tests |

## Status

| | Client | Server |
|---|---|---|
| Login as guest or with an account; user list with colours and icons; welcome text | yes | yes |
| Public chat, private messages | yes | yes |
| Other chats, topics, invitations | no | yes |
| File listing and info, download, upload with resuming | yes | yes |
| Folders, renaming, moving, aliases, trash | yes | yes |
| Upload folders and drop boxes | shown | yes, with fixed rules |
| News: reading and posting | yes; posting only with `kdx-cli` | yes |
| Managing accounts, classes and newsgroups | no | yes; accounts also from the command line |
| Trackers | browsing | not listed on them yet |
| File search, server settings from a client, voice, client-to-client links | no | no |

`openkdx` handles one server at a time and cannot set your own colours and
icon yet.

The client side has been used against the original server 1.620, the original
tracker 1.110 and the server of [kadex](https://github.com/darktka/kadex), and
the server with the original Linux client as well as with this one. What was
tried and what was not is in [docs/core.md](docs/core.md),
[docs/server.md](docs/server.md) and
[docs/agar-gui/handover.md](docs/agar-gui/handover.md).

Platforms: Mac OS X 10.6 on PowerPC, which is the main target, and Linux,
where the graphical client has not been tried. Nothing has been tried on Mac
OS X 10.5 or on current macOS.

## Building

It takes CMake 3.16 and a C++17 compiler; the graphical client also needs Agar
1.7 and is left out when `agar-config` is not found.

```
cmake -S . -B build        # -DKDX_BUILD_GUI=OFF for the server and kdx-cli alone
make -C build
(cd build && ctest)
```

On Mac OS X 10.6 name a recent GCC with `-DCMAKE_C_COMPILER` and
`-DCMAKE_CXX_COMPILER`. `make install` installs the programs.

```
openkdxd --share /path/to/files --data /path/to/state
kdx-cli localhost ls
openkdx --driver cocoa     # on a Mac
```

A new server lets in guests only; [docs/server.md](docs/server.md) shows how
to add accounts. `kdx-cli --help` lists its commands.

## The protocol

- A connection starts with a handshake of four messages in which each side
  proves that it knows the key and holds a certain text from the original
  programs. The key comes from the password and is never sent.
- After that, messages travel in frames enciphered with standard Twofish under
  that 256-bit key. This keeps out a casual observer and no more: there is no
  integrity check and equal blocks look equal.
- Servers listen on TCP port 10700, trackers on 10800. Files travel over a
  second connection.

[docs/protocol.md](docs/protocol.md) has the details and
[docs/commands.md](docs/commands.md) the names of the 164 message types.

The kadex project has a very complete description of the protocol, and this
code owes much to it. [scottanderson/kdx](https://github.com/scottanderson/kdx)
is a second one, made independently. Neither is the last word, though: where
they and the original programs disagree, openkdx follows the original programs.
Differences found so far, against kadex of December 2026:

- The original server answers the listing of an empty folder with an empty
  message. kadex's server sends a count of zero, and its own parser takes the
  original's answer for a broken one.
- In the original's answer to Get Info, eight bytes come before the record.
  kadex neither sends nor expects them.
- An alias to a file is a file. kadex takes it for a folder.
- kadex's server sends a folder listing nobody asked for after every change to
  a folder; the original does not.
- The length of a frame has 48 bits, so a file can be larger than 4 GB. kadex
  reads 32 and refuses such files.
- An interrupted upload goes on from a multiple of 4096 bytes. kadex goes on
  from the exact size, which the original server does not accept.
- Server Info names a port for transfers in front of the user id. kadex reads
  both as one number.
- The date in a tracker's list appears to be the time since which a server has
  been listed; kadex reads it as the last registration.

`openkdx` and `kdx-cli` work with either server.
[docs/core.md](docs/core.md) has the full list and how each was found.

## Layout

| Path | Contents |
|------|----------|
| `core/` | the client library, the server library, `kdx-cli`, `openkdxd` and their tests; see `docs/core.md` and `docs/server.md` |
| `gui/agar/` | `openkdx`; see `docs/agar-gui/handover.md` |
| `docs/` | documentation |
| `research/` | how to run the original i386 Linux programs on a current host |
| `tools/` | helpers for studying them |
| `notes/` | the table of message types as extracted from them |
| `kdxproto/`, `tests/` | a small Python model of the handshake's cryptography, tested against a captured login |

The helpers in `tools/`:

- `funcs.py` finds function boundaries and calls in `objdump -d` output.
- `stracenet.py` turns an `strace` log of network calls into hex dumps.
- `trace.py` is a gdb script that logs the cipher, hash and socket calls with
  their plaintext.
- `kat.py` runs the published Twofish test vector through the original
  server's own routine.
- `xctl.py` drives the original graphical client under Xvfb: screenshots,
  clicks, typing.

## Legal

openkdx exists for interoperability with abandoned software. It is written
from observing and analysing the original programs and from kadex's published
specification, and contains none of their code. The original programs and
their manual are not distributed here; the programs can be found at
preterhuman.net. The one thing taken from them is the text that the handshake
requires.

## License

BSD 2-Clause, see [LICENSE](LICENSE). It does not cover these files, which are
the work of others:

| Files | Origin |
|-------|--------|
| `gui/agar/assets/kdx.css` | Derived from Agar's stylesheet, BSD 2-Clause (`LICENSE-Agar.txt` beside it) |
| `gui/agar/assets/fonts/` | DejaVu fonts, under their own free license (`LICENSE-DejaVu.txt` there) |
| `core/tests/data/*-vectors.txt` | kadex, MIT (`LICENSE-kadex.txt` there) |
| `core/data/story.bin` | A text by Haxial Software that the handshake requires |
