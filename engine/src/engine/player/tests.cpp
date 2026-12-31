// a player's settings from its file (`test Player`)
#include "./movement/behavior.h"
#include "./input/behavior.h"
#include "./camera/behavior.h"
#include "./model/behavior.h"
#include "./interaction/behavior.h"
#include <limen/utils/tests/tests.h>
#include <limen/engine/property/property.h>
#include <limen/engine/description/description.h>
#include <limen/engine/property/entity.h>
#include <limen/engine/object/behavior.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/quaternion.h>
#include <limen/utils/camera/camera.h>

#include <cmath>

namespace {
	// a body of a shape and mass in a world of its own
	template<typename T> pod::PhysicsBody& shaped( limen::physics::World& world, limen::Object& object, const T& shape, float mass ) { return limen::physics::initialize( limen::physics::create( world, object, mass ), shape ); }
	ext::json::Value parsed( const char* text ) { ext::json::Value json; ext::json::decode( json, limen::stl::string( text ) ); return json; }
}

// a camera's limits are null where unset, [ null, -1, null ], its invert booleans; each is written back in the form it was read, a NaN as null (`test Player`)
TEST(Player_ACamerasLimitsAndInvertAreWrittenBackInTheFormTheyWereRead, {
	limen::Object self;
	limen::PlayerCameraBehavior::State camera;
	auto json = ::parsed( R"({ "camera": { "position": [ 0, 0.75, 0 ], "invert": [ true, false, false ],
		"limit": { "minima": [ null, -1.0, null ], "maxima": [ null, 1.0, null ], "current": [ null, 0, null ] },
		"settings": { "fixed": true, "fov": 90.0, "clip": [ 0.1, 0 ], "size": [ 0, 0 ] } } })" );
	limen::description::read( json, camera );
	EXPECT_TRUE( limen::property::isUnset( camera.limit.min.x ) ); EXPECT_NEAR( camera.limit.min.y, -1.0f, 1.0e-6f ); EXPECT_TRUE( limen::property::isUnset( camera.limit.min.z ) );
	EXPECT_NEAR( camera.limit.max.y, 1.0f, 1.0e-6f ); EXPECT_TRUE( limen::property::isUnset( camera.limit.max.x ) );
	EXPECT_NEAR( camera.limit.current.y, 0.0f, 1.0e-6f ); EXPECT_TRUE( limen::property::isUnset( camera.limit.current.x ) );
	EXPECT_TRUE( camera.invert.x ); EXPECT_FALSE( camera.invert.y );
	EXPECT_TRUE( camera.fixed );
	EXPECT_NEAR( camera.eye.position.y, 0.75f, 1.0e-6f ); EXPECT_NEAR( camera.eye.scale.x, 1.0f, 1.0e-6f );
	EXPECT_NEAR( camera.lens.fov, 90.0f, 1.0e-6f ); EXPECT_NEAR( camera.lens.clip.y, 0.0f, 1.0e-6f ); EXPECT_FALSE( camera.lens.ortho );

	ext::json::Value saved;
	limen::property::save( camera, saved, true );
	auto back = ::parsed( ext::json::encode( saved ).c_str() ); // as a file holds it
	EXPECT_TRUE( back["camera"]["limit"]["minima"][0].is_null() );
	EXPECT_TRUE( back["camera"]["invert"][0].is_boolean() );
	limen::PlayerCameraBehavior::State again;
	limen::description::read( back, again );
	EXPECT_TRUE( limen::property::isUnset( again.limit.min.x ) ); EXPECT_NEAR( again.limit.min.y, -1.0f, 1.0e-6f );
	EXPECT_TRUE( again.invert.x ); EXPECT_FALSE( again.invert.z );
	EXPECT_NEAR( again.lens.fov, 90.0f, 1.0e-6f );
})

