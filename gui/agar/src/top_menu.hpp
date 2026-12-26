#pragma once

class App;

// The commands of the menu bar and their Command keys. The keys work under
// every driver; the menu bar itself exists under cocoa.
void installTopMenu(App &app);
