// `test Inventory`: items given, stacked, taken in hand, let out; a chest's given to who uses it; what one starts with found by name, falling where it dies
#include "behavior.h"
#include "../volume/behavior.h"
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/damage/damage.h>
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
			}
			return e;
		}
		limen::Object& item( const char* name, const limen::stl::string& settings ) { return make( name, FMT_FORMAT( R"("item": {{ {} }})", settings ), { "ItemBehavior" } ); }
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
