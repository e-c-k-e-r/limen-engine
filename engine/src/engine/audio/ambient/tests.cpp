// ambient sounds on a test clock (`test AmbientSound`): what they play and how, on input, at scene start, and from a record
#include "behavior.h"
#include <limen/engine/description/description.h>
#include "../emitter/behavior.h"
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/engine/record/entity.h>
#include <limen/utils/serialize/serializer.h>
#include <limen/utils/tests/tests.h>
#include <limen/utils/io/fmt.h>

#include <cmath>
#include <memory>

namespace {
	ext::json::Value json( const limen::stl::string& text ) { ext::json::Value v; ext::json::decode( v, text ); return v; }

	struct Bench {
		size_t key;
		double clock = 100.0;
		limen::io::State* state;
		limen::stl::vector<std::unique_ptr<limen::Object>> entities;
		limen::stl::vector<limen::AudioEmitterBehavior::Emit> emitted; // what its emitter was asked to play
		limen::stl::vector<limen::stl::string> stopped;

		explicit Bench( size_t key ) : key( key ), state( limen::io::stateOf( key ) ) { state->clock = &clock; }
		~Bench() { for ( auto& e : entities ) limen::io::detach( *e ); entities.clear(); limen::io::forget( key ); }
		limen::Object& make( const char* name, const limen::stl::string& description ) {
			auto& e = *entities.emplace_back( std::make_unique<limen::Object>() );
			e.setUid();
			e.setName( name );
			limen::description::describe( e, json( description ) );
			e.getComponent<limen::io::Links>().scope = limen::io::scopeOf( "test://ambient" );
			limen::io::attach( e, key );
			e.addHook( "sound:Emit.%UID%", [this]( limen::AudioEmitterBehavior::Emit& emit ) { emitted.emplace_back( emit ); } );
			e.addHook( "sound:Stop.%UID%", [this]( limen::AudioEmitterBehavior::Stop& stop ) { stopped.emplace_back( stop.filename ); } );
			limen::instantiator::attach( "AmbientSoundBehavior", e );
			limen::AmbientSoundBehavior::initialize( e );
			return e;
		}
		void send( limen::Object& e, const char* input, const limen::io::Parameter& parameter = {} ) {
			limen::io::Message m; m.input = input; m.parameter = parameter;
			limen::io::input( e, m );
			limen::io::tick( *state );
		}
		void run( double seconds, double dt = 0.05 ) { for ( double end = clock + seconds - 1.0e-6; clock < end; ) { clock += dt; limen::io::tick( *state ); } }
	};
	limen::AmbientSoundBehavior::State& ambient( limen::Object& e ) { return e.getComponent<limen::AmbientSoundBehavior::State>(); }
}

// a loop plays at scene start, not before, spatial, at its volume and pitch, heard to its radius; Stop stops it, Play twice plays once
TEST(AmbientSound_ALoopPlaysAtItsStartAndStopsWhenTold, {
	Bench b( 0x41530001 );
	auto& a = b.make( "a", R"({ "ambientSound": { "sound": "/sounds/hum.ogg", "loop": "yes", "volume": 0.5, "pitch": 1.5, "radius": 12 } })" );
	EXPECT_TRUE( b.emitted.empty() );
	limen::io::tick( *b.state ); // scene start
	EXPECT_EQ( b.emitted.size(), (size_t) 1 );
	const auto& emit = b.emitted.back();
	EXPECT_TRUE( emit.filename.ends_with( "hum.ogg" ) ); // resolved under snd://
	EXPECT_EQ( emit.loop, 1 );
	EXPECT_EQ( emit.spatial, 1 );
	EXPECT_NEAR( emit.gain, 0.5f, 1.0e-6f );
	EXPECT_NEAR( emit.pitch, 1.5f, 1.0e-6f );
	EXPECT_NEAR( emit.maxDistance, 12.0f, 1.0e-6f );
	EXPECT_TRUE( ambient( a ).run.on );
	b.send( a, "PlaySound" );
	EXPECT_EQ( b.emitted.size(), (size_t) 1 ); // already playing
	b.send( a, "StopSound" );
	EXPECT_FALSE( ambient( a ).run.on );
	EXPECT_EQ( b.stopped.size(), (size_t) 1 );
	EXPECT_TRUE( ambient( a ).run.file.empty() );
	b.send( a, "ToggleSound" );
	EXPECT_TRUE( ambient( a ).run.on );
	EXPECT_EQ( b.emitted.size(), (size_t) 2 );
})

