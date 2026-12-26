// Known-answer and round-trip tests for the handshake messages.
//
// net-vectors.txt kinds not covered here:
//   tokinput   buildToken does not expose the hash input.
//   frame_refused  the API takes multiples of 4 of at least 4 bytes; the
//              refused sizes (0 to 3) are outside its contract.
//   opener, openerkind  shapes the API cannot express (DCC, voice, a login
//              padded beyond its natural length) are counted and skipped.
// All other kinds in the file belong to other tests.

#include "bytes.hpp"
#include "cipher.hpp"
#include "handshake.hpp"
#include "sha1.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

using namespace kdx;

#define CHECK(cond)                                                                      \
	do {                                                                             \
		if (!(cond)) {                                                           \
			std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
			std::exit(1);                                                    \
		}                                                                        \
	} while (0)

static bool g_vecOk = true;
static int g_failedVectors = 0;

static std::string hexOf(const std::uint8_t *p, std::size_t n)
{
	static const char digits[] = "0123456789abcdef";
	if (n == 0)
		return "-";
	std::string s;
	for (std::size_t i = 0; i < n; i++) {
		s.push_back(digits[p[i] >> 4]);
		s.push_back(digits[p[i] & 15]);
	}
	return s;
}

static std::string hexOf(const Bytes &b) { return hexOf(b.data(), b.size()); }

static int nibble(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	std::fprintf(stderr, "bad hex digit '%c'\n", c);
	std::exit(1);
}

static Bytes unhex(const std::string &s)
{
	Bytes b;
	if (s == "-")
		return b;
	CHECK(s.size() % 2 == 0);
	for (std::size_t i = 0; i < s.size(); i += 2)
		b.push_back(static_cast<std::uint8_t>(nibble(s[i]) << 4 | nibble(s[i + 1])));
	return b;
}

static std::uint64_t dec(const std::string &s)
{
	CHECK(!s.empty() && s.find_first_not_of("0123456789") == std::string::npos);
	return std::strtoull(s.c_str(), nullptr, 10);
}

static std::string textOf(const std::string &hex)
{
	const Bytes b = unhex(hex);
	return std::string(b.begin(), b.end());
}

static void expectHex(const char *kind, int line, const char *what, const std::string &expected,
                      const std::string &actual)
{
	if (expected == actual)
		return;
	g_vecOk = false;
	std::fprintf(stderr, "FAIL %s line %d %s\n  expected %s\n  actual   %s\n", kind, line, what,
	             expected.c_str(), actual.c_str());
}

static void expectNum(const char *kind, int line, const char *what, std::uint64_t expected,
                      std::uint64_t actual)
{
	if (expected == actual)
		return;
	g_vecOk = false;
	std::fprintf(stderr, "FAIL %s line %d %s\n  expected %llu\n  actual   %llu\n", kind, line,
	             what, static_cast<unsigned long long>(expected),
	             static_cast<unsigned long long>(actual));
}

struct Record {
	int line;
	std::vector<std::string> f;
};

typedef std::map<std::string, std::vector<Record>> Vectors;

static Vectors loadVectors(const char *path)
{
	std::ifstream in(path);
	if (!in) {
		std::fprintf(stderr, "cannot open %s\n", path);
		std::exit(1);
	}
	Vectors all;
	std::string text;
	int line = 0;
	while (std::getline(in, text)) {
		line++;
		std::istringstream words(text);
		Record r;
		r.line = line;
		std::string w;
		while (words >> w)
			r.f.push_back(w);
		if (r.f.empty() || r.f[0][0] == '#')
			continue;
		all[r.f[0]].push_back(r);
	}
	return all;
}

static const std::vector<Record> &vectorsOf(const Vectors &all, const char *kind)
{
	auto it = all.find(kind);
	if (it == all.end()) {
		std::fprintf(stderr, "no vectors of kind %s\n", kind);
		std::exit(1);
	}
	return it->second;
}

struct Tally {
	const char *kind;
	int total = 0, passed = 0, skipped = 0;
	explicit Tally(const char *k) : kind(k) {}
	void begin() { g_vecOk = true; }
	void end()
	{
		total++;
		if (g_vecOk)
			passed++;
		else
			g_failedVectors++;
	}
	void report() const
	{
		std::printf("%-12s %d/%d passed", kind, passed, total);
		if (skipped)
			std::printf(", %d skipped", skipped);
		std::printf("\n");
		if (total + skipped == 0) {
			std::fprintf(stderr, "no vectors of kind %s\n", kind);
			std::exit(1);
		}
	}
};

