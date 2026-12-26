# KDX protocol reverse-engineering notes

> These are the project's early notes (November 2026). Parts are superseded:
> message bodies are fixed big-endian layouts, not `(id, length, bytes)`
> tuples, and the three "unexplained" words of the guest key are constants.
> The kadex specification is the reference now; `docs/core.md` lists what
> the C++ core added to it.

Working notes. Targets: KDX Server 1.620 (Linux, i386) and KDX Client beta5 (Linux, i386)
from preterhuman.net. Both are stripped ELF binaries built with GCC 3.x (libstdc++.so.5).

## Running the originals on a modern x86_64 host (no root)
- `sysroot/root`: i386 Ubuntu noble libs + Debian lenny libstdc++5, extracted with dpkg-deb.
- `run32.sh <binary>` runs an i386 binary via the sysroot's ld-linux.so.2.
- `sysroot/xroot`: Xvfb (patched so xkbcomp is looked up in /tmp/xkb), start with
  `LD_LIBRARY_PATH=sysroot/xroot/usr/lib/x86_64-linux-gnu sysroot/xroot/usr/bin/Xvfb-patched :99 -screen 0 1280x900x24`
- `xctl.py`: screenshot / click / type / focus helper (python-xlib + Pillow). The Haxial
  toolkit needs explicit X input focus (no window manager), `xctl.py focus` handles that.
- `stracenet.py`: turns `strace -xx -e trace=%network,read,write` logs into hex dumps.

## Facts established so far
- Default server TCP port 10700 (alt port and separate file-transfer port configurable).
  Client binds TCP 10600 for DCC (client-to-client).
- Server also opens a UDP socket (tracker registration / NetFone voice?).
- Server socket options: SO_SNDBUF/SO_RCVBUF 128k, TCP_NODELAY, SO_KEEPALIVE.
- Crypto primitives present in both binaries: SHA-1 (unrolled, 20 K-constants) and
  Twofish (q0/q1 permutation tables). No DES/AES/Blowfish/MD5/RSA/DH constants found yet.
- Command IDs: see `commands.md` (164 named commands, grouped by hundreds:
  1xx session, 2xx chat, 3xx PM, 4xx files, 5xx accounts, 6xx news, 7xx tracker,
  8xx process monitor, 9xx view display, 10xx voice, 11xx folder access).
  Command 117 is named "SKPK" (session key / public key?).
- Settings file KDXServer.stg starts with magic "%KDXSSTG"; Accounts.dat is encrypted.
- Error strings include "The protocol version of the remote host is too OLD / more recent",
  so there is a protocol version negotiation in the handshake.

## Captured handshake (guest login, name "tester")
    C->S  36 bytes   (random-looking)
    S->C  36 bytes   (random-looking, ends 00 a0 00 f3)
    C->S  44 bytes
    S->C  44 bytes
    C->S 576 bytes   bytes 0x20..0x22f identical in both directions, 128-byte period
    S->C 576 bytes   from 0x40 on; first 0x20 and last 0x10 bytes differ per direction
    S->C 112 bytes   first "real" message?
Hypothesis: ECB-mode block cipher (Twofish, 16-byte blocks) with the same key in both
directions, or an echo. To be confirmed by breaking at the cipher routine.

## Confirmed by live tracing (gdb hooks on the running server)
Instrumented the server's cipher and hash routines and the socket calls, then drove
the real client against it headlessly. Established:

- **Record cipher is Twofish** with a 256-bit key, one key schedule per connection
  (`twofish_setkey(ctx, key32)` at server 0x8062840 / client 0x80a9624).
  Block encrypt = server 0x806565c, decrypt = server 0x8066024.
- **Hash is SHA-1** (one-shot `sha1(out20, data, len)` at server 0x807bbfc).
- **Framing**: each outbound record is built by one routine (server 0x80863b4):
  a 16-byte header block { be32 magic-ish/len, be32 type, ... } is encrypted first,
  then the body is encrypted block-by-block (ECB, 16-byte blocks). Short tails are
  padded; the last partial block mixes in an LCG (`x = x*0x41c64e6d + 0x3039`).
- **Handshake** (guest, no login): C->S 36, S->C 36, C->S 44, S->C 44, then the
  bulk 576-byte exchange and a first 112-byte server->client record. The 44-byte
  messages are SHA-1 key-confirmation values. Command 117 "SKPK" is the key/public-key
  exchange step.
- The LCG constant 0x41c64e6d/0x3039 (ANSI C rand) is used for padding, and a fixed
  obfuscation constant 0x201f7790 appears in the 44-byte builder.

