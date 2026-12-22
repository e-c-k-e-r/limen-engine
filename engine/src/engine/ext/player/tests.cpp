// a player's settings from its file (`test Player`)
#include "./movement/behavior.h"
#include "./input/behavior.h"
#include "./camera/behavior.h"
#include "./model/behavior.h"
#include "./interaction/behavior.h"
#include <uf/utils/tests/tests.h>
#include <uf/engine/property/property.h>
#include <uf/engine/description/description.h>
#include <uf/engine/property/entity.h>
#include <uf/engine/object/behavior.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/math/quaternion.h>
#include <uf/utils/camera/camera.h>

#include <cmath>

namespace {
	// a body of a shape and mass in a world of its own
	template<typename T> pod::PhysicsBody& shaped( uf::physics::World& world, uf::Object& object, const T& shape, float mass ) { return uf::physics::initialize( uf::physics::create( world, object, mass ), shape ); }
	uf::Serializer parsed( const char* text ) { uf::Serializer json; json.deserialize( uf::stl::string( text ) ); return json; }
}

// a camera's limits are null where unset, [ null, -1, null ], its invert booleans; each is written back in the form it was read, a NaN as null (`test Player`)
TEST(Player_ACamerasLimitsAndInvertAreWrittenBackInTheFormTheyWereRead, {
	uf::Object self;
	ext::PlayerCameraBehavior::Metadata camera;
	auto json = ::parsed( R"({ "camera": { "position": [ 0, 0.75, 0 ], "invert": [ true, false, false ],
		"limit": { "minima": [ null, -1.0, null ], "maxima": [ null, 1.0, null ], "current": [ null, 0, null ] },
		"settings": { "fixed": true, "fov": 90.0, "clip": [ 0.1, 0 ], "size": [ 0, 0 ] } } })" );
	uf::description::read( json, camera );
	EXPECT_TRUE( std::isnan( camera.limit.min.x ) ); EXPECT_NEAR( camera.limit.min.y, -1.0f, 1.0e-6f ); EXPECT_TRUE( std::isnan( camera.limit.min.z ) );
	EXPECT_NEAR( camera.limit.max.y, 1.0f, 1.0e-6f ); EXPECT_TRUE( std::isnan( camera.limit.max.x ) );
	EXPECT_NEAR( camera.limit.current.y, 0.0f, 1.0e-6f ); EXPECT_TRUE( std::isnan( camera.limit.current.x ) );
	EXPECT_TRUE( camera.invert.x ); EXPECT_FALSE( camera.invert.y );
	EXPECT_TRUE( camera.fixed );
	EXPECT_NEAR( camera.eye.position.y, 0.75f, 1.0e-6f ); EXPECT_NEAR( camera.eye.scale.x, 1.0f, 1.0e-6f );
	EXPECT_NEAR( camera.lens.fov, 90.0f, 1.0e-6f ); EXPECT_NEAR( camera.lens.clip.y, 0.0f, 1.0e-6f ); EXPECT_FALSE( camera.lens.ortho );

	uf::Serializer saved;
	uf::property::save( camera, saved, true );
	auto back = ::parsed( ext::json::encode( saved ).c_str() ); // as a file holds it
	EXPECT_TRUE( back["camera"]["limit"]["minima"][0].is_null() );
	EXPECT_TRUE( back["camera"]["invert"][0].is_boolean() );
	ext::PlayerCameraBehavior::Metadata again;
	uf::description::read( back, again );
	EXPECT_TRUE( std::isnan( again.limit.min.x ) ); EXPECT_NEAR( again.limit.min.y, -1.0f, 1.0e-6f );
	EXPECT_TRUE( again.invert.x ); EXPECT_FALSE( again.invert.z );
	EXPECT_NEAR( again.lens.fov, 90.0f, 1.0e-6f );
})

