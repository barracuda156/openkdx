#pragma once

#include "bytes.hpp"
#include "server/accounts.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// The account messages, 502 to 515 and 550/551, as a server reads and writes
// them.

namespace kdx {
namespace srv {
namespace acct {

constexpr std::uint32_t kGetClass = 502;
constexpr std::uint32_t kClassInfo = 503;
constexpr std::uint32_t kSetClass = 504;
constexpr std::uint32_t kGetClassList = 505;
constexpr std::uint32_t kClassList = 506;
constexpr std::uint32_t kCreate = 507;
constexpr std::uint32_t kDelete = 508;
constexpr std::uint32_t kGet = 509;
constexpr std::uint32_t kInfo = 510;
constexpr std::uint32_t kSet = 511;
constexpr std::uint32_t kGetList = 512;
constexpr std::uint32_t kList = 513;
constexpr std::uint32_t kDeleted = 515;
constexpr std::uint32_t kChangePassword = 550;
constexpr std::uint32_t kPasswordChanged = 551;

constexpr std::size_t kRecordHead = 0x80;
constexpr std::size_t kClassInfoHead = 0x38;
constexpr std::size_t kClassListHead = 0x30;
constexpr std::size_t kListHead = 0x28;

// The account record of 507 and 511.
struct Record {
	PrivBits values{};
	PrivBits mask{};
	MasterKey key{};
	std::uint8_t classId = 0;
	std::string login; // on a 511, the login the account is to have
	std::string realName;
	std::string comments;
	std::string fourth; // on a 511, the login of the account to change
};

// Nothing when the record or one of its strings is cut short. Text longer
// than 255 bytes once read is cut.
std::optional<Record> parseRecord(View payload);
// As a client sends it, not padded.
Bytes buildRecord(const Record &record);

// 504: the class, its bitmap and its name. The second string is not kept.
struct ClassChange {
	std::uint8_t id = 0;
	PrivBits bits{};
	std::string name;
};
std::optional<ClassChange> parseSetClass(View payload);
Bytes buildSetClass(const ClassChange &change, const std::string &by);

Bytes buildClassInfo(const Accounts::Class &c);                     // 503
Bytes buildClassList(const std::vector<Accounts::Class> &classes);  // 506
Bytes buildAccountInfo(const Accounts::Entry &entry);               // 510
Bytes buildAccountList(const std::vector<Accounts::Entry> &entries); // 513

// 513 +0x18: 1 when the record forces a privilege on, 2 when it forces one
// off, 3 for both.
std::uint32_t overrideIndicator(const PrivBits &values, const PrivBits &mask);
// What a 510 shows instead of the key: 32 zeros for an empty password,
// otherwise 01 and 31 zeros.
MasterKey shownKey(const MasterKey &stored);

} // namespace acct
} // namespace srv
} // namespace kdx
