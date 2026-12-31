// `test Inventory`: items given, stacked, taken in hand, let out; a chest's given to who uses it; what one starts with found by name, falling where it dies;
// ammo counted, spent, held to its most; a weapon's clip fired and filled from it; a charged trigger's shot
#include <limen/engine/inventory/behavior.h>
#include "../volume/behavior.h"
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/damage/damage.h>
#include <limen/engine/inventory/weapon.h>
#include <limen/engine/npc/npc.h>
#include <limen/engine/npc/behavior.h>
#include <limen/utils/time/time.h>
#include <limen/engine/object/object.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/ext/json/json.h>
#include <limen/utils/tests/tests.h>
#include <limen/utils/io/fmt.h>

#include <memory>

namespace {
	struct Bench {
		size_t key;
		double clock = 100.0;
		limen::io::State* state;
		limen::stl::vector<std::unique_ptr<limen::Object>> entities;

		explicit Bench( size_t key ) : key( key ), state( limen::io::stateOf( key ) ) { state->clock = &clock; }
		~Bench() { for ( auto& e : entities ) limen::io::detach( *e ); entities.clear(); limen::io::forget( key ); }
		limen::Object& make( const char* name, const limen::stl::string& settings, std::initializer_list<const char*> behaviors ) {
			auto& e = *entities.emplace_back( std::make_unique<limen::Object>() );
			e.setUid();
			e.setName( name );
			ext::json::Value description;
			ext::json::decode( description, FMT_FORMAT( R"({{ "io": {{ "name": "{}" }}{}{} }})", name, settings.empty() ? "" : ", ", settings ) );
			limen::description::describe( e, description );
			e.getComponent<limen::io::Links>().scope = limen::io::scopeOf( "test://inventory" );
			limen::io::attach( e, key );
			for ( const char* behavior : behaviors ) limen::instantiator::attach( behavior, e );
			for ( const char* behavior : behaviors ) {
				const limen::stl::string named = behavior;
				if ( named == "HealthBehavior" ) limen::HealthBehavior::initialize( e );
				if ( named == "ItemBehavior" ) limen::ItemBehavior::initialize( e );
				if ( named == "InventoryBehavior" ) limen::InventoryBehavior::initialize( e );
				if ( named == "WeaponBehavior" ) limen::WeaponBehavior::initialize( e );
			}
			return e;
		}
		limen::Object& item( const char* name, const limen::stl::string& settings ) { return make( name, FMT_FORMAT( R"("item": {{ {} }})", settings ), { "ItemBehavior" } ); }
		// the engine took it to free (queued for deletion: a used item's last): the bench lets go of it
		void gone( limen::Object& e ) {
			for ( auto it = entities.begin(); it != entities.end(); ++it ) if ( it->get() == &e ) { limen::io::detach( e ); it->release(); entities.erase( it ); return; }
		}
		limen::Object& holder( const char* name, const limen::stl::string& settings, bool health = false ) {
			auto& e = make( name, FMT_FORMAT( R"("inventory": {{ {} }}{})", settings, health ? R"(, "health": { "health": 10 })" : "" ), health ? std::initializer_list<const char*>{ "HealthBehavior", "InventoryBehavior" } : std::initializer_list<const char*>{ "InventoryBehavior" } );
			limen::io::tick( *state );
			limen::InventoryBehavior::tick( e ); // (its start)
			return e;
		}
	};
	limen::ItemBehavior::State& of( limen::Object& e ) { return e.getComponent<limen::ItemBehavior::State>(); }
}

