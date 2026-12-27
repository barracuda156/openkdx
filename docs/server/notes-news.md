# Server part: news

`NewsStore` (`core/src/server/news_store.{hpp,cpp}`) holds the newsgroups and
their messages. `news_wire.{hpp,cpp}` reads and writes the messages,
`handlers_news.cpp` answers the requests; the switch at its end is the list.

## The files

In `<data>/news/`, UTF-8 text with the escapes of the accounts file and a last
line `[end]`:

- `groups.txt`: `next-group`, then a `[group]` block for each: `id`, `name`,
  `description`, `read` and `post` (account classes as 32 bits in hex, the
  highest bit for class 0), `archive` (the most KB of messages kept; 0 means
  the largest, 1024), `extra` (eight bytes of the wire record whose meaning is
  not known, kept as they came).
- `group-<id>.txt`: `next-message`, `newest` (the time of the newest post),
  then a `[message]` block for each, oldest first: `id`, `time` (UTC), `from`,
  `login`, `title`, `body`.

Each change is on disk, synced and renamed into place, before it is answered.
What can be read of a damaged file is read and the damage is reported; the
server then does not start, so that the file can be repaired by hand first.

Without files there is one group, `General News`, id 1, open to all.

## Decisions

- Message ids start at 2 in each group, as on the original.
- A post that does not fit the archive size drops the oldest messages until it
  does; the newest is always kept.
- Class 0 and accounts of it pass both masks. A group that may not be read is
  still listed, as the original does; its 608 is empty with the word 1 in place
  of 7, and one of its messages is refused with 1/20.
- The bit that lets an account make and change groups is not known. This server
  asks for the one that also shows the class list, as kadex does.
- Without *Can Delete News* a user may delete their own post while it is the
  latest in its group. Guests may not, since they share a login.
- A post and a deletion are told with 613 and 614 to everybody who may read
  the group and always to the one who did it, and get no other answer.
- At most 256 groups.

## Not verified

The original client lists the groups, reads messages and posts them. Not
tried with it: making, changing and deleting groups. Not known: the eight extra
bytes; whether the original counts the archive size as this does.
