#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/singletons/pre_main.h>

#include <algorithm>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::RemoveBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::RemoveBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::RemoveBehavior::State;
	using Kind = limen::io::Kind;

	// on input: its targets, its signal links' targets, else those inside its trigger
	void told( limen::Object& self, const limen::io::Message& msg ) {
		const auto& m = this->getComponent<State>();
		limen::stl::vector<limen::Entity*> gone;
		const auto add = [&]( limen::Entity* e ) { if ( e && e != &self && std::find( gone.begin(), gone.end(), e ) == gone.end() ) gone.emplace_back( e ); };
		auto* state = limen::io::stateOf( self );
		if ( state && !m.targets.empty() ) for ( auto* e : limen::io::targets( *state, m.targets, &self, msg ) ) add( e );
		if ( state && m.linked && self.hasComponent<limen::io::Links>() ) {
			const auto relations = self.getComponent<limen::io::Links>().signals;
			for ( const auto& relation : relations ) for ( const auto* link : limen::io::linksOf( self, relation ) ) for ( auto* e : limen::io::targets( *state, link->target, &self, msg ) ) add( e );
		}
		if ( m.targets.empty() && !m.linked ) for ( size_t uid : limen::TriggerBehavior::touching( self ) ) add( limen::Entity::find( uid ) );
		for ( auto* e : gone ) if ( limen::RemoveBehavior::removes( self, *e ) ) e->queueDeletion();
	}

	void changed( limen::Entity& entity, const limen::property::Property& ) {}
	static limen::StaticInitialization removeProperties( []{ limen::property::bind<limen::RemoveBehavior::State>( ::changed ); } );
}

bool limen::RemoveBehavior::removes( limen::Object& self, limen::Entity& other ) {
	const auto& m = this->getComponent<State>();
	if ( &other == &self ) return false;
	const auto* body = other.hasComponent<pod::PhysicsBody>() ? &other.getComponent<pod::PhysicsBody>() : nullptr;
	auto& scene = limen::scene::current();
	const bool player = ( body && ( body->collider.category & pod::Collider::CATEGORY_PLAYER ) ) || ( scene.getPlayer().uid() == other.uid() && scene.uid() != other.uid() );
	if ( player && !m.player ) return false;
	if ( m.dynamic && !( body && body->inverseMass != 0.0f ) ) return false;
	return true;
}
void limen::RemoveBehavior::entered( limen::Object& self, size_t uid ) {
	const auto& m = this->getComponent<State>();
	if ( !m.targets.empty() || m.linked ) return;
	auto* other = limen::Entity::find( uid );
	if ( other && removes( self, *other ) ) other->queueDeletion();
}

void limen::RemoveBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	auto& links = limen::io::attach( self );
	limen::io::declare( self, limen::io::Input{ "Remove", Kind::NONE, "what it takes out is taken out", []( limen::Entity& e, const limen::io::Message& msg ) { ::told( e.as<limen::Object>(), msg ); } } );
	// Dark's: signals from its links
	if ( !links.signals.empty() ) {
		limen::io::declare( self, limen::io::Input{ "TurnOn", Kind::NONE, "as Remove", []( limen::Entity& e, const limen::io::Message& msg ) { ::told( e.as<limen::Object>(), msg ); } } );
		limen::io::declare( self, limen::io::Input{ "Toggle", Kind::NONE, "as Remove", []( limen::Entity& e, const limen::io::Message& msg ) { ::told( e.as<limen::Object>(), msg ); } } );
	}
}
void limen::RemoveBehavior::tick( limen::Object& self ) {}
void limen::RemoveBehavior::render( limen::Object& self ) {}
void limen::RemoveBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::RemoveBehavior::State::properties() {
	using Self = limen::RemoveBehavior::State;
	static const auto table = limen::property::table<Self>( "remove", {
		LIMEN_PROPERTY( targets, "remove.targets", "targets (name, class, #id); none = what enters" ),
		LIMEN_PROPERTY( linked, "remove.linked", "remove link targets" ),
		LIMEN_PROPERTY( dynamic, "remove.dynamic", "only bodies with mass" ),
		LIMEN_PROPERTY( player, "remove.player", "include the player" ),
	} );
	return table;
}
// nothing recorded
void limen::RemoveBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::RemoveBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
