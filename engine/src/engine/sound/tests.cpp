// schema sounds by name and tags, `test Schemas`: resolution and the description round trip
#include <limen/engine/sound/sound.h>
#include <limen/engine/property/property.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/description/description.h>
#include <limen/engine/object/object.h>
#include <limen/utils/audio/audio.h>
#include <limen/utils/tests/tests.h>

#include <cmath>

namespace {
	// a graph's `sound.schemas`
	const char* SCHEMAS = R"({ "sound": { "schemas": [
		{ "name": "door_metal_open", "tags": [ [ "event", "statechange" ], [ "doortype", "metal" ], [ "openstate", "opening" ] ], "waves": [ "game://snd/a.wav" ], "volume": 0.5623, "radius": 25.2 },
		{ "name": "door_any_open", "tags": [ [ "event", "statechange" ], [ "doortype", "gen" ], [ "openstate", "opening" ] ], "waves": [ "game://snd/b.wav" ] },
		{ "name": "door_shut_b", "tags": [ [ "event", "statechange" ], [ "openstate", "closed|closing" ] ], "waves": [ "game://snd/d.wav" ] },
		{ "name": "door_shut_a", "tags": [ [ "event", "statechange" ], [ "openstate", "closed|closing" ] ], "waves": [ "game://snd/c.wav" ] },
		{ "name": "fire_pistol", "tags": [ [ "event", "shoot" ], [ "weapontype", "pistol" ], [ "weaponmode", "[0-1]" ] ], "waves": [ "game://snd/f.wav" ] },
		{ "name": "cardfail", "tags": [], "waves": [ "game://snd/e.wav" ], "once": true }
	] } })";
	std::shared_ptr<const limen::description::Description> schemas() { ext::json::Value keys; ext::json::decode( keys, limen::stl::string( SCHEMAS ) ); return limen::description::fromKeys( keys ); }
}

// by name in any case or best tag match, a generic value scores less, ties go by name; a file resolves to itself
TEST(Schemas_ASchemaIsFoundByNameOrByTheTagsItsQueryMatchesBest, {
	limen::Object mission, door;
	mission.setUid(); door.setUid();
	limen::graph::ownModel( mission ).imported = ::schemas(); // an instance root whose model holds them
	mission.addChild( door );
	limen::sound::Resolved found;
	EXPECT_TRUE( limen::sound::resolve( "tags:DoorType Metal, Event StateChange, OpenState Opening, OldOpenState Closed", &door, found ) );
	EXPECT_EQ( found.name, limen::stl::string( "door_metal_open" ) );
	EXPECT_NEAR( found.radius, 25.2f, 1.0e-4f );
	EXPECT_NEAR( found.volume.x, 0.5623f, 1.0e-5f );
	EXPECT_EQ( found.loop, 1 );
	EXPECT_TRUE( limen::sound::resolve( "tags:DoorType Wood, Event StateChange, OpenState Opening", &door, found ) );
	EXPECT_EQ( found.name, limen::stl::string( "door_any_open" ) ); // the generic one
	EXPECT_TRUE( limen::property::isUnset( found.radius ) ); // unset: the emitter's
	EXPECT_TRUE( limen::sound::resolve( "tags:Event StateChange, OpenState Closing", &door, found ) );
	EXPECT_EQ( found.name, limen::stl::string( "door_shut_a" ) ); // a tie: the first by name
	EXPECT_FALSE( limen::sound::resolve( "tags:Event Activate", &door, found ) );
	// an integer tag's range (Dark's WeaponMode [0-1]): a number in it
	EXPECT_TRUE( limen::sound::resolve( "tags:WeaponType Pistol, WeaponMode 1, Event Shoot", &door, found ) && found.name == "fire_pistol" );
	EXPECT_FALSE( limen::sound::resolve( "tags:WeaponType Pistol, WeaponMode 2, Event Shoot", &door, found ) );
	EXPECT_TRUE( limen::sound::resolve( "schema:cardfail", &door, found ) );
	EXPECT_EQ( found.waves.size(), (size_t) 1 );
	EXPECT_EQ( found.loop, 0 ); // plays once
	EXPECT_TRUE( limen::sound::resolve( "game://snd/x.wav", &door, found ) && found.waves[0] == "game://snd/x.wav" );
	EXPECT_FALSE( limen::sound::resolve( "schema:cardfail", nullptr, found ) ); // no graph above it
	mission.removeChild( door );
	mission.deleteComponent<limen::graph::Instance>(); // no resources of its own to release
})