// a one-shot, Source's flag 32, plays once per input, not at start; one off at first waits for an input
TEST(AmbientSound_AOneShotPlaysEachTimeItIsTold, {
	Bench b( 0x41530002 );
	auto& a = b.make( "a", R"({ "ambientSound": { "sound": "/sounds/click.ogg", "loop": "no", "on": false, "spatial": false } })" );
	limen::io::tick( *b.state );
	EXPECT_TRUE( b.emitted.empty() );
	b.send( a, "PlaySound" );
	b.send( a, "PlaySound" );
	EXPECT_EQ( b.emitted.size(), (size_t) 2 );
	EXPECT_EQ( b.emitted.back().loop, 0 );
	EXPECT_EQ( b.emitted.back().spatial, 0 );
	EXPECT_FALSE( ambient( a ).run.on ); // a one-shot has no on state
	b.send( a, "ToggleSound" );
	EXPECT_EQ( b.emitted.size(), (size_t) 3 );
	// loop auto: asks to loop where the file does
	auto& file = b.make( "file", R"({ "ambientSound": { "sound": "/sounds/fire.wav" } })" );
	limen::io::tick( *b.state );
	EXPECT_EQ( b.emitted.back().wantsLoop, 1 );
	EXPECT_EQ( b.emitted.back().loop, -1 );
	EXPECT_TRUE( ambient( file ).run.on );
})

// Volume and Pitch, in their units, change what plays; a fade in rises from silence in tenth-second steps; a fade out stops it
TEST(AmbientSound_VolumePitchAndFades, {
	Bench b( 0x41530003 );
	auto& a = b.make( "a", R"({ "ambientSound": { "sound": "/sounds/hum.ogg", "loop": "yes", "volumeUnits": 0.1, "pitchUnits": 0.01 } })" );
	limen::io::tick( *b.state );
	b.send( a, "Volume", limen::io::Parameter( "5" ) );
	b.send( a, "Pitch", limen::io::Parameter( "150" ) );
	EXPECT_NEAR( ambient( a ).run.volume, 0.5f, 1.0e-6f );
	EXPECT_NEAR( ambient( a ).run.pitch, 1.5f, 1.0e-6f );
	b.send( a, "FadeIn", limen::io::Parameter( "1" ) );
	EXPECT_NEAR( ambient( a ).run.gain, 0.0f, 1.0e-6f );
	b.run( 0.5 );
	EXPECT_GT( ambient( a ).run.gain, 0.3f );
	EXPECT_LT( ambient( a ).run.gain, 0.7f );
	b.run( 0.7 );
	EXPECT_NEAR( ambient( a ).run.gain, 1.0f, 1.0e-6f );
	const size_t stops = b.stopped.size();
	b.send( a, "FadeOut", limen::io::Parameter( "0.5" ) );
	EXPECT_FALSE( ambient( a ).run.on );
	EXPECT_FALSE( ambient( a ).run.file.empty() ); // still fading
	b.run( 0.7 );
	EXPECT_TRUE( ambient( a ).run.file.empty() );
	EXPECT_EQ( b.stopped.size(), stops + 1 );
})

// a record keeps on, volume and pitch: a restored one plays or not per its record, not per its start
TEST(AmbientSound_ARecordKeepsWhetherItSoundsAndHowLoud, {
	Bench b( 0x41530004 );
	const char* description = R"({ "ambientSound": { "sound": "/sounds/hum.ogg", "loop": "yes", "volumeUnits": 0.1 } })";
	auto& a = b.make( "a", description );
	limen::io::tick( *b.state );
	EXPECT_TRUE( limen::record::capture( a, a.getComponent<pod::Transform<>>() ).kind == limen::record::Kind::PRISTINE );
	b.send( a, "Volume", limen::io::Parameter( "3" ) );
	b.send( a, "StopSound" );
	const auto captured = limen::record::capture( a, a.getComponent<pod::Transform<>>() );
	EXPECT_TRUE( captured.kind == limen::record::Kind::DIRTY );
	const size_t played = b.emitted.size();
	auto& again = b.make( "again", description );
	EXPECT_TRUE( limen::record::apply( again, captured.bytes ) && limen::record::settle( again, captured.bytes ) );
	b.run( 0.2 );
	EXPECT_EQ( b.emitted.size(), played ); // off: not played at start
	EXPECT_NEAR( ambient( again ).run.volume, 0.3f, 1.0e-6f );
	b.send( again, "PlaySound" );
	EXPECT_EQ( b.emitted.size(), played + 1 );
	EXPECT_NEAR( b.emitted.back().gain, 0.3f, 1.0e-6f );
})

// Dark's link signals: TurnOn plays, TurnOff stops; and it follows what it goes with, a light's hum
TEST(AmbientSound_DarksVerbsAndAHumThatGoesWithItsLight, {
	Bench b( 0x41530005 );
	auto& a = b.make( "a", R"({ "io": { "signals": [ "SwitchLink" ] }, "ambientSound": { "sound": "/sounds/hum.ogg", "loop": "yes", "on": false } })" );
	limen::io::tick( *b.state );
	EXPECT_TRUE( b.emitted.empty() );
	b.send( a, "TurnOn" );
	EXPECT_TRUE( ambient( a ).run.on );
	b.send( a, "TurnOff" );
	EXPECT_FALSE( ambient( a ).run.on );
	limen::AmbientSoundBehavior::set( a, true );
	EXPECT_TRUE( ambient( a ).run.on );
	EXPECT_EQ( b.emitted.size(), (size_t) 2 );
	auto& source = b.make( "source", R"({ "ambientSound": { "sound": "/sounds/hum.ogg" } })" );
	EXPECT_FALSE( limen::io::takes( source, "TurnOn" ) ); // Source's has no TurnOn
})
