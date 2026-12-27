# Server part: chats, messages, users

`Chats` (`core/src/server/chats.{hpp,cpp}`) holds the rooms.
`chat_wire.{hpp,cpp}` reads and writes the messages. `handlers_chat.cpp`
answers 150 Disconnect User, 152 Get User Info, 154 Send Broadcast, 200 to 220
(chats) and 300 (private messages). The table at its end is the exact list.

## Rooms

A fresh server has the original's two: the public chat, id 1, which everybody
is in from the login on, and `Admin Lounge`, id 3, for class 0. A room has
three masks of account classes: who may join, speak and set the topic.
Administrators and protected accounts pass all of them.

A private chat (200) belongs to the user who opened it, is seen and entered
only by those asked in (211), and goes away when it is empty. At most 16 for a
user and 256 rooms in all.

Rooms are kept in memory only. A room made with 217, a changed name and a
topic are gone after a restart. Whether the original keeps them was not
looked at.

## Decisions

- Text is relayed as it came, cut at 16 KB (chat) and at the same length for
  private messages.
- A 207 with chat id 0 means the public chat.
- A 209 that does not parse, or names a room one is not in, gets no answer, as
  on the original.
- 150 may ask for a ban: the caller's address is turned away for so many
  seconds, at most 0x80000 (six days), at the moment the connection is
  accepted. `127.0.0.1` is never banned, as in the original. Everybody behind
  one address shares its ban, and bans are forgotten when the server stops.
  *Can Ban Users* is not asked for: kadex found the bit to gate nothing.
- A user whom the server puts out also loses the transfers under way. When a
  client goes by itself, its transfers run on.
- *Cannot Be Disconnected* protects from everybody but a protected account.

## Not verified

With the original client these work: the list of rooms, the public chat, a
private message to it, the user info window and disconnecting a user. Not
tried with it: rooms made and changed with 217 to 220, invitations,
broadcasts, and a private message from it.
