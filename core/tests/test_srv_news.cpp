#include "check.hpp"
#include "fake_hub.hpp"
#include "news.hpp"
#include "server/handlers.hpp"
#include "server/news_store.hpp"
#include "server/news_wire.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

using namespace kdx;
using kdx::srv::NewsStore;
using kdxtest::FakeHub;
using kdxtest::FakeSession;
using kdxtest::Sent;

namespace {

namespace news = kdx::srv::news;
namespace op = kdx::proto::op;
namespace priv = kdx::srv::priv;
namespace err = kdx::srv::err;

std::string scratch;

// Files.

std::string readAll(const std::string &path)
{
	std::ifstream in(path, std::ios::binary);
	std::ostringstream s;
	s << in.rdbuf();
	return s.str();
}

void writeAll(const std::string &path, const std::string &text)
{
	std::ofstream out(path, std::ios::binary | std::ios::trunc);
	out << text;
	CHECK(out.good());
}

bool exists(const std::string &path)
{
	struct stat st;
	return stat(path.c_str(), &st) == 0;
}

void removeTree(const std::string &path)
{
	struct stat st;
	if (lstat(path.c_str(), &st) != 0)
		return;
	if (S_ISDIR(st.st_mode)) {
		chmod(path.c_str(), 0700);
		if (DIR *d = opendir(path.c_str())) {
			std::vector<std::string> names;
			while (dirent *e = readdir(d))
				if (std::strcmp(e->d_name, ".") != 0 && std::strcmp(e->d_name, "..") != 0)
					names.push_back(e->d_name);
			closedir(d);
			for (const std::string &n : names)
				removeTree(path + "/" + n);
		}
		rmdir(path.c_str());
	} else {
		unlink(path.c_str());
	}
}

std::string folder(const std::string &name)
{
	return scratch + "/" + name;
}

// Vectors.

using Fields = std::vector<std::string>;

std::vector<Fields> vectors(const std::string &kind)
{
	std::ifstream in(KDX_TEST_DATA "/net-vectors.txt");
	CHECK(in.is_open());
	std::vector<Fields> out;
	std::string line;
	while (std::getline(in, line)) {
		std::istringstream words(line);
		Fields f;
		for (std::string w; words >> w;)
			f.push_back(w);
		if (!f.empty() && f[0] == kind)
			out.push_back(f);
	}
	CHECK(!out.empty());
	return out;
}

Bytes unhex(const std::string &text)
{
	if (text == "-")
		return {};
	CHECK(text.size() % 2 == 0);
	Bytes out;
	for (std::size_t i = 0; i < text.size(); i += 2)
		out.push_back(static_cast<std::uint8_t>(std::stoul(text.substr(i, 2), nullptr, 16)));
	return out;
}

std::string textOf(const std::string &hexText)
{
	const Bytes b = unhex(hexText);
	return std::string(b.begin(), b.end());
}

std::uint32_t classMask(const std::string &list)
{
	if (list == "-")
		return 0;
	std::uint32_t mask = 0;
	std::istringstream in(list);
	for (std::string c; std::getline(in, c, ',');)
		mask |= 1u << (31 - std::stoul(c));
	return mask;
}

// Requests.

struct Result {
	Sent answer;
	std::vector<Sent> pushes;
};

Result ask(FakeSession &s, std::uint32_t type, const Bytes &payload)
{
	CHECK(kdxtest::request(srv::handleNews, s, type, payload));
	Result r;
	int answers = 0;
	for (Sent &x : s.take()) {
		if (x.kind == Sent::Push) {
			r.pushes.push_back(std::move(x));
		} else {
			r.answer = std::move(x);
			answers++;
		}
	}
	CHECK(answers == 1);
	CHECK(r.answer.ref == 0x1000);
	return r;
}

bool sameCode(srv::ErrorCode a, srv::ErrorCode b)
{
	return a.major == b.major && a.minor == b.minor;
}

void refused(const Result &r, srv::ErrorCode code)
{
	CHECK(r.answer.kind == Sent::Refused);
	CHECK(sameCode(r.answer.code, code));
	CHECK(r.pushes.empty());
}

void acked(const Result &r)
{
	CHECK(r.answer.kind == Sent::Done);
	CHECK(r.pushes.empty());
}

Bytes replied(const Result &r, std::uint32_t type)
{
	CHECK(r.answer.kind == Sent::Reply);
	CHECK(r.answer.type == type);
	CHECK(r.pushes.empty());
	return r.answer.payload;
}

// The single push a session got since it was last looked at.
proto::NewsNotice notice(FakeSession &s, std::uint32_t type)
{
	const std::vector<Sent> sent = s.take();
	CHECK(sent.size() == 1);
	CHECK(sent[0].kind == Sent::Push && sent[0].type == type);
	const std::optional<proto::NewsNotice> n = proto::parseNewsNotice(sent[0].payload);
	CHECK(n);
	return *n;
}

proto::NewsNotice ownNotice(const Result &r, std::uint32_t type)
{
	CHECK(r.answer.kind == Sent::Unanswered);
	CHECK(r.pushes.size() == 1 && r.pushes[0].type == type);
	const std::optional<proto::NewsNotice> n = proto::parseNewsNotice(r.pushes[0].payload);
	CHECK(n);
	return *n;
}

void quiet(FakeSession &s)
{
	CHECK(s.take().empty());
}

void forget(FakeHub &hub)
{
	for (const auto &s : hub.all)
		s->take();
}

Bytes groupRecord(std::uint32_t id, const std::string &name, const std::string &description,
                  std::uint32_t read = 0xffffffff, std::uint32_t post = 0xffffffff,
                  std::uint16_t archive = 50)
{
	Writer w(0x40);
	w.setU32(0x00, id);
	w.setU32(0x18, read);
	w.setU32(0x1c, post);
	w.setU16(0x32, archive);
	w.setU8(0x3c, static_cast<std::uint8_t>(name.size()));
	w.setU8(0x3d, static_cast<std::uint8_t>(description.size()));
	w.str(name);
	w.str(description);
	return w.take();
}

Bytes postPayload(std::uint32_t group, const std::string &title, const std::string &body)
{
	Writer w(0x10);
	w.setU32(0x00, group);
	w.setU16(0x0c, static_cast<std::uint16_t>(body.size()));
	w.setU8(0x0e, static_cast<std::uint8_t>(title.size()));
	w.str(title);
	w.str(body);
	return w.take();
}

Bytes id4(std::uint32_t id)
{
	Writer w;
	w.u32(id);
	return w.take();
}

proto::NewsgroupList listGroups(FakeSession &s)
{
	const proto::NewsgroupList list =
	    proto::parseNewsgroupList(replied(ask(s, op::kGetNewsgroupList, {}), op::kNewsgroupList));
	CHECK(list.clean);
	return list;
}

proto::NewsMessages listMessages(FakeSession &s, std::uint32_t group)
{
	const Bytes payload =
	    replied(ask(s, op::kGetNewsMessages, proto::buildGetNewsMessages(group)), op::kNewsMessages);
	CHECK(payload.size() >= 16 && loadBe32(payload.data() + 4) == news::kMessagesWord);
	const proto::NewsMessages list = proto::parseNewsMessages(payload);
	CHECK(list.clean && list.groupId == group);
	return list;
}

proto::NewsMessage readMessage(FakeSession &s, std::uint32_t group, std::uint32_t id)
{
	const std::optional<proto::NewsMessage> m = proto::parseNewsMessage(
	    replied(ask(s, op::kGetNewsMessage, proto::buildGetNewsMessage(group, id)), op::kNewsMessage));
	CHECK(m && m->groupId == group && m->id == id);
	return *m;
}

std::optional<news::GroupInfo> groupInfo(FakeSession &s, std::uint32_t group)
{
	return news::parseGroupInfo(replied(ask(s, news::op::kGetNewsgroup, id4(group)),
	                                    news::op::kNewsgroupInfo));
}

bool sameMessage(const proto::NewsMessage &a, const proto::NewsMessage &b)
{
	return a.id == b.id && a.timestamp == b.timestamp && a.from == b.from && a.login == b.login &&
	       a.title == b.title && a.body == b.body;
}

struct Env {
	explicit Env(const std::string &path) : store(path) { hub.newsStore = &store; }
	bool load() { return store.load(error); }

