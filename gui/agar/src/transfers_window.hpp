#pragma once

#include "ui.hpp"
#include "widgets/kdx_transfer_list.hpp"

#include <kdx/client.hpp>

#include <chrono>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

// Newest at the bottom. The rate and the time are measured here: the core
// reports only the bytes.
struct TransfersWindow {
	using Clock = std::chrono::steady_clock;

	explicit TransfersWindow(kdx::Client &client);
	~TransfersWindow();
	TransfersWindow(const TransfersWindow &) = delete;
	TransfersWindow &operator=(const TransfersWindow &) = delete;

	// connection names the session, for transfers not seen before.
	void apply(const kdx::TransferProgress &progress, const std::string &connection);
	int running() const;

	kdx::Client &client;
	AG_Window *window;
	KdxTransferList *list;

private:
	struct Sample {
		Clock::time_point when;
		std::uint64_t done;
	};
	struct Transfer {
		kdx::TransferProgress progress;
		std::string connection;
		Clock::time_point started, ended;
		std::deque<Sample> samples; // for the recent rate
		std::string status;
	};

	static Uint32 tick(AG_Timer *timer, AG_Event *event);
	std::string statusOf(const Transfer &t, Clock::time_point now) const;
	void show();
	int indexOf(std::uint32_t id) const;
	void cancel(std::uint32_t id);
	void remove(std::uint32_t id);
	void clearFinished();
	void context(int index, int x, int y);
	void deleteKey(int index);

	std::vector<Transfer> transfers_;
	AG_Timer timer_;
	int ticks_ = 0;
};