// the description round-trips as bytes and as JSON
TEST(Schemas_AnExportRoundTripsThemAsBytesAndJson, {
	limen::sound::GraphSounds loaded, again, fromJson;
	const auto description = ::schemas();
	const auto& table = limen::sound::GraphSounds::properties();
	limen::description::load( { description.get() }, table, &loaded );
	EXPECT_EQ( loaded.schemas.size(), (size_t) 6 );
	const auto bytes = limen::description::fromStream( limen::description::toStream( *description ) );
	limen::description::load( { &bytes }, table, &again );
	const auto json = limen::description::fromJson( limen::description::toJson( *description ) );
	limen::description::load( { &json }, table, &fromJson );
	EXPECT_EQ( fromJson.schemas.size(), loaded.schemas.size() );
	EXPECT_EQ( again.schemas.size(), loaded.schemas.size() );
	for ( size_t i = 0; i < loaded.schemas.size() && i < again.schemas.size(); ++i ) {
		const auto& a = loaded.schemas[i];
		const auto& b = again.schemas[i];
		EXPECT_EQ( a.name, b.name );
		EXPECT_TRUE( a.tags == b.tags );
		EXPECT_TRUE( a.waves == b.waves );
		EXPECT_NEAR( a.volume, b.volume, 1.0e-6f );
		EXPECT_NEAR( a.radius, b.radius, 1.0e-6f );
		EXPECT_EQ( a.once, b.once );
	}
	EXPECT_EQ( loaded.schemas[0].tags.size(), (size_t) 3 );
	EXPECT_EQ( loaded.schemas[0].tags[1].first, limen::stl::string( "doortype" ) );
	EXPECT_EQ( loaded.schemas[0].tags[1].second, limen::stl::string( "metal" ) );
	EXPECT_EQ( loaded.schemas[5].name, limen::stl::string( "cardfail" ) );
})


// what plays a sound with no AudioEmitterBehavior (a model's clip's, a script's on any entity) plays it on its emitter all the same: an elevator's
// doors were silent
TEST(Sound_AnEntityWithNoEmitterBehaviorPlaysOnItsEmitter, {
	limen::Object root;
	root.setUid();
	auto& prop = root.createChild().as<limen::Object>();
	prop.setUid();
	const auto played = limen::sound::play( prop, "/sounds/ui/buttonclick.ogg" );
	EXPECT_FALSE( played.empty() );
	EXPECT_TRUE( prop.hasComponent<limen::AudioEmitter>() && !prop.getComponent<limen::AudioEmitter>().get().empty() );
	root.removeChild( prop );
})

// a voice on a channel is heard in the voices' mix and the next on it cuts it: Shock's mails and logs played over each other, at the effects' volume
TEST(Sound_AVoiceOnAChannelIsInItsMixAndTheNextCutsIt, {
	limen::Object root;
	root.setUid();
	auto& listener = root.createChild().as<limen::Object>();
	listener.setUid();
	limen::sound::Resolved first, second;
	first.waves = { "/sounds/ui/buttonclick.ogg" }; second.waves = { "/sounds/ui/deny.ogg" };
	first.channel = second.channel = "log";
	EXPECT_FALSE( limen::sound::play( listener, first, { .spatial = false, .mix = "voice" } ).empty() );
	const auto& pools = listener.getComponent<limen::AudioEmitter>().get();
	const limen::audio::Clip* before = pools.count( "channel:log" ) && !pools.at( "channel:log" ).empty() ? pools.at( "channel:log" ).front().clip : nullptr;
	const auto played = limen::sound::play( listener, second, { .spatial = false, .mix = "voice" } );
	EXPECT_FALSE( played.empty() );
	EXPECT_EQ( pools.size(), (size_t) 1 );
	const auto found = pools.find( "channel:log" );
	EXPECT_TRUE( found != pools.end() && found->second.size() == 1 );
	if ( found != pools.end() && found->second.size() == 1 ) {
		const auto& source = found->second.front();
		EXPECT_EQ( source.level.mix, limen::stl::string( "voice" ) );
		EXPECT_TRUE( before && source.clip && source.clip != before ); // (the second's clip in its place: a muted run loads no file names)
	}
	limen::sound::Resolved said;
	said.waves = { "/sounds/ui/ding.ogg" }; said.mix = "voice";
	const auto line = limen::sound::play( listener, said );
	const auto heard = pools.find( line );
	EXPECT_TRUE( heard != pools.end() && !heard->second.empty() && heard->second.front().level.mix == "voice" ); // (a script's CHAN_VOICE)
	root.removeChild( listener );
})
