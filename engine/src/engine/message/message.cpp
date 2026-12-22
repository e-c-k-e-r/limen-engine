#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/singletons/pre_main.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::TextMessageBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::TextMessageBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::TextMessageBehavior::State;
	using Kind = limen::io::Kind;

	void changed( limen::Entity& entity, const limen::property::Property& ) {}
	static limen::StaticInitialization textMessageProperties( []{ limen::property::bind<limen::TextMessageBehavior::State>( ::changed ); } );
}

void limen::TextMessageBehavior::show( limen::Object& self, size_t activator ) {
	const auto& m = this->getComponent<State>();
	limen::io::fire( self, "OnShowMessage", limen::io::Parameter( m.text ), activator );
}

void limen::TextMessageBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	auto& links = limen::io::attach( self );

	const auto in = [&]( const char* name, Kind kind, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, kind, description, handler } ); };
	const auto by = []( const limen::io::Message& msg ) { return msg.activator ? msg.activator : msg.caller; };
	in( "Display", Kind::NONE, "it is shown", [=]( limen::Entity& e, const limen::io::Message& msg ) { show( e.as<limen::Object>(), by( msg ) ); } );
	// Dark's frob; otherwise a use is the entity's OnUse
	if ( m.use ) in( "Use", Kind::NONE, "a use: it is shown", [=]( limen::Entity& e, const limen::io::Message& msg ) { show( e.as<limen::Object>(), by( msg ) ); } );
	// Dark's link signals
	if ( !links.signals.empty() ) in( "TurnOn", Kind::NONE, "as Display", [=]( limen::Entity& e, const limen::io::Message& msg ) { show( e.as<limen::Object>(), by( msg ) ); } );
	limen::io::declare( self, limen::io::Output{ "OnShowMessage", Kind::STRING, "it is shown: its text" } );
}
void limen::TextMessageBehavior::tick( limen::Object& self ) {}
void limen::TextMessageBehavior::render( limen::Object& self ) {}
void limen::TextMessageBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::TextMessageBehavior::State::properties() {
	using Self = limen::TextMessageBehavior::State;
	static const auto table = limen::property::table<Self>( "textMessage", {
		LIMEN_PROPERTY( text, "textMessage.text", "text" ),
		LIMEN_PROPERTY( time, "textMessage.time", "display time, seconds" ).min( 0 ),
		LIMEN_PROPERTY( colour, "textMessage.colour", "colour" ),
		LIMEN_PROPERTY( use, "textMessage.use", "use shows it" ),
	} );
	return table;
}
// a record keeps nothing: no runtime state
void limen::TextMessageBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::TextMessageBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
