// paths on a clock of their own (`test Path`): trains along their nodes, what they say and what they share, corners waited at, a lift's legs, what rides one
#include "behavior.h"
#include <uf/engine/description/description.h>
#include <uf/engine/io/io.h>
#include <uf/engine/object/object.h>
#include <uf/engine/instantiator/instantiator.h>
#include <uf/engine/record/entity.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/tests/tests.h>
#include <uf/utils/io/fmt.h>
#if UF_USE_LGS
#include <uf/ext/lgs/mis.h>
#endif

#include <algorithm>
#include <memory>

namespace {
	ext::json::Value json( const uf::stl::string& text ) { ext::json::Value v; ext::json::decode( v, text ); return v; }
	uf::stl::string sunk( const char* output, const char* said ) { return FMT_FORMAT( R"({{ "relation": "{}", "target": "sink", "data": {{ "input": "Hit", "parameter": "{}" }} }})", output, said ); }
	// a node at a place: its next (and alternate), its OnPass said to the sink as its name, what else it says
	uf::stl::string node( const char* name, const char* next, const char* more = "", const char* alternate = "" ) {
		uf::stl::string links = sunk( "OnPass", name );
		if ( *next ) links += FMT_FORMAT( R"(, {{ "relation": "next", "target": "{}" }})", next );
		if ( *alternate ) links += FMT_FORMAT( R"(, {{ "relation": "alternate", "target": "{}" }})", alternate );
		return FMT_FORMAT( R"({{ "io": {{ "name": "{}", "links": [ {} ] }}, "pathNode": {{ {} }} }})", name, links, more );
	}
	uf::stl::string train( const char* name, const char* follower ) {
		return FMT_FORMAT( R"({{ "io": {{ "name": "{}", "links": [ {}, {} ] }}, "follower": {{ {} }} }})", name, sunk( "OnStart", "OnStart" ), sunk( "OnTeleport", "OnTeleport" ), follower );
	}

	// a scene's I/O of its own on a clock of its own, a sink that logs what it is sent, and the classes made on entities of it
	struct Bench {
		size_t key;
		double clock = 100.0;
		uf::io::State* state;
		uf::stl::vector<std::unique_ptr<uf::Object>> made;
		uf::stl::vector<uf::stl::string> log;

		explicit Bench( size_t key ) : key( key ), state( uf::io::stateOf( key ) ) {
			state->clock = &clock;
			auto& sink = make( "sink", R"({ "io": { "name": "sink" } })", {} );
			uf::io::declare( sink, uf::io::Input{ "Hit", uf::io::Kind::STRING, "", [this]( uf::Entity&, const uf::io::Message& m ) { log.emplace_back( m.parameter.text ); } } );
		}
		~Bench() { for ( auto& e : made ) uf::io::detach( *e ); made.clear(); uf::io::forget( key ); }
		uf::Object& make( const char* name, const uf::stl::string& description, std::initializer_list<const char*> behaviors, const pod::Vector3f& at = {} ) {
			auto& e = *made.emplace_back( std::make_unique<uf::Object>() );
			e.setUid();
			e.setName( name );
			e.getComponent<pod::Transform<>>().position = at;
			uf::description::describe( e, json( description ) );
			e.getComponent<uf::io::Links>().scope = uf::io::scopeOf( "test://path" );
			uf::io::attach( e, key );
			for ( const char* behavior : behaviors ) uf::instantiator::bind( behavior, e );
			for ( const char* behavior : behaviors ) {
				if ( uf::stl::string( behavior ) == "PathNodeBehavior" ) ext::PathNodeBehavior::initialize( e );
				if ( uf::stl::string( behavior ) == "PathFollowerBehavior" ) ext::PathFollowerBehavior::initialize( e );
			}
			return e;
		}
		void send( uf::Object& e, const char* input, const uf::io::Parameter& parameter = {} ) {
			uf::io::Message m; m.input = input; m.parameter = parameter;
			uf::io::input( e, m );
			uf::io::tick( *state );
		}
		// its time goes on, a step at a time; a follower moves each step (and the physics, where there is a world)
		void run( double seconds, float dt = 0.05f, pod::World* world = nullptr, const std::function<void()>& each = {} ) {
			for ( double end = clock + seconds - 1.0e-6; clock < end; ) {
				for ( auto& e : made ) if ( e->hasComponent<ext::PathFollowerBehavior::Metadata>() ) ext::PathFollowerBehavior::advance( *e, dt );
				if ( each ) each();
				if ( world ) uf::physics::step( *world, dt );
				clock += dt;
				uf::io::tick( *state );
			}
		}
		size_t count( const char* said ) const { return std::count( log.begin(), log.end(), uf::stl::string( said ) ); }
	};
	// a body of a shape and mass in a world of its own
	template<typename T> pod::PhysicsBody& shaped( pod::World& world, uf::Object& object, const T& shape, float mass ) { return uf::physics::initialize( uf::physics::create( world, object, mass ), shape ); }
	pod::Vector3f at( uf::Object& e ) { return e.getComponent<pod::Transform<>>().position; }
	bool near( const pod::Vector3f& a, const pod::Vector3f& b, float eps ) { return uf::vector::norm( a - b ) < eps; }
	ext::PathFollowerBehavior::Metadata& follower( uf::Object& e ) { return e.getComponent<ext::PathFollowerBehavior::Metadata>(); }

