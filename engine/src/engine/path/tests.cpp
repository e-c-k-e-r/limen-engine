// `test Path`: trains along nodes, shared node state, corner waits, lift legs and riders, on a private I/O clock
#include "behavior.h"
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/engine/record/entity.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/serialize/serializer.h>
#include <limen/utils/tests/tests.h>
#include <limen/utils/io/fmt.h>
#if LIMEN_USE_LGS
#include <limen/ext/lgs/mis.h>
#endif

#include <algorithm>
#include <memory>

namespace {
	ext::json::Value json( const limen::stl::string& text ) { ext::json::Value v; ext::json::decode( v, text ); return v; }
	limen::stl::string sunk( const char* output, const char* logged ) { return FMT_FORMAT( R"({{ "relation": "{}", "target": "sink", "data": {{ "input": "Hit", "parameter": "{}" }} }})", output, logged ); }
	// a node with its next and alternate, its OnPass logged by the sink as its name, `more` its other keys
	limen::stl::string node( const char* name, const char* next, const char* more = "", const char* alternate = "" ) {
		limen::stl::string links = sunk( "OnPass", name );
		if ( *next ) links += FMT_FORMAT( R"(, {{ "relation": "next", "target": "{}" }})", next );
		if ( *alternate ) links += FMT_FORMAT( R"(, {{ "relation": "alternate", "target": "{}" }})", alternate );
		return FMT_FORMAT( R"({{ "io": {{ "name": "{}", "links": [ {} ] }}, "pathNode": {{ {} }} }})", name, links, more );
	}
	limen::stl::string train( const char* name, const char* follower ) {
		return FMT_FORMAT( R"({{ "io": {{ "name": "{}", "links": [ {}, {} ] }}, "follower": {{ {} }} }})", name, sunk( "OnStart", "OnStart" ), sunk( "OnTeleport", "OnTeleport" ), follower );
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
		limen::Object& make( const char* name, const limen::stl::string& description, std::initializer_list<const char*> behaviors, const pod::Vector3f& at = {} ) {
			auto& e = *entities.emplace_back( std::make_unique<limen::Object>() );
			e.setUid();
			e.setName( name );
			e.getComponent<pod::Transform<>>().position = at;
			limen::description::describe( e, json( description ) );
			e.getComponent<limen::io::Links>().scope = limen::io::scopeOf( "test://path" );
			limen::io::attach( e, key );
			for ( const char* behavior : behaviors ) limen::instantiator::attach( behavior, e );
			for ( const char* behavior : behaviors ) {
				if ( limen::stl::string( behavior ) == "PathNodeBehavior" ) limen::PathNodeBehavior::initialize( e );
				if ( limen::stl::string( behavior ) == "PathFollowerBehavior" ) limen::PathFollowerBehavior::initialize( e );
			}
			return e;
		}
		void send( limen::Object& e, const char* input, const limen::io::Parameter& parameter = {} ) {
			limen::io::Message m; m.input = input; m.parameter = parameter;
			limen::io::input( e, m );
			limen::io::tick( *state );
		}
		// advances the clock; followers move each step, and the physics with a world
		void run( double seconds, float dt = 0.05f, limen::physics::World* world = nullptr, const std::function<void()>& each = {} ) {
			for ( double end = clock + seconds - 1.0e-6; clock < end; ) {
				for ( auto& e : entities ) if ( e->hasComponent<limen::PathFollowerBehavior::State>() ) limen::PathFollowerBehavior::advance( *e, dt );
				if ( each ) each();
				if ( world ) limen::physics::step( *world, dt );
				clock += dt;
				limen::io::tick( *state );
			}
		}
		size_t count( const char* entry ) const { return std::count( log.begin(), log.end(), limen::stl::string( entry ) ); }
	};
	template<typename T> pod::PhysicsBody& shaped( limen::physics::World& world, limen::Object& object, const T& shape, float mass ) { return limen::physics::initialize( limen::physics::create( world, object, mass ), shape ); }
	pod::Vector3f at( limen::Object& e ) { return e.getComponent<pod::Transform<>>().position; }
	bool near( const pod::Vector3f& a, const pod::Vector3f& b, float eps ) { return limen::vector::norm( a - b ) < eps; }
	limen::PathFollowerBehavior::State& follower( limen::Object& e ) { return e.getComponent<limen::PathFollowerBehavior::State>(); }