static MasterKey keyOf(const std::string &hex)
{
	const Bytes b = unhex(hex);
	CHECK(b.size() == 32);
	MasterKey k;
	std::copy(b.begin(), b.end(), k.begin());
	return k;
}

static hs::Words wordsAt(const Record &r, std::size_t i)
{
	return {static_cast<std::uint32_t>(dec(r.f.at(i))), static_cast<std::uint32_t>(dec(r.f.at(i + 1))),
	        static_cast<std::uint32_t>(dec(r.f.at(i + 2)))};
}

static constexpr std::uint32_t kSeqMask = 0x201F7790;

// ------------------------------------------------------------ vectors

static void vectorTests()
{
	const Vectors all = loadVectors(KDX_TEST_DATA "/net-vectors.txt");

	Tally fr("frame");
	for (const Record &r : vectorsOf(all, "frame")) {
		fr.begin();
		Bytes m = unhex(r.f.at(1));
		CHECK(m.size() >= 4 && m.size() % 4 == 0);
		hs::scramble(m.data(), m.size(), static_cast<std::uint32_t>(dec(r.f.at(2))));
		expectHex("frame", r.line, "framed", r.f.at(3), hexOf(m));
		fr.end();
	}
	fr.report();

	Tally ft("frametoken");
	for (const Record &r : vectorsOf(all, "frametoken")) {
		ft.begin();
		const Bytes plain = unhex(r.f.at(1));
		Bytes m = plain;
		hs::scrambleToken(m.data(), m.size());
		expectHex("frametoken", r.line, "framed", r.f.at(2), hexOf(m));
		expectHex("frametoken", r.line, "dword 0 kept", hexOf(plain.data(), 4), hexOf(m.data(), 4));
		ft.end();
	}
	ft.report();

	Tally fref("frame_refused");
	fref.skipped = static_cast<int>(vectorsOf(all, "frame_refused").size());
	fref.report();

	Tally df("deframe");
	for (const Record &r : vectorsOf(all, "deframe")) {
		df.begin();
		const Bytes framed = unhex(r.f.at(1));
		Bytes m = framed;
		hs::unscramble(m.data(), m.size());
		expectHex("deframe", r.line, "plain", r.f.at(2), hexOf(m));
		expectNum("deframe", r.line, "sequence word", dec(r.f.at(3)),
		          loadBe32(framed.data()) ^ kSeqMask);
		df.end();
	}
	df.report();

	Tally op("opener");
	for (const Record &r : vectorsOf(all, "opener")) {
		const std::string login = textOf(r.f.at(1));
		const std::uint32_t version = static_cast<std::uint32_t>(dec(r.f.at(2)));
		const std::uint32_t field20 = static_cast<std::uint32_t>(dec(r.f.at(3)));
		const std::size_t fieldLen = static_cast<std::size_t>(dec(r.f.at(4)));
		const std::uint32_t marker = static_cast<std::uint32_t>(dec(r.f.at(5)));
		const std::size_t n = login.size();
		hs::OpenerSpec spec;
		spec.demand = field20;
		bool expressible;
		if (marker != 0) {
			expressible = n == 0 && version == hs::kVersionField8 && fieldLen == 8;
			spec.userId = marker;
		} else {
			expressible = n >= hs::kLoginMin && n <= hs::kLoginMax &&
			              version == (hs::kVersionCaller | static_cast<std::uint32_t>(n)) &&
			              fieldLen == std::max<std::size_t>(4, round4(n));
			spec.login = login;
		}
		if (!expressible) {
			op.skipped++;
			continue;
		}
		op.begin();
		expectHex("opener", r.line, "message", r.f.at(10), hexOf(hs::buildOpener(spec, wordsAt(r, 7))));
		op.end();
	}
	op.report();

	Tally ok("openerkind");
	for (const Record &r : vectorsOf(all, "openerkind")) {
		const std::string &kind = r.f.at(1);
		hs::OpenerSpec spec;
		if (kind == "login") {
			spec.login = textOf(r.f.at(2));
			spec.demand = hs::kDemandLogin;
		} else if (kind == "transfer") {
			spec.userId = static_cast<std::uint32_t>(dec(r.f.at(2)));
			spec.demand = hs::kDemandTransfer;
		} else {
			ok.skipped++;
			continue;
		}
		ok.begin();
		expectHex("openerkind", r.line, "message", r.f.at(6), hexOf(hs::buildOpener(spec, wordsAt(r, 3))));
		ok.end();
	}
	ok.report();

	Tally orf("opener_refused");
	for (const Record &r : vectorsOf(all, "opener_refused")) {
		orf.begin();
		hs::OpenerSpec spec;
		spec.login = textOf(r.f.at(1));
		expectNum("opener_refused", r.line, "message length", 0,
		          hs::buildOpener(spec, hs::Words{1, 2, 3}).size());
		orf.end();
	}
	orf.report();

	Tally ch("challenge");
	for (const Record &r : vectorsOf(all, "challenge")) {
		ch.begin();
		const Bytes plain = unhex(r.f.at(1));
		const auto c = hs::parseChallenge(plain.data(), plain.size());
		expectNum("challenge", r.line, "parsed", 1, c.has_value());
		if (c) {
			expectNum("challenge", r.line, "version", dec(r.f.at(4)), c->version);
			expectNum("challenge", r.line, "word 0", dec(r.f.at(6)), c->words[0]);
			expectNum("challenge", r.line, "word 1", dec(r.f.at(7)), c->words[1]);
			expectNum("challenge", r.line, "word 2", dec(r.f.at(8)), c->words[2]);
			expectNum("challenge", r.line, "story position", dec(r.f.at(9)), c->storyPos);
		}
		expectNum("challenge", r.line, "35 bytes refused", 0,
		          hs::parseChallenge(plain.data(), plain.size() - 1).has_value());
		ch.end();
	}
	ch.report();

	const View story = hs::story();
	Tally sl("storylen");
	sl.begin();
	expectNum("storylen", vectorsOf(all, "storylen")[0].line, "length", dec(vectorsOf(all, "storylen")[0].f.at(1)),
	          story.size());
	expectNum("storylen", 0, "storyPosMax", story.size() - hs::kStorySliceLen, hs::storyPosMax());
	sl.end();
	sl.report();

	Tally ss("storysha");
	ss.begin();
	const Sha1Digest d = sha1(story.data(), story.size());
	expectHex("storysha", vectorsOf(all, "storysha")[0].line, "sha1", vectorsOf(all, "storysha")[0].f.at(1),
	          hexOf(d.data(), d.size()));
	ss.end();
	ss.report();

	Tally st("story");
	for (const Record &r : vectorsOf(all, "story")) {
		st.begin();
		const std::size_t pos = static_cast<std::size_t>(dec(r.f.at(1)));
		if (pos > hs::storyPosMax()) {
			expectNum("story", r.line, "position within storyPosMax", 1, 0);
		} else {
			expectHex("story", r.line, "slice", r.f.at(2),
			          hexOf(story.data() + pos, hs::kStorySliceLen));
		}
		st.end();
	}
	st.report();

	Tally tk("token");
	for (const Record &r : vectorsOf(all, "token")) {
		tk.begin();
		const MasterKey key = keyOf(r.f.at(1));
		const Cipher cipher(key);
		const auto t = hs::buildToken(key, cipher, wordsAt(r, 2),
		                              static_cast<std::size_t>(dec(r.f.at(5))));
		expectHex("token", r.line, "message", r.f.at(6), hexOf(t.data(), t.size()));
		tk.end();
	}
	tk.report();

	std::printf("tokinput     skipped (hash input not exposed)\n");
}

