#include "behavior.h"
#include <limen/engine/description/description.h>
#include "../volume/behavior.h"

#include <limen/engine/io/io.h>
#include <limen/engine/damage/damage.h>
#include <limen/engine/sound/sound.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/visibility.h>
#include <limen/engine/object/behavior.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/io/file.h>
#include <limen/utils/time/time.h>
#include <limen/utils/init/init.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::BreakableBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::BreakableBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::BreakableBehavior::State;
	using Kind = limen::io::Kind;
	using Collider = pod::Collider;

	pod::PhysicsBody* bodyOf( limen::Entity& entity ) {
		if ( !entity.hasComponent<pod::PhysicsBody>() ) return nullptr;
		auto& body = entity.getComponent<pod::PhysicsBody>();
		return body.world ? &body : nullptr;
	}
	// its body in a world or not: one not yet added still has its category and mass
	const pod::PhysicsBody* bodyComponent( limen::Entity& entity ) { return entity.hasComponent<pod::PhysicsBody>() ? &entity.getComponent<pod::PhysicsBody>() : nullptr; }
	float massOf( const pod::PhysicsBody* body ) { return body && body->inverseMass > 0.0f ? 1.0f / body->inverseMass : 0.0f; }

	// broken: hidden and out of the physics world once its instance and body exist; true when done
	bool gone( limen::Object& self, State& m ) {
		if ( m.run.shown == 0 ) return true;
		bool hidden = true, unbodied = true;
		limen::Object* root = NULL;
		auto* node = limen::graph::nodeOf( self, &root );
		if ( node && root && node->mesh >= 0 ) {
			if ( limen::graph::objectOf( &self ) ) limen::graph::setHidden( *root, *node, true );
			else hidden = false; // its instance is still to come
		}
		if ( auto* body = ::bodyOf( self ) ) {
			limen::physics::setColliderCategory( *body, (uint32_t) Collider::CATEGORY_NONE );
			if ( body->inverseMass > 0.0f ) limen::physics::freeze( *body );
		} else unbodied = !self.hasComponent<limen::ObjectBehavior::State>() || self.getComponent<limen::ObjectBehavior::State>().physics.type == limen::ObjectBehavior::NONE;
		if ( hidden && unbodied ) m.run.shown = 0;
		return m.run.shown == 0;
	}

	// what it leaves: each made under its scene where it is, turned as it is, moving as it moved (in a save, made again: spawned)
	void leave( limen::Object& self, const State& m ) {
		if ( m.leaves.empty() ) return;
		auto& scene = self.getRootParent<limen::Object>();
		const auto at = limen::transform::flatten( self.getComponent<pod::Transform<>>() );
		const auto* body = ::bodyOf( self );
		const pod::Vector3f velocity = body ? body->velocity : pod::Vector3f{};
		const auto& root = self.hasComponent<limen::ObjectBehavior::State>() ? self.getComponent<limen::ObjectBehavior::State>().system.root : limen::stl::string();
		for ( const auto& leaf : m.leaves ) {
			const auto* description = limen::description::load( limen::io::resolveURI( leaf, root ) );
			if ( !description ) { LIMEN_MSG_WARNING( "{}: what it leaves is not a description: {}", self.name(), leaf ); continue; }
			auto& thing = scene.makeChild( *description, false );
			limen::description::spawn( thing );
			auto& transform = thing.getComponent<pod::Transform<>>();
			transform.position = at.position;
			transform.orientation = at.orientation;
			thing.initialize();
			if ( thing.hasComponent<limen::ObjectBehavior::State>() ) thing.getComponent<limen::ObjectBehavior::State>().physics.velocity = velocity;
			if ( thing.hasComponent<pod::PhysicsBody>() ) if ( auto& made = thing.getComponent<pod::PhysicsBody>(); made.world ) limen::physics::setVelocity( made, velocity );
		}
	}

	void changed( limen::Entity& entity, const limen::property::Property& ) { entity.wake(); }
	static limen::init::Registration breakableProperties( []{ limen::property::bind<limen::BreakableBehavior::State>( ::changed ); } );
}

