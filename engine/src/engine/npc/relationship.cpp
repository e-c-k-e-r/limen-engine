#include <limen/engine/npc/behavior.h>
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/init/init.h>

#include <algorithm>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::RelationshipBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::RelationshipBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::RelationshipBehavior::State;
	static limen::init::Registration relationshipProperties( []{ limen::property::bind<limen::RelationshipBehavior::State>(); } );
	bool isPlayer( limen::Object& e ) { return !limen::scene::scenes.empty() && (limen::Entity*) &limen::scene::current().getPlayer() == (limen::Entity*) &e; }
	// its word on `who` set in an NPC, what it said before kept (once) to put back
	void tell( limen::Object& self, State& m, limen::Object& npc, const limen::stl::string& who ) {
		auto& relations = npc.getComponent<limen::NpcBehavior::State>().relations;
		auto found = std::find_if( relations.begin(), relations.end(), [&]( const auto& r ) { return r.who == who; } );
		const bool kept = std::any_of( m.run.said.begin(), m.run.said.end(), [&]( const auto& s ) { return s.uid == npc.uid() && s.who == who; } );
		if ( !kept ) m.run.said.emplace_back( State::Said{ npc.uid(), who, found != relations.end(), found != relations.end() ? *found : limen::NpcBehavior::Regard{} } );
		limen::NpcBehavior::Regard regard; regard.who = who; regard.disposition = m.disposition; regard.priority = m.priority;
		if ( found != relations.end() ) *found = regard; else relations.emplace_back( regard );
		npc.wake();
	}
}

bool limen::RelationshipBehavior::names( limen::Object& actor, const limen::stl::string& name ) {
	if ( name.empty() ) return false;
	if ( name == "!player" || name == "player" ) if ( ::isPlayer( actor ) ) return true;
	if ( actor.name() == name || ( limen::io::attached( actor ) && limen::io::idOf( actor ) == name ) ) return true;
	if ( !actor.hasComponent<limen::ActorBehavior::State>() ) return false;
	const auto& a = actor.getComponent<limen::ActorBehavior::State>();
	return ( !a.kind.empty() && a.kind == name ) || ( !a.faction.empty() && a.faction == name );
}
bool limen::RelationshipBehavior::apply( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	const auto at = limen::transform::flatten( self.getComponent<pod::Transform<>>() ).position;
	const auto within = [&]( limen::Object& e ) { return m.radius <= 0.0f || limen::vector::norm( limen::transform::flatten( e.getComponent<pod::Transform<>>() ).position - at ) <= m.radius; };
	bool told = false;
	for ( auto* actor : limen::npc::actors() ) {
		if ( !actor || !actor->hasComponent<limen::NpcBehavior::State>() ) continue;
		if ( names( *actor, m.subject ) && within( *actor ) ) { ::tell( self, m, *actor, m.target ); told = true; }
		if ( m.reciprocal && names( *actor, m.target ) ) { ::tell( self, m, *actor, m.subject ); told = true; }
	}
	return told;
}
void limen::RelationshipBehavior::revert( limen::Object& self, bool toDefault ) {
	auto& m = this->getComponent<State>();
	for ( const auto& said : m.run.said ) {
		auto* e = limen::Entity::find( said.uid );
		if ( !e || !e->hasComponent<limen::NpcBehavior::State>() ) continue;
		auto& relations = e->getComponent<limen::NpcBehavior::State>().relations;
		auto found = std::find_if( relations.begin(), relations.end(), [&]( const auto& r ) { return r.who == said.who; } );
		if ( found == relations.end() ) continue;
		if ( !toDefault && said.had ) *found = said.was;
		else relations.erase( found );
		e->wake();
	}
	m.run.said.clear();
}

void limen::RelationshipBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	limen::io::attach( self );
	using Kind = limen::io::Kind;
	const auto in = [&]( const char* name, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, Kind::NONE, description, handler } ); };
	in( "ApplyRelationship", "its subjects regard its targets so", []( limen::Entity& e, const limen::io::Message& ) { limen::RelationshipBehavior::apply( e.as<limen::Object>() ); } );
	in( "RevertRelationship", "what they said before, back", []( limen::Entity& e, const limen::io::Message& ) { limen::RelationshipBehavior::revert( e.as<limen::Object>(), false ); } );
	in( "RevertToDefaultRelationship", "its word taken away", []( limen::Entity& e, const limen::io::Message& ) { limen::RelationshipBehavior::revert( e.as<limen::Object>(), true ); } );
	// active from the start: told once the scene's actors are in (on the I/O clock, a moment on)
	if ( m.active ) { limen::io::Message message; message.input = "ApplyRelationship"; limen::io::input( self, message, 0.2f ); }
}
void limen::RelationshipBehavior::tick( limen::Object& self ) {}
void limen::RelationshipBehavior::render( limen::Object& self ) {}
void limen::RelationshipBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::RelationshipBehavior::State::properties() {
	using Self = limen::RelationshipBehavior::State;
	static const auto table = limen::property::table<Self>( "relationship", {
		LIMEN_PROPERTY( subject, "relationship.subject", "who regards: a name, a class, a faction, !player" ),
		LIMEN_PROPERTY( target, "relationship.target", "whom they regard so" ),
		LIMEN_PROPERTY( disposition, "relationship.disposition", "hate, fear, like or neutral" ),
		LIMEN_PROPERTY( priority, "relationship.priority", "how much they care, over others they regard so" ),
		LIMEN_PROPERTY( radius, "relationship.radius", "metres from it its subjects are within; 0 any" ).min( 0 ),
		LIMEN_PROPERTY( active, "relationship.active", "applied as it starts" ),
		LIMEN_PROPERTY( reciprocal, "relationship.reciprocal", "its targets regard its subjects so too" ),
	} );
	return table;
}
