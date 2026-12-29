#pragma once
#if LIMEN_USE_VALVE
#include <limen/config.h>
#include <limen/engine/description/description.h>
#include <limen/utils/io/vfs.h>

namespace ext {
	namespace valve {
		// one of Source's weapons or items the engine's inventory takes in: weapon_* (Half-Life 2's), its ammo (item_ammo_*, item_box_buckshot, item_rpg_round),
		// health (item_healthkit, item_healthvial)
		bool describesItem( const limen::stl::string& classname );
		// its world model (a weapon's script's playermodel), "" none
		limen::stl::string itemModel( const limen::stl::string& classname );
		// it as an item, taken by a touch as Source's: a weapon's slot, clip, ammo, sounds and view model its script's (scripts/<class>.txt, or Garry's
		// Mod's scripts/weapons/), what it does Half-Life 2's code's (its rates, spreads, projectiles; the times its view model's sequences take, as
		// Source's SequenceDuration) and skill.cfg's (damage, the most ammo held); its body is the caller's
		void describeItem( limen::description::Builder&, const limen::stl::string& classname );
		// what an NPC holding a weapon plays in place of its own activities (Half-Life 2's acttables: weapon_pistol.cpp's...), ACT_IDLE as
		// ACT_IDLE_PISTOL: its weapon.activities; none for others
		limen::stl::unordered_map<limen::stl::string, limen::stl::string> weaponActivities( const limen::stl::string& classname );
		// an item_item_crate: a breakable crate holding `ItemCount` items of `ItemClass` (valve-item://<class>.json), spilt as it breaks
		void describeCrate( limen::description::Builder&, const limen::stl::string& itemClass, uint32_t count );
		// item_healthcharger and item_suitcharger: a wall charger (sk_healthcharger, sk_suitcharger; a citadel's, flag 8192, sk_suitcharger_citadel)
		bool describesCharger( const limen::stl::string& classname );
		void describeCharger( limen::description::Builder&, const limen::stl::string& classname, int32_t flags );
		// an item of Source's as a description by its class, JSON text ("" none): what valve-item://<class>.json reads (a crate's, `give`'s)
		limen::stl::string itemDescription( const limen::stl::string& classname );
		// item_dynamic_resupply's choice for the player (its needs: health, armour, its weapons' ammo), a class; "" none needed
		limen::stl::string resupplyFor( limen::Object& player );
		// valve-item://, its mount
		limen::vfs::Mount mountItems();
		// a localised string of the games mounted (resource/*_english.txt): `#HL2_Pistol` "9MM PISTOL"; its first line; "" none
		limen::stl::string localized( const limen::stl::string& token );
	}
}
#endif