bool limen::BreakableBehavior::breaks( limen::Object& self, size_t breaker ) {
	auto& m = this->getComponent<State>();
	if ( m.run.broken ) return false;
	m.run.broken = true;
	m.run.breaker = breaker;
	if ( this->hasComponent<limen::HealthBehavior::State>() ) this->getComponent<limen::HealthBehavior::State>().run.dead = true; // no health left
	// as in Source: not solid during its OnBreak, gone after
	::gone( self, m );
	limen::io::fire( self, "OnBreak", {}, breaker );
	if ( !m.sound.empty() ) limen::sound::play( self, m.sound, { .loop = false, .spatial = true, .unique = false } );
	::leave( self, m );
	self.wake();
	return true;
}
bool limen::BreakableBehavior::hit( limen::Object& self, limen::Entity& other, float approach ) {
	auto& m = this->getComponent<State>();
	if ( m.run.broken || !m.impact || &other == &self ) return false;
	const auto* body = ::bodyComponent( other );
	if ( body && ( body->collider.category & Collider::CATEGORY_PLAYER ) ) return false; // the player walking or running into it does not break it
	// the hitting mass: the other's if it moves, else its own, having moved into something static
	float mass = ::massOf( body );
	if ( mass <= 0.0f ) mass = ::massOf( ::bodyComponent( self ) );
	if ( mass <= 0.0f ) return false;
	const size_t by = other.uid();
	if ( m.immediate ) {
		if ( !this->hasComponent<limen::HealthBehavior::State>() ) return breaks( self, by );
		const float health = this->getComponent<limen::HealthBehavior::State>().health;
		return limen::damage::apply( self, health + 1.0f, limen::damage::CRUSH, by, by );
	}
	if ( approach < m.minSpeed ) return false;
	return limen::damage::apply( self, approach * mass * m.scale, limen::damage::CRUSH, by, by );
}

void limen::BreakableBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	// breaks when its health runs out
	if ( this->hasComponent<limen::HealthBehavior::State>() ) this->getComponent<limen::HealthBehavior::State>().run.died = []( limen::Object& e, size_t by ) { breaks( e, by ); };

	limen::io::declare( self, limen::io::Input{ "Break", Kind::NONE, "it breaks", []( limen::Entity& e, const limen::io::Message& msg ) { breaks( e.as<limen::Object>(), msg.activator ? msg.activator : msg.caller ); } } );
	limen::io::declare( self, limen::io::Output{ "OnBreak", Kind::NONE, "it breaks (by what broke it)" } );
}
void limen::BreakableBehavior::tick( limen::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& m = this->getComponent<State>();
	// broken: gone once its instance and body exist, asleep after
	if ( m.run.broken ) { if ( ::gone( self, m ) ) this->sleepAt( limen::scene::SLEEP_MOVER, token ); return; }
	// an impact per new contact since the last physics step
	if ( auto* body = ::bodyOf( self ); body && m.impact && m.run.looked != limen::time::simulation::current ) {
		m.run.looked = limen::time::simulation::current;
		for ( const auto& event : limen::physics::getCollisionEvents( *body ) ) {
			if ( event.state != pod::CollisionState::ENTER ) continue;
			const auto* other = event.a == body ? event.b : event.a;
			if ( !other || other == body || !other->object ) continue;
			hit( self, *other->object, event.approach );
			if ( m.run.broken ) break;
		}
	}
	this->sleepAt( limen::scene::SLEEP_MOVER, token ); // until touched or sent an input
}
static limen::init::Registration BreakableBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::BreakableBehavior::tick, limen::scene::SLEEP_MOVER ); } );
void limen::BreakableBehavior::render( limen::Object& self ) {}
void limen::BreakableBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::BreakableBehavior::State::properties() {
	using Self = limen::BreakableBehavior::State;
	static const auto table = limen::property::table<Self>( "breakable", {
		LIMEN_PROPERTY( impact, "breakable.impact", "impacts hurt it" ),
		LIMEN_PROPERTY( minSpeed, "breakable.minSpeed", "min impact speed, m/s" ).min( 0 ),
		LIMEN_PROPERTY( scale, "breakable.scale", "impact damage scale (speed x mass)" ).min( 0 ),
		LIMEN_PROPERTY( immediate, "breakable.immediate", "first impact breaks it" ),
		LIMEN_PROPERTY( sound, "breakable.sound", "break sound (file, script:, schema:, tags:)" ).file(),
		LIMEN_PROPERTY( leaves, "breakable.leaves", "what it leaves where it breaks: descriptions made there, turned as it was, moving as it moved" ).file(),
	} );
	return table;
}
// a record keeps that it is broken: restored gone, without its OnBreak or sound
void limen::BreakableBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	if ( !run.broken ) return;
	writer.u8( 1 );
}
void limen::BreakableBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	const uint8_t flag = reader.u8();
	if ( !reader.ok() || flag != 1 ) return;
	run.broken = true;
	run.shown = -1;
	if ( self.hasComponent<limen::HealthBehavior::State>() ) self.getComponent<limen::HealthBehavior::State>().run.dead = true;
	self.wake();
}

#include <limen/ext/lua/component.h>
// bound by the Lua C API, native.h: broken
LIMEN_LUA_NATIVE( limen::BreakableBehavior, State )
LIMEN_LUA_REGISTER_COMPONENT(limen::BreakableBehavior::State)
namespace {
	namespace binds {
		bool broken( const limen::BreakableBehavior::State& m ) { return m.run.broken; }
	}
	static limen::init::Registration nativeBreakableBehaviorMetadata( []{
		ext::lua::onInitialization( []{
			ext::lua::native::Class<limen::BreakableBehavior::State>( ext::lua::state.lua_state(), "BreakableBehavior::State" )
				.method<&binds::broken>( "broken" )
				.done();
		} );
	} );
}
