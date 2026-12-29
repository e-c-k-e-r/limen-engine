// `test Mover`, `test Button`: inputs, motion and outputs on a private I/O clock
#include "behavior.h"
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/engine/record/entity.h>
#include <limen/utils/math/transform.h>
#include <limen/ext/json/json.h>
#include <limen/utils/tests/tests.h>
#include <limen/utils/io/fmt.h>

#include <algorithm>
#include <memory>

namespace {
	ext::json::Value json( const limen::stl::string& text ) { ext::json::Value v; ext::json::decode( v, text ); return v; }
	// each output linked to the sink, logged by name
	limen::stl::string linked( const char* name, std::initializer_list<const char*> outputs ) {
		limen::stl::string links;
		for ( const char* output : outputs ) links += FMT_FORMAT( "{}{{ \"relation\": \"{}\", \"target\": \"sink\", \"data\": {{ \"input\": \"Hit\", \"parameter\": \"{}\" }} }}", links.empty() ? "" : ", ", output, output );
		return FMT_FORMAT( "\"io\": {{ \"name\": \"{}\", \"links\": [ {} ] }}", name, links );
	}

	// a private I/O scene and clock, a sink logging what it is sent, and the entities under test
	struct Bench {
		size_t key;
		double clock = 100.0;
		limen::io::State* state;
		limen::stl::vector<std::unique_ptr<limen::Object>> entities;
		limen::stl::vector<limen::stl::string> log;

		explicit Bench( size_t key ) : key( key ), state( limen::io::stateOf( key ) ) {
			state->clock = &clock;
			auto& sink = make( "sink", R"({ "io": { "name": "sink" } })", {} );
			limen::io::declare( sink, limen::io::Input{ "Hit", limen::io::Kind::STRING, "", [this]( limen::Entity&, const limen::io::Message& m ) { log.emplace_back( m.parameter.text ); } } );
		}
		~Bench() { for ( auto& e : entities ) limen::io::detach( *e ); entities.clear(); limen::io::forget( key ); }
		limen::Object& make( const char* name, const limen::stl::string& description, std::initializer_list<const char*> behaviors ) {
			auto& e = *entities.emplace_back( std::make_unique<limen::Object>() );
			e.setUid();
			e.setName( name );
			limen::description::describe( e, json( description ) );
			e.getComponent<limen::io::Links>().scope = limen::io::scopeOf( "test://mover" );
			limen::io::attach( e, key );
			for ( const char* behavior : behaviors ) limen::instantiator::attach( behavior, e );
			for ( const char* behavior : behaviors ) {
				if ( limen::stl::string( behavior ) == "MoverBehavior" ) limen::MoverBehavior::initialize( e );
				if ( limen::stl::string( behavior ) == "ButtonBehavior" ) limen::ButtonBehavior::initialize( e );
			}
			return e;
		}
		void send( limen::Object& e, const char* input, const limen::io::Parameter& parameter = {}, size_t activator = 0 ) {
			limen::io::Message m; m.input = input; m.parameter = parameter; m.activator = activator;
			limen::io::input( e, m );
			limen::io::tick( *state );
		}
		// advances the clock; Movers move each step
		void run( double seconds, float dt = 0.05f ) {
			for ( double end = clock + seconds - 1.0e-6; clock < end; ) {
				for ( auto& e : entities ) if ( e->hasComponent<limen::MoverBehavior::State>() ) limen::MoverBehavior::advance( *e, dt );
				clock += dt;
				limen::io::tick( *state );
			}
		}
		size_t count( const char* entry ) const { return std::count( log.begin(), log.end(), limen::stl::string( entry ) ); }
	};
	limen::MoverBehavior::State& mover( limen::Object& e ) { return e.getComponent<limen::MoverBehavior::State>(); }
	float x( limen::Object& e ) { return e.getComponent<pod::Transform<>>().position.x; }
	limen::stl::string door( const char* name, const char* mover ) {
		return FMT_FORMAT( R"({{ {}, "mover": {{ {} }} }})", linked( name, { "OnOpen", "OnFullyOpen", "OnClose", "OnFullyClosed", "OnLockedUse", "OnUse", "OnBlockedOpening", "OnBlockedClosing", "OnReachedPosition" } ), mover );
	}
}

