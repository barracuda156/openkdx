#pragma once

#include <string>

class App;

bool captureScreen(const std::string &path);

// Arranges for the actions the command line asked for to run in the event loop.
void scheduleHeadless(App &app);
