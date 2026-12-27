#include "behavior.h"
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/save/save.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/init/init.h>
#include <limen/utils/time/time.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::LevelChangeBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::LevelChangeBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using Kind = limen::io::Kind;
	static limen::init::Registration levelChangeProperties( []{ limen::property::bind<limen::LevelChangeBehavior::State>(); } );
}

bool limen::LevelChangeBehavior::change( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	if ( m.run.gone || m.map.empty() ) return false;
	const auto why = limen::save::travel( m.map, m.landmark, m.landmarkKind );
	if ( !why.empty() ) { LIMEN_MSG_WARNING( "level change {}: {}", self.name(), why ); return false; }
	m.run.gone = true;
	limen::io::fire( self, "OnChangeLevel", {}, self.uid() );
	return true;
}
void limen::LevelChangeBehavior::entered( limen::Object& self, size_t uid ) {
	auto& m = this->getComponent<State>();
	if ( !m.touch || limen::scene::scenes.empty() || limen::scene::current().getPlayer().uid() != uid ) return;
	// put inside it by the level change it came by (Source's maps have the way back where one arrives): not taken until it has left
	const double arrived = limen::save::arrived();
	if ( arrived >= 0.0 && limen::time::simulation::current - arrived < 1.0 ) { m.run.waiting = true; return; }
	if ( m.run.waiting ) return;
	change( self );
}
void limen::LevelChangeBehavior::left( limen::Object& self, size_t uid ) {
	if ( !limen::scene::scenes.empty() && limen::scene::current().getPlayer().uid() == uid ) this->getComponent<State>().run.waiting = false;
}
void limen::LevelChangeBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	limen::io::declare( self, limen::io::Input{ "ChangeLevel", Kind::NONE, "to its map, now", []( limen::Entity& e, const limen::io::Message& ) { change( e.as<limen::Object>() ); } } );
	limen::io::declare( self, limen::io::Output{ "OnChangeLevel", Kind::NONE, "it went" } );
}
void limen::LevelChangeBehavior::tick( limen::Object& self ) {}
void limen::LevelChangeBehavior::render( limen::Object& self ) {}
void limen::LevelChangeBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::LevelChangeBehavior::State::properties() {
	using Self = limen::LevelChangeBehavior::State;
	static const auto table = limen::property::table<Self>( "levelChange", {
		LIMEN_PROPERTY( map, "levelChange.map", "the map it goes to (a name alone: beside the one loaded)" ),
		LIMEN_PROPERTY( landmark, "levelChange.landmark", "the player is put by this in the new map as it was by this one's" ),
		LIMEN_PROPERTY( landmarkKind, "levelChange.landmarkKind", "of those named as its landmark, the one of this class (Source's info_landmark: its trigger_transition takes the name too); none: the first" ),
		LIMEN_PROPERTY( touch, "levelChange.touch", "the player coming into its trigger takes it" ),
	} );
	return table;
}
void limen::LevelChangeBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::LevelChangeBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
