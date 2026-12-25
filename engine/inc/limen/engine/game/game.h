#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>

namespace limen { namespace property { struct Table; } }

// what New Game lists: the scenes that say they are playable, and each map a game's template runs
namespace pod {
	// a scene's `game` block, in its own file, which says it is playable; a template's `maps` are patterns of the maps it runs (`./maps/*.bsp` from its folder,
	// `valve://maps/*.bsp`, `game://Data/*.MIS` from a mounted game), each map an entry of its own
	struct LIMEN_API Playable {
		limen::stl::string name; // none: its folder's
		limen::stl::string icon; // an image, from its folder
		limen::stl::vector<limen::stl::string> maps;
		limen::stl::string addon; // the add-on it is the game mode of: listed only while that is on; none: always
		static const limen::property::Table& properties();
	};
	// an entry: started by game:Scene.Load { scene, map }
	struct LIMEN_API Game {
		limen::stl::string name; // the scene's game, or the map's file name
		limen::stl::string icon; // "" for none: a map's export's, else its template's
		limen::stl::string scene; // the scene loaded
		limen::stl::string map; // the template's map: the map, or its file beside the template (<template>/<map>.json) that names it and says more
		limen::stl::string of; // the template's game a map is of, "" for a scene's own
		static const limen::property::Table& properties();
	};
}

namespace limen {
	namespace game {
		// the playable scenes under scenes/ (a folder's scene.json, not zz_ scratch) and the scene packs there by their manifests, then each
		// template's maps by name, the templates in folder order
		limen::stl::vector<pod::Game> LIMEN_API list();
		// a template's maps: each file a pattern finds, from the template's folder or a mount, once
		limen::stl::vector<limen::stl::string> LIMEN_API mapsOf( const pod::Playable&, const limen::stl::string& folder );
	}
}