// given items are stowed (out of the world; frozen unless in hand); the first to hold is taken in hand; a slot's key and the cycle choose another; one of a kind
// fills a stack with room and the rest stays its own
TEST(Inventory_ItemsAreStowedStackedAndHeldBySlot, {
	Bench b( 0x1A700001 );
	auto& player = b.holder( "player", R"("takes": true)" );
	auto& gun = b.item( "gun", R"("slot": 1)" );
	auto& tool = b.item( "tool", R"("slot": 2)" );
	EXPECT_TRUE( limen::inventory::give( player, gun ) );
	EXPECT_TRUE( limen::inventory::give( player, tool ) );
	EXPECT_EQ( limen::inventory::items( player ).size(), (size_t) 2 );
	EXPECT_TRUE( limen::inventory::held( player ) == &gun ); // (nothing was in hand)
	EXPECT_TRUE( of( gun ).run.out && of( gun ).run.hand && !gun.frozen() );
	EXPECT_TRUE( of( tool ).run.out && !of( tool ).run.hand && tool.frozen() );
	EXPECT_TRUE( limen::inventory::holderOf( tool ) == &player );

	EXPECT_TRUE( limen::inventory::selectSlot( player, 2 ) );
	EXPECT_TRUE( limen::inventory::held( player ) == &tool );
	EXPECT_TRUE( gun.frozen() && !tool.frozen() );
	EXPECT_FALSE( limen::inventory::selectSlot( player, 3 ) );
	EXPECT_TRUE( limen::inventory::cycle( player, 1 ) );
	EXPECT_TRUE( limen::inventory::held( player ) == &gun );

	auto& shells = b.item( "shells", R"("count": 40, "stack": 50, "kind": "buckshot")" );
	auto& more = b.item( "more", R"("count": 20, "stack": 50, "kind": "buckshot")" );
	limen::inventory::give( player, shells );
	limen::inventory::give( player, more );
	EXPECT_EQ( of( shells ).count, (uint32_t) 50 );
	EXPECT_EQ( of( more ).count, (uint32_t) 10 );
	EXPECT_EQ( limen::inventory::items( player ).size(), (size_t) 4 );
	EXPECT_FALSE( limen::inventory::select( player, 2 ) ); // (no slot: not one to hold)
	EXPECT_TRUE( limen::inventory::nameOf( shells ) == "shells (50)" );
})

// a dropped item is back in the world and no one's; one it keeps is not let go; what was in hand is not any more, the next to hold is
TEST(Inventory_DropLetsItOutAndWhatItKeepsStays, {
	Bench b( 0x1A700002 );
	auto& player = b.holder( "player", R"("takes": true)" );
	auto& gun = b.item( "gun", R"("slot": 1)" );
	auto& tool = b.item( "tool", R"("slot": 2, "keep": true)" );
	limen::inventory::give( player, gun );
	limen::inventory::give( player, tool );
	EXPECT_TRUE( limen::inventory::drop( player, 1 ) == nullptr );
	EXPECT_TRUE( limen::inventory::drop( player, 0 ) == &gun );
	EXPECT_TRUE( !of( gun ).run.out && !of( gun ).run.hand && of( gun ).run.holder == 0 && !gun.frozen() );
	EXPECT_TRUE( limen::inventory::held( player ) == &tool );
	EXPECT_EQ( limen::inventory::items( player ).size(), (size_t) 1 );
	EXPECT_EQ( limen::inventory::dropAll( player ), (size_t) 0 );
})

// a use of an item takes it, by one that takes; a use of a chest gives what it holds to who uses it
TEST(Inventory_AUseTakesAnItemAndEmptiesAChest, {
	Bench b( 0x1A700003 );
	auto& player = b.holder( "player", R"("takes": true)" );
	auto& chest = b.holder( "chest", "" );
	auto& key = b.item( "key", "" );
	auto& coin = b.item( "coin", "" );
	auto& lying = b.item( "lying", "" );
	limen::inventory::give( chest, key );
	limen::inventory::give( chest, coin );
	limen::io::use( lying, player.uid() );
	limen::io::tick( *b.state );
	EXPECT_TRUE( limen::inventory::holderOf( lying ) == &player );
	limen::io::use( chest, player.uid() );
	limen::io::tick( *b.state );
	EXPECT_EQ( limen::inventory::items( chest ).size(), (size_t) 0 );
	EXPECT_EQ( limen::inventory::items( player ).size(), (size_t) 3 );
	EXPECT_TRUE( limen::inventory::holderOf( coin ) == &player );
	// one that does not take is given nothing
	auto& other = b.holder( "other", "" );
	limen::io::use( player, other.uid() );
	limen::io::tick( *b.state );
	EXPECT_EQ( limen::inventory::items( other ).size(), (size_t) 0 );
})

