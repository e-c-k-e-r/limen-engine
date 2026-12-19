#include "behavior.h"
#include <uf/engine/description/description.h>

#include <uf/engine/io/io.h>
#include <uf/engine/damage/damage.h>
#include <uf/engine/record/record.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/property/entity.h>
#include <uf/utils/singletons/pre_main.h>

#include <algorithm>

UF_BEHAVIOR_REGISTER_CPP(ext::HealthBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::HealthBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using Metadata = ext::HealthBehavior::Metadata;
	using Kind = uf::io::Kind;

	float share( const Metadata& m ) { return m.max > 0.0f ? m.health / m.max : 0.0f; }

	void changed( uf::Entity& entity, const uf::property::Property& ) {}
	static uf::StaticInitialization healthProperties( []{ uf::property::bind<ext::HealthBehavior::Metadata>( ::changed ); } );
}

void ext::HealthBehavior::set( uf::Object& self, float health, size_t activator ) {
	auto& m = this->getComponent<Metadata>();
	if ( m.run.dead ) return;
	health = std::max( 0.0f, m.max > 0.0f ? std::min( health, m.max ) : health );
	if ( health == m.health ) return;
	m.health = health;
	uf::io::fire( self, "OnHealthChanged", uf::io::Parameter::of( ::share( m ) ), activator );
	if ( m.health > 0.0f ) return;
	m.run.dead = true;
	uf::io::fire( self, "OnDeath", {}, activator );
	if ( m.run.died ) m.run.died( self, activator );
}
bool ext::HealthBehavior::hurt( uf::Object& self, float amount, uint32_t kind, size_t inflictor, size_t attacker ) {
	auto& m = this->getComponent<Metadata>();
	if ( m.run.dead || m.health <= 0.0f || amount == 0.0f ) return false; // (dead, or none to take: it cannot be hurt)
	const size_t by = attacker ? attacker : inflictor;
	if ( amount > 0.0f ) uf::io::fire( self, "OnDamaged", uf::io::Parameter::of( amount ), by );
	set( self, m.health - amount, by );
	return true;
}

void ext::HealthBehavior::initialize( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	uf::description::load( self, m );
	UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( m );
	if ( m.max <= 0.0f ) m.max = m.health;
	uf::io::attach( self );

	const auto in = [&]( const char* name, const char* description, uf::io::Handler handler ) { uf::io::declare( self, uf::io::Input{ name, Kind::FLOAT, description, handler } ); };
	in( "SetHealth", "it has this much (at 0 it dies)", []( uf::Entity& e, const uf::io::Message& msg ) { set( e.as<uf::Object>(), msg.parameter.number, msg.activator ); } );
	in( "AddHealth", "it is given this much, up to its most", []( uf::Entity& e, const uf::io::Message& msg ) { auto& m = e.getComponent<Metadata>(); set( e.as<uf::Object>(), m.health + std::max( 0.0f, msg.parameter.number ), msg.activator ); } );
	in( "RemoveHealth", "this much is taken, as damage", []( uf::Entity& e, const uf::io::Message& msg ) { uf::damage::apply( e, std::max( 0.0f, msg.parameter.number ), uf::damage::GENERIC, msg.caller, msg.activator ); } );
	uf::io::declare( self, uf::io::Output{ "OnDamaged", Kind::FLOAT, "it is hurt (how much)" } );
	uf::io::declare( self, uf::io::Output{ "OnHealthChanged", Kind::FLOAT, "its health changes (its share of its most)" } );
	uf::io::declare( self, uf::io::Output{ "OnDeath", Kind::NONE, "it has none left" } );
}
void ext::HealthBehavior::tick( uf::Object& self ) {}
void ext::HealthBehavior::render( uf::Object& self ) {}
void ext::HealthBehavior::destroy( uf::Object& self ) {}
#undef this

const uf::property::Table& ext::HealthBehavior::Metadata::properties() {
	using Self = ext::HealthBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "health", {
		UF_PROPERTY( health, "health.health", "health; 0 at start = invulnerable" ).min( 0 ),
		UF_PROPERTY( max, "health.max", "max health; 0 = starting health" ).min( 0 ).derive(),
	} );
	return table;
}
// what a record keeps of it besides its properties (its health): whether it died
void ext::HealthBehavior::Metadata::pack( uf::Object& self, uf::record::Writer& writer ) {
	if ( !run.dead ) return;
	writer.u8( 2 );
}
void ext::HealthBehavior::Metadata::unpack( uf::Object& self, uf::record::Reader& reader ) {
	const uint8_t version = reader.u8();
	if ( version == 2 ) { run.dead = true; return; }
	if ( version != 1 ) return; // (an older record's: its health too)
	const float had = reader.f32();
	const bool dead = reader.u8() != 0;
	if ( !reader.ok() ) return;
	health = had;
	run.dead = dead;
}
