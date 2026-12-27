#pragma once

#include "server/session.hpp"

// Where requests go. The session layer answers 100 to 116 itself and hands
// everything else to these in turn; each returns false for a type that is
// not its own, without having answered. Transfers (412 to 418) arrive on
// connections of their own and never come here.

namespace kdx {
namespace srv {

bool handleChat(Session &session, const Request &request);     // 150 to 154, 200 to 223, 300
bool handleFiles(Session &session, const Request &request);    // 400 to 411, 420 to 423
bool handleAccounts(Session &session, const Request &request); // 502 to 515, 550
bool handleNews(Session &session, const Request &request);     // 600 to 614

} // namespace srv
} // namespace kdx
