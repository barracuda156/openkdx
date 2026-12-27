#include "fake_hub.hpp"
#include "messages.hpp"
#include "server/chat_wire.hpp"
#include "server/chats.hpp"
#include "server/handlers.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace kdx;
using kdx::srv::Chats;
using kdxtest::FakeHub;
using kdxtest::FakeSession;
using kdxtest::Sent;
namespace err = kdx::srv::err;
namespace priv = kdx::srv::priv;
namespace op = kdx::srv::chat::op;

namespace {

std::string context;

} // namespace

#define CHECK(cond)                                                                         \
	do {                                                                                \
		if (!(cond)) {                                                              \
			std::fprintf(stderr, "%s:%d: %s%s%s\n", __FILE__, __LINE__, #cond, \
			             context.empty() ? "" : " in ", context.c_str());       \
			std::exit(1);                                                       \
		}                                                                           \
	} while (0)

namespace {

constexpr std::uint32_t kPublic = proto::kPublicChat;
constexpr std::uint32_t kAdminLounge = 3;

void at(const char *what)
{
	context = what;
}

struct World {
	FakeHub hub;
	Chats chats;

	World() { hub.chatsStore = &chats; }

	// A user as the stock User class has it, logged in and in the public chat.
	FakeSession &user(const std::string &login)
	{
		FakeSession &s = hub.login(login);
		for (const srv::Privilege p :
		     {priv::kJoinChat, priv::kSendChat, priv::kSendMessages, priv::kCreatePrivateChat,
		      priv::kSetChatTopic, priv::kGetUserInfo})
			s.allow(p);
		chats.userJoined(s);
		return s;
	}

	FakeSession &admin(const std::string &login)
	{
		FakeSession &s = user(login);
		s.allow(priv::kDisconnectUsers);
		s.allow(priv::kCreateModifyChats);
		return s;
	}

