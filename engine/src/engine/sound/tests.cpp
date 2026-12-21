// schema sounds by name and tags (`test Schemas`): resolved by uf::sound, kept through an export's description
#include <uf/engine/sound/sound.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/description/description.h>
#include <uf/engine/object/object.h>
#include <uf/utils/tests/tests.h>

#include <cmath>

namespace {
	// a graph's `sound.schemas`
	const char* SCHEMAS = R"({ "sound": { "schemas": [
		{ "name": "door_metal_open", "tags": [ [ "event", "statechange" ], [ "doortype", "metal" ], [ "openstate", "opening" ] ], "waves": [ "game://snd/a.wav" ], "volume": 0.5623, "radius": 25.2 },
		{ "name": "door_any_open", "tags": [ [ "event", "statechange" ], [ "doortype", "gen" ], [ "openstate", "opening" ] ], "waves": [ "game://snd/b.wav" ] },
		{ "name": "door_shut_b", "tags": [ [ "event", "statechange" ], [ "openstate", "closed|closing" ] ], "waves": [ "game://snd/d.wav" ] },
		{ "name": "door_shut_a", "tags": [ [ "event", "statechange" ], [ "openstate", "closed|closing" ] ], "waves": [ "game://snd/c.wav" ] },
		{ "name": "cardfail", "tags": [], "waves": [ "game://snd/e.wav" ], "once": true }
	] } })";
	std::shared_ptr<const uf::description::Description> schemas() { ext::json::Value keys; ext::json::decode( keys, uf::stl::string( SCHEMAS ) ); return uf::description::fromKeys( keys ); }
}

// by name (any case), by the tags its query says best (a generic value worth less, a tie the first by name), how loud, how far, once; a file is itself
TEST(Schemas_ASchemaIsFoundByNameOrByTheTagsItsQueryMatchesBest, {
	uf::Object mission, door;
	mission.setUid(); door.setUid();
	uf::graph::ownModel( mission ).imported = ::schemas(); // (the root of an instance whose model says them)
	mission.addChild( door );
	uf::sound::Resolved found;
	EXPECT_TRUE( uf::sound::resolve( "tags:DoorType Metal, Event StateChange, OpenState Opening, OldOpenState Closed", &door, found ) );
	EXPECT_EQ( found.name, uf::stl::string( "door_metal_open" ) );
	EXPECT_NEAR( found.radius, 25.2f, 1.0e-4f );
	EXPECT_NEAR( found.volume.x, 0.5623f, 1.0e-5f );
	EXPECT_EQ( found.loop, 1 );
	EXPECT_TRUE( uf::sound::resolve( "tags:DoorType Wood, Event StateChange, OpenState Opening", &door, found ) );
	EXPECT_EQ( found.name, uf::stl::string( "door_any_open" ) ); // (the generic one)
	EXPECT_TRUE( std::isnan( found.radius ) ); // (none said: its emitter's)
	EXPECT_TRUE( uf::sound::resolve( "tags:Event StateChange, OpenState Closing", &door, found ) );
	EXPECT_EQ( found.name, uf::stl::string( "door_shut_a" ) ); // (a tie: the first by name)
	EXPECT_FALSE( uf::sound::resolve( "tags:Event Activate", &door, found ) );
	EXPECT_TRUE( uf::sound::resolve( "schema:cardfail", &door, found ) );
	EXPECT_EQ( found.waves.size(), (size_t) 1 );
	EXPECT_EQ( found.loop, 0 ); // (it plays once)
	EXPECT_TRUE( uf::sound::resolve( "game://snd/x.wav", &door, found ) && found.waves[0] == "game://snd/x.wav" ); // (a file is itself)
	EXPECT_FALSE( uf::sound::resolve( "schema:cardfail", nullptr, found ) ); // (no graph over it: none)
	mission.removeChild( door );
	mission.deleteComponent<uf::graph::Instance>(); // (no storage of its own to let go of)
})

// the description round-trips as bytes and as JSON
TEST(Schemas_AnExportKeepsThemAsTheyWereSaid, {
	uf::sound::GraphSounds made, again, fromJson;
	const auto said = ::schemas();
	const auto& table = uf::sound::GraphSounds::properties();
	uf::description::load( { said.get() }, table, &made );
	EXPECT_EQ( made.schemas.size(), (size_t) 5 );
	const auto bytes = uf::description::fromStream( uf::description::toStream( *said ) );
	uf::description::load( { &bytes }, table, &again );
	const auto json = uf::description::fromJson( uf::description::toJson( *said ) );
	uf::description::load( { &json }, table, &fromJson );
	EXPECT_EQ( fromJson.schemas.size(), made.schemas.size() );
	EXPECT_EQ( again.schemas.size(), made.schemas.size() );
	for ( size_t i = 0; i < made.schemas.size() && i < again.schemas.size(); ++i ) {
		const auto& a = made.schemas[i];
		const auto& b = again.schemas[i];
		EXPECT_EQ( a.name, b.name );
		EXPECT_TRUE( a.tags == b.tags );
		EXPECT_TRUE( a.waves == b.waves );
		EXPECT_NEAR( a.volume, b.volume, 1.0e-6f );
		EXPECT_NEAR( a.radius, b.radius, 1.0e-6f );
		EXPECT_EQ( a.once, b.once );
	}
	EXPECT_EQ( made.schemas[0].tags.size(), (size_t) 3 );
	EXPECT_EQ( made.schemas[0].tags[1].first, uf::stl::string( "doortype" ) );
	EXPECT_EQ( made.schemas[0].tags[1].second, uf::stl::string( "metal" ) );
	EXPECT_EQ( made.schemas[4].name, uf::stl::string( "cardfail" ) );
})

