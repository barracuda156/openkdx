#pragma once

#include <string>

class App;

bool captureScreen(const std::string &path);

// Arranges for what --shot, --script or --bench ask for to run in the event loop.
bool scheduleHeadless(App &app);
