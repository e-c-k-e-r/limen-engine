#pragma once
#if UF_USE_VALVE
#include <uf/config.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/io/io.h>
#include <uf/ext/valve/mdl.h>
#include <uf/utils/math/shapes.h>

namespace ext {
	namespace valve {
		// an entity from the lump: keys in any case, values as written, outputs; then what its import has described so far
		struct UF_API Entity {
			uf::stl::unordered_map<uf::stl::string, uf::stl::string> keys;
			uf::stl::vector<uf::io::Link> outputs;
			bool skyboxed = false; // in the 3d sky's room
			ModelBody model; // its prop model's
			// already described: its body, whether it can be held, its links, the classes' first then its outputs
			bool bodied = false, holdable = false;
			uf::stl::vector<uf::io::Link> links;

			const uf::stl::string* key( const uf::stl::string& name ) const; // any case, NULL if none
			bool has( const uf::stl::string& name ) const { return key( name ) != NULL; }
			uf::stl::string text( const uf::stl::string& name, const uf::stl::string& fallback = "" ) const; // trimmed
			double number( const uf::stl::string& name, double fallback ) const;
		};

		// a source entity as the engine's classes: doors, buttons, rotators, brushes, relays, triggers, filters, paths, lights, ambient sounds, breakables
		// bounds: its brush model's in source units about its origin, null to measure its body; a trigger always gets a body
		// touched: its brush is tools/toolstrigger. a door that starts open is put there. false if it is none of them
		bool UF_API describeClass( uf::graph::ImportContext& import, const pod::Node& node, Entity& entity, const pod::AABB* bounds = NULL, bool touched = false );
		bool UF_API describesClass( const uf::stl::string& classname );
		// the rest: name, io links and id, prop and brush bodies, animated props and hostages as their own models, 3d sky, sky camera, spot cone, sun
		// idempotent: a second run gives the same description
		void UF_API describeEntity( uf::graph::ImportContext& import, int32_t index, Entity& entity );
		// a brush material that makes it a Trigger where it is no other class
		constexpr const char* TRIGGER_MATERIAL = "tools/toolstrigger";
	}
}
#endif
