#include <limen/engine/scene/scene.h>
#include <limen/engine/description/description.h>
#include <limen/engine/scene/awake.h>
#include <limen/utils/component/component.h>
#include <limen/utils/audio/audio.h>
#include <limen/utils/audio/emitter.h>
#include <limen/utils/hook/hook.h>
#include <limen/utils/tests/tests.h>
#include <limen/utils/math/physics.h>
#include <limen/engine/property/entity.h>
#include <cmath>

namespace {
	struct IdleProbe { int value = 0; };
}

TEST(Wake_EverythingThatShouldWakeAnEntityChangesItsToken, {
	limen::Object o;
	auto token = o.wakeToken();
	o.wake();
	EXPECT_TRUE( o.wakeToken() != token );
	token = o.wakeToken();
	o.addComponent<IdleProbe>(); // a component set that changes
	EXPECT_TRUE( o.wakeToken() != token );
	token = o.wakeToken();
	o.deleteComponent<IdleProbe>();
	EXPECT_TRUE( o.wakeToken() != token );
	token = o.wakeToken();
	o.queueHook( "test:Wake.Nothing", 0.0f );
	EXPECT_TRUE( o.wakeToken() != token );
})

TEST(Wake_TheTokenIsPerEntity, {
	limen::Object a, b;
	auto before = b.wakeToken();
	a.wake(); a.addComponent<IdleProbe>();
	EXPECT_EQ( b.wakeToken(), before );
})

TEST(Wake_AnEmitterIsEmptyUntilItHasASource, {
	limen::AudioEmitter emitter;
	EXPECT_TRUE( emitter.empty() );
	limen::audio::Clip clip;
	emitter.emit( "test:Wake.Source", &clip );
	EXPECT_FALSE( emitter.empty() );
	emitter.cleanup( true );
	EXPECT_TRUE( emitter.empty() );
})

TEST(ObjectIdle_AnEntityWithNothingToDoSleeps, {
	limen::Object o;
	auto& metadata = o.getComponent<limen::ObjectBehavior::State>();
	limen::ObjectBehavior::tick( o );
	EXPECT_TRUE( o.sleeping( limen::scene::SLEEP_OBJECT ) );
})

// hot reload looks at an entity's file only when it has one: one with none (a graph node made from a template that turns it on) neither looks nor
// wakes for it
TEST(ObjectIdle_HotReloadWithNoFileNeitherLooksNorWakes, {
	limen::Object o;
	auto& metadata = o.getComponent<limen::ObjectBehavior::State>();
	metadata.system.hotReload.enabled = true;
	limen::ObjectBehavior::tick( o );
	EXPECT_EQ( metadata.system.hotReload.nextCheck, 0.0 );
	EXPECT_TRUE( o.sleeping( limen::scene::SLEEP_OBJECT ) );
})

TEST(ObjectIdle_AQueuedHookWakesItAndIsRunByTheNextTick, {
	limen::Object o;
	auto& metadata = o.getComponent<limen::ObjectBehavior::State>();
	limen::ObjectBehavior::tick( o );
	EXPECT_TRUE( o.sleeping( limen::scene::SLEEP_OBJECT ) ); // asleep...
	int ran = 0;
	o.addHook( "test:ObjectIdle.Hook", [&]{ ++ran; } );
	o.queueHook( "test:ObjectIdle.Hook", -1.0f );
	EXPECT_FALSE( o.sleeping( limen::scene::SLEEP_OBJECT ) );
	limen::ObjectBehavior::tick( o );
	EXPECT_EQ( ran, 1 );
	EXPECT_TRUE( o.sleeping( limen::scene::SLEEP_OBJECT ) ); // run, the queue is empty again: asleep
})

TEST(ObjectIdle_ADelayedHookSleepsUntilItIsDue, {
	limen::Object o;
	auto& metadata = o.getComponent<limen::ObjectBehavior::State>();
	int ran = 0;
	o.addHook( "test:ObjectIdle.Later", [&]{ ++ran; } );
	o.queueHook( "test:ObjectIdle.Later", 3600.0f ); // an hour from now
	limen::ObjectBehavior::tick( o );
	EXPECT_EQ( ran, 0 );
	EXPECT_TRUE( o.sleeping( limen::scene::SLEEP_OBJECT ) ); // nothing to do until then...
	EXPECT_TRUE( o.wakeBlock()->timer.load() != 0 ); // ...when it is woken
})

