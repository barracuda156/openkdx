#pragma once

#include "bytes.hpp"
#include "cipher.hpp"

#include <array>
#include <optional>

namespace kdx {
namespace hs {

// The four messages that open every connection: opener and token from the
// caller, challenge and accept from the peer. They carry their own scrambling
// and do not use the frame layer.

constexpr std::size_t kOpenerBase = 36;
constexpr std::size_t kChallengeLen = 36;
constexpr std::size_t kTokenLen = 44;
constexpr std::size_t kStorySliceLen = 20;
constexpr std::size_t kLoginMin = 3;
constexpr std::size_t kLoginMax = 31;

constexpr std::uint8_t kSubtypeToken = 0x10;
constexpr std::uint8_t kSubtypeRefused = 0x01;

constexpr std::uint32_t kVersionCaller = 0x01100000;
constexpr std::uint32_t kVersionField8 = 0x01100005;
constexpr std::uint32_t kVersionServer = 0x01200000;

// Story positions this program asks a peer to quote.
constexpr std::uint32_t kDemandLogin = 0x205;
constexpr std::uint32_t kDemandTransfer = 0x332;

using Words = std::array<std::uint32_t, 3>;

// The text both ends prove they hold by quoting 20 bytes of it.
View story();
std::size_t storyPosMax();

// Scrambles a message in place. The first variant replaces dword 0 with the
// sequence word; a token keeps its own. Sizes are multiples of 4.
void scramble(std::uint8_t *message, std::size_t size, std::uint32_t seq);
void scrambleToken(std::uint8_t *message, std::size_t size);
// Undoes either; dword 0 is left as it came.
void unscramble(std::uint8_t *message, std::size_t size);

struct OpenerSpec {
	std::string login;        // empty on a transfer link
	std::uint32_t userId = 0; // transfer link: our own id on the server
	std::uint32_t demand = kDemandLogin;
	bool bare = false; // no login field at all: a link to a tracker
};

// The caller's first message, not yet scrambled. Empty if the login cannot be
// sent: outside 3 to 31 bytes, unless the spec is a transfer's or bare.
Bytes buildOpener(const OpenerSpec &spec, const Words &words);

struct Challenge {
	std::uint32_t version = 0;
	Words words{};
	std::uint16_t storyPos = 0;
};

// From an unscrambled challenge; nothing if it is not one.
std::optional<Challenge> parseChallenge(const std::uint8_t *plain, std::size_t size);

// The proof either side sends: the peer's words signed under the key, and the
// story quoted where the peer asked.
std::array<std::uint8_t, kTokenLen> buildToken(const MasterKey &key, const Cipher &cipher,
                                               const Words &peerWords, std::size_t storyPos);

enum class TokenCheck { Ok, WrongKey, WrongStory };

// Checks a peer's unscrambled token or accept against the words and the story
// position this side sent. The subtype at byte 40 is the caller's to read.
TokenCheck checkToken(const std::uint8_t *token, const MasterKey &key, const Cipher &cipher,
                      const Words &ourWords, std::size_t storyPos);

// The answering side.

struct Opener {
	std::uint32_t version = 0;
	std::uint32_t demand = 0; // story position the caller asks for, reduced
	Words words{};
	std::string login;
	std::uint32_t userId = 0; // non-zero on a transfer opener
};

// How many bytes follow the first 36 of an opener, which are given as they
// arrived. Nothing if they are not the start of an opener.
std::optional<std::size_t> openerRestLen(const std::uint8_t *first36);
std::optional<Opener> parseOpener(const std::uint8_t *plain, std::size_t size);
std::array<std::uint8_t, kChallengeLen> buildChallenge(std::uint32_t version, const Words &words,
                                                       std::size_t storyPos);
std::array<std::uint8_t, kTokenLen> buildRefusal(std::uint32_t version);

} // namespace hs
} // namespace kdx
