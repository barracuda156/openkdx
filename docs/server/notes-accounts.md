# Server part: accounts and classes

`Accounts` (`core/src/server/accounts.{hpp,cpp}`) holds the accounts and
their classes. `accounts_wire.{hpp,cpp}` reads and writes the messages,
`handlers_accounts.cpp` answers 502, 504, 505, 507, 508, 509, 511, 512 and
550. `openkdxd account ...` changes the same file from the command line.

## The file

`<data>/accounts`, mode 0600, UTF-8 text, at most 4 MB. The first line that
is not a comment is `openkdx-accounts 1`; then come `[class]` and `[account]`
blocks of `key=value` lines and a last line `[end]`, without which the file
counts as cut short. A backslash, a line feed and a carriage return in a value
are written `\\`, `\n` and `\r`.

- `[class]`: `id` (0 is the administrators'), `name`, `privileges` (the 16
  bytes in hex), `modified`, `modified-by`.
- `[account]`: `login`, `name`, `class`, `key` (32 bytes in hex), `values` and
  `mask` (16 bytes each: which privileges the account sets itself, and to
  what), `comments`, `created`, `modified`, `last-login`, `modified-by`.

Times are KDX times: milliseconds since 1900-01-01 UTC, 0 for none.

A key is what the password becomes, without salt. Whoever reads the file can
log in as anybody in it.

Without a file there are the original's three classes, nine custom ones with
the rights of Guest, and the account `guest` without a password. Every change
writes the whole file to a temporary one, syncs it and renames it before the
request is answered.

A running server looks at the file once a second and before each login and
each change, and reads it again when it is not the one it wrote last. So the
command line and an editor may change it at any time. Sessions take over new
rights at once; one whose account is gone, renamed or may no longer log in is
closed. If the new file is damaged the server says so once in its log, goes on
with the accounts it had, and refuses changes rather than write over the file.
Two writers in the same instant can still lose one of the changes: there is no
lock. At its start a server with a damaged file refuses to run.

The time of a login is noted at most once a minute for an account.

## Decisions

- Logins are compared without regard to ASCII case, 3 to 31 bytes, no control
  characters, no `:` and no space at either end. 508, 509 and 511 name an
  account exactly as it is spelt.
- An account that may not be deleted (*Protected Account*) or neither deleted
  nor changed (the unnamed bit 6/0x02) is so for every caller, as on the
  original (protocol.md §7.5).
- A 511 whose key is one of the two placeholder keys the original client sends
  for an untouched password field leaves the key as it was. An account that
  has such a key in the file lets nobody in.
- 508 is answered with a push of 515 and nothing else.
- When a 511 changes the class of an account, the users logged in under it are
  announced again with a 102.
- Who has *Can Modify Accounts* can give any right to anybody, themselves
  included, as on the original.

## Not verified

In the original client the lists of accounts and of classes are right, and an
account created there can log in. Not tried with it: changing or deleting an
account, changing a class, and changing one's own password. The replies are
checked against kadex's vectors, which come from the original server; the
error codes are kadex's readings, not measurements of every case.
