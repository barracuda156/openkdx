#include "server/session.hpp"

namespace kdx {
namespace srv {

Bytes buildError(ErrorCode code, std::uint32_t opcode)
{
	Writer w;
	w.u16(code.major);
	w.u16(code.minor);
	w.u32(opcode);
	if (!code.ok())
		w.zeros(16);
	return w.take();
}

std::string logSafe(const std::string &text, std::size_t limit)
{
	std::string out;
	for (const char ch : text) {
		if (out.size() >= limit) {
			out += "...";
			break;
		}
		const unsigned char c = static_cast<unsigned char>(ch);
		out += c < 0x20 || c == 0x7f ? '?' : ch;
	}
	return out;
}

} // namespace srv
} // namespace kdx