// what it starts with is found by name and stowed where it was (Dark's contained); where it dies it falls
TEST(Inventory_WhatItStartsWithIsFoundAndFallsWhereItDies, {
	Bench b( 0x1A700004 );
	auto& loot = b.item( "loot", R"("stowed": true)" );
	EXPECT_TRUE( of( loot ).run.out ); // (out of the world before it is taken in)
	auto& guard = b.holder( "guard", R"("items": [ "loot", "nobody" ])", true );
	EXPECT_TRUE( limen::inventory::holderOf( loot ) == &guard );
	EXPECT_EQ( guard.getComponent<limen::InventoryBehavior::State>().run.unresolved.size(), (size_t) 1 ); // (looked for a while)
	EXPECT_TRUE( limen::damage::apply( guard, 20.0f ) );
	limen::InventoryBehavior::tick( guard );
	EXPECT_TRUE( limen::inventory::holderOf( loot ) == nullptr );
	EXPECT_FALSE( of( loot ).run.out );
	EXPECT_EQ( limen::inventory::items( guard ).size(), (size_t) 0 );
})

// ammo is the count of a kind: spent from its stacks, added onto them, and held to its most (what is past it lost; an item of it not taken at its most)
TEST(Inventory_AmmoIsCountedSpentAndHeldToItsMost, {
	Bench b( 0x1A700006 );
	auto& player = b.holder( "player", R"("takes": true)" );
	auto& box = b.item( "box", R"("count": 20, "stack": 150, "most": 150, "kind": "Pistol")" );
	EXPECT_TRUE( limen::inventory::give( player, box ) );
	EXPECT_EQ( limen::inventory::count( player, "Pistol" ), (uint32_t) 20 );
	EXPECT_EQ( limen::inventory::add( player, "Pistol", 200 ), (uint32_t) 130 );
	EXPECT_EQ( limen::inventory::count( player, "Pistol" ), (uint32_t) 150 );
	auto& more = b.item( "more", R"("count": 20, "stack": 150, "most": 150, "kind": "Pistol")" );
	EXPECT_FALSE( limen::inventory::give( player, more ) );
	EXPECT_TRUE( limen::inventory::holderOf( more ) == nullptr && of( more ).count == 20 );
	EXPECT_EQ( limen::inventory::spend( player, "Pistol", 25 ), (uint32_t) 25 );
	EXPECT_EQ( limen::inventory::count( player, "Pistol" ), (uint32_t) 125 );
	EXPECT_EQ( limen::inventory::count( player, "Buckshot" ), (uint32_t) 0 );
	EXPECT_EQ( limen::inventory::spend( player, "Buckshot", 1 ), (uint32_t) 0 );
})

