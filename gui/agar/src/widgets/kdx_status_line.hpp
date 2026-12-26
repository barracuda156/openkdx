#pragma once

#include "../agar.hpp"

#include <string>

// One line: the number of connections and of running transfers, each beside a
// small picture, or a text in their place.
struct KdxStatusLine {
	struct State;

	AG_Widget wid;
	State *state;
};

KdxStatusLine *KdxStatusLineNew(void *parent);
// With an empty text the numbers show. Redraws only on a change.
void KdxStatusLineSet(KdxStatusLine *line, const std::string &text, int connections,
                      int transfers);
