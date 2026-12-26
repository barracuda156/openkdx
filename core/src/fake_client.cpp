#include <kdx/event_queue.hpp>
#include <kdx/fake_client.hpp>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

namespace kdx {
namespace {

using Clock = std::chrono::steady_clock;

// 2012-10-03 20:15 UTC, the date most of the reference listing carries.
constexpr std::int64_t kBaseTime = 1349295300;
constexpr std::int64_t kDay = 86400;

DirEntry folder(std::string name, int daysLater = 0)
{
	return {std::move(name), true, 0, kBaseTime + daysLater * kDay, ""};
}

DirEntry file(std::string name, std::uint64_t size, int daysLater = 0)
{
	return {std::move(name), false, size, kBaseTime + daysLater * kDay, ""};
}

using Tree = std::map<std::string, std::vector<DirEntry>>;

Tree makeTree()
{
	Tree t;
	t["/"] = {
	    folder("higher intellect", 1787), folder("www.preterhuman.net", 3342),
	    folder("---------------------------"), folder(".finderinfo", 318),
	    folder("audio zone", 2148), folder("car central"), folder("cellular central"),
	    folder("downloads", 1284), folder("footage and film archive"),
	    folder("hotline and kdx archive", 2376), folder("members section"),
	    folder("requests"), folder("server info"),
	    file("readme.txt", 1740), file("KDXClient.sit", 2202009, 12),
	};
	t["/audio zone"] = {folder("live sets", 40), folder("radio", 41),
	                    file("theme.mp3", 4404019, 42), file("intro.aiff", 10485760, 43)};
	t["/audio zone/live sets"] = {file("2002-11-08 warehouse.mp3", 58720256, 50),
	                              file("2003-02-14 rooftop.mp3", 61865984, 51)};
	t["/downloads"] = {folder("big list", 1), folder("mac", 2), folder("windows", 3),
	                   file("index.html", 18022, 4)};
	t["/downloads/mac"] = {file("StuffIt Expander.sit", 3250585, 5),
	                       file("Fetch 4.0.3.hqx", 1887436, 6)};
	t["/downloads/windows"] = {file("setup.exe", 912384, 7)};
	t["/hotline and kdx archive"] = {file("KDXServer.zip", 1468006, 8),
	                                 file("Hotline 1.8.5.sit", 1572864, 9),
	                                 file("\xd0\xbf\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82.txt", 312, 10)};
	t["/server info"] = {file("rules.txt", 2211), file("uptime.log", 90112, 3000)};

	std::vector<DirEntry> &big = t["/downloads/big list"];
	big.reserve(5000);
	for (int i = 0; i < 5000; i++) {
		std::string n = std::to_string(i + 1);
		big.push_back(file("item " + std::string(4 - n.size(), '0') + n + ".dat",
		                   1024u * (static_cast<unsigned>(i) % 977 + 1), i % 3000));
	}
	// Every listed folder resolves, even when it has no contents above.
	for (const auto &[path, entries] : Tree(t))
		for (const DirEntry &e : entries)
			if (e.isDir)
				t.try_emplace((path == "/" ? "" : path) + "/" + e.name);
	return t;
}

const std::vector<NewsGroup> &newsGroups()
{
	static const std::vector<NewsGroup> groups = {
	    {1, "General News", 4, "Yeah..."},
	    {2, "Related Servers/Sites", 2, "Post servers and sites here"},
	    {3, "Server Updates", 1, "Regarding server changes"},
	    {4, "Chat Quotes", 0, "Chat logs for later"},
	};
	return groups;
}

struct Article {
	std::uint32_t group;
	const char *title, *from, *text;
};

constexpr Article kArticles[] = {
    {1, "Welcome", "KDX",
     "Welcome to KDX!\nThis is the first news message in this newsgroup. Use the Post "
     "button to post another.\n\nNews from every server is kept in a different newsgroup."},
    {1, "welcome!", "netfreak", "Good to see everyone here."},
    {1, "upload", "Atomical", "I uploaded the archive to the requests folder."},
    {1, "(no title)", "netfreak", "test"},
    {2, "mirror", "suger", "There is a mirror in downloads/mac."},
    {2, "old tracker", "sixfoot", "Does anyone still run a tracker?"},
    {3, "new disk", "netfreak", "The file area moved to a new disk."},
};

constexpr const char *kUnsupported = "the simulated server cannot do this";

constexpr const char *kChat[][2] = {
    {"netfreak", "hey, welcome back"},
    {"suger", "is the file archive up again?"},
    {"netfreak", "yes, everything under hotline and kdx archive has been restored, "
                 "including the old server builds and the documentation that came with them"},
    {"Atomical", "\xd0\xbf\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82, caf\xc3\xa9 \xc3\xa9t\xc3\xa9"},
    {"suger", "thanks!"},
};

class FakeClient final : public Client {
public:
	explicit FakeClient(const FakeOptions &options)
	    : options_(options), tree_(makeTree()), worker_([this] { run(); })
	{
	}