	void leave(FakeSession &s)
	{
		chats.userLeft(s);
		hub.logout(s);
	}
};

bool ask(FakeSession &s, std::uint32_t type, const Bytes &payload = Bytes())
{
	return kdxtest::request(srv::handleChat, s, type, payload);
}

std::size_t count(const std::vector<Sent> &sent, Sent::Kind kind, std::uint32_t type = 0)
{
	std::size_t n = 0;
	for (const Sent &s : sent)
		if (s.kind == kind && (type == 0 || s.type == type))
			n++;
	return n;
}

const Sent *first(const std::vector<Sent> &sent, Sent::Kind kind, std::uint32_t type = 0)
{
	for (const Sent &s : sent)
		if (s.kind == kind && (type == 0 || s.type == type))
			return &s;
	return nullptr;
}

// The request was answered by exactly this refusal and nothing else came back.
bool refusedWith(FakeSession &s, srv::ErrorCode code)
{
	const std::vector<Sent> sent = s.take();
	return sent.size() == 1 && sent[0].kind == Sent::Refused && sent[0].code.major == code.major &&
	       sent[0].code.minor == code.minor;
}

bool onlyDone(FakeSession &s)
{
	const std::vector<Sent> sent = s.take();
	return sent.size() == 1 && sent[0].kind == Sent::Done;
}

bool quiet(FakeSession &s)
{
	return s.take().empty();
}

Bytes u32s(std::initializer_list<std::uint32_t> words)
{
	Writer w;
	for (const std::uint32_t v : words)
		w.u32(v);
	return w.take();
}

Bytes setTopic(std::uint32_t chatId, const std::string &topic)
{
	Writer w(0x0c);
	w.setU32(0, chatId);
	w.setU8(0x0a, static_cast<std::uint8_t>(topic.size()));
	w.str(topic);
	return w.take();
}

Bytes invite(std::uint32_t chatId, const std::vector<std::uint32_t> &users)
{
	Writer w(0x10);
	w.setU32(0, chatId);
	w.setU16(0x08, static_cast<std::uint16_t>(users.size()));
	for (const std::uint32_t u : users)
		w.u32(u);
	return w.take();
}

Bytes record(std::uint32_t chatId, const std::string &name, const std::string &description,
             std::uint32_t join = Chats::kEveryClass, std::uint32_t send = Chats::kEveryClass,
             std::uint32_t topic = Chats::kEveryClass, std::uint16_t flags = 0)
{
	Writer w(0x30);
	w.setU32(0x00, chatId);
	w.setU32(0x14, join);
	w.setU32(0x18, send);
	w.setU32(0x1c, topic);
	w.setU16(0x28, flags);
	w.setU8(0x2a, static_cast<std::uint8_t>(name.size()));
	w.setU8(0x2b, static_cast<std::uint8_t>(description.size()));
	w.str(name);
	w.str(description);
	return w.take();
}

Bytes disconnect(std::uint32_t userId, const std::string &message, std::uint32_t ban = 0,
                 bool quietly = false)
{
	Writer w(0x18);
	w.setU32(0x00, userId);
	w.setU32(0x08, ban);
	w.setU8(0x11, quietly ? 1 : 0);
	w.setU8(0x14, static_cast<std::uint8_t>(message.size()));
	w.str(message);
	return w.take();
}

Bytes broadcast(const std::string &text)
{
	Writer w(0x10);
	w.str(text);
	return w.take();
}

std::string str(const std::uint8_t *p, std::size_t n)
{
	return std::string(reinterpret_cast<const char *>(p), n);
}

struct Listed {
	std::uint32_t id = 0;
	std::uint32_t flags = 0;
	std::uint16_t members = 0;
	std::string name;
	std::string description;
};

// A 215 as the vendor's client walks it, padding and all.
std::vector<Listed> parseList(const Bytes &payload)
{
	const View v(payload);
	std::vector<Listed> out;
	const std::optional<std::uint32_t> n = v.u32(0);
	CHECK(n);
	std::size_t off = 4;
	for (std::uint32_t i = 0; i < *n; i++) {
		CHECK(v.has(off, 0x14));
		const std::uint8_t *p = v.data() + off;
		const std::size_t nameLen = p[0x12], descLen = p[0x13];
		CHECK(v.has(off, 0x14 + nameLen + descLen));
		Listed l;
		l.id = loadBe32(p);
		l.flags = loadBe32(p + 0x0c);
		l.members = loadBe16(p + 0x10);
		l.name = str(p + 0x14, nameLen);
		l.description = str(p + 0x14 + nameLen, descLen);
		out.push_back(l);
		off += round4(0x14 + nameLen + descLen);
	}
	CHECK(off == payload.size());
	return out;
}

std::vector<Listed> listOf(FakeSession &s)
{
	CHECK(ask(s, op::kGetChatList));
	const std::vector<Sent> sent = s.take();
	CHECK(sent.size() == 1 && sent[0].kind == Sent::Reply && sent[0].type == op::kChatList);
	return parseList(sent[0].payload);
}

const Listed *listed(const std::vector<Listed> &list, std::uint32_t id)
{
	for (const Listed &l : list)
		if (l.id == id)
			return &l;
	return nullptr;
}

// A 200 and its 216, read with the client's 203 parser.
std::uint32_t makePrivate(FakeSession &s)
{
	CHECK(ask(s, op::kCreatePrivateChat));
	const std::vector<Sent> sent = s.take();
	CHECK(sent.size() == 1 && sent[0].kind == Sent::Reply && sent[0].type == op::kPrivateChat);
	const auto info = proto::parseChatWindowInfo(sent[0].payload);
	CHECK(info);
	CHECK(info->timestamp == 0);
	CHECK(info->flags == Chats::kFlagPrivate);
	CHECK(info->members == std::vector<std::uint32_t>{s.id()});
	CHECK(info->chatId > 3);
	return info->chatId;
}

std::uint32_t chatUserOf(const Sent &sent, std::uint32_t type, std::uint32_t chatId)
{
	CHECK(sent.kind == Sent::Push && sent.type == type);
	CHECK(sent.payload.size() == 12);
	const auto u = proto::parseChatUser(sent.payload);
	CHECK(u && u->chatId == chatId);
	return u->userId;
}

void notOurs()
{
	at("types that are not ours");
	World w;
	FakeSession &a = w.admin("a");
	a.allowAll();
	for (const std::uint32_t type : {100u, 101u, 108u, 112u, 151u, 153u, 155u, 156u, 199u, 203u,
	                                 205u, 206u, 208u, 210u, 212u, 213u, 215u, 216u, 219u, 221u,
	                                 222u, 223u, 299u, 301u, 302u, 400u, 512u, 600u})
		CHECK(!ask(a, type, u32s({1, 0, 0, 0, 0, 0, 0, 0})));
	CHECK(a.sent.empty());
}

void publicChat()
{
	at("three users in the public chat");
	World w;
	FakeSession &a = w.user("alice");
	FakeSession &b = w.user("bob");
	FakeSession &c = w.user("carol");

	CHECK(ask(a, op::kJoinChat, proto::buildJoinChat(kPublic)));
	std::vector<Sent> sent = a.take();
	CHECK(sent.size() == 1 && sent[0].kind == Sent::Reply && sent[0].type == op::kChatWindowInfo);
	CHECK(sent[0].ref == 0x1000);
	auto info = proto::parseChatWindowInfo(sent[0].payload);
	CHECK(info && info->chatId == kPublic && info->flags == 0 && info->name == "Public Chat");
	CHECK((info->members == std::vector<std::uint32_t>{a.id(), b.id(), c.id()}));
	CHECK(info->timestamp == unixSecondsToKdx(w.hub.clock));
	CHECK(chatUserOf(b.take().at(0), op::kChatUserJoined, kPublic) == a.id());
	CHECK(chatUserOf(c.take().at(0), op::kChatUserJoined, kPublic) == a.id());

	at("every line reaches exactly the members, the sender included");
	CHECK(ask(b, op::kSendChatText, proto::buildChatText(kPublic, "hello all")));
	sent = b.take();
	CHECK(sent.size() == 2 && sent[0].kind == Sent::Done);
	for (FakeSession *s : {&a, &c}) {
		const std::vector<Sent> got = s->take();
		CHECK(got.size() == 1 && got[0].kind == Sent::Push && got[0].type == op::kChatText);
		const auto line = proto::parseChatText(got[0].payload);
		CHECK(line && line->chatId == kPublic && line->senderId == b.id() && line->flags == 0);
		CHECK(line->text == "hello all");
	}
	const auto own = proto::parseChatText(sent[1].payload);
	CHECK(sent[1].type == op::kChatText && own && own->text == "hello all");

	at("chat 0 is the public chat");
	CHECK(ask(c, op::kSendChatText, proto::buildChatText(0, "zero")));
	CHECK(count(c.take(), Sent::Push, op::kChatText) == 1);
	const std::vector<Sent> zero = a.take();
	CHECK(zero.size() == 1 && proto::parseChatText(zero[0].payload)->chatId == kPublic);
	b.take();

	at("a member who left the public chat hears nothing from it");
	CHECK(ask(c, op::kLeaveChat, proto::buildLeaveChat(kPublic)));
	CHECK(onlyDone(c));
	CHECK(chatUserOf(a.take().at(0), op::kChatUserDeparted, kPublic) == c.id());
	CHECK(chatUserOf(b.take().at(0), op::kChatUserDeparted, kPublic) == c.id());
	CHECK(ask(a, op::kSendChatText, proto::buildChatText(kPublic, "without carol")));
	CHECK(count(a.take(), Sent::Push, op::kChatText) == 1);
	CHECK(count(b.take(), Sent::Push, op::kChatText) == 1);
	CHECK(quiet(c));
	CHECK(ask(c, op::kSendChatText, proto::buildChatText(kPublic, "let me in")));
	CHECK(refusedWith(c, err::kDenied));
	CHECK(quiet(a) && quiet(b));

	at("leaving again, or leaving a chat that is not there, is quiet");
	CHECK(ask(c, op::kLeaveChat, proto::buildLeaveChat(kPublic)));
	CHECK(onlyDone(c));
	CHECK(ask(c, op::kLeaveChat, proto::buildLeaveChat(0x12345678)));
	CHECK(onlyDone(c));
	CHECK(quiet(a) && quiet(b));

	at("coming back to the public chat");
	CHECK(ask(c, op::kJoinChat, proto::buildJoinChat(kPublic)));
	info = proto::parseChatWindowInfo(c.take().at(0).payload);
	CHECK((info->members == std::vector<std::uint32_t>{a.id(), b.id(), c.id()}));
	CHECK(chatUserOf(a.take().at(0), op::kChatUserJoined, kPublic) == c.id());
	b.take();

	at("a line too long is cut at the cap");
	const std::string longLine(srv::chat::kMaxText + 100, 'x');
	CHECK(ask(a, op::kSendChatText, proto::buildChatText(kPublic, longLine)));
	sent = b.take();
	CHECK(sent.size() == 1 && sent[0].payload.size() == 12 + srv::chat::kMaxText);
	CHECK(proto::parseChatText(sent[0].payload)->text == longLine.substr(0, srv::chat::kMaxText));
	a.take();
	c.take();

	at("text goes through byte for byte");
	const std::string latin1 = "caf\xe9";
	CHECK(ask(a, op::kSendChatText, proto::buildChatText(kPublic, latin1)));
	sent = b.take();
	CHECK(str(sent.at(0).payload.data() + 12, sent[0].payload.size() - 12) == latin1);
	a.take();
	c.take();

	at("a line to a chat that does not exist");
	CHECK(ask(a, op::kSendChatText, proto::buildChatText(0x7777, "nobody")));
	CHECK(refusedWith(a, err::kDenied));
}

void privateChat()
{
	World w;
	FakeSession &a = w.user("alice");
	FakeSession &b = w.user("bob");
	FakeSession &c = w.user("carol");
	FakeSession &d = w.user("dave");

	at("a private chat is made");
	const std::uint32_t id = makePrivate(a);
	CHECK(quiet(b) && quiet(c) && quiet(d));
	const Chats::Room *room = w.chats.find(id);
	CHECK(room && room->kind == Chats::Kind::Private && room->name == "Private 1");
	CHECK(makePrivate(b) != id);
	CHECK(w.chats.find(id)->name == "Private 1");

	at("only those in it see it listed");
	CHECK(listed(listOf(a), id));
	CHECK(!listed(listOf(b), id));
	CHECK(!listed(listOf(c), id));

	at("its owner is in it already");
	CHECK(ask(a, op::kJoinChat, proto::buildJoinChat(id)));
	CHECK(refusedWith(a, err::kTaken));

	at("an outsider cannot walk in");
	CHECK(ask(c, op::kJoinChat, proto::buildJoinChat(id)));
	CHECK(refusedWith(c, err::kNoSuch));
	CHECK(ask(c, op::kSendChatText, proto::buildChatText(id, "hi")));
	CHECK(refusedWith(c, err::kDenied));

	at("an invitation");
	CHECK(ask(a, op::kChatInvite, invite(id, {b.id(), a.id(), b.id(), 9999})));
	CHECK(first(a.sent, Sent::Unanswered) && a.take().size() == 1);
	std::vector<Sent> sent = b.take();
	CHECK(sent.size() == 1 && sent[0].kind == Sent::Push && sent[0].type == op::kChatInvitation);
	const Bytes &inv = sent[0].payload;
	CHECK(inv.size() == 0x1c + 9);
	CHECK(loadBe32(&inv[0x00]) == id);
	CHECK(loadBe32(&inv[0x04]) == 0);
	CHECK(loadBe32(&inv[0x08]) == a.id());
	CHECK(loadBe32(&inv[0x0c]) == 1);
	CHECK(loadBe16(&inv[0x10]) == 1);
	CHECK(inv[0x18] == 0 && inv[0x19] == 9);
	CHECK(str(&inv[0x1c], 9) == "Private 1");
	CHECK(quiet(c) && quiet(d));
	CHECK(listed(listOf(b), id));

	at("one who is not in the room cannot invite");
	CHECK(ask(c, op::kChatInvite, invite(id, {d.id()})));
	CHECK(refusedWith(c, err::kDenied));
	CHECK(quiet(d));

	at("the invited join");
	CHECK(ask(b, op::kJoinChat, proto::buildJoinChat(id)));
	sent = b.take();
	CHECK(sent.size() == 1 && sent[0].type == op::kChatWindowInfo);
	auto info = proto::parseChatWindowInfo(sent[0].payload);
	CHECK(info && info->chatId == id && info->flags == Chats::kFlagPrivate);
	CHECK((info->members == std::vector<std::uint32_t>{a.id(), b.id()}));
	CHECK(info->name == "Private 1");
	CHECK(chatUserOf(a.take().at(0), op::kChatUserJoined, id) == b.id());
	CHECK(quiet(c) && quiet(d));
	CHECK(listed(listOf(a), id)->members == 2);

	at("a member already in it is not invited again");
	CHECK(ask(a, op::kChatInvite, invite(id, {b.id()})));
	a.take();
	CHECK(quiet(b));

	at("a line in the private chat reaches its two members");
	CHECK(ask(b, op::kSendChatText, proto::buildChatText(id, "just us")));
	CHECK(count(b.take(), Sent::Push, op::kChatText) == 1);
	sent = a.take();
	CHECK(sent.size() == 1 && proto::parseChatText(sent[0].payload)->chatId == id);
	CHECK(quiet(c) && quiet(d));

	at("a topic");
	CHECK(ask(b, op::kSetChatTopic, setTopic(id, "Plans")));
	sent = b.take();
	CHECK(sent.size() == 2 && sent[0].kind == Sent::Unanswered);
	for (const Bytes &t : {sent[1].payload, a.take().at(0).payload}) {
		CHECK(t.size() == 0x1c + 5 + 3);
		CHECK(loadBe64(&t[0]) == unixSecondsToKdx(w.hub.clock));
		CHECK(loadBe32(&t[0x08]) == id && loadBe32(&t[0x0c]) == b.id());
		CHECK(t[0x18] == 5 && t[0x19] == 3);
		CHECK(str(&t[0x1c], 8) == "Plansbob");
	}
	CHECK(w.chats.find(id)->topic == "Plans");
	CHECK(quiet(c) && quiet(d));
	CHECK(ask(c, op::kSetChatTopic, setTopic(id, "Mine")));
	CHECK(first(c.sent, Sent::Unanswered) && c.take().size() == 1);
	CHECK(w.chats.find(id)->topic == "Plans");
	CHECK(ask(a, op::kSetChatTopic, setTopic(id, "")));
	CHECK(count(a.take(), Sent::Push, op::kChatTopicChanged) == 1);
	CHECK(b.take().at(0).payload.size() == 0x1c + 5);
	CHECK(w.chats.find(id)->topic.empty());

	at("carol is invited, and bob goes in the middle of it");
	CHECK(ask(a, op::kChatInvite, invite(id, {c.id()})));
	a.take();
	CHECK(c.take().size() == 1);
	const std::uint32_t bob = b.id();
	w.leave(b);
	sent = a.take();
	CHECK(sent.size() == 2);
	CHECK(chatUserOf(sent[0], op::kChatUserDeparted, kPublic) == bob);
	CHECK(chatUserOf(sent[1], op::kChatUserDeparted, id) == bob);
	sent = c.take();
	CHECK(sent.size() == 1 && chatUserOf(sent[0], op::kChatUserDeparted, kPublic) == bob);
	sent = d.take();
	CHECK(sent.size() == 1 && chatUserOf(sent[0], op::kChatUserDeparted, kPublic) == bob);
	CHECK(w.chats.find(id)->members == std::vector<std::uint32_t>{a.id()});

	at("an invitation outlives the inviter's stay");
	CHECK(ask(c, op::kJoinChat, proto::buildJoinChat(id)));
	CHECK(c.take().size() == 1);
	CHECK(a.take().size() == 1);
	CHECK(ask(a, op::kLeaveChat, proto::buildLeaveChat(id)));
	CHECK(onlyDone(a));
	CHECK(chatUserOf(c.take().at(0), op::kChatUserDeparted, id) == a.id());
	CHECK(w.chats.find(id));

	at("the chat goes away when the last one leaves");
	CHECK(ask(c, op::kLeaveChat, proto::buildLeaveChat(id)));
	CHECK(onlyDone(c));
	CHECK(!w.chats.find(id));
	CHECK(quiet(a) && quiet(d));
	CHECK(!listed(listOf(a), id) && !listed(listOf(c), id));
	CHECK(ask(c, op::kJoinChat, proto::buildJoinChat(id)));
	CHECK(refusedWith(c, err::kNoSuch));

	at("and when its last member logs out");
	const std::uint32_t other = makePrivate(d);
	CHECK(w.chats.find(other));
	const std::uint32_t dave = d.id();
	w.leave(d);
	CHECK(!w.chats.find(other));
	CHECK(chatUserOf(a.take().at(0), op::kChatUserDeparted, kPublic) == dave);
	CHECK(chatUserOf(c.take().at(0), op::kChatUserDeparted, kPublic) == dave);

	at("the names go on counting");
	CHECK(w.chats.find(makePrivate(c))->name == "Private 4");
}

void permanentChats()
{
	World w;
	FakeSession &op1 = w.admin("operator");
	FakeSession &a = w.user("alice");
	FakeSession &b = w.user("bob");

	at("the stock rooms");
	std::vector<Listed> list = listOf(a);
	CHECK(list.size() == 1);
	CHECK(list[0].id == kPublic && list[0].name == "Public Chat");
	CHECK(list[0].description == "For all users" && list[0].members == 3 && list[0].flags == 0);
	list = listOf(op1);
	CHECK(list.size() == 2 && list[1].id == kAdminLounge && list[1].name == "Admin Lounge");
	CHECK(list[1].description == "For the administrators only!" && list[1].members == 0);

	at("217 makes a room and tells nobody");
	CHECK(ask(op1, op::kCreateChat, record(0, "Lobby", "Come in", Chats::kEveryClass,
	                                         Chats::kEveryClass, Chats::kClassZero, Chats::kFlagVoice)));
	CHECK(onlyDone(op1));
	CHECK(quiet(a) && quiet(b));
	list = listOf(a);
	CHECK(list.size() == 2);
	const Listed *lobby = nullptr;
	for (const Listed &l : list)
		if (l.name == "Lobby")
			lobby = &l;
	CHECK(lobby && lobby->id > 3 && lobby->description == "Come in");
	CHECK(lobby->flags == Chats::kFlagVoice && lobby->members == 0);
	const std::uint32_t id = lobby->id;
	CHECK(w.hub.lines.size() == 1);

	at("a private flag in a 217 is dropped");
	CHECK(ask(op1, op::kCreateChat, record(0, "", "", Chats::kEveryClass, Chats::kEveryClass,
	                                         Chats::kEveryClass, Chats::kFlagPrivate)));
	CHECK(onlyDone(op1));
	list = listOf(b);
	CHECK(list.size() == 3);
	const Listed *unnamed = nullptr;
	for (const Listed &l : list)
		if (l.name == "Chat")
			unnamed = &l;
	CHECK(unnamed && unnamed->flags == 0);
	const std::uint32_t unnamedId = unnamed->id;

	at("218 gives back the record");
	CHECK(ask(op1, op::kGetChat, u32s({id})));
	std::vector<Sent> sent = op1.take();
	CHECK(sent.size() == 1 && sent[0].kind == Sent::Reply && sent[0].type == op::kChatInfo);
	const std::optional<srv::chat::Record> rec = srv::chat::parseRecord(sent[0].payload);
	CHECK(rec && rec->chatId == id && rec->name == "Lobby" && rec->description == "Come in");
	CHECK(rec->joinMask == Chats::kEveryClass && rec->topicMask == Chats::kClassZero);
	CHECK(rec->flags == Chats::kFlagVoice);
	CHECK(sent[0].payload.size() == 0x30 + 5 + 7);
	CHECK(ask(op1, op::kGetChat, u32s({0x13572468})));
	CHECK(refusedWith(op1, err::kNoSuch));

	at("joining and talking in it");
	CHECK(ask(a, op::kJoinChat, proto::buildJoinChat(id)));
	auto info = proto::parseChatWindowInfo(a.take().at(0).payload);
	CHECK(info && info->flags == Chats::kFlagVoice && info->name == "Lobby");
	CHECK(info->members == std::vector<std::uint32_t>{a.id()});
	CHECK(quiet(b) && quiet(op1));
	CHECK(ask(a, op::kJoinChat, proto::buildJoinChat(id)));
	CHECK(refusedWith(a, err::kTaken));
	CHECK(ask(b, op::kJoinChat, proto::buildJoinChat(id)));
	b.take();
	CHECK(chatUserOf(a.take().at(0), op::kChatUserJoined, id) == b.id());

	at("the room's topic mask");
	CHECK(ask(a, op::kSetChatTopic, setTopic(id, "nope")));
	CHECK(refusedWith(a, err::kDenied));
	CHECK(quiet(b));

	at("220 changes it");
	CHECK(ask(op1, op::kSetChat, record(id, "Hall", "Bigger", Chats::kEveryClass,
	                                      Chats::kEveryClass, Chats::kEveryClass, Chats::kFlagPrivate)));
	CHECK(onlyDone(op1));
	CHECK(quiet(a) && quiet(b));
	CHECK(ask(op1, op::kGetChat, u32s({id})));
	const auto changed = srv::chat::parseRecord(op1.take().at(0).payload);
	CHECK(changed->name == "Hall" && changed->description == "Bigger" && changed->flags == 0);
	CHECK(changed->topicMask == Chats::kEveryClass);
	CHECK(ask(a, op::kSetChatTopic, setTopic(id, "now yes")));
	CHECK(count(a.take(), Sent::Push, op::kChatTopicChanged) == 1);
	CHECK(count(b.take(), Sent::Push, op::kChatTopicChanged) == 1);

	at("220 with an empty name keeps the name");
	CHECK(ask(op1, op::kSetChat, record(id, "", "")));
	CHECK(onlyDone(op1));
	CHECK(w.chats.find(id)->name == "Hall" && w.chats.find(id)->description.empty());
	CHECK(w.chats.find(id)->topic == "now yes");
	CHECK(ask(op1, op::kSetChat, record(0x2468ace0, "Ghost", "")));
	CHECK(refusedWith(op1, err::kNoSuch));

	at("a permanent room left empty stays");
	CHECK(ask(a, op::kLeaveChat, proto::buildLeaveChat(id)));
	CHECK(ask(b, op::kLeaveChat, proto::buildLeaveChat(id)));
	a.take();
	b.take();
	CHECK(w.chats.find(id) && w.chats.find(id)->members.empty());

	at("201 tells the members and nobody else");
	CHECK(ask(a, op::kJoinChat, proto::buildJoinChat(id)));
	a.take();
	CHECK(ask(op1, op::kDeleteChat, u32s({id})));
	CHECK(onlyDone(op1));
	sent = a.take();
	CHECK(sent.size() == 1 && sent[0].kind == Sent::Push && sent[0].type == op::kChatDeleted);
	CHECK(sent[0].payload == u32s({id, 1}));
	CHECK(quiet(b));
	CHECK(!w.chats.find(id));
	CHECK(ask(a, op::kSendChatText, proto::buildChatText(id, "anyone?")));
	CHECK(refusedWith(a, err::kDenied));

	at("201 on what cannot be deleted");
	CHECK(ask(op1, op::kDeleteChat, u32s({id})));
	CHECK(refusedWith(op1, err::kNoSuch));
	CHECK(ask(op1, op::kDeleteChat, u32s({kPublic})));
	CHECK(refusedWith(op1, err::kDenied));
	CHECK(w.chats.find(kPublic));
	CHECK(ask(op1, op::kDeleteChat, u32s({unnamedId})));
	CHECK(onlyDone(op1));
	CHECK(ask(op1, op::kDeleteChat, u32s({kAdminLounge})));
	CHECK(onlyDone(op1));
	CHECK(listOf(op1).size() == 1);
}

void masks()
{
	World w;
	FakeSession &boss = w.user("boss");
	FakeSession &guest = w.user("guest");
	FakeSession &owner = w.user("owner");
	FakeSession &op1 = w.user("operator");
	owner.allow(priv::kProtectedAccount);
	op1.allow(priv::kCreateModifyChats);

	at("guests: only the protected account passes a narrow mask");
	CHECK(ask(boss, op::kJoinChat, proto::buildJoinChat(kAdminLounge)));
	CHECK(refusedWith(boss, err::kDenied));
	CHECK(!listed(listOf(boss), kAdminLounge));
	CHECK(listed(listOf(owner), kAdminLounge));
	CHECK(ask(owner, op::kJoinChat, proto::buildJoinChat(kAdminLounge)));
	CHECK(owner.take().at(0).type == op::kChatWindowInfo);

	at("an administrator passes too");
	boss.info.classId = 0;
	CHECK(listed(listOf(boss), kAdminLounge));
	CHECK(!listed(listOf(guest), kAdminLounge));
	CHECK(ask(boss, op::kJoinChat, proto::buildJoinChat(kAdminLounge)));
	CHECK(boss.take().at(0).type == op::kChatWindowInfo);
	CHECK(chatUserOf(owner.take().at(0), op::kChatUserJoined, kAdminLounge) == boss.id());
	CHECK(ask(guest, op::kJoinChat, proto::buildJoinChat(kAdminLounge)));
	CHECK(refusedWith(guest, err::kDenied));

	at("an operator sees every room but is not let in by that");
	CHECK(listed(listOf(op1), kAdminLounge));
	CHECK(ask(op1, op::kJoinChat, proto::buildJoinChat(kAdminLounge)));
	CHECK(refusedWith(op1, err::kDenied));

	at("send and topic masks");
	FakeSession &user = w.user("user");
	user.info.classId = 1;
	CHECK(ask(op1, op::kCreateChat,
	          record(0, "Quiet", "", Chats::kEveryClass, Chats::kClassZero, 0x20000000)));
	op1.take();
	std::uint32_t id = 0;
	for (const auto &room : w.chats.rooms())
		if (room->name == "Quiet")
			id = room->id;
	CHECK(id);
	CHECK(ask(guest, op::kJoinChat, proto::buildJoinChat(id)));
	guest.take();
	CHECK(ask(guest, op::kSendChatText, proto::buildChatText(id, "may I")));
	CHECK(refusedWith(guest, err::kDenied));
	CHECK(ask(guest, op::kSetChatTopic, setTopic(id, "class two")));
	CHECK(first(guest.sent, Sent::Push, op::kChatTopicChanged) && guest.take().size() == 2);
	CHECK(ask(boss, op::kJoinChat, proto::buildJoinChat(id)));
	boss.take();
	guest.take();
	CHECK(ask(boss, op::kSendChatText, proto::buildChatText(id, "I may")));
	CHECK(count(guest.take(), Sent::Push, op::kChatText) == 1);
	boss.take();
	CHECK(ask(boss, op::kSetChatTopic, setTopic(id, "class zero")));
	CHECK(count(boss.take(), Sent::Push, op::kChatTopicChanged) == 1);
	CHECK(ask(user, op::kJoinChat, proto::buildJoinChat(id)));
	user.take();
	CHECK(ask(user, op::kSetChatTopic, setTopic(id, "class one")));
	CHECK(refusedWith(user, err::kDenied));

	at("the masks bit by bit");
	CHECK(srv::chat::classAllowed(0x80000000, 0));
	CHECK(!srv::chat::classAllowed(0x80000000, 1));
	CHECK(srv::chat::classAllowed(0x00000001, 31));
	CHECK(!srv::chat::classAllowed(0xffffffff, 32));
	CHECK(!srv::chat::classAllowed(0, 0));
}

void privileges()
{
	World w;
	FakeSession &a = w.user("alice");
	FakeSession &b = w.user("bob");
	FakeSession &none = w.hub.login("nobody");
	w.chats.userJoined(none);

	at("without the privilege each is refused");
	const std::uint32_t pc = makePrivate(a);
	struct Case {
		std::uint32_t type;
		Bytes payload;
	};
	const Case cases[] = {
	    {op::kDisconnectUser, disconnect(b.id(), "bye")},
	    {op::kGetUserInfo, u32s({b.id()})},
	    {op::kSendBroadcast, broadcast("hear me")},
	    {op::kCreatePrivateChat, {}},
	    {op::kDeleteChat, u32s({pc})},
	    {op::kJoinChat, proto::buildJoinChat(kPublic)},
	    {op::kSendChatText, proto::buildChatText(kPublic, "hi")},
	    {op::kSetChatTopic, setTopic(kPublic, "topic")},
	    {op::kCreateChat, record(0, "Room", "")},
	    {op::kGetChat, u32s({kPublic})},
	    {op::kSetChat, record(kPublic, "Renamed", "")},
	    {op::kSendPrivateMessage, proto::buildPrivateMessage(b.id(), "psst")},
	};
	for (const Case &c : cases) {
		context = "without the privilege for " + std::to_string(c.type);
		CHECK(ask(none, c.type, c.payload));
		CHECK(refusedWith(none, err::kDenied));
	}
	CHECK(quiet(b));
	CHECK(!b.closed);
	CHECK(w.chats.find(kPublic)->name == "Public Chat");
	CHECK(w.chats.find(pc));

	at("what needs no privilege");
	CHECK(ask(none, op::kGetChatList));
	CHECK(none.take().at(0).type == op::kChatList);
	CHECK(ask(none, op::kLeaveChat, proto::buildLeaveChat(kPublic)));
	CHECK(onlyDone(none));
	CHECK(ask(a, op::kChatInvite, invite(pc, {none.id()})));
	a.take();
	CHECK(none.take().size() == 1);
	b.take();

	at("with the privilege each goes through");
	FakeSession &boss = w.admin("boss");
	a.take();
	b.take();
	CHECK(ask(boss, op::kGetUserInfo, u32s({b.id()})));
	CHECK(boss.take().at(0).type == op::kUserInfo);
	CHECK(ask(boss, op::kSendBroadcast, broadcast("hear me")));
	CHECK(count(boss.take(), Sent::Done) == 1);
	CHECK(count(b.take(), Sent::Push, op::kBroadcast) == 1);
	CHECK(ask(boss, op::kSendChatText, proto::buildChatText(kPublic, "hi")));
	CHECK(count(boss.take(), Sent::Done) == 1);
	CHECK(ask(boss, op::kSetChatTopic, setTopic(kPublic, "topic")));
	CHECK(count(boss.take(), Sent::Push, op::kChatTopicChanged) == 1);
	CHECK(ask(boss, op::kCreateChat, record(0, "Room", "")));
	CHECK(onlyDone(boss));
	CHECK(ask(boss, op::kGetChat, u32s({kPublic})));
	CHECK(boss.take().at(0).type == op::kChatInfo);
	CHECK(ask(boss, op::kSetChat, record(kPublic, "Renamed", "")));
	CHECK(onlyDone(boss));
	CHECK(w.chats.find(kPublic)->name == "Renamed");
	CHECK(ask(boss, op::kSendPrivateMessage, proto::buildPrivateMessage(b.id(), "psst")));
	CHECK(onlyDone(boss));
	CHECK(ask(boss, op::kDeleteChat, u32s({pc})));
	CHECK(onlyDone(boss));
	CHECK(!w.chats.find(pc));
	CHECK(ask(boss, op::kDisconnectUser, disconnect(b.id(), "bye")));
	CHECK(onlyDone(boss));
	CHECK(b.closed);
}

void disconnects()
{
	World w;
	FakeSession &boss = w.admin("boss");
	FakeSession &a = w.user("alice");
	FakeSession &shield = w.user("shielded");
	shield.allow(priv::kCannotBeDisconnected);

	at("a disconnect: the 151, then the close");
	CHECK(ask(boss, op::kDisconnectUser, disconnect(a.id(), "Go home", 0)));
	CHECK(onlyDone(boss));
	std::vector<Sent> sent = a.take();
	CHECK(sent.size() == 1 && sent[0].kind == Sent::Push && sent[0].type == op::kDisconnectMessage);
	const Bytes &m = sent[0].payload;
	CHECK(m.size() == 0x18 + 7 + 4);
	CHECK(m[0x14] == 7 && m[0x15] == 4);
	CHECK(str(&m[0x18], 11) == "Go homeboss");
	CHECK(a.closed && !a.closeReason.empty());
	CHECK(w.hub.lines.size() == 1 && w.hub.lines[0].find("alice") != std::string::npos);
	CHECK(w.chats.find(kPublic)->has(a.id()));

	at("the session layer then takes the victim out");
	const std::uint32_t alice = a.id();
	w.leave(a);
	CHECK(!w.chats.find(kPublic)->has(alice));
	CHECK(chatUserOf(boss.take().at(0), op::kChatUserDeparted, kPublic) == alice);
	shield.take();

	at("a protected victim");
	CHECK(ask(boss, op::kDisconnectUser, disconnect(shield.id(), "out")));
	CHECK(refusedWith(boss, err::kDenied));
	CHECK(!shield.closed && quiet(shield));

	at("the protected account goes through the protection");
	FakeSession &owner = w.admin("owner");
	owner.allow(priv::kProtectedAccount);
	CHECK(ask(owner, op::kDisconnectUser, disconnect(shield.id(), "out", 60, true)));
	CHECK(onlyDone(owner));
	CHECK(quiet(shield));
	CHECK(shield.closed);
	CHECK(w.hub.bans.size() == 1 && w.hub.bans[0].first == shield.addr &&
	      w.hub.bans[0].second == 60);

	at("oneself, and nobody");
	CHECK(ask(boss, op::kDisconnectUser, disconnect(boss.id(), "")));
	CHECK(refusedWith(boss, err::kDenied));
	CHECK(!boss.closed);
	CHECK(ask(boss, op::kDisconnectUser, disconnect(4242, "")));
	CHECK(refusedWith(boss, err::kNoSuch));

	at("a ban is clamped as the vendor clamps it");
	const auto d = srv::chat::parseDisconnect(disconnect(7, "x", 0xffffffff, true));
	CHECK(d && d->userId == 7 && d->banSeconds == srv::chat::kMaxBanSeconds && d->quiet);
	CHECK(d->message == "x");
}

void userInfo()
{
	World w;
	FakeSession &a = w.user("alice");
	FakeSession &b = w.user("bob");
	b.record.name = "Bobby";
	b.info = {1, "User", "Robert"};
	b.addr = "192.0.2.7";
	b.portNumber = 50123;
	b.connected = 1700000100;
	b.active = 1700000200;

	at("153 from what the session says");
	CHECK(ask(a, op::kGetUserInfo, u32s({b.id()})));
	const std::vector<Sent> sent = a.take();
	CHECK(sent.size() == 1 && sent[0].kind == Sent::Reply && sent[0].type == op::kUserInfo);
	const Bytes &p = sent[0].payload;
	const std::string address = "192.0.2.7:50123";
	const std::size_t total = 0x44 + address.size() + 5 + 6 + 3 + 4;
	CHECK(p.size() == round4(total));
	CHECK(loadBe32(&p[0]) == b.id());
	CHECK(loadBe64(&p[0x08]) == unixSecondsToKdx(1700000100));
	CHECK(loadBe64(&p[0x10]) == unixSecondsToKdx(1700000100));
	CHECK(loadBe64(&p[0x18]) == unixSecondsToKdx(1700000200));
	CHECK(p[0x3b] == address.size() && p[0x3d] == 5 && p[0x3f] == 6 && p[0x40] == 3 &&
	      p[0x41] == 4);
	CHECK(str(&p[0x44], total - 0x44) == address + "BobbyRobertbobUser");
	for (std::size_t i = total; i < p.size(); i++)
		CHECK(p[i] == 0);

	at("153 about nobody");
	CHECK(ask(a, op::kGetUserInfo, u32s({999})));
	CHECK(refusedWith(a, err::kNoSuch));
}

void broadcasts()
{
	World w;
	FakeSession &boss = w.admin("boss");
	FakeSession &a = w.user("alice");
	FakeSession &b = w.user("bob");

	at("a broadcast reaches everybody, the sender too");
	CHECK(ask(boss, op::kSendBroadcast, broadcast("ABCDEFGH")));
	std::vector<Sent> sent = boss.take();
	CHECK(sent.size() == 2 && count(sent, Sent::Done) == 1);
	const Sent *own = first(sent, Sent::Push);
	CHECK(own && own->type == op::kBroadcast && own->payload.size() == 36);
	for (FakeSession *s : {&a, &b}) {
		sent = s->take();
		CHECK(sent.size() == 1 && sent[0].type == op::kBroadcast);
		const Bytes &p = sent[0].payload;
		CHECK(p.size() == 36 && loadBe32(&p[0]) == boss.id());
		for (std::size_t i = 4; i < 28; i++)
			CHECK(p[i] == 0);
		CHECK(str(&p[28], 8) == "ABCDEFGH");
	}

	at("a broadcast too long is cut");
	CHECK(ask(boss, op::kSendBroadcast, broadcast(std::string(srv::chat::kMaxText + 1, 'b'))));
	boss.take();
	CHECK(a.take().at(0).payload.size() == 28 + srv::chat::kMaxText);
	b.take();

	at("an empty broadcast");
	CHECK(ask(boss, op::kSendBroadcast, broadcast("")));
	CHECK(refusedWith(boss, err::kInvalid));
	CHECK(quiet(a));
}

void privateMessages()
{
	World w;
	FakeSession &a = w.user("alice");
	FakeSession &b = w.user("bob");
	FakeSession &c = w.user("carol");

	at("a private message reaches its target only");
	CHECK(ask(a, op::kSendPrivateMessage, proto::buildPrivateMessage(b.id(), "between us")));
	CHECK(onlyDone(a));
	const std::vector<Sent> sent = b.take();
	CHECK(sent.size() == 1 && sent[0].kind == Sent::Push && sent[0].type == op::kPrivateMessage);
	const auto pm = proto::parsePrivateMessage(sent[0].payload);
	CHECK(pm && pm->from == a.id() && pm->text == "between us");
	CHECK(quiet(c));

	at("to oneself");
	CHECK(ask(a, op::kSendPrivateMessage, proto::buildPrivateMessage(a.id(), "note")));
	CHECK(a.take().size() == 2);

	at("to nobody");
	CHECK(ask(a, op::kSendPrivateMessage, proto::buildPrivateMessage(31337, "hello?")));
	CHECK(refusedWith(a, err::kNoSuch));

	at("one too long is cut at the client's own limit");
	Bytes big = proto::buildPrivateMessage(c.id(), "");
	big.resize(0x10 + proto::kPrivateMessageMax + 50, 'm');
	CHECK(ask(a, op::kSendPrivateMessage, big));
	CHECK(onlyDone(a));
	const auto cut = proto::parsePrivateMessage(c.take().at(0).payload);
	CHECK(cut && cut->text.size() == proto::kPrivateMessageMax);
}

void limits()
{
	World w;
	FakeSession &op1 = w.admin("operator");
	FakeSession &a = w.user("alice");

	at("a user may own so many private chats");
	std::vector<std::uint32_t> mine;
	for (std::size_t i = 0; i < Chats::kMaxPrivatePerUser; i++)
		mine.push_back(makePrivate(a));
	CHECK(ask(a, op::kCreatePrivateChat));
	CHECK(refusedWith(a, err::kDenied));
	CHECK(ask(a, op::kLeaveChat, proto::buildLeaveChat(mine[0])));
	a.take();
	makePrivate(a);

	at("the server holds so many chats");
	while (w.chats.rooms().size() < Chats::kMaxRooms) {
		CHECK(ask(op1, op::kCreateChat, record(0, "Filler", "")));
		CHECK(onlyDone(op1));
	}
	CHECK(ask(op1, op::kCreateChat, record(0, "One more", "")));
	CHECK(refusedWith(op1, err::kDenied));
	CHECK(ask(op1, op::kCreatePrivateChat));
	CHECK(refusedWith(op1, err::kDenied));
	CHECK(w.chats.rooms().size() == Chats::kMaxRooms);

	at("ids are distinct and in order");
	for (std::size_t i = 1; i < w.chats.rooms().size(); i++)
		CHECK(w.chats.rooms()[i - 1]->id < w.chats.rooms()[i]->id);
	CHECK(listOf(op1).size() == Chats::kMaxRooms - Chats::kMaxPrivatePerUser);

	at("names and topics are their u8 lengths at most");
	const std::string longName(300, 'n');
	const Bytes rec = srv::chat::buildRecord({1, 0, 0, 0, 0, longName, longName});
	CHECK(rec.size() == 0x30 + 255 + 255);
	const auto back = srv::chat::parseRecord(rec);
	CHECK(back && back->name.size() == 255 && back->description.size() == 255);
	const Bytes topic = srv::chat::buildTopicChanged(0, 1, 2, longName, longName);
	CHECK(topic.size() == 0x1c + 255 + 255);
	const auto window = proto::parseChatWindowInfo(srv::chat::buildWindowInfo(0, 1, 0, {}, longName));
	CHECK(window && window->name.size() == 255);

	at("an invitation names no more than it holds");
	Bytes lying = invite(5, {1, 2});
	storeBe16(&lying[0x08], 0xffff);
	const auto inv = srv::chat::parseInvite(lying);
	CHECK(inv && inv->users == (std::vector<std::uint32_t>{1, 2}));
}

void malformed()
{
	World w;
	FakeSession &boss = w.admin("boss");
	FakeSession &b = w.user("bob");
	const std::uint32_t pc = makePrivate(boss);

	struct Case {
		const char *what;
		std::uint32_t type;
		Bytes payload;
	};
	Bytes overrunDisconnect = disconnect(b.id(), "abc");
	overrunDisconnect.pop_back();
	Bytes overrunRecord = record(0, "Name", "Desc");
	overrunRecord.pop_back();
	Bytes overrunSet = record(kPublic, "Name", "Desc");
	overrunSet.resize(0x30 + 2);
	const Case cases[] = {
	    {"150 empty", op::kDisconnectUser, {}},
	    {"150 a bare id", op::kDisconnectUser, u32s({b.id()})},
	    {"150 one short of its head", op::kDisconnectUser, Bytes(0x17, 0)},
	    {"150 message past the end", op::kDisconnectUser, overrunDisconnect},
	    {"152 empty", op::kGetUserInfo, {}},
	    {"152 three bytes", op::kGetUserInfo, Bytes(3, 0)},
	    {"154 empty", op::kSendBroadcast, {}},
	    {"154 short of its head", op::kSendBroadcast, Bytes(15, 'x')},
	    {"154 no text", op::kSendBroadcast, Bytes(16, 0)},
	    {"201 empty", op::kDeleteChat, {}},
	    {"201 three bytes", op::kDeleteChat, Bytes(3, 0)},
	    {"202 empty", op::kJoinChat, {}},
	    {"202 two bytes", op::kJoinChat, Bytes(2, 0)},
	    {"204 empty", op::kLeaveChat, {}},
	    {"207 empty", op::kSendChatText, {}},
	    {"207 short of its head", op::kSendChatText, Bytes(11, 0)},
	    {"211 empty", op::kChatInvite, {}},
	    {"211 short of its head", op::kChatInvite, Bytes(15, 0)},
	    {"217 empty", op::kCreateChat, {}},
	    {"217 short of its head", op::kCreateChat, Bytes(0x2f, 0)},
	    {"217 strings past the end", op::kCreateChat, overrunRecord},
	    {"218 empty", op::kGetChat, {}},
	    {"220 empty", op::kSetChat, {}},
	    {"220 strings past the end", op::kSetChat, overrunSet},
	    {"300 empty", op::kSendPrivateMessage, {}},
	    {"300 no text", op::kSendPrivateMessage, proto::buildPrivateMessage(b.id(), "")},
	    {"300 a bare id", op::kSendPrivateMessage, u32s({b.id()})},
	};
	for (const Case &c : cases) {
		context = c.what;
		CHECK(ask(boss, c.type, c.payload));
		CHECK(refusedWith(boss, err::kInvalid));
	}
	CHECK(quiet(b));
	CHECK(!b.closed);
	CHECK(w.chats.rooms().size() == 3);
	CHECK(w.chats.find(pc));

	at("209 malformed is answered by silence, as the vendor's");
	Bytes overrunTopic = setTopic(pc, "abc");
	overrunTopic.pop_back();
	for (const Bytes &p : {Bytes(), Bytes(0x0a, 0), Bytes(0x0b, 0), overrunTopic}) {
		CHECK(ask(boss, op::kSetChatTopic, p));
		const std::vector<Sent> sent = boss.take();
		CHECK(sent.size() == 1 && sent[0].kind == Sent::Unanswered);
	}
	CHECK(ask(boss, op::kSetChatTopic, setTopic(0x0badf00d, "nowhere")));
	CHECK(boss.take().at(0).kind == Sent::Unanswered);

	at("the parsers alone");
	CHECK(!srv::chat::parseId(Bytes(3, 0)));
	CHECK(srv::chat::parseId(u32s({9})) == std::optional<std::uint32_t>(9));
	CHECK(!srv::chat::parseChatTextChat(Bytes(11, 0)));
	CHECK(srv::chat::parseChatTextChat(Bytes(12, 0)) == std::optional<std::uint32_t>(0));
	CHECK(!srv::chat::parseSetTopic(Bytes(11, 0)));
	CHECK(srv::chat::parseSetTopic(setTopic(3, ""))->topic.empty());
	CHECK(!srv::chat::parseInvite(Bytes(15, 0)));
	CHECK(srv::chat::parseInvite(Bytes(16, 0))->users.empty());
	CHECK(!srv::chat::parseRecord(Bytes(0x2f, 0)));
	CHECK(srv::chat::parseRecord(Bytes(0x30, 0))->name.empty());
	CHECK(!srv::chat::parseDisconnect(Bytes(0x17, 0)));
	CHECK(!srv::chat::parseBroadcast(Bytes(15, 0)));
	CHECK(srv::chat::parseBroadcast(Bytes(16, 0))->empty());
	CHECK(!srv::chat::parsePrivateMessageTarget(Bytes(16, 0)));
	CHECK(srv::chat::parsePrivateMessageTarget(Bytes(17, 0)));
	Bytes trailing = record(0, "N", "D");
	trailing.push_back(0xee);
	CHECK(srv::chat::parseRecord(trailing)->description == "D");
}

void stockState()
{
	at("a fresh Chats");
	World w;
	CHECK(w.chats.rooms().size() == 2);
	const Chats::Room *pub = w.chats.find(kPublic);
	CHECK(pub && pub->kind == Chats::Kind::Public && pub->members.empty());
	const Chats::Room *lounge = w.chats.find(kAdminLounge);
	CHECK(lounge && lounge->joinMask == Chats::kClassZero && lounge->sendMask == Chats::kClassZero);
	CHECK(!w.chats.find(2));
	FakeSession &a = w.user("a");
	CHECK(pub->members == std::vector<std::uint32_t>{a.id()});
	w.chats.userJoined(a);
	CHECK(pub->members.size() == 1);
	CHECK(w.chats.remove(kPublic).empty() && w.chats.find(kPublic));
	CHECK(quiet(a));
}

} // namespace

int main()
{
	stockState();
	notOurs();
	publicChat();
	privateChat();
	permanentChats();
	masks();
	privileges();
	disconnects();
	userInfo();
	broadcasts();
	privateMessages();
	limits();
	malformed();
	std::printf("test_srv_chat: ok\n");
	return 0;
}
