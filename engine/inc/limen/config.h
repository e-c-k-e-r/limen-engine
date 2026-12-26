#pragma once

#if defined(LIMEN_ENV)
	#warning Specific variables already defined; undefining...

	#undef LIMEN_ENV
	#undef LIMEN_ENV_WINDOWS
	#undef LIMEN_ENV_LINUX
	#undef LIMEN_ENV_MACOS
	#undef LIMEN_ENV_FREEBSD
	#undef LIMEN_ENV_DREAMCAST
	#undef LIMEN_ENV_UNKNOWN
#endif

#if defined(_WIN32) || defined(__WIN32__) || defined(__CYGWIN__)
	// Windows
	#define LIMEN_ENV "Windows"
	#define LIMEN_ENV_WINDOWS 1
	#define LIMEN_ENV_HEADER "windows.h"
	#if defined(__CYGWIN__)
		#define to_string(var) string(var)
	#endif
	#ifndef _WIN32_WINNT
		#define _WIN32_WINNT 0x0600
	#endif
	#ifndef WINVER
		#define WINVER 0x0600
	#endif
	
#elif defined(linux) || defined(__linux)
	// Linux
	#define LIMEN_ENV "Linux"
	#define LIMEN_ENV_LINUX 1
	#define LIMEN_ENV_HEADER "linux.h"
	
#elif defined(__APPLE__) || defined(MACOSX) || defined(macintosh) || defined(Macintosh)
	// MacOS
	#define LIMEN_ENV "OSX"
	#define LIMEN_ENV_OSX 1
	#define LIMEN_ENV_HEADER "osx.h"
	
#elif defined(__FreeBSD__) || defined(__FreeBSD_kernel__)
	// FreeBSD
	#define LIMEN_ENV "FreeBSD"
	#define LIMEN_ENV_FREEBSD 1
	#define LIMEN_ENV_HEADER "freebsd.h"
	
#elif defined(__sh__)
	// Dreamcast
	#define LIMEN_ENV "Dreamcast"
	#define LIMEN_ENV_DREAMCAST 1
	#define LIMEN_ENV_HEADER "dreamcast.h"
	#include LIMEN_ENV_HEADER

	#ifndef _arch_dreamcast
		#define _arch_dreamcast
	#endif

	// #define LIMEN_IO_ROOT "/cd/"
#else
	// Unsupported system
	#define LIMEN_ENV "Unknown"
	#define LIMEN_ENV_UNKNOWN 1
	#define LIMEN_ENV_HEADER "unknown.h"
	#warning Using "unknown"
 	#error No support
#endif

#if !defined(LIMEN_STATIC)
	#if defined(LIMEN_ENV_WINDOWS)
		// Windows compilers need specific (and different) keywords for export and import
		#define LIMEN_API_EXPORT __declspec(dllexport)
		#define LIMEN_API_IMPORT __declspec(dllimport)
		// For Visual C++ compilers, we also need to turn off this annoying C4251 warning
		#ifdef _MSC_VER
			#pragma warning(disable : 4251)
		#endif
	#else // Linux, FreeBSD, Mac OS X
		#if __GNUC__ >= 4
			// GCC 4 has special keywords for showing/hidding symbols,
			// the same keyword is used for both importing and exporting
			#define LIMEN_API_EXPORT __attribute__ ((__visibility__ ("default")))
			#define LIMEN_API_IMPORT __attribute__ ((__visibility__ ("default")))
		#else
			// GCC < 4 has no mechanism to explicitely hide symbols, everything's exported
			#define LIMEN_API_EXPORT
			#define LIMEN_API_IMPORT
		#endif
	#endif
#else
	// Static build doesn't need import/export macros
	#define LIMEN_API_EXPORT
	#define LIMEN_API_IMPORT
#endif

#ifdef LIMEN_EXPORTS
	#define LIMEN_API LIMEN_API_EXPORT
#else
	#define LIMEN_API LIMEN_API_IMPORT
#endif

// Legacy support
#define LIMEN_API_VAR LIMEN_API
#define LIMEN_API_CALL //__cdecl

#ifdef LIMEN_DISABLE_ALIGNAS
	#define alignas(X)
#endif

#if LIMEN_ALIGN_FOR_SIMD
	#define ALIGN16 alignas(16)
#else
	#define ALIGN16
#endif

#define LIMEN_IO_ROOT "data://"

// a pack's file extension, lowercase and without its dot (limen::pack): what the packs the engine writes are named, and what it reads a file as a
// pack by. The Makefile's PACK_EXTENSION sets it, and the disc staging's name of the add-ons' common packs; packs already written keep their names
#ifndef LIMEN_PACK_EXTENSION
	#define LIMEN_PACK_EXTENSION "pack"
#endif
#define LIMEN_PACK_SUFFIX "." LIMEN_PACK_EXTENSION
#define LIMEN_PACK_SUFFIX_SIZE ( sizeof( LIMEN_PACK_SUFFIX ) - 1 )

#include "macros.h"
#include "simd.h"
#include "helpers.inl"