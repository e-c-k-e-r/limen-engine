#pragma once
#if UF_USE_LGS
#include <uf/config.h>
#include <uf/engine/graph/graph.h>

#include <optional>

namespace ext {
	namespace lgs {
		void UF_API loadMis( uf::graph::ImportContext& graph, const uf::stl::string& filename );

		// what a Dark object's properties and links say of it, as its importer reads them (not kept past import)
		struct UF_API DarkObject {
			int32_t id = -1;
			bool room = false; // a room's box: its room's object says it
			int32_t eax = -1; // a room's reverb (ROOM_EAX), for the sound's reverb: nothing reads it yet
			uf::stl::string name; // its own (none: its archetype's)
			uf::stl::string archetype = "Unknown";
			uf::stl::string tags; // class tags
			uf::stl::string sound; // ObjSoundName's schema
			// RotDoor, TransDoor: angles in degrees (rotating), else metres; axis 0 x, 1 y, 2 z (Dark's); status 1 open
			struct Door { bool rotating = false; float closed = 0, open = 0, speed = 2; int32_t axis = 2, status = 0; };
			std::optional<Door> door;
			// AmbientHacked: volume in millibels (0: none), radius in metres; flags 1 everywhere, 4 off, 16 a song's marker
			struct Ambient { uf::stl::string schema; float volume = 0, radius = 0; int32_t flags = 0; };
			std::optional<Ambient> ambient;
			uf::stl::vector<uf::stl::string> scripts; // its own, then its donors'
			uf::stl::string message; // UseMsg's text
			struct { bool unlit = false; float alpha = 1, emissive = 0; } render;
			std::optional<bool> locked;
			float delay = 0; // DelayTime, seconds
			uf::stl::string questName; // QBName
			int32_t questValue = 1; // QBVal
			int32_t tripFlags = 0;
			std::optional<int32_t> roomGrav; // hundredths of gravity
			std::optional<bool> movingTerrain; // MovingTerrain: active
			uf::stl::string ai; // its AI's behaviour set (none: not an AI)
			int32_t frob = 0; // FrobInfo's world action (2: its scripts')
			bool trigger = false; // its body an edge trigger
			uf::stl::string startingPoint; // its name, before it became the player's start
			// a link: its flavour, the object at its other end (its node's name, its id); a TPath's leg on from it (speed m/s, pause s, its path limit)
			struct Link { uf::stl::string flavor, node; std::optional<int32_t> object; float speed = 0, pause = 0; bool limit = true; };
			uf::stl::vector<Link> links, from; // (from: the links to it, `node` none)
		};

		// a Dark object as the engine's classes (a RotDoor's or TransDoor's Mover, a button script's Button, the default frob's) into its node's
		// description: its ID, its links and those to it, the relations its signals go along. False: nothing more was set (it had them, or is none)
		bool UF_API describeClass( uf::graph::ImportContext& graph, const pod::Node& node, const DarkObject& object );
	}
}
#endif
