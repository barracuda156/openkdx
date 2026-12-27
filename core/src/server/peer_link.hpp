#pragma once

#include "frame.hpp"
#include "handshake.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace kdx {
namespace srv {

// The answering side of one KDX connection, without the socket: bytes that
// arrived go in, bytes to send come out. It answers the caller's opener with
// a challenge, checks the proof that comes back, and then carries frames.
class PeerLink {
public:
	// Refused: the refusal is queued; the owner sends it and hangs up.
	enum class State { Opener, Token, Open, Refused, Failed };

	// Asked once, when the caller has said who it is: the key it must prove
	// to hold, or nothing to turn it away.
	using KeyLookup = std::function<std::optional<MasterKey>(const hs::Opener &)>;

	explicit PeerLink(KeyLookup lookup);
	// With every random input given, for tests.
	PeerLink(KeyLookup lookup, std::uint32_t seqBase, std::uint16_t word0High, int clockSkew,
	         std::uint32_t word2, std::size_t storyPos);

	State state() const { return state_; }
	// What the caller sent first. Good once the state has left Opener.
	const hs::Opener &opener() const { return opener_; }
	// Why the state is Refused or Failed, for the log.
	const std::string &error() const { return error_; }

	const std::uint8_t *output() const { return out_.data() + outOff_; }
	std::size_t outputSize() const { return out_.size() - outOff_; }
	void consumeOutput(std::size_t n);

	// Frames found in the input go to sink. After a failure input is ignored.
	void input(const std::uint8_t *data, std::size_t size, FrameSink &sink);

	// Only when open.
	void reply(std::uint32_t ref, std::uint32_t type, const Bytes &payload);
	std::uint32_t push(std::uint32_t type, const Bytes &payload);
	// The header of a reply whose payload follows in pieces.
	void beginReply(std::uint32_t ref, std::uint32_t type, std::uint64_t length);
	void addBody(const std::uint8_t *data, std::size_t size);
	// The payload of a frame that is to cross as it is, with zeros after it
	// up to a whole block. length is the frame's.
	void addPlainBody(const std::uint8_t *data, std::size_t size, bool last);

private:
	void onOpener();
	void onToken();
	void refuse(std::string why);
	void frame(std::uint32_t ref, std::uint32_t type, std::uint16_t counter, const Bytes &payload);

	KeyLookup lookup_;
	std::uint32_t seq_;
	hs::Words words_{};
	std::uint16_t word0High_;
	int clockSkew_;
	std::size_t storyPos_;

	State state_ = State::Opener;
	std::string error_;
	hs::Opener opener_;
	std::optional<MasterKey> key_;
	std::unique_ptr<Cipher> cipher_;
	std::unique_ptr<FrameDecoder> decoder_;
	std::unique_ptr<FrameBodyEncoder> body_;
	std::uint64_t plainLeft_ = 0; // padding owed after a plain body

	Bytes in_; // handshake bytes not yet complete
	std::size_t want_ = hs::kOpenerBase;
	Bytes out_;
	std::size_t outOff_ = 0;
};

} // namespace srv
} // namespace kdx
