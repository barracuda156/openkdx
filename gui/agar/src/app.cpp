#include "app.hpp"

#include "top_menu.hpp"

#include <cctype>
#include <ctime>

template <class... Fs> struct Overloaded : Fs... {
	using Fs::operator()...;
};
template <class... Fs> Overloaded(Fs...) -> Overloaded<Fs...>;

namespace {

// The name of a connection that was given none, as the original makes it.
std::string hostAndPort(const kdx::ConnectOptions &server)
{
	const bool v6 = server.host.find(':') != std::string::npos;
	return (v6 ? "[" + server.host + "]" : server.host) + ":" + std::to_string(server.port);
}

// The core's reasons are lower case and have no full stop.
std::string sentence(std::string text)
{
	if (!text.empty() && std::islower(static_cast<unsigned char>(text[0])))
		text[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(text[0])));
	if (!text.empty() && text.back() != '.' && text.back() != '!' && text.back() != '?')
		text += '.';
	return text;
}

std::string unreadable(const std::string &address)
{
	if (address.empty())
		return "Type the address of a server or a tracker.";
	return "The address \"" + address + "\" cannot be read. Type a host name or number, and "
	       "a port after a colon if it is not the usual one (10700, or 10800 for a tracker): "
	       "kdx.example.org:10701, or [::1]:10701 for IPv6.";
}

} // namespace

App::App(const Options &options)
    : options_(options), client_(kdx::makeClient()), trackerClient_(kdx::makeClient()),
      toolbar(*this), files(*this, *client_),
      chat(*this, *client_), users(*this), news(*client_), addressBook(*this),
      connectWindow(ServerWindow::Connect,
                    [this](const kdx::Bookmark &values) { return submitConnect(values); }),
      bookmarkWindow(ServerWindow::Bookmark,
                     [this](const kdx::Bookmark &values) { return submitBookmark(values); })
{
	sink_ = AG_AddEventSink(AG_SINK_READ, client_->notifyFd(), 0, onNotify, "%p", this);
	trackerSink_ = AG_AddEventSink(AG_SINK_READ, trackerClient_->notifyFd(), 0, onTrackerNotify,
	                               "%p", this);
	if (sink_ == nullptr || trackerSink_ == nullptr)
		AG_FatalError(nullptr);

	AG_WindowShow(toolbar.window);
	installTopMenu(*this);
	loadBook();

	const kdx::ConnectOptions &server = options_.server;
	if (!server.host.empty()) {
		// As if typed into the Connect window.
		kdx::Bookmark typed;
		typed.address = kdx::formatAddress(server);
		typed.login = server.login == kdx::ConnectOptions().login ? "" : server.login;
		typed.password = server.password;
		connectWindow.fill(typed);
		connectTo(server, "", -1);
	}
}

App::~App()
{
	AG_DelEventSink(sink_);
	AG_DelEventSink(trackerSink_);
}

int App::onTrackerNotify(AG_EventSink *, AG_Event *event)
{
	App *app = static_cast<App *>(AG_PTR(1));
	kdx::Event e;
	while (app->trackerClient_->poll(e))
		app->tracker.apply(e);
	return 0;
}

void App::openTracker(const kdx::ConnectOptions &server, const std::string &name)
{
	tracker.open(server, name.empty() ? hostAndPort(server) : name);
}

static kdx::Bookmark bookmarkOf(const kdx::TrackerServer &listed)
{
	kdx::ConnectOptions server;
	server.host = listed.host;
	server.port = listed.port;
	kdx::Bookmark b;
	b.name = listed.name;
	b.address = kdx::formatAddress(server);
	return b;
}

void App::connectToListed(const kdx::TrackerServer &listed)
{
	if (submitConnect(bookmarkOf(listed)))
		connectWindow.fill(bookmarkOf(listed));
}

void App::openListedInConnect(const kdx::TrackerServer &listed)
{
	connectFrom_ = -1;
	connectWindow.open(bookmarkOf(listed));
}

void App::bookmarkListed(const kdx::TrackerServer &listed)
{
	editing_ = -1;
	bookmarkWindow.open(bookmarkOf(listed));
}

int App::onNotify(AG_EventSink *, AG_Event *event)
{
	App *app = static_cast<App *>(AG_PTR(1));
	kdx::Event e;
	while (app->client_->poll(e))
		app->apply(e);
	return 0;
}

void App::showMessages()
{
	privateMessages.show();
}