	FakeSession &user(const std::string &login, std::initializer_list<srv::Privilege> allowed)
	{
		FakeSession &s = hub.login(login);
		s.record.name = "Name of " + login;
		for (const srv::Privilege p : allowed)
			s.allow(p);
		return s;
	}

	NewsStore store;
	FakeHub hub;
	std::string error;
};

// The wire, against kadex's vectors and our client's builders and parsers.

void testWire()
{
	for (const Fields &f : vectors("newsrecord")) {
		CHECK(f.size() == 9);
		const std::uint32_t group = static_cast<std::uint32_t>(std::stoul(f[1]));
		proto::NewsMessage m;
		m.id = static_cast<std::uint32_t>(std::stoul(f[2]));
		m.timestamp = std::stoull(f[3]);
		m.from = textOf(f[4]);
		m.login = textOf(f[5]);
		m.title = textOf(f[6]);
		m.body = textOf(f[7]);
		const Bytes record = unhex(f[8]);
		CHECK(news::buildMessage(group, m) == record);
		CHECK(news::recordSize(m) == record.size());
		const std::optional<proto::NewsMessage> back = proto::parseNewsMessage(record);
		CHECK(back && back->groupId == group && sameMessage(*back, m));
		const Bytes list = news::buildMessages(group, {m, m});
		CHECK(loadBe32(list.data() + 4) == 7);
		const proto::NewsMessages parsed = proto::parseNewsMessages(list);
		CHECK(parsed.clean && parsed.groupId == group && parsed.messages.size() == 2);
		CHECK(sameMessage(parsed.messages[1], m) && parsed.messages[1].groupId == group);
	}
	const proto::NewsMessages none = proto::parseNewsMessages(news::buildMessages(3, {}));
	CHECK(none.clean && none.groupId == 3 && none.messages.empty());

	for (const Fields &f : vectors("newsnotice")) {
		CHECK(f.size() == 5);
		const std::uint32_t g = static_cast<std::uint32_t>(std::stoul(f[1]));
		const std::uint32_t m = static_cast<std::uint32_t>(std::stoul(f[2]));
		const std::uint32_t c = static_cast<std::uint32_t>(std::stoul(f[3]));
		const Bytes payload = news::buildNotice(g, m, c);
		CHECK(payload == unhex(f[4]));
		const std::optional<proto::NewsNotice> n = proto::parseNewsNotice(payload);
		CHECK(n && n->groupId == g && n->messageId == m && n->count == c);
	}

	for (const Fields &f : vectors("newsgroup")) {
		CHECK(f.size() == 8);
		const Bytes record = unhex(f[7]);
		const std::optional<news::GroupInfo> info = news::parseGroupInfo(record);
		CHECK(info);
		CHECK(info->id == std::stoul(f[1]));
		CHECK(info->archiveKb == std::min<unsigned long>(std::stoul(f[2]), 1024));
		CHECK(info->readMask == classMask(f[3]) && info->postMask == classMask(f[4]));
		CHECK(info->name == textOf(f[5]) && info->description == textOf(f[6]));
		CHECK(info->newest == 0 && info->count == 0);
		CHECK(news::buildGroupInfo(*info) == record);
		for (std::size_t n = 0; n < record.size(); n++)
			CHECK(!news::parseGroupInfo(View(record.data(), n)));
		Bytes longer = record;
		longer.push_back(0xee);
		CHECK(news::parseGroupInfo(longer));
	}

	CHECK(news::parseGroupId(proto::buildGetNewsMessages(0x01020304)) == 0x01020304u);
	std::optional<news::MessageRef> ref =
	    news::parseMessageRef(proto::buildGetNewsMessage(5, 0xfffffffe));
	CHECK(ref && ref->group == 5 && ref->message == 0xfffffffe);
	ref = news::parseMessageRef(proto::buildDeleteNewsMessage(6, 7));
	CHECK(ref && ref->group == 6 && ref->message == 7);
	const Bytes eight = proto::buildGetNewsMessage(1, 2);
	for (std::size_t n = 0; n < 8; n++) {
		CHECK(!news::parseMessageRef(View(eight.data(), n)));
		if (n < 4)
			CHECK(!news::parseGroupId(View(eight.data(), n)));
	}

	std::optional<news::Post> post = news::parsePost(proto::buildPostNews(9, "Tïtle", "B\r\nx"));
	CHECK(post && post->group == 9 && post->title == "Tïtle" && post->body == "B\r\nx");
	CHECK(post->titleBytes == 6 && post->bodyBytes == 4);
	post = news::parsePost(proto::buildPostNews(9, std::string(200, 't'), std::string(20000, 'b')));
	CHECK(post && post->titleBytes == proto::kNewsTitleMax && post->bodyBytes == proto::kNewsBodyMax);
	const Bytes full = proto::buildPostNews(9, "Title", "Body");
	for (std::size_t n = 0; n < full.size(); n++)
		CHECK(!news::parsePost(View(full.data(), n)));
	post = news::parsePost(postPayload(1, std::string("\xe9t\xe9", 3), std::string("\xff", 1)));
	CHECK(post && post->title == "\xc3\xa9t\xc3\xa9" && post->body == "\xc3\xbf");
	CHECK(post->titleBytes == 3 && post->bodyBytes == 1);

	std::vector<proto::Newsgroup> groups(3);
	groups[0] = {1, 0, 0, "General News", ""};
	groups[1] = {7, 3996398032965ULL, 12, "Ünïcödé ™", "A description\nwith a line break"};
	groups[2] = {0xffffffff, 1, 65535, std::string(255, 'n'), std::string(255, 'd')};
	proto::NewsgroupList parsed = proto::parseNewsgroupList(news::buildGroupList(groups));
	CHECK(parsed.clean && parsed.groups.size() == 3);
	for (std::size_t i = 0; i < 3; i++) {
		const proto::Newsgroup &a = parsed.groups[i];
		const proto::Newsgroup &b = groups[i];
		CHECK(a.id == b.id && a.timestamp == b.timestamp && a.messages == b.messages);
		CHECK(a.name == b.name && a.description == b.description);
	}
	parsed = proto::parseNewsgroupList(news::buildGroupList({}));
	CHECK(parsed.clean && parsed.groups.empty());

	std::string accents;
	for (int i = 0; i < 200; i++)
		accents += "é";
	parsed = proto::parseNewsgroupList(news::buildGroupList({{1, 0, 0, accents, accents}}));
	CHECK(parsed.clean && parsed.groups[0].name.size() == 254);
	CHECK(validUtf8(reinterpret_cast<const std::uint8_t *>(parsed.groups[0].name.data()), 254));
	proto::NewsMessage m;
	m.title = accents;
	m.body = "x";
	const std::optional<proto::NewsMessage> cut = proto::parseNewsMessage(news::buildMessage(1, m));
	CHECK(cut && cut->title == accents.substr(0, 254) && cut->body == "x");
}

// A fresh store, the group list and reading.

void testFresh()
{
	const std::string path = folder("fresh/data/news");
	Env env(path);
	CHECK(env.load());
	CHECK(env.error.empty());
	FakeSession &reader = env.user("reader", {priv::kViewNews});
	FakeSession &nobody = env.user("nobody", {});

	const proto::NewsgroupList list = listGroups(reader);
	CHECK(list.groups.size() == 1);
	CHECK(list.groups[0].id == 1 && list.groups[0].name == "General News");
	CHECK(list.groups[0].description.empty());
	CHECK(list.groups[0].messages == 0 && list.groups[0].timestamp == 0);
	refused(ask(nobody, op::kGetNewsgroupList, {}), err::kDenied);
	CHECK(listGroups(reader).groups.size() == 1);
	CHECK(proto::parseNewsgroupList(replied(ask(reader, op::kGetNewsgroupList, Bytes(7, 0xee)),
	                                        op::kNewsgroupList))
	          .clean);

	const std::optional<news::GroupInfo> info = groupInfo(reader, 1);
	CHECK(info && info->id == 1 && info->name == "General News" && info->description.empty());
	CHECK(info->readMask == 0xffffffff && info->postMask == 0xffffffff);
	CHECK(info->archiveKb == 50 && info->count == 0 && info->newest == 0);
	CHECK(info->extra[0] == 1 && info->extra[1] == 0 && info->extra[7] == 0);
	refused(ask(nobody, news::op::kGetNewsgroup, id4(1)), err::kDenied);
	refused(ask(reader, news::op::kGetNewsgroup, id4(2)), err::kNoSuch);
	refused(ask(reader, news::op::kGetNewsgroup, Bytes(3, 0)), err::kInvalid);

	CHECK(listMessages(reader, 1).messages.empty());
	refused(ask(nobody, op::kGetNewsMessages, proto::buildGetNewsMessages(1)), err::kDenied);
	refused(ask(reader, op::kGetNewsMessages, proto::buildGetNewsMessages(2)), err::kNoSuch);
	refused(ask(reader, op::kGetNewsMessage, proto::buildGetNewsMessage(1, 1)), err::kNoSuch);
	CHECK(!exists(path));

	for (const std::uint32_t type : {599u, 603u, 606u, 608u, 610u, 613u, 614u, 615u, 650u}) {
		CHECK(!kdxtest::request(srv::handleNews, reader, type, {}));
		quiet(reader);
	}
}

// Posting, reading, deleting, and who hears of it.

void testMessages()
{
	const std::string path = folder("messages");
	Env env(path);
	CHECK(env.load());
	FakeSession &poster = env.user("SGR", {priv::kViewNews, priv::kPostNews});
	FakeSession &reader = env.user("reader", {priv::kViewNews});
	FakeSession &stranger = env.user("stranger", {});
	FakeSession &deleter = env.user("moderator", {priv::kViewNews, priv::kDeleteNews});
	FakeSession &same = env.user("sgr", {priv::kViewNews});
	FakeSession &guest = env.user("guest", {priv::kViewNews, priv::kPostNews});
	env.hub.clock = 1766841600;

	Result r = ask(poster, op::kPostNewsMessage, proto::buildPostNews(1, "Hello", "First post"));
	proto::NewsNotice n = ownNotice(r, op::kNewsMessagePosted);
	CHECK(n.groupId == 1 && n.messageId == 2 && n.count == 1);
	for (FakeSession *s : {&reader, &stranger, &deleter, &same, &guest}) {
		n = notice(*s, op::kNewsMessagePosted);
		CHECK(n.groupId == 1 && n.messageId == 2 && n.count == 1);
	}
	CHECK(!env.hub.lines.empty());

	const proto::NewsMessage first = readMessage(reader, 1, 2);
	CHECK(first.from == "Name of SGR" && first.login == "SGR");
	CHECK(first.title == "Hello" && first.body == "First post");
	CHECK(first.timestamp == unixSecondsToKdx(1766841600));
	proto::NewsMessages list = listMessages(reader, 1);
	CHECK(list.messages.size() == 1 && sameMessage(list.messages[0], first));
	CHECK(list.messages[0].groupId == 1);
	proto::NewsgroupList groups = listGroups(reader);
	CHECK(groups.groups[0].messages == 1 && groups.groups[0].timestamp == first.timestamp);
	CHECK(groupInfo(reader, 1)->count == 1 && groupInfo(reader, 1)->newest == first.timestamp);

	refused(ask(reader, op::kPostNewsMessage, proto::buildPostNews(1, "No", "No")), err::kDenied);
	refused(ask(poster, op::kPostNewsMessage, proto::buildPostNews(9, "No", "No")), err::kNoSuch);
	refused(ask(poster, op::kPostNewsMessage, Bytes(15, 0)), err::kInvalid);
	refused(ask(stranger, op::kGetNewsMessage, proto::buildGetNewsMessage(1, 2)), err::kDenied);
	refused(ask(reader, op::kGetNewsMessage, proto::buildGetNewsMessage(1, 99)), err::kNoSuch);
	refused(ask(reader, op::kGetNewsMessage, proto::buildGetNewsMessage(9, 2)), err::kNoSuch);
	refused(ask(reader, op::kGetNewsMessage, Bytes(7, 0)), err::kInvalid);
	for (FakeSession *s : {&poster, &reader, &stranger, &deleter, &same, &guest})
		quiet(*s);

	for (int i = 3; i <= 5; i++) {
		env.hub.clock++;
		r = ask(poster, op::kPostNewsMessage, proto::buildPostNews(1, "Post", std::to_string(i)));
		n = ownNotice(r, op::kNewsMessagePosted);
		CHECK(n.messageId == static_cast<std::uint32_t>(i) && n.count == static_cast<std::uint32_t>(i - 1));
	}
	forget(env.hub);

	r = ask(deleter, op::kDeleteNewsMessage, proto::buildDeleteNewsMessage(1, 4));
	n = ownNotice(r, op::kNewsMessageDeleted);
	CHECK(n.groupId == 1 && n.messageId == 4 && n.count == 3);
	for (FakeSession *s : {&poster, &reader, &stranger, &same, &guest}) {
		n = notice(*s, op::kNewsMessageDeleted);
		CHECK(n.groupId == 1 && n.messageId == 4 && n.count == 3);
	}
	refused(ask(deleter, op::kDeleteNewsMessage, proto::buildDeleteNewsMessage(1, 4)), err::kNoSuch);
	refused(ask(deleter, op::kDeleteNewsMessage, proto::buildDeleteNewsMessage(9, 2)), err::kNoSuch);
	refused(ask(deleter, op::kDeleteNewsMessage, Bytes(7, 0)), err::kInvalid);
	refused(ask(reader, op::kDeleteNewsMessage, proto::buildDeleteNewsMessage(1, 5)), err::kDenied);
	refused(ask(reader, op::kDeleteNewsMessage, proto::buildDeleteNewsMessage(9, 5)), err::kDenied);
	refused(ask(stranger, op::kDeleteNewsMessage, proto::buildDeleteNewsMessage(1, 5)), err::kDenied);
	refused(ask(same, op::kDeleteNewsMessage, proto::buildDeleteNewsMessage(1, 3)), err::kDenied);

	// The newest message, by the same login in another case, without the privilege.
	r = ask(same, op::kDeleteNewsMessage, proto::buildDeleteNewsMessage(1, 5));
	n = ownNotice(r, op::kNewsMessageDeleted);
	CHECK(n.messageId == 5 && n.count == 2);
	forget(env.hub);

	r = ask(poster, op::kPostNewsMessage, proto::buildPostNews(1, "After", "deletions"));
	n = ownNotice(r, op::kNewsMessagePosted);
	CHECK(n.messageId == 6 && n.count == 3);
	forget(env.hub);
	list = listMessages(reader, 1);
	CHECK(list.messages.size() == 3);
	CHECK(list.messages[0].id == 2 && list.messages[1].id == 3 && list.messages[2].id == 6);

	r = ask(guest, op::kPostNewsMessage, proto::buildPostNews(1, "Guest", "post"));
	CHECK(ownNotice(r, op::kNewsMessagePosted).messageId == 7);
	refused(ask(guest, op::kDeleteNewsMessage, proto::buildDeleteNewsMessage(1, 7)), err::kDenied);
	forget(env.hub);

	// A session the hub does not list still hears of its own post.
	FakeSession lonely(env.hub, 99, "lonely");
	lonely.allow(priv::kPostNews);
	r = ask(lonely, op::kPostNewsMessage, proto::buildPostNews(1, "x", "y"));
	CHECK(ownNotice(r, op::kNewsMessagePosted).messageId == 8);
	CHECK(notice(reader, op::kNewsMessagePosted).messageId == 8);
}

// Creating, changing and deleting groups.

void testGroups()
{
	Env env(folder("groups"));
	CHECK(env.load());
	FakeSession &admin =
	    env.user("admin", {priv::kViewNews, priv::kPostNews, priv::kCreateModifyNewsgroups});
	FakeSession &watcher = env.user("watcher", {priv::kViewNews});
	FakeSession &stranger = env.user("stranger", {priv::kViewNews, priv::kPostNews});
	CHECK(priv::kCreateModifyNewsgroups.byte == 9 && priv::kCreateModifyNewsgroups.mask == 0x40);

	std::uint32_t expected = 2;
	for (const Fields &f : vectors("newsgroup")) {
		const Bytes record = unhex(f[7]);
		acked(ask(admin, news::op::kCreateNewsgroup, record));
		quiet(watcher);
		quiet(stranger);
		const std::optional<news::GroupInfo> info = groupInfo(admin, expected);
		CHECK(info);
		Bytes answer = record;
		storeBe32(answer.data(), expected);
		CHECK(news::buildGroupInfo(*info) == answer);
		expected++;
	}
	proto::NewsgroupList list = listGroups(watcher);
	CHECK(list.groups.size() == expected - 1);
	CHECK(list.groups[1].id == 2 && list.groups[1].name == "General News");
	CHECK(list.groups[2].name == "Probe Group" && list.groups[2].description == "made by the probe");

	Bytes record = groupRecord(77, "Stamped", "");
	storeBe64(record.data() + 0x10, 0x11223344);
	storeBe16(record.data() + 0x30, 5);
	record[0x20] = 0xab;
	record[0x27] = 0xcd;
	acked(ask(admin, news::op::kCreateNewsgroup, record));
	std::optional<news::GroupInfo> info = groupInfo(admin, expected);
	CHECK(info && info->id == expected && info->newest == 0 && info->count == 0);
	CHECK(info->extra[0] == 0xab && info->extra[7] == 0xcd);
	refused(ask(admin, news::op::kGetNewsgroup, id4(77)), err::kNoSuch);
	const std::uint32_t stamped = expected++;

	refused(ask(stranger, news::op::kCreateNewsgroup, groupRecord(0, "No", "")), err::kDenied);
	refused(ask(admin, news::op::kCreateNewsgroup, Bytes(0x3f, 0)), err::kInvalid);
	record = groupRecord(0, "Long", "");
	record.pop_back();
	refused(ask(admin, news::op::kCreateNewsgroup, record), err::kInvalid);
	CHECK(listGroups(watcher).groups.size() == expected - 1);

	acked(ask(admin, news::op::kSetNewsgroup,
	          groupRecord(stamped, "Renamed ™", "New\ndescription", 0x80000000, 0x40000000, 2000)));
	quiet(watcher);
	info = groupInfo(admin, stamped);
	CHECK(info && info->name == "Renamed ™" && info->description == "New\ndescription");
	CHECK(info->readMask == 0x80000000 && info->postMask == 0x40000000);
	CHECK(info->archiveKb == 1024 && info->extra[0] == 0);
	acked(ask(admin, news::op::kSetNewsgroup, groupRecord(stamped, "", "", 0xffffffff, 0, 10)));
	info = groupInfo(admin, stamped);
	CHECK(info->name == "Renamed ™" && info->description.empty() && info->archiveKb == 10);
	refused(ask(admin, news::op::kSetNewsgroup, groupRecord(0, "Zero", "")), err::kNoSuch);
	refused(ask(admin, news::op::kSetNewsgroup, groupRecord(999, "None", "")), err::kNoSuch);
	refused(ask(stranger, news::op::kSetNewsgroup, groupRecord(stamped, "Mine", "")), err::kDenied);
	refused(ask(admin, news::op::kSetNewsgroup, Bytes(0x10, 0)), err::kInvalid);
	CHECK(groupInfo(admin, stamped)->name == "Renamed ™");

	refused(ask(stranger, news::op::kDeleteNewsgroup, id4(stamped)), err::kDenied);
	refused(ask(admin, news::op::kDeleteNewsgroup, Bytes(3, 0)), err::kInvalid);
	ask(admin, op::kPostNewsMessage, proto::buildPostNews(stamped, "doomed", "post"));
	forget(env.hub);
	CHECK(exists(folder("groups/group-" + std::to_string(stamped) + ".txt")));
	acked(ask(admin, news::op::kDeleteNewsgroup, id4(stamped)));
	quiet(watcher);
	CHECK(!exists(folder("groups/group-" + std::to_string(stamped) + ".txt")));
	refused(ask(admin, news::op::kDeleteNewsgroup, id4(stamped)), err::kNoSuch);
	refused(ask(watcher, news::op::kGetNewsgroup, id4(stamped)), err::kNoSuch);
	refused(ask(admin, op::kPostNewsMessage, proto::buildPostNews(stamped, "x", "y")), err::kNoSuch);
	list = listGroups(watcher);
	CHECK(list.groups.size() == expected - 2);

	acked(ask(admin, news::op::kCreateNewsgroup, groupRecord(0, "Next", "")));
	list = listGroups(watcher);
	CHECK(list.groups.back().id == expected && list.groups.back().name == "Next");
	CHECK(list.groups.back().messages == 0 && list.groups.back().timestamp == 0);
	expected++;

	while (env.store.groups().size() < NewsStore::kMaxGroups)
		acked(ask(admin, news::op::kCreateNewsgroup, groupRecord(0, "Filler", "")));
	refused(ask(admin, news::op::kCreateNewsgroup, groupRecord(0, "Too many", "")), err::kDenied);
	CHECK(listGroups(watcher).groups.size() == NewsStore::kMaxGroups);
	acked(ask(admin, news::op::kDeleteNewsgroup, id4(1)));
	acked(ask(admin, news::op::kCreateNewsgroup, groupRecord(0, "Room again", "")));
	CHECK(listGroups(watcher).groups.back().id == env.store.nextGroup() - 1);

	Env again(folder("groups"));
	CHECK(again.load());
	CHECK(again.store.groups().size() == NewsStore::kMaxGroups);
	CHECK(again.store.nextGroup() == env.store.nextGroup());
	CHECK(!again.store.group(1) && !again.store.group(stamped));
}

// The groups' masks, when the session layer tells the store each session's class.

void testMasks()
{
	Env env(folder("masks"));
	CHECK(env.load());
	std::map<std::string, std::uint8_t> classes = {
	    {"admin", 0}, {"user", 1}, {"visitor", 2}, {"other", 3}};
	env.store.setClassOf([&](const srv::Session &s) -> std::optional<std::uint8_t> {
		const auto it = classes.find(s.login());
		if (it == classes.end())
			return std::nullopt;
		return it->second;
	});
	const std::initializer_list<srv::Privilege> all = {priv::kViewNews, priv::kPostNews,
	                                                   priv::kDeleteNews,
	                                                   priv::kCreateModifyNewsgroups};
	FakeSession &admin = env.user("admin", all);
	FakeSession &user = env.user("user", {priv::kViewNews, priv::kPostNews});
	FakeSession &visitor = env.user("visitor", {priv::kViewNews, priv::kPostNews});
	FakeSession &unknown = env.user("unknown", {priv::kViewNews});

	// Class 0 and 1 read, class 0 posts, then class 2 posts too.
	acked(ask(admin, news::op::kCreateNewsgroup,
	          groupRecord(0, "Staff", "", 0xc0000000, 0x80000000)));
	refused(ask(user, op::kPostNewsMessage, proto::buildPostNews(2, "No", "No")), err::kDenied);
	quiet(admin);
	quiet(visitor);

	Result r = ask(admin, op::kPostNewsMessage, proto::buildPostNews(2, "Staff only", "text"));
	CHECK(ownNotice(r, op::kNewsMessagePosted).messageId == 2);
	CHECK(notice(user, op::kNewsMessagePosted).messageId == 2);
	CHECK(notice(unknown, op::kNewsMessagePosted).messageId == 2);
	quiet(visitor);

	CHECK(listMessages(user, 2).messages.size() == 1);
	const Bytes hidden = replied(ask(visitor, op::kGetNewsMessages, proto::buildGetNewsMessages(2)),
	                              op::kNewsMessages);
	CHECK(hidden.size() == 16 && loadBe32(hidden.data()) == 2);
	CHECK(loadBe32(hidden.data() + 4) == news::kHiddenMessagesWord);
	CHECK(loadBe32(hidden.data() + 8) == 0 && loadBe32(hidden.data() + 12) == 0);
	refused(ask(visitor, op::kGetNewsMessage, proto::buildGetNewsMessage(2, 2)), err::kDenied);
	refused(ask(visitor, news::op::kGetNewsgroup, id4(2)), err::kDenied);
	CHECK(listGroups(visitor).groups.size() == 2);

	// Nobody's class reads, so only class 0 does; a class that may post hears of its own post.
	acked(ask(admin, news::op::kSetNewsgroup, groupRecord(2, "Staff", "", 0, 0x20000000)));
	r = ask(visitor, op::kPostNewsMessage, proto::buildPostNews(2, "Drop box", "text"));
	CHECK(ownNotice(r, op::kNewsMessagePosted).messageId == 3);
	CHECK(notice(admin, op::kNewsMessagePosted).messageId == 3);
	CHECK(notice(unknown, op::kNewsMessagePosted).messageId == 3);
	quiet(user);
	refused(ask(visitor, op::kDeleteNewsMessage, proto::buildDeleteNewsMessage(2, 3)),
	        err::kDenied);

	r = ask(admin, op::kDeleteNewsMessage, proto::buildDeleteNewsMessage(2, 3));
	CHECK(ownNotice(r, op::kNewsMessageDeleted).count == 1);
	CHECK(notice(unknown, op::kNewsMessageDeleted).messageId == 3);
	quiet(user);
	quiet(visitor);
	CHECK(listMessages(admin, 2).messages.size() == 1);

	// The stock group takes everybody.
	r = ask(visitor, op::kPostNewsMessage, proto::buildPostNews(1, "Open", "to all"));
	CHECK(ownNotice(r, op::kNewsMessagePosted).messageId == 2);
	for (FakeSession *s : {&admin, &user, &unknown})
		CHECK(notice(*s, op::kNewsMessagePosted).messageId == 2);
}

// Text, line breaks and the limits on titles and bodies.

void testText()
{
	const std::string path = folder("text");
	Env env(path);
	CHECK(env.load());
	FakeSession &poster = env.user("poster", {priv::kViewNews, priv::kPostNews});
	poster.record.name = "Jürgen ™";

	const std::string title = "Grüße, ™ 日本語";
	const std::string body = "line one\r\nline two\nline three\rback\\slash \\n literal\ttab\n\n";
	ask(poster, op::kPostNewsMessage, proto::buildPostNews(1, title, body));
	proto::NewsMessage m = readMessage(poster, 1, 2);
	CHECK(m.title == title && m.body == body && m.from == "Jürgen ™");

	const std::string title128(proto::kNewsTitleMax, 'T');
	const std::string body16k(proto::kNewsBodyMax, 'B');
	ask(poster, op::kPostNewsMessage, postPayload(1, title128, body16k));
	m = readMessage(poster, 1, 3);
	CHECK(m.title == title128 && m.body == body16k);
	refused(ask(poster, op::kPostNewsMessage, postPayload(1, title128 + "T", "b")), err::kInvalid);
	refused(ask(poster, op::kPostNewsMessage, postPayload(1, "t", body16k + "B")), err::kInvalid);
	ask(poster, op::kPostNewsMessage, postPayload(1, "", ""));
	m = readMessage(poster, 1, 4);
	CHECK(m.title.empty() && m.body.empty());

	ask(poster, op::kPostNewsMessage, postPayload(1, std::string(128, '\xe9'), "caf\xe9"));
	m = readMessage(poster, 1, 5);
	CHECK(m.title.size() == 254 && m.body == "café");
	CHECK(validUtf8(reinterpret_cast<const std::uint8_t *>(m.title.data()), m.title.size()));
	forget(env.hub);

	Env again(path);
	CHECK(again.load());
	FakeSession &reader = again.user("reader", {priv::kViewNews});
	m = readMessage(reader, 1, 2);
	CHECK(m.title == title && m.body == body && m.from == "Jürgen ™" && m.login == "poster");
	CHECK(readMessage(reader, 1, 3).body == body16k);
	CHECK(readMessage(reader, 1, 5).title.size() == 254);
	const std::string text = readAll(path + "/group-1.txt");
	CHECK(text.find("title=Grüße, ™ 日本語\n") != std::string::npos);
	CHECK(text.find("body=line one\\r\\nline two\\nline three\\rback\\\\slash") != std::string::npos);
	CHECK(text.find("time=2023-11-14 22:13:20\n") != std::string::npos);
}

// The archive size: the oldest messages go.

void testArchive()
{
	const std::string path = folder("archive");
	Env env(path);
	CHECK(env.load());
	FakeSession &admin = env.user("trim", {priv::kViewNews, priv::kPostNews,
	                                       priv::kCreateModifyNewsgroups});
	admin.record.name = "Trimmer";
	acked(ask(admin, news::op::kSetNewsgroup, groupRecord(1, "General News", "", 0xffffffff,
	                                                     0xffffffff, 1)));
	const std::string body(300, 'b');
	proto::NewsMessage probe;
	probe.from = "Trimmer";
	probe.login = "trim";
	probe.title = "t";
	probe.body = body;
	CHECK(news::recordSize(probe) == 344);

	std::uint32_t counts[] = {1, 2, 2, 2};
	for (std::uint32_t i = 0; i < 4; i++) {
		const Result r = ask(admin, op::kPostNewsMessage, proto::buildPostNews(1, "t", body));
		const proto::NewsNotice n = ownNotice(r, op::kNewsMessagePosted);
		CHECK(n.messageId == 2 + i && n.count == counts[i]);
	}
	proto::NewsMessages list = listMessages(admin, 1);
	CHECK(list.messages.size() == 2 && list.messages[0].id == 4 && list.messages[1].id == 5);

	const Result r = ask(admin, op::kPostNewsMessage, proto::buildPostNews(1, "big", std::string(2000, 'x')));
	const proto::NewsNotice n = ownNotice(r, op::kNewsMessagePosted);
	CHECK(n.messageId == 6 && n.count == 1);
	CHECK(listMessages(admin, 1).messages.size() == 1);

	Env again(path);
	CHECK(again.load());
	CHECK(again.store.group(1)->messages.size() == 1);
	CHECK(again.store.group(1)->nextMessage == 7);
	CHECK(again.store.group(1)->archiveKb == 1);
}

// Everything written comes back the same in a second store.

void testReload()
{
	const std::string path = folder("reload");
	Env env(path);
	CHECK(env.load());
	FakeSession &admin = env.user("admin", {priv::kViewNews, priv::kPostNews, priv::kDeleteNews,
	                                        priv::kCreateModifyNewsgroups});
	acked(ask(admin, news::op::kCreateNewsgroup,
	          groupRecord(0, "Second", "with = sign\\ and\nbreak", 0xa0000000, 0x80000000, 77)));
	for (int i = 0; i < 5; i++) {
		env.hub.clock += 61;
		ask(admin, op::kPostNewsMessage, proto::buildPostNews(1 + i % 2, "T" + std::to_string(i), "B"));
	}
	ask(admin, op::kDeleteNewsMessage, proto::buildDeleteNewsMessage(2, 3));
	acked(ask(admin, news::op::kCreateNewsgroup, groupRecord(0, "Third", "")));
	acked(ask(admin, news::op::kDeleteNewsgroup, id4(3)));
	forget(env.hub);

	Env again(path);
	CHECK(again.load());
	CHECK(again.error.empty());
	CHECK(again.store.nextGroup() == env.store.nextGroup() && again.store.nextGroup() == 4);
	const auto &a = env.store.groups();
	const auto &b = again.store.groups();
	CHECK(a.size() == b.size() && a.size() == 2);
	for (std::size_t i = 0; i < a.size(); i++) {
		CHECK(a[i].id == b[i].id && a[i].name == b[i].name);
		CHECK(a[i].description == b[i].description);
		CHECK(a[i].readMask == b[i].readMask && a[i].postMask == b[i].postMask);
		CHECK(a[i].archiveKb == b[i].archiveKb && a[i].extra == b[i].extra);
		CHECK(a[i].newest == b[i].newest && a[i].nextMessage == b[i].nextMessage);
		CHECK(a[i].messages.size() == b[i].messages.size());
		for (std::size_t j = 0; j < a[i].messages.size(); j++) {
			CHECK(sameMessage(a[i].messages[j], b[i].messages[j]));
			CHECK(b[i].messages[j].groupId == b[i].id);
		}
	}
	// The deleted newest message leaves the group's time and its id spent.
	CHECK(b[1].messages.size() == 1 && b[1].nextMessage == 4);
	CHECK(b[1].newest > b[1].messages.back().timestamp);
	FakeSession &again1 = again.user("admin", {priv::kPostNews});
	const Result r = ask(again1, op::kPostNewsMessage, proto::buildPostNews(2, "x", "y"));
	CHECK(ownNotice(r, op::kNewsMessagePosted).messageId == 4);
	const std::string groups = readAll(path + "/groups.txt");
	CHECK(groups.find("name=Second\n") != std::string::npos);
	CHECK(groups.find("description=with = sign\\\\ and\\nbreak\n") != std::string::npos);
	CHECK(groups.find("read=a0000000\n") != std::string::npos);
}

// Damaged files are read as far as they go, and never crash the reader.

std::string goodStore(const std::string &path, std::size_t messages)
{
	removeTree(path);
	Env env(path);
	CHECK(env.load());
	FakeSession &admin = env.user("admin", {priv::kPostNews, priv::kCreateModifyNewsgroups});
	acked(ask(admin, news::op::kCreateNewsgroup, groupRecord(0, "Two", "second group")));
	for (std::size_t i = 0; i < messages; i++)
		ask(admin, op::kPostNewsMessage,
		    proto::buildPostNews(1, "Title " + std::to_string(i), "Body\nof " + std::to_string(i)));
	return readAll(path + "/group-1.txt");
}

void testDamage()
{
	const std::string path = folder("damage");
	const std::string messages = goodStore(path, 6);
	const std::string groups = readAll(path + "/groups.txt");
	Env whole(path);
	CHECK(whole.load());
	const std::vector<proto::NewsMessage> original = whole.store.group(1)->messages;
	CHECK(original.size() == 6);

	for (std::size_t len = 0; len <= messages.size(); len++) {
		writeAll(path + "/group-1.txt", messages.substr(0, len));
		Env env(path);
		const bool ok = env.load();
		CHECK(ok == (len == messages.size()));
		CHECK(ok || !env.error.empty());
		const NewsStore::Group *g = env.store.group(1);
		CHECK(g && g->messages.size() <= original.size());
		for (std::size_t i = 0; i < g->messages.size(); i++)
			CHECK(sameMessage(g->messages[i], original[i]));
		CHECK(g->nextMessage >= 2);
		CHECK(env.store.group(2) && env.store.group(2)->name == "Two");
	}
	writeAll(path + "/group-1.txt", messages);

	for (std::size_t len = 0; len < groups.size(); len++) {
		writeAll(path + "/groups.txt", groups.substr(0, len));
		Env env(path);
		CHECK(!env.load());
		CHECK(!env.error.empty());
		for (const NewsStore::Group &g : env.store.groups())
			CHECK((g.id == 1 && g.name == "General News") || (g.id == 2 && g.name == "Two"));
	}
	writeAll(path + "/groups.txt", groups);

	// Garbage lines among good ones.
	std::string spoilt = messages;
	spoilt.insert(spoilt.find("[message]"), "this is not a line\n\x01\x02\xff\n[group]\n");
	spoilt.insert(spoilt.rfind("[message]"), "id=zz\nnot-a-key=ignored\n");
	spoilt += "trailing words\n";
	writeAll(path + "/group-1.txt", spoilt);
	std::string spoiltGroups = groups;
	spoiltGroups.insert(spoiltGroups.find("[group]"), "garbage\n");
	spoiltGroups += "[group]\nid=nonsense\n";
	writeAll(path + "/groups.txt", spoiltGroups);
	{
		Env env(path);
		CHECK(!env.load());
		CHECK(env.error.find("line") != std::string::npos);
		CHECK(env.error.find("group-1.txt") != std::string::npos);
		CHECK(env.error.find("groups.txt") != std::string::npos);
		CHECK(env.store.groups().size() == 2);
		const NewsStore::Group *g = env.store.group(1);
		CHECK(g->messages.size() == original.size() - 1);
		CHECK(sameMessage(g->messages[0], original[0]));

		// What could be read can be changed, and is then written clean.
		FakeSession &poster = env.user("poster", {priv::kPostNews});
		const Result r = ask(poster, op::kPostNewsMessage, proto::buildPostNews(1, "a", "b"));
		CHECK(ownNotice(r, op::kNewsMessagePosted).messageId == 8);
		Env clean(path);
		CHECK(!clean.load());
		CHECK(clean.error.find("group-1.txt") == std::string::npos);
		CHECK(clean.store.group(1)->messages.back().id == 8);
	}

	// Values that do not parse.
	std::string bad = messages;
	bad.replace(bad.find("time="), 5, "time=yesterday\nx=");
	bad.replace(bad.find("next-message="), 13, "next-message=-1\nx=");
	const std::size_t secondId = bad.find("id=", bad.find("id=") + 1);
	bad.replace(secondId, 4, "id=2");
	writeAll(path + "/group-1.txt", bad);
	std::string badGroups = groups;
	badGroups.replace(badGroups.find("read="), 5, "read=xyz\nx=");
	badGroups.replace(badGroups.find("extra="), 6, "extra=01\nx=");
	writeAll(path + "/groups.txt", badGroups);
	{
		Env env(path);
		CHECK(!env.load());
		const NewsStore::Group *g = env.store.group(1);
		CHECK(g && g->readMask == 0);
		CHECK(g->messages.size() == original.size() - 1);
		CHECK(g->messages[0].timestamp == 0 && g->messages[0].title == original[0].title);
		CHECK(g->nextMessage == 8);
	}

	// Noise.
	std::uint32_t seed = 12345;
	for (int round = 0; round < 40; round++) {
		std::string noise;
		const std::size_t size = 1 + round * 97;
		for (std::size_t i = 0; i < size; i++) {
			seed = seed * 1103515245 + 12345;
			const char pick[] = "id=\n[message][group][end]#\\nbody=time=next-message=1x\xc3\xff\r";
			noise += (seed >> 16) % 3 ? pick[(seed >> 8) % (sizeof pick - 1)]
			                          : static_cast<char>(seed >> 24);
		}
		writeAll(path + (round % 2 ? "/group-1.txt" : "/groups.txt"), noise);
		Env env(path);
		env.load();
		FakeSession &s = env.user("s", {priv::kViewNews});
		listGroups(s);
		for (const NewsStore::Group &g : env.store.groups())
			listMessages(s, g.id);
	}

	// Files that cannot be read at all: everything is read-only then.
	goodStore(path, 1);
	CHECK(rename((path + "/group-1.txt").c_str(), (path + "/moved").c_str()) == 0);
	CHECK(mkdir((path + "/group-1.txt").c_str(), 0700) == 0);
	{
		Env env(path);
		CHECK(!env.load());
		CHECK(env.error.find("cannot read") != std::string::npos);
		FakeSession &admin = env.user("admin", {priv::kViewNews, priv::kPostNews,
		                                        priv::kCreateModifyNewsgroups});
		refused(ask(admin, op::kPostNewsMessage, proto::buildPostNews(2, "x", "y")),
		        NewsStore::kStoreFailed);
		refused(ask(admin, news::op::kCreateNewsgroup, groupRecord(0, "x", "")),
		        NewsStore::kStoreFailed);
		CHECK(listGroups(admin).groups.size() == 2);
		CHECK(!env.hub.lines.empty());
	}
	removeTree(path + "/group-1.txt");
	writeAll(path + "/groups.txt", std::string(9 << 20, '#'));
	{
		Env env(path);
		CHECK(!env.load());
		CHECK(env.error.find("too large") != std::string::npos);
		CHECK(env.store.groups().size() == 1);
	}
}

// A store that cannot be written refuses the change and stays as it was.

void testUnwritable()
{
	const std::string path = folder("unwritable");
	goodStore(path, 2);
	Env env(path);
	CHECK(env.load());
	FakeSession &admin = env.user("admin", {priv::kViewNews, priv::kPostNews, priv::kDeleteNews,
	                                        priv::kCreateModifyNewsgroups});
	FakeSession &watcher = env.user("watcher", {priv::kViewNews});
	const std::string groupsBefore = readAll(path + "/groups.txt");
	const std::string messagesBefore = readAll(path + "/group-1.txt");

	CHECK(mkdir((path + "/groups.txt.new").c_str(), 0700) == 0);
	CHECK(mkdir((path + "/group-1.txt.new").c_str(), 0700) == 0);
	const std::uint32_t next = env.store.nextGroup();
	refused(ask(admin, news::op::kCreateNewsgroup, groupRecord(0, "New", "")),
	        NewsStore::kStoreFailed);
	refused(ask(admin, news::op::kSetNewsgroup, groupRecord(2, "Renamed", "")),
	        NewsStore::kStoreFailed);
	refused(ask(admin, news::op::kDeleteNewsgroup, id4(2)), NewsStore::kStoreFailed);
	refused(ask(admin, op::kPostNewsMessage, proto::buildPostNews(1, "x", "y")),
	        NewsStore::kStoreFailed);
	refused(ask(admin, op::kDeleteNewsMessage, proto::buildDeleteNewsMessage(1, 3)),
	        NewsStore::kStoreFailed);
	quiet(watcher);
	CHECK(env.hub.lines.back().find("cannot write") != std::string::npos);
	CHECK(env.store.nextGroup() == next);
	CHECK(listGroups(watcher).groups.size() == 2);
	CHECK(groupInfo(watcher, 2)->name == "Two");
	CHECK(listMessages(watcher, 1).messages.size() == 2);
	CHECK(env.store.group(1)->nextMessage == 4);
	CHECK(readAll(path + "/groups.txt") == groupsBefore);
	CHECK(readAll(path + "/group-1.txt") == messagesBefore);

	rmdir((path + "/groups.txt.new").c_str());
	rmdir((path + "/group-1.txt.new").c_str());
	acked(ask(admin, news::op::kCreateNewsgroup, groupRecord(0, "New", "")));
	CHECK(listGroups(watcher).groups.back().id == next);
	const Result r = ask(admin, op::kPostNewsMessage, proto::buildPostNews(1, "x", "y"));
	CHECK(ownNotice(r, op::kNewsMessagePosted).messageId == 4);
	forget(env.hub);

	if (geteuid() != 0) {
		CHECK(chmod(path.c_str(), 0500) == 0);
		refused(ask(admin, op::kPostNewsMessage, proto::buildPostNews(1, "x", "y")),
		        NewsStore::kStoreFailed);
		CHECK(chmod(path.c_str(), 0700) == 0);
	}

	// A store whose folder cannot be made.
	writeAll(folder("plain"), "a file\n");
	Env blocked(folder("plain/news"));
	CHECK(!blocked.load());
	FakeSession &poster = blocked.user("poster", {priv::kViewNews, priv::kPostNews,
	                                              priv::kCreateModifyNewsgroups});
	refused(ask(poster, op::kPostNewsMessage, proto::buildPostNews(1, "x", "y")),
	        NewsStore::kStoreFailed);
	CHECK(listGroups(poster).groups.size() == 1);

	// A fresh store in a folder that cannot be made: the first change fails.
	Env fresh(folder("plain2/sub/news"));
	CHECK(fresh.load());
	writeAll(folder("plain2"), "a file\n");
	FakeSession &creator = fresh.user("creator", {priv::kCreateModifyNewsgroups});
	refused(ask(creator, news::op::kCreateNewsgroup, groupRecord(0, "x", "")),
	        NewsStore::kStoreFailed);
	CHECK(fresh.store.groups().size() == 1);

	// A store nobody has read.
	Env unread(folder("unread"));
	FakeSession &early = unread.user("early", {priv::kViewNews, priv::kPostNews,
	                                          priv::kCreateModifyNewsgroups});
	refused(ask(early, news::op::kCreateNewsgroup, groupRecord(0, "x", "")),
	        NewsStore::kStoreFailed);
	refused(ask(early, op::kPostNewsMessage, proto::buildPostNews(1, "x", "y")), err::kNoSuch);
	CHECK(listGroups(early).groups.empty());
	CHECK(!exists(folder("unread")));
}

// Payloads cut short or malformed, for every request that has one.

void testMalformed()
{
	Env env(folder("malformed"));
	CHECK(env.load());
	FakeSession &admin = env.user("admin", {priv::kViewNews, priv::kPostNews, priv::kDeleteNews,
	                                        priv::kCreateModifyNewsgroups});
	const Bytes record = groupRecord(1, "Name", "Description");
	for (std::size_t n = 0; n < record.size(); n++) {
		const Bytes cut(record.begin(), record.begin() + static_cast<std::ptrdiff_t>(n));
		refused(ask(admin, news::op::kCreateNewsgroup, cut), err::kInvalid);
		refused(ask(admin, news::op::kSetNewsgroup, cut), err::kInvalid);
	}
	Bytes overrun = record;
	overrun[0x3d] = 0xff;
	refused(ask(admin, news::op::kSetNewsgroup, overrun), err::kInvalid);
	for (std::size_t n = 0; n < 4; n++) {
		const Bytes cut(n, 0);
		refused(ask(admin, news::op::kDeleteNewsgroup, cut), err::kInvalid);
		refused(ask(admin, news::op::kGetNewsgroup, cut), err::kInvalid);
		refused(ask(admin, op::kGetNewsMessages, cut), err::kInvalid);
	}
	for (std::size_t n = 0; n < 8; n++) {
		const Bytes cut(n, 0);
		refused(ask(admin, op::kGetNewsMessage, cut), err::kInvalid);
		refused(ask(admin, op::kDeleteNewsMessage, cut), err::kInvalid);
	}
	const Bytes post = proto::buildPostNews(1, "Title", "Body");
	for (std::size_t n = 0; n < post.size(); n++)
		refused(ask(admin, op::kPostNewsMessage,
		            Bytes(post.begin(), post.begin() + static_cast<std::ptrdiff_t>(n))),
		        err::kInvalid);
	Bytes lying = post;
	storeBe16(lying.data() + 0x0c, 0xffff);
	refused(ask(admin, op::kPostNewsMessage, lying), err::kInvalid);
	lying = post;
	lying[0x0e] = 0xff;
	refused(ask(admin, op::kPostNewsMessage, lying), err::kInvalid);
	Bytes longer = post;
	longer.push_back(0);
	CHECK(ownNotice(ask(admin, op::kPostNewsMessage, longer), op::kNewsMessagePosted).messageId == 2);
	CHECK(listGroups(admin).groups.size() == 1);
	CHECK(readMessage(admin, 1, 2).title == "Title");
	Bytes longId = proto::buildGetNewsMessage(1, 2);
	longId.push_back(9);
	CHECK(readMessage(admin, 1, 2).body == "Body");
	CHECK(ask(admin, op::kGetNewsMessage, longId).answer.kind == Sent::Reply);
}

} // namespace

int main()
{
	const char *tmp = std::getenv("TMPDIR");
	std::string base = (tmp && *tmp ? std::string(tmp) : std::string("/tmp")) + "/kdx-srv-news-XXXXXX";
	std::vector<char> name(base.begin(), base.end());
	name.push_back('\0');
	CHECK(mkdtemp(name.data()) != nullptr);
	scratch = name.data();

	testWire();
	testFresh();
	testMessages();
	testGroups();
	testMasks();
	testText();
	testArchive();
	testReload();
	testDamage();
	testUnwritable();
	testMalformed();

	removeTree(scratch);
	CHECK(!exists(scratch));
	std::printf("srv_news: all tests passed\n");
	return 0;
}
