#pragma once

#include "twofish.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace kdx {

constexpr std::size_t kBlock = 16;

using MasterKey = std::array<std::uint8_t, 32>;

// The key of the guest account, a constant every KDX program carries.
extern const MasterKey kGuestKey;

std::uint32_t fnv1(const std::uint8_t *data, std::size_t size);

// The key of an account: the guest key for an empty password.
MasterKey masterKey(const std::string &password);

// Twofish-256 in ECB, as the protocol uses it. It hides traffic from a casual
// observer and nothing more.
class Cipher {
public:
	explicit Cipher(const MasterKey &key);
	~Cipher();
	Cipher(const Cipher &) = delete;
	Cipher &operator=(const Cipher &) = delete;

	// Whole blocks, in place.
	void encrypt(std::uint8_t *data, std::size_t blocks) const
	{
		kdx_twofish_encrypt(&ctx_, data, data, blocks);
	}
	void decrypt(std::uint8_t *data, std::size_t blocks) const
	{
		kdx_twofish_decrypt(&ctx_, data, data, blocks);
	}
	// dst and src are the same or do not overlap.
	void encrypt(std::uint8_t *dst, const std::uint8_t *src, std::size_t blocks) const
	{
		kdx_twofish_encrypt(&ctx_, dst, src, blocks);
	}
	void decrypt(std::uint8_t *dst, const std::uint8_t *src, std::size_t blocks) const
	{
		kdx_twofish_decrypt(&ctx_, dst, src, blocks);
	}

private:
	kdx_twofish_ctx ctx_;
};

} // namespace kdx
