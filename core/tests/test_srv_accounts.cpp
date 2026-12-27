#include "check.hpp"
#include "fake_hub.hpp"
#include "server/accounts.hpp"
#include "server/accounts_wire.hpp"
#include "server/handlers.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

using namespace kdx;
using namespace kdx::srv;
using kdxtest::FakeHub;
using kdxtest::FakeSession;
using kdxtest::Sent;

namespace {

std::string gScratch;

const Privilege kNamed[] = {
    priv::kProtectedAccount, priv::kColorOverridesClass, priv::kLogin,
    priv::kDownload, priv::kUpload, priv::kEmptyTrash, priv::kCreateAliases,
    priv::kMove, priv::kRename, priv::kDelete, priv::kFolderAccess, priv::kJoinChat,
    priv::kSendChat, priv::kSendMessages, priv::kCreatePrivateChat, priv::kSetChatTopic,
    priv::kJoinChatOnConnect, priv::kGetUserInfo, priv::kDisconnectUsers,
    priv::kCannotBeDisconnected, priv::kViewAccounts, priv::kCreateAccounts,
    priv::kModifyAccounts, priv::kChangeOwnPassword, priv::kUseAnyName,
    priv::kModifyServerSettings, priv::kDontShowGreeting, priv::kViewServerHistory,
    priv::kShutdownServer, priv::kDisableEncryption, priv::kViewDisplay,
    priv::kControlDisplay, priv::kViewNews, priv::kPostNews, priv::kDeleteNews,
    priv::kViewClassList, priv::kViewProcesses, priv::kTerminateProcesses,
    priv::kLaunchPrograms, priv::kLockedAccount};

bool samePrivilege(Privilege a, Privilege b)
{
	return a.byte == b.byte && a.mask == b.mask;
}

std::string readFile(const std::string &path)
{
	std::ifstream in(path, std::ios::binary);
	std::ostringstream out;
	out << in.rdbuf();
	return out.str();
}

void writeFile(const std::string &path, const std::string &text)
{
	std::ofstream out(path, std::ios::binary | std::ios::trunc);
	out << text;
	out.close();
	CHECK(!out.fail());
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
			while (dirent *e = readdir(d)) {
				const std::string name = e->d_name;
				if (name != "." && name != "..")
					removeTree(path + "/" + name);
			}
			closedir(d);
		}
		rmdir(path.c_str());
	} else {
		unlink(path.c_str());
	}
}

bool contains(const std::string &text, const std::string &part)
{
	return text.find(part) != std::string::npos;
}

Bytes unhex(const std::string &s)
{
	Bytes out;
	if (s == "-")
		return out;
	for (std::size_t i = 0; i + 1 < s.size(); i += 2)
		out.push_back(static_cast<std::uint8_t>(std::strtoul(s.substr(i, 2).c_str(), nullptr, 16)));
	return out;
}

std::string text(const std::string &hexField)
{
	const Bytes b = unhex(hexField);
	return std::string(b.begin(), b.end());
}

template <std::size_t N> std::array<std::uint8_t, N> fixed(const std::string &hexField)
{
	const Bytes b = unhex(hexField);
	CHECK(b.size() == N);
	std::array<std::uint8_t, N> out{};
	std::copy(b.begin(), b.end(), out.begin());
	return out;
}

std::uint64_t number(const std::string &s)
{
	return std::strtoull(s.c_str(), nullptr, 10);
}

std::vector<std::vector<std::string>> rows(const std::string &kind)
{
	std::ifstream in(std::string(KDX_TEST_DATA) + "/srv-accounts-vectors.txt");
	CHECK(in.good());
	std::vector<std::vector<std::string>> out;
	std::string line;
	while (std::getline(in, line)) {
		if (line.empty() || line[0] == '#')
			continue;
		std::istringstream fields(line);
		std::vector<std::string> row;
		std::string f;
		while (fields >> f)
			row.push_back(f);
		if (!row.empty() && row[0] == kind)
			out.push_back(row);
	}
	CHECK(!out.empty());
	return out;
}

Bytes bytesOf(const std::string &s)
{
	return Bytes(s.begin(), s.end());
}

Bytes keyBytes(const MasterKey &key)
{
	return Bytes(key.begin(), key.end());
}

MasterKey maskedKey()
{
	MasterKey k{};
	k[0] = 1;
	return k;
}

bool sameCode(ErrorCode a, ErrorCode b)
{
	return a.major == b.major && a.minor == b.minor;
}

std::vector<Sent> ask(FakeSession &s, std::uint32_t type, const Bytes &payload = Bytes())
{
	s.take();
	CHECK(kdxtest::request(handleAccounts, s, type, payload));
	return s.take();
}

bool refused(const std::vector<Sent> &out, ErrorCode code)
{
	return out.size() == 1 && out[0].kind == Sent::Refused && sameCode(out[0].code, code);
}

bool done(const std::vector<Sent> &out)
{
	return out.size() == 1 && out[0].kind == Sent::Done;
}

Bytes replied(const std::vector<Sent> &out, std::uint32_t type)
{
	CHECK(out.size() == 1);
	CHECK(out[0].kind == Sent::Reply);
	CHECK(out[0].type == type);
	return out[0].payload;
}

bool deleted(const std::vector<Sent> &out, const std::string &login)
{
	return out.size() == 2 && out[0].kind == Sent::Push && out[0].type == acct::kDeleted &&
	       out[0].payload == bytesOf(login) && out[1].kind == Sent::Unanswered &&
	       out[1].ref == 0x1000;
}

std::uint64_t kdxTime(const FakeHub &hub)
{
	return unixSecondsToKdx(hub.now());
}

acct::Record record(const std::string &login, const std::string &password = "pw",
                    std::uint8_t classId = acct::kUserClass)
{
	acct::Record r;
	r.login = login;
	r.realName = "Real " + login;
	r.key = masterKey(password);
	r.classId = classId;
	return r;
}

struct Info {
	acct::Record record;
	std::uint64_t created = 0;
	std::uint64_t modified = 0;
	std::uint64_t lastLogin = 0;
};

Info info(FakeSession &s, const std::string &login)
{
	const Bytes b = replied(ask(s, acct::kGet, bytesOf(login)), acct::kInfo);
	CHECK(b.size() % 4 == 0);
	const View v(b);
	const std::optional<acct::Record> r = acct::parseRecord(v);
	CHECK(r);
	Info i;
	i.record = *r;
	i.created = *v.u64(0x40);
	i.modified = *v.u64(0x48);
	i.lastLogin = *v.u64(0x50);
	return i;
}

struct Row {
	std::uint64_t modified = 0;
	std::uint64_t lastLogin = 0;
	std::uint32_t flags = 0;
	std::uint8_t classId = 0;
	std::uint8_t administrator = 0;
	std::string login;
	std::string realName;
};

std::vector<Row> parseList(const Bytes &b)
{
	const View v(b);
	const std::uint32_t count = *v.u32(0);
	std::size_t off = 4;
	std::vector<Row> out;
	for (std::uint32_t i = 0; i < count; i++) {
		CHECK(v.has(off, acct::kListHead));
		Row r;
		r.modified = *v.u64(off);
		r.lastLogin = *v.u64(off + 0x08);
		CHECK(*v.u64(off + 0x10) == 0);
		r.flags = *v.u32(off + 0x18);
		r.classId = *v.u8(off + 0x20);
		r.administrator = *v.u8(off + 0x21);
		const std::size_t loginLength = *v.u8(off + 0x24);
		const std::size_t realLength = *v.u8(off + 0x25);
		const std::size_t start = off + acct::kListHead;
		CHECK(v.has(start, loginLength + realLength));
		r.login.assign(b.begin() + start, b.begin() + start + loginLength);
		r.realName.assign(b.begin() + start + loginLength,
		                  b.begin() + start + loginLength + realLength);
		off = round4(start + loginLength + realLength);
		out.push_back(r);
	}
	CHECK(off == b.size());
	return out;
}

struct ClassRow {
	Bytes head;
	std::string name;
};

std::vector<ClassRow> parseClassList(const Bytes &b)
{
	const View v(b);
	const std::uint32_t count = *v.u32(0);
	std::size_t off = 4;
	std::vector<ClassRow> out;
	for (std::uint32_t i = 0; i < count; i++) {
		CHECK(v.has(off, acct::kClassListHead));
		ClassRow r;
		r.head.assign(b.begin() + off, b.begin() + off + acct::kClassListHead);
		const std::size_t nameLength = r.head[0x2c];
		const std::size_t start = off + acct::kClassListHead;
		CHECK(v.has(start, nameLength));
		r.name.assign(b.begin() + start, b.begin() + start + nameLength);
		off = round4(start + nameLength);
		out.push_back(r);
	}
	CHECK(off == b.size());
	return out;
}

