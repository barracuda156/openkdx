#pragma once

#include "bytes.hpp"
#include "cipher.hpp"

namespace kdx {

constexpr std::size_t kFrameHeaderLen = 16;

// The counter a reply carries; a frame the sender started itself carries 0.
constexpr std::uint16_t kReplyCounter = 1;

// The most a header can declare.
constexpr std::uint64_t kFrameLengthMax = 0xffffffffffffULL;

struct FrameHeader {
	std::uint32_t ref = 0; // a reply repeats its request's
	std::uint32_t type = 0;
	std::uint16_t counter = 0;
	std::uint64_t length = 0; // payload bytes, before padding; 48 bits on the wire
};

inline std::uint64_t round16(std::uint64_t n) { return (n + 15) & ~static_cast<std::uint64_t>(15); }

// The keyless scrambling of the header block, under the cipher.
void scrambleHeader(const FrameHeader &header, std::uint8_t out[kFrameHeaderLen]);
FrameHeader unscrambleHeader(const std::uint8_t in[kFrameHeaderLen]);

// What fills a short last block: rand()'s generator seeded with the frame
// reference. n is at most 15.
void framePadding(std::uint32_t ref, std::uint8_t *out, std::size_t n);

// The enciphered header block alone, for a payload sent in pieces.
void encodeFrameHeader(const Cipher &cipher, const FrameHeader &header,
                       std::uint8_t out[kFrameHeaderLen]);

// One whole frame ready for the socket. header.length is set from size.
Bytes encodeFrame(const Cipher &cipher, FrameHeader header, const std::uint8_t *payload,
                  std::size_t size);

// Enciphers a payload that is produced in pieces, such as a file being sent.
class FrameBodyEncoder {
public:
	FrameBodyEncoder(const Cipher &cipher, std::uint32_t ref, std::uint64_t length);

	// Appends the wire bytes for the next piece to out. The pieces must add up
	// to the length given; the padding follows the last one.
	void add(const std::uint8_t *data, std::size_t size, Bytes &out);
	bool done() const { return left_ == 0; }

private:
	const Cipher &cipher_;
	std::uint32_t ref_;
	std::uint64_t left_;
	std::uint8_t carry_[kBlock];
	std::size_t carryLen_ = 0;
};

// Receives what FrameDecoder finds. A false return stops the decoder for good.
class FrameSink {
public:
	virtual ~FrameSink() = default;
	virtual bool frameHeader(const FrameHeader &header) = 0;
	// Payload bytes in order, without the padding. last comes with the final
	// piece; an empty payload gives one call with size 0.
	virtual bool frameBody(const std::uint8_t *data, std::size_t size, bool last) = 0;
};

// Turns the byte stream of a connection into frames without ever holding more
// than a small buffer, whatever a frame's length says.
class FrameDecoder {
public:
	explicit FrameDecoder(const Cipher &cipher);

	// False once the stream cannot be followed any further.
	bool feed(const std::uint8_t *data, std::size_t size, FrameSink &sink);
	bool midFrame() const { return inBody_ || carryLen_ != 0; }

private:
	bool deliver(const std::uint8_t *plain, std::size_t size, FrameSink &sink);

	const Cipher &cipher_;
	bool inBody_ = false;
	bool failed_ = false;
	std::uint64_t wireLeft_ = 0;    // body bytes still to come, padding included
	std::uint64_t payloadLeft_ = 0; // of those, payload
	std::uint8_t carry_[kBlock];
	std::size_t carryLen_ = 0;
	Bytes scratch_;
};

} // namespace kdx
