# openkdx

A clean-room, open-source reimplementation of the **Haxial KDX** messaging/BBS
client and server protocol.

KDX is an obsolete (circa 2001-2005), closed-source, encrypted client/server
communications system: text chat, voice chat, private messages, news/forums,
file transfer, and trackers. The original Mac/Windows/Linux apps by Haxial
Software are abandonware. This project documents the wire protocol and builds
a free, interoperable client and server.

## Status

There is a working client core in C++ (`core/`): login, users, chat, private
messages, file listing, downloads, uploads, folder changes, news and the
server lists of trackers, tested against the original server 1.620, the
original tracker 1.110 and kadex's server, on Linux and on Mac OS X 10.6
PowerPC. See [docs/core.md](docs/core.md). A prototype GUI on
the Agar toolkit uses it.

There is a server, `openkdxd`, with accounts and classes, files with
transfers, drop boxes, news, chats and private messages. It works with this
client and with the original one. See [docs/server.md](docs/server.md) for how
to run it and for what it does not have.

The protocol itself is documented best by the kadex project
(https://github.com/darktka/kadex), whose specification and test vectors the
core is written and checked against. The notes below and `docs/protocol.md`
are this project's own earlier findings; where they disagree with kadex,
kadex is right.

- **Transport**: TCP, default server port **10700** (alt + file-transfer ports
  configurable). Client binds TCP 10600 for client-to-client (DCC). A UDP socket
  is used for tracker/voice.
- **Record cipher**: **standard Twofish, 256-bit key**, confirmed against the
  official Twofish known-answer test vector using the original binary as an
  oracle. Blocks are 16 bytes, loaded little-endian. No custom S-boxes.
- **Hash**: standard **SHA-1**.
- **Framing**: each record = a 16-byte header block (encrypted first) carrying a
  type and length, followed by the body encrypted block-by-block; short final
  blocks are padded with an ANSI-C LCG (`x = x*0x41C64E6D + 0x3039`).
- **Message types**: 164 named commands recovered, grouped by range (1xx session,
  2xx chat, 3xx private message, 4xx files, 5xx accounts, 6xx news, 7xx tracker,
  8xx process monitor, 9xx remote view, 10xx voice, 11xx folder access). See
  [docs/commands.md](docs/commands.md).
- **Handshake**: a key-*confirmation* exchange (36- then 44-byte messages).
  No RSA/DH: each side proves a shared 256-bit Twofish key derived from the
  password (the guest key is a constant) by sending `Twofish(SHA1(interleave(
  key, nonces)))`. Handshake messages are scrambled by a `2*x+0x4878` word PRNG.
  Validated end-to-end against a live capture in `tests/test_vectors.py`.

Full notes: [docs/protocol.md](docs/protocol.md).

## Layout

| Path | Contents |
|------|----------|
| `docs/` | Protocol spec, recovered command table, extracted app documentation |
| `tools/` | Reverse-engineering helpers (see below) |
| `research/` | Scripts to run the original i386 binaries on a modern host |
| `kdxproto/` | The reimplementation (Python reference library) |
| `core/` | C++ client core without any GUI, its tests and `kdx-cli`; see `docs/core.md` |
| `core/src/server/` | `openkdxd`, the server; see `docs/server.md` |
| `gui/agar/` | `openkdx`, the client: a GUI on the Agar toolkit; see `docs/agar-gui/handover.md` |

### tools/

- `funcs.py` — function-boundary and call-graph queries over an `objdump -d` file.
- `stracenet.py` — turn an `strace -xx -e trace=%network` log into tagged hex dumps.
- `trace.py` — a gdb Python tracer that hooks the cipher/hash/socket routines and
  logs every call with plaintext (`KDX_ADDRS=...`, `KDX_TRACE_LOG=...`).
- `kat.py` — drives the binary's own Twofish as an oracle (known-answer test).
- `xctl.py` — headless X11 driver (screenshot/click/type/focus) for the GUI client
  under Xvfb; the original toolkit needs explicit input focus with no window manager.

## Legal

This is interoperability reverse engineering of an abandoned protocol. The
original Haxial binaries are **not** redistributed here; download them yourself
(e.g. from preterhuman.net) for testing. No original code is copied; the
reimplementation is written from behavioral observation and protocol analysis.

## License

BSD 2-Clause, see [LICENSE](LICENSE). It does not cover these files, which are
the work of others:

| Files | Origin |
|-------|--------|
| `gui/agar/assets/kdx.css` | Derived from Agar's stylesheet, BSD 2-Clause (`LICENSE-Agar.txt` beside it) |
| `gui/agar/assets/fonts/` | DejaVu fonts, under their own free license (`LICENSE-DejaVu.txt` there) |
| `core/tests/data/*-vectors.txt` | kadex, MIT (`LICENSE-kadex.txt` there) |
| `core/data/story.bin` | A text by Haxial Software that the handshake requires |
| `docs/kdx-client-docs.txt` | Text of Haxial Software's client manual |
