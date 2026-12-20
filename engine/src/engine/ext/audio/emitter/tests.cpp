// What a sound emitter is told by its file (`test Audio`)
#include "behavior.h"
#include <uf/utils/tests/tests.h>
#include <uf/engine/property/property.h>
#include <uf/engine/description/description.h>
#include <uf/engine/object/object.h>

namespace {
	uf::Serializer parsed( const char* text ) { uf::Serializer json; json.deserialize( uf::stl::string( text ) ); return json; }
}

// an emitter's audio defaults (unset: NaN / auto) and music tracks (fade: true, a number or [ in, out ]; intros) read and saved back the same
TEST(Audio_AnEmittersSoundsAndMusicAreReadAndWrittenBackAsTheyWereSaid, {
	uf::Object self;
	ext::AudioEmitterBehavior::Metadata metadata;
	auto json = ::parsed( R"({ "audio": { "spatial": false, "loop": false, "volume": "sfx", "rolloffFactor": 2, "epsilon": 0.5 },
		"bgm": { "load": "/b.ogg", "tracks": { "/a.ogg": { "intro": "/a_intro.ogg", "epsilon": 0.25, "fade": true }, "/b.ogg": { "fade": 3 }, "/c.ogg": { "fade": [ 1, 2 ] }, "/d.ogg": {} } } })" );
	uf::description::read( json, metadata );
	metadata.loaded();
	const auto& audio = metadata.audio;
	EXPECT_EQ( audio.volume.mix, uf::stl::string( "sfx" ) );
	EXPECT_TRUE( audio.spatial == uf::property::Toggle::OFF && audio.loop == uf::property::Toggle::OFF );
	EXPECT_TRUE( uf::property::isUnset( audio.pitch ) && uf::property::isUnset( audio.maxDistance ) );
	EXPECT_NEAR( audio.rolloffFactor, 2.0f, 1.0e-6f );
	EXPECT_NEAR( audio.gain, 1.0f, 1.0e-6f ); EXPECT_NEAR( audio.epsilon, 0.5f, 1.0e-6f ); EXPECT_FALSE( audio.unique );

	EXPECT_EQ( metadata.tracks.size(), size_t( 5 ) ); // (and the intro's)
	EXPECT_EQ( metadata.tracks["/a_intro.ogg"].filename, uf::stl::string( "/a.ogg" ) );
	EXPECT_NEAR( metadata.tracks["/a.ogg"].fade.x, 0.25f, 1.0e-6f ); EXPECT_NEAR( metadata.tracks["/a.ogg"].fade.y, 0.25f, 1.0e-6f );
	EXPECT_NEAR( metadata.tracks["/b.ogg"].fade.y, 3.0f, 1.0e-6f );
	EXPECT_NEAR( metadata.tracks["/c.ogg"].fade.x, 1.0f, 1.0e-6f ); EXPECT_NEAR( metadata.tracks["/c.ogg"].fade.y, 2.0f, 1.0e-6f );
	EXPECT_NEAR( metadata.tracks["/d.ogg"].epsilon, 0.0001f, 1.0e-7f );
	EXPECT_EQ( metadata.current, uf::stl::string( "/b.ogg" ) );

	uf::Serializer saved;
	uf::property::save( metadata, saved, true );
	EXPECT_EQ( saved["bgm"]["tracks"].size(), size_t( 4 ) );
	EXPECT_EQ( saved["bgm"]["load"].as<uf::stl::string>( "" ), uf::stl::string( "/b.ogg" ) );
	EXPECT_EQ( saved["audio"]["volume"].as<uf::stl::string>( "" ), uf::stl::string( "sfx" ) );
	ext::AudioEmitterBehavior::Metadata again;
	uf::description::read( saved, again );
	again.loaded();
	EXPECT_EQ( again.tracks.size(), size_t( 5 ) ); // (a round trip adds none)
	for ( const auto& property : ext::AudioEmitterBehavior::Metadata::properties().properties ) EXPECT_TRUE( property.codec->equal( property.in( &metadata ), property.in( &again ) ) );
})

#if UF_USE_LUA
#include <uf/ext/lua/payload.h>

// a script's sound:Emit table is an Emit (its properties read a field at a time, no JSON made of it), given to the hook's typed handler, not its JSON one;
// what it does not say is not said (`test SoundEmit`)
TEST(SoundEmit_AScriptsTableIsAStructNotJSON, {
	const auto* typed = ext::lua::payloadOf( "sound:Emit.%UID%" );
	EXPECT_TRUE( typed != nullptr );
	if ( !typed ) return;
	sol::table table = ext::lua::state.create_table();
	table["filename"] = "ui/x.ogg";
	table["volume"] = "sfx";
	table["pitch"] = 1.5;
	table["loop"] = false;
	table["wants loop"] = true;
	table["unknown"] = 3; // (none of its: left out)
	uf::Object entity;
	entity.setUid();
	ext::AudioEmitterBehavior::Emit heard;
	int structs = 0, documents = 0;
	entity.addHook( "sound:Emit.%UID%", [&]( ext::AudioEmitterBehavior::Emit& emit ) { heard = emit; ++structs; } );
	entity.addHook( "sound:Emit.%UID%", [&]( ext::json::Value& ) { ++documents; } );
	typed->call( entity, "sound:Emit.%UID%", table );
	EXPECT_EQ( structs, 1 );
	EXPECT_EQ( documents, 0 );
	EXPECT_EQ( heard.filename, uf::stl::string( "ui/x.ogg" ) );
	EXPECT_EQ( heard.volume.mix, uf::stl::string( "sfx" ) );
	EXPECT_TRUE( uf::property::isUnset( heard.volume.value ) );
	EXPECT_FLOAT_EQ( heard.pitch, 1.5f );
	EXPECT_EQ( (int) heard.loop, 0 );
	EXPECT_EQ( (int) heard.wantsLoop, 1 );
	EXPECT_EQ( (int) heard.spatial, -1 );
	EXPECT_TRUE( uf::property::isUnset( heard.gain ) );
	table["volume"] = 0.25;
	typed->call( entity, "sound:Emit.%UID%", table );
	EXPECT_FLOAT_EQ( heard.volume.value, 0.25f );
	EXPECT_TRUE( heard.volume.mix.empty() );
	EXPECT_TRUE( ext::lua::payloadOf( "sound:Stop.%UID%" ) == nullptr );
})
#endif
