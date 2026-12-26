#pragma once

#include "address_book_window.hpp"
#include "chat_window.hpp"
#include "file_browser.hpp"
#include "greeting_window.hpp"
#include "info_window.hpp"
#include "local_chooser.hpp"
#include "message_window.hpp"
#include "messages_window.hpp"
#include "news_window.hpp"
#include "options.hpp"
#include "prompt_window.hpp"
#include "server_window.hpp"
#include "toolbar.hpp"
#include "tracker_window.hpp"
#include "transfers_window.hpp"
#include "user_list.hpp"

#include <kdx/address_book.hpp>
#include <kdx/client.hpp>

#include <memory>
#include <string>

class App {
public:
	explicit App(const Options &options);
	~App();
	App(const App &) = delete;
	App &operator=(const App &) = delete;

	const Options &options() const { return options_; }
	const kdx::AddressBook &book() const { return book_; }
	bool connected() const { return link_ == Link::Connected; }
	// A connection exists or is being made.
	bool linked() const { return link_ != Link::Idle; }
	// The name of the current or the last connection.
	const std::string &sessionName() const { return sessionName_; }

	void showCommands();
	void showMessages();
	void openPrivateMessage(const kdx::User &user);
	void showConnect();
	void disconnect();
	void showAddressBook() { showAndFocus(addressBook.window); }
	void showFileBrowser() { showAndFocus(files.window); }
	void showChat() { showAndFocus(chat.window); }
	void showNews() { showAndFocus(news.window); }
	void showTransfers() { showAndFocus(transfers.window); }
	void showUserList() { showAndFocus(users.window); }
	void showAbout();
	void quit() { AG_Terminate(0); }

	// For the menu bar. The window that has the keyboard, unless it is the
	// button bar, whose closing ends the program.
	bool canCloseFocusedWindow() const;
	void closeFocusedWindow();
	void editCut() { commandKey(AG_KEY_X); }
	void editCopy() { commandKey(AG_KEY_C); }
	void editPaste() { commandKey(AG_KEY_V); }
	void editSelectAll() { commandKey(AG_KEY_A); }

	// The Address Book's buttons and its list, on the selected bookmark.
	void newBookmark();
	void editBookmark();
	void openBookmarkInConnect();
	void deleteBookmark();
	void connectBookmark();

	void showMessage(const std::string &text) { message.show(text); }

	// For the tracker window, on a server that a tracker lists: a guest login
	// at once, the Connect window filled in, or the Bookmark window filled in.
	void connectToListed(const kdx::TrackerServer &server);
	void openListedInConnect(const kdx::TrackerServer &server);
	void bookmarkListed(const kdx::TrackerServer &server);

private:
	enum class Link { Idle, Connecting, Connected };

	Options options_;
	std::unique_ptr<kdx::Client> client_;
	// A tracker is read over a connection of its own, beside the server's.
	std::unique_ptr<kdx::Client> trackerClient_;
	AG_EventSink *sink_ = nullptr;
	AG_EventSink *trackerSink_ = nullptr;
	kdx::AddressBook book_;
	// False after a failed load: a save would replace the file that could not be read.
	bool bookSaves_ = true;

	Link link_ = Link::Idle;
	// Sessions given up whose Disconnected event has not arrived yet. The
	// events of a session come in order, and each one that began ends with
	// exactly one Disconnected.
	int abandoned_ = 0;
	std::string sessionName_;
	// Bookmark indices, -1 for none: the current session's, the one the
	// Connect window was filled from and the one the Bookmark window edits.
	int sessionBookmark_ = -1;
	int connectFrom_ = -1;
	int editing_ = -1;

	static int onNotify(AG_EventSink *, AG_Event *event);
	static int onTrackerNotify(AG_EventSink *, AG_Event *event);
	void openTracker(const kdx::ConnectOptions &tracker, const std::string &name);
	void apply(const kdx::Event &event);

	bool submitConnect(const kdx::Bookmark &values);
	bool submitBookmark(const kdx::Bookmark &values);
	void connectTo(const kdx::ConnectOptions &server, const std::string &name, int bookmark);
	void endSession();
	void commandKey(AG_KeySym key);
	void updateStatus();
	void report(const kdx::Failure &failure);
	void loadBook();
	void saveBook();
	void forgetBookmark(int index);

public:
	Toolbar toolbar;
	FileBrowser files;
	ConfirmWindow confirm;
	InfoWindow fileInfo{*this};
	LocalChooser localChooser{*this};
	PromptWindow prompt;
	ChatWindow chat;
	UserList users;
	NewsWindow news;
	TransfersWindow transfers{*client_};
	GreetingWindow greeting;
	TrackerWindow tracker{*this, *trackerClient_};
	MessagesWindow privateMessages{*this, *client_};
	AddressBookWindow addressBook;
	ServerWindow connectWindow;
	ServerWindow bookmarkWindow;
	MessageWindow message;
};
