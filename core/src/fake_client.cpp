#include <kdx/client.hpp>
#include <kdx/event_queue.hpp>

#include <algorithm>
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
	return {std::move(name), true, 0, kBaseTime + daysLater * kDay};
}

DirEntry file(std::string name, std::uint64_t size, int daysLater = 0)
{
	return {std::move(name), false, size, kBaseTime + daysLater * kDay};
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
	    {"General News", 4, "Yeah..."},
	    {"Related Servers/Sites", 2, "Post servers and sites here"},
	    {"Server Updates", 1, "Regarding server changes"},
	    {"Chat Quotes", 0, "Chat logs for later"},
	};
	return groups;
}

struct Article {
	const char *group, *title, *from, *text;
};

constexpr Article kArticles[] = {
    {"General News", "Welcome", "KDX",
     "Welcome to KDX!\nThis is the first news message in this newsgroup. Use the Post "
     "button to post another.\n\nNews from every server is kept in a different newsgroup."},
    {"General News", "welcome!", "netfreak", "Good to see everyone here."},
    {"General News", "upload", "Atomical", "I uploaded the archive to the requests folder."},
    {"General News", "(no title)", "netfreak", "test"},
    {"Related Servers/Sites", "mirror", "suger", "There is a mirror in downloads/mac."},
    {"Related Servers/Sites", "old tracker", "sixfoot", "Does anyone still run a tracker?"},
    {"Server Updates", "new disk", "netfreak", "The file area moved to a new disk."},
};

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

	void connect(const std::string &host) override
	{
		post([this, host] { onConnect(host); });
	}

	void disconnect() override
	{
		post([this] { onDisconnect(); });
	}

	void sendChat(const std::string &text) override
	{
		post([this, text] {
			if (connected_)
				queue_.push(ChatLine{"guest", text});
		});
	}

	void listDir(const std::string &path) override
	{
		post([this, path] { onListDir(path); });
	}

	void download(const std::string &path) override
	{
		post([this, path] { onDownload(path); });
	}

	void listNewsGroups() override
	{
		post([this] { queue_.push(NewsGroupList{newsGroups()}); });
	}

	void listNews(const std::string &group) override
	{
		post([this, group] {
			NewsMessageList list{group, {}};
			std::uint32_t id = 0;
			for (const Article &a : kArticles) {
				id++;
				if (group == a.group)
					list.messages.push_back({id, a.title, a.from});
			}
			queue_.push(std::move(list));
		});
	}

	void readNews(const std::string &group, std::uint32_t id) override
	{
		post([this, group, id] {
			if (id >= 1 && id <= std::size(kArticles))
				queue_.push(NewsBody{group, id, kArticles[id - 1].text});
		});
	}

	int notifyFd() const override { return queue_.notifyFd(); }
	bool poll(Event &out) override { return queue_.poll(out); }

private:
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
			if (transfer_->done == transfer_->total)
				transfer_.reset();
		}
	}

	void onConnect(const std::string &host)
	{
		connected_ = true;
		users_ = {{1, "netfreak"}, {2, "suger"}, {3, "Atomical"}, {4, "sixfoot"}, {5, "guest"}};
		queue_.push(Connected{host});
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
		transfer_.reset();
		users_.clear();
		queue_.push(UserListChanged{});
		queue_.push(Disconnected{"closed by user"});
	}

	void onListDir(const std::string &path)
	{
		const auto it = tree_.find(path);
		if (it == tree_.end())
			queue_.push(DirListing{path, {}, "no such folder"});
		else
			queue_.push(DirListing{path, it->second, ""});
	}

	void onDownload(const std::string &path)
	{
		if (transfer_)
			return;
		const std::size_t slash = path.rfind('/');
		if (slash == std::string::npos)
			return;
		const std::string name = path.substr(slash + 1);
		const auto it = tree_.find(slash == 0 ? "/" : path.substr(0, slash));
		if (it == tree_.end())
			return;
		for (const DirEntry &e : it->second) {
			if (e.name == name && !e.isDir) {
				transfer_ = TransferProgress{++transferId_, name, 0, e.size};
				queue_.push(*transfer_);
				nextTransfer_ = Clock::now() + options_.transferInterval;
				return;
			}
		}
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
	std::uint32_t transferId_ = 0;
	Clock::time_point nextTransfer_{};

	std::thread worker_; // last: started after everything above exists
};

} // namespace

std::unique_ptr<Client> makeFakeClient(const FakeOptions &options)
{
	return std::make_unique<FakeClient>(options);
}

} // namespace kdx