	// track: a 0,0,0 -> b 4,0,0 -> c 4,0,4, 8 m/s on from it -> d 4,2,8; b's alternate e 8,0,0
	void track( Bench& b ) {
		b.make( "a", node( "a", "b" ), { "PathNodeBehavior" }, { 0, 0, 0 } );
		b.make( "b", node( "b", "c", "", "e" ), { "PathNodeBehavior" }, { 4, 0, 0 } );
		b.make( "c", node( "c", "d", R"("speed": 8)" ), { "PathNodeBehavior" }, { 4, 0, 4 } );
		b.make( "d", node( "d", "" ), { "PathNodeBehavior" }, { 4, 2, 8 } );
		b.make( "e", node( "e", "" ), { "PathNodeBehavior" }, { 8, 0, 0 } );
	}
	const char* TRAIN = R"("mode": "track", "first": "a", "max": 4, "offset": [ 0, 0.5, 0 ], "wheels": 1, "driven": false)";
}

// a train is placed on its first node facing along its track with its OnPass, goes at max when told, takes its nodes' speeds when undriven,
// fires each node's OnPass on arrival, and stops at the end of the line facing up its last stretch
TEST(Path_ATrainGoesAlongItsTrackAtItsSpeedAndStopsAtTheEnd, {
	Bench b( 0x50A00001 );
	::track( b );
	auto& t = b.make( "t", train( "t", TRAIN ), { "PathFollowerBehavior" } );
	limen::io::tick( *b.state ); // scene start: placed on its first node
	EXPECT_TRUE( ::near( ::at( t ), { 0, 0.5f, 0 }, 1.0e-4f ) );
	const auto facing = limen::quaternion::rotate( t.getComponent<pod::Transform<>>().orientation, pod::Vector3f{ 0, 0, 1 } );
	EXPECT_NEAR( facing.x, 1.0f, 1.0e-4f ); // toward b
	EXPECT_TRUE( b.log == limen::stl::vector<limen::stl::string>( { "a" } ) );
	EXPECT_FALSE( limen::PathFollowerBehavior::moving( t ) ); // speed 0: still until told
	b.send( t, "StartForward" );
	EXPECT_EQ( b.count( "OnStart" ), (size_t) 1 );
	b.run( 0.5 );
	EXPECT_TRUE( ::near( ::at( t ), { 2, 0.5f, 0 }, 1.0e-3f ) ); // 4 m/s
	b.run( 0.55 );
	EXPECT_EQ( b.count( "b" ), (size_t) 1 );
	b.run( 1.0 );
	EXPECT_EQ( b.count( "c" ), (size_t) 1 );
	b.run( 0.6 ); // 8 m/s from c: d in 0.56 s
	EXPECT_TRUE( b.log == limen::stl::vector<limen::stl::string>( { "a", "OnStart", "b", "c", "d" } ) );
	EXPECT_TRUE( ::near( ::at( t ), { 4, 2.5f, 8 }, 1.0e-4f ) );
	EXPECT_FALSE( limen::PathFollowerBehavior::moving( t ) );
	const auto up = limen::quaternion::rotate( t.getComponent<pod::Transform<>>().orientation, pod::Vector3f{ 0, 0, 1 } );
	EXPECT_TRUE( up.y > 0.3f && up.z > 0.8f ); // up the last stretch, extended past the end
	// back at max from where it stopped; undriven, it takes c's speed, which applies going on from c
	b.log.clear();
	b.send( t, "StartBackward" );
	b.run( 1.2 );
	EXPECT_TRUE( b.log == limen::stl::vector<limen::stl::string>( { "OnStart", "c" } ) ); // no OnPass for d, where it was
	b.send( t, "Stop" );
	EXPECT_FALSE( limen::PathFollowerBehavior::moving( t ) );
	const auto stopped = ::at( t );
	b.run( 0.5 );
	EXPECT_TRUE( ::near( ::at( t ), stopped, 1.0e-6f ) );
	b.send( t, "Resume" );
	EXPECT_TRUE( limen::PathFollowerBehavior::moving( t ) );
	EXPECT_NEAR( follower( t ).run.speed, 8.0f, 1.0e-4f );
})

