#pragma once
#if UF_USE_VALVE
#include <uf/config.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/io/io.h>
#include <uf/ext/valve/mdl.h>
#include <uf/utils/math/shapes.h>

namespace ext {
	namespace valve {
		// an entity as its lump has it (keys any case, values as written, its outputs), and what its import said of it so far
		struct UF_API Entity {
			uf::stl::unordered_map<uf::stl::string, uf::stl::string> keys;
			uf::stl::vector<uf::io::Link> outputs;
			bool skyboxed = false; // in the 3D sky's room
			ModelBody model; // its prop model's
			// said already: its body, whether it is held, its links (its classes', then its outputs)
			bool bodied = false, holdable = false;
			uf::stl::vector<uf::io::Link> links;

			const uf::stl::string* key( const uf::stl::string& name ) const; // (any case) none: NULL
			bool has( const uf::stl::string& name ) const { return key( name ) != NULL; }
			uf::stl::string text( const uf::stl::string& name, const uf::stl::string& fallback = "" ) const; // (trimmed)
			double number( const uf::stl::string& name, double fallback ) const;
		};

		// a Source entity as the engine's classes (doors, buttons, rotators, brushes, relays, triggers, filters, paths, lights, ambient sounds,
		// breakables): their properties and behaviors and its body, from its keys, in the engine's units. bounds: its brush model's (Source's units
		// about its origin; none: measured from its body), a trigger's body always. touched: its brush is of tools/toolstrigger. A door that starts
		// open is put there. false: none of them
		bool UF_API describeClass( uf::graph::ImportContext& graph, const pod::Node& node, Entity& entity, const pod::AABB* bounds = NULL, bool touched = false );
		bool UF_API describesClass( const uf::stl::string& classname );
		// the rest of it: its name, links and ID (io), a prop's body, an animated prop or a hostage as a model of its own, a brush's body, what is of
		// the 3D sky, the sky camera, a spot's cone, a sun's light and facing. Run again, it says the same
		void UF_API describeEntity( uf::graph::ImportContext& graph, int32_t index, Entity& entity );
		// a brush material that makes it a Trigger where it is no other class
		constexpr const char* TRIGGER_MATERIAL = "tools/toolstrigger";
	}
}
#endif
