#pragma once

#include "../agar.hpp"

// Small pictures of our own, drawn in whole pixels inside a widget's draw().
// Sizes include a dark outline of one pixel.

constexpr int kKdxArrowWidth = 9, kKdxArrowHeight = 12;
constexpr int kKdxServerIconWidth = 12, kKdxServerIconHeight = 11;
constexpr int kKdxTransferIconWidth = 2 * kKdxArrowWidth - 1, kKdxTransferIconHeight = 12;

// Down for a download, up for an upload, in the colour of its direction.
void KdxDrawArrow(void *widget, int x, int y, bool up);
// Two stacked server units; their lights are on when lit.
void KdxDrawServerIcon(void *widget, int x, int y, bool lit);
// A download and an upload arrow side by side.
void KdxDrawTransferIcon(void *widget, int x, int y);