// opens at its speed, OnOpen at the start and OnFullyOpen at the end; shuts the same way
TEST(Mover_OpensAndShutsAtItsSpeedFiringAtTheStartAndTheEnd, {
	Bench b( 0x30A00001 );
	auto& d = b.make( "d", door( "d", R"("direction": [ 1, 0, 0 ], "distance": 2, "speed": 1)" ), { "MoverBehavior" } );
	b.send( d, "Open" );
	EXPECT_EQ( b.log.size(), (size_t) 1 ); if ( !b.log.empty() ) EXPECT_EQ( b.log[0], limen::stl::string( "OnOpen" ) );
	b.run( 1.0 );
	EXPECT_NEAR( x( d ), 1.0f, 0.06f ); // 1 m/s
	EXPECT_EQ( b.count( "OnFullyOpen" ), (size_t) 0 );
	b.run( 1.6 );
	EXPECT_EQ( b.count( "OnFullyOpen" ), (size_t) 1 );
	EXPECT_NEAR( x( d ), 2.0f, 1.0e-4f );
	EXPECT_FLOAT_EQ( mover( d ).position, 1.0f );
	EXPECT_TRUE( mover( d ).run.state == limen::MoverBehavior::Phase::OPEN );
	b.send( d, "Open" ); // already open: nothing
	EXPECT_EQ( b.count( "OnOpen" ), (size_t) 1 );
	b.send( d, "Close" );
	EXPECT_EQ( b.count( "OnClose" ), (size_t) 1 );
	b.run( 2.6 );
	EXPECT_EQ( b.count( "OnFullyClosed" ), (size_t) 1 );
	EXPECT_NEAR( x( d ), 0.0f, 1.0e-4f );
	EXPECT_TRUE( mover( d ).run.state == limen::MoverBehavior::Phase::SHUT );
})

// shut while opening, it turns back from where it is, never fully open
TEST(Mover_ShutAsItOpensGoesBackFromWhereItIs, {
	Bench b( 0x30A00002 );
	auto& d = b.make( "d", door( "d", R"("direction": [ 1, 0, 0 ], "distance": 2, "speed": 1)" ), { "MoverBehavior" } );
	b.send( d, "Open" );
	b.run( 1.0 );
	b.send( d, "Close" );
	EXPECT_TRUE( mover( d ).run.state == limen::MoverBehavior::Phase::CLOSING );
	EXPECT_EQ( b.count( "OnClose" ), (size_t) 1 );
	b.run( 1.6 );
	EXPECT_EQ( b.count( "OnFullyClosed" ), (size_t) 1 );
	EXPECT_EQ( b.count( "OnFullyOpen" ), (size_t) 0 );
	EXPECT_NEAR( x( d ), 0.0f, 1.0e-4f );
	// Toggle by direction: shut opens, opening shuts
	b.send( d, "Toggle" );
	EXPECT_TRUE( mover( d ).run.state == limen::MoverBehavior::Phase::OPENING );
	b.run( 0.2 );
	b.send( d, "Toggle" );
	EXPECT_TRUE( mover( d ).run.state == limen::MoverBehavior::Phase::CLOSING );
})

// with a wait it returns that long after opening; a move in between drops that return
TEST(Mover_GoesBackAfterItsWait, {
	Bench b( 0x30A00003 );
	auto& d = b.make( "d", door( "d", R"("direction": [ 1, 0, 0 ], "distance": 1, "speed": 2, "wait": 1)" ), { "MoverBehavior" } );
	b.send( d, "Open" );
	b.run( 0.8 );
	EXPECT_EQ( b.count( "OnFullyOpen" ), (size_t) 1 );
	b.run( 0.6 );
	EXPECT_EQ( b.count( "OnClose" ), (size_t) 0 ); // not yet
	b.run( 0.7 );
	EXPECT_EQ( b.count( "OnClose" ), (size_t) 1 );
	b.run( 1.0 );
	EXPECT_EQ( b.count( "OnFullyClosed" ), (size_t) 1 );
	// open at 0.6 s, due back at 1.6; shut and reopened at 0.8, due back at 1.8: the first return is stale
	b.send( d, "Open" ); b.run( 0.8 );
	b.send( d, "Close" ); b.send( d, "Open" ); // barely shutting: open again at once
	const size_t closes = b.count( "OnClose" );
	b.run( 0.9 ); // past the first wait's end, not the second's
	EXPECT_EQ( b.count( "OnClose" ), closes );
	b.run( 0.3 );
	EXPECT_EQ( b.count( "OnClose" ), closes + 1 );
})