// a camera's invert is set by property name as booleans, its lens fov within its range (`test Player`)
TEST(Player_ACamerasPropertiesAreSetByTheirNames, {
	limen::Object self;
	auto& camera = self.getComponent<limen::PlayerCameraBehavior::State>();
	ext::json::Value invert; invert.emplace_back( false ); invert.emplace_back( true ); invert.emplace_back( false );
	EXPECT_EQ( limen::property::set( self, "camera.invert", invert ), limen::stl::string( "" ) );
	EXPECT_TRUE( camera.invert.y ); EXPECT_FALSE( camera.invert.x );
	EXPECT_EQ( limen::property::set( self, "camera.settings.fov", ext::json::Value( 75.0 ) ), limen::stl::string( "" ) );
	EXPECT_NEAR( camera.lens.fov, 75.0f, 1.0e-6f );
	EXPECT_FALSE( limen::property::set( self, "camera.settings.fov", ext::json::Value( 400.0 ) ).empty() );
})

// a save's player looks where it looked: the camera's turn about the body and how far it is turned, as its record section carries them (`test Player`)
TEST(Player_ACamerasLookIsWhatItsRecordSectionCarries, {
	limen::Object self, again;
	auto& camera = self.getComponent<limen::PlayerCameraBehavior::State>();
	const auto looked = limen::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, 0.4f );
	self.getComponent<pod::Camera>().transform.orientation = looked;
	camera.limit.current = { NAN, 0.4f, NAN };
	limen::record::Writer writer;
	camera.pack( self, writer );
	auto& other = again.getComponent<limen::PlayerCameraBehavior::State>();
	again.getComponent<pod::Camera>();
	other.queued = { 0.5f, 0.5f };
	limen::record::Reader reader( writer.data() );
	other.unpack( again, reader );
	const auto& back = again.getComponent<pod::Camera>().transform.orientation;
	EXPECT_NEAR( back.x, looked.x, 1.0e-3f ); EXPECT_NEAR( back.w, looked.w, 1.0e-3f );
	EXPECT_NEAR( other.limit.current.y, 0.4f, 1.0e-6f ); EXPECT_TRUE( limen::property::isUnset( other.limit.current.x ) ); // (by its bits: -ffast-math folds std::isnan on the Dreamcast)
	EXPECT_NEAR( other.queued.x, 0.0f, 0.0f );
})

// a save's player is crouched and on its ladder as it was: its movement's record section carries them, its body crouched where the record's pose
// puts it; standing says nothing, and with no body yet it stays standing, as its body is (`test Player`)
TEST(Player_CrouchedAndOnALadderIsWhatItsMovementsRecordSectionCarries, {
	limen::physics::World world;
	limen::Object self, again, bodiless;
	auto& movement = self.getComponent<limen::PlayerMovementBehavior::State>();
	movement.crouching = true; movement.climbing = true; movement.ladder = { 0, 0, 1 };
	limen::record::Writer writer;
	movement.pack( self, writer );
	auto& other = again.getComponent<limen::PlayerMovementBehavior::State>();
	other.settings.crouch = 0.9f;
	auto& body = ::shaped( world, again, pod::Capsule{ 0.4f, { 0, 0.6f, 0 } }, 80.0f );
	const float up = body.collider.capsule.up.y, offset = body.offsetPosition.y;
	limen::record::Reader reader( writer.data() );
	other.unpack( again, reader );
	EXPECT_TRUE( other.crouching && other.climbing );
	EXPECT_NEAR( other.ladder.z, 1.0f, 0.0f );
	EXPECT_NEAR( body.collider.capsule.up.y, up - 0.45f, 1.0e-5f );
	EXPECT_NEAR( body.offsetPosition.y, offset + 0.45f, 1.0e-5f );
	limen::record::Writer standing;
	limen::PlayerMovementBehavior::State still;
	still.pack( self, standing );
	EXPECT_EQ( standing.size(), size_t(0) );
	auto& none = bodiless.getComponent<limen::PlayerMovementBehavior::State>();
	limen::record::Reader early( writer.data() );
	none.unpack( bodiless, early );
	EXPECT_FALSE( none.crouching );
	EXPECT_TRUE( none.climbing );
	limen::physics::destroy( again );
})

