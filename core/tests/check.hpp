#pragma once

#include <kdx/client.hpp>

#include <cstdio>
#include <cstdlib>
#include <poll.h>

#define CHECK(cond)                                                                   \
	do {                                                                          \
		if (!(cond)) {                                                        \
			std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
			std::exit(1);                                                 \
		}                                                                     \
	} while (0)

inline bool readable(int fd, int timeoutMs)
{
	pollfd p{fd, POLLIN, 0};
	return ::poll(&p, 1, timeoutMs) == 1 && (p.revents & POLLIN);
}

template <class T> T waitFor(kdx::Client &client)
{
	kdx::Event event;
	for (;;) {
		while (client.poll(event))
			if (T *e = std::get_if<T>(&event))
				return std::move(*e);
		CHECK(readable(client.notifyFd(), 5000));
	}
}