struct World {
	std::string folder;
	std::string file;
	Accounts accounts;
	FakeHub hub;

	explicit World(const std::string &name)
	    : folder(gScratch + "/" + name), file(folder + "/data/accounts.txt"), accounts(file)
	{
		std::string error;
		CHECK(accounts.load(error));
		hub.accountsStore = &accounts;
	}

	FakeSession &admin(const std::string &login = "admin")
	{
		FakeSession &s = hub.login(login);
		s.allowAll();
		return s;
	}

	void make(const acct::Record &r)
	{
		FakeSession &s = hub.login("maker");
		s.allowAll();
		CHECK(done(ask(s, acct::kCreate, acct::buildRecord(r))));
		hub.logout(s);
	}
};

PrivBits bitsOf(std::initializer_list<Privilege> list)
{
	PrivBits b{};
	for (const Privilege p : list)
		set(b, p);
	return b;
}

bool subset(const PrivBits &a, const PrivBits &b)
{
	for (std::size_t i = 0; i < kPrivLen; i++)
		if ((a[i] & b[i]) != a[i])
			return false;
	return true;
}

void testStock()
{
	World w("stock");
	CHECK(!exists(w.file));
	CHECK(!exists(w.folder));

	const std::vector<Accounts::Class> &classes = w.accounts.classes();
	CHECK(classes.size() == 12);
	CHECK(classes[0].name == "Administrator");
	CHECK(classes[1].name == "User");
	CHECK(classes[2].name == "Guest");
	CHECK(classes[0].bits == fixed<16>("2831e85bf4d03c0dc3e0800000000000"));
	CHECK(classes[1].bits == fixed<16>("28300003f0c004080320000000000000"));
	CHECK(classes[2].bits == fixed<16>("28300003800000080200000000000000"));
	for (std::size_t i = 0; i < classes.size(); i++)
		CHECK(classes[i].id == i);
	for (std::size_t i = 3; i < 12; i++) {
		CHECK(classes[i].name == "Custom Class " + std::to_string(i - 2));
		CHECK(classes[i].bits == acct::kStockGuest);
	}

	const PrivBits &guestClass = classes[acct::kGuestClass].bits;
	const Privilege eight[] = {priv::kDownload, priv::kUpload, priv::kJoinChat,
	                           priv::kSendChat, priv::kSendMessages, priv::kViewNews,
	                           priv::kLogin, priv::kUseAnyName};
	int ticked = 0;
	for (const Privilege p : kNamed) {
		const bool expected = std::any_of(std::begin(eight), std::end(eight),
		                                  [&](Privilege e) { return samePrivilege(e, p); });
		CHECK(has(guestClass, p) == expected);
		ticked += has(guestClass, p);
	}
	CHECK(ticked == 8);
	CHECK(subset(acct::kStockGuest, acct::kStockUser));
	CHECK(subset(acct::kStockUser, acct::kStockAdministrator));

	CHECK(w.accounts.entries().size() == 1);
	const Account *guest = w.accounts.find("guest");
	CHECK(guest);
	CHECK(guest->login == "guest");
	CHECK(guest->realName == "Guest");
	CHECK(guest->classId == acct::kGuestClass);
	CHECK(guest->key == kGuestKey);
	CHECK(guest->key == masterKey(""));
	CHECK(guest->values == PrivBits{});
	CHECK(guest->mask == PrivBits{});
	CHECK(w.accounts.find("GUEST") == guest);
	CHECK(w.accounts.find("Guest") == guest);
	CHECK(w.accounts.find("guests") == nullptr);
	CHECK(w.accounts.exact("Guest") == nullptr);
	CHECK(&w.accounts.exact("guest")->account == guest);
	CHECK(w.accounts.effective(*guest) == acct::kStockGuest);

	CHECK(w.accounts.classByName("guest") == std::optional<std::uint8_t>(2));
	CHECK(w.accounts.classByName("ADMINISTRATOR") == std::optional<std::uint8_t>(0));
	CHECK(w.accounts.classByName("custom class 9") == std::optional<std::uint8_t>(11));
	CHECK(!w.accounts.classByName("nobody"));
	CHECK(w.accounts.className(1) == "User");
	CHECK(w.accounts.className(12).empty());
	CHECK(!exists(w.file));
}

void testEffective()
{
	World w("effective");
	Account a;
	a.classId = acct::kGuestClass;
	CHECK(w.accounts.effective(a) == acct::kStockGuest);

	a.mask.fill(0xff);
	a.values = bitsOf({priv::kLogin, priv::kViewAccounts});
	CHECK(w.accounts.effective(a) == a.values);

	// The rows of the measured table, on a class that grants Join Chat and
	// View News and not View Accounts.
	a.values = bitsOf({priv::kViewAccounts});
	a.mask = PrivBits{};
	CHECK(!has(w.accounts.effective(a), priv::kViewAccounts));
	a.values = PrivBits{};
	a.mask = bitsOf({priv::kViewAccounts});
	CHECK(!has(w.accounts.effective(a), priv::kViewAccounts));
	a.values = bitsOf({priv::kViewAccounts});
	CHECK(has(w.accounts.effective(a), priv::kViewAccounts));
	a.values = PrivBits{};
	a.mask = bitsOf({priv::kViewNews});
	CHECK(!has(w.accounts.effective(a), priv::kViewNews));
	CHECK(has(w.accounts.effective(a), priv::kJoinChat));
	a.values = bitsOf({priv::kViewAccounts});
	a.mask = bitsOf({priv::kViewAccounts, priv::kJoinChat});
	const PrivBits mixed = w.accounts.effective(a);
	CHECK(has(mixed, priv::kViewAccounts));
	CHECK(!has(mixed, priv::kJoinChat));
	CHECK(has(mixed, priv::kLogin));
	CHECK(has(mixed, priv::kViewNews));

	a.classId = acct::kAdministratorClass;
	a.values = PrivBits{};
	a.mask = PrivBits{};
	CHECK(w.accounts.effective(a) == acct::kStockAdministrator);
}

void testVectors()
{
	for (const auto &row : rows("acctrec")) {
		const Bytes raw = unhex(row[9]);
		const std::optional<acct::Record> r = acct::parseRecord(View(raw));
		CHECK(r);
		CHECK(r->values == fixed<16>(row[1]));
		CHECK(r->mask == fixed<16>(row[2]));
		CHECK(r->key == fixed<32>(row[3]));
		CHECK(r->classId == number(row[4]));
		CHECK(r->login == text(row[5]));
		CHECK(r->realName == text(row[6]));
		CHECK(r->comments == text(row[7]));
		CHECK(r->fourth == text(row[8]));
		CHECK(acct::buildRecord(*r) == raw);
	}

	for (const auto &row : rows("acctinfo")) {
		Accounts::Entry e;
		e.account.values = fixed<16>(row[1]);
		e.account.mask = fixed<16>(row[2]);
		e.account.classId = static_cast<std::uint8_t>(number(row[3]));
		e.details.created = number(row[4]);
		e.details.modified = number(row[5]);
		e.details.lastLogin = number(row[6]);
		e.account.login = text(row[7]);
		e.account.realName = text(row[8]);
		e.details.comments = text(row[9]);
		e.details.modifiedBy = text(row[10]);
		e.account.key = row[11] == "0" ? kGuestKey : masterKey("pw");
		const Bytes built = acct::buildAccountInfo(e);
		CHECK(built == unhex(row[12]));
		CHECK(built.size() % 4 == 0);
		CHECK(!std::equal(built.begin() + 0x20, built.begin() + 0x40, e.account.key.begin()));
	}

	std::vector<Accounts::Entry> list;
	for (const auto &row : rows("acctlistrow")) {
		Accounts::Entry e;
		e.account.classId = static_cast<std::uint8_t>(number(row[1]));
		e.details.created = number(row[2]);
		e.details.modified = number(row[3]);
		e.details.lastLogin = number(row[4]);
		CHECK(e.details.created != e.details.modified);
		e.account.login = text(row[6]);
		e.account.realName = text(row[7]);
		CHECK(acct::overrideIndicator(e.account.values, e.account.mask) == number(row[5]));
		list.push_back(e);
	}
	const auto wanted = rows("acctlist");
	CHECK(list.size() == number(wanted[0][1]));
	CHECK(acct::buildAccountList(list) == unhex(wanted[0][2]));

	int discriminating = 0;
	for (const auto &row : rows("acctflags")) {
		CHECK(acct::overrideIndicator(fixed<16>(row[2]), fixed<16>(row[3])) == number(row[4]));
		discriminating += row[1] == "ovvb" || row[1] == "ovcab";
	}
	CHECK(discriminating == 2);

	for (const auto &row : rows("acctdeleted"))
		CHECK(bytesOf(text(row[1])) == unhex(row[2]));
}

