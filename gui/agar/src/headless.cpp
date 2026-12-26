#include "headless.hpp"

#include "app.hpp"

#include <cstdio>

bool captureScreen(const std::string &path)
{
	if (agDriverSw == nullptr) {
		std::fprintf(stderr, "capture needs a single-window driver\n");
		return false;
	}
	AG_Surface *s = AGDRIVER_SW_CLASS(agDriverSw)->videoCapture(agDriverSw);
	if (s == nullptr || AG_SurfaceExportPNG(s, path.c_str(), 0) == -1) {
		std::fprintf(stderr, "capture: %s\n", AG_GetError());
		return false;
	}
	std::printf("%s %ux%u\n", path.c_str(), s->w, s->h);
	AG_SurfaceFree(s);
	return true;
}

static Uint32 shotTick(AG_Timer *, AG_Event *event)
{
	const App *app = static_cast<const App *>(AG_PTR(1));
	AG_Terminate(captureScreen(app->options().shot) ? 0 : 1);
	return 0;
}

void scheduleHeadless(App &app)
{
	const Options &o = app.options();
	if (!o.shot.empty())
		AG_AddTimerAuto(nullptr, static_cast<Uint32>(o.afterMs), shotTick, "%p", &app);
}
