#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace kdx {

using Sha1Digest = std::array<std::uint8_t, 20>;

// SHA-1 as in FIPS 180-4. The protocol requires it; it protects nothing here.
Sha1Digest sha1(const std::uint8_t *data, std::size_t size);

} // namespace kdx
