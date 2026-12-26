#include "cipher.hpp"

#include "bytes.hpp"
#include "sha1.hpp"

namespace kdx {

const MasterKey kGuestKey = {
    0xda, 0x39, 0xa3, 0xee, 0xca, 0xae, 0xbe, 0x6e, 0x5e, 0x6b, 0x4b, 0x0d, 0xba, 0x8e, 0x29, 0xba,
    0x32, 0x55, 0xbf, 0xef, 0x18, 0xa2, 0xb5, 0xc4, 0x95, 0x60, 0x18, 0x90, 0xaf, 0xd8, 0x07, 0x09,
};

std::uint32_t fnv1(const std::uint8_t *data, std::size_t size)
{
	std::uint32_t h = 1;
	for (std::size_t i = 0; i < size; i++) {
		h *= 0x01000193u;
		h ^= data[i];
	}
	return h;
}

MasterKey masterKey(const std::string &password)
{
	if (password.empty())
		return kGuestKey;
	const auto *pw = reinterpret_cast<const std::uint8_t *>(password.data());
	const Sha1Digest d = sha1(pw, password.size());
	MasterKey key;
	std::memcpy(key.data(), d.data(), 20);
	std::memcpy(key.data() + 20, d.data(), 8);
	storeBe32(key.data() + 28, fnv1(pw, password.size()));
	return key;
}

Cipher::Cipher(const MasterKey &key)
{
	kdx_twofish_setkey(&ctx_, key.data(), key.size());
}

Cipher::~Cipher()
{
	kdx_twofish_wipe(&ctx_);
}

} // namespace kdx
