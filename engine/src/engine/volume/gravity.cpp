#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/singletons/pre_main.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::GravityBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::GravityBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::GravityBehavior::State;

	pod::PhysicsBody* bodyOf( size_t uid ) {
		auto* other = limen::Entity::find( uid );
		if ( !other || !other->hasComponent<pod::PhysicsBody>() ) return nullptr;
		auto& body = other->getComponent<pod::PhysicsBody>();
		return body.world && body.inverseMass != 0.0f ? &body : nullptr;
	}
	// restores each one's gravity; with keep, nothing was saved to restore
	void restore( limen::Object& self, State& m ) {
		for ( const auto& [ uid, had ] : m.run.had ) if ( auto* body = ::bodyOf( uid ) ) limen::physics::setGravity( *body, had );
		m.run.had.clear();
	}

	void changed( limen::Entity& entity, const limen::property::Property& ) {}
	static limen::StaticInitialization gravityProperties( []{ limen::property::bind<limen::GravityBehavior::State>( ::changed ); } );
}

void limen::GravityBehavior::entered( limen::Object& self, size_t uid ) {
	auto& m = this->getComponent<State>();
	auto* body = ::bodyOf( uid );
	if ( !body ) return;
	const auto own = limen::physics::getGravity( *body );
	if ( !m.keep && !m.run.had.count( uid ) ) m.run.had[uid] = body->gravity; // its own setting, unset meaning the world's
	limen::physics::setGravity( *body, ( m.keep ? body->world->gravity : own ) * m.scale );
}
void limen::GravityBehavior::left( limen::Object& self, size_t uid ) {
	auto& m = this->getComponent<State>();
	auto it = m.run.had.find( uid );
	if ( it == m.run.had.end() ) return;
	if ( auto* body = ::bodyOf( uid ) ) limen::physics::setGravity( *body, it->second );
	m.run.had.erase( it );
}

void limen::GravityBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
}
void limen::GravityBehavior::tick( limen::Object& self ) {}
void limen::GravityBehavior::render( limen::Object& self ) {}
// those inside get their own gravity back
void limen::GravityBehavior::destroy( limen::Object& self ) { if ( this->hasComponent<State>() ) ::restore( self, this->getComponent<State>() ); }
#undef this

const limen::property::Table& limen::GravityBehavior::State::properties() {
	using Self = limen::GravityBehavior::State;
	static const auto table = limen::property::table<Self>( "gravity", {
		LIMEN_PROPERTY( scale, "gravity.scale", "gravity scale inside; 0 = weightless" ),
		LIMEN_PROPERTY( keep, "gravity.keep", "world gravity times scale, kept on exit" ),
	} );
	return table;
}
// nothing recorded: occupants are seen again, and their gravity is restored on destroy
void limen::GravityBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::GravityBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
