// sounds by name and by tags, as a graph's importer made them (`test Schemas`): found as uf::sound resolves them, kept the same through an export's
// description
#include <uf/engine/sound/sound.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/object/object.h>
#include <uf/utils/tests/tests.h>

#include <cmath>

namespace {
	// as an export's description says them
	const char* SCHEMAS = R"({ "schemas": [
		{ "name": "door_metal_open", "tags": [ [ "event", "statechange" ], [ "doortype", "metal" ], [ "openstate", "opening" ] ], "waves": [ "game://snd/a.wav" ], "volume": 0.5623, "radius": 25.2 },
		{ "name": "door_any_open", "tags": [ [ "event", "statechange" ], [ "doortype", "gen" ], [ "openstate", "opening" ] ], "waves": [ "game://snd/b.wav" ] },
		{ "name": "door_shut_b", "tags": [ [ "event", "statechange" ], [ "openstate", "closed|closing" ] ], "waves": [ "game://snd/d.wav" ] },
		{ "name": "door_shut_a", "tags": [ [ "event", "statechange" ], [ "openstate", "closed|closing" ] ], "waves": [ "game://snd/c.wav" ] },
		{ "name": "cardfail", "tags": [], "waves": [ "game://snd/e.wav" ], "once": true }
	] })";
}

// by name (any case), by the tags its query says best (a generic value worth less, a tie the first by name), how loud, how far, once; a file is itself
TEST(Schemas_ASchemaIsFoundByNameOrByTheTagsItsQueryMatchesBest, {
	uf::Object mission, door;
	mission.setUid(); door.setUid();
	auto& graph = mission.getComponent<pod::Graph>();
	ext::json::Value description; ext::json::decode( description, uf::stl::string( SCHEMAS ) );
	uf::property::load( pod::Graph::Made::properties(), &graph.made, description );
	EXPECT_EQ( graph.made.schemas.size(), (size_t) 5 );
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
	mission.deleteComponent<pod::Graph>(); // (no storage of its own to let go of)
})

// what an export says of them is what was made: written into its description and read back the same
TEST(Schemas_AnExportKeepsThemAsTheyWereMade, {
	pod::Graph::Made made, again;
	ext::json::Value description; ext::json::decode( description, uf::stl::string( SCHEMAS ) );
	const auto& table = pod::Graph::Made::properties();
	uf::property::load( table, &made, description );
	ext::json::Value written;
	uf::property::save( table, &made, written );
	uf::property::load( table, &again, written );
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

