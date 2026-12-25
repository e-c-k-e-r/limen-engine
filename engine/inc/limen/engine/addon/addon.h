#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>

namespace limen { namespace property { struct Table; } }

// an addon under addons/ (a folder or a .pack): its addon.json metadata, what it loads (a native library or a Lua script), and whether it is on
namespace pod {
	struct LIMEN_API Addon {
		limen::stl::string name; // what it is called and listed as
		limen::stl::string icon; // its image; none: none
		limen::stl::string url; // its home
		limen::stl::string description; // what it is
		limen::stl::string author; // who made it
		limen::stl::string version; // its version
		limen::stl::string library; // its native library, in its folder; none: none
		limen::stl::string script; // its Lua script, in its folder; none: none
		limen::stl::string root; // its folder or pack
		limen::stl::string kind; // native, lua, or content
		bool loaded = false; // its library or script is loaded
		bool enabled = true; // it is on
		limen::stl::string status; // loaded, running, disabled, not loaded, mounted, or error
		limen::stl::string why; // why it is not loaded or not running
		static const limen::property::Table& properties();
	};
}

namespace limen {
	namespace addon {
		// every addon under addons://, sorted by name; metadata is read on the first call or after refresh
		limen::stl::vector<pod::Addon> LIMEN_API list();
		// re-read the addon.json files; loaded addons keep their state
		void LIMEN_API refresh();
		// the host's startup and frame hooks
		void LIMEN_API loadAll();
		void LIMEN_API initialize();
		void LIMEN_API tick();
		void LIMEN_API render();
		void LIMEN_API terminate();
		// a loaded addon's registrations, library, or script on/off; enable loads one that is not loaded; reload unloads and loads again.
		// They change only at the start menu (no game's entities use what an addon made) and one at a time (not from a script one of them
		// runs): refused, they return false and refused() says why
		bool LIMEN_API load( const limen::stl::string& name );
		bool LIMEN_API unload( const limen::stl::string& name );
		bool LIMEN_API reload( const limen::stl::string& name );
		bool LIMEN_API enable( const limen::stl::string& name );
		bool LIMEN_API disable( const limen::stl::string& name );
		bool LIMEN_API enabled( const limen::stl::string& name );
		limen::stl::string LIMEN_API refused(); // why the last change was refused ("": it wasn't)
		// a native addon built into the engine (make GAMES_LINKED=1: the Source and Dark game modes): its library is never loaded, its folder is
		// its content; said before the addons are found (a static registration of the linked code)
		void LIMEN_API linked( const limen::stl::string& name );
		// the add-on whose mount a file is read from (Source's valve-item://, Dark's dark-object://, a game's archives); "" the engine's or none
		limen::stl::string LIMEN_API mountOf( const limen::stl::string& uri );
		// the add-on whose loader reads a file (a .mdl, .vtf, .pcx); "" the engine's or none
		limen::stl::string LIMEN_API readerOf( const limen::stl::string& uri );
	}
}