// movement settings come from its file, friction from its body's `physics.friction`, never written by movement; it starts noclipped per its
// definition; crouch state is not read (`test Player`)
TEST(Player_AMovementsSettingsAreRead, {
	limen::Object self;
	limen::PlayerMovementBehavior::State movement;
	auto json = ::parsed( R"({ "movement": { "move": 6, "run": 9, "air": 0.1, "crouch": 0.9, "jump": [ 0, 5.5, 0 ], "step": 0.4, "strafe": false,
		"back": 0.5, "friction": 0.9, "steps": { "stride": [ 0.7, 1.6 ] } }, "physics": { "mass": 80 }, "system": { "noclipped": true, "crouching": true } })" );
	limen::description::read( json, movement );
	EXPECT_NEAR( movement.settings.move, 6.0f, 1.0e-6f ); EXPECT_NEAR( movement.settings.run, 9.0f, 1.0e-6f ); EXPECT_NEAR( movement.settings.walk, 1.0f, 1.0e-6f );
	EXPECT_NEAR( movement.settings.jump.y, 5.5f, 1.0e-6f ); EXPECT_NEAR( movement.settings.stepHeight, 0.4f, 1.0e-6f ); EXPECT_FALSE( movement.settings.strafe );
	EXPECT_NEAR( movement.settings.back, 0.5f, 1.0e-6f ); EXPECT_NEAR( movement.settings.side, 1.0f, 1.0e-6f ); EXPECT_NEAR( movement.settings.friction, 0.9f, 1.0e-6f );
	EXPECT_NEAR( movement.settings.steps.stride.y, 1.6f, 1.0e-6f ); EXPECT_NEAR( movement.settings.steps.every.x, 0.4f, 1.0e-6f ); // (unset: Source's)
	EXPECT_TRUE( movement.noclipped ); EXPECT_FALSE( movement.crouching );

	ext::json::Value saved;
	limen::property::save( movement, saved, true );
	EXPECT_FALSE( saved.contains( "physics" ) );
	EXPECT_NEAR( saved["movement"]["step"].as<float>( 0.0f ), 0.4f, 1.0e-6f );
	EXPECT_TRUE( saved["system"]["noclipped"].as<bool>( false ) );
	EXPECT_FALSE( saved["system"].contains( "crouching" ) );
	limen::PlayerMovementBehavior::State again;
	limen::description::read( saved, again );
	for ( const auto& property : limen::PlayerMovementBehavior::State::properties().properties ) EXPECT_TRUE( property.codec->equal( property.in( &movement ), property.in( &again ) ) );
})

// a player model's track and hide, and a player's use reach (`test Player`)
TEST(Player_AModelsAndAUsesSettingsAreRead, {
	limen::Object self;
	limen::PlayerModelBehavior::State model;
	auto json = ::parsed( R"({ "track": false, "hide": true, "use": { "length": 2.5 } })" );
	limen::description::read( json, model );
	EXPECT_FALSE( model.track ); EXPECT_TRUE( model.hide ); EXPECT_FALSE( model.set );
	limen::PlayerInteractionBehavior::State use;
	limen::description::read( json, use );
	EXPECT_NEAR( use.length, 2.5f, 1.0e-6f );
	ext::json::Value saved;
	limen::property::save( use, saved, true );
	EXPECT_NEAR( saved["use"]["length"].as<float>( 0.0f ), 2.5f, 1.0e-6f );
})

