#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/engine/save/save.h>
#include <limen/utils/init/init.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::AutoBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::AutoBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::AutoBehavior::State;
	using Kind = limen::io::Kind;

	// removal is queued after its fires, which are delivered in order
	void start( limen::Entity& e ) {
		auto& m = e.getComponent<State>();
		if ( m.run.fired ) return;
		m.run.fired = true;
		limen::io::fire( e, m.run.restored ? "OnLoadGame" : limen::save::travelled( e.getRootParent<limen::Entity>().uid() ) ? "OnMapTransition" : "OnNewGame" );
		limen::io::fire( e, "OnMapSpawn" );
		if ( !m.remove ) return;
		limen::io::Message kill;
		kill.input = "Kill";
		kill.caller = e.uid();
		limen::io::input( e, kill );
	}

	void changed( limen::Entity& entity, const limen::property::Property& ) {}
	static limen::init::Registration autoProperties( []{ limen::property::bind<limen::AutoBehavior::State>( ::changed ); } );
}

void limen::AutoBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	for ( const auto& [ name, description ] : std::initializer_list<std::pair<const char*, const char*>>{
		{ "OnMapSpawn", "its scene has started" }, { "OnNewGame", "its scene has started, it made afresh" }, { "OnLoadGame", "its scene has started, it made from a record" },
		{ "OnMapTransition", "its scene has started, a level change brought it in (not OnNewGame then)" },
	} ) limen::io::declare( self, limen::io::Output{ name, Kind::NONE, description } );
	if ( !m.run.fired ) limen::io::atStart( self, ::start );
}
void limen::AutoBehavior::tick( limen::Object& self ) {}
void limen::AutoBehavior::render( limen::Object& self ) {}
void limen::AutoBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::AutoBehavior::State::properties() {
	using Self = limen::AutoBehavior::State;
	static const auto table = limen::property::table<Self>( "auto", {
		LIMEN_PROPERTY( remove, "auto.remove", "remove after firing" ),
		LIMEN_PROPERTY( globalState, "auto.globalState", "required global state (unused)" ),
	} );
	return table;
}
// recorded once fired: a map starts once
void limen::AutoBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	if ( !run.fired ) return;
	writer.u8( 1 );
}
void limen::AutoBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	const uint8_t fired = reader.u8();
	if ( !reader.ok() ) return;
	run.restored = true;
	if ( fired == 1 ) run.fired = true;
}
