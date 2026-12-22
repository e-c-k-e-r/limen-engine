#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/singletons/pre_main.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::QuestBitBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::QuestBitBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::QuestBitBehavior::State;
	using Kind = limen::io::Kind;

	void set( limen::Entity& e, int32_t value ) {
		const auto& m = e.getComponent<State>();
		auto* state = limen::io::stateOf( e );
		if ( state && !m.name.empty() ) limen::io::quest( *state, m.name, value );
	}

	void changed( limen::Entity& entity, const limen::property::Property& ) {}
	static limen::StaticInitialization questProperties( []{ limen::property::bind<limen::QuestBitBehavior::State>( ::changed ); } );
}

void limen::QuestBitBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );

	const auto in = [&]( const char* name, Kind kind, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, kind, description, handler } ); };
	in( "TurnOn", Kind::NONE, "its bit is set to its value", []( limen::Entity& e, const limen::io::Message& ) { ::set( e, e.getComponent<State>().value ); } );
	in( "TurnOff", Kind::NONE, "its bit is cleared", []( limen::Entity& e, const limen::io::Message& ) { ::set( e, 0 ); } );
	in( "SetValue", Kind::INT, "its bit is set to this (0 clears it)", []( limen::Entity& e, const limen::io::Message& msg ) { ::set( e, msg.parameter.integer ); } );
	in( "Use", Kind::NONE, "a use: its bit is set to its value, where a use does", []( limen::Entity& e, const limen::io::Message& ) { const auto& m = e.getComponent<State>(); if ( m.use ) ::set( e, m.value ); } );
}
void limen::QuestBitBehavior::tick( limen::Object& self ) {}
void limen::QuestBitBehavior::render( limen::Object& self ) {}
void limen::QuestBitBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::QuestBitBehavior::State::properties() {
	using Self = limen::QuestBitBehavior::State;
	static const auto table = limen::property::table<Self>( "quest", {
		LIMEN_PROPERTY( name, "quest.name", "quest bit name" ),
		LIMEN_PROPERTY( value, "quest.value", "value TurnOn sets" ),
		LIMEN_PROPERTY( use, "quest.use", "use sets it" ),
	} );
	return table;
}
// nothing recorded: the bit is the scene's
void limen::QuestBitBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::QuestBitBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
