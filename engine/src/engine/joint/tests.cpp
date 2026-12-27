// joints between bodies by name, made, stepped, broken and turned off (`test Joint`), and a body held still let move (EnableMotion)
#include "joint.h"
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/object/behavior.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/physics.h>
#include <limen/ext/json/json.h>
#include <limen/utils/tests/tests.h>

#include <memory>

namespace {
	ext::json::Value json( const limen::stl::string& text ) { ext::json::Value v; ext::json::decode( v, text ); return v; }

	struct Bench {
		size_t key;
		double clock = 100.0;
		limen::io::State* state;
		limen::physics::World world;
		limen::stl::vector<std::unique_ptr<limen::Object>> entities;
		limen::stl::vector<limen::stl::string> log;

		explicit Bench( size_t key ) : key( key ), state( limen::io::stateOf( key ) ) { state->clock = &clock; world.gravity = { 0, -9.81f, 0 }; }
		~Bench() {
			for ( auto& e : entities ) { if ( e->hasComponent<limen::JointBehavior::State>() ) limen::JointBehavior::destroy( *e ); limen::io::detach( *e ); }
			for ( auto& e : entities ) if ( e->hasComponent<pod::PhysicsBody>() && e->getComponent<pod::PhysicsBody>().world ) limen::physics::destroy( *e );
			entities.clear();
			limen::io::forget( key );
		}
		limen::Object& named( const char* name, const limen::stl::string& description = "{}" ) {
			auto& e = *entities.emplace_back( std::make_unique<limen::Object>() );
			e.setUid();
			e.setName( name );
			auto d = json( description );
			d["io"]["name"] = name;
			limen::description::describe( e, d );
			limen::io::attach( e, key );
			return e;
		}
		// a box of a metre, its mass, where it is
		pod::PhysicsBody& box( const char* name, const pod::Vector3f& at, float mass ) {
			auto& e = named( name );
			e.getComponent<pod::Transform<>>().position = at;
			auto& body = limen::physics::initialize( limen::physics::create( world, e, mass ), pod::OBB{ .center = {}, .extent = { 0.5f, 0.5f, 0.5f } } );
			limen::physics::update( body );
			return body;
		}
		limen::Object& joint( const char* name, const limen::stl::string& description, const pod::Vector3f& at = {} ) {
			auto& e = named( name, description );
			e.getComponent<pod::Transform<>>().position = at;
			limen::instantiator::attach( "JointBehavior", e );
			limen::JointBehavior::initialize( e );
			limen::io::addOutput( e, "OnBreak sink:Hit::0:-1" );
			limen::JointBehavior::tick( e );
			return e;
		}
		void sink() {
			auto& s = named( "sink" );
			limen::io::declare( s, limen::io::Input{ "Hit", limen::io::Kind::ANY, "", [this]( limen::Entity&, const limen::io::Message& m ) { log.emplace_back( m.input ); } } );
		}
		void step( int steps, limen::Object* tick = nullptr ) {
			for ( int i = 0; i < steps; ++i ) {
				limen::physics::step( world, 1.0f / 60.0f );
				if ( tick ) limen::JointBehavior::tick( *tick );
				clock += 1.0 / 60.0;
				limen::io::tick( *state );
			}
		}
		void send( limen::Object& e, const char* input, const limen::io::Parameter& parameter = {} ) {
			limen::io::Message m; m.input = input; m.parameter = parameter;
			limen::io::input( e, m );
			limen::io::tick( *state );
		}
	};
	float distance( const pod::PhysicsBody& body, const pod::Vector3f& from ) { return limen::vector::norm( body.transform->position - from ); }
}

// a ball joint holds a box to the world where the joint is: it swings down about it, its distance kept, as the world's end is its own still body
TEST(Joint_ABallHoldsABodyToTheWorldWhereItIs, {
	Bench b( 0x4A4F0001 );
	auto& box = b.box( "box", { 1, 0, 0 }, 1.0f );
	auto& j = b.joint( "j", R"({ "joint": { "kind": "ball", "a": "box" } })" );
	EXPECT_TRUE( limen::JointBehavior::made( j ) );
	EXPECT_EQ( box.activity.constraints, (uint32_t) 1 );
	float lowest = 0.0f;
	for ( int i = 0; i < 90; ++i ) { b.step( 1 ); lowest = std::min( lowest, box.transform->position.y ); EXPECT_NEAR( ::distance( box, {} ), 1.0f, 0.05f ); }
	EXPECT_TRUE( lowest < -0.9f ); // swung down through below it
	// turned off, it falls
	b.send( j, "TurnOff" );
	limen::JointBehavior::tick( j );
	EXPECT_FALSE( limen::JointBehavior::made( j ) );
	EXPECT_EQ( box.activity.constraints, (uint32_t) 0 );
})

