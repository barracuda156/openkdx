#pragma once

#include <cstdint>
#include <string>

// What may be done in a folder: the original server's folder access items,
// in the three forms a fresh one has. A folder follows the rule whose tag, in
// square brackets, ends its name, or else that of the folder around it.

namespace kdx {
namespace srv {

using Rights = std::uint32_t;

namespace right {
constexpr Rights kSeeFolder = 0x80000000;
constexpr Rights kSeeContent = 0x40000000;
constexpr Rights kReadFiles = 0x20000000;
constexpr Rights kCreateFiles = 0x10000000;
constexpr Rights kCreateFolders = 0x08000000;
constexpr Rights kMoveIn = 0x04000000;
constexpr Rights kMoveOut = 0x02000000;
constexpr Rights kAliasIn = 0x01000000;
constexpr Rights kAliasOut = 0x00800000;
constexpr Rights kDeleteItems = 0x00100000;
constexpr Rights kRenameItems = 0x00080000;
constexpr Rights kModifyContents = 0x00020000;
constexpr Rights kAll = 0xfffe0000;
} // namespace right

struct FolderRule {
	const char *tag;
	Rights rights;         // of every class but the administrators, who have all
	std::uint16_t iconId;  // of a 401 record: the client draws the folder by it
	std::uint8_t subtype;
};

inline constexpr FolderRule kDefaultRule{"", 0xe0a00000, 0, 3};
inline constexpr FolderRule kUploadsRule{"UL", 0xfde00000, 0x2b, 5};
inline constexpr FolderRule kDropBoxRule{"DB", 0x9d400000, 0x2c, 4};

// The rule a folder's own name asks for, or nothing.
const FolderRule *ruleNamed(const std::string &folderName);

} // namespace srv
} // namespace kdx