## Tooling added
- `trace.py`  gdb Python tracer; env `KDX_ADDRS=setkey=..,encrypt=..,decrypt=..,sha1=..,send=..,recv=..`
  and `KDX_TRACE_LOG`. Logs every cipher/hash/socket call with plaintext.
- `gdb32.sh`  runs the user-extracted gdb (no root).
- `funcs.py`  function-boundary + call-graph over an objdump file.
- `run32dbg.sh` + `*-dbg.lexe`  PT_INTERP patched to /tmp/l/ld.so so gdb debugs them directly.

## Next steps for a clean-room reimplementation
1. Nail the exact key-exchange math (trace the 36/44-byte builders and the "SKPK" path;
   confirm whether it is DH, RSA, or a hash-based scheme).
2. Define the record header struct (type = the command IDs in commands.md).
3. Decode a few whole records (file list, chat) to fix field encodings (the body uses
   be32 lengths + UTF-8/UTF-16 strings; settings file uses "%KDXSSTG" with be32 offsets).
4. Build a Python reference that completes the handshake against the real server, then
   grow client + server from the command table.

## CONFIRMED: record cipher is standard Twofish-256
Used the server's own `twofish_setkey`/`encrypt` as an oracle on the official Twofish
ECB known-answer vector (256-bit all-zero key, all-zero plaintext):
    binary  = 57ff739d4dc92c1bd7fc01700cc8216f
    expected= 57ff739d4dc92c1bd7fc01700cc8216f   (official KAT)  -> EXACT MATCH
So any vetted Twofish library interoperates; no custom S-boxes. Key is 256-bit.
Blocks are loaded little-endian (standard). Hash is standard SHA-1.

## Handshake cracked: key confirmation + message obfuscation (2026-11-11)

Static analysis of the server's key routines (0x808584c verify, 0x808751c build,
0x8085a04 parse) plus the existing live trace now explain the handshake crypto.
Every claim below is checked against captured ground truth in `tests/test_vectors.py`
and reproduced by the `kdxproto` reference modules.

### Session key (guest / empty password)
The 256-bit Twofish key is **not transmitted**.  For a guest it is `SHA1("")`
expanded to 32 bytes: the five SHA-1 words land at key word positions 0, 2, 4, 6, 7,
with three other 32-bit words interleaved at positions 1, 3, 5.  The three extra
words (`caaebe6e ba8e29ba 18a2b5c4` in the capture) are **not** a slice of any
obvious hash and appear only as the key itself; they are the one open piece of
the key derivation (almost certainly the exchanged handshake nonces).  Each peer
sets one Twofish schedule per connection via `twofish_setkey(ctx, key32)`.

### Key confirmation (the 44-byte messages)
Each side proves it holds the key without sending it:

1. Build a 44-byte buffer interleaving the 8 key words with 3 nonce words:
   `k0 n0 k1 k2 n1 k3 k4 n2 k5 k6 k7`.  One direction uses the nonce triple at
   session+0x68, the other the triple at session+0x74.
2. `SHA1` that 44-byte buffer (20-byte digest).
3. Twofish-encrypt the first 16 bytes of the digest; that becomes word 0 of the
   outgoing message.
4. Run the rest of the message through the obfuscation PRNG below, then send.

Verified: the reconstructed interleave buffers hash to the exact digests seen in
the trace for both directions (`00f15a09…` incoming, `26ab20d9…` outgoing), and
Twofish of the first block matches word 0 on the wire.

### Message obfuscation PRNG
The 36- and 44-byte handshake messages are scrambled by a word PRNG; word 0 is
left alone and each later word is XORed with a stream word:

    seed = field78 ^ 0x201F7790
    x = seed;  for each later word:  x = (2*x + 0x4878) & 0xFFFFFFFF;  word ^= bswap32(x)

Recovered the keystream from the live 44-byte message and confirmed it follows
`x <- 2*x + 0x4878` in the byte-swapped domain exactly (two independent steps).
Because it is a pure XOR, the same routine obfuscates on send and de-obfuscates
on receive.  Constants: mix `0x201F7790`, step add `0x4878`.

### First server record (type/body encoding)
The first 112-byte record (standard record frame: encrypted header block, then
ECB body, LCG tail padding) decodes to `(id=2, len=10, "New Server")` plus the
version `0x654` (1620) and a copy of the key.  So record bodies are
`(id, length, bytes)` tuples.  The **header block** is additionally scrambled and
does not yet read as plain type+length — that is the next thing to pin down.