// SetPosition goes part way and stays, OnReachedPosition not OnFullyOpen; SetSpeed is in its units; SetPositionImmediately arrives at once
TEST(Mover_SetPositionGoesPartWayAndStays, {
	Bench b( 0x30A00004 );
	auto& d = b.make( "d", door( "d", R"("direction": [ 1, 0, 0 ], "distance": 2, "speed": 4, "units": 0.5)" ), { "MoverBehavior" } );
	b.send( d, "SetSpeed", limen::io::Parameter( "2" ) ); // 2 units: 1 m/s
	EXPECT_FLOAT_EQ( mover( d ).speed, 1.0f );
	b.send( d, "SetPosition", limen::io::Parameter( "0.5" ) );
	EXPECT_EQ( b.count( "OnOpen" ), (size_t) 0 ); // not to its end
	b.run( 1.5 );
	EXPECT_NEAR( x( d ), 1.0f, 1.0e-4f );
	EXPECT_EQ( b.count( "OnReachedPosition" ), (size_t) 1 );
	EXPECT_EQ( b.count( "OnFullyOpen" ), (size_t) 0 );
	EXPECT_TRUE( mover( d ).run.state == limen::MoverBehavior::Phase::HELD );
	b.send( d, "Open" ); // continues from where it is
	EXPECT_EQ( b.count( "OnOpen" ), (size_t) 1 );
	b.run( 1.5 );
	EXPECT_EQ( b.count( "OnFullyOpen" ), (size_t) 1 );
	b.send( d, "SetPositionImmediately", limen::io::Parameter( "0.25" ) );
	EXPECT_NEAR( x( d ), 0.5f, 1.0e-4f );
	EXPECT_FLOAT_EQ( mover( d ).position, 0.25f );
})

// locked: Open, Toggle and use do nothing but OnLockedUse; unlocked it opens; a use toggles only with use set
TEST(Mover_LockedItDoesNotOpenAndAUseFiresOnLockedUse, {
	Bench b( 0x30A00005 );
	auto& d = b.make( "d", door( "d", R"("direction": [ 1, 0, 0 ], "distance": 1, "speed": 2, "use": true, "locked": true)" ), { "MoverBehavior" } );
	b.send( d, "Open" ); b.send( d, "Toggle" );
	EXPECT_TRUE( mover( d ).run.state == limen::MoverBehavior::Phase::SHUT );
	b.send( d, "Use", {}, d.uid() );
	EXPECT_EQ( b.count( "OnLockedUse" ), (size_t) 1 );
	EXPECT_EQ( b.count( "OnOpen" ), (size_t) 0 );
	b.send( d, "Unlock" );
	b.send( d, "Use" );
	EXPECT_EQ( b.count( "OnUse" ), (size_t) 1 );
	EXPECT_EQ( b.count( "OnOpen" ), (size_t) 1 );
	b.run( 0.2 );
	b.send( d, "Lock" ); b.send( d, "Close" ); // locked still shuts
	EXPECT_TRUE( mover( d ).run.state == limen::MoverBehavior::Phase::CLOSING );
	auto& deaf = b.make( "deaf", door( "deaf", R"("direction": [ 1, 0, 0 ], "distance": 1, "use": false)" ), { "MoverBehavior" } );
	b.send( deaf, "Use" );
	EXPECT_TRUE( mover( deaf ).run.state == limen::MoverBehavior::Phase::SHUT );
	b.send( deaf, "Open" ); // inputs still open it
	EXPECT_TRUE( mover( deaf ).run.state == limen::MoverBehavior::Phase::OPENING );
})