void testRecordsThroughCreate()
{
	World w("vectors507");
	FakeSession &admin = w.admin();
	for (const auto &row : rows("acctrec")) {
		const std::string login = text(row[5]);
		const std::vector<Sent> out = ask(admin, acct::kCreate, unhex(row[9]));
		if (!acct::validLogin(login)) {
			CHECK(refused(out, err::kInvalid));
			CHECK(!w.accounts.exact(login));
			continue;
		}
		CHECK(done(out));
		const Accounts::Entry *e = w.accounts.exact(login);
		CHECK(e);
		CHECK(e->account.key == fixed<32>(row[3]));
		CHECK(e->account.values == fixed<16>(row[1]));
		CHECK(e->account.mask == fixed<16>(row[2]));
		CHECK(e->details.modifiedBy == "admin");
		const Info i = info(admin, login);
		CHECK(i.record.login == login);
		CHECK(i.record.realName == text(row[6]));
		CHECK(i.record.comments == text(row[7]));
		CHECK(i.record.fourth == "admin");
		CHECK(i.record.classId == number(row[4]));
		CHECK(i.record.values == fixed<16>(row[1]));
		CHECK(i.record.mask == fixed<16>(row[2]));
		CHECK(i.created == kdxTime(w.hub));
		CHECK(i.modified == kdxTime(w.hub));
		CHECK(i.lastLogin == 0);
		const MasterKey key = fixed<32>(row[3]);
		CHECK(i.record.key == (key == kGuestKey ? MasterKey{} : maskedKey()));
		if (acct::isPlaceholderKey(key))
			CHECK(w.accounts.find(login) == nullptr);
		else
			CHECK(w.accounts.find(login) == &e->account);
	}
	CHECK(w.accounts.exact("target2"));
	CHECK(w.accounts.exact("café"));
	CHECK(!w.accounts.exact("bo"));
	CHECK(w.hub.accountsChangedCalls == 0);
}

bool succeeded(std::uint32_t type, const std::vector<Sent> &out)
{
	switch (type) {
	case acct::kGetClass: return out.size() == 1 && out[0].type == acct::kClassInfo;
	case acct::kGetClassList: return out.size() == 1 && out[0].type == acct::kClassList;
	case acct::kGet: return out.size() == 1 && out[0].type == acct::kInfo;
	case acct::kGetList: return out.size() == 1 && out[0].type == acct::kList;
	case acct::kChangePassword: return out.size() == 1 && out[0].type == acct::kPasswordChanged;
	case acct::kDelete: return out.size() == 2 && out[0].type == acct::kDeleted;
	default: return done(out);
	}
}

void testGates()
{
	World w("gates");
	std::string error;
	CHECK(w.accounts.add("pwuser", "", "pw", acct::kUserClass, error));
	CHECK(w.accounts.add("victim", "", "pw", acct::kUserClass, error));
	FakeSession &s = w.hub.login("pwuser");

	struct Gate {
		std::uint32_t type;
		Privilege bit;
	};
	const Gate gates[] = {
	    {acct::kGetClass, priv::kViewAccounts},     {acct::kSetClass, priv::kModifyAccounts},
	    {acct::kGetClassList, priv::kViewClassList}, {acct::kCreate, priv::kCreateAccounts},
	    {acct::kDelete, priv::kModifyAccounts},     {acct::kGet, priv::kViewAccounts},
	    {acct::kSet, priv::kModifyAccounts},        {acct::kGetList, priv::kViewAccounts},
	    {acct::kChangePassword, priv::kChangeOwnPassword}};

	int made = 0;
	const auto payload = [&](std::uint32_t type) {
		switch (type) {
		case acct::kGetClass: return Bytes{2};
		case acct::kSetClass: {
			acct::ClassChange c;
			c.id = 5;
			c.name = "Custom Class 3";
			c.bits = acct::kStockGuest;
			return acct::buildSetClass(c, "");
		}
		case acct::kCreate: return acct::buildRecord(record("made" + std::to_string(made++)));
		case acct::kDelete:
			if (!w.accounts.exact("doomed"))
				CHECK(w.accounts.add("doomed", "", "pw", acct::kUserClass, error));
			return bytesOf("doomed");
		case acct::kGet: return bytesOf("guest");
		case acct::kSet: {
			acct::Record r = record("victim");
			r.key = MasterKey{};
			r.fourth = "victim";
			return acct::buildRecord(r);
		}
		case acct::kChangePassword: return keyBytes(masterKey("pw"));
		default: return Bytes();
		}
	};

	s.bits = PrivBits{};
	CHECK(w.accounts.add("doomed", "", "pw", acct::kUserClass, error));
	const std::string before = readFile(w.file);
	for (const Gate &g : gates)
		CHECK(refused(ask(s, g.type, payload(g.type)), err::kDenied));
	CHECK(readFile(w.file) == before);

	for (const Privilege bit : kNamed) {
		s.bits = PrivBits{};
		s.allow(bit);
		for (const Gate &g : gates) {
			const std::vector<Sent> out = ask(s, g.type, payload(g.type));
			if (samePrivilege(bit, g.bit))
				CHECK(succeeded(g.type, out));
			else
				CHECK(refused(out, err::kDenied));
		}
	}
	int created = 0;
	for (const Accounts::Entry &e : w.accounts.entries())
		created += e.account.login.compare(0, 4, "made") == 0;
	CHECK(created == 1);
}

void testCreateGetList()
{
	World w("crud");
	FakeSession &admin = w.admin();
	FakeSession &other = w.hub.login("watcher");

	acct::Record r = record("alice", "secret", acct::kUserClass);
	r.comments = "first";
	r.fourth = "forged";
	CHECK(done(ask(admin, acct::kCreate, acct::buildRecord(r))));
	CHECK(other.sent.empty());
	CHECK(w.hub.accountsChangedCalls == 0);
	CHECK(exists(w.file));
	struct stat st;
	CHECK(stat(w.file.c_str(), &st) == 0);
	CHECK((st.st_mode & 0777) == 0600);
	CHECK(!exists(w.file + ".new"));

	const Account *a = w.accounts.find("alice");
	CHECK(a);
	CHECK(a->key == masterKey("secret"));
	CHECK(a->classId == acct::kUserClass);
	CHECK(a->realName == "Real alice");
	CHECK(w.accounts.find("ALICE") == a);
	CHECK(!w.accounts.exact("ALICE"));

	const Info i = info(admin, "alice");
	CHECK(i.record.login == "alice");
	CHECK(i.record.realName == "Real alice");
	CHECK(i.record.comments == "first");
	CHECK(i.record.fourth == "admin");
	CHECK(i.record.classId == acct::kUserClass);
	CHECK(i.record.key == maskedKey());

	CHECK(refused(ask(admin, acct::kCreate, acct::buildRecord(record("alice"))), err::kTaken));
	CHECK(refused(ask(admin, acct::kCreate, acct::buildRecord(record("ALICE"))), err::kTaken));
	CHECK(refused(ask(admin, acct::kCreate, acct::buildRecord(record("Guest"))), err::kTaken));
	CHECK(w.accounts.find("alice")->key == masterKey("secret"));

	const std::string badLogins[] = {"", "ab", std::string(32, 'x'), std::string(64, 'x'),
	                                 " lead", "trail ", "tab\there", "new\nline", "cr\rhere",
	                                 "col:on", std::string("nul\0x", 5), "del\x7fx"};
	for (const std::string &bad : badLogins) {
		CHECK(refused(ask(admin, acct::kCreate, acct::buildRecord(record(bad))), err::kInvalid));
		CHECK(!w.accounts.exact(bad));
	}
	CHECK(refused(ask(admin, acct::kCreate, acct::buildRecord(record("classy", "pw", 12))),
	              err::kInvalid));
	CHECK(refused(ask(admin, acct::kCreate, acct::buildRecord(record("classy", "pw", 255))),
	              err::kInvalid));

	const std::string goodLogins[] = {"bob", "bob smith", "Zed", "café",
	                                  std::string(31, 'y')};
	for (const std::string &good : goodLogins)
		CHECK(done(ask(admin, acct::kCreate,
		                acct::buildRecord(record(good, "pw", acct::kAdministratorClass)))));

	// Latin-1 from an old client arrives as UTF-8, cut to 255 bytes whole.
	acct::Record latin = record("latin");
	latin.realName = std::string(255, '\xe9');
	CHECK(done(ask(admin, acct::kCreate, acct::buildRecord(latin))));
	const std::string &real = w.accounts.exact("latin")->account.realName;
	CHECK(real.size() == 254);
	CHECK(validUtf8(reinterpret_cast<const std::uint8_t *>(real.data()), real.size()));

	// Junk after the last string is ignored.
	Bytes trailing = acct::buildRecord(record("trailing"));
	trailing.push_back(0x42);
	CHECK(done(ask(admin, acct::kCreate, trailing)));

	const std::vector<Row> list = parseList(replied(ask(admin, acct::kGetList), acct::kList));
	std::vector<std::string> logins;
	for (const Row &row : list)
		logins.push_back(row.login);
	CHECK(std::is_sorted(logins.begin(), logins.end()));
	CHECK(logins.front() == "Zed");
	CHECK(logins.size() == w.accounts.entries().size());
	for (const Row &row : list) {
		const Accounts::Entry *e = w.accounts.exact(row.login);
		CHECK(e);
		CHECK(row.realName == e->account.realName);
		CHECK(row.classId == e->account.classId);
		CHECK(row.administrator == (e->account.classId == 0 ? 0xff : 0));
		CHECK(row.modified == e->details.modified);
		CHECK(row.flags == 0);
	}
	CHECK(parseList(replied(ask(admin, acct::kGetList, Bytes{1, 2, 3}), acct::kList)).size() ==
	      list.size());

	CHECK(refused(ask(admin, acct::kGet, bytesOf("nobody")), err::kNoSuch));
	CHECK(refused(ask(admin, acct::kGet, bytesOf("ALICE")), err::kNoSuch));
	CHECK(refused(ask(admin, acct::kGet, Bytes()), err::kNoSuch));
	CHECK(refused(ask(admin, acct::kGet, bytesOf(std::string("alice\0", 6))), err::kNoSuch));
	CHECK(refused(ask(admin, acct::kGet, Bytes(300, 'a')), err::kNoSuch));
	CHECK(refused(ask(admin, acct::kDelete, bytesOf("nobody")), err::kNoSuch));
	CHECK(other.sent.empty());
}

