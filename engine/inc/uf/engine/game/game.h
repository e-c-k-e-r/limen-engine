#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>

namespace uf { namespace property { struct Table; } }

// what New Game lists: the scenes that say they are playable, and each map a game's template runs
namespace pod {
	// a scene's `game` block, in its own file, which says it is playable; a template's `maps` are patterns of the maps it runs (`./maps/*.bsp` from its folder,
	// `valve://maps/*.bsp`, `game://Data/*.MIS` from a mounted game), each map an entry of its own
	struct UF_API Playable {
		uf::stl::string name; // none: its folder's
		uf::stl::string icon; // an image, from its folder
		uf::stl::vector<uf::stl::string> maps;
		static const uf::property::Table& properties();
	};
	// an entry: started by game:Scene.Load { scene, map }
	struct UF_API Game {
		uf::stl::string name; // the scene's game, or the map's file name
		uf::stl::string icon; // "" for none: a map's export's, else its template's
		uf::stl::string scene; // the scene loaded
		uf::stl::string map; // the template's map: the map, or its file beside the template (<template>/<map>.json) that names it and says more
		uf::stl::string of; // the template's game a map is of, "" for a scene's own
		static const uf::property::Table& properties();
	};
}

namespace uf {
	namespace game {
		// the playable scenes under scenes/ (a folder's scene.json, not zz_ scratch) and the scene packs there by their manifests, then each
		// template's maps by name, the templates in folder order
		uf::stl::vector<pod::Game> UF_API list();
		// a template's maps: each file a pattern finds, from the template's folder or a mount, once
		uf::stl::vector<uf::stl::string> UF_API mapsOf( const pod::Playable&, const uf::stl::string& folder );
	}
}