// a corner follower: placed on the first, goes when told, waits each corner's wait, and stops at a stop corner until told
TEST(Path_ACornerTrainWaitsAtEachCornerItsWait, {
	Bench b( 0x50A00002 );
	b.make( "a", node( "a", "b" ), { "PathNodeBehavior" }, { 0, 0, 0 } );
	b.make( "b", node( "b", "c", R"("wait": 1)" ), { "PathNodeBehavior" }, { 4, 0, 0 } );
	b.make( "c", node( "c", "d", R"("stop": true, "speed": 8)" ), { "PathNodeBehavior" }, { 4, 0, 4 } );
	b.make( "d", node( "d", "" ), { "PathNodeBehavior" }, { 12, 0, 4 } );
	auto& t = b.make( "t", train( "t", R"("mode": "corners", "first": "a", "max": 4, "facing": "none", "offset": [ 0, -1, 0 ])" ), { "PathFollowerBehavior" } );
	limen::io::tick( *b.state );
	EXPECT_TRUE( ::near( ::at( t ), { 0, -1, 0 }, 1.0e-4f ) );
	EXPECT_TRUE( b.log.empty() ); // no OnPass where placed, as Source
	b.send( t, "Start" );
	b.run( 1.05 );
	EXPECT_EQ( b.count( "b" ), (size_t) 1 );
	b.send( t, "Start" ); // ignored during a timed wait, as Source
	b.run( 0.8 );
	EXPECT_TRUE( ::near( ::at( t ), { 4, -1, 0 }, 1.0e-4f ) ); // waiting at b
	b.run( 0.5 );
	EXPECT_TRUE( ::at( t ).z > 0.5f && ::at( t ).z < 3.5f ); // on to c after its wait
	b.run( 1.0 );
	EXPECT_EQ( b.count( "c" ), (size_t) 1 );
	b.run( 1.0 );
	EXPECT_TRUE( ::near( ::at( t ), { 4, -1, 4 }, 1.0e-4f ) ); // c is a stop: waits until told
	b.send( t, "Start" );
	b.run( 0.5 );
	EXPECT_TRUE( ::near( ::at( t ), { 8, -1, 4 }, 1.0e-3f ) ); // at c's speed on from it
	b.send( t, "Stop" ); b.run( 0.5 );
	EXPECT_TRUE( ::near( ::at( t ), { 8, -1, 4 }, 1.0e-3f ) );
	b.send( t, "Toggle" ); b.run( 1.0 );
	EXPECT_EQ( b.count( "d" ), (size_t) 1 );
	EXPECT_TRUE( ::near( ::at( t ), { 12, -1, 4 }, 1.0e-4f ) );
})

