#include <kdx/event_queue.hpp>

#include <cerrno>
#include <fcntl.h>
#include <system_error>
#include <unistd.h>
#include <utility>

namespace kdx {

EventQueue::EventQueue()
{
	int fds[2];
	if (pipe(fds) == -1)
		throw std::system_error(errno, std::generic_category(), "pipe");
	readFd_ = fds[0];
	writeFd_ = fds[1];
	for (int fd : fds) {
		fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
		fcntl(fd, F_SETFD, FD_CLOEXEC);
	}
}

EventQueue::~EventQueue()
{
	close(readFd_);
	close(writeFd_);
}

// The pipe holds one byte while the queue is non-empty, so it cannot fill up.
void EventQueue::push(Event event)
{
	std::lock_guard<std::mutex> lock(mutex_);
	const bool wasEmpty = events_.empty();
	events_.push_back(std::move(event));
	if (wasEmpty) {
		const char byte = 1;
		while (write(writeFd_, &byte, 1) == -1 && errno == EINTR)
			;
	}
}

bool EventQueue::poll(Event &out)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (events_.empty())
		return false;
	out = std::move(events_.front());
	events_.pop_front();
	if (events_.empty()) {
		char byte;
		while (read(readFd_, &byte, 1) == -1 && errno == EINTR)
			;
	}
	return true;
}

} // namespace kdx
