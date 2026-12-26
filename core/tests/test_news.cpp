#include "news.hpp"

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

std::uint64_t num(const std::string &s)
{
	char *end = nullptr;
	const unsigned long long v = std::strtoull(s.c_str(), &end, 10);
	CHECK(!s.empty() && end && *end == '\0');
	return v;
}

Bytes concat(Bytes a, const Bytes &b)
{
	a.insert(a.end(), b.begin(), b.end());
	return a;
}

Bytes group(std::uint32_t id, std::uint16_t messages, const std::string &name,
            const std::string &description, std::uint64_t timestamp = 0)
{
	Writer w(0x18);
	w.setU64(0x00, timestamp);
	w.setU32(0x08, id);
	w.setU16(0x10, messages);
	w.setU8(0x16, static_cast<std::uint8_t>(name.size()));
	w.setU8(0x17, static_cast<std::uint8_t>(description.size()));
	w.str(name);
	w.str(description);
	while (w.size() % 4)
		w.u8(0);
	return w.take();
}

Bytes groupList(std::uint32_t count, const std::vector<Bytes> &records)
{
	Writer w;
	w.u32(count);
	for (const Bytes &r : records)
		w.raw(r);
	return w.take();
}

Bytes message(std::uint32_t groupId, std::uint32_t id, const std::string &from,
              const std::string &login, const std::string &title, const std::string &body,
              std::uint8_t pad = 0)
{
	Writer w(0x20);
	w.setU32(0x08, groupId);
	w.setU32(0x0c, id);
	w.setU16(0x18, static_cast<std::uint16_t>(body.size()));
	w.setU8(0x1c, static_cast<std::uint8_t>(from.size()));
	w.setU8(0x1d, static_cast<std::uint8_t>(login.size()));
	w.setU8(0x1e, static_cast<std::uint8_t>(title.size()));
	w.str(from);
	w.str(login);
	w.str(title);
	w.str(body);
	while (w.size() % 4)
		w.u8(pad);
	return w.take();
}

Bytes messageList(std::uint32_t groupId, std::uint32_t count, const std::vector<Bytes> &records)
{
	Writer w(0x10);
	w.setU32(0x00, groupId);
	w.setU32(0x04, 7);
	w.setU32(0x0c, count);
	for (const Bytes &r : records)
		w.raw(r);
	return w.take();
}

bool sameMessage(const NewsMessage &a, const NewsMessage &b)
{
	return a.id == b.id && a.groupId == b.groupId && a.timestamp == b.timestamp &&
	       a.from == b.from && a.login == b.login && a.title == b.title && a.body == b.body;
}

void noticeVectors()
{
	for (const Fields &f : of("newsnotice")) {
		at(f);
		const Bytes want = unhex(field(f, 4));
		const auto n = parseNewsNotice(want);
		CHECK(n);
		CHECK(n->groupId == num(field(f, 1)));
		CHECK(n->messageId == num(field(f, 2)));
		CHECK(n->count == num(field(f, 3)));
	}
	at("notices");
	const auto vendor = parseNewsNotice(unhex("000000050000000400000003"));
	CHECK(vendor && vendor->groupId == 5 && vendor->messageId == 4 && vendor->count == 3);
	const auto words = parseNewsNotice(unhex("0102030405060708090a0b0c"));
	CHECK(words && words->groupId == 0x01020304 && words->messageId == 0x05060708 &&
	      words->count == 0x090a0b0c);
	for (std::size_t n = 0; n < 52; n++)
		if (n != 12)
			CHECK(!parseNewsNotice(Bytes(n, 0)));
	CHECK(parseNewsNotice(Bytes(12, 0)));
}

void recordVectors()
{
	for (const Fields &f : of("newsrecord")) {
		at(f);
		NewsMessage want;
		want.groupId = static_cast<std::uint32_t>(num(field(f, 1)));
		want.id = static_cast<std::uint32_t>(num(field(f, 2)));
		want.timestamp = num(field(f, 3));
		want.from = text(field(f, 4));
		want.login = text(field(f, 5));
		want.title = text(field(f, 6));
		want.body = text(field(f, 7));
		const Bytes record = unhex(field(f, 8));
		CHECK(record.size() % 4 == 0);

		const auto one = parseNewsMessage(record);
		CHECK(one && sameMessage(*one, want));

		const Bytes framed = messageList(want.groupId, 1, {record});
		const NewsMessages list = parseNewsMessages(framed);
		CHECK(list.clean && list.groupId == want.groupId);
		CHECK(list.messages.size() == 1 && sameMessage(list.messages[0], want));
		CHECK(!parseNewsMessage(framed));

		CHECK(!parseNewsMessage(concat(record, Bytes(4, 0))));
		const std::size_t declared = 0x20 + want.from.size() + want.login.size() +
		                             want.title.size() + want.body.size();
		for (std::size_t n = 0; n < declared; n++)
			CHECK(!parseNewsMessage(View(record.data(), n)));
		CHECK(parseNewsMessage(View(record.data(), declared)));
	}
}

