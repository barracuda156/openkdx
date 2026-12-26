#include "check.hpp"

#include <kdx/event_queue.hpp>

#include <map>
#include <string>
#include <thread>

using namespace kdx;

static void notifyFollowsContents()
{
	EventQueue q;
	Event e;
	CHECK(!readable(q.notifyFd(), 0));
	CHECK(!q.poll(e));

	q.push(ChatLine{"a", "1"});
	q.push(ChatLine{"a", "2"});
	CHECK(readable(q.notifyFd(), 0));
	CHECK(q.poll(e) && std::get<ChatLine>(e).text == "1");
	CHECK(readable(q.notifyFd(), 0));
	CHECK(q.poll(e) && std::get<ChatLine>(e).text == "2");
	CHECK(!readable(q.notifyFd(), 0));
	CHECK(!q.poll(e));

	q.push(Connected{"again"});
	CHECK(readable(q.notifyFd(), 0));
}

static void keepsOrderPerProducer()
{
	constexpr int kProducers = 4, kEach = 20000;
	EventQueue q;
	std::vector<std::thread> producers;
	for (int p = 0; p < kProducers; p++)
		producers.emplace_back([&q, p] {
			for (int i = 0; i < kEach; i++) {
				TransferProgress t;
				t.id = static_cast<std::uint32_t>(p);
				t.done = static_cast<std::uint64_t>(i);
				q.push(t);
			}
		});

	std::map<std::uint32_t, std::uint64_t> next;
	Event e;
	for (int received = 0; received < kProducers * kEach;) {
		CHECK(readable(q.notifyFd(), 5000));
		while (q.poll(e)) {
			const auto &t = std::get<TransferProgress>(e);
			CHECK(t.done == next[t.id]++);
			received++;
		}
	}
	for (std::thread &t : producers)
		t.join();
	CHECK(!readable(q.notifyFd(), 0));
}

int main()
{
	notifyFollowsContents();
	keepsOrderPerProducer();
}
