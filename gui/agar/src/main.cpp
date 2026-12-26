#include "app.hpp"
#include "headless.hpp"
#ifdef __APPLE__
#include "platform/cocoa_app.h"
#include "platform/mac_clipboard.h"
#endif
#include "skin.hpp"
#include "ui.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

static void usage(FILE *to)
{
	std::fputs("usage: kdx-agar [--driver SPEC] [--assets DIR] [--path REMOTE_DIR]\n"
	           "                [--shot FILE | --bench FRAMES] [--after MS]\n"
	           "                [--script NAME [--shot-dir DIR]]\n", to);
}

static bool parse(int argc, char *argv[], Options &o)
{
	for (int i = 1; i < argc; i++) {
		const std::string arg = argv[i];
		if (i + 1 == argc)
			return false;
		const char *value = argv[++i];
		if (arg == "--driver")
			o.driver = value;
		else if (arg == "--assets")
			o.assets = value;
		else if (arg == "--path")
			o.path = value;
		else if (arg == "--shot")
			o.shot = value;
		else if (arg == "--after")
			o.afterMs = std::atoi(value);
		else if (arg == "--script")
			o.script = value;
		else if (arg == "--shot-dir")
			o.shotDir = value;
		else if (arg == "--bench")
			o.bench = std::atoi(value);
		else
			return false;
	}
	return true;
}

int main(int argc, char *argv[])
{
	if (argc == 2 && std::strcmp(argv[1], "--help") == 0) {
		usage(stdout);
		return 0;
	}
	Options options;
	options.assets = defaultAssetsDir();
	if (!parse(argc, argv, options)) {
		usage(stderr);
		return 2;
	}
#ifdef __APPLE__
	KdxCommandKeyInstall();
#endif
	if (AG_InitCore("kdx-agar", 0) == -1 ||
	    AG_InitGraphics(options.driver.empty() ? nullptr : options.driver.c_str()) == -1 ||
	    !loadSkin(options.assets)) {
		std::fprintf(stderr, "kdx-agar: %s\n", AG_GetError());
		return 1;
	}

#ifdef __APPLE__
	if (std::strcmp(agDriverOps->name, "cocoa") == 0 && KdxCocoaInstall() == -1)
		std::fprintf(stderr, "kdx-agar: cocoa: %s\n", AG_GetError());
	if (KdxClipboardInstall() == -1)
		std::fputs("kdx-agar: no system clipboard\n", stderr);
#endif
	registerWidgets();
	AG_BindGlobalKey(AG_KEY_Q, AGSI_WINCMD, AG_QuitGUI);

	int status;
	{
		App app(options);
		status = scheduleHeadless(app) ? AG_EventLoop() : 2;
	}
	AG_DestroyGraphics();
	AG_Destroy();
	return status;
}
