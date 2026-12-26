#pragma once

#include <kdx/events.hpp>

#include <deque>
#include <mutex>

namespace kdx {

// Thread-safe FIFO whose notifyFd() is readable exactly while it is non-empty.
class EventQueue {
public:
	EventQueue();
	~EventQueue();
	EventQueue(const EventQueue &) = delete;
	EventQueue &operator=(const EventQueue &) = delete;

	void push(Event event);
	bool poll(Event &out);
	int notifyFd() const { return readFd_; }

private:
	std::mutex mutex_;
	std::deque<Event> events_;
	int readFd_ = -1;
	int writeFd_ = -1;
};

} // namespace kdx
