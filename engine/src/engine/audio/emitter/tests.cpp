// a sound emitter's settings from its file (`test Audio`)
#include "behavior.h"
#include <limen/utils/tests/tests.h>
#include <limen/engine/property/property.h>
#include <limen/engine/description/description.h>
#include <limen/engine/object/object.h>

namespace {
	ext::json::Value parsed( const char* text ) { ext::json::Value json; ext::json::decode( json, limen::stl::string( text ) ); return json; }
}

// an emitter's audio defaults, NaN or auto when unset, and music tracks with intros, a fade true, a number or [ in, out ], read and saved back the same
TEST(Audio_AnEmittersSoundsAndMusicAreReadAndWrittenBackTheSame, {
	limen::Object self;
	limen::AudioEmitterBehavior::State metadata;
	auto json = ::parsed( R"({ "audio": { "spatial": false, "loop": false, "volume": "sfx", "rolloffFactor": 2, "epsilon": 0.5 },
		"bgm": { "load": "/b.ogg", "tracks": { "/a.ogg": { "intro": "/a_intro.ogg", "epsilon": 0.25, "fade": true }, "/b.ogg": { "fade": 3 }, "/c.ogg": { "fade": [ 1, 2 ] }, "/d.ogg": {} } } })" );
	limen::description::read( json, metadata );
	limen::AudioEmitterBehavior::loaded( metadata );
	const auto& audio = metadata.audio;
	EXPECT_EQ( audio.volume.mix, limen::stl::string( "sfx" ) );
	EXPECT_TRUE( audio.spatial == limen::property::Toggle::OFF && audio.loop == limen::property::Toggle::OFF );
	EXPECT_TRUE( limen::property::isUnset( audio.pitch ) && limen::property::isUnset( audio.maxDistance ) );
	EXPECT_NEAR( audio.rolloffFactor, 2.0f, 1.0e-6f );
	EXPECT_NEAR( audio.gain, 1.0f, 1.0e-6f ); EXPECT_NEAR( audio.epsilon, 0.5f, 1.0e-6f ); EXPECT_FALSE( audio.unique );

	EXPECT_EQ( metadata.tracks.size(), size_t( 5 ) ); // with the intro's
	EXPECT_EQ( metadata.tracks["/a_intro.ogg"].filename, limen::stl::string( "/a.ogg" ) );
	EXPECT_NEAR( metadata.tracks["/a.ogg"].fade.x, 0.25f, 1.0e-6f ); EXPECT_NEAR( metadata.tracks["/a.ogg"].fade.y, 0.25f, 1.0e-6f );
	EXPECT_NEAR( metadata.tracks["/b.ogg"].fade.y, 3.0f, 1.0e-6f );
	EXPECT_NEAR( metadata.tracks["/c.ogg"].fade.x, 1.0f, 1.0e-6f ); EXPECT_NEAR( metadata.tracks["/c.ogg"].fade.y, 2.0f, 1.0e-6f );
	EXPECT_NEAR( metadata.tracks["/d.ogg"].epsilon, 0.0001f, 1.0e-7f );
	EXPECT_EQ( metadata.current, limen::stl::string( "/b.ogg" ) );

	ext::json::Value saved;
	limen::property::save( metadata, saved, true );
	EXPECT_EQ( saved["bgm"]["tracks"].size(), size_t( 4 ) );
	EXPECT_EQ( saved["bgm"]["load"].as<limen::stl::string>( "" ), limen::stl::string( "/b.ogg" ) );
	EXPECT_EQ( saved["audio"]["volume"].as<limen::stl::string>( "" ), limen::stl::string( "sfx" ) );
	limen::AudioEmitterBehavior::State again;
	limen::description::read( saved, again );
	limen::AudioEmitterBehavior::loaded( again );
	EXPECT_EQ( again.tracks.size(), size_t( 5 ) ); // a round trip adds none
	for ( const auto& property : limen::AudioEmitterBehavior::State::properties().properties ) EXPECT_TRUE( property.codec->equal( property.in( &metadata ), property.in( &again ) ) );
})

#if LIMEN_USE_LUA
#include <limen/ext/lua/lua.h>

