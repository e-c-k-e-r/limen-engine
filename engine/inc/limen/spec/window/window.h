#pragma once

#include <limen/config.h>
#include <limen/spec/universal.h>

// include universal
#include "universal.h"
// the null backend is always available; headless mode is a runtime choice now
#include "null.h"
// defines which implementation to use
#include LIMEN_ENV_HEADER
//

namespace limen {
	// backend is picked at runtime by uni::Window::create_instance (see limen::headless)
	using Window = spec::uni::Window;
}
