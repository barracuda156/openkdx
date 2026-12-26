#include "check.hpp"

#include <algorithm>

using namespace kdx;

int main()
{
	FakeOptions fast;
	fast.chatInterval = std::chrono::milliseconds(20);
	fast.transferInterval = std::chrono::milliseconds(1);
	const std::unique_ptr<Client> client = makeFakeClient(fast);

	client->connect("test");
	CHECK(waitFor<Connected>(*client).server == "test");
	CHECK(waitFor<UserListChanged>(*client).users.size() == 5);
	CHECK(waitFor<ChatLine>(*client).from.empty());
	CHECK(!waitFor<ChatLine>(*client).text.empty());

	client->listDir("/");
	const DirListing root = waitFor<DirListing>(*client);
	CHECK(root.path == "/" && root.error.empty() && !root.entries.empty());
	for (const DirEntry &e : root.entries) {
		if (!e.isDir)
			continue;
		client->listDir("/" + e.name);
		CHECK(waitFor<DirListing>(*client).error.empty());
	}
	client->listDir("/downloads/big list");
	CHECK(waitFor<DirListing>(*client).entries.size() == 5000);
	client->listDir("/nowhere");
	CHECK(!waitFor<DirListing>(*client).error.empty());

	client->sendChat("hello");
	ChatLine line;
	do
		line = waitFor<ChatLine>(*client);
	while (line.from != "guest");
	CHECK(line.text == "hello");

	client->download("/readme.txt");
	TransferProgress t = waitFor<TransferProgress>(*client);
	CHECK(t.name == "readme.txt" && t.done == 0);
	while (t.done < t.total) {
		const TransferProgress next = waitFor<TransferProgress>(*client);
		CHECK(next.id == t.id && next.done > t.done);
		t = next;
	}

	client->listNewsGroups();
	const NewsGroupList groups = waitFor<NewsGroupList>(*client);
	for (const NewsGroup &g : groups.groups) {
		client->listNews(g.name);
		const NewsMessageList list = waitFor<NewsMessageList>(*client);
		CHECK(list.group == g.name && list.messages.size() == g.messages);
		if (!list.messages.empty()) {
			client->readNews(g.name, list.messages.front().id);
			CHECK(!waitFor<NewsBody>(*client).text.empty());
		}
	}

	client->disconnect();
	CHECK(waitFor<UserListChanged>(*client).users.empty());
	waitFor<Disconnected>(*client);
}