// a camera's invert is set by property name as booleans, its lens fov within its range (`test Player`)
TEST(Player_ACamerasPropertiesAreSetByTheirNames, {
	uf::Object self;
	auto& camera = self.getComponent<ext::PlayerCameraBehavior::Metadata>();
	ext::json::Value invert; invert.emplace_back( false ); invert.emplace_back( true ); invert.emplace_back( false );
	EXPECT_EQ( uf::property::set( self, "camera.invert", invert ), uf::stl::string( "" ) );
	EXPECT_TRUE( camera.invert.y ); EXPECT_FALSE( camera.invert.x );
	EXPECT_EQ( uf::property::set( self, "camera.settings.fov", ext::json::Value( 75.0 ) ), uf::stl::string( "" ) );
	EXPECT_NEAR( camera.lens.fov, 75.0f, 1.0e-6f );
	EXPECT_FALSE( uf::property::set( self, "camera.settings.fov", ext::json::Value( 400.0 ) ).empty() );
})

// a save's player looks where it looked: the camera's turn about the body and how far it is turned, as its record section carries them (`test Player`)
TEST(Player_ACamerasLookIsWhatItsRecordSectionCarries, {
	uf::Object self, again;
	auto& camera = self.getComponent<ext::PlayerCameraBehavior::Metadata>();
	const auto looked = uf::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, 0.4f );
	self.getComponent<pod::Camera>().transform.orientation = looked;
	camera.limit.current = { NAN, 0.4f, NAN };
	uf::record::Writer writer;
	camera.pack( self, writer );
	auto& other = again.getComponent<ext::PlayerCameraBehavior::Metadata>();
	again.getComponent<pod::Camera>();
	other.queued = { 0.5f, 0.5f };
	uf::record::Reader reader( writer.data() );
	other.unpack( again, reader );
	const auto& back = again.getComponent<pod::Camera>().transform.orientation;
	EXPECT_NEAR( back.x, looked.x, 1.0e-3f ); EXPECT_NEAR( back.w, looked.w, 1.0e-3f );
	EXPECT_NEAR( other.limit.current.y, 0.4f, 1.0e-6f ); EXPECT_TRUE( std::isnan( other.limit.current.x ) );
	EXPECT_NEAR( other.queued.x, 0.0f, 0.0f );
})

// a save's player is crouched and on its ladder as it was: its movement's record section carries them, its body crouched where the record's pose
// puts it; standing says nothing, and with no body yet it stays standing, as its body is (`test Player`)
TEST(Player_CrouchedAndOnALadderIsWhatItsMovementsRecordSectionCarries, {
	uf::physics::World world;
	uf::Object self, again, bodiless;
	auto& movement = self.getComponent<ext::PlayerMovementBehavior::Metadata>();
	movement.crouching = true; movement.climbing = true; movement.ladder = { 0, 0, 1 };
	uf::record::Writer writer;
	movement.pack( self, writer );
	auto& other = again.getComponent<ext::PlayerMovementBehavior::Metadata>();
	other.settings.crouch = 0.9f;
	auto& body = ::shaped( world, again, pod::Capsule{ 0.4f, { 0, 0.6f, 0 } }, 80.0f );
	const float up = body.collider.capsule.up.y, offset = body.offsetPosition.y;
	uf::record::Reader reader( writer.data() );
	other.unpack( again, reader );
	EXPECT_TRUE( other.crouching && other.climbing );
	EXPECT_NEAR( other.ladder.z, 1.0f, 0.0f );
	EXPECT_NEAR( body.collider.capsule.up.y, up - 0.45f, 1.0e-5f );
	EXPECT_NEAR( body.offsetPosition.y, offset + 0.45f, 1.0e-5f );
	uf::record::Writer standing;
	ext::PlayerMovementBehavior::Metadata still;
	still.pack( self, standing );
	EXPECT_EQ( standing.size(), size_t(0) );
	auto& none = bodiless.getComponent<ext::PlayerMovementBehavior::Metadata>();
	uf::record::Reader early( writer.data() );
	none.unpack( bodiless, early );
	EXPECT_FALSE( none.crouching );
	EXPECT_TRUE( none.climbing );
	uf::physics::destroy( again );
})