// a weapon in hand fires as its trigger is pulled, a round of its clip a shot; pulled empty, it reloads from its holder's ammo
TEST(Inventory_AWeaponsClipFiresAndIsFilledFromAmmo, {
	Bench b( 0x1A700007 );
	auto& player = b.holder( "player", R"("takes": true)" );
	auto& box = b.item( "box", R"("count": 20, "stack": 150, "kind": "Pistol")" );
	auto& gun = b.make( "gun", R"("item": { "slot": 2, "kind": "pistol" }, "weapon": { "primary": { "kind": "projectile", "clip": 3, "ammo": "Pistol", "rate": 0.1 }, "reload": 1, "deploy": 0 })", { "ItemBehavior", "WeaponBehavior" } );
	limen::inventory::give( player, box );
	limen::inventory::give( player, gun );
	EXPECT_TRUE( limen::inventory::held( player ) == &gun );
	EXPECT_TRUE( limen::weapon::is( gun ) && !limen::weapon::is( box ) );
	EXPECT_EQ( limen::weapon::clip( gun ), 3 );
	EXPECT_EQ( limen::weapon::ammo( gun ), (uint32_t) 20 );
	EXPECT_EQ( limen::weapon::clip( gun, 1 ), -1 ); // (no second trigger)
	auto& m = gun.getComponent<limen::WeaponBehavior::State>();
	const auto pull = [&]{
		limen::weapon::trigger( gun, 0, true ); m.run.next = 0.0; limen::WeaponBehavior::tick( gun );
		limen::weapon::trigger( gun, 0, false ); limen::WeaponBehavior::tick( gun );
	};
	pull();
	EXPECT_EQ( limen::weapon::clip( gun ), 2 );
	pull(); pull();
	EXPECT_EQ( limen::weapon::clip( gun ), 0 );
	EXPECT_FALSE( m.run.loaded > 0.0 );
	pull(); // (empty: a click, and its reload starts)
	EXPECT_TRUE( m.run.loaded > 0.0 );
	EXPECT_EQ( limen::weapon::clip( gun ), 0 );
	m.run.loaded = 1.0e-9; // (its reload's time is up)
	limen::WeaponBehavior::tick( gun );
	EXPECT_EQ( limen::weapon::clip( gun ), 3 );
	EXPECT_EQ( limen::weapon::ammo( gun ), (uint32_t) 17 );
	EXPECT_FALSE( limen::weapon::reload( gun ) ); // (full)
	// out of hand, it does not fire
	limen::inventory::select( player, -1 );
	pull();
	EXPECT_EQ( limen::weapon::clip( gun ), 3 );
})

// a tool of a kind it has one of is not taken again, nor is a health kit at full health; both stay where they are
TEST(Inventory_OneOfAKindAndAKitAtFullHealthStay, {
	Bench b( 0x1A700008 );
	auto& player = b.holder( "player", R"("takes": true)", true );
	auto& tool = b.item( "tool", R"("slot": 3, "kind": "toolgun", "unique": true)" );
	auto& again = b.item( "again", R"("slot": 3, "kind": "toolgun", "unique": true)" );
	auto& kit = b.item( "kit", R"("heal": 25)" );
	EXPECT_TRUE( limen::inventory::give( player, tool ) );
	EXPECT_FALSE( limen::inventory::give( player, again ) );
	EXPECT_TRUE( limen::inventory::holderOf( again ) == nullptr );
	EXPECT_FALSE( limen::inventory::give( player, kit ) ); // (10 of its 10)
	EXPECT_TRUE( limen::inventory::holderOf( kit ) == nullptr );
	EXPECT_EQ( limen::inventory::items( player ).size(), (size_t) 1 );
})

// armour takes 80% of a hurt, a point for a point, while it lasts (Source's suit); what it cannot take is health's, and a fall is all health's
TEST(Inventory_ArmourTakesMostOfAHurt, {
	Bench b( 0x1A700009 );
	auto& player = b.holder( "player", R"("takes": true)", true ); // (10 health)
	auto& health = player.getComponent<limen::HealthBehavior::State>();
	health.armorMax = 100.0f;
	health.armor = 6.0f;
	limen::damage::apply( player, 5.0f );
	EXPECT_NEAR( health.armor, 2.0f, 1.0e-4f );
	EXPECT_NEAR( health.health, 9.0f, 1.0e-4f );
	limen::damage::apply( player, 5.0f ); // (4 for the armour, which has 2)
	EXPECT_NEAR( health.armor, 0.0f, 1.0e-4f );
	EXPECT_NEAR( health.health, 6.0f, 1.0e-4f );
	health.armor = 6.0f;
	limen::damage::apply( player, 2.0f, limen::damage::FALL );
	EXPECT_NEAR( health.armor, 6.0f, 1.0e-4f );
	EXPECT_NEAR( health.health, 4.0f, 1.0e-4f );
})