TEST(ObjectIdle_AHookQueuedForNowRunsWhileTheClockIsPaused, {
	limen::Object o;
	auto& metadata = o.getComponent<limen::ObjectBehavior::State>();
	const bool paused = limen::time::simulation::paused;
	limen::time::simulation::paused = true; // as the editor pauses
	int now = 0, later = 0;
	o.addHook( "test:ObjectIdle.PausedNow", [&]{ ++now; } );
	o.addHook( "test:ObjectIdle.PausedLater", [&]{ ++later; } );
	o.queueHook( "test:ObjectIdle.PausedNow", 0.0f );
	o.queueHook( "test:ObjectIdle.PausedLater", 1.0f );
	limen::ObjectBehavior::tick( o );
	limen::time::simulation::paused = paused;
	EXPECT_EQ( now, 1 );
	EXPECT_EQ( later, 0 ); // a delayed one waits on the clock
})

TEST(ObjectIdle_ADueHookIsNotSleptThrough, {
	limen::Object o;
	auto& metadata = o.getComponent<limen::ObjectBehavior::State>();
	int ran = 0;
	o.addHook( "test:ObjectIdle.Due", [&]{ ++ran; } );
	o.queueHook( "test:ObjectIdle.Due", -1.0f );
	limen::ObjectBehavior::tick( o );
	EXPECT_EQ( ran, 1 );
	EXPECT_TRUE( o.sleeping( limen::scene::SLEEP_OBJECT ) ); // run, nothing left
})

// a hook queued by hashed name was unimplemented behind a misspelled macro
TEST(ObjectIdle_AHookQueuedByItsHashedNameRuns, {
	limen::Object o;
	auto& metadata = o.getComponent<limen::ObjectBehavior::State>();
	int ran = 0;
	size_t key = o.formatHookName( "test:ObjectIdle.Hashed.%UID%" );
	o.addHook( key, [&]{ ++ran; } );
	o.queueHook( key, -1.0f );
	limen::ObjectBehavior::tick( o );
	EXPECT_EQ( ran, 1 );
})

TEST(ObjectIdle_ChangingItsComponentsWakesIt, {
	limen::Object o;
	auto& metadata = o.getComponent<limen::ObjectBehavior::State>();
	limen::ObjectBehavior::tick( o );
	EXPECT_TRUE( o.sleeping( limen::scene::SLEEP_OBJECT ) );
	o.addComponent<IdleProbe>();
	EXPECT_FALSE( o.sleeping( limen::scene::SLEEP_OBJECT ) );
})

TEST(ObjectIdle_AWakeDuringTheTickIsNotSleptThrough, {
	limen::Object o;
	auto& metadata = o.getComponent<limen::ObjectBehavior::State>();
	o.addHook( "test:ObjectIdle.Mid", [&]{ o.wake(); } );
	o.queueHook( "test:ObjectIdle.Mid", -1.0f );
	limen::ObjectBehavior::tick( o );
	EXPECT_FALSE( o.sleeping( limen::scene::SLEEP_OBJECT ) );
})

TEST(ObjectIdle_FollowingAParentNeverSleeps, {
	limen::Object o;
	auto& metadata = o.getComponent<limen::ObjectBehavior::State>();
	metadata.transform.trackParent = true;
	limen::ObjectBehavior::tick( o );
	EXPECT_FALSE( o.sleeping( limen::scene::SLEEP_OBJECT ) );
})

TEST(ObjectIdle_HotReloadSleepsBetweenItsChecks, {
	limen::Object o;
	auto& metadata = o.getComponent<limen::ObjectBehavior::State>();
	metadata.system.hotReload.enabled = true;
	metadata.system.filename = "test://hot reload.json"; // its file
	metadata.system.hotReload.mtime = ~(size_t) 0; // nothing to reload
	limen::ObjectBehavior::tick( o );
	EXPECT_TRUE( o.sleeping( limen::scene::SLEEP_OBJECT ) );
#if !LIMEN_ENV_DREAMCAST // (a disc's files do not change: the Dreamcast checks none, and sleeps until woken)
	EXPECT_TRUE( o.wakeBlock()->timer.load() != 0 );
#endif
})