	// a track: a (0 0 0) to b (4 0 0) to c (4 0 4, 8 m/s on from it) to d (4 2 8); b's alternate e (8 0 0)
	void track( Bench& b ) {
		b.make( "a", node( "a", "b" ), { "PathNodeBehavior" }, { 0, 0, 0 } );
		b.make( "b", node( "b", "c", "", "e" ), { "PathNodeBehavior" }, { 4, 0, 0 } );
		b.make( "c", node( "c", "d", R"("speed": 8)" ), { "PathNodeBehavior" }, { 4, 0, 4 } );
		b.make( "d", node( "d", "" ), { "PathNodeBehavior" }, { 4, 2, 8 } );
		b.make( "e", node( "e", "" ), { "PathNodeBehavior" }, { 8, 0, 0 } );
	}
	const char* TRAIN = R"("mode": "track", "first": "a", "max": 4, "offset": [ 0, 0.5, 0 ], "wheels": 1, "driven": false)";
}

// a train is put on its first node facing along its track (its OnPass), and goes when it is told at its most, at its nodes' speeds where it is not driven,
// each node's OnPass as it comes to it; it stops at the end of the line facing up its last stretch (`test Path`)
TEST(Path_ATrainGoesAlongItsTrackAtItsSpeedAndStopsAtTheEnd, {
	Bench b( 0x50A00001 );
	::track( b );
	auto& t = b.make( "t", train( "t", TRAIN ), { "PathFollowerBehavior" } );
	uf::io::tick( *b.state ); // (its scene's start: put on its first node)
	EXPECT_TRUE( ::near( ::at( t ), { 0, 0.5f, 0 }, 1.0e-4f ) );
	const auto facing = uf::quaternion::rotate( t.getComponent<pod::Transform<>>().orientation, pod::Vector3f{ 0, 0, 1 } );
	EXPECT_NEAR( facing.x, 1.0f, 1.0e-4f ); // (toward b)
	EXPECT_TRUE( b.log == uf::stl::vector<uf::stl::string>( { "a" } ) );
	EXPECT_FALSE( ext::PathFollowerBehavior::moving( t ) ); // (speed 0: still until it is told)
	b.send( t, "StartForward" );
	EXPECT_EQ( b.count( "OnStart" ), (size_t) 1 );
	b.run( 0.5 );
	EXPECT_TRUE( ::near( ::at( t ), { 2, 0.5f, 0 }, 1.0e-3f ) ); // (4 m a second)
	b.run( 0.55 );
	EXPECT_EQ( b.count( "b" ), (size_t) 1 );
	b.run( 1.0 );
	EXPECT_EQ( b.count( "c" ), (size_t) 1 );
	b.run( 0.6 ); // (8 m a second from c: d in 0.56 s)
	EXPECT_TRUE( b.log == uf::stl::vector<uf::stl::string>( { "a", "OnStart", "b", "c", "d" } ) );
	EXPECT_TRUE( ::near( ::at( t ), { 4, 2.5f, 8 }, 1.0e-4f ) );
	EXPECT_FALSE( ext::PathFollowerBehavior::moving( t ) );
	const auto up = uf::quaternion::rotate( t.getComponent<pod::Transform<>>().orientation, pod::Vector3f{ 0, 0, 1 } );
	EXPECT_TRUE( up.y > 0.3f && up.z > 0.8f ); // (up the last stretch, as it goes on past the end)
	// back the way it came, at its most from where it stopped (c's speed is for one going on from it: not driven, it takes it)
	b.log.clear();
	b.send( t, "StartBackward" );
	b.run( 1.2 );
	EXPECT_TRUE( b.log == uf::stl::vector<uf::stl::string>( { "OnStart", "c" } ) ); // (no OnPass for d, where it was)
	b.send( t, "Stop" );
	EXPECT_FALSE( ext::PathFollowerBehavior::moving( t ) );
	const auto stopped = ::at( t );
	b.run( 0.5 );
	EXPECT_TRUE( ::near( ::at( t ), stopped, 1.0e-6f ) );
	b.send( t, "Resume" );
	EXPECT_TRUE( ext::PathFollowerBehavior::moving( t ) );
	EXPECT_NEAR( follower( t ).run.speed, 8.0f, 1.0e-4f );
})

