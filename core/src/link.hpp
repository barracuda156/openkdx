#pragma once

#include "frame.hpp"
#include "handshake.hpp"

#include <memory>
#include <string>

namespace kdx {

// Fills a buffer from the system's random source.
void randomBytes(std::uint8_t *out, std::size_t size);
std::uint32_t randomWord();

// The calling side of one KDX connection, without the socket: bytes that
// arrived go in, bytes to send come out. It runs the four handshake messages
// and then carries frames.
class Link {
public:
	enum class State { Handshake, Open, Failed };
	enum class Failure { None, BadLogin, NotKdx, Refused, Unproved, Stream };

	Link(const MasterKey &key, const hs::OpenerSpec &spec);
	// With every random input given, for tests.
	Link(const MasterKey &key, const hs::OpenerSpec &spec, std::uint32_t seqBase,
	     const hs::Words &words);

	State state() const { return state_; }
	Failure failure() const { return failure_; }
	// A sentence for the user, set when the state is Failed.
	const std::string &error() const { return error_; }

	const std::uint8_t *output() const { return out_.data() + outOff_; }
	std::size_t outputSize() const { return out_.size() - outOff_; }
	void consumeOutput(std::size_t n);

	// Frames found in the input go to sink. After a failure input is ignored.
	void input(const std::uint8_t *data, std::size_t size, FrameSink &sink);
	bool midFrame() const { return decoder_.midFrame(); }

	// Queues one frame of our own and returns its reference. Only when open.
	std::uint32_t send(std::uint32_t type, const std::uint8_t *payload, std::size_t size);
	std::uint32_t send(std::uint32_t type, const Bytes &payload)
	{
		return send(type, payload.data(), payload.size());
	}
	// Queues the header of a frame whose payload follows through addBody().
	std::uint32_t beginFrame(std::uint32_t type, std::uint64_t length);
	void addBody(const std::uint8_t *data, std::size_t size);
	bool bodyDone() const { return !body_ || body_->done(); }

private:
	void start();
	void fail(Failure why, std::string message);
	void onChallenge();
	void onAccept();

	MasterKey key_;
	Cipher cipher_;
	hs::OpenerSpec spec_;
	hs::Words words_;
	std::uint32_t seq_;

	State state_ = State::Handshake;
	Failure failure_ = Failure::None;
	std::string error_;
	bool challenged_ = false;

	Bytes in_; // handshake bytes not yet complete
	Bytes out_;
	std::size_t outOff_ = 0;
	FrameDecoder decoder_;
	std::unique_ptr<FrameBodyEncoder> body_;
};

} // namespace kdx