// movement settings come from its file, friction from its body's `physics.friction`, never written by movement; it starts noclipped per its
// definition; crouch state is not read (`test Player`)
TEST(Player_AMovementsSettingsAreReadAndItsFrictionIsItsBodys, {
	uf::Object self;
	ext::PlayerMovementBehavior::Metadata movement;
	auto json = ::parsed( R"({ "movement": { "move": 6, "run": 9, "air": 0.1, "crouch": 0.9, "jump": [ 0, 5.5, 0 ], "step": 0.4, "strafe": false },
		"physics": { "friction": 0.9, "mass": 80 }, "system": { "noclipped": true, "crouching": true } })" );
	uf::description::read( json, movement );
	EXPECT_NEAR( movement.settings.move, 6.0f, 1.0e-6f ); EXPECT_NEAR( movement.settings.run, 9.0f, 1.0e-6f ); EXPECT_NEAR( movement.settings.walk, 1.0f, 1.0e-6f );
	EXPECT_NEAR( movement.settings.jump.y, 5.5f, 1.0e-6f ); EXPECT_NEAR( movement.settings.stepHeight, 0.4f, 1.0e-6f ); EXPECT_FALSE( movement.settings.strafe );
	EXPECT_TRUE( movement.noclipped ); EXPECT_FALSE( movement.crouching );
	uf::ObjectBehavior::Metadata object;
	uf::description::read( json, object );
	EXPECT_NEAR( object.physics.friction, 0.9f, 1.0e-6f );

	uf::Serializer saved;
	uf::property::save( movement, saved, true );
	EXPECT_FALSE( saved.contains( "physics" ) );
	EXPECT_NEAR( saved["movement"]["step"].as<float>( 0.0f ), 0.4f, 1.0e-6f );
	EXPECT_TRUE( saved["system"]["noclipped"].as<bool>( false ) );
	EXPECT_FALSE( saved["system"].contains( "crouching" ) );
	ext::PlayerMovementBehavior::Metadata again;
	uf::description::read( saved, again );
	for ( const auto& property : ext::PlayerMovementBehavior::Metadata::properties().properties ) EXPECT_TRUE( property.codec->equal( property.in( &movement ), property.in( &again ) ) );
})

// a player model's track and hide, and a player's use reach (`test Player`)
TEST(Player_AModelsAndAUsesSettingsAreRead, {
	uf::Object self;
	ext::PlayerModelBehavior::Metadata model;
	auto json = ::parsed( R"({ "track": false, "hide": true, "use": { "length": 2.5 } })" );
	uf::description::read( json, model );
	EXPECT_FALSE( model.track ); EXPECT_TRUE( model.hide ); EXPECT_FALSE( model.set );
	ext::PlayerInteractionBehavior::Metadata use;
	uf::description::read( json, use );
	EXPECT_NEAR( use.length, 2.5f, 1.0e-6f );
	uf::Serializer saved;
	uf::property::save( use, saved, true );
	EXPECT_NEAR( saved["use"]["length"].as<float>( 0.0f ), 2.5f, 1.0e-6f );
})

// standing on a moving massless body, a lift or train, it is carried: its movement is relative to its ground (`test Player`)
TEST(Player_OnWhatMovesItIsCarried, {
	uf::physics::World world;
	uf::Object platformObj, playerObj;
	platformObj.setUid(); playerObj.setUid();
	auto& platform = ::shaped( world, platformObj, pod::AABB{ { -3, -0.25f, -3 }, { 3, 0.25f, 3 } }, 0.0f );
	uf::physics::update( platform );
	playerObj.getComponent<ext::PlayerInputBehavior::Metadata>(); // no input
	playerObj.getComponent<ext::PlayerMovementBehavior::Metadata>();
	playerObj.getComponent<uf::ObjectBehavior::Metadata>().physics.friction = 0.9f; // the player's
	auto& body = ::shaped( world, playerObj, pod::Capsule{ 0.4f, { 0, 0.5f, 0 } }, 80.0f );
	body.transform->position = { 0, 1.2f, 0 };
	uf::physics::update( body );
	const float dt = uf::physics::settings.timestep;
	for ( int i = 0; i < 30; ++i ) { ext::PlayerMovementBehavior::tick( playerObj ); uf::physics::step( world, dt ); } // settle onto it
	const float start = body.transform->position.x;
	for ( int i = 0; i < 120; ++i ) {
		uf::physics::setVelocity( platform, { 2, 0, 0 } );
		ext::PlayerMovementBehavior::tick( playerObj );
		uf::physics::step( world, dt );
	}
	EXPECT_NEAR( platform.transform->position.x, 4.0f, 0.05f );
	EXPECT_NEAR( body.transform->position.x - start, platform.transform->position.x, 0.1f );
	EXPECT_NEAR( uf::physics::groundVelocity( body ).x, 2.0f, 1.0e-4f );
})
