#include "app.hpp"

App::App(const Options &options) : options_(options)
{
	window_ = AG_WindowNew(AG_WINDOW_MAIN);
	AG_WindowSetCaptionS(window_, "KDX");
	AG_WindowSetGeometry(window_, 40, 40, 400, 300);
	AG_WindowShow(window_);
}
