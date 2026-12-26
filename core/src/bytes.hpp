#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kdx {

using Bytes = std::vector<std::uint8_t>;

inline std::uint16_t loadBe16(const std::uint8_t *p)
{
	return static_cast<std::uint16_t>(p[0] << 8 | p[1]);
}

inline std::uint32_t loadBe32(const std::uint8_t *p)
{
	return static_cast<std::uint32_t>(p[0]) << 24 | static_cast<std::uint32_t>(p[1]) << 16 |
	       static_cast<std::uint32_t>(p[2]) << 8 | p[3];
}

inline std::uint64_t loadBe64(const std::uint8_t *p)
{
	return static_cast<std::uint64_t>(loadBe32(p)) << 32 | loadBe32(p + 4);
}

inline std::uint32_t loadLe32(const std::uint8_t *p)
{
	return static_cast<std::uint32_t>(p[3]) << 24 | static_cast<std::uint32_t>(p[2]) << 16 |
	       static_cast<std::uint32_t>(p[1]) << 8 | p[0];
}

inline void storeBe16(std::uint8_t *p, std::uint16_t v)
{
	p[0] = static_cast<std::uint8_t>(v >> 8);
	p[1] = static_cast<std::uint8_t>(v);
}

inline void storeBe32(std::uint8_t *p, std::uint32_t v)
{
	p[0] = static_cast<std::uint8_t>(v >> 24);
	p[1] = static_cast<std::uint8_t>(v >> 16);
	p[2] = static_cast<std::uint8_t>(v >> 8);
	p[3] = static_cast<std::uint8_t>(v);
}

inline void storeBe64(std::uint8_t *p, std::uint64_t v)
{
	storeBe32(p, static_cast<std::uint32_t>(v >> 32));
	storeBe32(p + 4, static_cast<std::uint32_t>(v));
}

inline void storeLe32(std::uint8_t *p, std::uint32_t v)
{
	p[0] = static_cast<std::uint8_t>(v);
	p[1] = static_cast<std::uint8_t>(v >> 8);
	p[2] = static_cast<std::uint8_t>(v >> 16);
	p[3] = static_cast<std::uint8_t>(v >> 24);
}

// Bounds-checked reads from a payload that came off the network. Nothing here
// trusts a length the peer declared.
class View {
public:
	View() = default;
	View(const std::uint8_t *data, std::size_t size) : data_(data), size_(size) {}
	View(const Bytes &b) : data_(b.data()), size_(b.size()) {}

	const std::uint8_t *data() const { return data_; }
	std::size_t size() const { return size_; }
	bool empty() const { return size_ == 0; }

	bool has(std::size_t off, std::size_t n) const { return off <= size_ && n <= size_ - off; }

	std::optional<std::uint8_t> u8(std::size_t off) const
	{
		if (!has(off, 1))
			return std::nullopt;
		return data_[off];
	}
	std::optional<std::uint16_t> u16(std::size_t off) const
	{
		if (!has(off, 2))
			return std::nullopt;
		return loadBe16(data_ + off);
	}
	std::optional<std::uint32_t> u32(std::size_t off) const
	{
		if (!has(off, 4))
			return std::nullopt;
		return loadBe32(data_ + off);
	}
	std::optional<std::uint64_t> u64(std::size_t off) const
	{
		if (!has(off, 8))
			return std::nullopt;
		return loadBe64(data_ + off);
	}
	std::optional<View> sub(std::size_t off, std::size_t n) const
	{
		if (!has(off, n))
			return std::nullopt;
		return View(data_ + off, n);
	}
	// Everything from off to the end.
	std::optional<View> tail(std::size_t off) const
	{
		if (off > size_)
			return std::nullopt;
		return View(data_ + off, size_ - off);
	}

private:
	const std::uint8_t *data_ = nullptr;
	std::size_t size_ = 0;
};

class Writer {
public:
	Writer() = default;
	explicit Writer(std::size_t zeros) : bytes_(zeros, 0) {}

	Bytes &bytes() { return bytes_; }
	Bytes take() { return std::move(bytes_); }
	std::size_t size() const { return bytes_.size(); }

	void u8(std::uint8_t v) { bytes_.push_back(v); }
	void u16(std::uint16_t v)
	{
		std::uint8_t b[2];
		storeBe16(b, v);
		raw(b, 2);
	}
	void u32(std::uint32_t v)
	{
		std::uint8_t b[4];
		storeBe32(b, v);
		raw(b, 4);
	}
	void u64(std::uint64_t v)
	{
		std::uint8_t b[8];
		storeBe64(b, v);
		raw(b, 8);
	}
	void zeros(std::size_t n) { bytes_.insert(bytes_.end(), n, 0); }
	void raw(const std::uint8_t *p, std::size_t n) { bytes_.insert(bytes_.end(), p, p + n); }
	void raw(const Bytes &b) { raw(b.data(), b.size()); }
	void str(std::string_view s)
	{
		raw(reinterpret_cast<const std::uint8_t *>(s.data()), s.size());
	}
	// Overwrite inside what is already written.
	void setU8(std::size_t off, std::uint8_t v) { bytes_[off] = v; }
	void setU16(std::size_t off, std::uint16_t v) { storeBe16(&bytes_[off], v); }
	void setU32(std::size_t off, std::uint32_t v) { storeBe32(&bytes_[off], v); }
	void setU64(std::size_t off, std::uint64_t v) { storeBe64(&bytes_[off], v); }
	void setRaw(std::size_t off, const std::uint8_t *p, std::size_t n)
	{
		std::memcpy(&bytes_[off], p, n);
	}

private:
	Bytes bytes_;
};

inline std::size_t round4(std::size_t n) { return (n + 3) & ~static_cast<std::size_t>(3); }

// Text as it arrives: UTF-8, or Latin-1 from older clients when it is not
// valid UTF-8. The result is always valid UTF-8.
std::string wireText(const std::uint8_t *data, std::size_t size);
inline std::string wireText(View v) { return wireText(v.data(), v.size()); }
bool validUtf8(const std::uint8_t *data, std::size_t size);

// KDX time is milliseconds since 1900-01-01 UTC; 0 means none.
constexpr std::uint64_t kKdxEpochToUnixMs = 2208988800000ULL;
std::int64_t kdxToUnixSeconds(std::uint64_t kdxMs);
std::uint64_t unixSecondsToKdx(std::int64_t unixSeconds);
std::uint64_t kdxNow();

} // namespace kdx
