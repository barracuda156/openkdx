# The server

`openkdxd` is a KDX server: it lets the original Haxial client, `openkdx` and
kadex's client log in, talk, read and post news, and move files. It is the
`kdxserver` library in `core/src/server` behind one public header,
`kdx/server.hpp`, and a small program around it, `core/tools/openkdxd.cpp`.
Written 2026-12-27.

## What it does

| Area | State |
|---|---|
| Login as guest or with an account and password | done |
| User list, each user's name, colours and icon | done |
| The welcome text | done |
| Public chat, chats that users open, topics, invitations | done |
| Private messages, broadcasts, user info, disconnecting a user | done |
| Folder listing, file and folder info | done |
| Download; upload, resumed where it stopped | done |
| Create folder, rename, move, alias, move to trash, empty trash | done |
| Upload folders and drop boxes, by the tag in a folder's name | done, with the three stock rules only |
| News: groups, messages, posting, deleting; making and changing groups | done |
| Accounts and classes, kept in a file; changed from a client or from the command line | done |
| Changing the rules of folder access from a client | not started |
| Server settings from a client, the two monitors, the server's history | not started |
| File search and the catalogue, launching a file | not started |
| Listing the server on a tracker | not started |
| Voice, client-to-client links, remote display | not started |

## Running it

```
openkdxd --share /path/to/files --data /path/to/state
openkdxd -c /path/to/openkdxd.conf
```

`--share` is the folder whose contents users see. `--data` is where the
server keeps its accounts and its news; it is made on the first start and
only the server's own user can read it. A configuration file can hold all
of it; `core/data/openkdxd.conf.sample` shows every key, and
`docs/server/notes-config.md` describes the format. Options after `-c`
override the file.

The server writes one line to standard error for each login, departure and
transfer and for each caller it turns away. It runs in the foreground; a
launchd job or `nohup` keeps it. It stops on SIGINT or SIGTERM.

A fresh server has one account, `guest`, with no password, and the three
stock classes of the original server, with its nine custom ones. Accounts are
made from the command line, with the server stopped or running (a running
server takes the change over within a second), or from a client by an account
that may:

```
openkdxd --data DIR account add admin --class Administrator
openkdxd --data DIR account add anna --real-name "Anna K."
openkdxd --data DIR account password anna
openkdxd --data DIR account remove anna
openkdxd --data DIR account list
```

The password is asked for twice on a terminal, read from standard input
when that is not a terminal, or taken from the first line of
`--password-file`. To close the server to guests, remove the `guest`
account. A user who is logged in under an account that is removed is
disconnected.

The server does not start when its accounts or its news cannot be read whole.
It says what is wrong and where; both are text files that can be repaired.

## What a user may do

Two things decide, as on the original server.

The account's privileges: sixteen bytes of bits, the class's with the
account's own overrides. `core/src/server/privileges.hpp` names them. A
fresh Guest may log in, chat, send messages, read news, download and
upload, and use any name; a User may do more; an Administrator everything.

The folder: a folder whose name ends in a tag in square brackets follows the
rule of that tag, and so does everything inside it that has no tag of its
own. There are three rules, the ones a fresh original server has:

| Tag | For Administrators | For everybody else |
|---|---|---|
| none | everything | see, list, download, alias out, copy out |
| `[UL]` | everything | all but move out, delete, rename, change attributes and overwrite |
| `[DB]` | everything | put things in; the contents cannot be listed or read |

So a folder called `Uploads [UL]` takes uploads from anybody who may upload
at all, and nothing else does. The rules cannot be changed yet.

## Layout

| File in `core/src/server` | Contents |
|---|---|
| `engine.cpp` | the server: the poll loop, connections, logins, the user list, transfers |
| `peer_link.cpp` | the answering side of one connection without its socket: handshake, then frames |
| `session.hpp` | what request handlers see: `Session`, `Hub`, `Request`, the error codes |
| `privileges.hpp` | the privilege bits |
| `accounts.cpp`, `accounts_wire.cpp`, `handlers_accounts.cpp` | accounts and classes, their file, requests 502 to 551 |
| `share.cpp`, `files_wire.cpp`, `handlers_files.cpp` | the shared folder on disk, requests 400 to 421 |
| `folder_rules.hpp` | what a folder allows, by the tag in its name |
| `news_store.cpp`, `news_wire.cpp`, `handlers_news.cpp` | the news board, its files, requests 600 to 614 |
| `chats.cpp`, `chat_wire.cpp`, `handlers_chat.cpp` | chats, private messages, requests 150 to 223 and 300 |
| `config.cpp` | the configuration file |

One thread does everything, in one `poll()` loop over non-blocking sockets,
like the client. File data moves 64 KB at a time, so memory use does not
depend on the size of a file. Stores are written whole to a temporary file
and renamed, before the request that changed them is answered. Details of
each part, the formats of the files and what each part leaves unverified
are in `docs/server/notes-*.md`.

How a connection goes: the caller's opener names an account or, for a
transfer, a user who is logged in. The server answers with a challenge,
checks the proof under the account's key (or, for a transfer, the key it
gave that user at login) and proves itself in turn. A caller it does not
know is refused only after its proof has been read, as a wrong password is.
A login then gets the user list, the server's description with its transfer
key, and the welcome text; everybody else is told. A caller who gives no
account gets `guest`. A transfer connection carries any number of downloads
(412) and uploads (415) one after another, and the listings and new folders
that the transfer of a whole folder takes. A request this server does not
have is answered with 1/4, *Operation is unimplemented*.

## Limits and protections

- At most `max_connections` connections (256), `max_per_address` from one
  address (16) and `max_transfers_per_user` transfers at a time for a user
  (8). A caller over a limit is hung up on. The program raises its limit of
  open files to what that takes.
- An operator can disconnect a user from a client and ban the address for a
  time. Bans are kept until the server stops.
- A caller has 30 seconds to log in. A transfer connection on which nothing
  moves for two minutes is dropped. `idle_timeout` drops silent logins; it is off by
  default, because clients ping.
- A request is at most 64 KB. A login may send 80 requests at once and 20 a
  second after that, a transfer connection 1000 and 250; beyond it the server
  stops reading from the connection until the allowance is back, which slows
  the sender down without an error.
- A login that does not take what it is sent is dropped once 4 MB wait for
  it.
- Names from clients never become paths before they are checked: no
  separators, no `.` or `..`, nothing beginning with a dot, and the result
  must lie inside the shared folder unless `follow_outside_links` is set.
- The resource fork of an upload is read and thrown away; downloads have none.
  A download can start further on in the file, as with the original server.
- The cipher of the protocol hides traffic from a casual observer and no
  more. A password's key is derived without salt, and the accounts file
  holds those keys: who reads it can log in as anybody. The file is mode
  0600.

## Tests

- `test_srv_link`: the answering side of a connection against the client's
  calling side, without sockets: logins, refusals, a transfer's opener,
  frames in pieces.
- `test_srv_accounts`, `test_srv_files`, `test_srv_news`, `test_srv_chat`,
  `test_srv_config`: each part alone, its requests put through the fakes in
  `core/tests/fake_hub.hpp`, checked against the client's own builders and
  parsers and against kadex's vectors where there are some.
- `test_srv_engine`: the whole server on loopback with the real client core,
  and with a caller that can break the order of things.
- `core/tools/server-test.sh KDX_CLI OPENKDXD WORKDIR`: the two programs
  against each other, every transferred file compared.

The original Linux client 1.620 has been used against the server by hand: what
works with it and what was not tried is at the end of each
`docs/server/notes-*.md`.
