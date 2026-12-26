#pragma once

#include "chat_window.hpp"
#include "file_browser.hpp"
#include "news_window.hpp"
#include "options.hpp"
#include "toolbar.hpp"
#include "transfers_window.hpp"
#include "user_list.hpp"

#include <kdx/client.hpp>

#include <memory>

class App {
public:
	explicit App(const Options &options);
	~App();
	App(const App &) = delete;
	App &operator=(const App &) = delete;

	const Options &options() const { return options_; }

	void toggleConnection();
	void showFileBrowser() { showAndFocus(files.window); }
	void showChat() { showAndFocus(chat.window); }
	void showNews() { showAndFocus(news.window); }
	void showTransfers() { showAndFocus(transfers.window); }
	void showUserList() { showAndFocus(users.window); }
	void quit() { AG_Terminate(0); }

private:
	Options options_;
	std::unique_ptr<kdx::Client> client_;
	AG_EventSink *sink_ = nullptr;
	bool connected_ = false;

	static int onNotify(AG_EventSink *, AG_Event *event);
	void apply(const kdx::Event &event);

public:
	Toolbar toolbar;
	FileBrowser files;
	ChatWindow chat;
	UserList users;
	NewsWindow news;
	TransfersWindow transfers;
};
