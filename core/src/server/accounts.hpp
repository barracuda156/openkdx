#pragma once

#include "cipher.hpp"
#include "server/privileges.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct stat;

// The accounts of a server and their classes, kept in one file.

namespace kdx {
namespace srv {

struct Account {
	std::string login;
	std::string realName;
	// Of the password, as masterKey() makes it: who holds it can log in.
	MasterKey key = kGuestKey;
	std::uint8_t classId = 0;
	PrivBits values{}; // with mask: what overrides the class
	PrivBits mask{};
};

class Accounts {
public:
	// Nothing is read yet.
	explicit Accounts(const std::string &file);

	// A file that does not exist leaves the stock classes and the stock
	// guest account, and is not an error.
	bool load(std::string &error);

	// The pointer is good until the next change.
	const Account *find(std::string_view login) const;
	// What the account may do: its class with its own overrides applied.
	PrivBits effective(const Account &account) const;

	// For the operator's tools. Each writes the file; false with a sentence
	// in error.
	bool add(const std::string &login, const std::string &realName, const std::string &password,
	         std::uint8_t classId, std::string &error);
	bool remove(const std::string &login, std::string &error);
	bool setPassword(const std::string &login, const std::string &password, std::string &error);
	std::vector<Account> list() const;
	// A class by its name, compared without regard to case.
	std::optional<std::uint8_t> classByName(std::string_view name) const;
	std::string className(std::uint8_t id) const;

	// Everything above is relied on by other code and stays as it is.

	// find() passes over an account whose key is one of the two that no
	// password makes (acct::isPlaceholderKey): nothing may log in as it.

	// What the account record holds besides Account. Times are KDX times,
	// 0 for none.
	struct Details {
		std::string comments;
		std::string modifiedBy; // the login that last wrote the record
		std::uint64_t created = 0;
		std::uint64_t modified = 0;
		std::uint64_t lastLogin = 0;
	};
	struct Entry {
		Account account;
		Details details;
	};
	struct Class {
		std::uint8_t id = 0;
		std::string name;
		PrivBits bits{};
		std::string modifiedBy;
		std::uint64_t modified = 0;
	};
	// What a 511 makes of an account.
	struct Change {
		Account account;
		std::string comments;
		bool keepKey = false; // the key in account is not a key
	};
	// Why a change was refused, in the terms the requests answer with.
	enum class Refusal { None, Invalid, NoSuch, Taken, Denied, Full, Unwritten };

	// Reads the file again if it is not the one last read or written: the
	// operator's tool and the operator's editor change it too. Every change
	// below does this first. Failed: the file is damaged; the accounts stay
	// as they were and nothing is written over it. A file that is gone is
	// left to the next change to write again.
	enum class Refresh { Same, Read, Failed };
	Refresh refresh(std::string &error);
	// Grows whenever refresh() has read the file.
	std::uint32_t generation() const { return generation_; }

	const std::string &file() const { return file_; }
	// Sorted by login, bytewise.
	const std::vector<Entry> &entries() const { return entries_; }
	// In order of id, from 0.
	const std::vector<Class> &classes() const { return classes_; }
	// The login exactly as spelt, the way 508, 509 and 511 name an account.
	const Entry *exact(std::string_view login) const;

	// The changes the requests make: by is the caller's login, now a KDX
	// time. The file is written before None is returned; any other answer
	// leaves the accounts as they were, with a sentence in error. Nothing is
	// written until load() has succeeded.
	Refusal create(const Account &account, const std::string &comments, const std::string &by,
	               std::uint64_t now, std::string &error);
	Refusal modify(const std::string &login, const Change &change, const std::string &by,
	               std::uint64_t now, std::string &error);
	// Refuses a Protected or locked account, as 508 does.
	Refusal erase(const std::string &login, std::string &error);
	Refusal setKey(std::string_view login, const MasterKey &key, std::uint64_t now,
	               std::string &error);
	Refusal setClass(std::uint8_t id, const std::string &name, const PrivBits &bits,
	                 const std::string &by, std::uint64_t now, std::string &error);
	// The time of a login, for 510 and 513, to the minute. Kept even when the
	// file cannot be written.
	bool noteLogin(std::string_view login, std::uint64_t now, std::string &error);

private:
	// What tells one state of the file from another.
	struct Stamp {
		std::uint64_t device = 0;
		std::uint64_t inode = 0;
		std::int64_t size = -1;
		std::int64_t modified = 0;

		bool operator==(const Stamp &o) const
		{
			return device == o.device && inode == o.inode && size == o.size &&
			       modified == o.modified;
		}
	};

	static Stamp stampOf(const struct stat &st);
	Refresh read(bool &missing, std::string &error);
	bool current(std::string &error);
	Entry *lookup(std::string_view login);
	bool commit(std::vector<Entry> entries, std::vector<Class> classes, std::string &error);

	std::string file_;
	std::vector<Class> classes_;
	std::vector<Entry> entries_;
	bool loaded_ = false;
	Stamp stamp_;
	std::uint32_t generation_ = 0;
};

namespace priv {
// No caption is known. An account holding it can be neither changed nor
// deleted over the wire; the original server's own administrator holds it.
constexpr Privilege kLockedAccount{6, 0x02};
} // namespace priv

namespace acct {

// The most for which the longest possible 513 fits in kMaxControlPayload.
constexpr std::size_t kMaxAccounts = 199;
constexpr std::size_t kMaxClasses = 32;
constexpr std::size_t kLoginMin = 3;
constexpr std::size_t kLoginMax = 31;
constexpr std::size_t kTextMax = 255;

constexpr std::uint8_t kAdministratorClass = 0;
constexpr std::uint8_t kUserClass = 1;
constexpr std::uint8_t kGuestClass = 2;
constexpr const char *kGuestLogin = "guest";

// The original server's stock classes. The nine custom classes carry Guest's.
constexpr PrivBits kStockAdministrator = {0x28, 0x31, 0xe8, 0x5b, 0xf4, 0xd0, 0x3c, 0x0d,
                                          0xc3, 0xe0, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00};
constexpr PrivBits kStockUser = {0x28, 0x30, 0x00, 0x03, 0xf0, 0xc0, 0x04, 0x08,
                                 0x03, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
constexpr PrivBits kStockGuest = {0x28, 0x30, 0x00, 0x03, 0x80, 0x00, 0x00, 0x08,
                                  0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

// 3 to 31 bytes of UTF-8, no control byte, no DEL, no ':', and no space at
// either end.
bool validLogin(std::string_view login);
// As the original server compares logins: ASCII letters without regard to case.
bool sameLogin(std::string_view a, std::string_view b);
// 32 zeros, or 01 and 31 zeros: what a 510 shows instead of a key.
bool isPlaceholderKey(const MasterKey &key);
// At most max bytes, cut where no character is split.
std::string capText(std::string text, std::size_t max = kTextMax);

} // namespace acct

} // namespace srv
} // namespace kdx
