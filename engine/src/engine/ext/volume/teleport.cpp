#include "behavior.h"
#include <uf/engine/description/description.h>

#include <uf/engine/io/io.h>
#include <uf/engine/record/record.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/property/entity.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/singletons/pre_main.h>

#include <algorithm>

UF_BEHAVIOR_REGISTER_CPP(ext::TeleportBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::TeleportBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using Metadata = ext::TeleportBehavior::Metadata;
	using Who = ext::TeleportBehavior::Who;
	using Kind = uf::io::Kind;

	// what a target names, as it would be told it (none said: itself)
	uf::Entity* found( uf::Object& self, const uf::stl::string& target, size_t activator ) {
		if ( target.empty() ) return &self;
		auto* state = uf::io::stateOf( self );
		if ( !state ) return nullptr;
		uf::io::Message message; message.activator = activator; message.caller = self.getUid();
		const auto all = uf::io::targets( *state, target, &self, message );
		return all.empty() ? nullptr : all.front();
	}
	// what its signal links point at
	uf::stl::vector<uf::Entity*> linked( uf::Object& self ) {
		uf::stl::vector<uf::Entity*> out;
		auto* state = uf::io::stateOf( self );
		if ( !state || !self.hasComponent<uf::io::Links>() ) return out;
		const auto relations = self.getComponent<uf::io::Links>().signals;
		for ( const auto& relation : relations ) for ( const auto* link : uf::io::linksOf( self, relation ) )
			for ( auto* e : uf::io::targets( *state, link->target, &self ) ) if ( e && std::find( out.begin(), out.end(), e ) == out.end() ) out.emplace_back( e );
		return out;
	}
	// what it is told to move: as it says who
	void told( uf::Object& self, const uf::io::Message& msg ) {
		const auto& m = this->getComponent<Metadata>();
		const auto destination = msg.parameter.kind == Kind::STRING ? msg.parameter.text : uf::stl::string();
		uf::stl::vector<uf::Entity*> subjects;
		switch ( m.who ) {
			case Who::TOUCHERS: for ( size_t uid : ext::TriggerBehavior::touching( self ) ) if ( auto* e = uf::Entity::find( uid ) ) subjects.emplace_back( e ); break;
			case Who::ACTIVATOR: if ( auto* e = msg.activator ? uf::Entity::find( msg.activator ) : nullptr ) subjects.emplace_back( e ); break;
			case Who::PLAYER: { auto& scene = uf::scene::getCurrentScene(); if ( scene.getPlayer().getUid() != scene.getUid() ) subjects.emplace_back( &scene.getPlayer() ); } break;
			case Who::LINKED: subjects = ::linked( self ); break;
		}
		for ( auto* subject : subjects ) ext::TeleportBehavior::teleport( self, *subject, destination );
	}

	void changed( uf::Entity& entity, const uf::property::Property& ) {}
	static uf::StaticInitialization teleportProperties( []{ uf::property::bind<ext::TeleportBehavior::Metadata>( ::changed ); } );
}

bool ext::TeleportBehavior::teleport( uf::Object& self, uf::Entity& subject, const uf::stl::string& destination ) {
	const auto& m = this->getComponent<Metadata>();
	auto* to = ::found( self, destination.empty() ? m.destination : destination, subject.getUid() );
	if ( !to || to == &subject || !to->hasComponent<pod::Transform<>>() ) return false;
	auto& transform = subject.getComponent<pod::Transform<>>();
	const auto there = uf::transform::flatten( to->getComponent<pod::Transform<>>() );
	const auto here = uf::transform::flatten( transform );
	auto* body = subject.hasComponent<pod::PhysicsBody>() && subject.getComponent<pod::PhysicsBody>().world ? &subject.getComponent<pod::PhysicsBody>() : nullptr;
	const bool player = body && ( body->collider.category & pod::Collider::CATEGORY_PLAYER );
	// kept where it was from its landmark; else at the destination (the player's feet: its origin is its middle), facing as it does
	auto* landmark = m.landmark.empty() ? nullptr : ::found( self, m.landmark, subject.getUid() );
	pod::Vector3f position = there.position;
	pod::Quaternion<> orientation = here.orientation;
	if ( landmark && landmark->hasComponent<pod::Transform<>>() ) position += here.position - uf::transform::flatten( landmark->getComponent<pod::Transform<>>() ).position;
	else {
		if ( player ) position.y += here.position.y - body->bounds.min.y;
		if ( m.orient ) orientation = there.orientation;
	}
	// (in its parent's space: its body takes its entity's new place)
	if ( transform.reference ) {
		const auto parent = uf::transform::flatten( *transform.reference );
		transform.position = uf::transform::applyInverse( parent, position );
		transform.orientation = uf::quaternion::multiply( uf::quaternion::inverse( parent.orientation ), orientation );
	} else {
		transform.position = position;
		transform.orientation = orientation;
	}
	if ( body ) uf::physics::applyVelocity( *body, {} );
	subject.wake();
	return true;
}
void ext::TeleportBehavior::entered( uf::Object& self, size_t uid ) {
	if ( this->getComponent<Metadata>().who != Who::TOUCHERS ) return;
	if ( auto* subject = uf::Entity::find( uid ) ) teleport( self, *subject );
}

void ext::TeleportBehavior::initialize( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	uf::description::load( self, m );
	UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( m );
	auto& links = uf::io::attach( self );
	uf::io::declare( self, uf::io::Input{ "Teleport", Kind::STRING, "what it moves is moved (to here, where a destination is said)", []( uf::Entity& e, const uf::io::Message& msg ) { ::told( e.as<uf::Object>(), msg ); } } );
	// (Dark's: what its links send it)
	if ( !links.signals.empty() ) {
		uf::io::declare( self, uf::io::Input{ "TurnOn", Kind::NONE, "as Teleport", []( uf::Entity& e, const uf::io::Message& msg ) { ::told( e.as<uf::Object>(), msg ); } } );
		uf::io::declare( self, uf::io::Input{ "Toggle", Kind::NONE, "as Teleport", []( uf::Entity& e, const uf::io::Message& msg ) { ::told( e.as<uf::Object>(), msg ); } } );
	}
}
void ext::TeleportBehavior::tick( uf::Object& self ) {}
void ext::TeleportBehavior::render( uf::Object& self ) {}
void ext::TeleportBehavior::destroy( uf::Object& self ) {}
#undef this

const uf::property::Table& ext::TeleportBehavior::Metadata::properties() {
	using Self = ext::TeleportBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "teleport", {
		UF_PROPERTY( destination, "teleport.destination", "target (name, #id, class); none = itself" ),
		UF_PROPERTY( landmark, "teleport.landmark", "landmark: keep offset and facing from it" ),
		UF_PROPERTY( who, "teleport.who", "who: touchers, activator, player, or linked" ).named( { { "touchers", 0 }, { "activator", 1 }, { "player", 2 }, { "linked", 3 } } ),
		UF_PROPERTY( orient, "teleport.orient", "face as the destination (not with a landmark)" ),
	} );
	return table;
}
// what a record keeps: nothing
void ext::TeleportBehavior::Metadata::pack( uf::Object& self, uf::record::Writer& writer ) {}
void ext::TeleportBehavior::Metadata::unpack( uf::Object& self, uf::record::Reader& reader ) {}
