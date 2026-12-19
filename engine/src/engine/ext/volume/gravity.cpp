#include "behavior.h"
#include <uf/engine/description/description.h>

#include <uf/engine/io/io.h>
#include <uf/engine/record/record.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/property/entity.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/singletons/pre_main.h>

UF_BEHAVIOR_REGISTER_CPP(ext::GravityBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::GravityBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using Metadata = ext::GravityBehavior::Metadata;

	pod::PhysicsBody* bodyOf( size_t uid ) {
		auto* other = uf::Entity::find( uid );
		if ( !other || !other->hasComponent<pod::PhysicsBody>() ) return nullptr;
		auto& body = other->getComponent<pod::PhysicsBody>();
		return body.world && body.inverseMass != 0.0f ? &body : nullptr;
	}
	// each one's own gravity back (what it gave stays where it keeps it)
	void restore( uf::Object& self, Metadata& m ) {
		for ( const auto& [ uid, had ] : m.run.had ) if ( auto* body = ::bodyOf( uid ) ) uf::physics::setGravity( *body, had );
		m.run.had.clear();
	}

	void changed( uf::Entity& entity, const uf::property::Property& ) {}
	static uf::StaticInitialization gravityProperties( []{ uf::property::bind<ext::GravityBehavior::Metadata>( ::changed ); } );
}

void ext::GravityBehavior::entered( uf::Object& self, size_t uid ) {
	auto& m = this->getComponent<Metadata>();
	auto* body = ::bodyOf( uid );
	if ( !body ) return;
	const auto own = uf::physics::getGravity( *body );
	if ( !m.keep && !m.run.had.count( uid ) ) m.run.had[uid] = body->gravity; // (as it said it: none, the world's)
	uf::physics::setGravity( *body, ( m.keep ? body->world->gravity : own ) * m.scale );
}
void ext::GravityBehavior::left( uf::Object& self, size_t uid ) {
	auto& m = this->getComponent<Metadata>();
	auto it = m.run.had.find( uid );
	if ( it == m.run.had.end() ) return;
	if ( auto* body = ::bodyOf( uid ) ) uf::physics::setGravity( *body, it->second );
	m.run.had.erase( it );
}

void ext::GravityBehavior::initialize( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	uf::description::load( self, m );
	UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( m );
}
void ext::GravityBehavior::tick( uf::Object& self ) {}
void ext::GravityBehavior::render( uf::Object& self ) {}
// (what is in it as it goes has its own back)
void ext::GravityBehavior::destroy( uf::Object& self ) { if ( this->hasComponent<Metadata>() ) ::restore( self, this->getComponent<Metadata>() ); }
#undef this

const uf::property::Table& ext::GravityBehavior::Metadata::properties() {
	using Self = ext::GravityBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "gravity", {
		UF_PROPERTY( scale, "gravity.scale", "gravity scale inside; 0 = weightless" ),
		UF_PROPERTY( keep, "gravity.keep", "world gravity times scale, kept on exit" ),
	} );
	return table;
}
// what a record keeps: nothing (what is in it is seen again; it gives back what it changed as it goes)
void ext::GravityBehavior::Metadata::pack( uf::Object& self, uf::record::Writer& writer ) {}
void ext::GravityBehavior::Metadata::unpack( uf::Object& self, uf::record::Reader& reader ) {}
