#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/singletons/pre_main.h>

#include <algorithm>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::TeleportBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::TeleportBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::TeleportBehavior::State;
	using Who = limen::TeleportBehavior::Who;
	using Kind = limen::io::Kind;

	// the target as an input would resolve it; empty: itself
	limen::Entity* found( limen::Object& self, const limen::stl::string& target, size_t activator ) {
		if ( target.empty() ) return &self;
		auto* state = limen::io::stateOf( self );
		if ( !state ) return nullptr;
		limen::io::Message message; message.activator = activator; message.caller = self.uid();
		const auto all = limen::io::targets( *state, target, &self, message );
		return all.empty() ? nullptr : all.front();
	}
	// its signal links' targets
	limen::stl::vector<limen::Entity*> linked( limen::Object& self ) {
		limen::stl::vector<limen::Entity*> out;
		auto* state = limen::io::stateOf( self );
		if ( !state || !self.hasComponent<limen::io::Links>() ) return out;
		const auto relations = self.getComponent<limen::io::Links>().signals;
		for ( const auto& relation : relations ) for ( const auto* link : limen::io::linksOf( self, relation ) )
			for ( auto* e : limen::io::targets( *state, link->target, &self ) ) if ( e && std::find( out.begin(), out.end(), e ) == out.end() ) out.emplace_back( e );
		return out;
	}
	// on input: moves its `who`
	void told( limen::Object& self, const limen::io::Message& msg ) {
		const auto& m = this->getComponent<State>();
		const auto destination = msg.parameter.kind == Kind::STRING ? msg.parameter.text : limen::stl::string();
		limen::stl::vector<limen::Entity*> subjects;
		switch ( m.who ) {
			case Who::TOUCHERS: for ( size_t uid : limen::TriggerBehavior::touching( self ) ) if ( auto* e = limen::Entity::find( uid ) ) subjects.emplace_back( e ); break;
			case Who::ACTIVATOR: if ( auto* e = msg.activator ? limen::Entity::find( msg.activator ) : nullptr ) subjects.emplace_back( e ); break;
			case Who::PLAYER: { auto& scene = limen::scene::current(); if ( scene.getPlayer().uid() != scene.uid() ) subjects.emplace_back( &scene.getPlayer() ); } break;
			case Who::LINKED: subjects = ::linked( self ); break;
		}
		for ( auto* subject : subjects ) limen::TeleportBehavior::teleport( self, *subject, destination );
	}

	void changed( limen::Entity& entity, const limen::property::Property& ) {}
	static limen::StaticInitialization teleportProperties( []{ limen::property::bind<limen::TeleportBehavior::State>( ::changed ); } );
}

bool limen::TeleportBehavior::teleport( limen::Object& self, limen::Entity& subject, const limen::stl::string& destination ) {
	const auto& m = this->getComponent<State>();
	auto* to = ::found( self, destination.empty() ? m.destination : destination, subject.uid() );
	if ( !to || to == &subject || !to->hasComponent<pod::Transform<>>() ) return false;
	auto& transform = subject.getComponent<pod::Transform<>>();
	const auto there = limen::transform::flatten( to->getComponent<pod::Transform<>>() );
	const auto here = limen::transform::flatten( transform );
	auto* body = subject.hasComponent<pod::PhysicsBody>() && subject.getComponent<pod::PhysicsBody>().world ? &subject.getComponent<pod::PhysicsBody>() : nullptr;
	const bool player = body && ( body->collider.category & pod::Collider::CATEGORY_PLAYER );
	// keeps its offset from the landmark; else at the destination, facing its way; the player's origin is its middle, so its feet go there
	auto* landmark = m.landmark.empty() ? nullptr : ::found( self, m.landmark, subject.uid() );
	pod::Vector3f position = there.position;
	pod::Quaternion<> orientation = here.orientation;
	if ( landmark && landmark->hasComponent<pod::Transform<>>() ) position += here.position - limen::transform::flatten( landmark->getComponent<pod::Transform<>>() ).position;
	else {
		if ( player ) position.y += here.position.y - body->bounds.min.y;
		if ( m.orient ) orientation = there.orientation;
	}
	// in parent space; the body follows its entity
	if ( transform.reference ) {
		const auto parent = limen::transform::flatten( *transform.reference );
		transform.position = limen::transform::applyInverse( parent, position );
		transform.orientation = limen::quaternion::multiply( limen::quaternion::inverse( parent.orientation ), orientation );
	} else {
		transform.position = position;
		transform.orientation = orientation;
	}
	if ( body ) limen::physics::applyVelocity( *body, {} );
	subject.wake();
	return true;
}
void limen::TeleportBehavior::entered( limen::Object& self, size_t uid ) {
	if ( this->getComponent<State>().who != Who::TOUCHERS ) return;
	if ( auto* subject = limen::Entity::find( uid ) ) teleport( self, *subject );
}

void limen::TeleportBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	auto& links = limen::io::attach( self );
	limen::io::declare( self, limen::io::Input{ "Teleport", Kind::STRING, "what it moves is moved (to here, where a destination is said)", []( limen::Entity& e, const limen::io::Message& msg ) { ::told( e.as<limen::Object>(), msg ); } } );
	// Dark's: signals from its links
	if ( !links.signals.empty() ) {
		limen::io::declare( self, limen::io::Input{ "TurnOn", Kind::NONE, "as Teleport", []( limen::Entity& e, const limen::io::Message& msg ) { ::told( e.as<limen::Object>(), msg ); } } );
		limen::io::declare( self, limen::io::Input{ "Toggle", Kind::NONE, "as Teleport", []( limen::Entity& e, const limen::io::Message& msg ) { ::told( e.as<limen::Object>(), msg ); } } );
	}
}
void limen::TeleportBehavior::tick( limen::Object& self ) {}
void limen::TeleportBehavior::render( limen::Object& self ) {}
void limen::TeleportBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::TeleportBehavior::State::properties() {
	using Self = limen::TeleportBehavior::State;
	static const auto table = limen::property::table<Self>( "teleport", {
		LIMEN_PROPERTY( destination, "teleport.destination", "target (name, #id, class); none = itself" ),
		LIMEN_PROPERTY( landmark, "teleport.landmark", "landmark: keep offset and facing from it" ),
		LIMEN_PROPERTY( who, "teleport.who", "who: touchers, activator, player, or linked" ).named( { { "touchers", 0 }, { "activator", 1 }, { "player", 2 }, { "linked", 3 } } ),
		LIMEN_PROPERTY( orient, "teleport.orient", "face as the destination (not with a landmark)" ),
	} );
	return table;
}
// nothing recorded
void limen::TeleportBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::TeleportBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