// ---- timed wakes (Component::wakeAt, wakeDue) ----
TEST(Wake_ATimedWakeComesWhenItsTimeDoes, {
	limen::Object o;
	auto token = o.wakeToken();
	o.wakeAt( 100.0 );
	limen::Component::wakeDue( 99.0 );
	EXPECT_EQ( o.wakeToken(), token );
	limen::Component::wakeDue( 100.5 );
	EXPECT_TRUE( o.wakeToken() != token );
	EXPECT_EQ( o.wakeBlock()->timer.load(), 0 );
	token = o.wakeToken();
	limen::Component::wakeDue( 200.0 ); // once
	EXPECT_EQ( o.wakeToken(), token );
})

TEST(Wake_OnlyTheEarliestTimedWakeCounts, {
	limen::Object o;
	o.wakeAt( 100.0 );
	auto pending = o.wakeBlock()->timer.load();
	o.wakeAt( 300.0 );
	EXPECT_EQ( o.wakeBlock()->timer.load(), pending );
	o.wakeAt( 50.0 ); // earlier: it is the one that counts
	EXPECT_TRUE( o.wakeBlock()->timer.load() < pending );
	auto token = o.wakeToken();
	limen::Component::wakeDue( 60.0 );
	EXPECT_TRUE( o.wakeToken() != token );
	limen::Component::wakeDue( 1000.0 );
})

TEST(Wake_AnEntityDestroyedWithATimedWakeTakesItWithIt, {
	limen::Object bystander;
	auto token = bystander.wakeToken();
	{
		limen::Object o;
		o.wakeAt( 100.0 );
	}
	limen::Component::wakeDue( 1000.0 );
	EXPECT_EQ( bystander.wakeToken(), token );
})

TEST(Wake_ATimedWakeOfAParkedEntityPutsItBackOnTheList, {
	limen::scene::Awake awake;
	limen::Object a, b;
	limen::stl::vector<const limen::Component::WakeToken*> tokens = { a.wakeBlock(), b.wakeBlock() };
	awake.reset( tokens );
	a.sleepAt( 0, a.wakeToken() );
	limen::Object* objects[] = { &a, &b };
	awake.park( [&]( size_t i ){ return objects[i]->sleeping( 0 ); } );
	EXPECT_EQ( awake.entries().size(), 1 );
	a.wakeAt( 10.0 );
	limen::Component::wakeDue( 11.0 );
	awake.drain();
	EXPECT_EQ( awake.entries().size(), 2 );
})

// ---- body description: limen::ObjectBehavior::State::physics, medium ----
namespace {
	ext::json::Value parsed( const char* text ) { ext::json::Value json; ext::json::decode( json, limen::stl::string( text ) ); return json; }
	ext::json::Value text( const char* s ) { ext::json::Value v; v = limen::stl::string( s ); return v; }
}