void testSetAccount()
{
	World w("set");
	FakeSession &admin = w.admin();
	w.make(record("target", "old", acct::kGuestClass));
	const std::uint64_t created = info(admin, "target").created;
	w.hub.clock += 100;

	acct::Record r = record("target", "", acct::kGuestClass);
	r.key = MasterKey{};
	r.fourth = "target";
	r.realName = "New Name";
	r.comments = "note";
	CHECK(done(ask(admin, acct::kSet, acct::buildRecord(r))));
	CHECK(w.accounts.find("target")->key == masterKey("old"));
	Info i = info(admin, "target");
	CHECK(i.record.realName == "New Name");
	CHECK(i.record.comments == "note");
	CHECK(i.created == created);
	CHECK(i.modified == kdxTime(w.hub));
	CHECK(i.modified != created);
	CHECK(i.record.fourth == "admin");

	// Echoing what a 510 shows does not destroy the password.
	r.key = i.record.key;
	CHECK(r.key == maskedKey());
	CHECK(done(ask(admin, acct::kSet, acct::buildRecord(r))));
	CHECK(w.accounts.find("target")->key == masterKey("old"));

	r.key = masterKey("new");
	CHECK(done(ask(admin, acct::kSet, acct::buildRecord(r))));
	CHECK(w.accounts.find("target")->key == masterKey("new"));

	r.key = kGuestKey;
	CHECK(done(ask(admin, acct::kSet, acct::buildRecord(r))));
	CHECK(w.accounts.find("target")->key == kGuestKey);
	CHECK(info(admin, "target").record.key == MasterKey{});

	// Clearing the text fields clears them.
	r.key = MasterKey{};
	r.realName.clear();
	r.comments.clear();
	CHECK(done(ask(admin, acct::kSet, acct::buildRecord(r))));
	i = info(admin, "target");
	CHECK(i.record.realName.empty());
	CHECK(i.record.comments.empty());

	// Bitmaps are taken as they come.
	r.values = bitsOf({priv::kViewAccounts});
	r.mask = bitsOf({priv::kViewAccounts, priv::kJoinChat});
	CHECK(done(ask(admin, acct::kSet, acct::buildRecord(r))));
	const PrivBits now = w.accounts.effective(*w.accounts.find("target"));
	CHECK(has(now, priv::kViewAccounts));
	CHECK(!has(now, priv::kJoinChat));
	CHECK(parseList(replied(ask(admin, acct::kGetList), acct::kList)).back().flags == 3);

	acct::Record missing = r;
	missing.fourth.clear();
	CHECK(refused(ask(admin, acct::kSet, acct::buildRecord(missing)), err::kNoSuch));
	missing.fourth = "nobody";
	missing.login = "nobody";
	CHECK(refused(ask(admin, acct::kSet, acct::buildRecord(missing)), err::kNoSuch));
	CHECK(!w.accounts.exact("nobody"));
	missing.fourth = "TARGET";
	CHECK(refused(ask(admin, acct::kSet, acct::buildRecord(missing)), err::kNoSuch));

	w.make(record("other"));
	const std::string before = readFile(w.file);
	acct::Record clash = r;
	clash.login = "OTHER";
	CHECK(refused(ask(admin, acct::kSet, acct::buildRecord(clash)), err::kTaken));
	clash.login = "guest";
	CHECK(refused(ask(admin, acct::kSet, acct::buildRecord(clash)), err::kTaken));
	clash.login = "";
	CHECK(refused(ask(admin, acct::kSet, acct::buildRecord(clash)), err::kInvalid));
	clash.login = "x:y";
	CHECK(refused(ask(admin, acct::kSet, acct::buildRecord(clash)), err::kInvalid));
	clash.login = "target";
	clash.classId = 12;
	CHECK(refused(ask(admin, acct::kSet, acct::buildRecord(clash)), err::kInvalid));
	CHECK(readFile(w.file) == before);
	CHECK(w.accounts.exact("target")->account.classId == acct::kGuestClass);

	// A rename, as kadex's vector sends it, keeps the account's creation.
	World v("rename");
	FakeSession &boss = v.admin();
	v.make(record("target", "pw", acct::kGuestClass));
	const std::uint64_t born = v.accounts.exact("target")->details.created;
	v.hub.clock += 5;
	const auto renames = rows("acctrec");
	CHECK(text(renames[1][5]) == "target2" && text(renames[1][8]) == "target");
	CHECK(done(ask(boss, acct::kSet, unhex(renames[1][9]))));
	CHECK(!v.accounts.exact("target"));
	const Accounts::Entry *moved = v.accounts.exact("target2");
	CHECK(moved);
	CHECK(moved->details.created == born);
	CHECK(moved->account.classId == acct::kUserClass);
	CHECK(moved->account.key == fixed<32>(renames[1][3]));
	acct::Record restyle = record("Target2", "", acct::kUserClass);
	restyle.key = MasterKey{};
	restyle.fourth = "target2";
	CHECK(done(ask(boss, acct::kSet, acct::buildRecord(restyle))));
	CHECK(v.accounts.exact("Target2"));
}

void testProtection()
{
	World w("protect");
	FakeSession &admin = w.admin();

	acct::Record locked = record("locked");
	locked.values = bitsOf({priv::kLockedAccount});
	locked.mask = locked.values;
	w.make(locked);
	acct::Record change = locked;
	change.fourth = "locked";
	change.values = PrivBits{};
	change.mask = PrivBits{};
	change.realName = "Freed";
	CHECK(refused(ask(admin, acct::kSet, acct::buildRecord(change)), err::kDenied));
	CHECK(refused(ask(admin, acct::kDelete, bytesOf("locked")), err::kDenied));
	CHECK(w.accounts.exact("locked")->account.realName == "Real locked");

	acct::Record guarded = record("guarded");
	guarded.values = bitsOf({priv::kProtectedAccount});
	guarded.mask = guarded.values;
	w.make(guarded);
	CHECK(refused(ask(admin, acct::kDelete, bytesOf("guarded")), err::kDenied));
	change = guarded;
	change.fourth = "guarded";
	change.values = PrivBits{};
	change.mask = PrivBits{};
	CHECK(done(ask(admin, acct::kSet, acct::buildRecord(change))));
	CHECK(deleted(ask(admin, acct::kDelete, bytesOf("guarded")), "guarded"));

	// Protection is read from what the account may do, its class included.
	acct::ClassChange shield;
	shield.id = 7;
	shield.bits = acct::kStockGuest;
	set(shield.bits, priv::kProtectedAccount);
	CHECK(done(ask(admin, acct::kSetClass, acct::buildSetClass(shield, "admin"))));
	w.make(record("shielded", "pw", 7));
	CHECK(refused(ask(admin, acct::kDelete, bytesOf("shielded")), err::kDenied));

	// The operator's administrator is the original server's own: neither
	// changed nor deleted over the wire.
	std::string error;
	CHECK(w.accounts.add("owner", "Owner", "pw", acct::kAdministratorClass, error));
	const Account *owner = w.accounts.find("owner");
	CHECK(owner->values == fixed<16>("80000000000002000000000000000000"));
	CHECK(owner->mask == owner->values);
	const PrivBits ownerMay = w.accounts.effective(*owner);
	CHECK(has(ownerMay, priv::kModifyAccounts));
	CHECK(has(ownerMay, priv::kLogin));
	CHECK(refused(ask(admin, acct::kDelete, bytesOf("owner")), err::kDenied));
	change = record("owner", "", acct::kGuestClass);
	change.fourth = "owner";
	CHECK(refused(ask(admin, acct::kSet, acct::buildRecord(change)), err::kDenied));
	CHECK(w.accounts.find("owner")->classId == acct::kAdministratorClass);

	// An account may delete itself.
	w.make(record("selfish"));
	FakeSession &selfish = w.admin("selfish");
	CHECK(deleted(ask(selfish, acct::kDelete, bytesOf("selfish")), "selfish"));
}