	~FakeClient() override
	{
		{
			std::lock_guard<std::mutex> lock(mutex_);
			stop_ = true;
		}
		wake_.notify_one();
		worker_.join();
	}

	void connect(const ConnectOptions &options) override
	{
		post([this, options] { onConnect(options); });
	}

	void disconnect() override
	{
		post([this] { onDisconnect(); });
	}

	void sendChat(const std::string &text) override
	{
		post([this, text] {
			if (connected_)
				queue_.push(ChatLine{self_, text, kSelfId});
		});
	}

	void sendPrivateMessage(std::uint32_t userId, const std::string &text) override
	{
		post([this, userId, text] {
			for (const User &u : users_)
				if (u.id == userId && userId != kSelfId)
					queue_.push(PrivateMessage{u.id, u.name, "re: " + text});
		});
	}

	void listDir(const Path &folder) override
	{
		post([this, folder] { onListDir(folder); });
	}

	void createFolder(const Path &, const std::string &) override { refuse("create folder"); }
	void rename(const Path &, const std::string &) override { refuse("rename"); }
	void moveToTrash(const Path &, const std::vector<std::string> &) override { refuse("delete"); }
	void move(const Path &, const std::vector<std::string> &, const Path &) override
	{
		refuse("move");
	}

	void alias(const Path &, const std::vector<std::string> &, const Path &) override
	{
		refuse("alias");
	}
	void getInfo(const Path &item) override { queue_.push(FileInfo{item, {}, 0, "not supported"}); }
	void listTrackerGroups() override { queue_.push(TrackerGroupList{{}, "not supported"}); }
	void listTrackerServers(const std::string &group) override
	{
		queue_.push(TrackerServerList{group, {}, "not supported"});
	}

	std::uint32_t download(const Path &file, const std::string &) override
	{
		const std::uint32_t id = ++nextTransferId_;
		post([this, id, file] { onDownload(id, file); });
		return id;
	}

	std::uint32_t upload(const std::string &localFile, const Path &) override
	{
		const std::uint32_t id = ++nextTransferId_;
		post([this, id, localFile] {
			const std::size_t slash = localFile.rfind('/');
			TransferProgress t;
			t.id = id;
			t.name = localFile.substr(slash == std::string::npos ? 0 : slash + 1);
			t.total = 1048576;
			t.upload = true;
			startTransfer(t);
		});
		return id;
	}

	void cancelTransfer(std::uint32_t id) override
	{
		post([this, id] {
			if (!transfer_ || transfer_->id != id)
				return;
			transfer_->state = TransferState::Cancelled;
			queue_.push(*transfer_);
			transfer_.reset();
		});
	}

	void listNewsGroups() override
	{
		post([this] { queue_.push(NewsGroupList{newsGroups()}); });
	}

	void listNews(std::uint32_t groupId) override
	{
		post([this, groupId] {
			NewsMessageList list{groupId, {}};
			std::uint32_t id = 0;
			for (const Article &a : kArticles) {
				id++;
				if (groupId == a.group)
					list.messages.push_back({id, a.title, a.from, kBaseTime + id * kDay});
			}
			queue_.push(std::move(list));
		});
	}

	void readNews(std::uint32_t groupId, std::uint32_t id) override
	{
		post([this, groupId, id] {
			if (id >= 1 && id <= std::size(kArticles))
				queue_.push(NewsBody{groupId, id, kArticles[id - 1].text});
		});
	}

	void postNews(std::uint32_t, const std::string &, const std::string &) override
	{
		refuse("post news");
	}

	int notifyFd() const override { return queue_.notifyFd(); }
	bool poll(Event &out) override { return queue_.poll(out); }

private:
	static constexpr std::uint32_t kSelfId = 5;

	void refuse(const char *action)
	{
		post([this, action] { queue_.push(Failure{action, kUnsupported}); });
	}

	void post(std::function<void()> task)
	{
		{
			std::lock_guard<std::mutex> lock(mutex_);
			tasks_.push_back(std::move(task));
		}
		wake_.notify_one();
	}