// a trigger that charges fires as its charge is done, not as it is pulled, the other waiting for it; put away, its charge is dropped
TEST(Inventory_AChargedTriggerFiresAsItsChargeIsDone, {
	Bench b( 0x1A70000A );
	auto& player = b.holder( "player", R"("takes": true)" );
	auto& gun = b.make( "gun", R"("item": { "slot": 2, "kind": "rifle" }, "weapon": { "primary": { "kind": "projectile", "clip": 3, "rate": 0.1 }, "secondary": { "kind": "projectile", "clip": 2, "rate": 1, "charge": { "delay": 0.5 } }, "deploy": 0 })", { "ItemBehavior", "WeaponBehavior" } );
	limen::inventory::give( player, gun );
	auto& m = gun.getComponent<limen::WeaponBehavior::State>();
	const auto pull = [&]( uint32_t which ) {
		limen::weapon::trigger( gun, which, true ); limen::WeaponBehavior::tick( gun );
		limen::weapon::trigger( gun, which, false ); limen::WeaponBehavior::tick( gun );
	};
	m.run.next = 0.0;
	pull( 1 );
	EXPECT_TRUE( m.run.charged > 0.0 );
	EXPECT_EQ( limen::weapon::clip( gun, 1 ), 2 );
	pull( 0 ); // (it waits)
	EXPECT_EQ( limen::weapon::clip( gun ), 3 );
	m.run.charged = 1.0e-9; // (its charge's time is up)
	limen::WeaponBehavior::tick( gun );
	EXPECT_FALSE( m.run.charged > 0.0 );
	EXPECT_EQ( limen::weapon::clip( gun, 1 ), 1 );
	m.run.next = 0.0;
	pull( 1 );
	EXPECT_TRUE( m.run.charged > 0.0 );
	limen::inventory::select( player, -1 );
	EXPECT_FALSE( m.run.charged > 0.0 );
	EXPECT_EQ( limen::weapon::clip( gun, 1 ), 1 );
})

// one that winds up (System Shock 2's wrench) is wound by the pull and held so, swinging as it is let go: its charge, its strike once that is done;
// pulled before it is ready, it is not wound and its letting go does nothing
TEST(Inventory_OneThatWindsUpSwingsAsItIsLetGo, {
	Bench b( 0x1A70000D );
	auto& player = b.holder( "player", R"("takes": true)" );
	auto& wrench = b.make( "wrench", R"("item": { "slot": 1 }, "weapon": { "primary": { "kind": "melee", "range": 2, "rate": 1, "windsUp": true, "charge": { "delay": 0.5 } }, "deploy": 0 })", { "ItemBehavior", "WeaponBehavior" } );
	limen::inventory::give( player, wrench );
	auto& m = wrench.getComponent<limen::WeaponBehavior::State>();
	m.run.next = 0.0;
	limen::weapon::trigger( wrench, 0, true ); limen::WeaponBehavior::tick( wrench );
	EXPECT_TRUE( m.run.wound[0] );
	limen::WeaponBehavior::tick( wrench ); // (held)
	EXPECT_FALSE( m.run.charged > 0.0 );
	limen::weapon::trigger( wrench, 0, false ); limen::WeaponBehavior::tick( wrench );
	EXPECT_FALSE( m.run.wound[0] );
	EXPECT_TRUE( m.run.charged > 0.0 );
	// not ready
	m.run.charged = 0.0;
	m.run.next = limen::time::current + 10.0;
	limen::weapon::trigger( wrench, 0, true ); limen::WeaponBehavior::tick( wrench );
	EXPECT_FALSE( m.run.wound[0] );
	m.run.next = 0.0;
	limen::weapon::trigger( wrench, 0, false ); limen::WeaponBehavior::tick( wrench );
	EXPECT_FALSE( m.run.charged > 0.0 );
})

