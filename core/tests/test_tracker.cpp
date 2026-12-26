#include "tracker.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

using namespace kdx;
using namespace kdx::proto;

#define CHECK(cond)                                                              \
	do {                                                                     \
		if (!(cond)) {                                                   \
			std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
			std::exit(1);                                            \
		}                                                                \
	} while (0)

namespace {

Bytes groupRecord(std::uint16_t servers, const std::string &name, const std::string &description)
{
	Writer w(0x08);
	w.setU16(0x00, servers);
	w.setU8(0x06, static_cast<std::uint8_t>(name.size()));
	w.setU8(0x07, static_cast<std::uint8_t>(description.size()));
	w.str(name);
	w.str(description);
	w.zeros(round4(w.size()) - w.size());
	return w.take();
}

Bytes serverRecord(const std::string &name, const std::string &description, bool pad = true)
{
	Writer w(0x22);
	w.setU64(0x00, unixSecondsToKdx(1234567890));
	w.setU16(0x10, 7);
	w.setU8(0x19, static_cast<std::uint8_t>(name.size()));
	w.setU8(0x1a, static_cast<std::uint8_t>(description.size()));
	w.setU32(0x1c, 0x7f000001);
	w.setU16(0x20, 10700);
	w.str(name);
	w.str(description);
	if (pad)
		w.zeros(round4(w.size()) - w.size());
	return w.take();
}

Bytes counted(std::uint32_t count, const Bytes &records)
{
	Writer w;
	w.u32(count);
	w.raw(records);
	return w.take();
}

Bytes concat(Bytes a, const Bytes &b)
{
	a.insert(a.end(), b.begin(), b.end());
	return a;
}

void requests()
{
	// What the original client sends for "General": no padding.
	const Bytes general = buildGetTrackerServers("General");
	const std::uint8_t want[] = {0, 0, 7, 0, 'G', 'e', 'n', 'e', 'r', 'a', 'l'};
	CHECK(general == Bytes(want, want + sizeof want));
	CHECK(buildGetTrackerServers("") == Bytes(4, 0));
	const Bytes capped = buildGetTrackerServers(std::string(300, 'g'));
	CHECK(capped.size() == 4 + kTrackerNameMax && capped[2] == kTrackerNameMax);
}

void groups()
{
	Bytes records;
	for (const char *name : {"Business", "Chat", "Education"})
		records = concat(records, groupRecord(name[0] == 'C' ? 7 : 0, name, ""));
	records = concat(records, groupRecord(300, "Caf\xc3\xa9", "with a description"));
	auto list = parseTrackerGroups(counted(4, records));
	CHECK(list.clean && list.declared == 4 && list.items.size() == 4);
	CHECK(list.items[0].name == "Business" && list.items[0].servers == 0);
	CHECK(list.items[1].name == "Chat" && list.items[1].servers == 7);
	CHECK(list.items[3].name == "Caf\xc3\xa9" && list.items[3].servers == 300 &&
	      list.items[3].description == "with a description");

	list = parseTrackerGroups(counted(0, Bytes()));
	CHECK(list.clean && list.items.empty());
	CHECK(!parseTrackerGroups(Bytes()).clean);
	list = parseTrackerGroups(counted(0xffffffff, records));
	CHECK(!list.clean && list.items.size() == 4);

	// A name longer than what is left.
	Bytes lying = groupRecord(1, "ab", "");
	lying[0x06] = 200;
	list = parseTrackerGroups(counted(2, concat(groupRecord(1, "ok", ""), lying)));
	CHECK(!list.clean && list.items.size() == 1 && list.items[0].name == "ok");

	const Bytes whole = counted(4, records);
	for (std::size_t n = 0; n + 4 <= whole.size(); n++)
		CHECK(!parseTrackerGroups(View(whole.data(), n)).clean);
}

void servers()
{
	auto list = parseTrackerServers(Bytes());
	CHECK(list.clean && list.items.empty() && list.declared == 0);

	const Bytes one = serverRecord("Recovery Test Server", "a description of 31 characters.");
	CHECK(one.size() == 88);
	list = parseTrackerServers(counted(1, one));
	CHECK(list.clean && list.items.size() == 1);
	const TrackerServerRecord &s = list.items[0];
	CHECK(s.name == "Recovery Test Server" && s.description == "a description of 31 characters.");
	CHECK(s.address == 0x7f000001 && s.port == 10700 && s.users == 7);
	CHECK(kdxToUnixSeconds(s.registered) == 1234567890);

	const Bytes two = concat(one, serverRecord("b", ""));
	list = parseTrackerServers(counted(2, two));
	CHECK(list.clean && list.items.size() == 2 && list.items[1].name == "b");
	// The last record without its padding is still read.
	list = parseTrackerServers(counted(2, concat(one, serverRecord("b", "", false))));
	CHECK(!list.clean && list.items.size() == 2 && list.items[1].name == "b");
	list = parseTrackerServers(counted(3, two));
	CHECK(!list.clean && list.items.size() == 2);
	list = parseTrackerServers(counted(2, concat(two, Bytes(5, 0))));
	CHECK(!list.clean && list.items.size() == 2);

	Bytes lying = serverRecord("x", "");
	lying[0x1a] = 255;
	list = parseTrackerServers(counted(1, lying));
	CHECK(!list.clean && list.items.empty());

	const Bytes whole = counted(1, one);
	for (std::size_t n = 1; n < whole.size(); n++)
		CHECK(!parseTrackerServers(View(whole.data(), n)).clean);
	CHECK(!parseTrackerServers(Bytes(3, 0)).clean);
}

} // namespace

int main()
{
	requests();
	groups();
	servers();
	return 0;
}
