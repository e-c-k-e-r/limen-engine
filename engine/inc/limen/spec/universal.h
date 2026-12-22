#pragma once
#include <limen/config.h>

// Moved to limen/config.h
/*

#if defined(LIMEN_ENV)
	#warning Specific variables already defined; undefining...

	#undef LIMEN_ENV
	#undef LIMEN_ENV_WINDOWS
	#undef LIMEN_ENV_UNKNOWN
#endif

#if defined(_WIN32) || defined(__CYGWIN__)
	#define LIMEN_ENV "Windows"
	#define LIMEN_ENV_WINDOWS 1
	#define LIMEN_ENV_HEADER "windows.h"
	#if defined(__CYGWIN__)
		#define to_string(var) string(var)
	#endif
//	#warning Using "Windows"
#else
	#define LIMEN_ENV "Unknown"
	#define LIMEN_ENV_UNKNOWN 1
	#define LIMEN_ENV_HEADER "unknown.h"
//	#warning Using "unknown"
#endif

*/
// the platform's own (not Windows': windows.h is only in what uses it, through limen/spec/windows.h, its clashing macros undone there)
#if !LIMEN_ENV_WINDOWS
	#include LIMEN_ENV_HEADER
#endif

// define some universal shit
// #define LIMEN_USE_SFML 1