// a body reads by its table and an older file's forms: a box by any of its names, an inertia vector, all 0 no rotation, a single medium object,
// a track name, a numeric plane offset as distance; an unset box size stays unset for the model's; a save reads back the same
TEST(ObjectBody_ItsDescriptionIsReadByItsTableAndAnOlderFilesFormsToo, {
	limen::Object self;
	limen::ObjectBehavior::State metadata;
	auto json = ::parsed( R"({ "physics": { "type": "Bounding Box", "mass": 25, "model mass": true, "inertia": [ 0, 0, 0 ], "frictionCombine": "multiply", "friction": 0.9,
		"gravity": [ 0, -14, 0 ], "category": "dynamic", "static": true },
		"medium": { "kind": "ladder", "min": [ 0, 0, 0 ], "max": [ 1, 3, 0.2 ], "normal": [ 0, 0, 1 ] }, "system": { "transform": { "track": "parent" } } })" );
	limen::description::read( json, metadata );
	EXPECT_EQ( metadata.physics.type, (uint8_t) limen::ObjectBehavior::OBB );
	EXPECT_NEAR( metadata.physics.mass, 25.0f, 1.0e-6f ); EXPECT_TRUE( metadata.physics.modelMass );
	EXPECT_FALSE( metadata.physics.inertia );
	EXPECT_EQ( metadata.physics.frictionCombine, (uint8_t) 2 ); EXPECT_NEAR( metadata.physics.friction, 0.9f, 1.0e-6f );
	EXPECT_NEAR( metadata.physics.gravity.y, -14.0f, 1.0e-6f ); EXPECT_EQ( metadata.physics.category, limen::stl::string( "dynamic" ) );
	EXPECT_TRUE( !limen::vector::isValid( metadata.physics.extent ) && !limen::vector::isValid( metadata.physics.center ) );
	EXPECT_EQ( metadata.medium.size(), (size_t) 1 );
	EXPECT_EQ( metadata.medium[0].kind, (uint8_t) 2 ); EXPECT_NEAR( metadata.medium[0].max.y, 3.0f, 1.0e-6f ); EXPECT_TRUE( limen::property::isUnset( metadata.medium[0].surface ) );
	EXPECT_NEAR( metadata.medium[0].density, 1000.0f, 1.0e-3f );
	EXPECT_TRUE( metadata.transform.trackParent );

	ext::json::Value saved = json; // written over its source
	limen::property::save( metadata, saved, true );
	EXPECT_EQ( saved["physics"]["type"].as<limen::stl::string>( "" ), limen::stl::string( "obb" ) );
	EXPECT_EQ( saved["physics"]["frictionCombine"].as<limen::stl::string>( "" ), limen::stl::string( "multiply" ) );
	EXPECT_TRUE( saved["physics"]["center"][0].is_null() );
	EXPECT_FALSE( saved["physics"].contains( "static" ) ); // an older file's: written as its category now
	EXPECT_TRUE( saved["medium"].is_array() );
	limen::ObjectBehavior::State again;
	limen::description::read( saved, again );
	for ( const auto& property : limen::ObjectBehavior::State::properties().properties ) EXPECT_TRUE( property.codec->equal( property.in( &metadata ), property.in( &again ) ) );

	limen::ObjectBehavior::State still; // an older file's `static` body: its category
	auto stillJson = ::parsed( R"({ "physics": { "type": "mesh", "static": true, "mass": 0 } })" );
	limen::description::read( stillJson, still );
	EXPECT_EQ( still.physics.category, limen::stl::string( "static" ) );

	limen::ObjectBehavior::State plane;
	auto planeJson = ::parsed( R"({ "physics": { "type": "plane", "direction": [ 0, 1, 0 ], "offset": 2 } })" );
	limen::description::read( planeJson, plane );
	EXPECT_EQ( plane.physics.type, (uint8_t) limen::ObjectBehavior::PLANE );
	EXPECT_NEAR( plane.physics.distance, 2.0f, 1.0e-6f ); EXPECT_NEAR( plane.physics.offset.y, 0.0f, 1.0e-6f );
})

// a description without `physics` has no body, and reloading one without it removes the body
TEST(ObjectBody_ADescriptionWithoutPhysicsHasNoBody, {
	limen::ObjectBehavior::State fresh;
	limen::description::read( ::parsed( "{}" ), fresh );
	EXPECT_EQ( fresh.physics.type, (uint8_t) limen::ObjectBehavior::NONE );
	limen::Object self;
	limen::description::describe( self, ::parsed( R"({ "physics": { "type": "sphere", "radius": 0.5, "mass": 2 } })" ) );
	auto& metadata = self.getComponent<limen::ObjectBehavior::State>();
	limen::description::load( self, metadata );
	EXPECT_EQ( metadata.physics.type, (uint8_t) limen::ObjectBehavior::SPHERE ); EXPECT_NEAR( metadata.physics.radius, 0.5f, 1.0e-6f );
	const auto none = limen::description::fromKeys( ::parsed( "{}" ) );
	limen::description::reload( self, *none );
	EXPECT_EQ( metadata.physics.type, (uint8_t) limen::ObjectBehavior::NONE ); EXPECT_NEAR( metadata.physics.mass, 0.0f, 1.0e-6f );
	EXPECT_FALSE( self.hasComponent<pod::PhysicsBody>() );
})

