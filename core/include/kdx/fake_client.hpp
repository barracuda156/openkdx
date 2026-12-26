#pragma once

#include <kdx/client.hpp>

#include <chrono>

namespace kdx {

struct FakeOptions {
	std::chrono::milliseconds chatInterval{4000};
	std::chrono::milliseconds transferInterval{100};
};

// A client that talks to nobody and makes its events up. It was the stand-in
// while the GUI had no real client; the build leaves it out unless
// KDX_BUILD_FAKE_CLIENT is set.
std::unique_ptr<Client> makeFakeClient(const FakeOptions &options = {});

} // namespace kdx