// a script's sound:Emit table becomes the Emit its hook takes, field by field through Emit's property table; fields it leaves out stay unset,
// keys that are none of its properties are ignored (`test SoundEmit`)
TEST(SoundEmit_AScriptsTableIsTheStructItsHookTakes, {
	limen::Object entity;
	entity.setUid();
	limen::AudioEmitterBehavior::Emit heard;
	int structs = 0;
	entity.addHook( "sound:Emit.%UID%", [&]( limen::AudioEmitterBehavior::Emit& emit ) { heard = emit; ++structs; } );
	limen::stl::string which;
	entity.addHook( "sound:Stop.%UID%", [&]( limen::AudioEmitterBehavior::Stop& stop ) { which = stop.filename; } );
	ext::lua::state["zzEmitter"] = &entity;
	const auto run = []( const char* code ) { return ext::lua::state.safe_script( code, sol::script_pass_on_error ).valid(); };
	EXPECT_TRUE( run( "zzEmitter:callHook( 'sound:Emit.%UID%', { filename = 'ui/x.ogg', volume = 'sfx', pitch = 1.5, loop = false, [ 'wants loop' ] = true, unknown = 3 } )" ) );
	EXPECT_EQ( structs, 1 );
	EXPECT_EQ( heard.filename, limen::stl::string( "ui/x.ogg" ) );
	EXPECT_EQ( heard.volume.mix, limen::stl::string( "sfx" ) );
	EXPECT_TRUE( limen::property::isUnset( heard.volume.value ) );
	EXPECT_FLOAT_EQ( heard.pitch, 1.5f );
	EXPECT_EQ( (int) heard.loop, 0 );
	EXPECT_EQ( (int) heard.wantsLoop, 1 );
	EXPECT_EQ( (int) heard.spatial, -1 );
	EXPECT_TRUE( limen::property::isUnset( heard.gain ) );
	EXPECT_TRUE( run( "zzEmitter:callHook( 'sound:Emit.%UID%', { volume = 0.25 } )" ) );
	EXPECT_FLOAT_EQ( heard.volume.value, 0.25f );
	EXPECT_TRUE( heard.volume.mix.empty() );
	// a stop is a struct too
	EXPECT_TRUE( run( "zzEmitter:callHook( 'sound:Stop.%UID%', { filename = 'ui/x.ogg' } )" ) );
	EXPECT_EQ( which, limen::stl::string( "ui/x.ogg" ) );
	ext::lua::state["zzEmitter"] = sol::lua_nil;
})
#endif

// music whose tracks set nothing ({}), as the start menu's: each track is still read (a block of only empty objects was passed over whole), and the
// start menu's own file has its track
TEST(Audio_TracksThatSetNothingAreStillRead, {
	for ( const char* text : { R"({"bgm":{"tracks":{"/a.ogg":{}}}})", R"({"bgm":{"tracks":{"/a.ogg":{},"/b.ogg":{}}}})" } ) {
		limen::AudioEmitterBehavior::State metadata;
		EXPECT_EQ( limen::description::read( ::parsed( text ), metadata ), size_t( 1 ) );
		limen::AudioEmitterBehavior::loaded( metadata );
		EXPECT_EQ( metadata.tracks.size(), metadata.bgm.tracks.size() );
		EXPECT_TRUE( !metadata.bgm.tracks.empty() );
	}
	ext::json::Value file;
	EXPECT_TRUE( ext::json::read( "scene://startmenu/scene.json", file ) );
	limen::AudioEmitterBehavior::State menu;
	limen::description::read( file["metadata"], menu );
	EXPECT_EQ( menu.bgm.tracks.count( "/ui/bgm.wav" ), size_t( 1 ) );
})

// a source keeps the mix it is heard in and its share of it, so it is heard at that mix's volume again when the volume changes; a number of its own is
// no mix's (`test SoundLevel`)
TEST(SoundLevel_ASourceKeepsItsMixAndItsShareOfIt, {
	limen::audio::Source source;
	limen::audio::level( source, "sfx", 0.3f );
	EXPECT_EQ( source.level.mix, limen::stl::string( "sfx" ) );
	EXPECT_FLOAT_EQ( source.level.share, 0.3f );
	limen::audio::Source moved( std::move( source ) );
	EXPECT_EQ( moved.level.mix, limen::stl::string( "sfx" ) ); // (with it as an emitter's list grows)
	limen::audio::level( moved, "", 0.5f );
	EXPECT_TRUE( moved.level.mix.empty() );
	EXPECT_FLOAT_EQ( limen::audio::volumeOf( "" ), 1.0f );
})