// a rotating one turns its angle about its axis; a swing away turns its centre away from the opener
TEST(Mover_TurnsAboutItsAxisAndSwingsAwayFromWhatOpensIt, {
	Bench b( 0x30A00006 );
	auto& d = b.make( "d", door( "d", R"("mode": "rotate", "axis": [ 0, 1, 0 ], "angle": 90, "turnSpeed": 90)" ), { "MoverBehavior" } );
	b.send( d, "Open" );
	b.run( 1.5 );
	EXPECT_EQ( b.count( "OnFullyOpen" ), (size_t) 1 );
	const auto turned = limen::quaternion::rotate( d.getComponent<pod::Transform<>>().orientation, pod::Vector3f{ 1, 0, 0 } );
	EXPECT_NEAR( turned.z, -1.0f, 1.0e-3f ); // x, a quarter turn about y
	EXPECT_NEAR( limen::MoverBehavior::measured( d ), 1.0f, 1.0e-3f );
	// blade along +x from the hinge: a positive turn moves the centre along axis x blade, -z, so an opener on the -z side turns it the other way
	EXPECT_FLOAT_EQ( limen::MoverBehavior::swingAway( { 0, 1, 0 }, { 0, 0, 0 }, { 1, 0, 0 }, { 1, 0, -2 } ), -1.0f );
	EXPECT_FLOAT_EQ( limen::MoverBehavior::swingAway( { 0, 1, 0 }, { 0, 0, 0 }, { 1, 0, 0 }, { 1, 0, 2 } ), 1.0f );
	EXPECT_FLOAT_EQ( limen::MoverBehavior::swingAway( { 0, 1, 0 }, { 5, 0, 5 }, { 5, 0, 6 }, { 7, 0, 6 } ), -1.0f ); // blade along +z: axis x blade is +x
	// what it swings away from: who uses it, not who sets off its inputs (Source's InputOpen leaves m_hActivator: a relay's door turns its own way)
	auto& u = b.make( "u", door( "u", R"("mode": "rotate", "axis": [ 0, 1, 0 ], "angle": 90, "turnSpeed": 90, "use": true, "swing": "away")" ), { "MoverBehavior" } );
	b.send( u, "Open", {}, 77 );
	EXPECT_EQ( mover( u ).run.activator, (size_t) 0 );
	b.run( 1.5 ); b.send( u, "Close" ); b.run( 1.5 );
	b.send( u, "Use", {}, 78 );
	EXPECT_EQ( mover( u ).run.activator, (size_t) 78 );
	b.run( 1.5 ); b.send( u, "Close", {}, 79 ); b.run( 1.5 ); b.send( u, "Open", {}, 80 );
	EXPECT_EQ( mover( u ).run.activator, (size_t) 78 );
	// a sound ref's states filled in, Dark's tag query
	EXPECT_EQ( limen::MoverBehavior::soundRef( "tags:Event StateChange, OpenState {state}, OldOpenState {old}", "Opening", "Closed" ), limen::stl::string( "tags:Event StateChange, OpenState Opening, OldOpenState Closed" ) );
})

// blocked for half a second: OnBlocked*, and it reverses if it would return, wait >= 0, unless forced closed
TEST(Mover_BlockedItBacksOffUnlessForced, {
	Bench b( 0x30A00007 );
	auto& d = b.make( "d", door( "d", R"("direction": [ 1, 0, 0 ], "distance": 2, "speed": 1, "wait": 2)" ), { "MoverBehavior" } );
	auto& f = b.make( "f", door( "f", R"("direction": [ 1, 0, 0 ], "distance": 2, "speed": 1, "wait": 2, "forceClosed": true)" ), { "MoverBehavior" } );
	b.send( d, "Open" ); b.send( f, "Open" );
	b.run( 0.5 );
	// held in place: it does not get the motion it asks for
	for ( int i = 0; i < 16; ++i ) {
		const float dx = x( d ), fx = x( f );
		b.run( 0.05 );
		d.getComponent<pod::Transform<>>().position.x = dx;
		f.getComponent<pod::Transform<>>().position.x = fx;
	}
	EXPECT_EQ( b.count( "OnBlockedOpening" ), (size_t) 2 );
	EXPECT_TRUE( mover( d ).run.state == limen::MoverBehavior::Phase::CLOSING );
	EXPECT_TRUE( mover( f ).run.state == limen::MoverBehavior::Phase::OPENING );
	b.run( 1.0 );
	EXPECT_EQ( b.count( "OnFullyClosed" ), (size_t) 1 );
})

// momentary without a Mover: in at once with OnPressed and OnIn, out after its wait with OnOut; a press while in does nothing
TEST(Button_MomentaryIsOutAgainAfterItsWait, {
	Bench b( 0x30A00008 );
	auto& p = b.make( "p", FMT_FORMAT( R"({{ {}, "button": {{ "wait": 1 }} }})", linked( "p", { "OnPressed", "OnIn", "OnOut", "OnUseLocked" } ) ), { "ButtonBehavior" } );
	b.send( p, "Press" );
	EXPECT_EQ( b.count( "OnPressed" ), (size_t) 1 );
	EXPECT_EQ( b.count( "OnIn" ), (size_t) 1 );
	b.send( p, "Press" );
	EXPECT_EQ( b.count( "OnPressed" ), (size_t) 1 );
	b.run( 0.5 );
	EXPECT_EQ( b.count( "OnOut" ), (size_t) 0 );
	b.run( 0.6 );
	EXPECT_EQ( b.count( "OnOut" ), (size_t) 1 );
	b.send( p, "Press" );
	EXPECT_EQ( b.count( "OnPressed" ), (size_t) 2 );
	// a use presses it when use is set
	b.run( 1.1 );
	b.send( p, "Use" );
	EXPECT_EQ( b.count( "OnPressed" ), (size_t) 3 );
})