// a body takes its described gravity, material, damping and rotation; unset fields keep the physics defaults
TEST(ObjectBody_ABodysMaterialIsAsDescribed, {
	limen::physics::World world;
	limen::Object obj;
	auto& body = limen::physics::initialize( limen::physics::create( world, obj, 1.0f ), pod::Sphere{ 0.5f } );
	limen::ObjectBehavior::State metadata;
	auto json = ::parsed( R"({ "physics": { "type": "sphere", "friction": 1.5, "dynamicFriction": 1.1, "rollingFriction": 0.02, "spinningFriction": 0.03, "restitution": 0.6,
		"frictionCombine": "multiply", "restitutionCombine": "max", "linearDamping": 0.1, "angularDamping": 0.3, "gravity": [ 0, -2, 0 ], "inertia": false } })" );
	limen::description::read( json, metadata );
	limen::ObjectBehavior::configure( body, metadata.physics );
	EXPECT_NEAR( body.material.staticFriction, 1.5f, 1e-6f );
	EXPECT_NEAR( body.material.dynamicFriction, 1.1f, 1e-6f );
	EXPECT_NEAR( body.material.rollingFriction, 0.02f, 1e-6f );
	EXPECT_NEAR( body.material.spinningFriction, 0.03f, 1e-6f );
	EXPECT_NEAR( body.material.restitution, 0.6f, 1e-6f );
	EXPECT_TRUE( body.material.frictionCombine == pod::CombineMode::MULTIPLY );
	EXPECT_TRUE( body.material.restitutionCombine == pod::CombineMode::MAX );
	EXPECT_NEAR( body.linearDamping, 0.1f, 1e-6f );
	EXPECT_NEAR( body.angularDamping, 0.3f, 1e-6f );
	EXPECT_NEAR( body.gravity.y, -2.0f, 1e-6f );
	EXPECT_NEAR( body.inverseInertiaTensor.x, 0.0f, 1e-9f );

	auto& other = limen::physics::initialize( limen::physics::create( world, obj, 1.0f ), pod::Sphere{ 0.5f } );
	const pod::PhysicsBody defaults{};
	limen::ObjectBehavior::configure( other, limen::ObjectBehavior::State{}.physics );
	EXPECT_NEAR( other.material.staticFriction, defaults.material.staticFriction, 1e-6f );
	EXPECT_NEAR( other.material.dynamicFriction, defaults.material.dynamicFriction, 1e-6f );
	EXPECT_NEAR( other.material.restitution, defaults.material.restitution, 1e-6f );
	EXPECT_TRUE( other.material.frictionCombine == defaults.material.frictionCombine );
	EXPECT_TRUE( other.material.restitutionCombine == defaults.material.restitutionCombine );
	EXPECT_NEAR( other.linearDamping, defaults.linearDamping, 1e-6f ); EXPECT_NEAR( other.angularDamping, defaults.angularDamping, 1e-6f );
	EXPECT_FALSE( limen::vector::isValid( other.gravity ) ); // the world's
	EXPECT_TRUE( other.inverseInertiaTensor.x > 0.0f );
})

// an entity's body is set by property name through its binding, a shapeless one builds no body; invalid values are refused with a reason
TEST(ObjectBody_AnEntitysBodyIsSetByItsPropertysName, {
	limen::Object self;
	auto& metadata = self.getComponent<limen::ObjectBehavior::State>();
	EXPECT_EQ( limen::property::set( self, "physics.mass", ext::json::Value( 5.0 ) ), limen::stl::string( "" ) );
	EXPECT_NEAR( metadata.physics.mass, 5.0f, 1.0e-6f );
	EXPECT_FALSE( self.hasComponent<pod::PhysicsBody>() );
	EXPECT_EQ( limen::property::set( self, "physics.restitutionCombine", ::text( "max" ) ), limen::stl::string( "" ) );
	EXPECT_EQ( metadata.physics.restitutionCombine, (uint8_t) 3 );
	EXPECT_FALSE( limen::property::set( self, "physics.type", ::text( "teapot" ) ).empty() );
	EXPECT_FALSE( limen::property::set( self, "physics.mass", ext::json::Value( -1.0 ) ).empty() );
	EXPECT_EQ( limen::property::get( self, "physics.type" ).as<limen::stl::string>( "" ), limen::stl::string( "none" ) );
	EXPECT_EQ( limen::property::get( self, "physics.restitutionCombine" ).as<limen::stl::string>( "" ), limen::stl::string( "max" ) );
})
