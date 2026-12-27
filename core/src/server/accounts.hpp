#pragma once

#include "cipher.hpp"
#include "server/privileges.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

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
};

} // namespace srv
} // namespace kdx
