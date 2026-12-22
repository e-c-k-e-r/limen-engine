#include "headless.h"

#include <limen/utils/io/console.h>
#include <limen/utils/window/window.h>

void client::headless::configure() {
	if ( !active() ) return;
	limen::config["window"]["refresh rate"] = 60;
	limen::config["engine"]["audio"]["mute"] = true;
	limen::config["engine"]["debug"]["loader"]["assert"] = false;
	// no window to have focus, headless is always focused (player input ignores keys otherwise)
	limen::Window::focused = true;
}

void client::headless::tick() {
	if ( !ioActive() ) return;
	limen::console::pump();
}

void client::headless::terminate() {
	limen::console::terminate();
}