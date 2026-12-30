#pragma once

#include <limen/config.h>
#include <limen/engine/description/description.h>
#include <limen/engine/graph/graph.h>
#include <limen/ext/valve/classes.h>

// Source's NPCs as the engine's (limen::npc): its classes' relationships as factions, its NPC classes, the guns they hold
namespace ext {
	namespace valve {
		bool describesNpc( const limen::stl::string& classname );
		// the model an NPC of the map's is drawn with (its class's, else its own); "" none
		limen::stl::string modelOfNpc( const Entity& keys );
		// what an act busy hint's name has its NPC play (scripts/actbusy.txt): its way in once, its busy over and over, its way out (each a sequence,
		// else an activity); NULL none such
		struct ActBusy { limen::stl::string entry, busy, exit; float least = 0.0f, most = 0.0f; }; // (its time: min_time, max_time, 0 until let go)
		const ActBusy* actBusyOf( const limen::stl::string& name );
		bool describeNpc( limen::graph::ImportContext&, const pod::Node&, Entity& keys, const pod::AABB* bounds, limen::description::Builder&, int flags );
		// the gun an NPC class holds, as valve-item://gun/<class>.json is; "" none
		limen::stl::string npcGun( const limen::stl::string& classname );
		// a zombie's claws (valve-item://claws/<class>.json): a melee weapon in no hand; "" none such
		limen::stl::string npcClaws( const limen::stl::string& classname );
		// an NPC on a model of its own: its model as an animated graph with its sequences that are tagged with an activity as its clips (by activity),
		// and those `named` (its code plays by name), and its first `skins` skins to show, where its aim faces unturned (the way of its attachment
		// `rest`: a gun that faces aside at rest; none its forward), its eye and muzzles at its attachments of those names, its aim's bones; and the gun of its class in
		// hand, where it has one
		void npcModel( limen::description::Builder&, const limen::stl::string& model, const limen::stl::string& eye, const limen::stl::vector<limen::stl::string>& muzzles,
			const limen::stl::string& yaw, const limen::stl::string& pitch, const limen::stl::string& gun, int32_t skins = 1, const limen::stl::vector<limen::stl::string>& named = {},
			const limen::stl::string& rest = "" );
		// a turret's opening and closing (DeployBehavior): its activities by their prefix (<act>_OPEN, _OPEN_IDLE, _CLOSE, _CLOSED_IDLE), its sounds
		// its script's (<script>.Deploy, .Retire)
		void turretOpens( limen::description::Builder&, const limen::stl::string& act, const limen::stl::string& script );
	}
}
