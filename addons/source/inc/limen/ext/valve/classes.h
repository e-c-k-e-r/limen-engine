#pragma once
#if LIMEN_USE_VALVE
#include <limen/config.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/io/io.h>
#include <limen/ext/valve/mdl.h>
#include <limen/utils/math/shapes.h>
#include <optional>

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
			bool clip = false; // a brush model of clip brushes alone (player or NPC clips): only characters meet it
			// a door that starts open: where the map put it, shut (what is under it is placed about that: parentEntities)
			std::optional<pod::Transform<>> placed;
			limen::stl::vector<limen::io::Link> links;
			// what the map's outputs send it: each input (lowercase) and its parameter (its importer's, before it is described)
			limen::stl::vector<std::pair<limen::stl::string, limen::stl::string>> inputs;
			limen::stl::string parentModel; // the model of what it is under (its parentname's), "" none: where its attachments are
			limen::stl::vector<limen::stl::string> scripted; // the sequences scripts play on it (scripted_sequences naming it or its class), as they name them
			limen::stl::vector<limen::stl::string> path; // a schedule's path (aiscripted_schedule's goal and the path_corners after it), in turn
			limen::stl::string actorModel; // a scripted sequence's: the model of the NPC it names (the first), "" none
			// the parameters of what is sent it as `input` (any case), each once, in the order sent
			limen::stl::vector<limen::stl::string> parametersOf( const limen::stl::string& input ) const;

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

		// each entity's inputs (Entity::inputs) from all of their outputs: a target by its name, any case, or a name's start before a '*'
		void gatherInputs( limen::stl::vector<Entity>& entities );
		// a dynamic prop's clips the map plays (its DefaultAnim, what SetAnimation and SetDefaultAnimation ask) and its skins it shows (its own first,
		// what Skin asks); a prop with clips imports its model on its own (describeEntity)
		limen::stl::vector<limen::stl::string> clipsOf( const Entity& keys );
		limen::stl::vector<int32_t> skinsOf( const Entity& keys );

		// each point_template's entities (Template01..16) as descriptions of their own, placed about it, and their parents' names: a model's prop
		// with its model as a graph of its own, a drawn brush entity with its brush model as one (`graph.valve.brush`), the rest as they are; after
		// every entity is described
		void gatherTemplates( limen::graph::ImportContext& import, limen::stl::vector<Entity>& entities );

		// the game a file is of: its folder's name (hl2, portal, cstrike), the first mounted game's that has a valve:// one, else the folder a map's
		// maps/ is in; "" none known
		limen::stl::string gameOf( const limen::stl::string& file );

		// a Source game's way for its player to move, given by its map's rules (limen::PlayerRulesBehavior): Half-Life 2's, or Portal's (no suit:
		// always walking; a freer air)
		void playerMovement( limen::description::Builder&, bool portal );

		// what a game's classes share (Portal's, portal.h): a body of its brush model's box (in source units about its origin), metres
		void boxed( limen::description::Builder&, const pod::AABB& bounds );
		// a trigger's: who sets it off of its flags (clients, NPCs, pushables, physics), else `otherwise`; its behaviour and a box it passes through
		uint32_t triggeredBy( int flags, uint32_t otherwise );
		void triggered( limen::description::Builder&, Entity& keys, int flags, const pod::AABB* bounds, uint32_t who );
	}
}
#endif
