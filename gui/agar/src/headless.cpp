#include "headless.hpp"

#include "app.hpp"
#include "script.hpp"

#include <chrono>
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

// AG_WindowDrawQueued() paces frames and skips clean windows, so draw directly.
static void drawFrame()
{
	AG_Driver *drv;
	AG_Window *win;
	AG_LockVFS(&agDrivers);
	AGOBJECT_FOREACH_CHILD(drv, &agDrivers, ag_driver) {
		bool begun = false;
		AG_FOREACH_WINDOW(win, drv) {
			if (!win->visible)
				continue;
			if (!begun)
				AG_BeginRendering(drv);
			begun = true;
			AG_ObjectLock(win);
			AGDRIVER_CLASS(drv)->renderWindow(win);
			AG_ObjectUnlock(win);
		}
		if (begun)
			AG_EndRendering(drv);
	}
	AG_UnlockVFS(&agDrivers);
}

static Uint32 benchTick(AG_Timer *, AG_Event *event)
{
	using Clock = std::chrono::steady_clock;
	const int frames = static_cast<const App *>(AG_PTR(1))->options().bench;
	const Clock::time_point start = Clock::now();
	for (int i = 0; i < frames; i++)
		drawFrame();
	const std::chrono::duration<double, std::milli> took = Clock::now() - start;
	std::printf("%s: %d frames, %.2f ms per frame\n", agDriverOps->name, frames,
	            took.count() / frames);
	AG_Terminate(0);
	return 0;
}

bool scheduleHeadless(App &app)
{
	const Options &o = app.options();
	const Uint32 after = static_cast<Uint32>(o.afterMs);
	if (!o.script.empty())
		return startScript(app);
	if (o.bench > 0)
		AG_AddTimerAuto(nullptr, after, benchTick, "%p", &app);
	else if (!o.shot.empty())
		AG_AddTimerAuto(nullptr, after, shotTick, "%p", &app);
	return true;
}