// a used item does what it does and is one less: health (none used at full health), all of it, the emptiest charged weapon's charge (none used
// with none to fill); a charger of weapons fills them all
TEST(Inventory_AUseHealsOrChargesAndIsOneLess, {
	Bench b( 0x1A70000B );
	auto& player = b.holder( "player", R"("takes": true)", true ); // (10 health)
	auto& health = player.getComponent<limen::HealthBehavior::State>();
	auto& hypo = b.item( "hypo", R"("slot": 8, "kind": "MedPatch", "count": 2, "stack": 99, "use": { "heal": 3 })" );
	auto& kit = b.item( "kit", R"("slot": 8, "kind": "MedicalKit", "use": { "full": true })" );
	auto& battery = b.item( "battery", R"("slot": 9, "kind": "Battery", "use": { "charge": 1 })" );
	auto& laser = b.make( "laser", R"("item": { "slot": 3, "kind": "laser" }, "weapon": { "primary": { "kind": "projectile", "clip": 10, "rate": 0.1 }, "deploy": 0 })", { "ItemBehavior", "WeaponBehavior" } );
	for ( auto* item : { &hypo, &kit, &battery, &laser } ) limen::inventory::give( player, *item );
	EXPECT_FALSE( limen::inventory::use( player, hypo ) ); // (full health)
	EXPECT_EQ( of( hypo ).count, (uint32_t) 2 );
	limen::damage::apply( player, 6.0f );
	EXPECT_TRUE( limen::inventory::use( player, hypo ) );
	EXPECT_NEAR( health.health, 7.0f, 1.0e-4f );
	EXPECT_EQ( of( hypo ).count, (uint32_t) 1 );
	EXPECT_TRUE( limen::inventory::use( player, kit ) );
	EXPECT_NEAR( health.health, 10.0f, 1.0e-4f );
	EXPECT_TRUE( limen::inventory::holderOf( kit ) == nullptr ); // (its last: gone)
	b.gone( kit );
	EXPECT_NEAR( limen::weapon::charged( laser ), 1.0f, 1.0e-4f );
	EXPECT_FALSE( limen::inventory::use( player, battery ) ); // (nothing to charge)
	laser.getComponent<limen::WeaponBehavior::State>().run.clip[0] = 2;
	EXPECT_TRUE( limen::inventory::use( player, battery ) );
	EXPECT_EQ( limen::weapon::clip( laser ), 10 );
	EXPECT_TRUE( limen::inventory::holderOf( battery ) == nullptr );
	b.gone( battery );
	// a charger of weapons
	auto& station = b.make( "station", R"("charger": { "weapons": true })", {} );
	limen::instantiator::attach( "ChargerBehavior", station );
	limen::ChargerBehavior::initialize( station );
	laser.getComponent<limen::WeaponBehavior::State>().run.clip[0] = 0;
	limen::io::use( station, player.uid() );
	limen::io::tick( *b.state );
	EXPECT_EQ( limen::weapon::clip( laser ), 10 );
})