// one that waits at its corners: put on the first, goes when it is told, waits at each its wait, and stops where one says it waits to be told
TEST(Path_ACornerTrainWaitsAtEachCornerItsWait, {
	Bench b( 0x50A00002 );
	b.make( "a", node( "a", "b" ), { "PathNodeBehavior" }, { 0, 0, 0 } );
	b.make( "b", node( "b", "c", R"("wait": 1)" ), { "PathNodeBehavior" }, { 4, 0, 0 } );
	b.make( "c", node( "c", "d", R"("stop": true, "speed": 8)" ), { "PathNodeBehavior" }, { 4, 0, 4 } );
	b.make( "d", node( "d", "" ), { "PathNodeBehavior" }, { 12, 0, 4 } );
	auto& t = b.make( "t", train( "t", R"("mode": "corners", "first": "a", "max": 4, "facing": "none", "offset": [ 0, -1, 0 ])" ), { "PathFollowerBehavior" } );
	uf::io::tick( *b.state );
	EXPECT_TRUE( ::near( ::at( t ), { 0, -1, 0 }, 1.0e-4f ) );
	EXPECT_TRUE( b.log.empty() ); // (no OnPass for where it is put, as Source's)
	b.send( t, "Start" );
	b.run( 1.05 );
	EXPECT_EQ( b.count( "b" ), (size_t) 1 );
	b.send( t, "Start" ); // (not while it waits its while, as Source's)
	b.run( 0.8 );
	EXPECT_TRUE( ::near( ::at( t ), { 4, -1, 0 }, 1.0e-4f ) ); // (waiting at b)
	b.run( 0.5 );
	EXPECT_TRUE( ::at( t ).z > 0.5f && ::at( t ).z < 3.5f ); // (on to c after its wait)
	b.run( 1.0 );
	EXPECT_EQ( b.count( "c" ), (size_t) 1 );
	b.run( 1.0 );
	EXPECT_TRUE( ::near( ::at( t ), { 4, -1, 4 }, 1.0e-4f ) ); // (c says it waits until it is told)
	b.send( t, "Start" );
	b.run( 0.5 );
	EXPECT_TRUE( ::near( ::at( t ), { 8, -1, 4 }, 1.0e-3f ) ); // (at c's speed on from it)
	b.send( t, "Stop" ); b.run( 0.5 );
	EXPECT_TRUE( ::near( ::at( t ), { 8, -1, 4 }, 1.0e-3f ) );
	b.send( t, "Toggle" ); b.run( 1.0 );
	EXPECT_EQ( b.count( "d" ), (size_t) 1 );
	EXPECT_TRUE( ::near( ::at( t ), { 12, -1, 4 }, 1.0e-4f ) );
})

