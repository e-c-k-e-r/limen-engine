#include "behavior.h"
#include <uf/engine/description/description.h>

#include <uf/engine/io/io.h>
#include <uf/engine/record/record.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/property/entity.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/singletons/pre_main.h>

#include <algorithm>

UF_BEHAVIOR_REGISTER_CPP(ext::RemoveBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::RemoveBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using Metadata = ext::RemoveBehavior::Metadata;
	using Kind = uf::io::Kind;

	// what it is told to take out: what its targets name, what its signal links point at, else what is in its trigger
	void told( uf::Object& self, const uf::io::Message& msg ) {
		const auto& m = this->getComponent<Metadata>();
		uf::stl::vector<uf::Entity*> gone;
		const auto add = [&]( uf::Entity* e ) { if ( e && e != &self && std::find( gone.begin(), gone.end(), e ) == gone.end() ) gone.emplace_back( e ); };
		auto* state = uf::io::stateOf( self );
		if ( state && !m.targets.empty() ) for ( auto* e : uf::io::targets( *state, m.targets, &self, msg ) ) add( e );
		if ( state && m.linked && self.hasComponent<uf::io::Links>() ) {
			const auto relations = self.getComponent<uf::io::Links>().signals;
			for ( const auto& relation : relations ) for ( const auto* link : uf::io::linksOf( self, relation ) ) for ( auto* e : uf::io::targets( *state, link->target, &self, msg ) ) add( e );
		}
		if ( m.targets.empty() && !m.linked ) for ( size_t uid : ext::TriggerBehavior::touching( self ) ) add( uf::Entity::find( uid ) );
		for ( auto* e : gone ) if ( ext::RemoveBehavior::removes( self, *e ) ) e->queueDeletion();
	}

	void changed( uf::Entity& entity, const uf::property::Property& ) {}
	static uf::StaticInitialization removeProperties( []{ uf::property::bind<ext::RemoveBehavior::Metadata>( ::changed ); } );
}

bool ext::RemoveBehavior::removes( uf::Object& self, uf::Entity& other ) {
	const auto& m = this->getComponent<Metadata>();
	if ( &other == &self ) return false;
	const auto* body = other.hasComponent<pod::PhysicsBody>() ? &other.getComponent<pod::PhysicsBody>() : nullptr;
	auto& scene = uf::scene::getCurrentScene();
	const bool player = ( body && ( body->collider.category & pod::Collider::CATEGORY_PLAYER ) ) || ( scene.getPlayer().getUid() == other.getUid() && scene.getUid() != other.getUid() );
	if ( player && !m.player ) return false;
	if ( m.dynamic && !( body && body->inverseMass != 0.0f ) ) return false;
	return true;
}
void ext::RemoveBehavior::entered( uf::Object& self, size_t uid ) {
	const auto& m = this->getComponent<Metadata>();
	if ( !m.targets.empty() || m.linked ) return;
	auto* other = uf::Entity::find( uid );
	if ( other && removes( self, *other ) ) other->queueDeletion();
}

void ext::RemoveBehavior::initialize( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	uf::description::load( self, m );
	UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( m );
	auto& links = uf::io::attach( self );
	uf::io::declare( self, uf::io::Input{ "Remove", Kind::NONE, "what it takes out is taken out", []( uf::Entity& e, const uf::io::Message& msg ) { ::told( e.as<uf::Object>(), msg ); } } );
	// (Dark's: what its links send it)
	if ( !links.signals.empty() ) {
		uf::io::declare( self, uf::io::Input{ "TurnOn", Kind::NONE, "as Remove", []( uf::Entity& e, const uf::io::Message& msg ) { ::told( e.as<uf::Object>(), msg ); } } );
		uf::io::declare( self, uf::io::Input{ "Toggle", Kind::NONE, "as Remove", []( uf::Entity& e, const uf::io::Message& msg ) { ::told( e.as<uf::Object>(), msg ); } } );
	}
}
void ext::RemoveBehavior::tick( uf::Object& self ) {}
void ext::RemoveBehavior::render( uf::Object& self ) {}
void ext::RemoveBehavior::destroy( uf::Object& self ) {}
#undef this

const uf::property::Table& ext::RemoveBehavior::Metadata::properties() {
	using Self = ext::RemoveBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "remove", {
		UF_PROPERTY( targets, "remove.targets", "targets (name, class, #id); none = what enters" ),
		UF_PROPERTY( linked, "remove.linked", "remove link targets" ),
		UF_PROPERTY( dynamic, "remove.dynamic", "only bodies with mass" ),
		UF_PROPERTY( player, "remove.player", "include the player" ),
	} );
	return table;
}
// what a record keeps: nothing
void ext::RemoveBehavior::Metadata::pack( uf::Object& self, uf::record::Writer& writer ) {}
void ext::RemoveBehavior::Metadata::unpack( uf::Object& self, uf::record::Reader& reader ) {}
