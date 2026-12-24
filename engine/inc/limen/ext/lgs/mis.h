#pragma once
#if LIMEN_USE_LGS
#include <limen/config.h>
#include <limen/engine/graph/graph.h>

#include <optional>

namespace ext {
	namespace lgs {
		void LIMEN_API loadMis( limen::graph::ImportContext& import, const limen::stl::string& filename );

		// a dark object's properties and links as the importer reads them; import-time only
		struct LIMEN_API DarkObject {
			int32_t id = -1;
			bool room = false; // a room's box, set from the room's object
			int32_t eax = -1; // ROOM_EAX reverb; nothing reads it yet
			limen::stl::string name; // empty: the archetype's
			limen::stl::string archetype = "Unknown";
			limen::stl::string tags; // class tags
			limen::stl::string sound; // ObjSoundName's schema
			// RotDoor, TransDoor: degrees when rotating, else metres; dark's axis 0 x, 1 y, 2 z; status 1 open
			struct Door { bool rotating = false; float closed = 0, open = 0, speed = 2; int32_t axis = 2, status = 0; };
			std::optional<Door> door;
			// AmbientHacked: volume in millibels, 0 none; radius in metres; flags 1 everywhere, 4 off, 16 a song marker
			struct Ambient { limen::stl::string schema; float volume = 0, radius = 0; int32_t flags = 0; };
			std::optional<Ambient> ambient;
			limen::stl::vector<limen::stl::string> scripts; // own, then the donors'
			limen::stl::string message; // UseMsg's text
			std::optional<bool> locked;
			float delay = 0; // DelayTime, seconds
			limen::stl::string questName; // QBName
			int32_t questValue = 1; // QBVal
			int32_t tripFlags = 0;
			std::optional<int32_t> roomGrav; // hundredths of gravity
			std::optional<bool> movingTerrain; // MovingTerrain: active
			limen::stl::string ai; // ai behaviour set, empty: not an ai
			int32_t frob = 0; // FrobInfo world action, 2: its scripts
			// TweqModels: its models' meshes in turn, each `rate` seconds; Dark's animation flags (4 wrap, 8 one bounce), halt (2 stop, 3 go on), misc flags
			// (4 random, 128 negative logic); and its state: on, going back, at which
			struct Models { limen::stl::vector<limen::stl::string> meshes; float rate = 0; int32_t animation = 0, halt = 2, misc = 0; bool on = false, reverse = false; int32_t frame = 0; };
			std::optional<Models> models;
			bool trigger = false; // the body is an edge trigger
			// flavour and the other end's node name and id; for a TPath, the leg onward: speed m/s, pause s, path limit
			struct Link { limen::stl::string flavor, node; std::optional<int32_t> object; float speed = 0, pause = 0; bool limit = true; };
			limen::stl::vector<Link> links, from; // from: incoming links, `node` empty
		};

		// maps a dark object to engine classes in its node's description: doors to Mover, button scripts to Button, the default frob
		// also its id, links both ways and the relations its signals use; false if nothing more was set
		bool LIMEN_API describeClass( limen::graph::ImportContext& import, const pod::Node& node, const DarkObject& object );
	}
}
#endif
