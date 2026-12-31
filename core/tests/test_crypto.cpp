// Known-answer tests for Twofish, SHA-1, the key derivation, the frame layer
// and the text helpers.
//
// proto-vectors.txt kinds ctx, state and rk are skipped on purpose: they
// describe the internal key-schedule layout of the Rust cipher, which this
// implementation does not share. The kind block checks the cipher end to end.

#include "bytes.hpp"
#include "cipher.hpp"
#include "frame.hpp"
#include "sha1.hpp"
#include "twofish.h"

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

static std::map<std::string, std::vector<Record>> loadVectors(const char *path)
{
	std::ifstream in(path);
	if (!in) {
		std::fprintf(stderr, "cannot open %s\n", path);
		std::exit(1);
	}
	std::map<std::string, std::vector<Record>> all;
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

static int g_failedVectors = 0;

struct Tally {
	const char *kind;
	int total = 0, passed = 0;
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
	void report(std::size_t expectedCount = 1) const
	{
		std::printf("%-8s %d/%d passed\n", kind, passed, total);
		if (total < static_cast<int>(expectedCount)) {
			std::fprintf(stderr, "no vectors of kind %s\n", kind);
			std::exit(1);
		}
	}
};

static const std::vector<Record> &vectorsOf(const std::map<std::string, std::vector<Record>> &all,
                                            const char *kind)
{
	auto it = all.find(kind);
	if (it == all.end()) {
		std::fprintf(stderr, "no vectors of kind %s\n", kind);
		std::exit(1);
	}
	return it->second;
}

static MasterKey keyOf(const std::string &hex)
{
	const Bytes b = unhex(hex);
	CHECK(b.size() == 32);
	MasterKey k;
	std::copy(b.begin(), b.end(), k.begin());
	return k;
}

// Deterministic generator, independent of the standard library.
struct Rng {
	std::uint32_t s;
	explicit Rng(std::uint32_t seed) : s(seed) {}
	std::uint32_t next()
	{
		s ^= s << 13;
		s ^= s >> 17;
		s ^= s << 5;
		return s;
	}
	std::size_t below(std::size_t n) { return next() % n; }
};

static Bytes randomBytes(Rng &rng, std::size_t n)
{
	Bytes b(n);
	for (auto &x : b)
		x = static_cast<std::uint8_t>(rng.next() >> 11);
	return b;
}

// ---------------------------------------------------------------- Twofish

static void twofishKnownAnswers()
{
	struct Case {
		const char *key;
		const char *cipher;
	};
	const Case cases[] = {
	    {"00000000000000000000000000000000", "9f589f5cf6122c32b6bfec2f2ae8c35a"},
	    {"0123456789abcdeffedcba98765432100011223344556677", "cfd1d2e5a9be9cdf501f13b892bd2248"},
	    {"0123456789abcdeffedcba987654321000112233445566778899aabbccddeeff",
	     "37527be0052334b89f0cfccae87cfa20"},
	    {"0000000000000000000000000000000000000000000000000000000000000000",
	     "57ff739d4dc92c1bd7fc01700cc8216f"},
	};
	for (const Case &c : cases) {
		const Bytes key = unhex(c.key);
		kdx_twofish_ctx ctx;
		CHECK(kdx_twofish_setkey(&ctx, key.data(), key.size()) == 0);
		std::uint8_t block[16] = {0}, back[16];
		kdx_twofish_encrypt(&ctx, block, block, 1);
		const std::string got = hexOf(block, 16);
		if (got != c.cipher) {
			std::fprintf(stderr, "FAIL twofish key %s\n  expected %s\n  actual   %s\n", c.key,
			             c.cipher, got.c_str());
			g_failedVectors++;
		}
		kdx_twofish_decrypt(&ctx, back, block, 1);
		const std::string zeros = hexOf(back, 16);
		if (zeros != "00000000000000000000000000000000") {
			std::fprintf(stderr, "FAIL twofish decrypt key %s\n  expected zeros\n  actual   %s\n",
			             c.key, zeros.c_str());
			g_failedVectors++;
		}
	}
	std::printf("twofish  %zu known answers run\n", sizeof cases / sizeof cases[0]);
}

static void twofishApi()
{
	kdx_twofish_ctx ctx;
	const std::uint8_t k20[20] = {1};
	CHECK(kdx_twofish_setkey(&ctx, k20, 20) == -1);

	Rng rng(0x12345678);
	const Bytes key = randomBytes(rng, 32);
	CHECK(kdx_twofish_setkey(&ctx, key.data(), 32) == 0);

	const std::size_t blocks = 7;
	const Bytes plain = randomBytes(rng, blocks * 16);
	Bytes bulk(plain.size()), single(plain.size());
	kdx_twofish_encrypt(&ctx, bulk.data(), plain.data(), blocks);
	for (std::size_t i = 0; i < blocks; i++)
		kdx_twofish_encrypt(&ctx, single.data() + 16 * i, plain.data() + 16 * i, 1);
	CHECK(bulk == single);
	CHECK(bulk != plain);

	Bytes inPlace = plain;
	kdx_twofish_encrypt(&ctx, inPlace.data(), inPlace.data(), blocks);
	CHECK(inPlace == bulk);
	kdx_twofish_decrypt(&ctx, inPlace.data(), inPlace.data(), blocks);
	CHECK(inPlace == plain);

	Bytes dec(plain.size());
	kdx_twofish_decrypt(&ctx, dec.data(), bulk.data(), blocks);
	CHECK(dec == plain);

	for (std::size_t len : {16u, 24u, 32u}) {
		CHECK(kdx_twofish_setkey(&ctx, key.data(), len) == 0);
		Bytes a = plain;
		kdx_twofish_encrypt(&ctx, a.data(), a.data(), blocks);
		kdx_twofish_decrypt(&ctx, a.data(), a.data(), blocks);
		CHECK(a == plain);
	}
	std::printf("twofish  api checks passed\n");
}

// ----------------------------------------------------- proto-vectors.txt

static void protoVectors()
{
	const auto all = loadVectors(KDX_TEST_DATA "/proto-vectors.txt");

	Tally sha("sha1");
	for (const Record &r : vectorsOf(all, "sha1")) {
		sha.begin();
		const Bytes in = unhex(r.f.at(1));
		const Sha1Digest d = sha1(in.data(), in.size());
		expectHex("sha1", r.line, "digest", r.f.at(2), hexOf(d.data(), d.size()));
		sha.end();
	}
	sha.report();

	Tally fnv("fnv1");
	for (const Record &r : vectorsOf(all, "fnv1")) {
		fnv.begin();
		const Bytes in = unhex(r.f.at(1));
		expectNum("fnv1", r.line, "hash", dec(r.f.at(2)), fnv1(in.data(), in.size()));
		fnv.end();
	}
	fnv.report();

	Tally master("master");
	for (const Record &r : vectorsOf(all, "master")) {
		master.begin();
		const Bytes pw = unhex(r.f.at(1));
		const MasterKey k = masterKey(std::string(pw.begin(), pw.end()));
		expectHex("master", r.line, "key", r.f.at(2), hexOf(k.data(), k.size()));
		master.end();
	}
	master.report();
	expectHex("master", 0, "guest key", hexOf(masterKey("").data(), 32),
	          hexOf(kGuestKey.data(), 32));

	Tally header("header");
	for (const Record &r : vectorsOf(all, "header")) {
		header.begin();
		const Bytes plain = unhex(r.f.at(1));
		const Bytes wire = unhex(r.f.at(2));
		CHECK(plain.size() == 16 && wire.size() == 16);
		FrameHeader h;
		h.ref = loadBe32(plain.data());
		h.type = loadBe32(plain.data() + 4);
		h.counter = loadBe16(plain.data() + 8);
		h.length = static_cast<std::uint64_t>(loadBe16(plain.data() + 10)) << 32 |
		           loadBe32(plain.data() + 12);
		std::uint8_t out[16];
		scrambleHeader(h, out);
		expectHex("header", r.line, "scramble", r.f.at(2), hexOf(out, 16));
		const FrameHeader u = unscrambleHeader(wire.data());
		expectNum("header", r.line, "unscramble ref", h.ref, u.ref);
		expectNum("header", r.line, "unscramble type", h.type, u.type);
		expectNum("header", r.line, "unscramble counter", h.counter, u.counter);
		expectNum("header", r.line, "unscramble length", h.length, u.length);
		header.end();
	}
	header.report();

	// framePadding takes at most 15 bytes; longer vectors are compared on
	// their first 15 bytes only.
	Tally lcg("lcg");
	int lcgLong = 0;
	for (const Record &r : vectorsOf(all, "lcg")) {
		lcg.begin();
		const std::uint32_t ref = static_cast<std::uint32_t>(dec(r.f.at(1)));
		const std::size_t n = static_cast<std::size_t>(dec(r.f.at(2)));
		const Bytes want = unhex(r.f.at(3));
		CHECK(want.size() == n);
		const std::size_t m = n > 15 ? 15 : n;
		if (n > 15)
			lcgLong++;
		Bytes got(m);
		framePadding(ref, got.data(), m);
		expectHex("lcg", r.line, "padding", hexOf(want.data(), m), hexOf(got));
		lcg.end();
	}
	lcg.report();
	std::printf("         (%d of them longer than 15 bytes, compared on a 15-byte prefix)\n",
	            lcgLong);

	Tally block("block");
	for (const Record &r : vectorsOf(all, "block")) {
		block.begin();
		const Cipher c(keyOf(r.f.at(1)));
		Bytes b = unhex(r.f.at(2));
		CHECK(b.size() == 16);
		c.encrypt(b.data(), 1);
		expectHex("block", r.line, "encrypt", r.f.at(3), hexOf(b));
		c.decrypt(b.data(), 1);
		expectHex("block", r.line, "decrypt", r.f.at(2), hexOf(b));
		block.end();
	}
	block.report();

	struct Collect : FrameSink {
		std::vector<FrameHeader> headers;
		Bytes payload;
		int bodyCalls = 0, lasts = 0;
		bool frameHeader(const FrameHeader &h) override
		{
			headers.push_back(h);
			return true;
		}
		bool frameBody(const std::uint8_t *d, std::size_t n, bool last) override
		{
			bodyCalls++;
			if (n)
				payload.insert(payload.end(), d, d + n);
			if (last)
				lasts++;
			return true;
		}
	};

	Tally frame("frame");
	for (const Record &r : vectorsOf(all, "frame")) {
		frame.begin();
		const Cipher c(keyOf(r.f.at(1)));
		FrameHeader h;
		h.type = static_cast<std::uint32_t>(dec(r.f.at(2)));
		h.ref = static_cast<std::uint32_t>(dec(r.f.at(3)));
		h.counter = static_cast<std::uint16_t>(dec(r.f.at(4)));
		const Bytes payload = unhex(r.f.at(5));
		const Bytes wire = encodeFrame(c, h, payload.data(), payload.size());
		expectHex("frame", r.line, "encode", r.f.at(6), hexOf(wire));

		const Bytes want = unhex(r.f.at(6));
		Collect sink;
		FrameDecoder dec2(c);
		const bool ok = dec2.feed(want.data(), want.size(), sink);
		expectNum("frame", r.line, "feed result", 1, ok);
		expectNum("frame", r.line, "header count", 1, sink.headers.size());
		if (sink.headers.size() == 1) {
			expectNum("frame", r.line, "decoded ref", h.ref, sink.headers[0].ref);
			expectNum("frame", r.line, "decoded type", h.type, sink.headers[0].type);
			expectNum("frame", r.line, "decoded counter", h.counter, sink.headers[0].counter);
			expectNum("frame", r.line, "decoded length", payload.size(),
			          sink.headers[0].length);
		}
		expectHex("frame", r.line, "decoded payload", hexOf(payload), hexOf(sink.payload));
		expectNum("frame", r.line, "last count", 1, sink.lasts);
		expectNum("frame", r.line, "midFrame after frame", 0, dec2.midFrame());
		frame.end();
	}
	frame.report();
}

// ------------------------------------------------------- FrameDecoder

struct Recorder : FrameSink {
	struct Frame {
		FrameHeader header;
		Bytes payload;
		int bodyCalls = 0, lasts = 0;
		bool lastWasFinal = true;
		std::size_t zeroSized = 0;
	};
	std::vector<Frame> frames;
	int failHeaderAt = -1; // zero-based header index that returns false
	int failBodyAt = -1;   // zero-based body call overall that returns false
	int bodyCalls = 0;
	bool frameHeader(const FrameHeader &h) override
	{
		if (static_cast<int>(frames.size()) == failHeaderAt) {
			frames.emplace_back();
			frames.back().header = h;
			return false;
		}
		frames.emplace_back();
		frames.back().header = h;
		return true;
	}
	bool frameBody(const std::uint8_t *d, std::size_t n, bool last) override
	{
		CHECK(!frames.empty());
		Frame &f = frames.back();
		if (f.lasts)
			f.lastWasFinal = false;
		f.bodyCalls++;
		if (n == 0)
			f.zeroSized++;
		if (n)
			f.payload.insert(f.payload.end(), d, d + n);
		if (last)
			f.lasts++;
		return bodyCalls++ != failBodyAt;
	}
};

static const std::size_t kLens[] = {0, 1, 15, 16, 17, 4096, 70000};

static void decoderBehaviour()
{
	Rng rng(0xC0FFEE01);
	const Cipher cipher(keyOf("74913f5cd5f61ec0bcfdb775414c2fb3d161b62074913f5cd5f61ec022feae01"));

	std::vector<Bytes> payloads;
	Bytes stream;
	std::vector<std::size_t> boundaries;
	for (std::size_t i = 0; i < sizeof kLens / sizeof kLens[0]; i++) {
		payloads.push_back(randomBytes(rng, kLens[i]));
		FrameHeader h;
		h.ref = 1000 + static_cast<std::uint32_t>(i);
		h.type = 200 + static_cast<std::uint32_t>(i);
		h.counter = static_cast<std::uint16_t>(i & 1);
		const Bytes w = encodeFrame(cipher, h, payloads[i].data(), payloads[i].size());
		stream.insert(stream.end(), w.begin(), w.end());
		boundaries.push_back(stream.size());
	}

	auto verify = [&](const Recorder &rec, const char *mode) {
		if (rec.frames.size() != payloads.size()) {
			std::fprintf(stderr, "%s: %zu frames, expected %zu\n", mode, rec.frames.size(),
			             payloads.size());
			std::exit(1);
		}
		for (std::size_t i = 0; i < payloads.size(); i++) {
			const auto &f = rec.frames[i];
			if (f.header.ref != 1000 + i || f.header.type != 200 + i ||
			    f.header.counter != (i & 1) || f.header.length != payloads[i].size() ||
			    f.payload != payloads[i] || f.lasts != 1 || !f.lastWasFinal) {
				std::fprintf(stderr, "%s: frame %zu (payload %zu bytes) differs\n", mode, i,
				             payloads[i].size());
				std::exit(1);
			}
			if (payloads[i].empty() && (f.bodyCalls != 1 || f.zeroSized != 1)) {
				std::fprintf(stderr, "%s: empty frame gave %d body calls\n", mode,
				             f.bodyCalls);
				std::exit(1);
			}
		}
	};

	{
		Recorder rec;
		FrameDecoder d(cipher);
		CHECK(!d.midFrame());
		CHECK(d.feed(stream.data(), stream.size(), rec));
		CHECK(!d.midFrame());
		verify(rec, "one call");
	}
	{
		Recorder rec;
		FrameDecoder d(cipher);
		std::size_t next = 0;
		for (std::size_t i = 0; i < stream.size(); i++) {
			CHECK(d.feed(&stream[i], 1, rec));
			const bool boundary = next < boundaries.size() && boundaries[next] == i + 1;
			if (boundary)
				next++;
			if (d.midFrame() == boundary) {
				std::fprintf(stderr, "midFrame() = %d after %zu bytes, boundary %d\n",
				             d.midFrame(), i + 1, boundary);
				std::exit(1);
			}
		}
		verify(rec, "byte by byte");
	}
	for (int round = 0; round < 5; round++) {
		Recorder rec;
		FrameDecoder d(cipher);
		std::size_t pos = 0;
		const std::size_t cap = round == 0 ? 20 : round == 1 ? 300 : round == 2 ? 5000 : 40000;
		while (pos < stream.size()) {
			std::size_t n = 1 + rng.below(cap);
			if (n > stream.size() - pos)
				n = stream.size() - pos;
			CHECK(d.feed(stream.data() + pos, n, rec));
			pos += n;
		}
		CHECK(!d.midFrame());
		verify(rec, "random pieces");
	}

	{
		Recorder rec;
		rec.failHeaderAt = 2;
		FrameDecoder d(cipher);
		CHECK(!d.feed(stream.data(), stream.size(), rec));
		CHECK(rec.frames.size() == 3);
		CHECK(!d.feed(stream.data(), 1, rec));
		CHECK(!d.feed(stream.data(), stream.size(), rec));
		CHECK(rec.frames.size() == 3);
	}
	{
		Recorder rec;
		rec.failHeaderAt = 0;
		FrameDecoder d(cipher);
		CHECK(!d.feed(stream.data(), 16, rec));
		CHECK(!d.feed(stream.data() + 16, 16, rec));
	}
	{
		Recorder rec;
		rec.failBodyAt = 1;
		FrameDecoder d(cipher);
		CHECK(!d.feed(stream.data(), stream.size(), rec));
		CHECK(!d.feed(stream.data(), 1, rec));
	}

	{
		FrameHeader h;
		h.ref = 5;
		h.type = 6;
		const Bytes body = randomBytes(rng, 40);
		const Bytes w = encodeFrame(cipher, h, body.data(), body.size());
		Recorder rec;
		FrameDecoder d(cipher);
		CHECK(!d.midFrame());
		CHECK(d.feed(w.data(), 16, rec));
		CHECK(d.midFrame());
		CHECK(d.feed(w.data() + 16, 20, rec));
		CHECK(d.midFrame());
		CHECK(d.feed(w.data() + 36, w.size() - 36, rec));
		CHECK(!d.midFrame());
		CHECK(rec.frames.size() == 1 && rec.frames[0].payload == body);
	}
	std::printf("decoder  behaviour checks passed\n");
}

static void bodyEncoder()
{
	Rng rng(0xBADC0DE5);
	const Cipher cipher(keyOf("f3bbbd66a63d4bf1747940578ec3d0103530e21df3bbbd66a63d4bf17a89d043"));
	for (std::size_t len : {1u, 15u, 16u, 17u, 100000u}) {
		const Bytes payload = randomBytes(rng, len);
		FrameHeader h;
		h.ref = 0x01020304 + static_cast<std::uint32_t>(len);
		h.type = 150;
		h.counter = 1;
		const Bytes whole = encodeFrame(cipher, h, payload.data(), payload.size());

		h.length = len;
		Bytes got(kFrameHeaderLen);
		encodeFrameHeader(cipher, h, got.data());
		FrameBodyEncoder enc(cipher, h.ref, len);
		CHECK(!enc.done());
		std::size_t pos = 0;
		while (pos < len) {
			std::size_t n = rng.below(5) == 0 ? 0 : 1 + rng.below(300);
			if (n > len - pos)
				n = len - pos;
			enc.add(payload.data() + pos, n, got);
			pos += n;
		}
		CHECK(enc.done());
		if (got != whole) {
			std::fprintf(stderr, "FrameBodyEncoder length %zu differs from encodeFrame\n", len);
			std::exit(1);
		}
	}
	// The length has 48 bits. As the original server announces a file of
	// 4 GiB and 5000 bytes.
	for (std::uint64_t length : {0x100001388ULL, 0xffffffffULL, 0x100000000ULL, 0xffffffffffffULL}) {
		FrameHeader h;
		h.ref = 0x01020304;
		h.type = 414;
		h.counter = 1;
		h.length = length;
		std::uint8_t block[kFrameHeaderLen];
		scrambleHeader(h, block);
		const FrameHeader u = unscrambleHeader(block);
		if (u.length != length || u.counter != 1 || u.type != 414 || u.ref != h.ref) {
			std::fprintf(stderr, "a frame length above 32 bits does not survive\n");
			std::exit(1);
		}
	}
	std::printf("encoder  FrameBodyEncoder checks passed\n");
}

// --------------------------------------------------- text and time helpers

static Bytes B(std::initializer_list<int> l)
{
	Bytes b;
	for (int x : l)
		b.push_back(static_cast<std::uint8_t>(x));
	return b;
}

static bool utf8(const Bytes &b) { return validUtf8(b.data(), b.size()); }

static void textHelpers()
{
	const std::string ascii = "hello, chat";
	CHECK(utf8(Bytes(ascii.begin(), ascii.end())));
	CHECK(validUtf8(nullptr, 0));
	const std::vector<Bytes> valid = {
	    B({0x63, 0x61, 0x66, 0xC3, 0xA9}), B({0xE2, 0x82, 0xAC}), B({0xF0, 0x9F, 0x98, 0x80}),
	    B({0xC2, 0x80}), B({0xDF, 0xBF}), B({0xE0, 0xA0, 0x80}), B({0xED, 0x9F, 0xBF}),
	    B({0xEE, 0x80, 0x80}), B({0xF4, 0x8F, 0xBF, 0xBF}), B({0x7F}),
	};
	for (const Bytes &b : valid) {
		if (!utf8(b)) {
			std::fprintf(stderr, "FAIL validUtf8 rejects %s\n", hexOf(b).c_str());
			g_failedVectors++;
		}
		const std::string t = wireText(b.data(), b.size());
		if (Bytes(t.begin(), t.end()) != b) {
			std::fprintf(stderr, "FAIL wireText changes valid %s\n", hexOf(b).c_str());
			g_failedVectors++;
		}
	}
	const std::vector<Bytes> invalid = {
	    B({0xC0, 0x80}), B({0xC1, 0xBF}), B({0xE0, 0x80, 0x80}), B({0xE0, 0x9F, 0xBF}),
	    B({0xF0, 0x80, 0x80, 0x80}), B({0xF0, 0x8F, 0xBF, 0xBF}), B({0xED, 0xA0, 0x80}),
	    B({0xED, 0xBF, 0xBF}), B({0xC3}), B({0xE2, 0x82}), B({0xF0, 0x9F, 0x98}),
	    B({0x80}), B({0xBF}), B({0xFF}), B({0xFE}), B({0xF4, 0x90, 0x80, 0x80}),
	    B({0xF8, 0x88, 0x80, 0x80, 0x80}), B({0xC3, 0x28}), B({0x61, 0xE9, 0x62}),
	};
	for (const Bytes &b : invalid)
		if (utf8(b)) {
			std::fprintf(stderr, "FAIL validUtf8 accepts %s\n", hexOf(b).c_str());
			g_failedVectors++;
		}

	const std::string e9 = wireText(B({0xE9}).data(), 1);
	CHECK(e9.size() == 2 && static_cast<std::uint8_t>(e9[0]) == 0xC3 &&
	      static_cast<std::uint8_t>(e9[1]) == 0xA9);
	CHECK(wireText(nullptr, 0).empty());
	std::printf("text     validUtf8/wireText checks run\n");

	const auto all = loadVectors(KDX_TEST_DATA "/net-vectors.txt");
	Tally td("textdec");
	for (const Record &r : vectorsOf(all, "textdec")) {
		td.begin();
		const Bytes raw = unhex(r.f.at(1));
		const std::string t = wireText(raw.data(), raw.size());
		expectHex("textdec", r.line, "decoded", r.f.at(2),
		          hexOf(reinterpret_cast<const std::uint8_t *>(t.data()), t.size()));
		td.end();
	}
	td.report();

	Tally kt("kdxtime");
	for (const Record &r : vectorsOf(all, "kdxtime")) {
		kt.begin();
		const std::int64_t secs = static_cast<std::int64_t>(dec(r.f.at(1)));
		const std::uint64_t k = unixSecondsToKdx(secs);
		std::uint8_t b[8];
		storeBe64(b, k);
		expectHex("kdxtime", r.line, "kdx ms", r.f.at(2), hexOf(b, 8));
		expectNum("kdxtime", r.line, "round trip", static_cast<std::uint64_t>(secs),
		          static_cast<std::uint64_t>(kdxToUnixSeconds(k)));
		kt.end();
	}
	kt.report();

	Tally kd("kdxtime_decode");
	for (const Record &r : vectorsOf(all, "kdxtime_decode")) {
		kd.begin();
		const Bytes b = unhex(r.f.at(1));
		CHECK(b.size() == 8);
		const std::int64_t secs = kdxToUnixSeconds(loadBe64(b.data()));
		if (r.f.at(2) == "-")
			expectNum("kdxtime_decode", r.line, "seconds", 0, static_cast<std::uint64_t>(secs));
		else {
			const std::int64_t ms = static_cast<std::int64_t>(dec(r.f.at(2)));
			expectNum("kdxtime_decode", r.line, "seconds", static_cast<std::uint64_t>(ms / 1000),
			          static_cast<std::uint64_t>(secs));
		}
		kd.end();
	}
	kd.report();
}

int main()
{
	twofishKnownAnswers();
	twofishApi();
	protoVectors();
	decoderBehaviour();
	bodyEncoder();
	textHelpers();
	if (g_failedVectors) {
		std::fprintf(stderr, "%d vector(s) failed\n", g_failedVectors);
		return 1;
	}
	std::printf("all passed\n");
	return 0;
}