void testDelete()
{
	World w("delete");
	FakeSession &admin = w.admin();
	FakeSession &other = w.hub.login("watcher");
	w.make(record("livevic"));
	const auto vectors = rows("acctdeleted");
	const std::vector<Sent> out = ask(admin, acct::kDelete, bytesOf("livevic"));
	CHECK(deleted(out, "livevic"));
	CHECK(out[0].payload == unhex(vectors[0][2]));
	CHECK(!w.accounts.exact("livevic"));
	CHECK(w.hub.accountsChangedCalls == 1);
	CHECK(other.sent.empty());

	w.make(record("café"));
	const std::vector<Sent> accented = ask(admin, acct::kDelete, bytesOf("café"));
	CHECK(deleted(accented, "café"));
	CHECK(accented[0].payload == unhex(vectors[3][2]));
	// A Latin-1 login names the same account.
	w.make(record("josé"));
	CHECK(deleted(ask(admin, acct::kDelete, Bytes{'j', 'o', 's', 0xe9}), "josé"));

	w.make(record("Victim"));
	CHECK(refused(ask(admin, acct::kDelete, bytesOf("victim")), err::kNoSuch));
	CHECK(refused(ask(admin, acct::kDelete, Bytes()), err::kNoSuch));
	CHECK(refused(ask(admin, acct::kDelete, Bytes(300, 'V')), err::kNoSuch));
	CHECK(w.accounts.exact("Victim"));
	CHECK(w.hub.accountsChangedCalls == 3);
}

void testPassword()
{
	World w("password");
	std::string error;
	CHECK(w.accounts.add("carol", "Carol", "old", acct::kUserClass, error));
	const std::uint64_t created = w.accounts.exact("carol")->details.created;
	FakeSession &carol = w.hub.login("carol");
	carol.allow(priv::kChangeOwnPassword);

	const MasterKey fresh = masterKey("new");
	const Bytes answer = replied(ask(carol, acct::kChangePassword, keyBytes(fresh)),
	                             acct::kPasswordChanged);
	CHECK(answer.empty());
	CHECK(w.accounts.find("carol")->key == fresh);
	CHECK(w.accounts.exact("carol")->details.modified == kdxTime(w.hub));
	CHECK(w.accounts.exact("carol")->details.created == created);
	CHECK(w.accounts.exact("carol")->details.modifiedBy.empty());
	CHECK(w.hub.accountsChangedCalls == 0);
	Accounts reread(w.file);
	CHECK(reread.load(error));
	CHECK(reread.find("carol")->key == fresh);

	CHECK(refused(ask(carol, acct::kChangePassword, Bytes(31, 1)), err::kInvalid));
	CHECK(refused(ask(carol, acct::kChangePassword, Bytes(33, 1)), err::kInvalid));
	CHECK(refused(ask(carol, acct::kChangePassword, Bytes()), err::kInvalid));
	CHECK(refused(ask(carol, acct::kChangePassword, keyBytes(MasterKey{})), err::kInvalid));
	CHECK(refused(ask(carol, acct::kChangePassword, keyBytes(maskedKey())), err::kInvalid));
	CHECK(w.accounts.find("carol")->key == fresh);

	FakeSession &upper = w.hub.login("CAROL");
	upper.allow(priv::kChangeOwnPassword);
	CHECK(succeeded(acct::kChangePassword,
	                ask(upper, acct::kChangePassword, keyBytes(kGuestKey))));
	CHECK(w.accounts.find("carol")->key == kGuestKey);

	FakeSession &ghost = w.hub.login("ghost");
	ghost.allow(priv::kChangeOwnPassword);
	CHECK(refused(ask(ghost, acct::kChangePassword, keyBytes(fresh)), err::kNoSuch));
}

void testClasses()
{
	World w("classes");
	FakeSession &admin = w.admin();

	const Bytes zero = replied(ask(admin, acct::kGetClass, Bytes{0}), acct::kClassInfo);
	CHECK(zero.size() == round4(acct::kClassInfoHead + 13));
	CHECK(zero[0x30] == 0 && zero[0x31] == 0xff && zero[0x34] == 13 && zero[0x36] == 0);
	CHECK(std::equal(zero.begin(), zero.begin() + 16, acct::kStockAdministrator.begin()));
	CHECK(std::string(zero.begin() + 0x38, zero.begin() + 0x38 + 13) == "Administrator");

	const std::vector<ClassRow> list =
	    parseClassList(replied(ask(admin, acct::kGetClassList, Bytes{9}), acct::kClassList));
	CHECK(list.size() == 12);
	for (std::size_t i = 0; i < list.size(); i++) {
		CHECK(list[i].head[0x28] == i);
		CHECK(list[i].head[0x29] == (i == 0 ? 0xff : 0));
		CHECK(list[i].head[0x2b] == (i == 1 ? 0xff : 0));
		CHECK(list[i].name == w.accounts.className(static_cast<std::uint8_t>(i)));
		CHECK(std::equal(list[i].head.begin(), list[i].head.begin() + 16,
		                 w.accounts.classes()[i].bits.begin()));
	}

	acct::ClassChange c;
	c.id = 3;
	c.name = "Helpers";
	c.bits = acct::kStockUser;
	const Bytes request = acct::buildSetClass(c, "whoever");
	CHECK(request[0x35] == 7 && request[0x36] == 0);
	const std::optional<acct::ClassChange> back = acct::parseSetClass(View(request));
	CHECK(back && back->id == 3 && back->name == "Helpers" && back->bits == acct::kStockUser);
	w.hub.clock += 60;
	CHECK(done(ask(admin, acct::kSetClass, request)));
	CHECK(w.hub.accountsChangedCalls == 1);
	CHECK(w.accounts.className(3) == "Helpers");
	CHECK(w.accounts.classByName("helpers") == std::optional<std::uint8_t>(3));
	const Bytes three = replied(ask(admin, acct::kGetClass, Bytes{3}), acct::kClassInfo);
	CHECK(three.size() == round4(acct::kClassInfoHead + 7 + 5));
	CHECK(three[0x31] == 0 && three[0x34] == 7 && three[0x36] == 5);
	CHECK(std::string(three.begin() + 0x38, three.begin() + 0x38 + 12) == "Helpersadmin");
	CHECK(View(three).u64(0x10) == kdxTime(w.hub));

	// An empty name leaves the name; the bitmap reaches every inheriting account.
	c.id = acct::kGuestClass;
	c.name.clear();
	c.bits = acct::kStockGuest;
	set(c.bits, priv::kViewAccounts);
	CHECK(done(ask(admin, acct::kSetClass, acct::buildSetClass(c, ""))));
	CHECK(w.accounts.className(2) == "Guest");
	CHECK(has(w.accounts.effective(*w.accounts.find("guest")), priv::kViewAccounts));

	c.id = 12;
	CHECK(refused(ask(admin, acct::kSetClass, acct::buildSetClass(c, "")), err::kNoSuch));
	c.id = 255;
	CHECK(refused(ask(admin, acct::kSetClass, acct::buildSetClass(c, "")), err::kNoSuch));
	CHECK(refused(ask(admin, acct::kGetClass, Bytes{12}), err::kNoSuch));
	CHECK(refused(ask(admin, acct::kGetClass, Bytes{255}), err::kNoSuch));
	CHECK(refused(ask(admin, acct::kGetClass, Bytes()), err::kInvalid));
	CHECK(w.hub.accountsChangedCalls == 2);
}

