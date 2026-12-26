#include "icons.hpp"

#include <kdx/events.hpp>

#include <cstring>

namespace {

using Picture = char[kFileIconSide][kFileIconSide + 1];

const Picture kFolder = {
    "                ",
    "                ",
    " ####           ",
    "#hhhh#          ",
    "#hhhhh######### ",
    "#hyyyyyyyyyyyy# ",
    "#yyyyyyyyyyyyy# ",
    "#yyyyyyyyyyyyy# ",
    "#yyyyyyyyyyyyy# ",
    "#yyyyyyyyyyyyy# ",
    "#yyyyyyyyyyyyy# ",
    "#yyyyyyyyyyyyy# ",
    "#ddddddddddddd# ",
    "############### ",
    "                ",
    "                ",
};

const Picture kUploadMark = {
    "                ", "                ", "                ", "                ",
    "                ", "       r        ", "      rrr       ", "     rrrrr      ",
    "    rrrrrrr     ", "      rrr       ", "      rrr       ", "      rrr       ",
    "                ", "                ", "                ", "                ",
};

const Picture kDropBoxMark = {
    "                ", "                ", "                ", "                ",
    "                ", "      rrr       ", "      rrr       ", "    rrrrrrr     ",
    "     rrrrr      ", "      rrr       ", "   kkkkkkkkk    ", "   kkkkkkkkk    ",
    "                ", "                ", "                ", "                ",
};

const Picture kPage = {
    "  oooooooo      ",
    "  owwwwwwoo     ",
    "  owwwwwwogo    ",
    "  owwwwwwoggo   ",
    "  owwwwwwoooooo ",
    "  owwwwwwwwwwwo ",
    "  owwwwwwwwwwwo ",
    "  owwwwwwwwwwwo ",
    "  owwwwwwwwwwwo ",
    "  owwwwwwwwwwwo ",
    "  owwwwwwwwwwwo ",
    "  owwwwwwwwwwwo ",
    "  owwwwwwwwwwwo ",
    "  owwwwwwwwwwwo ",
    "  ogggggggggggo ",
    "  ooooooooooooo ",
};

const Picture kAliasMark = {
    "                ", "                ", "                ", "                ",
    "                ", "                ", "                ", "   wwwww        ",
    "   wkkkkw       ", "    wkkkw       ", "   wkkkkw       ", "  wkkkwkw       ",
    " wkkkw w        ", "wkkkw           ", "wkkw            ", " ww             ",
};

struct Ink {
	char key;
	Uint8 r, g, b;
};

// Folders in the skin's yellow (kdx.css), marks in its red.
constexpr Ink kInks[] = {
    {'#', 0x6b, 0x52, 0x08}, {'h', 0xfd, 0xe9, 0x9a}, {'y', 0xf7, 0xce, 0x46},
    {'d', 0xd4, 0xa5, 0x1c}, {'r', 0x9c, 0x1f, 0x14}, {'k', 0x11, 0x11, 0x11},
    {'w', 0xf2, 0xf2, 0xf2}, {'g', 0xb4, 0xb4, 0xb4}, {'o', 0x11, 0x11, 0x11},
};

void overlay(Picture &into, const Picture &mark)
{
	for (int y = 0; y < kFileIconSide; y++)
		for (int x = 0; x < kFileIconSide; x++)
			if (mark[y][x] != ' ')
				into[y][x] = mark[y][x];
}

AG_Surface *surfaceOf(const Picture &picture)
{
	AG_Surface *s = AG_SurfaceStdRGBA(kFileIconSide, kFileIconSide);
	for (int y = 0; y < kFileIconSide; y++) {
		for (int x = 0; x < kFileIconSide; x++) {
			Uint8 r = 0, g = 0, b = 0, a = 0;
			for (const Ink &ink : kInks) {
				if (ink.key == picture[y][x]) {
					r = ink.r;
					g = ink.g;
					b = ink.b;
					a = 0xff;
				}
			}
			AG_SurfacePut(s, x, y, AG_MapPixel_RGBA8(&s->format, r, g, b, a));
		}
	}
	return s;
}

} // namespace

AG_Surface *makeFileIcon(FileIcon kind, bool alias)
{
	Picture picture;
	std::memcpy(picture, kind == FileIcon::File ? kPage : kFolder, sizeof picture);
	if (kind == FileIcon::UploadFolder)
		overlay(picture, kUploadMark);
	else if (kind == FileIcon::DropBox)
		overlay(picture, kDropBoxMark);
	if (alias)
		overlay(picture, kAliasMark);
	return surfaceOf(picture);
}

AG_Surface *makeUserIcon(const std::vector<std::uint32_t> &pixels)
{
	constexpr int side = kdx::kUserIconSide;
	if (pixels.size() != static_cast<std::size_t>(side * side))
		return nullptr;
	AG_Surface *s = AG_SurfaceStdRGB(side, side);
	for (int y = 0; y < side; y++) {
		for (int x = 0; x < side; x++) {
			const std::uint32_t p = pixels[y * side + x];
			AG_SurfacePut(s, x, y,
			              AG_MapPixel_RGB8(&s->format, (p >> 16) & 0xff, (p >> 8) & 0xff, p & 0xff));
		}
	}
	return s;
}