// a node's alternate taken is the way on; the end of the line (disabled) stops a train before it; a node that is teleported to is gone to at once; a node
// that stops a train's control makes it take its nodes' speeds; a branch that reverses is the way back
TEST(Path_AlternatePathsAndTheNodesFlags, {
	Bench b( 0x50A00003 );
	::track( b );
	auto& t = b.make( "t", train( "t", R"("mode": "track", "first": "a", "max": 4, "facing": "none")" ), { "PathFollowerBehavior" } );
	uf::io::tick( *b.state );
	b.send( *b.made[2], "EnableAlternatePath" ); // (b)
	b.send( t, "StartForward" );
	b.run( 2.2 );
	EXPECT_EQ( b.count( "e" ), (size_t) 1 );
	EXPECT_EQ( b.count( "c" ), (size_t) 0 );
	EXPECT_TRUE( ::near( ::at( t ), { 8, 0, 0 }, 1.0e-4f ) );
	b.send( *b.made[2], "DisableAlternatePath" );
	// c the end of the line: it stops at b
	b.send( *b.made[3], "DisablePath" );
	b.send( t, "TeleportToPathTrack", uf::io::Parameter( "a" ) );
	EXPECT_EQ( b.count( "OnTeleport" ), (size_t) 0 ); // (a node's OnTeleport, not the train's)
	b.send( t, "StartForward" );
	b.run( 2.0 );
	EXPECT_TRUE( ::near( ::at( t ), { 4, 0, 0 }, 1.0e-4f ) );
	EXPECT_FALSE( ext::PathFollowerBehavior::moving( t ) );
	b.send( *b.made[3], "EnablePath" );
	b.send( t, "StartForward" );
	b.run( 0.5 );
	EXPECT_TRUE( ::at( t ).z > 1.0f ); // (on to c now its way is open)
	b.send( t, "Stop" );
	// d is teleported to as it comes to c; c stops its control: it goes at c's speed from c
	auto& q = b.make( "q", train( "q", R"("mode": "track", "first": "b", "max": 2, "facing": "none")" ), { "PathFollowerBehavior" } );
	auto& c = *b.made[3];
	c.getComponent<ext::PathNodeBehavior::Metadata>().stopControl = true;
	b.made[4]->getComponent<ext::PathNodeBehavior::Metadata>().teleport = true; // (d)
	uf::io::tick( *b.state );
	b.send( q, "StartForward" );
	b.run( 2.1 ); // (4 m at 2 m/s to c)
	EXPECT_FALSE( follower( q ).driven );
	EXPECT_TRUE( ::near( ::at( q ), { 4, 2, 8 }, 1.0e-4f ) ); // (at d at once)
	EXPECT_NEAR( follower( q ).run.old, 8.0f, 1.0e-4f ); // (c's speed, stopped at the end)
	// a reversed branch: e's way back is b's alternate (b's alternate taken, its branch reversed: going back from c it goes to e)
	auto& r = b.make( "r", train( "r", R"("mode": "track", "first": "c", "max": 4, "facing": "none")" ), { "PathFollowerBehavior" } );
	b.made[4]->getComponent<ext::PathNodeBehavior::Metadata>().teleport = false;
	c.getComponent<ext::PathNodeBehavior::Metadata>().stopControl = false;
	auto& bm = b.made[2]->getComponent<ext::PathNodeBehavior::Metadata>();
	bm.reverseBranch = true;
	b.send( *b.made[2], "EnableAlternatePath" );
	uf::io::tick( *b.state );
	b.log.clear();
	b.send( r, "StartBackward" );
	b.run( 2.05 ); // (and back from e toward b: e's way back is the one whose alternate it is)
	EXPECT_EQ( b.count( "b" ), (size_t) 1 );
	EXPECT_EQ( b.count( "e" ), (size_t) 1 );
	EXPECT_TRUE( ::near( ::at( r ), { 8, 0, 0 }, 0.25f ) );
})

// two trains on one track share its state: one input to a node is what both find there
TEST(Path_TwoTrainsShareTheirTracksState, {
	Bench b( 0x50A00004 );
	::track( b );
	auto& t = b.make( "t", train( "t", TRAIN ), { "PathFollowerBehavior" } );
	auto& u = b.make( "u", train( "u", TRAIN ), { "PathFollowerBehavior" } );
	uf::io::tick( *b.state );
	EXPECT_EQ( b.count( "a" ), (size_t) 2 );
	b.send( *b.made[3], "DisablePath" ); // (c)
	b.send( t, "StartForward" ); b.send( u, "StartForward" );
	b.run( 2.0 );
	EXPECT_TRUE( ::near( ::at( t ), { 4, 0.5f, 0 }, 1.0e-4f ) && ::near( ::at( u ), { 4, 0.5f, 0 }, 1.0e-4f ) );
	EXPECT_EQ( b.count( "b" ), (size_t) 2 );
	b.send( *b.made[3], "EnablePath" );
	b.send( t, "StartForward" ); b.send( u, "StartForward" );
	b.run( 2.0 );
	EXPECT_EQ( b.count( "c" ), (size_t) 2 );
	EXPECT_EQ( b.count( "d" ), (size_t) 2 );
	EXPECT_TRUE( ::near( ::at( t ), { 4, 2.5f, 8 }, 1.0e-4f ) && ::near( ::at( u ), { 4, 2.5f, 8 }, 1.0e-4f ) );
})