// standing on a moving massless body, a lift or train, it is carried: its movement is relative to its ground (`test Player`)
TEST(Player_OnWhatMovesItIsCarried, {
	limen::physics::World world;
	limen::Object platformObj, playerObj;
	platformObj.setUid(); playerObj.setUid();
	auto& platform = ::shaped( world, platformObj, pod::AABB{ { -3, -0.25f, -3 }, { 3, 0.25f, 3 } }, 0.0f );
	limen::physics::update( platform );
	playerObj.getComponent<limen::PlayerInputBehavior::State>(); // no input
	playerObj.getComponent<limen::PlayerMovementBehavior::State>();
	auto& body = ::shaped( world, playerObj, pod::Capsule{ 0.4f, { 0, 0.5f, 0 } }, 80.0f );
	body.transform->position = { 0, 1.2f, 0 };
	limen::physics::update( body );
	const float dt = limen::physics::settings.timestep;
	for ( int i = 0; i < 30; ++i ) { limen::PlayerMovementBehavior::tick( playerObj ); limen::physics::step( world, dt ); } // settle onto it
	const float start = body.transform->position.x;
	for ( int i = 0; i < 120; ++i ) {
		limen::physics::setVelocity( platform, { 2, 0, 0 } );
		limen::PlayerMovementBehavior::tick( playerObj );
		limen::physics::step( world, dt );
	}
	EXPECT_NEAR( platform.transform->position.x, 4.0f, 0.05f );
	EXPECT_NEAR( body.transform->position.x - start, platform.transform->position.x, 0.1f );
	EXPECT_NEAR( limen::physics::groundVelocity( body ).x, 2.0f, 1.0e-4f );
})

// a game's way of moving is its movement's settings: on flat ground, System Shock 2's backwards at half its speed, its steps each stride of the way
// (0.8 m at 1.7 m/s), and let go a constant slowing (its friction of a stop speed past its own: 9.4 m/s a second); Source's slows by 4 of its speed
// a second (`test Player_AGames`)
TEST(Player_AGamesWayOfMovingIsItsMovementsSettings, {
	limen::physics::World world;
	limen::Object groundObj, playerObj;
	groundObj.setUid(); playerObj.setUid();
	auto& ground = ::shaped( world, groundObj, pod::AABB{ { -50, -0.25f, -50 }, { 50, 0.25f, 50 } }, 0.0f );
	limen::physics::update( ground );
	auto& input = playerObj.getComponent<limen::PlayerInputBehavior::State>();
	auto& movement = playerObj.getComponent<limen::PlayerMovementBehavior::State>();
	auto& settings = movement.settings;
	settings.move = 3.35f; settings.back = 0.5f; settings.side = 0.7f; settings.accelerate = 6.4f; settings.friction = 0.937f; settings.stop = 10.0f;
	settings.steps.stride = { 0.762f, 1.676f }; settings.steps.least = 0.457f;
	auto& body = ::shaped( world, playerObj, pod::Capsule{ 0.4f, { 0, 0.5f, 0 } }, 80.0f );
	body.transform->position = { 0, 1.2f, 0 };
	limen::physics::update( body );
	const float dt = limen::physics::settings.timestep;
	const float was = limen::physics::time::delta;
	limen::physics::time::delta = dt; // (the tick's time: the frame's, as the steps here are)
	const auto run = [&]( float seconds ) { for ( int i = 0; i < (int) std::lround( seconds / dt ); ++i ) { limen::PlayerMovementBehavior::tick( playerObj ); limen::physics::step( world, dt ); } };
	run( 0.5f ); // settle onto it
	EXPECT_TRUE( movement.floored );
	input.movement = { 0, -1 };
	const auto start = body.transform->position;
	const uint32_t taken = movement.stepsTaken;
	run( 2.0f );
	const float across = std::sqrt( body.velocity.x * body.velocity.x + body.velocity.z * body.velocity.z );
	EXPECT_NEAR( across, 1.675f, 0.02f );
	const float gone = limen::vector::norm( body.transform->position - start );
	const float stride = 0.762f + ( 1.676f - 0.762f ) * ( 1.675f - 1.524f ) / ( 4.572f - 1.524f );
	EXPECT_NEAR( (float) ( movement.stepsTaken - taken ), 1.0f + std::floor( gone / stride ), 1.0f ); // (the first as it set out)
	input.movement = {};
	run( 0.1f );
	EXPECT_NEAR( std::sqrt( body.velocity.x * body.velocity.x + body.velocity.z * body.velocity.z ), 1.675f - 9.37f * 0.1f, 0.06f );
	run( 0.2f );
	EXPECT_NEAR( std::sqrt( body.velocity.x * body.velocity.x + body.velocity.z * body.velocity.z ), 0.0f, 1.0e-3f );
	// Source's: from 4.83 m/s, 4 of it a second while over 2.54 m/s
	settings.friction = 4.0f; settings.stop = 2.54f;
	body.velocity = { 4.83f, body.velocity.y, 0.0f };
	limen::physics::update( body );
	run( 0.1f );
	EXPECT_NEAR( body.velocity.x, 4.83f * std::pow( 1.0f - 4.0f * dt, std::lround( 0.1f / dt ) ), 0.08f );
	limen::physics::time::delta = was;
})