void groupLists()
{
	at("groupLists");
	const Bytes payload =
	    groupList(2, {group(1, 74, "General News", "Yeah...", 0x3a272a91f92),
	                  group(2, 16, "Related Servers/Sites", "Post servers.")});
	CHECK(payload.size() == 4 + 44 + 60);
	NewsgroupList list = parseNewsgroupList(payload);
	CHECK(list.clean && list.groups.size() == 2);
	CHECK(list.groups[0].id == 1 && list.groups[0].messages == 74);
	CHECK(list.groups[0].timestamp == 0x3a272a91f92);
	CHECK(list.groups[0].name == "General News" && list.groups[0].description == "Yeah...");
	CHECK(list.groups[1].id == 2 && list.groups[1].messages == 16);
	CHECK(list.groups[1].name == "Related Servers/Sites");
	CHECK(list.groups[1].description == "Post servers.");

	list = parseNewsgroupList(groupList(1, {group(9, 1, "\xe9t\xe9", "")}));
	CHECK(list.clean && list.groups[0].name == "\xc3\xa9t\xc3\xa9");

	list = parseNewsgroupList(groupList(0xffffffff, {group(1, 1, "General News", "")}));
	CHECK(list.groups.size() == 1 && !list.clean);
	list = parseNewsgroupList(groupList(1, {group(1, 1, "One", ""), group(2, 1, "Two", "")}));
	CHECK(list.groups.size() == 1 && !list.clean);
	list = parseNewsgroupList(groupList(3, {group(1, 1, "One", ""), group(2, 1, "Two", "")}));
	CHECK(list.groups.size() == 2 && !list.clean);

	Bytes overrun = groupList(1, {group(1, 1, "Name", "")});
	overrun[4 + 0x16] = 200;
	list = parseNewsgroupList(overrun);
	CHECK(list.groups.empty() && !list.clean);

	for (std::size_t n = 0; n < 4; n++)
		CHECK(!parseNewsgroupList(Bytes(n, 0)).clean);
	list = parseNewsgroupList(Bytes(4, 0));
	CHECK(list.clean && list.groups.empty());
	for (std::size_t n = 4; n < payload.size(); n++)
		CHECK(!parseNewsgroupList(View(payload.data(), n)).clean);
}

void messageLists()
{
	at("messageLists");
	const std::string longBody(300, 'z');
	Bytes payload = messageList(9, 2,
	                            {message(9, 1, "probe", "admin", "long", longBody, 0x72),
	                             message(9, 2, "probe", "admin", "after", "short", 0xbb)});
	NewsMessages list = parseNewsMessages(payload);
	CHECK(list.clean && list.groupId == 9 && list.messages.size() == 2);
	CHECK(list.messages[0].body == longBody && list.messages[0].title == "long");
	CHECK(list.messages[1].title == "after" && list.messages[1].body == "short");
	CHECK(list.messages[1].id == 2 && list.messages[1].groupId == 9);
	CHECK(list.messages[0].from == "probe" && list.messages[0].login == "admin");

	payload = messageList(1, 1, {message(1, 1, "KDX", "KDX", "Welcome", "hello")});
	list = parseNewsMessages(payload);
	CHECK(list.clean && list.messages.size() == 1 && list.messages[0].id == 1);
	CHECK(list.messages[0].title == "Welcome");
	CHECK(!parseNewsMessage(payload));
	const auto bare = parseNewsMessage(View(payload.data() + 0x10, payload.size() - 0x10));
	CHECK(bare && sameMessage(*bare, list.messages[0]));

	list = parseNewsMessages(messageList(1, 0xffffffff, {}));
	CHECK(list.messages.empty() && !list.clean);
	list = parseNewsMessages(messageList(1, 0xffffffff, {message(1, 1, "a", "b", "c", "d")}));
	CHECK(list.messages.size() == 1 && !list.clean);
	list = parseNewsMessages(messageList(
	    1, 1, {message(1, 1, "a", "b", "c", "d"), message(1, 2, "a", "b", "c", "e")}));
	CHECK(list.messages.size() == 1 && !list.clean);

	Bytes rec = message(1, 1, "a", "b", "c", "d");
	storeBe16(rec.data() + 0x18, 60000);
	payload = messageList(1, 1, {rec});
	list = parseNewsMessages(payload);
	CHECK(list.messages.empty() && !list.clean);
	CHECK(!parseNewsMessage(payload));
	CHECK(!parseNewsMessage(rec));

	for (std::size_t n = 0; n < 16; n++)
		CHECK(!parseNewsMessages(Bytes(n, 0)).clean);
	list = parseNewsMessages(Bytes(16, 0));
	CHECK(list.clean && list.messages.empty());
	CHECK(!parseNewsMessage(Bytes(0x1f, 0)));
	CHECK(parseNewsMessage(Bytes(0x20, 0)));

	rec.assign(0x20, 0);
	storeBe16(rec.data() + 0x18, 1);
	rec[0x1c] = 1;
	rec.push_back(0xe9);
	rec.push_back(0xe9);
	rec.resize(0x24, 0);
	list = parseNewsMessages(messageList(1, 1, {rec}));
	CHECK(list.clean && list.messages.size() == 1);
	CHECK(list.messages[0].from == "\xc3\xa9" && list.messages[0].body == "\xc3\xa9");
}