// a weapon's other ammo: switched to, its clip's rounds go back to its holder and it is filled with the other's; its damage the other's; a kind its
// holder has none of is passed over
TEST(Inventory_AnotherAmmoIsSwitchedToAndItsRoundsGoBack, {
	Bench b( 0x1A70000C );
	auto& player = b.holder( "player", R"("takes": true)" );
	auto& standard = b.item( "standard", R"("count": 10, "stack": 99, "kind": "StdClip")" );
	auto& ap = b.item( "ap", R"("count": 4, "stack": 99, "kind": "APClip")" );
	auto& gun = b.make( "gun", R"("item": { "slot": 2, "kind": "pistol" }, "weapon": { "primary": { "kind": "hitscan", "damage": 4, "clip": 3, "ammo": "StdClip", "alternates": [ "HEClip", "APClip" ], "alternateDamage": [ 9, 6 ] }, "reload": 1, "deploy": 0 })", { "ItemBehavior", "WeaponBehavior" } );
	for ( auto* item : { &standard, &ap, &gun } ) limen::inventory::give( player, *item );
	auto& m = gun.getComponent<limen::WeaponBehavior::State>();
	EXPECT_EQ( limen::weapon::clip( gun ), 3 );
	EXPECT_TRUE( limen::weapon::switchAmmo( gun ) ); // (HE none: AP)
	EXPECT_EQ( limen::weapon::ammoKind( gun ), limen::stl::string( "APClip" ) );
	EXPECT_EQ( limen::inventory::count( player, "StdClip" ), (uint32_t) 13 );
	EXPECT_EQ( limen::weapon::clip( gun ), 0 );
	m.run.loaded = 1.0e-9; // (its reload's time is up)
	limen::WeaponBehavior::tick( gun );
	EXPECT_EQ( limen::weapon::clip( gun ), 3 );
	EXPECT_EQ( limen::inventory::count( player, "APClip" ), (uint32_t) 1 );
	EXPECT_TRUE( limen::weapon::switchAmmo( gun ) ); // (back to its own)
	EXPECT_EQ( limen::weapon::ammoKind( gun ), limen::stl::string( "StdClip" ) );
	EXPECT_EQ( limen::inventory::count( player, "APClip" ), (uint32_t) 4 );
})

// an NPC plays what the weapon in its hand has it play in place of its own activities (Source's acttables), its own where it has no clips of
// those; one whose attack has a `close` takes in hand the weapon that reaches least for one nearer, the one that reaches furthest for one further
// (System Shock 2's monkeys: a claw within 10 ft, a blast beyond)
TEST(Inventory_AnNpcPlaysAsItsWeaponHasItAndHoldsTheOneForHowFarItsEnemyIs, {
	Bench b( 0x1A70000B );
	auto& npc = b.holder( "npc", R"("takes": false)" );
	auto& blast = b.make( "blast", R"("item": { "slot": 2 }, "weapon": { "primary": { "kind": "hitscan", "range": 0, "rate": 1 }, "activities": { "attack": "shoot" }, "deploy": 0 })", { "ItemBehavior", "WeaponBehavior" } );
	auto& claw = b.make( "claw", R"("item": { "slot": 1 }, "weapon": { "primary": { "kind": "melee", "range": 2, "rate": 1 }, "activities": { "attack": "swing" }, "deploy": 0 })", { "ItemBehavior", "WeaponBehavior" } );
	limen::inventory::give( npc, blast );
	limen::inventory::give( npc, claw );
	EXPECT_TRUE( limen::inventory::held( npc ) == &blast );
	auto& m = npc.getComponent<limen::NpcBehavior::State>();
	m.activities = { { "attack", { "zz_attack" } }, { "swing", { "zz_swing" } } };
	// (its blast's "shoot": none of its clips, so its own)
	EXPECT_EQ( limen::npc::activityOf( npc, "attack" ), limen::stl::string( "attack" ) );
	EXPECT_EQ( limen::npc::clipFor( npc, "attack" ), limen::stl::string( "zz_attack" ) );
	limen::inventory::select( npc, limen::inventory::heldIndex( npc ) == 0 ? 1 : 0 );
	EXPECT_TRUE( limen::inventory::held( npc ) == &claw );
	EXPECT_EQ( limen::npc::activityOf( npc, "attack" ), limen::stl::string( "swing" ) );
	EXPECT_EQ( limen::npc::clipFor( npc, "attack" ), limen::stl::string( "zz_swing" ) );

	// its enemy in sight at 2 m: its claw; at 10 m its blast; back within its close and a half: its claw again
	limen::Object enemy;
	enemy.setUid();
	m.move.motor = "path";
	m.sight.cones.clear();
	m.run.enemy = enemy.uid();
	limen::NpcBehavior::Known known; known.uid = enemy.uid(); known.level = 3; known.visible = true; known.seen = 0.0;
	auto& attack = npc.getComponent<limen::AttackBehavior::State>();
	attack.close = 3.0f;
	const auto fight = [&]( float x ) {
		known.at = { x, 0, 0 };
		m.run.known = { known };
		const auto* shoot = limen::npc::taskOf( "attack:shoot" );
		if ( shoot ) ( *shoot )( npc, limen::npc::Task{ "attack:shoot" }, true, 0.0f );
		return limen::inventory::held( npc );
	};
	limen::inventory::select( npc, 0 );
	EXPECT_TRUE( fight( 2.0f ) == &claw );
	EXPECT_TRUE( fight( 10.0f ) == &blast );
	EXPECT_TRUE( fight( 3.2f ) == &blast ); // (from afar: not yet within it)
	EXPECT_TRUE( fight( 2.9f ) == &claw );
	EXPECT_TRUE( fight( 3.2f ) == &claw ); // (near: within its close and a half metre still)
	limen::npc::trigger( npc, false );
	m.run.known.clear(); m.run.enemy = 0;
})

