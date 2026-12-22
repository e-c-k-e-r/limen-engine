#pragma once

#include <limen/utils/resolvable/resolvable.h>
#include <limen/utils/memory/string.h>

namespace limen { class Entity; namespace property { struct Table; } }

namespace pod {
	namespace payloads {
		// an entity: system:Destroy's (the one destroyed), controller:Ready's (the player)
		struct LIMEN_API Entity {
			pod::Resolvable<limen::Entity> entity;
			static const limen::property::Table& properties();
		};
		// object:TransformReferenceController: what its transform follows, `camera` the player's camera, else the player
		struct LIMEN_API transformReference {
			limen::stl::string target = "";
			static const limen::property::Table& properties();
		};
	}
}