	void run()
	{
		std::unique_lock<std::mutex> lock(mutex_);
		while (!stop_) {
			if (!tasks_.empty()) {
				std::function<void()> task = std::move(tasks_.front());
				tasks_.pop_front();
				lock.unlock();
				task();
				lock.lock();
				continue;
			}
			std::optional<Clock::time_point> next = nextChat_;
			if (transfer_ && (!next || nextTransfer_ < *next))
				next = nextTransfer_;
			if (!next) {
				wake_.wait(lock);
				continue;
			}
			if (Clock::now() < *next) {
				wake_.wait_until(lock, *next);
				continue;
			}
			lock.unlock();
			tick();
			lock.lock();
		}
	}

	void tick()
	{
		const Clock::time_point now = Clock::now();
		if (nextChat_ && now >= *nextChat_) {
			const auto &line = kChat[chatIndex_++ % std::size(kChat)];
			queue_.push(ChatLine{line[0], line[1]});
			nextChat_ = now + options_.chatInterval;
			if (chatIndex_ == 3)
				addUser("late arrival");
		}
		if (transfer_ && now >= nextTransfer_) {
			transfer_->done = std::min(transfer_->total,
			                           transfer_->done + transfer_->total / 40 + 1);
			queue_.push(*transfer_);
			nextTransfer_ = now + options_.transferInterval;
			if (transfer_->done == transfer_->total) {
				transfer_->state = TransferState::Done;
				queue_.push(*transfer_);
				transfer_.reset();
			}
		}
	}

	void onConnect(const ConnectOptions &options)
	{
		connected_ = true;
		self_ = options.name.empty() ? options.login : options.name;
		users_ = {{1, "netfreak"}, {2, "suger"}, {3, "Atomical"}, {4, "sixfoot"}, {kSelfId, self_}};
		queue_.push(Connected{options.host});
		queue_.push(ServerInfo{options.host, "Nothing here is real", options.host, kSelfId});
		queue_.push(UserListChanged{users_});
		queue_.push(ChatLine{"", "Public Chat: " + std::to_string(users_.size()) + " users here"});
		nextChat_ = Clock::now() + options_.chatInterval;
	}

	void onDisconnect()
	{
		if (!connected_)
			return;
		connected_ = false;
		nextChat_.reset();
		if (transfer_) {
			transfer_->state = TransferState::Cancelled;
			queue_.push(*transfer_);
			transfer_.reset();
		}
		users_.clear();
		queue_.push(UserListChanged{});
		queue_.push(Disconnected{""});
	}

	void onListDir(const Path &path)
	{
		const auto it = tree_.find(formatPath(path));
		if (it == tree_.end())
			queue_.push(DirListing{path, {}, "no such folder"});
		else
			queue_.push(DirListing{path, it->second, ""});
	}

	void onDownload(std::uint32_t id, const Path &path)
	{
		TransferProgress t;
		t.id = id;
		t.name = path.empty() ? "" : path.back();
		const auto it = path.empty() ? tree_.end()
		                             : tree_.find(formatPath(Path(path.begin(), path.end() - 1)));
		if (it != tree_.end()) {
			for (const DirEntry &e : it->second) {
				if (e.name == t.name && !e.isDir) {
					t.total = e.size;
					startTransfer(t);
					return;
				}
			}
		}
		t.state = TransferState::Failed;
		t.error = "no such file";
		queue_.push(t);
	}

	// One at a time is all the simulation needs.
	void startTransfer(TransferProgress t)
	{
		if (transfer_) {
			t.state = TransferState::Failed;
			t.error = "another transfer is running";
			queue_.push(t);
			return;
		}
		transfer_ = t;
		queue_.push(t);
		nextTransfer_ = Clock::now() + options_.transferInterval;
	}

	void addUser(std::string name)
	{
		users_.push_back({static_cast<std::uint32_t>(users_.size() + 1), name});
		queue_.push(UserListChanged{users_});
		queue_.push(ChatLine{"", name + " has joined"});
	}

	const FakeOptions options_;
	const Tree tree_;
	EventQueue queue_;

	std::mutex mutex_;
	std::condition_variable wake_;
	std::deque<std::function<void()>> tasks_;
	bool stop_ = false;

	// Worker thread only.
	bool connected_ = false;
	std::vector<User> users_;
	std::size_t chatIndex_ = 0;
	std::optional<Clock::time_point> nextChat_;
	std::optional<TransferProgress> transfer_;
	Clock::time_point nextTransfer_{};
	std::string self_;

	std::atomic<std::uint32_t> nextTransferId_{0};

	std::thread worker_; // last: started after everything above exists
};

} // namespace

std::unique_ptr<Client> makeFakeClient(const FakeOptions &options)
{
	return std::make_unique<FakeClient>(options);
}

} // namespace kdx