// a toggle stays in until pressed again; a wait of -1 stays in; a locked one only fires OnUseLocked
TEST(Button_AToggleStaysInUntilPressedAgain, {
	Bench b( 0x30A00009 );
	auto& t = b.make( "t", FMT_FORMAT( R"({{ {}, "button": {{ "mode": "toggle" }} }})", linked( "t", { "OnPressed", "OnIn", "OnOut" } ) ), { "ButtonBehavior" } );
	b.send( t, "Press" ); b.run( 2.0 );
	EXPECT_EQ( b.count( "OnIn" ), (size_t) 1 );
	EXPECT_EQ( b.count( "OnOut" ), (size_t) 0 );
	b.send( t, "Press" );
	EXPECT_EQ( b.count( "OnPressed" ), (size_t) 2 );
	EXPECT_EQ( b.count( "OnOut" ), (size_t) 1 );
	auto& s = b.make( "s", FMT_FORMAT( R"({{ {}, "button": {{ "wait": -1 }} }})", linked( "s", { "OnIn", "OnOut" } ) ), { "ButtonBehavior" } );
	b.log.clear();
	b.send( s, "Press" ); b.run( 3.0 );
	EXPECT_EQ( b.count( "OnIn" ), (size_t) 1 );
	EXPECT_EQ( b.count( "OnOut" ), (size_t) 0 );
	b.send( s, "PressOut" );
	EXPECT_EQ( b.count( "OnOut" ), (size_t) 1 );
	auto& l = b.make( "l", FMT_FORMAT( R"({{ {}, "button": {{ "locked": true }} }})", linked( "l", { "OnPressed", "OnUseLocked" } ) ), { "ButtonBehavior" } );
	b.log.clear();
	b.send( l, "Press" );
	EXPECT_EQ( b.count( "OnUseLocked" ), (size_t) 1 );
	EXPECT_EQ( b.count( "OnPressed" ), (size_t) 0 );
	b.send( l, "Unlock" ); b.send( l, "Press" );
	EXPECT_EQ( b.count( "OnPressed" ), (size_t) 1 );
})

// a moving button: in as its Mover opens, OnIn on arrival; out as it shuts after its wait
TEST(Button_ItsMoverTakesItInAndOut, {
	Bench b( 0x30A0000A );
	auto& p = b.make( "p", FMT_FORMAT( R"({{ {}, "button": {{ "wait": 0.5 }}, "mover": {{ "direction": [ 0, 0, 1 ], "distance": 0.1, "speed": 0.4 }} }})", linked( "p", { "OnPressed", "OnIn", "OnOut" } ) ), { "MoverBehavior", "ButtonBehavior" } );
	b.send( p, "Press" );
	EXPECT_EQ( b.count( "OnPressed" ), (size_t) 1 );
	EXPECT_EQ( b.count( "OnIn" ), (size_t) 0 ); // still moving
	b.run( 0.6 );
	EXPECT_EQ( b.count( "OnIn" ), (size_t) 1 );
	EXPECT_NEAR( p.getComponent<pod::Transform<>>().position.z, 0.1f, 1.0e-4f );
	b.run( 1.0 );
	EXPECT_EQ( b.count( "OnOut" ), (size_t) 1 );
	EXPECT_NEAR( p.getComponent<pod::Transform<>>().position.z, 0.0f, 1.0e-4f );
})

// a record, as when a region releases and respawns it, keeps position, state and lock; nothing while as it began
TEST(Mover_ARecordKeepsWhereItIsAndWhatItIsDoing, {
	Bench b( 0x30A0000B );
	const auto description = door( "d", R"("direction": [ 1, 0, 0 ], "distance": 2, "speed": 1)" );
	auto& d = b.make( "d", description, { "MoverBehavior" } );
	const pod::Transform<> initial = d.getComponent<pod::Transform<>>();
	EXPECT_TRUE( limen::record::capture( d, initial ).kind == limen::record::Kind::PRISTINE );
	b.send( d, "Open" ); b.run( 2.6 );
	b.send( d, "Lock" );
	const auto captured = limen::record::capture( d, initial );
	EXPECT_TRUE( captured.kind == limen::record::Kind::DIRTY );
	auto& again = b.make( "again", description, { "MoverBehavior" } );
	EXPECT_TRUE( limen::record::apply( again, captured.bytes ) && limen::record::settle( again, captured.bytes ) );
	EXPECT_NEAR( x( again ), 2.0f, 1.0e-3f );
	EXPECT_TRUE( mover( again ).run.state == limen::MoverBehavior::Phase::OPEN );
	EXPECT_TRUE( mover( again ).locked );
	EXPECT_NEAR( limen::MoverBehavior::measured( again ), 1.0f, 1.0e-3f );
	b.send( again, "Close" ); b.run( 2.6 ); // shuts from the recorded position
	EXPECT_NEAR( x( again ), 0.0f, 1.0e-4f );
})
