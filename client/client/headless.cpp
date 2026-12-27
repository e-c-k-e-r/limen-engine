#include "headless.h"

#include <cstdlib>

#include <limen/utils/io/console.h>
#include <limen/utils/window/window.h>

void client::headless::configure() {
	if ( !active() ) return;
	limen::config["window"]["refresh rate"] = 60;
	// (LIMEN_HEADLESS_AUDIO=1: heard all the same, e.g. to write OpenAL Soft's mix to a file with its wave writer)
	if ( const char* audio = getenv( "LIMEN_HEADLESS_AUDIO" ); !audio || audio[0] != '1' ) limen::config["engine"]["audio"]["mute"] = true;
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