// one that withdraws (attack.withdraw: System Shock 2's swarms) draws back a beat after it strikes, to a place so far from its enemy, then goes in
// again once it is there or its while is up
TEST(Inventory_AnNpcThatWithdrawsDrawsBackAfterItStrikes, {
	Bench b( 0x1A70000C );
	const double was = limen::time::simulation::current;
	limen::time::simulation::current = 500.0;
	auto& npc = b.holder( "npc", R"("takes": false)" );
	auto& sting = b.make( "sting", R"("item": { "slot": 1 }, "weapon": { "primary": { "kind": "melee", "range": 2, "rate": 1 }, "deploy": 0 })", { "ItemBehavior", "WeaponBehavior" } );
	limen::inventory::give( npc, sting );
	limen::Object enemy;
	enemy.setUid();
	auto& m = npc.getComponent<limen::NpcBehavior::State>();
	m.move.motor = "path";
	m.sight.cones.clear();
	m.run.enemy = enemy.uid();
	limen::NpcBehavior::Known known; known.uid = enemy.uid(); known.level = 3; known.visible = true; known.seen = 0.0; known.at = { 0.5f, 0, 0 };
	m.run.known = { known };
	auto& attack = npc.getComponent<limen::AttackBehavior::State>();
	attack.withdraw = 3.0f;
	const auto* shoot = limen::npc::taskOf( "attack:shoot" );
	EXPECT_TRUE( shoot != nullptr );
	if ( !shoot ) return;
	( *shoot )( npc, limen::npc::Task{ "attack:shoot" }, true, 0.0f );
	EXPECT_NEAR( attack.run.struck, 500.0, 1.0e-6 ); // (it struck)
	limen::time::simulation::current = 500.3;
	( *shoot )( npc, limen::npc::Task{ "attack:shoot" }, false, 0.3f );
	EXPECT_TRUE( attack.run.struck < 0.0 );
	EXPECT_GT( attack.run.withdrawn, 500.3 );
	EXPECT_NEAR( limen::vector::norm( pod::Vector3f{ attack.run.back.x - 0.5f, 0.0f, attack.run.back.z } ), 3.0f, 1.0e-4f );
	EXPECT_TRUE( limen::npc::going( npc ) == limen::npc::Going::GOING ); // (on its way back)
	limen::npc::trigger( npc, false );
	m.run.known.clear(); m.run.enemy = 0;
	limen::time::simulation::current = was;
})
