#pragma once

#include <limen/config.h>
#include <limen/utils/io/controller.h>
#include "universal.h"

namespace spec {
	namespace dreamcast {
		namespace controller {
			// a maple controller as the engine has it, on any platform (the tests', the console's `controller <port> maple <capabilities>`)
			// what it has by its capabilities (KallistiOS' CONT_CAPABILITY_* bits, what cont_has_capabilities and cont_is_type read), its labels, and its binding set:
			// one with the second stick ("standard": a BlueRetro adapter's pad) or without it ("dreamcast": the Dreamcast's own, one stick; anything else)
			void LIMEN_API describe( pod::Controller&, uint32_t capabilities, const limen::stl::string& name = "" );
			// its state, cont_state_t's: CONT_* bits, triggers 0 to 255, sticks -128 to 127 (+y down)
			void LIMEN_API read( pod::Controller&, uint32_t buttons, int ltrig, int rtrig, int joyx, int joyy, int joy2x, int joy2y );
		#if LIMEN_ENV_DREAMCAST
			void LIMEN_API initialize();
			void LIMEN_API tick(); // the four ports' controllers
			void LIMEN_API terminate();
		#endif
		}
	}
#if LIMEN_ENV_DREAMCAST
	namespace controller = dreamcast::controller;
#endif
}
