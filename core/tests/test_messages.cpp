#include "messages.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace kdx;
using namespace kdx::proto;

namespace {

std::string context;

} // namespace

#define CHECK(cond)                                                                         \
	do {                                                                                \
		if (!(cond)) {                                                              \
			std::fprintf(stderr, "%s:%d: %s%s%s\n", __FILE__, __LINE__, #cond, \
			             context.empty() ? "" : " at ", context.c_str());       \
			std::exit(1);                                                       \
		}                                                                           \
	} while (0)

namespace {

using Fields = std::vector<std::string>;

std::vector<Fields> loadVectors()
{
	std::ifstream in(KDX_TEST_DATA "/net-vectors.txt");
	context = "net-vectors.txt";
	CHECK(in.is_open());
	std::vector<Fields> all;
	std::string line;
	while (std::getline(in, line)) {
		if (line.empty() || line[0] == '#')
			continue;
		std::istringstream words(line);
		Fields f;
		for (std::string w; words >> w;)
			f.push_back(w);
		if (!f.empty())
			all.push_back(std::move(f));
	}
	return all;
}

std::vector<Fields> of(const std::string &kind)
{
	static const std::vector<Fields> all = loadVectors();
	std::vector<Fields> out;
	for (const Fields &f : all)
		if (f[0] == kind)
			out.push_back(f);
	context = "vectors of kind " + kind;
	CHECK(!out.empty());
	return out;
}

void at(const Fields &f)
{
	context.clear();
	for (std::size_t i = 0; i < f.size() && i < 3; i++)
		context += (i ? " " : "") + f[i].substr(0, 40);
}

void at(const char *what) { context = what; }

const std::string &field(const Fields &f, std::size_t i)
{
	CHECK(i < f.size());
	return f[i];
}

int hexDigit(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

Bytes unhex(const std::string &s)
{
	Bytes out;
	if (s == "-")
		return out;
	CHECK(s.size() % 2 == 0);
	for (std::size_t i = 0; i < s.size(); i += 2) {
		const int hi = hexDigit(s[i]), lo = hexDigit(s[i + 1]);
		CHECK(hi >= 0 && lo >= 0);
		out.push_back(static_cast<std::uint8_t>(hi << 4 | lo));
	}
	return out;
}

std::string text(const std::string &hex)
{
	const Bytes b = unhex(hex);
	return std::string(b.begin(), b.end());
}

Bytes bytesOf(const std::string &s) { return Bytes(s.begin(), s.end()); }

std::uint64_t num(const std::string &s)
{
	char *end = nullptr;
	const unsigned long long v = std::strtoull(s.c_str(), &end, 10);
	CHECK(!s.empty() && end && *end == '\0');
	return v;
}

Rgb rgb(const std::string &hex)
{
	const Bytes b = unhex(hex);
	CHECK(b.size() == 3);
	return Rgb{b[0], b[1], b[2]};
}

std::vector<std::uint32_t> csv(const std::string &s)
{
	std::vector<std::uint32_t> out;
	if (s == "-")
		return out;
	std::istringstream in(s);
	for (std::string item; std::getline(in, item, ',');)
		out.push_back(static_cast<std::uint32_t>(num(item)));
	return out;
}

Bytes slice(const Bytes &b, std::size_t off, std::size_t n)
{
	CHECK(off <= b.size() && n <= b.size() - off);
	return Bytes(b.begin() + off, b.begin() + off + n);
}

bool sameUser(const UserRecord &a, const UserRecord &b)
{
	return a.id == b.id && a.dccPort == b.dccPort && a.foreground == b.foreground &&
	       a.background == b.background && a.name == b.name && a.status == b.status &&
	       a.extra == b.extra && a.icon == b.icon;
}

int iconIndex(const Bytes &block, int x, int y)
{
	const std::uint8_t byte = block[11 + (y * 32 + x) / 2];
	return x % 2 ? byte & 0x0f : byte >> 4;
}

void defaultIcon()
{
	at("defaultIcon");
	const Bytes &icon = defaultIconBlock();
	CHECK(&icon == &defaultIconBlock());
	CHECK(icon.size() == 523);
	CHECK(slice(icon, 0, 11) == unhex("0102ffffffffcc00000000"));
	int counts[3] = {};
	for (int y = 0; y < 32; y++)
		for (int x = 0; x < 32; x++) {
			const double d = std::hypot(x - 15.5, y - 15.5);
			const int want = d < 12.5 ? 1 : d < 14.5 ? 2 : 0;
			const int got = iconIndex(icon, x, y);
			CHECK(got == want);
			counts[got]++;
		}
	CHECK(counts[0] > 0 && counts[1] > 0 && counts[2] > 0);
	CHECK(iconIndex(icon, 15, 15) == 1 && iconIndex(icon, 16, 16) == 1);
	CHECK(iconIndex(icon, 0, 0) == 0 && iconIndex(icon, 31, 31) == 0);
	CHECK(iconIndex(icon, 4, 15) == 1);
	CHECK(iconIndex(icon, 3, 15) == 2 && iconIndex(icon, 2, 15) == 2);
	CHECK(iconIndex(icon, 1, 15) == 0);
}

void setIdentityVectors()
{
	for (const Fields &f : of("setident")) {
		at(f);
		const std::string name = text(field(f, 1));
		Identity id;
		id.name = name;
		if (field(f, 2) != "-")
			id.foreground = rgb(field(f, 2));
		if (field(f, 3) != "-")
			id.background = rgb(field(f, 3));
		// The reference keeps its template's port when it is given 0.
		const std::uint32_t port = static_cast<std::uint32_t>(num(field(f, 4)));
		id.dccPort = port ? port : kDefaultDccPort;
		const Bytes want = unhex(field(f, 6));
		CHECK(want.size() >= 0x1c);
		const std::size_t iconLen = loadBe16(want.data() + 0x0c);
		const std::size_t nameLen = std::min<std::size_t>(name.size(), 255);
		CHECK(want.size() == 0x1c + iconLen + nameLen);

		id.icon = slice(want, 0x1c, iconLen);
		CHECK(buildSetIdentity(id) == want);

		id.icon.clear();
		const Bytes ours = buildSetIdentity(id);
		CHECK(ours.size() == 0x1c + 523 + nameLen);
		CHECK(slice(ours, 0, 0x0c) == slice(want, 0, 0x0c));
		CHECK(loadBe16(ours.data() + 0x0c) == 523);
		CHECK(slice(ours, 0x0e, 0x0e) == slice(want, 0x0e, 0x0e));
		CHECK(slice(ours, 0x1c, 523) == defaultIconBlock());
		CHECK(slice(ours, 0x1c + 523, nameLen) == slice(want, 0x1c + iconLen, nameLen));

		const auto rec = parseUserRecord(ours, 0);
		CHECK(rec);
		CHECK(rec->second == round4(ours.size()));
		CHECK(rec->first.name == name.substr(0, nameLen));
		CHECK(rec->first.dccPort == id.dccPort);
		CHECK(rec->first.foreground == id.foreground);
		CHECK(rec->first.background == id.background);
		CHECK(rec->first.icon == defaultIconBlock());
	}
}

void setIdentityLayout()
{
	at("setIdentityLayout");
	Identity me;
	me.name = "Me";
	const Bytes a = buildSetIdentity(me);
	CHECK(a.size() == 553);
	CHECK(slice(a, 0, 0x1c) ==
	      unhex("000000000000000000002968020b000000ffcc000000000000020000"));
	CHECK(slice(a, 551, 2) == bytesOf("Me"));

	me.foreground = Rgb{0x00, 0xff, 0x00};
	me.background = Rgb{0x00, 0x00, 0xff};
	me.dccPort = 10601;
	CHECK(slice(buildSetIdentity(me), 0, 0x1c) ==
	      unhex("000000000000000000002969020b00ff000000ff0000000000020000"));
	me.dccPort = 0;
	CHECK(loadBe32(buildSetIdentity(me).data() + 0x08) == 0);

	me.icon.assign(0x10000, 0x11);
	const Bytes big = buildSetIdentity(me);
	CHECK(big.size() == 553 && loadBe16(big.data() + 0x0c) == 523);
	me.icon.assign(0xffff, 0x11);
	CHECK(buildSetIdentity(me).size() == 0x1c + 0xffff + 2);

	me.icon.clear();
	me.name.assign(300, 'n');
	const Bytes cut = buildSetIdentity(me);
	CHECK(cut.size() == 0x1c + 523 + 255 && loadBe16(cut.data() + 0x18) == 255);

	// A 100 payload is not padded, so as a list it ends short of its stride.
	me.name = "Me";
	const UserList asList = parseUserList(buildSetIdentity(me));
	CHECK(asList.users.size() == 1 && !asList.clean);
}

std::vector<UserRecord> userRecordVectors()
{
	std::vector<UserRecord> users;
	for (const Fields &f : of("userrec")) {
		at(f);
		const Bytes want = unhex(field(f, 9));
		CHECK(want.size() >= 0x1c && want.size() % 4 == 0);
		const auto r = parseUserRecord(want, 0);
		CHECK(r);
		CHECK(r->second == want.size());
		const UserRecord &u = r->first;
		CHECK(u.id == num(field(f, 1)));
		CHECK(u.dccPort == num(field(f, 2)));
		CHECK(u.foreground == rgb(field(f, 3)));
		CHECK(u.background == rgb(field(f, 4)));
		CHECK(u.name == text(field(f, 5)));
		CHECK(u.status == text(field(f, 6)));
		CHECK(u.extra == text(field(f, 7)));
		CHECK(u.icon == slice(want, 0x1c, loadBe16(want.data() + 0x0c)));

		const UserList list = parseUserList(want);
		CHECK(list.clean && list.users.size() == 1 && sameUser(list.users[0], u));

		const std::size_t declared = 0x1c + u.icon.size() + loadBe16(want.data() + 0x18) +
		                             want[0x1a] + want[0x1b];
		for (std::size_t n = 0; n < declared; n++)
			CHECK(!parseUserRecord(View(want.data(), n), 0));
		CHECK(parseUserRecord(View(want.data(), declared), 0));
		users.push_back(u);
	}
	return users;
}

void userListVectors(const std::vector<UserRecord> &users)
{
	for (const Fields &f : of("userlist")) {
		at(f);
		const std::vector<std::uint32_t> picked = csv(field(f, 1));
		const UserList list = parseUserList(unhex(field(f, 2)));
		CHECK(list.clean);
		CHECK(list.users.size() == picked.size());
		for (std::size_t i = 0; i < picked.size(); i++) {
			CHECK(picked[i] < users.size());
			CHECK(sameUser(list.users[i], users[picked[i]]));
		}
	}
}

void userParseVectors()
{
	for (const Fields &f : of("userparse")) {
		at(f);
		const Bytes payload = unhex(field(f, 1));
		const std::size_t off = num(field(f, 2));
		const auto r = parseUserRecord(payload, off);
		CHECK(r);
		const UserRecord &u = r->first;
		CHECK(u.id == num(field(f, 3)));
		CHECK(u.dccPort == num(field(f, 4)));
		CHECK(u.foreground == rgb(field(f, 5)));
		CHECK(u.background == rgb(field(f, 6)));
		CHECK(u.name == text(field(f, 7)));
		CHECK(u.status == text(field(f, 8)));
		CHECK(u.extra == text(field(f, 9)));
		CHECK(r->second == num(field(f, 10)));
		CHECK(off + 0x0e <= payload.size());
		CHECK(u.icon == slice(payload, off + 0x1c, loadBe16(payload.data() + off + 0x0c)));
		if (num(field(f, 11)) == 1)
			CHECK(!u.icon.empty());
	}
	for (const Fields &f : of("userlistparse")) {
		at(f);
		const UserList list = parseUserList(unhex(field(f, 1)));
		CHECK(list.users.size() == num(field(f, 2)));
		CHECK(list.clean == (field(f, 3) == "-"));
	}
}

void userRecordRefusals()
{
	at("userRecordRefusals");
	Identity me;
	me.name = "Me";
	Bytes p = buildSetIdentity(me);
	storeBe16(p.data() + 0x18, static_cast<std::uint16_t>(loadBe16(p.data() + 0x18) + 1));
	CHECK(!parseUserRecord(p, 0));
	UserList list = parseUserList(p);
	CHECK(list.users.empty() && !list.clean);
	CHECK(!parseUserRecord(p, p.size()));
	CHECK(!parseUserRecord(p, SIZE_MAX));
	CHECK(!parseUserRecord(p, SIZE_MAX - 0x1b));

	CHECK(!parseUserList(Bytes(3, 0)).clean);
	CHECK(parseUserList(Bytes()).clean && parseUserList(Bytes()).users.empty());

	// Two bare records, then a third that declares a name it does not hold.
	Bytes three(84, 0);
	storeBe16(three.data() + 56 + 0x18, 200);
	list = parseUserList(three);
	CHECK(list.users.size() == 2 && !list.clean);
	three.resize(56);
	list = parseUserList(three);
	CHECK(list.users.size() == 2 && list.clean);

	// An icon length of 0xffff in a 28-byte record.
	Bytes head(0x1c, 0);
	storeBe16(head.data() + 0x0c, 0xffff);
	CHECK(!parseUserRecord(head, 0));
}

void departedVectors()
{
	for (const Fields &f : of("departedparse")) {
		at(f);
		const auto id = parseUserDeparted(unhex(field(f, 1)));
		CHECK(id && *id == num(field(f, 2)));
	}
	for (const Fields &f : of("departed")) {
		at(f);
		const auto id = parseUserDeparted(unhex(field(f, 2)));
		CHECK(id && *id == num(field(f, 1)));
	}
	at("departed short");
	CHECK(!parseUserDeparted(unhex("000007")));
	CHECK(!parseUserDeparted(Bytes()));
}

// The vectors have the port for transfers and the user id as one number.
void checkServerInfo(const Bytes &payload, const Bytes &key, std::uint64_t portAndId,
                     std::uint64_t version, const std::string &name, const std::string &description,
                     const std::string &host)
{
	const auto info = parseServerInfo(payload);
	CHECK(info);
	CHECK(key.size() == 32 && std::equal(key.begin(), key.end(), info->transferKey.begin()));
	CHECK(info->userId == static_cast<std::uint32_t>(portAndId));
	const std::uint64_t port = portAndId >> 32;
	CHECK(info->transferPort == (port <= 0xffff ? port : 0));
	CHECK(info->version == version);
	CHECK(info->name == name.substr(0, 255));
	CHECK(info->description == description.substr(0, 255));
	CHECK(info->hostname == host.substr(0, 255));
	for (std::size_t n = 0; n < payload.size(); n++)
		CHECK(!parseServerInfo(View(payload.data(), n)));
	Bytes longer = payload;
	longer.push_back(0x55);
	CHECK(parseServerInfo(longer) && parseServerInfo(longer)->hostname == info->hostname);
}

void serverInfoVectors()
{
	for (const Fields &f : of("serverinfoparse")) {
		at(f);
		checkServerInfo(unhex(field(f, 1)), unhex(field(f, 2)), num(field(f, 3)),
		                num(field(f, 4)), text(field(f, 5)), text(field(f, 6)),
		                text(field(f, 7)));
	}
	for (const Fields &f : of("serverinfo")) {
		at(f);
		checkServerInfo(unhex(field(f, 7)), unhex(field(f, 1)), num(field(f, 2)),
		                num(field(f, 3)), text(field(f, 4)), text(field(f, 5)),
		                text(field(f, 6)));
	}
}

// As the original server sends it with a file transfer port set.
void serverInfoPort()
{
	at("server info with a transfer port");
	Bytes payload(0x4c, 0);
	payload[0x22] = 0x29;
	payload[0x23] = 0xfe;
	payload[0x27] = 6;
	const auto info = parseServerInfo(payload);
	CHECK(info && info->transferPort == 10750 && info->userId == 6);
}

void greetingVectors()
{
	for (const Fields &f : of("greeting")) {
		at(f);
		const auto g = parseGreeting(unhex(field(f, 2)));
		CHECK(g && *g == text(field(f, 1)));
	}
	at("greeting short");
	CHECK(!parseGreeting(unhex("000000")));
	CHECK(!parseGreeting(Bytes()));
	CHECK(parseGreeting(unhex("00000000e9")) == std::string("\xc3\xa9"));
}

void joinLeaveVectors()
{
	for (const Fields &f : of("joinchat")) {
		at(f);
		const auto chatId = static_cast<std::uint32_t>(num(field(f, 1)));
		CHECK(buildJoinChat(chatId) == unhex(field(f, 2)));
	}
	for (const Fields &f : of("leavechat")) {
		at(f);
		const auto chatId = static_cast<std::uint32_t>(num(field(f, 1)));
		CHECK(buildLeaveChat(chatId) == unhex(field(f, 2)));
	}
}

void checkChatWindow(const Bytes &payload, std::uint64_t chatId, std::uint64_t timestamp,
                     const std::vector<std::uint32_t> &members, const std::string &name)
{
	const auto info = parseChatWindowInfo(payload);
	CHECK(info);
	CHECK(info->chatId == chatId);
	CHECK(info->timestamp == timestamp);
	CHECK(info->members == members);
	CHECK(info->name == name.substr(0, 255));
	CHECK(info->flags == 0);
	CHECK(payload.size() == 0x24 + 4 * members.size() + info->name.size());
	for (std::size_t n = 0; n < payload.size(); n++)
		CHECK(!parseChatWindowInfo(View(payload.data(), n)));
}

void chatWindowVectors()
{
	for (const Fields &f : of("chatwindowparse")) {
		at(f);
		const Bytes payload = unhex(field(f, 1));
		CHECK(payload.size() == num(field(f, 6)));
		checkChatWindow(payload, num(field(f, 2)), num(field(f, 3)), csv(field(f, 4)),
		                text(field(f, 5)));
	}
	for (const Fields &f : of("chatwindow")) {
		at(f);
		checkChatWindow(unhex(field(f, 5)), num(field(f, 1)), num(field(f, 4)),
		                csv(field(f, 3)), text(field(f, 2)));
	}

	at("chatWindowRefusals");
	Bytes p(0x24, 0);
	storeBe32(p.data() + 0x14, 0xffffffff);
	CHECK(!parseChatWindowInfo(p));
	p.assign(0x24, 0);
	p[0x20] = 1;
	CHECK(!parseChatWindowInfo(p));
	p.assign(0x24, 0);
	auto empty = parseChatWindowInfo(p);
	CHECK(empty && empty->members.empty() && empty->name.empty());

	// A private room: flags in the high half-word, the count in the low one.
	p.assign(0x24, 0);
	storeBe32(p.data() + 0x08, 7);
	storeBe32(p.data() + 0x14, 0x00010002);
	p.resize(0x2c);
	storeBe32(p.data() + 0x24, 5);
	storeBe32(p.data() + 0x28, 6);
	const auto room = parseChatWindowInfo(p);
	CHECK(room && room->chatId == 7 && room->flags == 1);
	CHECK(room->members == std::vector<std::uint32_t>({5, 6}));
}

void chatUserVectors()
{
	for (const Fields &f : of("chatuserparse")) {
		at(f);
		const auto u = parseChatUser(unhex(field(f, 1)));
		CHECK(u && u->chatId == num(field(f, 2)) && u->userId == num(field(f, 3)));
	}
	at("chatuser short");
	CHECK(!parseChatUser(unhex("00000001000002")));
}

void checkChatText(const Bytes &payload, std::uint64_t chatId, std::uint64_t senderId,
                   std::uint64_t flags, const std::string &text)
{
	const auto t = parseChatText(payload);
	CHECK(t);
	CHECK(t->chatId == chatId && t->senderId == senderId && t->flags == flags);
	CHECK(t->text == text);
}

void chatTextVectors()
{
	for (const Fields &f : of("chattext207")) {
		at(f);
		const Bytes want = unhex(field(f, 3));
		const auto chatId = static_cast<std::uint32_t>(num(field(f, 1)));
		CHECK(buildChatText(chatId, text(field(f, 2))) == want);
		checkChatText(want, num(field(f, 1)), 0, 0, text(field(f, 2)));
	}
	for (const Fields &f : of("chattextparse")) {
		at(f);
		checkChatText(unhex(field(f, 1)), num(field(f, 2)), num(field(f, 3)),
		              num(field(f, 4)), text(field(f, 5)));
	}
	for (const Fields &f : of("chattext208")) {
		at(f);
		checkChatText(unhex(field(f, 4)), num(field(f, 1)), num(field(f, 2)), 0,
		              text(field(f, 3)));
	}

	at("chatText");
	Bytes p = unhex("000000010000000100000000");
	const Bytes marker = bytesOf("CHATMARKER123");
	p.insert(p.end(), marker.begin(), marker.end());
	checkChatText(p, 1, 1, 0, "CHATMARKER123");
	CHECK(parseChatText(View(p.data(), 12)) && parseChatText(View(p.data(), 12))->text.empty());
	CHECK(!parseChatText(View(p.data(), 11)));
	p.resize(12);
	p.push_back(0xe9);
	checkChatText(p, 1, 1, 0, "\xc3\xa9");
	CHECK(buildChatText(1, "h\xc3\xa9\xe2\x84\xa2") ==
	      unhex("00000001000000000000000068c3a9e284a2"));
}

void privateMessages()
{
	at("privateMessages");
	const Bytes p = buildPrivateMessage(0x01020304, "hi");
	CHECK(p == unhex("01020304"
	                 "000000000000000000000000"
	                 "6869"));

	const char *bodies[] = {"hello", "a message with\nnewlines in it",
	                        "\xc3\xbc"
	                        "n\xc3\xaf"
	                        "c\xc3\xb6"
	                        "d\xc3\xa9 \xe2\x80\x94 and an em dash"};
	const std::uint32_t ids[] = {1, 41, 0xffffffff};
	for (int i = 0; i < 3; i++) {
		const auto m = parsePrivateMessage(buildPrivateMessage(ids[i], bodies[i]));
		CHECK(m && m->from == ids[i] && m->text == bodies[i]);
	}

	Bytes sixteen(16, 0);
	sixteen[3] = 7;
	CHECK(!parsePrivateMessage(sixteen));
	sixteen.push_back('x');
	const auto x = parsePrivateMessage(sixteen);
	CHECK(x && x->from == 7 && x->text == "x");
	CHECK(!parsePrivateMessage(Bytes()));

	Bytes latin = buildPrivateMessage(3, "");
	CHECK(latin.size() == 16);
	latin.push_back(0xe9);
	latin.push_back('!');
	const auto l = parsePrivateMessage(latin);
	CHECK(l && l->from == 3 && l->text == "\xc3\xa9!");

	const std::string longText(kPrivateMessageMax + 10, 'p');
	const Bytes capped = buildPrivateMessage(9, longText);
	CHECK(capped.size() == 16 + kPrivateMessageMax);
	CHECK(buildPrivateMessage(9, longText.substr(0, kPrivateMessageMax)) == capped);
}

void errorVectors()
{
	for (const Fields &f : of("errorparse")) {
		at(f);
		const auto e = parseError(unhex(field(f, 1)));
		CHECK(e);
		CHECK(e->major == num(field(f, 2)) && e->minor == num(field(f, 3)));
		CHECK(e->opcode == num(field(f, 4)));
		CHECK(e->ok() == (num(field(f, 5)) == 1));
		// kadex has no name for some errors that the original has one for.
		CHECK(e->message() == text(field(f, 6)) || text(field(f, 6)).rfind("error ", 0) == 0);
	}
	for (const Fields &f : of("error")) {
		at(f);
		const auto e = parseError(unhex(field(f, 4)));
		CHECK(e);
		CHECK(e->major == num(field(f, 1)) && e->minor == num(field(f, 2)));
		CHECK(e->opcode == num(field(f, 3)));
	}
	for (const Fields &f : of("errorname")) {
		at(f);
		ErrorReply e;
		e.major = static_cast<std::uint16_t>(num(field(f, 1)));
		e.minor = static_cast<std::uint16_t>(num(field(f, 2)));
		CHECK(e.message() == text(field(f, 3)));
	}

	at("errors");
	const auto denied = parseError(unhex("000100140000019b"));
	CHECK(denied && !denied->ok() && denied->opcode == 411);
	CHECK(denied->message() == "Access Denied");
	const auto ack = parseError(unhex("0000000000000064"));
	CHECK(ack && ack->ok() && ack->message() == "OK" && ack->opcode == op::kSetIdentity);
	CHECK(parseError(unhex("0003007600000192"))->message() == "Invalid file or folder name");
	CHECK((ErrorReply{4, 103, 0}.message() == "Invalid network address"));
	CHECK((ErrorReply{5, 101, 0}.message() == "Failed to open sound output"));
	CHECK((ErrorReply{5, 102, 0}.message() == "Failed to open sound input"));
	CHECK((ErrorReply{0, 1, 0}.message() == "error 0/1"));
	CHECK(!parseError(unhex("00010014")));
	const Bytes eight = unhex("0001001400000001");
	CHECK(!parseError(View(eight.data(), 7)));
	CHECK(parseError(eight) && parseError(eight)->opcode == 1);
	CHECK(!parseError(Bytes()));
}

void wireTextVectors()
{
	for (const Fields &f : of("textdec")) {
		at(f);
		CHECK(wireText(View(unhex(field(f, 1)))) == text(field(f, 2)));
	}
	for (const Fields &f : of("round4")) {
		at(f);
		const std::size_t n = num(field(f, 1));
		CHECK(round4(n) == num(field(f, 2)));
		CHECK(round4(n) - n == num(field(f, 3)));
	}
}

} // namespace

void iconPixels()
{
	at("iconPixels");
	const std::vector<std::uint32_t> own = decodeIcon(defaultIconBlock());
	CHECK(own.size() == 1024);
	CHECK(own[0] == 0xffffff && own[15 * 32 + 15] == 0xffcc00 && own[15 * 32 + 3] == 0x000000);

	Bytes deep = {3, 255};
	for (int i = 0; i < 256; i++)
		for (int c = 0; c < 3; c++)
			deep.push_back(static_cast<std::uint8_t>(c == 0 ? i : c == 1 ? 255 - i : 7));
	for (int i = 0; i < 1024; i++)
		deep.push_back(static_cast<std::uint8_t>(i));
	const std::vector<std::uint32_t> wide = decodeIcon(deep);
	CHECK(wide.size() == 1024);
	CHECK(wide[0] == 0x00ff07 && wide[255] == 0xff0007 && wide[256] == 0x00ff07);

	// An index past the palette is black, not a read past the block.
	Bytes shortPalette = {1, 0, 0x11, 0x22, 0x33};
	shortPalette.resize(5 + 512, 0x01);
	const std::vector<std::uint32_t> clipped = decodeIcon(shortPalette);
	CHECK(clipped.size() == 1024 && clipped[0] == 0x112233 && clipped[1] == 0x000000);

	CHECK(decodeIcon(Bytes()).empty());
	CHECK(decodeIcon(Bytes{1}).empty());
	CHECK(decodeIcon(Bytes{1, 2, 0xff, 0xff}).empty());
	Bytes cut = defaultIconBlock();
	cut.pop_back();
	CHECK(decodeIcon(cut).empty());
	cut = deep;
	cut.push_back(0);
	CHECK(decodeIcon(cut).empty());
}

int main()
{
	defaultIcon();
	iconPixels();
	setIdentityVectors();
	setIdentityLayout();
	userListVectors(userRecordVectors());
	userParseVectors();
	userRecordRefusals();
	departedVectors();
	serverInfoVectors();
	serverInfoPort();
	greetingVectors();
	joinLeaveVectors();
	chatWindowVectors();
	chatUserVectors();
	chatTextVectors();
	privateMessages();
	errorVectors();
	wireTextVectors();
	return 0;
}