// a lift: a leg at a time to where its link of TPathNext points, pointed at the next as it gets there; that link and where it is are kept in a record
TEST(Path_ALiftsNextLegIsRepointedAndKeptInARecord, {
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
	const pod::Transform<> made = lift.getComponent<pod::Transform<>>();
	uf::io::tick( *b.state );
	EXPECT_FALSE( ext::PathFollowerBehavior::moving( lift ) );
	EXPECT_TRUE( uf::record::capture( lift, made ).kind == uf::record::Kind::PRISTINE ); // (as it was made: still where it is)
	b.send( lift, "TurnOn" );
	b.run( 1.0 );
	EXPECT_NEAR( ::at( lift ).y, 1.5f, 1.0e-3f ); // (its first node's speed)
	b.run( 1.1 );
	EXPECT_EQ( b.count( "11" ), (size_t) 1 );
	EXPECT_NEAR( ::at( lift ).y, 3.0f, 1.0e-4f );
	EXPECT_FALSE( ext::PathFollowerBehavior::moving( lift ) );
	const auto links = uf::io::linksOf( lift, "TPathNext" );
	EXPECT_TRUE( links.size() == 1 && links.front()->target == "#10" ); // (pointed at the next)
	// a record of it: made again, it is where it was, its next leg pointed where it was; told, it goes back at 11's speed
	const auto kept = uf::record::capture( lift, made );
	EXPECT_TRUE( kept.kind == uf::record::Kind::DIRTY );
	uf::io::detach( lift );
	auto& again = b.make( "again", description, { "PathFollowerBehavior" }, { 0, 0, 0 } );
	EXPECT_TRUE( uf::record::apply( again, kept.bytes ) && uf::record::settle( again, kept.bytes ) );
	uf::io::tick( *b.state );
	const auto relinked = uf::io::linksOf( again, "TPathNext" );
	EXPECT_TRUE( relinked.size() == 1 && relinked.front()->target == "#10" );
	EXPECT_NEAR( ::at( again ).y, 3.0f, 1.0e-4f );
	b.send( again, "TurnOff" );
	b.run( 0.5 );
	EXPECT_NEAR( ::at( again ).y, 1.5f, 1.0e-3f );
	b.run( 0.6 );
	EXPECT_NEAR( ::at( again ).y, 0.0f, 1.0e-4f );
})

