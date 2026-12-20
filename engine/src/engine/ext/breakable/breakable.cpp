#include "behavior.h"
#include <uf/engine/description/description.h>
#include "../volume/behavior.h"

#include <uf/engine/io/io.h>
#include <uf/engine/damage/damage.h>
#include <uf/engine/sound/sound.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/graph/visibility.h>
#include <uf/engine/object/behavior.h>
#include <uf/engine/record/record.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/property/entity.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/time/time.h>
#include <uf/utils/singletons/pre_main.h>

UF_BEHAVIOR_REGISTER_CPP(ext::BreakableBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::BreakableBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using Metadata = ext::BreakableBehavior::Metadata;
	using Kind = uf::io::Kind;
	using Collider = pod::Collider;

	pod::PhysicsBody* bodyOf( uf::Entity& entity ) {
		if ( !entity.hasComponent<pod::PhysicsBody>() ) return nullptr;
		auto& body = entity.getComponent<pod::PhysicsBody>();
		return body.world ? &body : nullptr;
	}
	// (what it is said to be: a body that is not in a world yet has its kind and its mass)
	const pod::PhysicsBody* saidBody( uf::Entity& entity ) { return entity.hasComponent<pod::PhysicsBody>() ? &entity.getComponent<pod::PhysicsBody>() : nullptr; }
	float massOf( const pod::PhysicsBody* body ) { return body && body->inverseMass > 0.0f ? 1.0f / body->inverseMass : 0.0f; }

	// broken: not drawn, and out of the world's bodies, once its node's instance and its body are there (true: it is)
	bool gone( uf::Object& self, Metadata& m ) {
		if ( m.run.shown == 0 ) return true;
		bool hidden = true, unbodied = true;
		pod::Graph* graph = NULL;
		auto* node = uf::graph::nodeOf( self, &graph );
		if ( node && graph && node->mesh >= 0 ) {
			if ( uf::graph::hasObject( *node ) ) uf::graph::setHidden( *graph, *node, true );
			else hidden = false; // (its instance is to come)
		}
		if ( auto* body = ::bodyOf( self ) ) {
			uf::physics::setColliderCategory( *body, (uint32_t) Collider::CATEGORY_NONE );
			if ( body->inverseMass > 0.0f ) uf::physics::freeze( *body );
		} else unbodied = !self.hasComponent<uf::ObjectBehavior::Metadata>() || self.getComponent<uf::ObjectBehavior::Metadata>().physics.type == uf::ObjectBehavior::NONE;
		if ( hidden && unbodied ) m.run.shown = 0;
		return m.run.shown == 0;
	}

	void changed( uf::Entity& entity, const uf::property::Property& ) { entity.wake(); }
	static uf::StaticInitialization breakableProperties( []{ uf::property::bind<ext::BreakableBehavior::Metadata>( ::changed ); } );
}

bool ext::BreakableBehavior::breaks( uf::Object& self, size_t breaker ) {
	auto& m = this->getComponent<Metadata>();
	if ( m.run.broken ) return false;
	m.run.broken = true;
	m.run.breaker = breaker;
	if ( this->hasComponent<ext::HealthBehavior::Metadata>() ) this->getComponent<ext::HealthBehavior::Metadata>().run.dead = true; // (none left to take)
	// (as Source's: it is not solid as its OnBreak goes, gone after)
	::gone( self, m );
	uf::io::fire( self, "OnBreak", {}, breaker );
	if ( !m.sound.empty() ) uf::sound::play( self, m.sound, { .loop = false, .spatial = true, .unique = false } );
	self.wake();
	return true;
}
bool ext::BreakableBehavior::hit( uf::Object& self, uf::Entity& other, float approach ) {
	auto& m = this->getComponent<Metadata>();
	if ( m.run.broken || !m.impact || &other == &self ) return false;
	const auto* body = ::saidBody( other );
	if ( body && ( body->collider.category & Collider::CATEGORY_PLAYER ) ) return false; // (the player walking or running into it does not break it)
	// the mass that hit it: what moves, else its own (it moved into what does not)
	float mass = ::massOf( body );
	if ( mass <= 0.0f ) mass = ::massOf( ::saidBody( self ) );
	if ( mass <= 0.0f ) return false;
	const size_t by = other.getUid();
	if ( m.immediate ) {
		if ( !this->hasComponent<ext::HealthBehavior::Metadata>() ) return breaks( self, by );
		const float health = this->getComponent<ext::HealthBehavior::Metadata>().health;
		return uf::damage::apply( self, health + 1.0f, uf::damage::CRUSH, by, by );
	}
	if ( approach < m.minSpeed ) return false;
	return uf::damage::apply( self, approach * mass * m.scale, uf::damage::CRUSH, by, by );
}

