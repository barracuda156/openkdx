#include "transfers_window.hpp"

#include <algorithm>

static int percentOf(const kdx::TransferProgress &t)
{
	return t.total > 0 ? static_cast<int>(100.0 * t.done / t.total) : 100;
}

TransfersWindow::TransfersWindow()
{
	auto [win, body] = makeWindow("KDX File Transfers");
	window = win;
	list = KdxListNew(body);
	KdxListAddColumn(list, "Name", 0);
	KdxListAddColumn(list, "Size", 70);
	KdxListAddColumn(list, "Progress", 80);
	bar = AG_ProgressBarNewInt(body, AG_PROGRESS_BAR_HORIZ, AG_PROGRESS_BAR_HFILL, &percent,
	                           nullptr, nullptr);
	AG_SetInt(bar, "min", 0);
	AG_SetInt(bar, "max", 100);
	placeWindow(window, 10, 620, 420, 220);
}

void TransfersWindow::apply(const kdx::TransferProgress &progress)
{
	const auto it = std::find_if(transfers.begin(), transfers.end(),
	                             [&](const auto &t) { return t.id == progress.id; });
	if (it != transfers.end())
		*it = progress;
	else
		transfers.push_back(progress);

	const int selected = KdxListSelected(list);
	std::vector<KdxListRow> rows;
	for (const kdx::TransferProgress &t : transfers)
		rows.push_back({printable(t.name), formatSize(t.total),
		                t.done < t.total ? std::to_string(percentOf(t)) + "%" : "done"});
	KdxListSetRows(list, std::move(rows));
	KdxListSelect(list, selected);
	percent = percentOf(progress);
	AG_Redraw(bar);
}
