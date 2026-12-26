#include "bytes.hpp"

#include <ctime>

namespace kdx {

bool validUtf8(const std::uint8_t *p, std::size_t n)
{
	std::size_t i = 0;
	while (i < n) {
		const std::uint8_t c = p[i];
		if (c < 0x80) {
			i++;
			continue;
		}
		std::size_t len;
		std::uint32_t cp, min;
		if ((c & 0xE0) == 0xC0) {
			len = 2;
			cp = c & 0x1F;
			min = 0x80;
		} else if ((c & 0xF0) == 0xE0) {
			len = 3;
			cp = c & 0x0F;
			min = 0x800;
		} else if ((c & 0xF8) == 0xF0) {
			len = 4;
			cp = c & 0x07;
			min = 0x10000;
		} else {
			return false;
		}
		if (n - i < len)
			return false;
		for (std::size_t k = 1; k < len; k++) {
			if ((p[i + k] & 0xC0) != 0x80)
				return false;
			cp = cp << 6 | (p[i + k] & 0x3F);
		}
		if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
			return false;
		i += len;
	}
	return true;
}

std::string wireText(const std::uint8_t *data, std::size_t size)
{
	if (validUtf8(data, size))
		return std::string(reinterpret_cast<const char *>(data), size);
	std::string out;
	out.reserve(size * 2);
	for (std::size_t i = 0; i < size; i++) {
		const std::uint8_t c = data[i];
		if (c < 0x80) {
			out.push_back(static_cast<char>(c));
		} else {
			out.push_back(static_cast<char>(0xC0 | c >> 6));
			out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
		}
	}
	return out;
}

std::int64_t kdxToUnixSeconds(std::uint64_t kdxMs)
{
	if (kdxMs == 0 || kdxMs > static_cast<std::uint64_t>(INT64_MAX))
		return 0;
	const std::int64_t ms = static_cast<std::int64_t>(kdxMs) -
	                        static_cast<std::int64_t>(kKdxEpochToUnixMs);
	return ms >= 0 ? ms / 1000 : -((-ms + 999) / 1000);
}

std::uint64_t unixSecondsToKdx(std::int64_t unixSeconds)
{
	const std::int64_t epochSeconds = static_cast<std::int64_t>(kKdxEpochToUnixMs / 1000);
	if (unixSeconds < -epochSeconds)
		return 0;
	return static_cast<std::uint64_t>(unixSeconds + epochSeconds) * 1000;
}

std::uint64_t kdxNow()
{
	return unixSecondsToKdx(static_cast<std::int64_t>(std::time(nullptr)));
}

} // namespace kdx
