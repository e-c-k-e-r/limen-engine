#pragma once
#if UF_USE_LGS
#include <uf/config.h>
#include <uf/engine/graph/graph.h>

#include <optional>

namespace ext {
	namespace lgs {
		void UF_API loadMis( uf::graph::ImportContext& import, const uf::stl::string& filename );

		// a dark object's properties and links as the importer reads them; import-time only
		struct UF_API DarkObject {
			int32_t id = -1;
			bool room = false; // a room's box, set from the room's object
			int32_t eax = -1; // ROOM_EAX reverb; nothing reads it yet
			uf::stl::string name; // empty: the archetype's
			uf::stl::string archetype = "Unknown";
			uf::stl::string tags; // class tags
			uf::stl::string sound; // ObjSoundName's schema
			// RotDoor, TransDoor: degrees when rotating, else metres; dark's axis 0 x, 1 y, 2 z; status 1 open
			struct Door { bool rotating = false; float closed = 0, open = 0, speed = 2; int32_t axis = 2, status = 0; };
			std::optional<Door> door;
			// AmbientHacked: volume in millibels, 0 none; radius in metres; flags 1 everywhere, 4 off, 16 a song marker
			struct Ambient { uf::stl::string schema; float volume = 0, radius = 0; int32_t flags = 0; };
			std::optional<Ambient> ambient;
			uf::stl::vector<uf::stl::string> scripts; // own, then the donors'
			uf::stl::string message; // UseMsg's text
			struct { bool unlit = false; float alpha = 1, emissive = 0; } render;
			std::optional<bool> locked;
			float delay = 0; // DelayTime, seconds
			uf::stl::string questName; // QBName
			int32_t questValue = 1; // QBVal
			int32_t tripFlags = 0;
			std::optional<int32_t> roomGrav; // hundredths of gravity
			std::optional<bool> movingTerrain; // MovingTerrain: active
			uf::stl::string ai; // ai behaviour set, empty: not an ai
			int32_t frob = 0; // FrobInfo world action, 2: its scripts
			bool trigger = false; // the body is an edge trigger
			uf::stl::string startingPoint; // the name before it became the player start
			// flavour and the other end's node name and id; for a TPath, the leg onward: speed m/s, pause s, path limit
			struct Link { uf::stl::string flavor, node; std::optional<int32_t> object; float speed = 0, pause = 0; bool limit = true; };
			uf::stl::vector<Link> links, from; // from: incoming links, `node` empty
		};

		// maps a dark object to engine classes in its node's description: doors to Mover, button scripts to Button, the default frob
		// also its id, links both ways and the relations its signals use; false if nothing more was set
		bool UF_API describeClass( uf::graph::ImportContext& import, const pod::Node& node, const DarkObject& object );
	}
}
#endif
