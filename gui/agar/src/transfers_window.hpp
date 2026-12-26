#pragma once

#include "ui.hpp"
#include "widgets/kdx_list.hpp"

#include <kdx/events.hpp>

#include <vector>

struct TransfersWindow {
	TransfersWindow();

	void apply(const kdx::TransferProgress &progress);

	AG_Window *window;
	KdxList *list;
	AG_ProgressBar *bar; // the transfer that moved last
	int percent = 0;
	std::vector<kdx::TransferProgress> transfers;
};