// a taken alternate is the way on; a disabled node, the end of the line, stops a train before it; a teleport node is reached at once;
// stopControl makes a train take its nodes' speeds; a reversed branch is the way back
TEST(Path_AlternatePathsAndTheNodesFlags, {
	Bench b( 0x50A00003 );
	::track( b );
	auto& t = b.make( "t", train( "t", R"("mode": "track", "first": "a", "max": 4, "facing": "none")" ), { "PathFollowerBehavior" } );
	limen::io::tick( *b.state );
	b.send( *b.entities[2], "EnableAlternatePath" ); // b
	b.send( t, "StartForward" );
	b.run( 2.2 );
	EXPECT_EQ( b.count( "e" ), (size_t) 1 );
	EXPECT_EQ( b.count( "c" ), (size_t) 0 );
	EXPECT_TRUE( ::near( ::at( t ), { 8, 0, 0 }, 1.0e-4f ) );
	b.send( *b.entities[2], "DisableAlternatePath" );
	// c the end of the line: it stops at b
	b.send( *b.entities[3], "DisablePath" );
	b.send( t, "TeleportToPathTrack", limen::io::Parameter( "a" ) );
	EXPECT_EQ( b.count( "OnTeleport" ), (size_t) 0 ); // OnTeleport is the node's output, not the train's
	b.send( t, "StartForward" );
	b.run( 2.0 );
	EXPECT_TRUE( ::near( ::at( t ), { 4, 0, 0 }, 1.0e-4f ) );
	EXPECT_FALSE( limen::PathFollowerBehavior::moving( t ) );
	b.send( *b.entities[3], "EnablePath" );
	b.send( t, "StartForward" );
	b.run( 0.5 );
	EXPECT_TRUE( ::at( t ).z > 1.0f ); // on to c now the way is open
	b.send( t, "Stop" );
	// d is a teleport node reached from c; c's stopControl gives it c's speed from c
	auto& q = b.make( "q", train( "q", R"("mode": "track", "first": "b", "max": 2, "facing": "none")" ), { "PathFollowerBehavior" } );
	auto& c = *b.entities[3];
	c.getComponent<limen::PathNodeBehavior::State>().stopControl = true;
	b.entities[4]->getComponent<limen::PathNodeBehavior::State>().teleport = true; // d
	limen::io::tick( *b.state );
	b.send( q, "StartForward" );
	b.run( 2.1 ); // 4 m at 2 m/s to c
	EXPECT_FALSE( follower( q ).driven );
	EXPECT_TRUE( ::near( ::at( q ), { 4, 2, 8 }, 1.0e-4f ) ); // at d at once
	EXPECT_NEAR( follower( q ).run.old, 8.0f, 1.0e-4f ); // c's speed, stopped at the end
	// a reversed branch: with b's alternate taken and reversed, going back from c leads to e
	auto& r = b.make( "r", train( "r", R"("mode": "track", "first": "c", "max": 4, "facing": "none")" ), { "PathFollowerBehavior" } );
	b.entities[4]->getComponent<limen::PathNodeBehavior::State>().teleport = false;
	c.getComponent<limen::PathNodeBehavior::State>().stopControl = false;
	auto& bm = b.entities[2]->getComponent<limen::PathNodeBehavior::State>();
	bm.reverseBranch = true;
	b.send( *b.entities[2], "EnableAlternatePath" );
	limen::io::tick( *b.state );
	b.log.clear();
	b.send( r, "StartBackward" );
	b.run( 2.05 ); // and back from e toward b, the node whose alternate e is
	EXPECT_EQ( b.count( "b" ), (size_t) 1 );
	EXPECT_EQ( b.count( "e" ), (size_t) 1 );
	EXPECT_TRUE( ::near( ::at( r ), { 8, 0, 0 }, 0.25f ) );
})

// two trains on one track share its node state: one input to a node affects both
TEST(Path_TwoTrainsShareTheirTracksState, {
	Bench b( 0x50A00004 );
	::track( b );
	auto& t = b.make( "t", train( "t", TRAIN ), { "PathFollowerBehavior" } );
	auto& u = b.make( "u", train( "u", TRAIN ), { "PathFollowerBehavior" } );
	limen::io::tick( *b.state );
	EXPECT_EQ( b.count( "a" ), (size_t) 2 );
	b.send( *b.entities[3], "DisablePath" ); // c
	b.send( t, "StartForward" ); b.send( u, "StartForward" );
	b.run( 2.0 );
	EXPECT_TRUE( ::near( ::at( t ), { 4, 0.5f, 0 }, 1.0e-4f ) && ::near( ::at( u ), { 4, 0.5f, 0 }, 1.0e-4f ) );
	EXPECT_EQ( b.count( "b" ), (size_t) 2 );
	b.send( *b.entities[3], "EnablePath" );
	b.send( t, "StartForward" ); b.send( u, "StartForward" );
	b.run( 2.0 );
	EXPECT_EQ( b.count( "c" ), (size_t) 2 );
	EXPECT_EQ( b.count( "d" ), (size_t) 2 );
	EXPECT_TRUE( ::near( ::at( t ), { 4, 2.5f, 8 }, 1.0e-4f ) && ::near( ::at( u ), { 4, 2.5f, 8 }, 1.0e-4f ) );
})

