# The KDX protocol

What a program needs to open a KDX connection and exchange messages over it.
Everything here is what `core/` does, and it has been checked against KDX
Server 1.620, the Linux client (beta 5) and KDX TrackerServ 1.110, unless a
line says otherwise.

The layouts of the individual messages are in the code: `messages`, `files`,
`news` and `tracker` in `core/src` for the client's side, the `*_wire` files
in `core/src/server` for the server's. The specification of kadex
(https://github.com/darktka/kadex, `protocol.md`) describes many more of them
in prose. [core.md](core.md) lists where the original programs do something
else than kadex.

Integers are big-endian unless noted. `be32(x)` reads four bytes that way.

## Connections

| Port | Use |
|---|---|
| TCP 10700 | a server: logins and file transfers |
| TCP 10800 | a tracker |
| UDP 10800 | a server registering with a tracker (from kadex; not implemented here) |
| TCP 10600 | client-to-client links of the original client (not implemented here) |

A login keeps one connection open. Transfers use another, to the same port or
to one that the server names in Server Info (105); the original server then
takes transfers on both. A connection to a tracker is made like a login, without a login name.

Every connection starts with a handshake of four messages and then carries
frames in both directions.

## Keys

A connection is enciphered with Twofish under a 256-bit key that is never
sent. For an account it comes from the password:

| Bytes of the key | Contents |
|---|---|
| 0 to 19 | SHA-1 of the password |
| 20 to 27 | the first 8 bytes of that SHA-1 again |
| 28 to 31 | a 32-bit hash of the password: `h = 1`, then for each byte `h = h * 0x01000193 ^ byte` |

An empty password, which is the guest's and every tracker's, has a fixed key
instead. Its 32-bit words 0, 2, 4, 6 and 7 are the SHA-1 of nothing and words
1, 3 and 5 are constants; see `kGuestKey` in `core/src/cipher.cpp`.

A transfer connection uses the key that the server gave the client in Server
Info (105).

Both primitives are standard. The original server's own Twofish routine gives
the published result for the all-zero 256-bit key and block, so any correct
library works.

## Handshake

| | From | Bytes | Contents |
|---|---|---|---|
| 1 | caller | 36 and a login field | opener |
| 2 | server | 36 | challenge |
| 3 | caller | 44 | proof |
| 4 | server | 44 | proof, or a refusal |

**Opener and challenge** share a head:

| Offset | Contents |
|---|---|
| 0 | sequence word, see Scrambling |
| 4 | `%TXP` |
| 8 | `%KDX` |
| 12 | version: `0x01100000` plus the length of the login name from the caller, `0x01200000` from the server |
| 16 | zero |
| 20 | position in the story text that the other side is to quote |
| 24 | three 32-bit words, little-endian, new for each connection |
| 36 | opener only: the login field |

The login field is

- for a login, the name, 3 to 31 bytes, padded with zeros to a multiple of 4;
- for a transfer, 8 bytes with a zero byte and then the caller's user id on
  the server (`be32` at offset 37); the version is then `0x01100005`;
- for a tracker, absent.

**Proof:**

| Offset | Contents |
|---|---|
| 0 | 20 bytes: SHA-1 over 44 bytes, its first 16 bytes then enciphered as one Twofish block |
| 20 | 20 bytes of the story text from the position the other side asked for |
| 40 | `0x10`, then three zero bytes |

The 44 bytes are the eight words of the key with the three words `n` that the
other side sent woven in: `k0 n0 k1 k2 n1 k3 k4 n2 k5 k6 k7`.

The story text is 1739 bytes that both original programs contain
(`core/data/story.bin`). A position beyond its last 20 bytes cannot be quoted;
a server takes the caller's position modulo the number of valid ones.

**Refusal:** the head of a challenge in a message of 44 bytes, with `0x01` at
offset 40. `openkdxd` answers an unknown account and a wrong password alike.

**Scrambling.** Each of the four messages is XORed with a keyless stream from
its second word on, the same way in both directions:

    x = be32(first word of the message)
    for each later word w:  x = 2 * x + 0x4878;  w ^= x        (mod 2^32, big-endian)

The first word of openers, challenges and refusals is a sequence number XOR
`0x201F7790`. A proof keeps its own first word.

## Frames

After the handshake everything is a frame: a header block of 16 bytes and a
payload padded to a multiple of 16, enciphered block by block (ECB) under the
connection's key.

| Header field | Bits | Contents |
|---|---|---|
| reference | 32 | the sender's running number; a reply repeats its request's |
| type | 32 | the message, see [commands.md](commands.md) |
| counter | 16 | 1 in a reply, 0 otherwise |
| length | 48 | payload bytes without the padding |

Before it is enciphered the header is scrambled without a key. With
`p0` the reference, `p1` the type, `p2` the counter and the high 16 bits of the
length together and `p3` its low 32 bits:

    w0 = ror(p1, 19) ^ 0x6e7dfd34
    w1 = rol(p2, 26) ^ 0xe152da04
    w2 = rol(p0,  7) ^ 0xa95a759b
    w3 = ror(p3,  3) ^ 0x06992e25

For example `6e717d34 e152da04 82a501ca a6992e60`, captured from the original
client, is type 100 with 557 bytes.

The padding repeats the four bytes, in little-endian order, of
`reference * 0x41C64E6D + 0x3039`.

The cipher has no initial vector and frames carry no checksum: equal blocks
look equal, and changed data is not detected.

## Messages

Payloads are fixed layouts, one for each type. Strings have their lengths in
the fixed part and follow it. Text is UTF-8, or Latin-1 from some old clients;
a line may end in CR. The original Linux server sends the name of a file as the
bytes it has on disk, whatever they are, and finds the file only by the same
bytes. Times are milliseconds since 1900-01-01 UTC in 64 bits,
0 for none.

A type 1 message reports the outcome of a request: two 16-bit numbers, 0/0 for
done and anything else for a refusal, and the type of the request in 32 bits.
Not every request gets one. A request for data is answered by the data.

The types come in groups:

| Types | Subject |
|---|---|
| 100 to 191 | session, users, server settings and history |
| 200 to 223 | chat |
| 300, 301 | private messages |
| 400 to 453 | files |
| 502 to 551 | accounts and classes |
| 600 to 614 | news |
| 700 to 721 | trackers |
| 800 to 804 | process monitor |
| 900 to 905 | remote display |
| 1000 to 1003 | voice |
| 1100 to 1107 | folder access |

### After a login

The client sends Set Identity (100) with its name, colours and icon, and joins
the public chat (202, chat 1). The server sends the user list (101), Server
Info (105) and its welcome text (107) if it has one. A 105 starts with the
transfer key (32 bytes), the port for transfers (32 bits, 0 for the port of
the login) and the client's user id (32 bits). A client that is idle sends a Ping (108) now and
then; this one does every two minutes.

### Transfers

On a connection opened with the user id and the transfer key:

| Download | Upload |
|---|---|
| 412, where to start and the path | 415, the folder, name, sizes and dates |
| 413, sizes and dates | 416, how many bytes the server already holds |
| 414 with the file | 417 with the rest of the file |
| 414 with the resource fork | 417 with the resource fork |
| | 418, done |

Sizes are 64 bits at the start of a 413 or 415: the file's, then the resource
fork's. Each of the two frames is sent even when it is empty. The first 414
repeats the reference of the request and has the counter 1; the second, and
the 418, are frames of the server's own with the counter 0. The original server
sends a file of any size in one frame, and hangs up on an upload split into
more.

The original Linux server has no resource forks. It takes a 415 that announces
one as long as the frame for it is empty, and hangs up when it is not. How the
servers for the Mac deal with forks has not been observed.

**Resuming a download.** A 412 starts with two offsets of 64 bits, for the file
and for the resource fork. The server rounds the first down to a multiple of
4096 and sends the file from there; the 413 still gives the full size, and at
or past the end the 414 is empty. kadex gives all ones for the second and calls
it "whole file". We take it for "no fork wanted", since the server puts the same
into its 416 and then takes no fork; no server with forks was there to confirm
it.

**Resuming an upload.** A 416 gives the size of the unfinished file as it is.
When that is less than the size of the file, both sides go on from there
rounded down to a multiple of 4096; otherwise nothing is left to send and both
frames are empty. The original server hangs up when the length of the first
frame is not what it expects from this. A file held that is longer than the one
announced is kept at its own length and confirmed.

**Several transfers.** One connection carries transfers one after another, with
folder listings between them; the original client moves whole folders that way.
A request that is refused leaves the connection usable. A request during a
transfer ends it.

**Limits of the original server.** It takes few connections from one address:
in a test the 31st in a short time was refused and the address blocked, for
the login as well (error 4/119, "Banned for flooding"). According to
[scottanderson/kdx](https://github.com/scottanderson/kdx) the numbers are 6 at
a time and 30 in 300 seconds, and the block lasts an hour. A second download by
the same user while one is running is refused with 100/3 when the file is over
256 KB. The requests of a login are counted too, those on a transfer
connection are not: a guest was warned about flooding at the 40th within two
minutes, and the same source has a ban following soon after. The limits depend
on the class of the account.

By its manual, the original client keeps two queues for each server, one for
downloads and one for uploads.

### Trackers

700 asks for the groups (701), 702 with the name of a group for its servers
(703). A group without servers is answered with an empty payload. A tracker
sends its welcome text (107) of its own accord after the handshake, and no
Server Info or user list.

## Addresses in the original server

For `tools/trace.py`, in KDX Server 1.620 for Linux:

| Routine | Address |
|---|---|
| Twofish key schedule | `0x8062840` |
| Twofish encrypt, decrypt | `0x806565c`, `0x8066024` |
| SHA-1 | `0x807bbfc` |
| frame builder | `0x80863b4` |
| handshake: build, parse, verify | `0x808751c`, `0x8085a04`, `0x808584c` |
