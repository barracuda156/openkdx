#include "kdx_text.hpp"

static bool sameColor(const AG_Color &a, const AG_Color &b)
{
	return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

void KdxCachedTextDrop(void *widget, KdxCachedText &cache)
{
	if (cache.surface != -1)
		AG_WidgetUnmapSurface(widget, cache.surface);
	cache.surface = -1;
	cache.text.clear();
}

int KdxCachedTextGet(void *widget, KdxCachedText &cache, const std::string &text,
                     const AG_Color &color)
{
	if (cache.surface != -1 && cache.text == text && sameColor(cache.color, color))
		return cache.surface;
	KdxCachedTextDrop(widget, cache);
	if (text.empty())
		return -1;
	AG_TextColor(&color);
	if (AG_Surface *s = AG_TextRender(text.c_str()))
		cache.surface = AG_WidgetMapSurface(widget, s);
	cache.text = text;
	cache.color = color;
	return cache.surface;
}

std::string KdxFitText(const std::string &text, int width)
{
	const std::string s = text.substr(0, text.find('\n'));
	const auto fits = [width](const std::string &candidate) {
		int w, h;
		AG_TextSize(candidate.c_str(), &w, &h);
		return w <= width;
	};
	const auto insideChar = [&s](std::size_t i) { return (s[i] & 0xc0) == 0x80; };
	if (fits(s))
		return s;

	std::size_t good = 0, bad = s.size();
	while (bad - good > 1) {
		std::size_t mid = good + (bad - good) / 2;
		while (mid > good && insideChar(mid))
			mid--;
		if (mid == good) {
			for (mid = good + 1; mid < bad && insideChar(mid);)
				mid++;
			if (mid == bad)
				break;
		}
		(fits(s.substr(0, mid) + "...") ? good : bad) = mid;
	}
	return s.substr(0, good) + "...";
}
