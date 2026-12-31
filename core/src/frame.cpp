#include "frame.hpp"

#include <algorithm>

namespace kdx {
namespace {

constexpr std::uint32_t kMask[4] = {0x6e7dfd34, 0xe152da04, 0xa95a759b, 0x06992e25};
constexpr std::size_t kScratch = 64 * 1024;

inline std::uint32_t rol(std::uint32_t x, int n) { return x << n | x >> (32 - n); }
inline std::uint32_t ror(std::uint32_t x, int n) { return x >> n | x << (32 - n); }

} // namespace

void scrambleHeader(const FrameHeader &h, std::uint8_t out[kFrameHeaderLen])
{
	const std::uint32_t p0 = h.ref;
	const std::uint32_t p1 = h.type;
	const std::uint32_t p2 = static_cast<std::uint32_t>(h.counter) << 16 |
	                         static_cast<std::uint32_t>(h.length >> 32 & 0xffff);
	const std::uint32_t p3 = static_cast<std::uint32_t>(h.length);
	storeBe32(out, ror(p1, 19) ^ kMask[0]);
	storeBe32(out + 4, rol(p2, 26) ^ kMask[1]);
	storeBe32(out + 8, rol(p0, 7) ^ kMask[2]);
	storeBe32(out + 12, ror(p3, 3) ^ kMask[3]);
}

FrameHeader unscrambleHeader(const std::uint8_t in[kFrameHeaderLen])
{
	const std::uint32_t w0 = loadBe32(in), w1 = loadBe32(in + 4);
	const std::uint32_t w2 = loadBe32(in + 8), w3 = loadBe32(in + 12);
	const std::uint32_t p2 = ror(w1 ^ kMask[1], 26);
	FrameHeader h;
	h.ref = ror(w2 ^ kMask[2], 7);
	h.type = rol(w0 ^ kMask[0], 19);
	h.counter = static_cast<std::uint16_t>(p2 >> 16);
	h.length = static_cast<std::uint64_t>(p2 & 0xffff) << 32 | rol(w3 ^ kMask[3], 3);
	return h;
}

void framePadding(std::uint32_t ref, std::uint8_t *out, std::size_t n)
{
	const std::uint32_t x = ref * 1103515245u + 12345u;
	std::uint8_t word[4];
	storeLe32(word, x);
	for (std::size_t i = 0; i < n; i++)
		out[i] = word[i & 3];
}

void encodeFrameHeader(const Cipher &cipher, const FrameHeader &header,
                       std::uint8_t out[kFrameHeaderLen])
{
	scrambleHeader(header, out);
	cipher.encrypt(out, 1);
}

Bytes encodeFrame(const Cipher &cipher, FrameHeader header, const std::uint8_t *payload,
                  std::size_t size)
{
	header.length = size;
	const std::size_t padded = static_cast<std::size_t>(round16(size));
	Bytes out(kFrameHeaderLen + padded);
	scrambleHeader(header, out.data());
	if (size)
		std::memcpy(out.data() + kFrameHeaderLen, payload, size);
	framePadding(header.ref, out.data() + kFrameHeaderLen + size, padded - size);
	cipher.encrypt(out.data(), out.size() / kBlock);
	return out;
}

FrameBodyEncoder::FrameBodyEncoder(const Cipher &cipher, std::uint32_t ref, std::uint64_t length)
    : cipher_(cipher), ref_(ref), left_(length)
{
}

void FrameBodyEncoder::add(const std::uint8_t *data, std::size_t size, Bytes &out)
{
	if (size > left_)
		size = static_cast<std::size_t>(left_);
	left_ -= size;

	const std::size_t start = out.size();
	out.resize(start + carryLen_ + size + kBlock);
	std::uint8_t *p = out.data() + start;
	std::memcpy(p, carry_, carryLen_);
	if (size)
		std::memcpy(p + carryLen_, data, size);
	std::size_t have = carryLen_ + size;

	if (left_ == 0 && have % kBlock) {
		const std::size_t pad = kBlock - have % kBlock;
		framePadding(ref_, p + have, pad);
		have += pad;
	}
	const std::size_t whole = have - have % kBlock;
	cipher_.encrypt(p, whole / kBlock);
	carryLen_ = have - whole;
	std::memcpy(carry_, p + whole, carryLen_);
	out.resize(start + whole);
}

FrameDecoder::FrameDecoder(const Cipher &cipher) : cipher_(cipher) {}

bool FrameDecoder::deliver(const std::uint8_t *plain, std::size_t size, FrameSink &sink)
{
	wireLeft_ -= size;
	const std::size_t n = static_cast<std::size_t>(std::min<std::uint64_t>(size, payloadLeft_));
	payloadLeft_ -= n;
	if (wireLeft_ == 0)
		inBody_ = false;
	return sink.frameBody(plain, n, wireLeft_ == 0);
}

bool FrameDecoder::feed(const std::uint8_t *data, std::size_t size, FrameSink &sink)
{
	if (failed_)
		return false;
	while (size) {
		if (carryLen_ || !inBody_ || size < kBlock) {
			// A block that arrives in pieces, and every header block.
			const std::size_t take = std::min(kBlock - carryLen_, size);
			std::memcpy(carry_ + carryLen_, data, take);
			carryLen_ += take;
			data += take;
			size -= take;
			if (carryLen_ < kBlock)
				break;
			carryLen_ = 0;
			cipher_.decrypt(carry_, 1);
			if (inBody_) {
				if (!deliver(carry_, kBlock, sink))
					return !(failed_ = true);
				continue;
			}
			const FrameHeader header = unscrambleHeader(carry_);
			if (!sink.frameHeader(header))
				return !(failed_ = true);
			if (header.length == 0) {
				if (!sink.frameBody(nullptr, 0, true))
					return !(failed_ = true);
				continue;
			}
			inBody_ = true;
			payloadLeft_ = header.length;
			wireLeft_ = round16(header.length);
			continue;
		}
		if (scratch_.empty())
			scratch_.resize(kScratch);
		std::size_t chunk = size - size % kBlock;
		chunk = static_cast<std::size_t>(std::min<std::uint64_t>(chunk, wireLeft_));
		chunk = std::min(chunk, scratch_.size());
		cipher_.decrypt(scratch_.data(), data, chunk / kBlock);
		data += chunk;
		size -= chunk;
		if (!deliver(scratch_.data(), chunk, sink))
			return !(failed_ = true);
	}
	return true;
}

} // namespace kdx
