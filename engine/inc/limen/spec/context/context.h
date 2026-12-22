#pragma once

// selects the rendering context back end
// spec/ siblings are byte for byte the same and GCC skips the second under #pragma once when mtimes match

#include <limen/config.h>
#include <limen/spec/universal.h>

// include universal
#include "universal.h"
// defines which implementation to use
#include LIMEN_ENV_HEADER
//
