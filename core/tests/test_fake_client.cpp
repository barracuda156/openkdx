#include "check.hpp"

#include <kdx/fake_client.hpp>

#include <algorithm>

using namespace kdx;

int main()
{
	FakeOptions fast;
	fast.chatInterval = std::chrono::milliseconds(20);
	fast.transferInterval = std::chrono::milliseconds(1);
	const std::unique_ptr<Client> client = makeFakeClient(fast);

	ConnectOptions options;
	options.host = "test";
	client->connect(options);
	CHECK(waitFor<Connected>(*client).server == "test");
	CHECK(!waitFor<ServerInfo>(*client).name.empty());
	CHECK(waitFor<UserListChanged>(*client).users.size() == 5);
	CHECK(waitFor<ChatLine>(*client).from.empty());
	CHECK(!waitFor<ChatLine>(*client).text.empty());

	client->listDir({});
	const DirListing root = waitFor<DirListing>(*client);
	CHECK(root.path.empty() && root.error.empty() && !root.entries.empty());
	for (const DirEntry &e : root.entries) {
		if (!e.isDir)
			continue;
		client->listDir({e.name});
		const DirListing sub = waitFor<DirListing>(*client);
		CHECK(sub.error.empty() && sub.path == Path{e.name});
	}
	client->listDir({"downloads", "big list"});
	CHECK(waitFor<DirListing>(*client).entries.size() == 5000);
	client->listDir({"nowhere"});
	CHECK(!waitFor<DirListing>(*client).error.empty());

	client->sendChat("hello");
	ChatLine line;
	do
		line = waitFor<ChatLine>(*client);
	while (line.from != "guest" || line.userId == 0);
	CHECK(line.text == "hello");

	const std::uint32_t id = client->download({"readme.txt"}, "unused");
	TransferProgress t = waitFor<TransferProgress>(*client);
	CHECK(t.id == id && t.name == "readme.txt" && t.done == 0);
	while (t.done < t.total) {
		const TransferProgress next = waitFor<TransferProgress>(*client);
		CHECK(next.id == t.id && next.done > t.done);
		t = next;
	}
	CHECK(waitFor<TransferProgress>(*client).state == TransferState::Done);

	const std::uint32_t missing = client->download({"nowhere", "x"}, "unused");
	const TransferProgress failed = waitFor<TransferProgress>(*client);
	CHECK(failed.id == missing && failed.state == TransferState::Failed);

	client->createFolder({}, "new");
	CHECK(waitFor<Failure>(*client).action == "create folder");

	CHECK(parsePath("/a//b/") == (Path{"a", "b"}));
	CHECK(parsePath("/").empty() && formatPath({}) == "/");
	CHECK(formatPath({"a", "b c"}) == "/a/b c");
	CHECK(localFileName("../x") == ".._x" && localFileName("..") == "download");

	client->listNewsGroups();
	const NewsGroupList groups = waitFor<NewsGroupList>(*client);
	for (const NewsGroup &g : groups.groups) {
		client->listNews(g.id);
		const NewsMessageList list = waitFor<NewsMessageList>(*client);
		CHECK(list.groupId == g.id && list.messages.size() == g.messages);
		if (!list.messages.empty()) {
			client->readNews(g.id, list.messages.front().id);
			CHECK(!waitFor<NewsBody>(*client).text.empty());
		}
	}

	client->disconnect();
	CHECK(waitFor<UserListChanged>(*client).users.empty());
	waitFor<Disconnected>(*client);
}