void ext::BreakableBehavior::initialize( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	uf::description::load( self, m );
	UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( m );
	uf::io::attach( self );
	// (what its health says: at none it breaks)
	if ( this->hasComponent<ext::HealthBehavior::Metadata>() ) this->getComponent<ext::HealthBehavior::Metadata>().run.died = []( uf::Object& e, size_t by ) { breaks( e, by ); };

	uf::io::declare( self, uf::io::Input{ "Break", Kind::NONE, "it breaks", []( uf::Entity& e, const uf::io::Message& msg ) { breaks( e.as<uf::Object>(), msg.activator ? msg.activator : msg.caller ); } } );
	uf::io::declare( self, uf::io::Output{ "OnBreak", Kind::NONE, "it breaks (by what broke it)" } );
}
void ext::BreakableBehavior::tick( uf::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& m = this->getComponent<Metadata>();
	// (broken: gone as soon as its node's instance and its body are there; asleep after)
	if ( m.run.broken ) { if ( ::gone( self, m ) ) this->sleepAt( uf::scene::SLEEP_MOVER, token ); return; }
	// what came to touch it since the physics last stepped: an impact each
	if ( auto* body = ::bodyOf( self ); body && m.impact && m.run.looked != uf::time::simulation::current ) {
		m.run.looked = uf::time::simulation::current;
		for ( const auto& event : uf::physics::getCollisionEvents( *body ) ) {
			if ( event.state != pod::CollisionState::ENTER ) continue;
			const auto* other = event.a == body ? event.b : event.a;
			if ( !other || other == body || !other->object ) continue;
			hit( self, *other->object, event.approach );
			if ( m.run.broken ) break;
		}
	}
	this->sleepAt( uf::scene::SLEEP_MOVER, token ); // (asleep until it is touched or told)
}
static uf::StaticInitialization BreakableBehaviorSleeper( []{ uf::scene::registerSleeper( &ext::BreakableBehavior::tick, uf::scene::SLEEP_MOVER ); } );
void ext::BreakableBehavior::render( uf::Object& self ) {}
void ext::BreakableBehavior::destroy( uf::Object& self ) {}
#undef this

const uf::property::Table& ext::BreakableBehavior::Metadata::properties() {
	using Self = ext::BreakableBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "breakable", {
		UF_PROPERTY( impact, "breakable.impact", "impacts hurt it" ),
		UF_PROPERTY( minSpeed, "breakable.minSpeed", "min impact speed, m/s" ).min( 0 ),
		UF_PROPERTY( scale, "breakable.scale", "impact damage scale (speed x mass)" ).min( 0 ),
		UF_PROPERTY( immediate, "breakable.immediate", "first impact breaks it" ),
		UF_PROPERTY( sound, "breakable.sound", "break sound (file, script:, schema:, tags:)" ),
	} );
	return table;
}
// what a record keeps: that it is broken (made again so: gone, without its OnBreak or its sound)
void ext::BreakableBehavior::Metadata::pack( uf::Object& self, uf::record::Writer& writer ) {
	if ( !run.broken ) return;
	writer.u8( 1 );
}
void ext::BreakableBehavior::Metadata::unpack( uf::Object& self, uf::record::Reader& reader ) {
	const uint8_t said = reader.u8();
	if ( !reader.ok() || said != 1 ) return;
	run.broken = true;
	run.shown = -1;
	if ( self.hasComponent<ext::HealthBehavior::Metadata>() ) self.getComponent<ext::HealthBehavior::Metadata>().run.dead = true;
	self.wake();
}

#include <uf/ext/lua/component.h>
// bound by the Lua C API (native.h): whether it is broken
UF_LUA_NATIVE( ext::BreakableBehavior, Metadata )
UF_LUA_REGISTER_COMPONENT(ext::BreakableBehavior::Metadata)
namespace {
	namespace binds {
		bool broken( const ext::BreakableBehavior::Metadata& m ) { return m.run.broken; }
	}
	static uf::StaticInitialization nativeBreakableBehaviorMetadata( []{
		ext::lua::onInitialization( []{
			ext::lua::native::Class<ext::BreakableBehavior::Metadata>( ext::lua::state.lua_state(), "BreakableBehavior::Metadata" )
				.method<&binds::broken>( "broken" )
				.done();
		} );
	} );
}
