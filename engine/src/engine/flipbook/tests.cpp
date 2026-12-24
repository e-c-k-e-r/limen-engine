// `test Flipbook`: its steps through its models on a private I/O clock
#include "behavior.h"
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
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
		limen::stl::vector<limen::stl::string> log;

		explicit Bench( size_t key ) : key( key ), state( limen::io::stateOf( key ) ) { state->clock = &clock; }
		~Bench() { for ( auto& e : entities ) limen::io::detach( *e ); entities.clear(); limen::io::forget( key ); }
		// a flipbook of three models with these settings, its OnEnd logged; Dark's signals along SwitchLink
		limen::Object& make( const char* settings ) {
			auto& e = *entities.emplace_back( std::make_unique<limen::Object>() );
			e.setUid();
			ext::json::Value description;
			ext::json::decode( description, FMT_FORMAT( R"({{ "io": {{ "name": "f", "signals": [ "SwitchLink" ], "links": [ {{ "relation": "OnEnd", "target": "!self", "data": {{ "input": "Ended" }} }} ] }}, "flipbook": {{ "models": [ "a", "b", "c" ], "rate": 0.1, {} }} }})", settings ) );
			limen::description::describe( e, description );
			e.getComponent<limen::io::Links>().scope = limen::io::scopeOf( "test://flipbook" );
			limen::io::attach( e, key );
			limen::instantiator::attach( "FlipbookBehavior", e );
			limen::FlipbookBehavior::initialize( e );
			limen::io::declare( e, limen::io::Input{ "Ended", limen::io::Kind::NONE, "", [this]( limen::Entity&, const limen::io::Message& ) { log.emplace_back( "end" ); } } );
			limen::io::tick( *state ); // its scene's start
			return e;
		}
		// sent, then half a step on: what is read is between steps
		void send( limen::Object& e, const char* input ) { limen::io::Message m; m.input = input; limen::io::input( e, m ); limen::io::tick( *state ); run( 0.05 ); }
		void run( double seconds, double dt = 0.01 ) { for ( double end = clock + seconds - 1.0e-6; clock < end; ) { clock += dt; limen::io::tick( *state ); } }
	};
	const limen::FlipbookBehavior::State& of( limen::Object& e ) { return e.getComponent<limen::FlipbookBehavior::State>(); }
	// frames it is at after each of `steps` steps
	limen::stl::vector<int32_t> frames( Bench& b, limen::Object& e, int steps ) {
		limen::stl::vector<int32_t> at;
		for ( int i = 0; i < steps; ++i ) { b.run( 0.1 ); at.emplace_back( of( e ).run.frame ); }
		return at;
	}
}

// it steps a model each `rate` from where it is, the way it is sent; at an end it stops (OnEnd), loops, bounces, or returns once and stops at the first
TEST(Flipbook_ItStepsThroughItsModelsAndAtAnEndStopsLoopsBouncesOrReturns, {
	Bench b( 0x40B00001 );
	auto& once = b.make( R"("end": "stop")" );
	EXPECT_FALSE( of( once ).run.on ); // off until sent
	b.send( once, "Forward" );
	EXPECT_TRUE( frames( b, once, 3 ) == limen::stl::vector<int32_t>( { 1, 2, 2 } ) );
	EXPECT_FALSE( of( once ).run.on );
	EXPECT_EQ( b.log.size(), (size_t) 1 );
	b.send( once, "Reverse" );
	EXPECT_TRUE( frames( b, once, 3 ) == limen::stl::vector<int32_t>( { 1, 0, 0 } ) );
	EXPECT_EQ( b.log.size(), (size_t) 2 );

	auto& loop = b.make( R"("end": "loop", "on": true)" ); // on from its scene's start
	b.run( 0.05 );
	EXPECT_TRUE( frames( b, loop, 4 ) == limen::stl::vector<int32_t>( { 1, 2, 0, 1 } ) );
	auto& bounce = b.make( R"("end": "bounce", "on": true)" );
	b.run( 0.05 );
	EXPECT_TRUE( frames( b, bounce, 5 ) == limen::stl::vector<int32_t>( { 1, 2, 1, 0, 1 } ) );
	auto& back = b.make( R"("end": "return")" );
	b.send( back, "Forward" );
	EXPECT_TRUE( frames( b, back, 5 ) == limen::stl::vector<int32_t>( { 1, 2, 1, 0, 0 } ) );
	EXPECT_FALSE( of( back ).run.on );
})

// TurnOn steps it forward and TurnOff back, inverted the other way; Toggle turns it round while it steps; Stop stops it where it is
TEST(Flipbook_DarksSignalsStepItForwardAndBackAndStopHoldsItWhereItIs, {
	Bench b( 0x40B00002 );
	auto& trap = b.make( R"("signals": "forward")" );
	b.send( trap, "TurnOn" );
	b.run( 0.2 );
	EXPECT_EQ( of( trap ).run.frame, 2 );
	b.send( trap, "TurnOff" );
	b.run( 0.2 );
	EXPECT_EQ( of( trap ).run.frame, 0 );
	auto& inverted = b.make( R"("signals": "inverted", "frame": 2)" );
	b.send( inverted, "TurnOn" );
	b.run( 0.2 );
	EXPECT_EQ( of( inverted ).run.frame, 0 );
	auto& plain = b.make( R"("end": "loop")" );
	EXPECT_FALSE( limen::io::takes( plain, "TurnOn" ) ); // no signals said: not a trap's
	b.send( plain, "Start" );
	b.run( 0.1 );
	EXPECT_EQ( of( plain ).run.frame, 1 );
	b.send( plain, "Toggle" ); // round: back toward the first
	b.run( 0.05 );
	EXPECT_EQ( of( plain ).run.frame, 0 );
	b.send( plain, "Stop" );
	b.run( 0.5 );
	EXPECT_EQ( of( plain ).run.frame, 0 );
	EXPECT_FALSE( of( plain ).run.on );
})
