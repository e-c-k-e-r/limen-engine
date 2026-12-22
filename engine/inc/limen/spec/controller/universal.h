#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>
namespace spec {
	namespace uni {
		// a platform's pads: tick() polls them into limen::controller's devices (a pad by its port)
		namespace controller {
			void LIMEN_API initialize();
			void LIMEN_API tick();
			void LIMEN_API terminate();
		};
	};
}