void testNotifications()
{
	World w("notify");
	FakeSession &admin = w.admin();
	w.make(record("dave", "pw", acct::kGuestClass));
	w.make(record("erin", "pw", acct::kGuestClass));
	FakeSession &dave1 = w.hub.login("dave");
	FakeSession &erin = w.hub.login("erin");
	FakeSession &dave2 = w.hub.login("Dave");
	CHECK(w.hub.accountsChangedCalls == 0);

	acct::Record r = record("dave", "", acct::kGuestClass);
	r.key = MasterKey{};
	r.fourth = "dave";
	r.realName = "David";
	CHECK(done(ask(admin, acct::kSet, acct::buildRecord(r))));
	CHECK(w.hub.accountsChangedCalls == 1);
	CHECK(w.hub.announced.empty());

	r.classId = acct::kUserClass;
	CHECK(done(ask(admin, acct::kSet, acct::buildRecord(r))));
	CHECK(w.hub.accountsChangedCalls == 2);
	CHECK(w.hub.announced == (std::vector<std::uint32_t>{dave1.id(), dave2.id()}));

	CHECK(done(ask(admin, acct::kSet, acct::buildRecord(r))));
	CHECK(w.hub.accountsChangedCalls == 3);
	CHECK(w.hub.announced.size() == 2);

	for (const std::uint32_t quiet : {acct::kGetClass, acct::kGetClassList, acct::kGet,
	                                  acct::kGetList}) {
		const Bytes payload = quiet == acct::kGet ? bytesOf("dave") : Bytes{0};
		CHECK(succeeded(quiet, ask(admin, quiet, payload)));
	}
	w.make(record("frank"));
	CHECK(w.hub.accountsChangedCalls == 3);

	CHECK(deleted(ask(admin, acct::kDelete, bytesOf("erin")), "erin"));
	CHECK(w.hub.accountsChangedCalls == 4);
	CHECK(dave1.sent.empty() && dave2.sent.empty() && erin.sent.empty());
	CHECK(w.hub.announced.size() == 2);
}

void testOperator()
{
	World w("operator");
	std::string error;
	CHECK(w.accounts.add("root", "Root", "pw", acct::kAdministratorClass, error));
	CHECK(w.accounts.find("root")->key == masterKey("pw"));
	CHECK(w.accounts.find("root")->realName == "Root");
	CHECK(!w.accounts.add("root", "", "pw", acct::kUserClass, error));
	CHECK(contains(error, "taken"));
	CHECK(!w.accounts.add("ROOT", "", "pw", acct::kUserClass, error));
	CHECK(!w.accounts.add("x", "", "pw", acct::kUserClass, error));
	CHECK(contains(error, "not a login"));
	CHECK(!w.accounts.add("col:on", "", "pw", acct::kUserClass, error));
	CHECK(!w.accounts.add("bad\xff", "", "pw", acct::kUserClass, error));
	CHECK(!w.accounts.add("nowhere", "", "pw", 12, error));
	CHECK(!w.accounts.add("longname", std::string(256, 'n'), "pw", acct::kUserClass, error));
	CHECK(!w.accounts.add("badname", "\xff", "pw", acct::kUserClass, error));

	CHECK(w.accounts.add("frank", "", "", acct::kUserClass, error));
	const Account *frank = w.accounts.find("frank");
	CHECK(frank->key == kGuestKey);
	CHECK(frank->values == PrivBits{} && frank->mask == PrivBits{});
	CHECK(w.accounts.effective(*frank) == acct::kStockUser);

	CHECK(w.accounts.setPassword("FRANK", "pw2", error));
	CHECK(w.accounts.find("frank")->key == masterKey("pw2"));
	CHECK(!w.accounts.setPassword("nobody", "pw", error));
	CHECK(contains(error, "nobody"));

	const std::vector<Account> all = w.accounts.list();
	CHECK(all.size() == 3);
	CHECK(all[0].login == "frank" && all[1].login == "guest" && all[2].login == "root");

	CHECK(w.accounts.remove("ROOT", error));
	CHECK(!w.accounts.find("root"));
	CHECK(!w.accounts.remove("root", error));

	Accounts again(w.file);
	CHECK(again.load(error));
	CHECK(again.list().size() == 2);
	CHECK(again.find("frank")->key == masterKey("pw2"));

	// Nothing is written by an Accounts that has not read its file.
	Accounts unread(w.file);
	const std::string before = readFile(w.file);
	CHECK(!unread.add("sneaky", "", "pw", acct::kUserClass, error));
	CHECK(contains(error, "not been read"));
	CHECK(readFile(w.file) == before);
	Accounts elsewhere(w.folder + "/never/accounts.txt");
	CHECK(!elsewhere.add("sneaky", "", "pw", acct::kUserClass, error));
	CHECK(!exists(w.folder + "/never"));
}

void checkSame(const Accounts &a, const Accounts &b)
{
	CHECK(a.classes().size() == b.classes().size());
	for (std::size_t i = 0; i < a.classes().size(); i++) {
		const Accounts::Class &x = a.classes()[i];
		const Accounts::Class &y = b.classes()[i];
		CHECK(x.id == y.id && x.name == y.name && x.bits == y.bits);
		CHECK(x.modifiedBy == y.modifiedBy && x.modified == y.modified);
	}
	CHECK(a.entries().size() == b.entries().size());
	for (std::size_t i = 0; i < a.entries().size(); i++) {
		const Accounts::Entry &x = a.entries()[i];
		const Accounts::Entry &y = b.entries()[i];
		CHECK(x.account.login == y.account.login);
		CHECK(x.account.realName == y.account.realName);
		CHECK(x.account.key == y.account.key);
		CHECK(x.account.classId == y.account.classId);
		CHECK(x.account.values == y.account.values);
		CHECK(x.account.mask == y.account.mask);
		CHECK(x.details.comments == y.details.comments);
		CHECK(x.details.modifiedBy == y.details.modifiedBy);
		CHECK(x.details.created == y.details.created);
		CHECK(x.details.modified == y.details.modified);
		CHECK(x.details.lastLogin == y.details.lastLogin);
	}
}

std::string replaceLine(const std::string &text, const std::string &start,
                        const std::string &with)
{
	const std::size_t at = text.find("\n" + start);
	CHECK(at != std::string::npos);
	const std::size_t end = text.find('\n', at + 1);
	return text.substr(0, at + 1) + with + text.substr(end);
}