void App::openPrivateMessage(const kdx::User &user)
{
	privateMessages.open(user);
}

void App::showConnect()
{
	connectFrom_ = -1;
	connectWindow.open();
}

bool App::submitConnect(const kdx::Bookmark &values)
{
	kdx::ConnectOptions server;
	if (!kdx::connectOptions(values, options_.server.name, server)) {
		showMessage(unreadable(values.address));
		return false;
	}
	if (values.tracker)
		openTracker(server, values.name);
	else
		connectTo(server, values.name, connectFrom_);
	return true;
}

void App::connectTo(const kdx::ConnectOptions &server, const std::string &name, int bookmark)
{
	endSession();
	sessionName_ = name.empty() ? hostAndPort(server) : name;
	sessionBookmark_ = bookmark;
	link_ = Link::Connecting;
	updateStatus();
	client_->connect(server);
}

// Gives up the current session, if there is one. Its Disconnected comes later.
void App::endSession()
{
	if (link_ == Link::Idle)
		return;
	if (link_ == Link::Connected)
		chat.addNotice("disconnected");
	abandoned_++;
	link_ = Link::Idle;
	updateStatus();
}

// A refused command is shown where the user is looking: in a message for what
// they asked for in a window, in the News window for its lists, and in the
// chat for the rest, which includes what the program asks for at a login.
void App::report(const kdx::Failure &failure)
{
	const std::string &action = failure.action;
	std::string text = failureMessage(failure);
	if (action == "list news groups" || action == "list news" || action == "read news") {
		news.showFailure(text);
		return;
	}
	for (const char *asked : {"create folder", "rename", "delete", "move", "alias",
	                          "private message", "post news"}) {
		if (action == asked) {
			showMessage(text);
			return;
		}
	}
	const std::size_t gap = text.find("\n\n");
	if (gap != std::string::npos)
		text.replace(gap, 2, " ");
	chat.addNotice(text);
}

bool App::canCloseFocusedWindow() const
{
	return agWindowFocused != nullptr && agWindowFocused != toolbar.window;
}

void App::closeFocusedWindow()
{
	if (canCloseFocusedWindow())
		AG_PostEvent(agWindowFocused, "window-close", nullptr);
}

// As if typed with Command held, to the widget that has the keyboard.
void App::commandKey(AG_KeySym key)
{
	AG_Window *win = agWindowFocused;
	if (win == nullptr)
		return;
	AG_Keyboard *kbd = AGWIDGET(win)->drv->kbd;
	const Uint held = kbd->modState;
	kbd->modState = AG_KEYMOD_LMETA;
	AG_ProcessKey(kbd, win, AG_KEY_PRESSED, key, 0);
	AG_ProcessKey(kbd, win, AG_KEY_RELEASED, key, 0);
	kbd->modState = held;
}

void App::updateStatus()
{
	toolbar.showStatus(link_ == Link::Connecting, connected() ? 1 : 0, transfers.running());
}

void App::disconnect()
{
	if (link_ == Link::Idle)
		return;
	client_->disconnect();
	endSession();
}

void App::newBookmark()
{
	editing_ = -1;
	bookmarkWindow.open(kdx::Bookmark());
}

void App::editBookmark()
{
	const int row = addressBook.selected();
	if (row == -1)
		return;
	editing_ = row;
	bookmarkWindow.open(book_.items()[row]);
}

void App::openBookmarkInConnect()
{
	const int row = addressBook.selected();
	if (row == -1)
		return;
	connectFrom_ = row;
	connectWindow.open(book_.items()[row]);
}

void App::deleteBookmark()
{
	const int row = addressBook.selected();
	if (row == -1)
		return;
	book_.items().erase(book_.items().begin() + row);
	forgetBookmark(row);
	saveBook();
	addressBook.fill(book_.items(), -1);
}

void App::connectBookmark()
{
	const int row = addressBook.selected();
	if (row == -1)
		return;
	const kdx::Bookmark &bookmark = book_.items()[row];
	kdx::ConnectOptions server;
	if (!kdx::connectOptions(bookmark, options_.server.name, server)) {
		showMessage(unreadable(bookmark.address));
		return;
	}
	if (bookmark.tracker)
		openTracker(server, bookmark.name);
	else
		connectTo(server, bookmark.name, row);
}

