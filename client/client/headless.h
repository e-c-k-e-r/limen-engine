#pragma once

#include <limen/utils/math/vector.h>
#include <limen/engine/ext.h>
#include <limen/ext/lucid/lucid.h>

namespace client {
	namespace headless {
		// yuck
		inline bool active() {
			return limen::headless;
		}

		// agentic I/O is decoupled from the render mode: --io-socket drives a headful game too, and lucid's link a Dreamcast
		inline bool ioActive() {
			return limen::headless || limen::socketRequested || ext::lucid::linked;
		}

		inline constexpr pod::Vector2i defaultSize = { 1280, 720 };

		void configure();
		void tick();
		void terminate();
	}
}
