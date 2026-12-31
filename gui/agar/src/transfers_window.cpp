#include "transfers_window.hpp"

#include "widgets/kdx_menu.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

constexpr Uint32 kTickMs = 250;
constexpr int kTicksPerText = 4;
// The rate shown while a transfer runs is that of the last seconds, so that a
// stall shows soon.
constexpr std::chrono::seconds kRateWindow(3);
constexpr std::chrono::milliseconds kLeastForRate(500);

using kdx::TransferState;

static double seconds(TransfersWindow::Clock::duration d)
{
	return std::chrono::duration<double>(d).count();
}

static std::string clockText(double secs)
{
	const long s = std::max(1L, std::lround(secs));
	char buf[32];
	if (s >= 3600)
		std::snprintf(buf, sizeof buf, "%ld:%02ld:%02ld", s / 3600, s / 60 % 60, s % 60);
	else
		std::snprintf(buf, sizeof buf, "%ld:%02ld", s / 60, s % 60);
	return buf;
}

static std::string rate(double bytesPerSecond)
{
	return formatSize(static_cast<std::uint64_t>(bytesPerSecond)) + "/sec";
}

TransfersWindow::TransfersWindow(kdx::Client &c) : client(c)
{
	auto [win, body] = makeWindow("KDX File Transfers");
	window = win;
	list = KdxTransferListNew(body);
	AG_SetEvent(list, "transfer-context", [](AG_Event *event) {
		static_cast<TransfersWindow *>(AG_PTR(1))->context(AG_INT(2), AG_INT(3), AG_INT(4));
	}, "%p", this);
	AG_SetEvent(list, "transfer-delete", [](AG_Event *event) {
		static_cast<TransfersWindow *>(AG_PTR(1))->deleteKey(AG_INT(2));
	}, "%p", this);
	AG_InitTimer(&timer_, "transfers", 0);
	placeWindow(window, 10, 620, 420, 220);
}

// The window outlives this struct and must not keep its timer.
TransfersWindow::~TransfersWindow()
{
	AG_DelTimer(window, &timer_);
}

std::string TransfersWindow::statusOf(const Transfer &t, Clock::time_point now) const
{
	const kdx::TransferProgress &p = t.progress;
	switch (p.state) {
	case TransferState::Active: {
		if (p.waiting || p.done == 0)
			return "Waiting...";
		std::string s = p.upload ? "Uploading. " : "Downloading. ";
		double recent = -1;
		const Sample &base = t.samples.front();
		if (now - base.when >= kLeastForRate)
			recent = (p.done - std::min(p.done, base.done)) / seconds(now - base.when);
		if (recent == 0)
			s += "Stalled, ";
		else if (recent > 0)
			s += rate(recent) + ", ";
		s += formatSize(p.done);
		if (p.total > 0)
			s += " of " + formatSize(p.total);
		if (recent > 0 && p.total > p.done)
			s += ", " + clockText((p.total - p.done) / recent) + " left";
		return s;
	}
	case TransferState::Done: {
		const std::uint64_t size = std::max(p.done, p.total);
		// As the original: under a second counts as one.
		const double took = std::max(1.0, seconds(t.ended - t.started));
		return "Finished. " + rate(size / took) + ", " + formatSize(size) + ", " + clockText(took);
	}
	case TransferState::Failed:
		return "Failed: " + p.error;
	case TransferState::Cancelled:
		return "Cancelled.";
	}
	return "";
}

void TransfersWindow::apply(const kdx::TransferProgress &progress, const std::string &connection)
{
	const Clock::time_point now = Clock::now();
	auto it = std::find_if(transfers_.begin(), transfers_.end(),
	                       [&](const Transfer &t) { return t.progress.id == progress.id; });
	const bool added = it == transfers_.end();
	if (added) {
		Transfer t;
		t.connection = connection;
		t.started = now;
		t.samples.push_back({now, 0});
		transfers_.push_back(std::move(t));
		it = transfers_.end() - 1;
	}
	// The time in the queue does not count.
	if (!added && it->progress.waiting && !progress.waiting) {
		it->started = now;
		it->samples.assign(1, {now, progress.done});
	}
	const bool changedState = added || it->progress.state != progress.state;
	it->progress = progress;
	if (progress.state == TransferState::Active) {
		it->samples.push_back({now, progress.done});
		while (it->samples.size() > 1 && it->samples[1].when <= now - kRateWindow)
			it->samples.pop_front();
		if (!AG_TimerIsRunning(window, &timer_)) {
			ticks_ = 0;
			AG_AddTimer(window, &timer_, kTickMs, tick, "%p", this);
		}
	} else if (changedState) {
		it->ended = now;
	}
	if (!changedState)
		return; // the timer shows the bytes
	it->status = statusOf(*it, now);
	show();
	if (added)
		KdxTransferListScrollTo(list, static_cast<int>(transfers_.size()) - 1);
}

