#pragma once
#if LIMEN_USE_VALVE
#include <limen/config.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/io/io.h>
#include <limen/ext/valve/mdl.h>
#include <limen/utils/math/shapes.h>

namespace ext {
	namespace valve {
		// an entity from the lump: keys in any case, values as written, outputs; then what its import has described so far
		struct Entity {
			limen::stl::unordered_map<limen::stl::string, limen::stl::string> keys;
			limen::stl::vector<limen::io::Link> outputs;
			bool skyboxed = false; // in the 3d sky's room
			ModelBody model; // its prop model's
			// already described: its body, whether it can be held, its links, the classes' first then its outputs
			bool bodied = false, holdable = false;
			limen::stl::vector<limen::io::Link> links;

			const limen::stl::string* key( const limen::stl::string& name ) const; // any case, NULL if none
			bool has( const limen::stl::string& name ) const { return key( name ) != NULL; }
			limen::stl::string text( const limen::stl::string& name, const limen::stl::string& fallback = "" ) const; // trimmed
			double number( const limen::stl::string& name, double fallback ) const;
		};

		// a source entity as the engine's classes: doors, buttons, rotators, brushes, relays, triggers, filters, paths, lights, ambient sounds, breakables
		// bounds: its brush model's in source units about its origin, null to measure its body; a trigger always gets a body
		// touched: its brush is tools/toolstrigger. a door that starts open is put there. false if it is none of them
		bool describeClass( limen::graph::ImportContext& import, const pod::Node& node, Entity& entity, const pod::AABB* bounds = NULL, bool touched = false );
		bool describesClass( const limen::stl::string& classname );
		// the rest: name, io links and id, prop and brush bodies, animated props and hostages as their own models, 3d sky, sky camera, spot cone, sun
		// idempotent: a second run gives the same description
		void describeEntity( limen::graph::ImportContext& import, int32_t index, Entity& entity );
		// a brush material that makes it a Trigger where it is no other class
		constexpr const char* TRIGGER_MATERIAL = "tools/toolstrigger";

		// what a game's classes share (Portal's, portal.h): a body of its brush model's box (in source units about its origin), metres
		void boxed( limen::description::Builder&, const pod::AABB& bounds );
		// a trigger's: who sets it off of its flags (clients, NPCs, pushables, physics), else `otherwise`; its behaviour and a box it passes through
		uint32_t triggeredBy( int flags, uint32_t otherwise );
		void triggered( limen::description::Builder&, Entity& keys, int flags, const pod::AABB* bounds, uint32_t who );
	}
}
#endif