// in the air, as Portal's AirMove: holding against a fling (faster than 7.62 m/s across) leaves it, where a slower way is turned by it; a fall at an
// open floor portal below, looking down and not steering, is steered to its middle (`test Player_InTheAir`)
TEST(Player_InTheAirAFlingIsKeptAndAFallIsSteeredIntoAFloorPortal, {
	limen::physics::World world;
	world.gravity = {};
	limen::Object playerObj;
	playerObj.setUid();
	auto& input = playerObj.getComponent<limen::PlayerInputBehavior::State>();
	auto& movement = playerObj.getComponent<limen::PlayerMovementBehavior::State>();
	movement.floored = false;
	movement.settings.air = 0.1f;
	auto& body = ::shaped( world, playerObj, pod::Capsule{ 0.4f, { 0, 0.5f, 0 } }, 80.0f );
	body.transform->position = { 0, 10.0f, 0 };
	playerObj.getComponent<pod::Transform<>>().orientation = limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, 1.5707963f ); // (facing +x)
	limen::physics::update( body );
	// back, against a fling along +x: kept; against a slow way: slowed
	input.movement = { 0, -1 };
	for ( const float speed : { 12.0f, 3.0f } ) {
		body.velocity = { speed, 0, 0 };
		for ( int i = 0; i < 10; ++i ) limen::PlayerMovementBehavior::tick( playerObj );
		if ( speed > 7.62f ) { EXPECT_NEAR( body.velocity.x, speed, 1.0e-4f ); }
		else { EXPECT_TRUE( body.velocity.x < speed - 1.0f ); }
	}
	// a floor portal 2 m below, 0.5 m to -x of it, open to another; looking down, falling, no keys: steered toward its middle along -x
	pod::Portal floor, other;
	floor.position = { -0.5f, 7.0f, 0 };
	floor.orientation = limen::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, -1.5707963f ); // (+z up)
	other.position = { 20.0f, 2.0f, 0 };
	floor.id = limen::physics::addPortal( world, floor );
	other.id = limen::physics::addPortal( world, other );
	floor.partner = other.id; other.partner = floor.id;
	limen::physics::setPortal( world, floor ); limen::physics::setPortal( world, other );
	input.movement = {};
	playerObj.getComponent<pod::Camera>().transform.orientation = limen::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, 1.0f ); // (looking down)
	body.velocity = { 0, -6.0f, 0 };
	limen::physics::update( body );
	limen::PlayerMovementBehavior::tick( playerObj );
	EXPECT_TRUE( body.velocity.x < -0.1f );
	EXPECT_NEAR( body.velocity.z, 0.0f, 1.0e-4f );
	// looking ahead: not
	playerObj.getComponent<pod::Camera>().transform.orientation = {};
	body.velocity = { 0, -6.0f, 0 };
	limen::PlayerMovementBehavior::tick( playerObj );
	EXPECT_NEAR( body.velocity.x, 0.0f, 1.0e-4f );
})
