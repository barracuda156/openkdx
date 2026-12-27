#pragma once

#include <array>
#include <cstdint>

// What an account may do, as the original programs encode it: a bitmap of 16
// bytes. An account class has one; an account has a pair, values and a mask
// that says which of its values override the class.

namespace kdx {
namespace srv {

constexpr std::size_t kPrivLen = 16;
using PrivBits = std::array<std::uint8_t, kPrivLen>;

struct Privilege {
	std::uint8_t byte;
	std::uint8_t mask;
};

inline bool has(const PrivBits &bits, Privilege p) { return (bits[p.byte] & p.mask) != 0; }
inline void set(PrivBits &bits, Privilege p, bool on = true)
{
	if (on)
		bits[p.byte] = static_cast<std::uint8_t>(bits[p.byte] | p.mask);
	else
		bits[p.byte] = static_cast<std::uint8_t>(bits[p.byte] & ~p.mask);
}

// (class & ~mask) | (values & mask)
inline PrivBits compose(const PrivBits &ofClass, const PrivBits &values, const PrivBits &mask)
{
	PrivBits out{};
	for (std::size_t i = 0; i < kPrivLen; i++)
		out[i] = static_cast<std::uint8_t>((ofClass[i] & ~mask[i]) | (values[i] & mask[i]));
	return out;
}

namespace priv {
constexpr Privilege kProtectedAccount{0, 0x80};
constexpr Privilege kColorOverridesClass{0, 0x10};
constexpr Privilege kLogin{0, 0x08};
constexpr Privilege kDownload{1, 0x20};
constexpr Privilege kUpload{1, 0x10};
constexpr Privilege kEmptyTrash{1, 0x04};
constexpr Privilege kCreateAliases{1, 0x01};
constexpr Privilege kMove{2, 0x80};
constexpr Privilege kRename{2, 0x40};
constexpr Privilege kDelete{2, 0x20};
constexpr Privilege kFolderAccess{3, 0x10}; // gates 1106; the vendor's caption is unknown
constexpr Privilege kJoinChat{3, 0x02};
constexpr Privilege kSendChat{3, 0x01};
constexpr Privilege kSendMessages{4, 0x80};
constexpr Privilege kCreatePrivateChat{4, 0x20};
constexpr Privilege kSetChatTopic{4, 0x10};
constexpr Privilege kJoinChatOnConnect{4, 0x08};
constexpr Privilege kGetUserInfo{5, 0x80};
constexpr Privilege kDisconnectUsers{5, 0x40};
constexpr Privilege kCannotBeDisconnected{5, 0x20};
constexpr Privilege kViewAccounts{6, 0x20};
constexpr Privilege kCreateAccounts{6, 0x10};
constexpr Privilege kModifyAccounts{6, 0x08};
constexpr Privilege kChangeOwnPassword{6, 0x04};
constexpr Privilege kUseAnyName{7, 0x08};
constexpr Privilege kModifyServerSettings{7, 0x04};
constexpr Privilege kDontShowGreeting{7, 0x02};
constexpr Privilege kViewServerHistory{7, 0x01};
constexpr Privilege kShutdownServer{8, 0x80};
constexpr Privilege kDisableEncryption{8, 0x40};
constexpr Privilege kViewDisplay{8, 0x20};
constexpr Privilege kControlDisplay{8, 0x10};
constexpr Privilege kViewNews{8, 0x02};
constexpr Privilege kPostNews{8, 0x01};
constexpr Privilege kDeleteNews{9, 0x80};
constexpr Privilege kViewClassList{9, 0x40}; // gates 505; no caption known
constexpr Privilege kViewProcesses{10, 0x80};
constexpr Privilege kTerminateProcesses{10, 0x40};
constexpr Privilege kLaunchPrograms{10, 0x20};
} // namespace priv

} // namespace srv
} // namespace kdx
