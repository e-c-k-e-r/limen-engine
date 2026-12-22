#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/damage/damage.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/time/time.h>
#include <limen/utils/singletons/pre_main.h>

#include <algorithm>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::HurtBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::HurtBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::HurtBehavior::State;
	using Kind = limen::io::Kind;
	constexpr float EVERY = 0.5f; // seconds between hits

	double now( limen::Object& self ) { auto* state = limen::io::stateOf( self ); return state ? state->now() : limen::time::simulation::current; }
	// OnHurtPlayer or OnHurt when the damage was taken
	bool hurt( limen::Object& self, State& m, size_t uid, float amount ) {
		auto* other = limen::Entity::find( uid );
		if ( !other || !limen::damage::apply( *other, amount, m.kind, self.uid(), self.uid() ) ) return false;
		const bool player = other->hasComponent<pod::PhysicsBody>() && ( other->getComponent<pod::PhysicsBody>().collider.category & pod::Collider::CATEGORY_PLAYER );
		limen::io::fire( self, player ? "OnHurtPlayer" : "OnHurt", {}, uid );
		return true;
	}

	void changed( limen::Entity& entity, const limen::property::Property& ) {}
	static limen::StaticInitialization hurtProperties( []{ limen::property::bind<limen::HurtBehavior::State>( ::changed ); } );
}

// half a second of damage every half second, the first on arrival
void limen::HurtBehavior::during( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	const double at = ::now( self );
	if ( m.run.next >= 0.0 && at < m.run.next ) return;
	m.run.next = at + EVERY;
	m.run.hurt.clear();
	for ( size_t uid : limen::TriggerBehavior::touching( self ) ) if ( ::hurt( self, m, uid, m.damage * EVERY ) ) m.run.hurt.emplace_back( uid );
}
// one leaving before its first hit is hurt on the way out
void limen::HurtBehavior::left( limen::Object& self, size_t uid ) {
	auto& m = this->getComponent<State>();
	if ( std::find( m.run.hurt.begin(), m.run.hurt.end(), uid ) == m.run.hurt.end() ) ::hurt( self, m, uid, m.damage * EVERY );
	m.run.hurt.erase( std::remove( m.run.hurt.begin(), m.run.hurt.end(), uid ), m.run.hurt.end() );
	if ( limen::TriggerBehavior::touching( self ).empty() ) m.run.next = -1.0; // the next arrival is hit at once
}

void limen::HurtBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	limen::io::declare( self, limen::io::Input{ "SetDamage", Kind::FLOAT, "its damage, health a second", []( limen::Entity& e, const limen::io::Message& msg ) { e.getComponent<State>().damage = msg.parameter.number; } } );
	limen::io::declare( self, limen::io::Output{ "OnHurt", Kind::NONE, "it hurts something (not the player)" } );
	limen::io::declare( self, limen::io::Output{ "OnHurtPlayer", Kind::NONE, "it hurts the player" } );
}
void limen::HurtBehavior::tick( limen::Object& self ) {}
void limen::HurtBehavior::render( limen::Object& self ) {}
void limen::HurtBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::HurtBehavior::State::properties() {
	using Self = limen::HurtBehavior::State;
	static const auto table = limen::property::table<Self>( "hurt", {
		LIMEN_PROPERTY( damage, "hurt.damage", "damage/s to what is inside; < 0 heals" ),
		LIMEN_PROPERTY( cap, "hurt.cap", "damage cap (Source damagecap; unused)" ).min( 0 ),
		LIMEN_PROPERTY( kind, "hurt.kind", "damage type bits (Source damagetype)" ),
	} );
	return table;
}
// nothing recorded beyond properties, which hold a SetDamage; version 1 held damage
void limen::HurtBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::HurtBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const float recorded = reader.f32();
	if ( reader.ok() ) damage = recorded;
}
