#include <limen/engine/npc/behavior.h>
#include <limen/engine/description/description.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/init/init.h>

#include <algorithm>

namespace limen { namespace npc { limen::stl::vector<limen::Object*>& actorList(); } }

LIMEN_BEHAVIOR_REGISTER_CPP(limen::ActorBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::ActorBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	static limen::init::Registration actorProperties( []{ limen::property::bind<limen::ActorBehavior::State>(); } );
}

void limen::ActorBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	auto& list = limen::npc::actorList();
	if ( std::find( list.begin(), list.end(), &self ) == list.end() ) list.emplace_back( &self );
}
void limen::ActorBehavior::tick( limen::Object& self ) {}
void limen::ActorBehavior::render( limen::Object& self ) {}
void limen::ActorBehavior::destroy( limen::Object& self ) {
	auto& list = limen::npc::actorList();
	list.erase( std::remove( list.begin(), list.end(), &self ), list.end() );
}
#undef this

const limen::property::Table& limen::ActorBehavior::State::properties() {
	using Self = limen::ActorBehavior::State;
	static const auto table = limen::property::table<Self>( "actor", {
		LIMEN_PROPERTY( faction, "actor.faction", "what it is to NPCs: how they regard it (limen::npc::relate), and it them" ),
		LIMEN_PROPERTY( kind, "actor.class", "its game's class (Source's classname): what a relationship may name it by" ),
		LIMEN_PROPERTY( eye, "actor.eye", "where it is seen at, over its place in its own space, metres (one with a camera: its camera's)" ),
		LIMEN_PROPERTY( hidden, "actor.hidden", "NPCs do not notice it (Source's notarget)" ),
	} );
	return table;
}
