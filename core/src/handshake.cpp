#include "handshake.hpp"

#include "sha1.hpp"

#include <algorithm>

namespace kdx {
namespace hs {
namespace {

constexpr std::uint32_t kSeqMask = 0x201F7790;
constexpr std::uint32_t kStreamAdd = 0x4878;
constexpr std::uint8_t kMagicTxp[4] = {'%', 'T', 'X', 'P'};
constexpr std::uint8_t kMagicKdx[4] = {'%', 'K', 'D', 'X'};

void keystream(std::uint8_t *m, std::size_t size)
{
	std::uint32_t x = loadBe32(m);
	for (std::size_t off = 4; off + 4 <= size; off += 4) {
		x = x * 2 + kStreamAdd;
		storeBe32(m + off, loadBe32(m + off) ^ x);
	}
}

void putHead(std::uint8_t *m, std::uint32_t version, std::uint32_t field20, const Words &words)
{
	std::memcpy(m + 4, kMagicTxp, 4);
	std::memcpy(m + 8, kMagicKdx, 4);
	storeBe32(m + 12, version);
	storeBe32(m + 20, field20);
	for (int i = 0; i < 3; i++)
		storeLe32(m + 24 + 4 * i, words[i]);
}

} // namespace

std::size_t storyPosMax()
{
	return story().size() - kStorySliceLen;
}

void scramble(std::uint8_t *m, std::size_t size, std::uint32_t seq)
{
	storeBe32(m, seq ^ kSeqMask);
	keystream(m, size);
}

void scrambleToken(std::uint8_t *m, std::size_t size)
{
	keystream(m, size);
}

void unscramble(std::uint8_t *m, std::size_t size)
{
	keystream(m, size);
}

Bytes buildOpener(const OpenerSpec &spec, const Words &words)
{
	std::uint32_t version;
	std::size_t field;
	if (spec.bare) {
		version = kVersionCaller;
		field = 0;
	} else if (spec.userId != 0) {
		version = kVersionField8;
		field = 8;
	} else {
		const std::size_t n = spec.login.size();
		if (n < kLoginMin || n > kLoginMax)
			return {};
		version = kVersionCaller | static_cast<std::uint32_t>(n);
		field = std::max<std::size_t>(4, round4(n));
	}
	Bytes m(kOpenerBase + field, 0);
	putHead(m.data(), version, spec.demand, words);
	if (spec.bare)
		return m;
	if (spec.userId != 0)
		storeBe32(m.data() + 37, spec.userId);
	else
		std::memcpy(m.data() + kOpenerBase, spec.login.data(), spec.login.size());
	return m;
}

std::optional<Challenge> parseChallenge(const std::uint8_t *p, std::size_t size)
{
	if (size < kChallengeLen || std::memcmp(p + 4, kMagicTxp, 4) != 0)
		return std::nullopt;
	Challenge c;
	c.version = loadBe32(p + 12);
	for (int i = 0; i < 3; i++)
		c.words[i] = loadLe32(p + 24 + 4 * i);
	c.storyPos = loadBe16(p + 22);
	return c;
}

std::array<std::uint8_t, kTokenLen> buildToken(const MasterKey &key, const Cipher &cipher,
                                               const Words &peerWords, std::size_t storyPos)
{
	// The key's eight words with the peer's three between them.
	std::uint8_t in[44];
	std::memcpy(in, key.data(), 4);
	storeLe32(in + 4, peerWords[0]);
	std::memcpy(in + 8, key.data() + 4, 8);
	storeLe32(in + 16, peerWords[1]);
	std::memcpy(in + 20, key.data() + 12, 8);
	storeLe32(in + 28, peerWords[2]);
	std::memcpy(in + 32, key.data() + 20, 12);
	const Sha1Digest digest = sha1(in, sizeof in);

	std::array<std::uint8_t, kTokenLen> t{};
	std::memcpy(t.data(), digest.data(), 20);
	cipher.encrypt(t.data(), 1);
	const View text = story();
	if (storyPos < text.size()) {
		const std::size_t n = std::min(kStorySliceLen, text.size() - storyPos);
		std::memcpy(t.data() + 20, text.data() + storyPos, n);
	}
	t[40] = kSubtypeToken;
	return t;
}

TokenCheck checkToken(const std::uint8_t *token, const MasterKey &key, const Cipher &cipher,
                      const Words &ourWords, std::size_t storyPos)
{
	const auto want = buildToken(key, cipher, ourWords, storyPos);
	std::uint8_t keyDiff = 0, storyDiff = 0;
	for (std::size_t i = 0; i < 20; i++) {
		keyDiff |= token[i] ^ want[i];
		storyDiff |= token[20 + i] ^ want[20 + i];
	}
	if (keyDiff)
		return TokenCheck::WrongKey;
	return storyDiff ? TokenCheck::WrongStory : TokenCheck::Ok;
}

std::optional<std::size_t> openerRestLen(const std::uint8_t *first36)
{
	std::uint8_t m[kOpenerBase];
	std::memcpy(m, first36, sizeof m);
	unscramble(m, sizeof m);
	if (std::memcmp(m + 4, kMagicTxp, 4) != 0 || std::memcmp(m + 8, kMagicKdx, 4) != 0)
		return std::nullopt;
	return round4(loadBe32(m + 12) & 0xFF);
}

std::optional<Opener> parseOpener(const std::uint8_t *p, std::size_t size)
{
	if (size < kOpenerBase || std::memcmp(p + 4, kMagicTxp, 4) != 0 ||
	    std::memcmp(p + 8, kMagicKdx, 4) != 0)
		return std::nullopt;
	Opener o;
	o.version = loadBe32(p + 12);
	const std::size_t nameLen = o.version & 0xFF;
	const std::size_t field = round4(nameLen);
	if (size < kOpenerBase + field)
		return std::nullopt;
	o.demand = loadBe32(p + 20) % static_cast<std::uint32_t>(storyPosMax() + 1);
	for (int i = 0; i < 3; i++)
		o.words[i] = loadLe32(p + 24 + 4 * i);
	const std::uint8_t *name = p + kOpenerBase;
	const std::uint8_t *end = std::find(name, name + nameLen, 0);
	o.login.assign(name, end);
	if (o.login.empty() && field >= 8)
		o.userId = loadBe32(p + 37);
	return o;
}

std::array<std::uint8_t, kChallengeLen> buildChallenge(std::uint32_t version, const Words &words,
                                                       std::size_t storyPos)
{
	std::array<std::uint8_t, kChallengeLen> m{};
	putHead(m.data(), version, static_cast<std::uint32_t>(storyPos), words);
	return m;
}

std::array<std::uint8_t, kTokenLen> buildRefusal(std::uint32_t version)
{
	std::array<std::uint8_t, kTokenLen> m{};
	std::memcpy(m.data() + 4, kMagicTxp, 4);
	std::memcpy(m.data() + 8, kMagicKdx, 4);
	storeBe32(m.data() + 12, version);
	m[40] = kSubtypeRefused;
	return m;
}

} // namespace hs
} // namespace kdx
