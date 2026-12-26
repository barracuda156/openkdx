#include "app.hpp"

template <class... Fs> struct Overloaded : Fs... {
	using Fs::operator()...;
};
template <class... Fs> Overloaded(Fs...) -> Overloaded<Fs...>;

App::App(const Options &options)
    : options_(options), client_(kdx::makeFakeClient()), toolbar(*this), files(*client_),
      chat(*client_), news(*client_)
{
	sink_ = AG_AddEventSink(AG_SINK_READ, client_->notifyFd(), 0, onNotify, "%p", this);
	if (sink_ == nullptr)
		AG_FatalError(nullptr);

	for (AG_Window *w : {toolbar.window, users.window, chat.window, files.window})
		AG_WindowShow(w);
	toggleConnection();
}

App::~App()
{
	AG_DelEventSink(sink_);
}

int App::onNotify(AG_EventSink *, AG_Event *event)
{
	App *app = static_cast<App *>(AG_PTR(1));
	kdx::Event e;
	while (app->client_->poll(e))
		app->apply(e);
	return 0;
}

void App::toggleConnection()
{
	if (connected_)
		client_->disconnect();
	else
		client_->connect("fake server");
}

void App::apply(const kdx::Event &event)
{
	std::visit(Overloaded{
	               [this](const kdx::Connected &e) {
		               connected_ = true;
		               toolbar.setStatus("connected to " + e.server);
		               files.openPath(options_.path);
		               news.refresh();
	               },
	               [this](const kdx::Disconnected &e) {
		               connected_ = false;
		               toolbar.setStatus("not connected");
		               chat.addNotice("disconnected: " + e.reason);
		               files.clear();
		               news.clear();
	               },
	               [this](const kdx::ChatLine &e) { chat.apply(e); },
	               [this](const kdx::DirListing &e) { files.apply(e); },
	               [this](const kdx::UserListChanged &e) { users.apply(e); },
	               [this](const kdx::TransferProgress &e) {
		               transfers.apply(e);
		               toolbar.setStatus(e.name + " " + std::to_string(transfers.percent) + "%");
	               },
	               [this](const kdx::NewsGroupList &e) { news.apply(e); },
	               [this](const kdx::NewsMessageList &e) { news.apply(e); },
	               [this](const kdx::NewsBody &e) { news.apply(e); },
	           },
	           event);
}