void testFile()
{
	World w("file");
	FakeSession &admin = w.admin();
	acct::Record odd = record("odd one");
	odd.realName = "line\nbreak\ttab\\slash\x01\x7f é";
	odd.comments = std::string(255, 'c');
	odd.values = bitsOf({priv::kViewAccounts, priv::kLogin});
	odd.mask = bitsOf({priv::kViewAccounts, priv::kJoinChat});
	CHECK(done(ask(admin, acct::kCreate, acct::buildRecord(odd))));
	acct::ClassChange c;
	c.id = 4;
	c.name = "Back\\slash\nand line";
	c.bits = acct::kStockUser;
	CHECK(done(ask(admin, acct::kSetClass, acct::buildSetClass(c, ""))));
	std::string error;
	CHECK(w.accounts.add("owner", "The Owner", "secret", acct::kAdministratorClass, error));
	CHECK(w.accounts.noteLogin("Owner", 123456789, error));
	CHECK(w.accounts.exact("owner")->details.lastLogin == 123456789);

	struct stat st;
	CHECK(stat(w.file.c_str(), &st) == 0);
	CHECK((st.st_mode & 0777) == 0600);
	const std::string good = readFile(w.file);
	CHECK(contains(good, "\nlogin=guest\n"));
	CHECK(contains(good, "\nname=line\\nbreak\\ttab\\\\slash\\x01\\x7f é\n"));
	CHECK(contains(good, "\nkey=" + std::string("da39a3eecaaebe6e5e6b4b0dba8e29ba") +
	                         "3255bfef18a2b5c495601890afd80709\n"));
	CHECK(good.size() > 6 && good.compare(good.size() - 6, 6, "[end]\n") == 0);

	Accounts second(w.file);
	CHECK(second.load(error));
	checkSame(w.accounts, second);
	CHECK(second.find("owner")->key == masterKey("secret"));

	const std::string bad = w.folder + "/bad.txt";
	const auto tryLoad = [&](const std::string &content, const std::string &expect) {
		writeFile(bad, content);
		Accounts a(bad);
		std::string why;
		CHECK(!a.load(why));
		if (!contains(why, expect)) {
			std::fprintf(stderr, "wanted \"%s\" in: %s\n", expect.c_str(), why.c_str());
			CHECK(false);
		}
		CHECK(contains(why, bad));
		CHECK(a.find("guest"));
		CHECK(a.entries().size() == 1);
		std::string refusal;
		CHECK(!a.add("someone", "", "pw", acct::kUserClass, refusal));
		CHECK(readFile(bad) == content);
		return why;
	};

	for (std::size_t n = 0; n + 1 < good.size(); n++) {
		writeFile(bad, good.substr(0, n));
		Accounts a(bad);
		std::string why;
		CHECK(!a.load(why));
		CHECK(!why.empty());
		CHECK(a.find("guest") && !a.find("owner"));
	}
	{
		writeFile(bad, good.substr(0, good.size() - 1));
		Accounts a(bad);
		CHECK(a.load(error));
		checkSame(w.accounts, a);
	}
	CHECK(contains(tryLoad(good.substr(0, good.size() - 7), "cut short"), "cut short"));

	const std::size_t afterMagic = good.find("openkdx-accounts 1\n") + 19;
	const std::size_t magicLine =
	    static_cast<std::size_t>(std::count(good.begin(), good.begin() + afterMagic, '\n'));
	CHECK(contains(tryLoad(good.substr(0, afterMagic) + "garbage here\n" + good.substr(afterMagic),
	                       "neither a [heading]"),
	               "line " + std::to_string(magicLine + 1) + ":"));
	tryLoad(good.substr(0, afterMagic) + "\x01\x02\xff\xfe\n" + good.substr(afterMagic),
	        "neither a [heading]");
	tryLoad(good.substr(0, afterMagic) + "orphan=1\n" + good.substr(afterMagic),
	        "before the first");
	tryLoad(replaceLine(good, "comments=", "colour=blue"), "\"colour\" is not a setting");
	tryLoad(replaceLine(good, "key=", "key=da39"), "key is not 64 hexadecimal digits");
	tryLoad(replaceLine(good, "key=", "key=" + std::string(66, 'a')), "key is not 64");
	tryLoad(replaceLine(good, "key=", "key=" + std::string(64, 'g')), "key is not 64");
	tryLoad(replaceLine(good, "values=", "values=00"), "values is not 32");
	tryLoad(replaceLine(good, "privileges=", "privileges=2831"), "privileges is not 32");
	tryLoad(replaceLine(good, "mask=", "# mask gone"), "has no mask");
	tryLoad(replaceLine(good, "class=", "class=12"), "which there is not");
	tryLoad(replaceLine(good, "class=", "class=-1"), "class is not a number");
	tryLoad(replaceLine(good, "created=", "created=99999999999999999999999"),
	        "created is not a number");
	tryLoad(replaceLine(good, "login=guest", "login=gu"), "is not a login");
	tryLoad(replaceLine(good, "login=guest", "login=OWNER"), "given twice");
	tryLoad(replaceLine(good, "name=Guest", "name=back\\q"), "starts no escape");
	tryLoad(replaceLine(good, "name=Guest", "name=end\\"), "starts no escape");
	tryLoad(replaceLine(good, "name=Guest", "name=hex\\x4"), "starts no escape");
	tryLoad(replaceLine(good, "name=Guest", "name=\xff"), "not UTF-8");
	tryLoad(replaceLine(good, "name=Guest", "name=" + std::string(256, 'g')),
	        "longer than 255");
	tryLoad(replaceLine(good, "name=Guest", "name=Guest\nname=Twice"), "given twice");
	tryLoad(replaceLine(good, "id=11", "id=10"), "class 10 is given twice");
	tryLoad(replaceLine(good, "id=0", "id=32"), "id is not a number up to 31");
	tryLoad(replaceLine(good, "id=11", "id=12"), "there is no class 11");
	tryLoad(good + "trailing\n", "more after [end]");
	tryLoad("openkdx-accounts 2\n[end]\n", "not an openkdx accounts file");
	tryLoad("openkdx-accounts 1\n[end]\n", "no [class]");
	tryLoad("", "cut short");

	std::uint32_t seed = 12345;
	for (int round = 0; round < 300; round++) {
		std::string junk = round % 2 ? good : std::string();
		const std::size_t length = 1 + round * 7 % 900;
		for (std::size_t i = 0; i < length; i++) {
			seed = seed * 1103515245u + 12345u;
			const char ch = static_cast<char>(seed >> 16);
			if (junk.empty() || round % 2 == 0)
				junk += ch;
			else
				junk[(seed >> 8) % junk.size()] = ch;
		}
		writeFile(bad, junk);
		Accounts a(bad);
		std::string why;
		if (!a.load(why))
			CHECK(!why.empty());
	}

	// A folder where the file should be is reported, not trusted.
	Accounts folder(w.folder + "/data");
	CHECK(!folder.load(error));
	CHECK(contains(error, "cannot read"));

	// Repaired by hand, it reads again.
	writeFile(bad, good);
	Accounts repaired(bad);
	CHECK(repaired.load(error));
	checkSame(w.accounts, repaired);
}

// The operator's tool and the server hold the same file.
void testShared()
{
	World w("shared");
	std::string error;
	CHECK(w.accounts.refresh(error) == Accounts::Refresh::Same);
	CHECK(w.accounts.add("first", "First", "one", 1, error));
	Accounts tool(w.file);
	CHECK(tool.load(error));
	CHECK(tool.add("second", "Second", "two", 1, error));
	const std::uint32_t before = w.accounts.generation();
	CHECK(!w.accounts.find("second"));
	CHECK(w.accounts.refresh(error) == Accounts::Refresh::Read);
	CHECK(w.accounts.generation() == before + 1 && w.accounts.find("second"));
	CHECK(w.accounts.refresh(error) == Accounts::Refresh::Same);

	// A change made without looking first keeps the other's.
	CHECK(w.accounts.add("third", "Third", "three", 1, error));
	CHECK(tool.setPassword("first", "uno", error));
	CHECK(tool.find("third") && tool.find("first")->key == masterKey("uno"));
	CHECK(w.accounts.noteLogin("second", 12345, error));
	CHECK(w.accounts.find("first")->key == masterKey("uno"));

	// A file spoilt by hand is neither taken up nor written over.
	const std::string good = readFile(w.file);
	writeFile(w.file, good + "nonsense\n");
	CHECK(w.accounts.refresh(error) == Accounts::Refresh::Failed && !error.empty());
	CHECK(w.accounts.find("third"));
	CHECK(!w.accounts.add("fourth", "", "four", 1, error));
	CHECK(!w.accounts.noteLogin("third", 1, error));
	CHECK(readFile(w.file) == good + "nonsense\n");
	writeFile(w.file, good);
	CHECK(w.accounts.add("fourth", "", "four", 1, error));

	// One that is gone is not a fresh server.
	CHECK(::unlink(w.file.c_str()) == 0);
	CHECK(w.accounts.refresh(error) == Accounts::Refresh::Same && w.accounts.find("third"));
	CHECK(w.accounts.remove("fourth", error));
	CHECK(readFile(w.file).find("login=third\n") != std::string::npos);
}

void testUnwritable()
{
	World w("unwritable");
	FakeSession &admin = w.admin();
	CHECK(mkdir(w.folder.c_str(), 0700) == 0);
	CHECK(mkdir((w.folder + "/data").c_str(), 0700) == 0);
	CHECK(mkdir((w.file + ".new").c_str(), 0700) == 0);

	CHECK(refused(ask(admin, acct::kCreate, acct::buildRecord(record("blocked"))),
	              err::kDenied));
	CHECK(!w.accounts.exact("blocked"));
	CHECK(w.accounts.entries().size() == 1);
	CHECK(!w.hub.lines.empty() && contains(w.hub.lines.back(), "cannot write"));

	acct::ClassChange c;
	c.id = 1;
	c.name = "Renamed";
	CHECK(refused(ask(admin, acct::kSetClass, acct::buildSetClass(c, "")), err::kDenied));
	CHECK(w.accounts.className(1) == "User");
	CHECK(w.accounts.classes()[1].bits == acct::kStockUser);
	CHECK(w.hub.accountsChangedCalls == 0);

	acct::Record r = record("guest", "", acct::kUserClass);
	r.fourth = "guest";
	CHECK(refused(ask(admin, acct::kSet, acct::buildRecord(r)), err::kDenied));
	CHECK(w.accounts.find("guest")->classId == acct::kGuestClass);
	CHECK(refused(ask(admin, acct::kDelete, bytesOf("guest")), err::kDenied));
	CHECK(w.accounts.find("guest"));
	FakeSession &guest = w.hub.login("guest");
	guest.allow(priv::kChangeOwnPassword);
	CHECK(refused(ask(guest, acct::kChangePassword, keyBytes(masterKey("pw"))), err::kDenied));
	CHECK(w.accounts.find("guest")->key == kGuestKey);
	CHECK(w.hub.accountsChangedCalls == 0);
	CHECK(w.hub.announced.empty());

	std::string error;
	CHECK(!w.accounts.add("blocked", "", "pw", acct::kUserClass, error));
	CHECK(contains(error, "cannot write"));
	CHECK(!exists(w.file));

	CHECK(rmdir((w.file + ".new").c_str()) == 0);
	CHECK(done(ask(admin, acct::kCreate, acct::buildRecord(record("blocked")))));
	CHECK(w.accounts.exact("blocked"));
}

