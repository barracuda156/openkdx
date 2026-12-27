// The answering side of a connection against the calling side, with no
// socket between them.

#include "link.hpp"
#include "server/peer_link.hpp"

#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace kdx;
using kdx::srv::PeerLink;

#define CHECK(cond)                                                                   \
	do {                                                                          \
		if (!(cond)) {                                                        \
			std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
			std::exit(1);                                                 \
		}                                                                     \
	} while (0)

namespace {

struct Got {
	FrameHeader header;
	Bytes payload;
};

struct Collector final : FrameSink {
	std::vector<Got> frames;
	bool frameHeader(const FrameHeader &header) override
	{
		frames.push_back({header, {}});
		return true;
	}
	bool frameBody(const std::uint8_t *data, std::size_t size, bool) override
	{
		frames.back().payload.insert(frames.back().payload.end(), data, data + size);
		return true;
	}
};

// Moves bytes both ways until neither side has any, a few at a time so that
// every message arrives in pieces.
void shuttle(Link &caller, PeerLink &server, Collector &atCaller, Collector &atServer,
             std::size_t piece = 7)
{
	for (bool moved = true; moved;) {
		moved = false;
		while (caller.outputSize() != 0) {
			const std::size_t n = std::min(piece, caller.outputSize());
			const Bytes part(caller.output(), caller.output() + n);
			caller.consumeOutput(n);
			server.input(part.data(), part.size(), atServer);
			moved = true;
		}
		while (server.outputSize() != 0) {
			const std::size_t n = std::min(piece, server.outputSize());
			const Bytes part(server.output(), server.output() + n);
			server.consumeOutput(n);
			caller.input(part.data(), part.size(), atCaller);
			moved = true;
		}
	}
}

Bytes pattern(std::size_t n, std::uint32_t seed)
{
	Bytes out(n);
	std::uint32_t x = seed * 2654435761u + 1;
	for (std::size_t i = 0; i < n; i++) {
		x = x * 1664525u + 1013904223u;
		out[i] = static_cast<std::uint8_t>(x >> 24);
	}
	return out;
}

hs::OpenerSpec login(const std::string &name)
{
	hs::OpenerSpec spec;
	spec.login = name;
	return spec;
}

void testLogin(const std::string &name, const std::string &password)
{
	const MasterKey key = masterKey(password);
	int asked = 0;
	hs::Opener seen;
	PeerLink server([&](const hs::Opener &o) -> std::optional<MasterKey> {
		asked++;
		seen = o;
		return key;
	});
	Link caller(key, login(name));
	Collector atCaller, atServer;
	shuttle(caller, server, atCaller, atServer);
	CHECK(asked == 1);
	CHECK(seen.login == name);
	CHECK(seen.userId == 0);
	CHECK(server.state() == PeerLink::State::Open);
	CHECK(caller.state() == Link::State::Open);
	CHECK(server.opener().login == name);

	// A request, its reply and a push.
	const Bytes ask = pattern(37, 1);
	const std::uint32_t ref = caller.send(207, ask);
	shuttle(caller, server, atCaller, atServer);
	CHECK(atServer.frames.size() == 1);
	CHECK(atServer.frames[0].header.ref == ref);
	CHECK(atServer.frames[0].header.type == 207);
	CHECK(atServer.frames[0].header.counter == 0);
	CHECK(atServer.frames[0].payload == ask);

	const Bytes answer = pattern(100, 2);
	server.reply(ref, 208, answer);
	const std::uint32_t own = server.push(103, Bytes());
	const std::uint32_t next = server.push(104, pattern(16, 3));
	CHECK(next != own);
	shuttle(caller, server, atCaller, atServer, 5);
	CHECK(atCaller.frames.size() == 3);
	CHECK(atCaller.frames[0].header.ref == ref);
	CHECK(atCaller.frames[0].header.counter == kReplyCounter);
	CHECK(atCaller.frames[0].payload == answer);
	CHECK(atCaller.frames[1].header.ref == own);
	CHECK(atCaller.frames[1].header.counter == 0);
	CHECK(atCaller.frames[1].payload.empty());
	CHECK(atCaller.frames[2].payload == pattern(16, 3));

	// A payload sent in pieces, of a length that is no whole block.
	const Bytes file = pattern(70001, 4);
	server.beginReply(ref, 414, file.size());
	for (std::size_t at = 0; at < file.size(); at += 999)
		server.addBody(file.data() + at, std::min<std::size_t>(999, file.size() - at));
	server.push(414, Bytes());
	shuttle(caller, server, atCaller, atServer, 4096);
	CHECK(atCaller.frames.size() == 5);
	CHECK(atCaller.frames[3].header.type == 414);
	CHECK(atCaller.frames[3].header.length == file.size());
	CHECK(atCaller.frames[3].payload == file);
	CHECK(atCaller.frames[4].payload.empty());
	CHECK(server.state() == PeerLink::State::Open);
	CHECK(caller.state() == Link::State::Open);
}

void testRefusals()
{
	Collector atCaller, atServer;
	{
		// The wrong password.
		PeerLink server([](const hs::Opener &) { return masterKey("right"); });
		Link caller(masterKey("wrong"), login("somebody"));
		shuttle(caller, server, atCaller, atServer);
		CHECK(server.state() == PeerLink::State::Refused);
		CHECK(caller.state() == Link::State::Failed);
		CHECK(caller.failure() == Link::Failure::Refused);
		CHECK(server.outputSize() == 0);
	}
	{
		// Nobody of that name: refused only after the proof, as for a wrong password.
		PeerLink server([](const hs::Opener &) { return std::optional<MasterKey>(); });
		Link caller(kGuestKey, login("guest"));
		Collector none;
		const Bytes opener(caller.output(), caller.output() + caller.outputSize());
		caller.consumeOutput(opener.size());
		server.input(opener.data(), opener.size(), none);
		CHECK(server.state() == PeerLink::State::Token);
		CHECK(server.outputSize() == hs::kChallengeLen);
		shuttle(caller, server, atCaller, atServer);
		CHECK(server.state() == PeerLink::State::Refused);
		CHECK(caller.failure() == Link::Failure::Refused);
	}
	{
		// Something that is not KDX.
		PeerLink server([](const hs::Opener &) { return kGuestKey; });
		const Bytes junk = pattern(200, 9);
		Collector none;
		server.input(junk.data(), junk.size(), none);
		CHECK(server.state() == PeerLink::State::Failed);
		CHECK(server.outputSize() == 0);
		server.input(junk.data(), junk.size(), none);
		CHECK(none.frames.empty());
	}
	CHECK(atServer.frames.empty());
}

void testTransferOpener()
{
	const Bytes raw = pattern(32, 77);
	MasterKey key;
	std::copy(raw.begin(), raw.end(), key.begin());
	hs::Opener seen;
	PeerLink server([&](const hs::Opener &o) -> std::optional<MasterKey> {
		seen = o;
		return key;
	});
	hs::OpenerSpec spec;
	spec.userId = 975;
	spec.demand = hs::kDemandTransfer;
	Link caller(key, spec);
	Collector atCaller, atServer;
	shuttle(caller, server, atCaller, atServer, 3);
	CHECK(seen.login.empty());
	CHECK(seen.userId == 975);
	CHECK(server.state() == PeerLink::State::Open);
	CHECK(caller.state() == Link::State::Open);

	// A body that crosses as it is: what arrives, deciphered by the frame
	// layer and enciphered again, is the file.
	const Bytes file = pattern(4096 + 32, 5);
	server.beginReply(1, 414, file.size());
	server.addPlainBody(file.data(), 1000, false);
	server.addPlainBody(file.data() + 1000, file.size() - 1000, true);
	shuttle(caller, server, atCaller, atServer, 4096);
	CHECK(atCaller.frames.size() == 1);
	Bytes got = atCaller.frames[0].payload;
	CHECK(got.size() == file.size());
	const Cipher cipher(key);
	cipher.encrypt(got.data(), got.size() / kBlock);
	CHECK(got == file);

	// With a ragged end the wire carries zeros up to a whole block.
	PeerLink second([&](const hs::Opener &) { return key; });
	Link again(key, spec);
	Collector a, b;
	shuttle(again, second, a, b);
	second.beginReply(2, 414, 34);
	second.addPlainBody(file.data(), 34, true);
	CHECK(second.outputSize() == kFrameHeaderLen + 48);
	const Bytes wire(second.output(), second.output() + second.outputSize());
	CHECK(std::equal(file.begin(), file.begin() + 34, wire.begin() + kFrameHeaderLen));
	for (std::size_t i = kFrameHeaderLen + 34; i < wire.size(); i++)
		CHECK(wire[i] == 0);
}

void testChallengeWords()
{
	// The words a server answers with: a tag in the first, the caller's
	// clock in the second.
	PeerLink server([](const hs::Opener &) { return kGuestKey; }, 0x1000, 0xbeef, -300, 0x01020304,
	                517);
	const hs::Words words = {0xa2031234, 0x24937f52, 0x55667788};
	Link caller(kGuestKey, login("guest"), 0x2000, words);
	Collector none;
	const Bytes opener(caller.output(), caller.output() + caller.outputSize());
	server.input(opener.data(), opener.size(), none);
	CHECK(server.outputSize() == hs::kChallengeLen);
	Bytes challenge(server.output(), server.output() + hs::kChallengeLen);
	hs::unscramble(challenge.data(), challenge.size());
	const auto parsed = hs::parseChallenge(challenge.data(), challenge.size());
	CHECK(parsed);
	CHECK(parsed->version == hs::kVersionServer);
	CHECK(parsed->storyPos == 517);
	CHECK(parsed->words[0] == 0xa203beef);
	// 52 7f 93 24 on the wire, less 300, is 52 7f 91 f8.
	CHECK(parsed->words[1] == 0xf8917f52);
	CHECK(parsed->words[2] == 0x01020304);
}

} // namespace

int main()
{
	testLogin("guest", "");
	testLogin("adm", "secret");
	testLogin("a name of thirty-one bytes long", "p");
	testRefusals();
	testTransferOpener();
	testChallengeWords();
	std::puts("ok");
	return 0;
}
