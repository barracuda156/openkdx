#pragma once

#include "server/session.hpp"

// The chats of a server: the public one and those users open.

namespace kdx {
namespace srv {

class Chats {
public:
	Chats();

	// A user has logged in and been sent the user list, the server's
	// description and the welcome text.
	void userJoined(Session &session);
	// A user is leaving. Everybody is told with a 104 right after this.
	void userLeft(Session &session);

	// Everything above is relied on by other code and stays as it is.
};

} // namespace srv
} // namespace kdx