void testCap()
{
	World w("cap");
	FakeSession &admin = w.admin();
	w.make(record("aaa0"));
	const std::string seeded = readFile(w.file);
	const std::size_t from = seeded.find("\n[account]\nlogin=aaa0\n");
	const std::size_t to = seeded.find("\n[account]", from + 1);
	CHECK(from != std::string::npos && to != std::string::npos);
	const std::string block = seeded.substr(from, to - from);
	const auto fileWith = [&](std::size_t count) {
		std::string t = seeded.substr(0, from);
		for (std::size_t i = 1; i < count; i++) {
			std::string copy = block;
			copy.replace(copy.find("aaa0"), 4, "aaa" + std::to_string(i));
			t += copy;
		}
		return t + seeded.substr(from);
	};

	writeFile(w.file, fileWith(acct::kMaxAccounts - 1));
	std::string error;
	CHECK(w.accounts.load(error));
	CHECK(w.accounts.entries().size() == acct::kMaxAccounts);
	CHECK(refused(ask(admin, acct::kCreate, acct::buildRecord(record("onemore"))), err::kDenied));
	CHECK(contains(w.hub.lines.back(), "most accounts"));
	CHECK(!w.accounts.add("onemore", "", "pw", acct::kUserClass, error));
	CHECK(deleted(ask(admin, acct::kDelete, bytesOf("aaa7")), "aaa7"));
	CHECK(done(ask(admin, acct::kCreate, acct::buildRecord(record("onemore")))));
	CHECK(w.accounts.entries().size() == acct::kMaxAccounts);

	writeFile(w.file, fileWith(acct::kMaxAccounts));
	Accounts tooMany(w.file);
	CHECK(!tooMany.load(error));
	CHECK(contains(error, "more than " + std::to_string(acct::kMaxAccounts) + " accounts"));

	// The fullest list fits in one frame, and one more row would not.
	std::vector<Accounts::Entry> fullest(acct::kMaxAccounts);
	for (Accounts::Entry &e : fullest) {
		e.account.login = std::string(acct::kLoginMax, 'l');
		e.account.realName = std::string(acct::kTextMax, 'r');
	}
	CHECK(acct::buildAccountList(fullest).size() <= kMaxControlPayload);
	fullest.push_back(fullest.back());
	CHECK(acct::buildAccountList(fullest).size() > kMaxControlPayload);
}

void testPlaceholders()
{
	World w("placeholder");
	FakeSession &admin = w.admin();
	acct::Record zeros = record("nokey");
	zeros.key = MasterKey{};
	CHECK(done(ask(admin, acct::kCreate, acct::buildRecord(zeros))));
	acct::Record masked = record("masked");
	masked.key = maskedKey();
	CHECK(done(ask(admin, acct::kCreate, acct::buildRecord(masked))));
	CHECK(!w.accounts.find("nokey") && w.accounts.exact("nokey"));
	CHECK(!w.accounts.find("masked") && w.accounts.exact("masked"));
	CHECK(info(admin, "nokey").record.key == maskedKey());
	CHECK(acct::isPlaceholderKey(MasterKey{}));
	CHECK(acct::isPlaceholderKey(maskedKey()));
	MasterKey two{};
	two[0] = 2;
	CHECK(!acct::isPlaceholderKey(two));
	MasterKey late = maskedKey();
	late[31] = 1;
	CHECK(!acct::isPlaceholderKey(late));
	CHECK(!acct::isPlaceholderKey(kGuestKey));

	acct::Record give = record("nokey");
	give.key = masterKey("now");
	give.fourth = "nokey";
	CHECK(done(ask(admin, acct::kSet, acct::buildRecord(give))));
	CHECK(w.accounts.find("nokey")->key == masterKey("now"));
}

void testMalformed()
{
	World w("malformed");
	FakeSession &admin = w.admin();
	w.make(record("target"));
	const std::string before = readFile(w.file);

	acct::Record full = record("newcomer");
	full.comments = "c";
	full.fourth = "target";
	const Bytes good = acct::buildRecord(full);
	for (std::size_t n = 0; n < good.size(); n++) {
		const Bytes cut(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(n));
		CHECK(refused(ask(admin, acct::kCreate, cut), err::kInvalid));
		CHECK(refused(ask(admin, acct::kSet, cut), err::kInvalid));
	}
	CHECK(readFile(w.file) == before);
	CHECK(done(ask(admin, acct::kSet, good)));
	CHECK(w.accounts.exact("newcomer") && !w.accounts.exact("target"));
	full.login = "target";
	full.fourth = "newcomer";
	CHECK(done(ask(admin, acct::kSet, acct::buildRecord(full))));
	w.hub.accountsChangedCalls = 0;
	const std::string again = readFile(w.file);
	CHECK(refused(ask(admin, acct::kCreate, Bytes(acct::kRecordHead, 0)), err::kInvalid));
	Bytes overrun = good;
	overrun[0x7b] = 0xff;
	CHECK(refused(ask(admin, acct::kCreate, overrun), err::kInvalid));
	CHECK(refused(ask(admin, acct::kSet, overrun), err::kInvalid));
	CHECK(readFile(w.file) == again);

	acct::ClassChange c;
	c.id = 3;
	c.name = "Fine";
	const Bytes setClass = acct::buildSetClass(c, "admin");
	for (std::size_t n = 0; n < acct::kClassInfoHead + 4; n++) {
		const Bytes cut(setClass.begin(), setClass.begin() + static_cast<std::ptrdiff_t>(n));
		CHECK(refused(ask(admin, acct::kSetClass, cut), err::kInvalid));
	}
	Bytes longName = setClass;
	longName[0x34] = 200;
	CHECK(refused(ask(admin, acct::kSetClass, longName), err::kInvalid));
	CHECK(readFile(w.file) == again);
	CHECK(w.hub.accountsChangedCalls == 0);

	CHECK(refused(ask(admin, acct::kGetClass, Bytes()), err::kInvalid));
	CHECK(succeeded(acct::kGetClass, ask(admin, acct::kGetClass, Bytes{1, 2, 3, 4})));
	CHECK(refused(ask(admin, acct::kGet, Bytes()), err::kNoSuch));
	CHECK(refused(ask(admin, acct::kDelete, Bytes()), err::kNoSuch));
	CHECK(refused(ask(admin, acct::kChangePassword, Bytes(64, 7)), err::kInvalid));
	CHECK(succeeded(acct::kGetClassList, ask(admin, acct::kGetClassList, Bytes(100, 1))));
}

void testRange()
{
	World w("range");
	FakeSession &admin = w.admin();
	const std::uint32_t ours[] = {502, 504, 505, 507, 508, 509, 511, 512, 550};
	for (std::uint32_t type = 0; type < 1200; type++) {
		Request r;
		r.ref = 7;
		r.type = type;
		const Bytes payload{0};
		r.payload = View(payload);
		admin.take();
		const bool taken = handleAccounts(admin, r);
		const bool expected = std::find(std::begin(ours), std::end(ours), type) != std::end(ours);
		CHECK(taken == expected);
		if (!taken)
			CHECK(admin.sent.empty());
	}
}

} // namespace

int main()
{
	const char *tmp = std::getenv("TMPDIR");
	std::string base = std::string(tmp && *tmp ? tmp : "/tmp") + "/kdx-accounts-XXXXXX";
	std::vector<char> name(base.begin(), base.end());
	name.push_back('\0');
	CHECK(mkdtemp(name.data()));
	gScratch = name.data();

	testStock();
	testEffective();
	testVectors();
	testRecordsThroughCreate();
	testGates();
	testCreateGetList();
	testSetAccount();
	testProtection();
	testDelete();
	testPassword();
	testClasses();
	testNotifications();
	testOperator();
	testFile();
	testShared();
	testUnwritable();
	testCap();
	testPlaceholders();
	testMalformed();
	testRange();

	removeTree(gScratch);
	CHECK(!exists(gScratch));
	std::printf("srv_accounts: all passed\n");
	return 0;
}