// a lift goes a leg at a time to its TPathNext link's target, repointed to the next on arrival; the link and its position are recorded
TEST(Path_ALiftsNextLegIsRepointedAndRecorded, {
	Bench b( 0x50A00005 );
	const char* SIGNALS = R"("signals": [ "SwitchLink" ])";
	const auto point = [&]( const char* id, const char* next, const char* more ) {
		const auto links = *next ? FMT_FORMAT( R"({{ "relation": "TPath", "target": "#{}" }}, {})", next, sunk( "OnPass", id ) ) : sunk( "OnPass", id );
		return FMT_FORMAT( R"({{ "io": {{ "id": "{}", "links": [ {} ] }}, "pathNode": {{ "next": "TPath", "alternate": "", {} }} }})", id, links, more );
	};
	b.make( "10", point( "10", "11", R"("speed": 1.5, "stop": true)" ), { "PathNodeBehavior" }, { 0, 0, 0 } );
	b.make( "11", point( "11", "10", R"("speed": 3, "stop": true)" ), { "PathNodeBehavior" }, { 0, 3, 0 } );
	const auto description = FMT_FORMAT( R"({{ "io": {{ "id": "20", {}, "links": [ {{ "relation": "TPathNext", "target": "#11" }}, {} ] }}, "follower": {{ "mode": "elevator", "first": "#10", "target": "TPathNext", "max": 2, "facing": "none" }} }})", SIGNALS, sunk( "OnStart", "OnStart" ) );
	auto& lift = b.make( "lift", description, { "PathFollowerBehavior" }, { 0, 0, 0 } );
	const pod::Transform<> initial = lift.getComponent<pod::Transform<>>();
	limen::io::tick( *b.state );
	EXPECT_FALSE( limen::PathFollowerBehavior::moving( lift ) );
	EXPECT_TRUE( limen::record::capture( lift, initial ).kind == limen::record::Kind::PRISTINE ); // still where it was created
	b.send( lift, "TurnOn" );
	b.run( 1.0 );
	EXPECT_NEAR( ::at( lift ).y, 1.5f, 1.0e-3f ); // its first node's speed
	b.run( 1.1 );
	EXPECT_EQ( b.count( "11" ), (size_t) 1 );
	EXPECT_NEAR( ::at( lift ).y, 3.0f, 1.0e-4f );
	EXPECT_FALSE( limen::PathFollowerBehavior::moving( lift ) );
	const auto links = limen::io::linksOf( lift, "TPathNext" );
	EXPECT_TRUE( links.size() == 1 && links.front()->target == "#10" ); // repointed at the next
	// restored from its record: same position and next leg; told, it goes back at 11's speed
	const auto captured = limen::record::capture( lift, initial );
	EXPECT_TRUE( captured.kind == limen::record::Kind::DIRTY );
	limen::io::detach( lift );
	auto& again = b.make( "again", description, { "PathFollowerBehavior" }, { 0, 0, 0 } );
	EXPECT_TRUE( limen::record::apply( again, captured.bytes ) && limen::record::settle( again, captured.bytes ) );
	limen::io::tick( *b.state );
	const auto relinked = limen::io::linksOf( again, "TPathNext" );
	EXPECT_TRUE( relinked.size() == 1 && relinked.front()->target == "#10" );
	EXPECT_NEAR( ::at( again ).y, 3.0f, 1.0e-4f );
	b.send( again, "TurnOff" );
	b.run( 0.5 );
	EXPECT_NEAR( ::at( again ).y, 1.5f, 1.0e-3f );
	b.run( 0.6 );
	EXPECT_NEAR( ::at( again ).y, 0.0f, 1.0e-4f );
})

#if LIMEN_USE_LGS
// a Dark lift as imported: each TPath link's speed and pause become its TerrPt's leg speed and wait; a path limit stops it there
TEST(Path_ADarkLiftGoesItsLegsAtItsTPathSpeedsAndPauses, {
	Bench b( 0x50A00006 );
	// a Dark object imported: its description's keys, its id, its behaviours bound
	const auto imported = [&]( const ext::lgs::DarkObject& dark, const char* name, const pod::Vector3f& place ) -> limen::Object& {
		limen::graph::ImportContext import;
		const auto& node = limen::graph::ownModel( import ).nodes.emplace_back();
		ext::lgs::describeClass( import, node, dark );
		const auto& built = limen::graph::builderOf( import, node ).draft();
		ext::json::Value keys; // its chain's, farthest first
		const auto chain = built.chain();
		for ( auto it = chain.rbegin(); it != chain.rend(); ++it ) ext::json::overlay( keys, limen::description::toJson( **it )["metadata"] );
		keys["io"]["id"] = built.id.value; // "#id" targets it
		limen::stl::vector<limen::stl::string> names;
		for ( const auto* behavior : built.behaviors ) if ( auto named = limen::instantiator::behaviorNameOf( behavior ); !named.empty() ) names.emplace_back( named );
		auto& e = b.make( name, ext::json::encode( keys ), {}, place );
		for ( const auto& n : names ) if ( n == "PathNodeBehavior" || n == "PathFollowerBehavior" ) limen::instantiator::attach( n, e );
		for ( const auto& n : names ) {
			if ( n == "PathNodeBehavior" ) limen::PathNodeBehavior::initialize( e );
			if ( n == "PathFollowerBehavior" ) limen::PathFollowerBehavior::initialize( e );
		}
		return e;
	};
	using Dark = ext::lgs::DarkObject;
	const auto linked = []( const char* flavor, int32_t object, float speed = 0, float pause = 0, bool limit = true ) { Dark::Link link; link.flavor = flavor; link.object = object; link.speed = speed; link.pause = pause; link.limit = limit; return link; };
	Dark ten, eleven, twelve, elevator;
	ten.id = 10; ten.links = { linked( "TPath", 11, 1.5f, 0.5f, false ) }; ten.from = { linked( "TPathInit", 20 ) };
	eleven.id = 11; eleven.links = { linked( "TPath", 12, 3.0f, 0.5f, false ) };
	twelve.id = 12; twelve.links = { linked( "TPath", 10, 1.0f, 0.0f, true ) };
	elevator.id = 20; elevator.movingTerrain = false; elevator.links = { linked( "TPathInit", 10 ), linked( "TPathNext", 11 ) };
	imported( ten, "10", { 0, 0, 0 } );
	imported( eleven, "11", { 0, 3, 0 } );
	imported( twelve, "12", { 3, 3, 0 } );
	auto& lift = imported( elevator, "lift", { 0, 0, 0 } );
	limen::io::tick( *b.state );
	EXPECT_EQ( follower( lift ).target, limen::stl::string( "TPathNext" ) );
	EXPECT_FALSE( limen::PathFollowerBehavior::moving( lift ) ); // not active: still until told
	b.send( lift, "TurnOn" );
	b.run( 1.0 );
	EXPECT_NEAR( ::at( lift ).y, 1.5f, 1.0e-3f ); // 10's leg: 1.5 m/s
	b.run( 1.25 );
	EXPECT_TRUE( ::near( ::at( lift ), { 0, 3, 0 }, 1.0e-4f ) ); // pausing at 11
	b.run( 0.5 );
	EXPECT_TRUE( ::at( lift ).x > 0.5f && ::at( lift ).x < 1.5f ); // 11's leg, 3 m/s
	b.run( 1.5 );
	EXPECT_TRUE( ::near( ::at( lift ), { 3, 3, 0 }, 1.0e-4f ) ); // 12's path limit stops it
	b.run( 1.0 );
	EXPECT_TRUE( ::near( ::at( lift ), { 3, 3, 0 }, 1.0e-4f ) );
	const auto links = limen::io::linksOf( lift, "TPathNext" );
	EXPECT_TRUE( links.size() == 1 && links.front()->target == "#10" );
})
#endif

// riders move with a follower: bodies by friction, a controller that sets its own velocity on top of its ground's
TEST(Path_WhatStandsOnAFollowerIsCarried, {
	limen::physics::World world; // declared first: destroyed after its bodies' owners
	Bench b( 0x50A00007 );
	b.make( "a", node( "a", "b" ), { "PathNodeBehavior" }, { 0, 0, 0 } );
	b.make( "b", node( "b", "" ), { "PathNodeBehavior" }, { 10, 0, 0 } );
	auto& t = b.make( "t", train( "t", R"("mode": "track", "first": "a", "max": 2, "facing": "none")" ), { "PathFollowerBehavior" } );
	auto& platform = ::shaped( world, t, pod::AABB{ { -2, -0.25f, -2 }, { 2, 0.25f, 2 } }, 0.0f );
	limen::physics::update( platform );
	limen::Object crateObj, riderObj;
	crateObj.setUid(); riderObj.setUid();
	auto& crate = ::shaped( world, crateObj, pod::AABB{ { -0.25f, -0.25f, -0.25f }, { 0.25f, 0.25f, 0.25f } }, 1.0f );
	crate.transform->position = { -1, 0.5f, 0 };
	limen::physics::update( crate );
	auto& rider = ::shaped( world, riderObj, pod::AABB{ { -0.3f, -0.5f, -0.3f }, { 0.3f, 0.5f, 0.3f } }, 80.0f );
	rider.transform->position = { 1, 0.75f, 0 };
	limen::physics::update( rider );
	const float dt = limen::physics::settings.timestep;
	pod::Vector3f ground = {};
	struct { size_t uid = 0; pod::Vector3f velocity = {}; } was;
	// a controller setting its velocity each tick, as player movement does: its own relative to its ground, damped like a walk, plus the ground's
	// on the same ground as last tick, the ground's change since carries it whole
	const auto controlled = [&]() {
		const auto* on = rider.activity.referenceFrame;
		const size_t uid = on && on->object ? on->object->uid() : 0;
		ground = on ? limen::physics::groundVelocity( rider ) : pod::Vector3f{};
		auto own = rider.velocity - ( uid && uid == was.uid ? was.velocity : ground );
		own.x *= 0.5f; own.z *= 0.5f;
		limen::physics::setVelocity( rider, own + ground );
		was.uid = uid; was.velocity = ground;
	};
	b.run( 0.5, dt, &world, controlled ); // settle
	b.send( t, "StartForward" );
	b.run( 2.0, dt, &world, controlled );
	const float moved = platform.transform->position.x;
	EXPECT_NEAR( moved, 4.0f, 0.1f ); // 2 m/s
	EXPECT_NEAR( ground.x, 2.0f, 1.0e-3f );
	EXPECT_NEAR( crate.velocity.x, 2.0f, 0.1f ); // by friction: slips at the start, then matches
	EXPECT_TRUE( crate.transform->position.x > platform.transform->position.x - 2.0f && crate.transform->position.y > 0.4f ); // still on it
	EXPECT_NEAR( rider.transform->position.x - 1.0f, moved, 0.05f );
	// stopped: so is what is on it
	b.send( t, "Stop" );
	b.run( 0.5, dt, &world, controlled );
	EXPECT_NEAR( limen::vector::norm( platform.velocity ), 0.0f, 1.0e-4f );
	EXPECT_NEAR( rider.velocity.x, 0.0f, 0.05f );
})