Uint32 TransfersWindow::tick(AG_Timer *, AG_Event *event)
{
	TransfersWindow *self = static_cast<TransfersWindow *>(AG_PTR(1));
	const Clock::time_point now = Clock::now();
	const bool text = ++self->ticks_ % kTicksPerText == 0;
	bool running = false;
	for (Transfer &t : self->transfers_) {
		if (t.progress.state != TransferState::Active)
			continue;
		running = true;
		if (text) {
			while (t.samples.size() > 1 && t.samples[1].when <= now - kRateWindow)
				t.samples.pop_front();
			t.status = self->statusOf(t, now);
		}
	}
	self->show();
	return running ? kTickMs : 0;
}

void TransfersWindow::show()
{
	std::vector<KdxTransferItem> items;
	items.reserve(transfers_.size());
	for (const Transfer &t : transfers_) {
		const kdx::TransferProgress &p = t.progress;
		KdxTransferItem item;
		item.id = p.id;
		item.upload = p.upload;
		item.title = printable(p.name + " @ " + t.connection);
		item.status = printable(t.status);
		item.fraction = p.state == TransferState::Done ? 1.0
		                : p.total > 0                 ? static_cast<double>(p.done) / p.total
		                                              : 0.0;
		item.bar = p.state == TransferState::Active ? KdxTransferItem::Bar::Running
		           : p.state == TransferState::Done ? KdxTransferItem::Bar::Done
		                                            : KdxTransferItem::Bar::Stopped;
		item.failed = p.state == TransferState::Failed;
		items.push_back(std::move(item));
	}
	KdxTransferListSet(list, std::move(items));
}

int TransfersWindow::running() const
{
	return static_cast<int>(std::count_if(transfers_.begin(), transfers_.end(), [](const auto &t) {
		return t.progress.state == TransferState::Active;
	}));
}

int TransfersWindow::indexOf(std::uint32_t id) const
{
	for (std::size_t i = 0; i < transfers_.size(); i++)
		if (transfers_[i].progress.id == id)
			return static_cast<int>(i);
	return -1;
}

void TransfersWindow::cancel(std::uint32_t id)
{
	const int index = indexOf(id);
	if (index != -1 && transfers_[index].progress.state == TransferState::Active)
		client.cancelTransfer(id);
}

void TransfersWindow::remove(std::uint32_t id)
{
	const int index = indexOf(id);
	if (index == -1 || transfers_[index].progress.state == TransferState::Active)
		return;
	transfers_.erase(transfers_.begin() + index);
	show();
}

void TransfersWindow::clearFinished()
{
	transfers_.erase(std::remove_if(transfers_.begin(), transfers_.end(),
	                                [](const Transfer &t) {
		                                return t.progress.state != TransferState::Active;
	                                }),
	                 transfers_.end());
	show();
}

// Delete or Backspace: cancels a transfer that runs, removes one that is over.
void TransfersWindow::deleteKey(int index)
{
	if (index < 0 || index >= static_cast<int>(transfers_.size()))
		return;
	const std::uint32_t id = transfers_[index].progress.id;
	if (transfers_[index].progress.state == TransferState::Active)
		cancel(id);
	else
		remove(id);
}

void TransfersWindow::context(int index, int x, int y)
{
	const bool valid = index >= 0 && index < static_cast<int>(transfers_.size());
	const std::uint32_t id = valid ? transfers_[index].progress.id : 0;
	const bool active = valid && transfers_[index].progress.state == TransferState::Active;
	const bool anyOver = std::any_of(transfers_.begin(), transfers_.end(), [](const auto &t) {
		return t.progress.state != TransferState::Active;
	});
	KdxMenuPopup(list, x, y,
	             {{"Cancel Transfer", [this, id] { cancel(id); }, active},
	              {"Remove From List", [this, id] { remove(id); }, valid && !active},
	              {"", nullptr},
	              {"Clear Finished", [this] { clearFinished(); }, anyOver}});
}