void vendorRecords()
{
	at("vendorRecords");
	const Bytes vendor610 = unhex("000003a27be29845"
	                              "00000002"
	                              "00000006"
	                              "0000000000000000"
	                              "000d"
	                              "0000"
	                              "08"
	                              "05"
	                              "10"
	                              "00"
	                              "70726f6265363130"
	                              "61646d696e"
	                              "70726f6265363130207375626a656374"
	                              "70726f626536313020626f6479"
	                              "0000");
	CHECK(vendor610.size() == 76);
	const auto got = parseNewsMessage(vendor610);
	CHECK(got && got->groupId == 2 && got->id == 6);
	CHECK(got->timestamp == 0x000003a27be29845);
	CHECK(got->from == "probe610" && got->login == "admin");
	CHECK(got->title == "probe610 subject" && got->body == "probe610 body");
	CHECK(!parseNewsMessage(messageList(2, 1, {vendor610})));

	const Bytes vendor608 = unhex("000003a27bd82e8a"
	                              "00000002"
	                              "00000002"
	                              "0000000000000000"
	                              "002c"
	                              "0000"
	                              "06"
	                              "05"
	                              "07"
	                              "00"
	                              "736565646572"
	                              "61646d696e"
	                              "57656c636f6d65"
	                              "5468697320626f61726420697320776174636865642062792074776f2076"
	                              "656e646f7220636c69656e74732e"
	                              "7220");
	CHECK(vendor608.size() == 96);
	const NewsMessages list = parseNewsMessages(messageList(2, 2, {vendor608, vendor610}));
	CHECK(list.clean && list.groupId == 2 && list.messages.size() == 2);
	CHECK(list.messages[0].groupId == 2 && list.messages[0].id == 2);
	CHECK(list.messages[0].from == "seeder" && list.messages[0].title == "Welcome");
	CHECK(list.messages[0].body == "This board is watched by two vendor clients.");
	CHECK(sameMessage(list.messages[1], *got));
}

void requests()
{
	at("requests");
	CHECK(buildGetNewsMessages(3) == unhex("00000003"));
	CHECK(buildGetNewsMessage(1, 2) == unhex("0000000100000002"));
	CHECK(buildDeleteNewsMessage(1, 2) == unhex("0000000100000002"));
	CHECK(buildGetNewsMessage(0xfffffffe, 0x01020304) == unhex("fffffffe01020304"));

	const Bytes post = buildPostNews(1, "Alpha One", "BODY text alpha one");
	CHECK(post == unhex("00000001"
	                    "0000000000000000"
	                    "0013"
	                    "09"
	                    "00"
	                    "416c706861204f6e65"
	                    "424f4459207465787420616c706861206f6e65"));
	CHECK(buildPostNews(1, "T", "body").size() == 0x10 + 1 + 4);
	CHECK(buildPostNews(7, "", "").size() == 0x10);

	const std::string longTitle(300, 't');
	const std::string longBody(kNewsBodyMax + 10, 'b');
	const Bytes capped = buildPostNews(1, longTitle, longBody);
	CHECK(capped[0x0e] == kNewsTitleMax && loadBe16(capped.data() + 0x0c) == kNewsBodyMax);
	CHECK(capped.size() == 0x10 + kNewsTitleMax + kNewsBodyMax);
	CHECK(capped == buildPostNews(1, longTitle.substr(0, kNewsTitleMax),
	                              longBody.substr(0, kNewsBodyMax)));
}

} // namespace

int main()
{
	noticeVectors();
	recordVectors();
	groupLists();
	messageLists();
	vendorRecords();
	requests();
	return 0;
}
