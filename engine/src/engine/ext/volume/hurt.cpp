#include "behavior.h"
#include <uf/engine/description/description.h>

#include <uf/engine/io/io.h>
#include <uf/engine/damage/damage.h>
#include <uf/engine/record/record.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/property/entity.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/time/time.h>
#include <uf/utils/singletons/pre_main.h>

#include <algorithm>

UF_BEHAVIOR_REGISTER_CPP(ext::HurtBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::HurtBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using Metadata = ext::HurtBehavior::Metadata;
	using Kind = uf::io::Kind;
	constexpr float EVERY = 0.5f; // (seconds between its hurts)

	double now( uf::Object& self ) { auto* state = uf::io::stateOf( self ); return state ? state->now() : uf::time::simulation::current; }
	// one hurt by `amount`: OnHurtPlayer or OnHurt where it took it
	bool hurt( uf::Object& self, Metadata& m, size_t uid, float amount ) {
		auto* other = uf::Entity::find( uid );
		if ( !other || !uf::damage::apply( *other, amount, m.kind, self.getUid(), self.getUid() ) ) return false;
		const bool player = other->hasComponent<pod::PhysicsBody>() && ( other->getComponent<pod::PhysicsBody>().collider.category & pod::Collider::CATEGORY_PLAYER );
		uf::io::fire( self, player ? "OnHurtPlayer" : "OnHurt", {}, uid );
		return true;
	}

	void changed( uf::Entity& entity, const uf::property::Property& ) {}
	static uf::StaticInitialization hurtProperties( []{ uf::property::bind<ext::HurtBehavior::Metadata>( ::changed ); } );
}

// each in its trigger hurt by half a second of its damage, every half second (the first as it comes)
void ext::HurtBehavior::during( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	const double at = ::now( self );
	if ( m.run.next >= 0.0 && at < m.run.next ) return;
	m.run.next = at + EVERY;
	m.run.hurt.clear();
	for ( size_t uid : ext::TriggerBehavior::touching( self ) ) if ( ::hurt( self, m, uid, m.damage * EVERY ) ) m.run.hurt.emplace_back( uid );
}
// one that leaves before it was hurt is hurt as it goes
void ext::HurtBehavior::left( uf::Object& self, size_t uid ) {
	auto& m = this->getComponent<Metadata>();
	if ( std::find( m.run.hurt.begin(), m.run.hurt.end(), uid ) == m.run.hurt.end() ) ::hurt( self, m, uid, m.damage * EVERY );
	m.run.hurt.erase( std::remove( m.run.hurt.begin(), m.run.hurt.end(), uid ), m.run.hurt.end() );
	if ( ext::TriggerBehavior::touching( self ).empty() ) m.run.next = -1.0; // (the next to come is hurt as it comes)
}

void ext::HurtBehavior::initialize( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	uf::description::load( self, m );
	UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( m );
	uf::io::attach( self );
	uf::io::declare( self, uf::io::Input{ "SetDamage", Kind::FLOAT, "its damage, health a second", []( uf::Entity& e, const uf::io::Message& msg ) { e.getComponent<Metadata>().damage = msg.parameter.number; } } );
	uf::io::declare( self, uf::io::Output{ "OnHurt", Kind::NONE, "it hurts something (not the player)" } );
	uf::io::declare( self, uf::io::Output{ "OnHurtPlayer", Kind::NONE, "it hurts the player" } );
}
void ext::HurtBehavior::tick( uf::Object& self ) {}
void ext::HurtBehavior::render( uf::Object& self ) {}
void ext::HurtBehavior::destroy( uf::Object& self ) {}
#undef this

const uf::property::Table& ext::HurtBehavior::Metadata::properties() {
	using Self = ext::HurtBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "hurt", {
		UF_PROPERTY( damage, "hurt.damage", "damage/s to what is inside; < 0 heals" ),
		UF_PROPERTY( cap, "hurt.cap", "damage cap (Source damagecap; unused)" ).min( 0 ),
		UF_PROPERTY( kind, "hurt.kind", "damage type bits (Source damagetype)" ),
	} );
	return table;
}
// what a record keeps of it: nothing of its own (its damage, where SetDamage changed it: its record's properties); an older record's, its damage
void ext::HurtBehavior::Metadata::pack( uf::Object& self, uf::record::Writer& writer ) {}
void ext::HurtBehavior::Metadata::unpack( uf::Object& self, uf::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const float said = reader.f32();
	if ( reader.ok() ) damage = said;
}