#if UF_USE_LGS
// a Dark lift as its importer says it: its TPath links' speed and pause, read at import, are each TerrPt's leg on from it and its wait there; a path limit
// stops it there (`test Path`)
TEST(Path_ADarkLiftGoesItsLegsAtItsTPathSpeedsAndPauses, {
	Bench b( 0x50A00006 );
	// what its importer made of a Dark object: its description's keys, its id, its behaviours bound
	const auto imported = [&]( const ext::lgs::DarkObject& dark, const char* name, const pod::Vector3f& place ) -> uf::Object& {
		uf::graph::ImportContext graph;
		const auto& node = uf::graph::ownModel( graph ).nodes.emplace_back();
		ext::lgs::describeClass( graph, node, dark );
		const auto& built = uf::graph::builderOf( graph, node ).description();
		auto keys = uf::description::under( built, "" );
		keys["io"]["id"] = built.id.value; // ("#id" targets it)
		uf::stl::vector<uf::stl::string> names;
		for ( const auto* behavior : built.behaviors ) for ( const auto& [ named, registered ] : *uf::instantiator::behaviors ) if ( &registered == behavior ) names.emplace_back( named );
		auto& e = b.make( name, ext::json::encode( keys ), {}, place );
		for ( const auto& n : names ) if ( n == "PathNodeBehavior" || n == "PathFollowerBehavior" ) uf::instantiator::bind( n, e );
		for ( const auto& n : names ) {
			if ( n == "PathNodeBehavior" ) ext::PathNodeBehavior::initialize( e );
			if ( n == "PathFollowerBehavior" ) ext::PathFollowerBehavior::initialize( e );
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
	uf::io::tick( *b.state );
	EXPECT_EQ( follower( lift ).target, uf::stl::string( "TPathNext" ) );
	EXPECT_FALSE( ext::PathFollowerBehavior::moving( lift ) ); // (not active: still until it is told)
	b.send( lift, "TurnOn" );
	b.run( 1.0 );
	EXPECT_NEAR( ::at( lift ).y, 1.5f, 1.0e-3f ); // (10's leg: 1.5 m/s)
	b.run( 1.25 );
	EXPECT_TRUE( ::near( ::at( lift ), { 0, 3, 0 }, 1.0e-4f ) ); // (at 11, its pause)
	b.run( 0.5 );
	EXPECT_TRUE( ::at( lift ).x > 0.5f && ::at( lift ).x < 1.5f ); // (on after it: 11's leg, 3 m/s)
	b.run( 1.5 );
	EXPECT_TRUE( ::near( ::at( lift ), { 3, 3, 0 }, 1.0e-4f ) ); // (12's path limit: it stops there)
	b.run( 1.0 );
	EXPECT_TRUE( ::near( ::at( lift ), { 3, 3, 0 }, 1.0e-4f ) );
	const auto links = uf::io::linksOf( lift, "TPathNext" );
	EXPECT_TRUE( links.size() == 1 && links.front()->target == "#10" );
})
#endif

// what stands on a follower that moves goes with it: what has mass by friction, what sets its own velocity (a player) on top of its ground's
TEST(Path_WhatStandsOnAFollowerIsCarried, {
	pod::World world; // (what has bodies in it goes before it)
	Bench b( 0x50A00007 );
	b.make( "a", node( "a", "b" ), { "PathNodeBehavior" }, { 0, 0, 0 } );
	b.make( "b", node( "b", "" ), { "PathNodeBehavior" }, { 10, 0, 0 } );
	auto& t = b.make( "t", train( "t", R"("mode": "track", "first": "a", "max": 2, "facing": "none")" ), { "PathFollowerBehavior" } );
	auto& platform = ::shaped( world, t, pod::AABB{ { -2, -0.25f, -2 }, { 2, 0.25f, 2 } }, 0.0f );
	uf::physics::update( platform );
	uf::Object crateObj, riderObj;
	crateObj.setUid(); riderObj.setUid();
	auto& crate = ::shaped( world, crateObj, pod::AABB{ { -0.25f, -0.25f, -0.25f }, { 0.25f, 0.25f, 0.25f } }, 1.0f );
	crate.transform->position = { -1, 0.5f, 0 };
	uf::physics::update( crate );
	auto& rider = ::shaped( world, riderObj, pod::AABB{ { -0.3f, -0.5f, -0.3f }, { 0.3f, 0.5f, 0.3f } }, 80.0f );
	rider.transform->position = { 1, 0.75f, 0 };
	uf::physics::update( rider );
	const float dt = uf::physics::settings.timestep;
	pod::Vector3f ground = {};
	struct { size_t uid = 0; pod::Vector3f velocity = {}; } was;
	// (a controller that sets its own velocity each tick, as a player's movement does: its own against its ground (on the same ground, what that did since
	// carries it whole), slowed as a walk is, and its ground's given back)
	const auto controlled = [&]() {
		const auto* on = rider.activity.referenceFrame;
		const size_t uid = on && on->object ? on->object->getUid() : 0;
		ground = on ? uf::physics::groundVelocity( rider ) : pod::Vector3f{};
		auto own = rider.velocity - ( uid && uid == was.uid ? was.velocity : ground );
		own.x *= 0.5f; own.z *= 0.5f;
		uf::physics::setVelocity( rider, own + ground );
		was.uid = uid; was.velocity = ground;
	};
	b.run( 0.5, dt, &world, controlled ); // (settled on it)
	b.send( t, "StartForward" );
	b.run( 2.0, dt, &world, controlled );
	const float moved = platform.transform->position.x;
	EXPECT_NEAR( moved, 4.0f, 0.1f ); // (2 m/s)
	EXPECT_NEAR( ground.x, 2.0f, 1.0e-3f );
	EXPECT_NEAR( crate.velocity.x, 2.0f, 0.1f ); // (by friction: it slips as it starts, then goes as it does)
	EXPECT_TRUE( crate.transform->position.x > platform.transform->position.x - 2.0f && crate.transform->position.y > 0.4f ); // (on it)
	EXPECT_NEAR( rider.transform->position.x - 1.0f, moved, 0.05f );
	// stopped: so is what is on it
	b.send( t, "Stop" );
	b.run( 0.5, dt, &world, controlled );
	EXPECT_NEAR( uf::vector::norm( platform.velocity ), 0.0f, 1.0e-4f );
	EXPECT_NEAR( rider.velocity.x, 0.0f, 0.05f );
})
