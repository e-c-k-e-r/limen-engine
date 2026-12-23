#pragma once

#include <limen/config.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/init/init.h>

// a native addon exports `limen_ext_entry` with this; the engine resolves it from a loaded module
#if LIMEN_ENV_WINDOWS
	#define LIMEN_MODULE_EXPORT __declspec(dllexport)
#else
	#define LIMEN_MODULE_EXPORT __attribute__((visibility("default")))
#endif

namespace ext {
	extern void LIMEN_API load(); // loads addon libraries and installs their services before engine initialization
	// one addon from its metadata (addons://); false: no such addon, or it could not be loaded
	bool LIMEN_API load( const limen::stl::string& name );
	// unloads and loads one again; false: no such addon, or it could not be loaded or unloaded
	bool LIMEN_API reload( const limen::stl::string& name );
	extern void LIMEN_API initialize();
	extern void LIMEN_API tick();
	extern void LIMEN_API render();
	extern void LIMEN_API terminate();
	// a loaded addon's registrations and hooks on/off; enable loads one that is not loaded; false: no such addon (or a bad name)
	bool LIMEN_API enable( const limen::stl::string& name );
	bool LIMEN_API disable( const limen::stl::string& name );
	bool LIMEN_API enabled( const limen::stl::string& name );
	// removes the addon's registrations and closes its library (or calls its Lua script's cleanup); only once nothing live points into it
	bool LIMEN_API unload( const limen::stl::string& name );

	// the entry a native addon exports as `extern "C" const ext::Entry* limen_ext_entry()`; version 1
	// `registerAll` adds the addon's registrations to the service the loader installs; the hooks run around the engine's frame
	struct LIMEN_API Entry {
		uint32_t version = 1;
		const char* name = "";
		void (*registerAll)( limen::init::Service& ) = nullptr;
		void (*initialize)() = nullptr;
		void (*tick)() = nullptr;
		void (*render)() = nullptr;
		void (*terminate)() = nullptr;
	};
}
#if LIMEN_ENV_DREAMCAST && defined( LIMEN_BUILDING_ADDON )
#include <limen/ext/dreamcast/addon.h>
#endif
