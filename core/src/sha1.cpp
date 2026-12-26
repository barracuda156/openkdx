#include "sha1.hpp"

#include "bytes.hpp"

namespace kdx {
namespace {

inline std::uint32_t rol(std::uint32_t x, int n) { return x << n | x >> (32 - n); }

void compress(std::uint32_t h[5], const std::uint8_t *block)
{
	std::uint32_t w[80];
	for (int i = 0; i < 16; i++)
		w[i] = loadBe32(block + 4 * i);
	for (int i = 16; i < 80; i++)
		w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);

	std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
	for (int i = 0; i < 80; i++) {
		std::uint32_t f, k;
		if (i < 20) {
			f = (b & c) | (~b & d);
			k = 0x5A827999;
		} else if (i < 40) {
			f = b ^ c ^ d;
			k = 0x6ED9EBA1;
		} else if (i < 60) {
			f = (b & c) | (b & d) | (c & d);
			k = 0x8F1BBCDC;
		} else {
			f = b ^ c ^ d;
			k = 0xCA62C1D6;
		}
		const std::uint32_t t = rol(a, 5) + f + e + k + w[i];
		e = d;
		d = c;
		c = rol(b, 30);
		b = a;
		a = t;
	}
	h[0] += a;
	h[1] += b;
	h[2] += c;
	h[3] += d;
	h[4] += e;
}

} // namespace

Sha1Digest sha1(const std::uint8_t *data, std::size_t size)
{
	std::uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
	std::size_t off = 0;
	for (; size - off >= 64; off += 64)
		compress(h, data + off);

	std::uint8_t tail[128] = {};
	const std::size_t rest = size - off;
	if (rest)
		std::memcpy(tail, data + off, rest);
	tail[rest] = 0x80;
	const std::size_t padded = rest < 56 ? 64 : 128;
	storeBe64(tail + padded - 8, static_cast<std::uint64_t>(size) * 8);
	compress(h, tail);
	if (padded == 128)
		compress(h, tail + 64);

	Sha1Digest out;
	for (int i = 0; i < 5; i++)
		storeBe32(out.data() + 4 * i, h[i]);
	return out;
}

} // namespace kdx