// more load than it holds breaks it, once: OnBreak, broken, what it held falls; TurnOn makes it again where they are
TEST(Joint_TooMuchLoadBreaksIt, {
	Bench b( 0x4A4F0002 );
	b.sink();
	auto& box = b.box( "heavy", { 0, -1, 0 }, 10.0f ); // 98 N hanging
	auto& j = b.joint( "j", R"({ "joint": { "kind": "ball", "a": "heavy", "break": { "force": 50 } } })" );
	EXPECT_TRUE( limen::JointBehavior::made( j ) );
	b.step( 30, &j );
	EXPECT_FALSE( limen::JointBehavior::made( j ) );
	EXPECT_TRUE( j.getComponent<limen::JointBehavior::State>().broken );
	EXPECT_EQ( b.log.size(), (size_t) 1 );
	EXPECT_TRUE( box.transform->position.y < -1.5f ); // falling
	b.send( j, "TurnOn" );
	limen::JointBehavior::tick( j );
	EXPECT_TRUE( limen::JointBehavior::made( j ) );
	EXPECT_FALSE( j.getComponent<limen::JointBehavior::State>().broken );
})

// a hinge between two bodies turns about its axis alone; a motor turns what it holds at its speed (degrees/s) about its axis
TEST(Joint_AHingeTurnsAboutItsAxisAndAMotorAtItsSpeed, {
	Bench b( 0x4A4F0003 );
	b.world.gravity = {};
	auto& door = b.box( "door", { 1, 0, 0 }, 5.0f );
	auto& j = b.joint( "hinge", R"({ "joint": { "kind": "hinge", "a": "door", "axis": [ 0, 1, 0 ] } })" );
	EXPECT_TRUE( limen::JointBehavior::made( j ) );
	limen::physics::applyImpulse( door, { 0, 0, 5 } ); // pushed round and up at once
	limen::physics::applyImpulse( door, { 0, 5, 0 } );
	b.step( 30 );
	EXPECT_NEAR( door.transform->position.y, 0.0f, 0.02f ); // only about y
	EXPECT_NEAR( ::distance( door, {} ), 1.0f, 0.02f );
	EXPECT_TRUE( std::fabs( door.transform->position.z ) > 0.1f );

	auto& wheel = b.box( "wheel", { 0, 0, 5 }, 2.0f );
	auto& m = b.joint( "motor", R"({ "joint": { "kind": "motor", "a": "wheel", "axis": [ 1, 0, 0 ], "speed": 90 } })" );
	EXPECT_TRUE( limen::JointBehavior::made( m ) );
	b.step( 30 );
	EXPECT_NEAR( wheel.angularVelocity.x, 3.14159265f / 2.0f, 0.02f );
	EXPECT_NEAR( wheel.angularVelocity.y, 0.0f, 1.0e-3f );
	EXPECT_NEAR( wheel.transform->position.z, 5.0f, 1.0e-3f ); // turned, not held anywhere
	b.send( m, "SetSpeed", limen::io::Parameter::of( -45.0f ) );
	b.step( 30 );
	EXPECT_NEAR( wheel.angularVelocity.x, -3.14159265f / 4.0f, 0.02f );
})

// what it names that has no body yet: it waits, and is made once there is one
TEST(Joint_ItWaitsForWhatItNames, {
	Bench b( 0x4A4F0004 );
	auto& j = b.joint( "j", R"({ "joint": { "kind": "weld", "a": "late" } })" );
	EXPECT_FALSE( limen::JointBehavior::made( j ) );
	b.box( "late", { 0, 1, 0 }, 1.0f );
	limen::JointBehavior::tick( j );
	EXPECT_TRUE( limen::JointBehavior::made( j ) );
})

// a body held still keeps its mass and moves once let (EnableMotion), held again by DisableMotion
TEST(Joint_ABodyHeldStillMovesWhenLet, {
	Bench b( 0x4A4F0005 );
	auto& body = b.box( "crate", { 0, 5, 0 }, 3.0f );
	auto& crate = b.entities.back();
	crate->getComponent<limen::ObjectBehavior::State>(); // (an object's, which a test's bare entity has not)
	EXPECT_EQ( limen::property::set( *crate, "physics.still", true ), limen::stl::string() );
	EXPECT_TRUE( body.activity.frozen );
	b.step( 20 );
	EXPECT_NEAR( body.transform->position.y, 5.0f, 1.0e-4f );
	b.send( *crate, "EnableMotion" );
	EXPECT_FALSE( body.activity.frozen );
	EXPECT_NEAR( 1.0f / body.inverseMass, 3.0f, 1.0e-4f );
	b.step( 20 );
	EXPECT_TRUE( body.transform->position.y < 4.8f );
	b.send( *crate, "DisableMotion" );
	EXPECT_TRUE( body.activity.frozen );
})
