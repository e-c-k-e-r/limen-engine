#pragma once

#include <uf/utils/resolvable/resolvable.h>
#include <uf/utils/memory/string.h>

namespace uf { class Entity; namespace property { struct Table; } }

namespace pod {
	namespace payloads {
		// an entity: system:Destroy's (the one destroyed), controller:Ready's (the player)
		struct UF_API Entity {
			pod::Resolvable<uf::Entity> entity;
			static const uf::property::Table& properties();
		};
		// object:TransformReferenceController: what its transform follows, `camera` the player's camera, else the player
		struct UF_API transformReference {
			uf::stl::string target = "";
			static const uf::property::Table& properties();
		};
	}
}
