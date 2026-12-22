// a sound emitter's settings from its file (`test Audio`)
#include "behavior.h"
#include <uf/utils/tests/tests.h>
#include <uf/engine/property/property.h>
#include <uf/engine/description/description.h>
#include <uf/engine/object/object.h>

namespace {
	uf::Serializer parsed( const char* text ) { uf::Serializer json; json.deserialize( uf::stl::string( text ) ); return json; }
}

// an emitter's audio defaults, NaN or auto when unset, and music tracks with intros, a fade true, a number or [ in, out ], read and saved back the same
TEST(Audio_AnEmittersSoundsAndMusicAreReadAndWrittenBackTheSame, {
	uf::Object self;
	ext::AudioEmitterBehavior::Metadata metadata;
	auto json = ::parsed( R"({ "audio": { "spatial": false, "loop": false, "volume": "sfx", "rolloffFactor": 2, "epsilon": 0.5 },
		"bgm": { "load": "/b.ogg", "tracks": { "/a.ogg": { "intro": "/a_intro.ogg", "epsilon": 0.25, "fade": true }, "/b.ogg": { "fade": 3 }, "/c.ogg": { "fade": [ 1, 2 ] }, "/d.ogg": {} } } })" );
	uf::description::read( json, metadata );
	ext::AudioEmitterBehavior::loaded( metadata );
	const auto& audio = metadata.audio;
	EXPECT_EQ( audio.volume.mix, uf::stl::string( "sfx" ) );
	EXPECT_TRUE( audio.spatial == uf::property::Toggle::OFF && audio.loop == uf::property::Toggle::OFF );
	EXPECT_TRUE( uf::property::isUnset( audio.pitch ) && uf::property::isUnset( audio.maxDistance ) );
	EXPECT_NEAR( audio.rolloffFactor, 2.0f, 1.0e-6f );
	EXPECT_NEAR( audio.gain, 1.0f, 1.0e-6f ); EXPECT_NEAR( audio.epsilon, 0.5f, 1.0e-6f ); EXPECT_FALSE( audio.unique );

	EXPECT_EQ( metadata.tracks.size(), size_t( 5 ) ); // with the intro's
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
	ext::AudioEmitterBehavior::loaded( again );
	EXPECT_EQ( again.tracks.size(), size_t( 5 ) ); // a round trip adds none
	for ( const auto& property : ext::AudioEmitterBehavior::Metadata::properties().properties ) EXPECT_TRUE( property.codec->equal( property.in( &metadata ), property.in( &again ) ) );
})

#if UF_USE_LUA
#include <uf/ext/lua/lua.h>

// a script's sound:Emit table becomes the Emit its hook takes, field by field through Emit's property table; fields it leaves out stay unset,
// keys that are none of its properties are ignored (`test SoundEmit`)
TEST(SoundEmit_AScriptsTableIsTheStructItsHookTakes, {
	uf::Object entity;
	entity.setUid();
	ext::AudioEmitterBehavior::Emit heard;
	int structs = 0;
	entity.addHook( "sound:Emit.%UID%", [&]( ext::AudioEmitterBehavior::Emit& emit ) { heard = emit; ++structs; } );
	uf::stl::string which;
	entity.addHook( "sound:Stop.%UID%", [&]( ext::AudioEmitterBehavior::Stop& stop ) { which = stop.filename; } );
	ext::lua::state["zzEmitter"] = &entity;
	const auto run = []( const char* code ) { return ext::lua::state.safe_script( code, sol::script_pass_on_error ).valid(); };
	EXPECT_TRUE( run( "zzEmitter:callHook( 'sound:Emit.%UID%', { filename = 'ui/x.ogg', volume = 'sfx', pitch = 1.5, loop = false, [ 'wants loop' ] = true, unknown = 3 } )" ) );
	EXPECT_EQ( structs, 1 );
	EXPECT_EQ( heard.filename, uf::stl::string( "ui/x.ogg" ) );
	EXPECT_EQ( heard.volume.mix, uf::stl::string( "sfx" ) );
	EXPECT_TRUE( uf::property::isUnset( heard.volume.value ) );
	EXPECT_FLOAT_EQ( heard.pitch, 1.5f );
	EXPECT_EQ( (int) heard.loop, 0 );
	EXPECT_EQ( (int) heard.wantsLoop, 1 );
	EXPECT_EQ( (int) heard.spatial, -1 );
	EXPECT_TRUE( uf::property::isUnset( heard.gain ) );
	EXPECT_TRUE( run( "zzEmitter:callHook( 'sound:Emit.%UID%', { volume = 0.25 } )" ) );
	EXPECT_FLOAT_EQ( heard.volume.value, 0.25f );
	EXPECT_TRUE( heard.volume.mix.empty() );
	// a stop is a struct too
	EXPECT_TRUE( run( "zzEmitter:callHook( 'sound:Stop.%UID%', { filename = 'ui/x.ogg' } )" ) );
	EXPECT_EQ( which, uf::stl::string( "ui/x.ogg" ) );
	ext::lua::state["zzEmitter"] = sol::lua_nil;
})
#endif
