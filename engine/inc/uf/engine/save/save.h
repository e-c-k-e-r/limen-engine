#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/memory/map.h>

#include <cstdint>

namespace uf { namespace property { struct Table; } }

// a saved game: a pack in user://saves/ of what to load (its manifest's scene and map), the records of the scene's entities (`records`, a
// uf/engine/record/archive.h file), what each entity spawned at runtime is made from and under (`spawned`), the player's record (`player`) and the
// frame at save time, scaled down (`icon.png`, its manifest's icon)
namespace pod {
	// a save as Load Game lists it
	struct UF_API Save {
		uf::stl::string file; // user://saves/<name>.pack
		uf::stl::string name; // what it is of: a map's name, or the scene's game's
		uf::stl::string scene, map; // what loading it loads
		uf::stl::string icon; // its picture, in it; "" for none
		uint64_t time = 0; // when, seconds since 1970
		uf::stl::string date; // that, as local time
		static const uf::property::Table& properties();
	};
	// what writing one did: the save, else why not; how many records it holds, how many spawned entities it makes again, and how many entities hold
	// what a record cannot say (left as the scene loads them) or cannot be made again, their names by why
	struct UF_API SaveReport {
		pod::Save save;
		uf::stl::string why;
		size_t records = 0, spawned = 0, unsaid = 0;
		uf::stl::map<uf::stl::string, uf::stl::vector<uf::stl::string>> reasons;
		static const uf::property::Table& properties();
	};
}

namespace uf {
	namespace save {
		// the current scene as user://saves/<name>.pack (none: what it is of and when)
		pod::SaveReport UF_API write( const uf::stl::string& name = "" );
		// a save, by its file or its name: its scene loaded with its map, each spawned entity made again with its ID once what it is under is in, then
		// each entity given its record once its scripts have run (one whose region is away keeps it for its return), and the player its own once it
		// spawns; "" or why not
		uf::stl::string UF_API load( const uf::stl::string& file );
		// the saves, newest first
		uf::stl::vector<pod::Save> UF_API list();
		// what the last load still waits to give, or what it gave
		uf::stl::string UF_API status();
		// a load's records given as their entities come in; each frame
		void UF_API tick();
	}
}