// -------------------------------------------------------- round trips

static void answeringSide()
{
	const hs::Words words = {0x01020304u, 0xF0E0D0C0u, 0x80000001u};
	const std::string logins[] = {"abc", "bob", "abcd", "abcde", "administrator",
	                              std::string(30, 'q'), std::string(31, 'x')};
	for (const std::string &login : logins) {
		hs::OpenerSpec spec;
		spec.login = login;
		Bytes m = hs::buildOpener(spec, words);
		CHECK(!m.empty());
		hs::scramble(m.data(), m.size(), 7);
		const auto rest = hs::openerRestLen(m.data());
		CHECK(rest && *rest == m.size() - hs::kOpenerBase);
		hs::unscramble(m.data(), m.size());
		const auto o = hs::parseOpener(m.data(), m.size());
		CHECK(o);
		CHECK(o->login == login);
		CHECK(o->words == words);
		CHECK(o->demand == hs::kDemandLogin);
		CHECK(o->userId == 0);
		CHECK((o->version & 0xFF) == login.size());
		CHECK(!hs::parseOpener(m.data(), m.size() - 1));
	}
	for (std::uint32_t id : {1u, 975u, 0x01020304u, 0xFFFFFFFFu}) {
		hs::OpenerSpec spec;
		spec.userId = id;
		spec.demand = hs::kDemandTransfer;
		Bytes m = hs::buildOpener(spec, words);
		CHECK(!m.empty());
		hs::scramble(m.data(), m.size(), 0x12345678);
		const auto rest = hs::openerRestLen(m.data());
		CHECK(rest && *rest == m.size() - hs::kOpenerBase);
		hs::unscramble(m.data(), m.size());
		const auto o = hs::parseOpener(m.data(), m.size());
		CHECK(o);
		CHECK(o->login.empty());
		CHECK(o->userId == id);
		CHECK(o->words == words);
		CHECK(o->demand == hs::kDemandTransfer);
	}
	{
		Bytes junk(hs::kOpenerBase, 0x55);
		CHECK(!hs::openerRestLen(junk.data()));
		CHECK(!hs::parseOpener(junk.data(), junk.size()));
	}

	for (std::size_t len : {0u, 1u, 2u, 32u, 33u, 100u}) {
		hs::OpenerSpec spec;
		spec.login = std::string(len, 'a');
		CHECK(hs::buildOpener(spec, words).empty());
	}
	for (std::size_t len : {3u, 31u}) {
		hs::OpenerSpec spec;
		spec.login = std::string(len, 'a');
		CHECK(!hs::buildOpener(spec, words).empty());
	}

	for (std::size_t pos : {std::size_t(0), std::size_t(517), std::size_t(1719), hs::storyPosMax()}) {
		const auto c = hs::buildChallenge(hs::kVersionServer, words, pos);
		Bytes m(c.begin(), c.end());
		hs::scramble(m.data(), m.size(), 3);
		hs::unscramble(m.data(), m.size());
		const auto p = hs::parseChallenge(m.data(), m.size());
		CHECK(p);
		CHECK(p->version == hs::kVersionServer);
		CHECK(p->words == words);
		CHECK(p->storyPos == pos);
	}

	const MasterKey key = masterKey("hunter2");
	const MasterKey other = masterKey("hunter3");
	const Cipher cipher(key), otherCipher(other);
	const hs::Words peer = {11, 22, 33};
	const hs::Words peer2 = {11, 22, 34};
	const auto token = hs::buildToken(key, cipher, peer, 517);
	CHECK(token[40] == hs::kSubtypeToken);
	CHECK(hs::checkToken(token.data(), key, cipher, peer, 517) == hs::TokenCheck::Ok);
	CHECK(hs::checkToken(token.data(), other, otherCipher, peer, 517) == hs::TokenCheck::WrongKey);
	CHECK(hs::checkToken(token.data(), key, cipher, peer2, 517) == hs::TokenCheck::WrongKey);
	CHECK(hs::checkToken(token.data(), key, cipher, peer, 518) == hs::TokenCheck::WrongStory);
	CHECK(hs::checkToken(token.data(), key, cipher, peer, 0) == hs::TokenCheck::WrongStory);

	Bytes t(token.begin(), token.end());
	hs::scrambleToken(t.data(), t.size());
	CHECK(std::equal(t.begin(), t.begin() + 4, token.begin()));
	hs::unscramble(t.data(), t.size());
	CHECK(std::equal(t.begin(), t.end(), token.begin()));

	const auto refusal = hs::buildRefusal(hs::kVersionServer);
	CHECK(refusal[40] == hs::kSubtypeRefused);
	CHECK(loadBe32(refusal.data() + 12) == hs::kVersionServer);

	std::printf("round trips  passed\n");
}

int main()
{
	vectorTests();
	answeringSide();
	if (g_failedVectors) {
		std::fprintf(stderr, "%d vector(s) failed\n", g_failedVectors);
		return 1;
	}
	std::printf("all passed\n");
	return 0;
}