bool App::submitBookmark(const kdx::Bookmark &values)
{
	kdx::ConnectOptions server;
	if (values.name.empty()) {
		showMessage("Give the bookmark a name.");
		return false;
	}
	server.tracker = values.tracker;
	if (!kdx::parseAddress(values.address, server)) {
		showMessage(unreadable(values.address));
		return false;
	}
	std::vector<kdx::Bookmark> &items = book_.items();
	if (editing_ == -1) {
		items.push_back(values);
		editing_ = static_cast<int>(items.size()) - 1;
	} else {
		kdx::Bookmark &b = items[editing_];
		const kdx::Bookmark old = b;
		b = values;
		b.connects = old.connects;
		b.lastConnect = old.lastConnect;
	}
	saveBook();
	addressBook.fill(items, editing_);
	return true;
}

// Keeps the remembered indices right after items()[index] was removed.
void App::forgetBookmark(int index)
{
	for (int *i : {&sessionBookmark_, &connectFrom_, &editing_}) {
		if (*i == index)
			*i = -1;
		else if (*i > index)
			(*i)--;
	}
}

void App::loadBook()
{
	const std::string file =
	    options_.addressBook.empty() ? kdx::defaultAddressBookFile() : options_.addressBook;
	std::string error;
	bookSaves_ = book_.load(file, error);
	if (!bookSaves_)
		showMessage(sentence(error) + " Changes to it will not be saved.\n\n" + file);
	addressBook.fill(book_.items(), -1);
}

void App::saveBook()
{
	std::string error;
	if (bookSaves_ && !book_.save(error))
		showMessage(sentence(error) + "\n\n" + book_.file());
}

void App::apply(const kdx::Event &event)
{
	std::visit(Overloaded{
	               [this](const kdx::Connected &) {
		               if (abandoned_ > 0 || link_ != Link::Connecting)
			               return;
		               link_ = Link::Connected;
		               updateStatus();
		               greeting.clear();
		               privateMessages.reset();
		               for (AG_Window *w : {users.window, chat.window, files.window})
			               AG_WindowShow(w);
		               files.setSessionName(sessionName_);
		               chat.setSessionName(sessionName_);
		               files.openPath(options_.path);
		               news.refresh();
		               if (sessionBookmark_ != -1) {
			               book_.connected(static_cast<std::size_t>(sessionBookmark_),
			                               std::time(nullptr));
			               saveBook();
			               addressBook.fill(book_.items(), addressBook.selected());
		               }
	               },
	               [this](const kdx::Disconnected &e) {
		               files.clear();
		               news.clear();
		               chat.setSessionName("");
		               users.apply({});
		               chat.apply(kdx::UserListChanged{});
		               if (abandoned_ > 0) {
			               abandoned_--;
			               return;
		               }
		               const bool loggedIn = link_ == Link::Connected;
		               link_ = Link::Idle;
		               updateStatus();
		               if (loggedIn)
			               chat.addNotice("disconnected: " + e.reason);
		               showMessage((loggedIn ? "The connection to " + sessionName_ + " was lost."
		                                     : "Could not connect to " + sessionName_ + ".") +
		                           "\n\n" + sentence(e.reason));
	               },
	               [](const kdx::ServerInfo &) {},
	               [](const kdx::TrackerGroupList &) {},
	               [](const kdx::TrackerServerList &) {},
	               [this](const kdx::Greeting &e) {
		               if (abandoned_ == 0 && link_ == Link::Connected)
			               greeting.show(sessionName_, e.text);
	               },
	               [this](const kdx::FileInfo &e) { fileInfo.apply(e); },
	               [this](const kdx::ChatLine &e) { chat.apply(e); },
	               [this](const kdx::PrivateMessage &e) {
		               if (abandoned_ == 0 && link_ == Link::Connected)
			               privateMessages.apply(e);
	               },
	               [this](const kdx::Failure &e) { report(e); },
	               [this](const kdx::DirListing &e) { files.apply(e); },
	               [this](const kdx::UserListChanged &e) {
		               users.apply(e);
		               chat.apply(e);
	               },
	               [this](const kdx::TransferProgress &e) {
		               transfers.apply(e, sessionName_);
		               updateStatus();
	               },
	               [this](const kdx::NewsGroupList &e) { news.apply(e); },
	               [this](const kdx::NewsMessageList &e) { news.apply(e); },
	               [this](const kdx::NewsBody &e) { news.apply(e); },
	               [this](const kdx::NewsChanged &e) { news.apply(e); },
	           },
	           event);
}
