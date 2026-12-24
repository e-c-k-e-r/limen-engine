#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/map.h>

#include <cstdint>

namespace limen { namespace property { struct Table; } }

// a saved game: a pack in user://saves/ of what to load (its manifest's scene and map), the records of the scene's entities (`records`, a
// limen/engine/record/archive.h file), what each entity spawned at runtime is made from and under (`spawned`), the player's record (`player`) and the
// frame at save time, scaled down (`icon.png`, its manifest's icon)
namespace pod {
	// a save as Load Game lists it
	struct LIMEN_API Save {
		limen::stl::string file; // user://saves/<name>.pack
		limen::stl::string name; // what it is of: a map's name, or the scene's game's
		limen::stl::string scene, map; // what loading it loads
		limen::stl::string icon; // its picture, in it; "" for none
		uint64_t time = 0; // when, seconds since 1970
		limen::stl::string date; // that, as local time
		static const limen::property::Table& properties();
	};
	// what writing one did: the save, else why not; how many records it holds, how many spawned entities it makes again, and how many entities hold
	// what a record cannot say (left as the scene loads them) or cannot be made again, their names by why
	struct LIMEN_API SaveReport {
		pod::Save save;
		limen::stl::string why;
		size_t records = 0, spawned = 0, unsaid = 0;
		limen::stl::map<limen::stl::string, limen::stl::vector<limen::stl::string>> reasons;
		static const limen::property::Table& properties();
	};
}

namespace limen {
	namespace save {
		// the current scene as user://saves/<name>.pack (none: what it is of and when)
		pod::SaveReport LIMEN_API write( const limen::stl::string& name = "" );
		// a save, by its file or its name: its scene loaded with its map, each spawned entity made again with its ID once what it is under is in, then
		// each entity given its record once its scripts have run (one whose region is away keeps it for its return), and the player its own once it
		// spawns; "" or why not
		limen::stl::string LIMEN_API load( const limen::stl::string& file );
		// the saves, newest first
		limen::stl::vector<pod::Save> LIMEN_API list();
		// what the last load still waits to give, or what it gave
		limen::stl::string LIMEN_API status();
		// a load's records given as their entities come in; each frame
		void LIMEN_API tick();
		// a load not given yet (the player's record, its spawns, the records of what is in): its scene covered, the player held
		bool LIMEN_API holding();
	}
}
