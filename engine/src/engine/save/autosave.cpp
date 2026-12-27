#include "autosave.h"
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/save/save.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/init/init.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::AutosaveBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::AutosaveBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using Kind = limen::io::Kind;
	static limen::init::Registration autosaveProperties( []{ limen::property::bind<limen::AutosaveBehavior::State>(); } );
	void save( limen::Entity& e ) {
		const auto report = limen::save::write( e.getComponent<limen::AutosaveBehavior::State>().name );
		if ( !report.why.empty() ) LIMEN_MSG_WARNING( "autosave {}: {}", e.name(), report.why );
	}
}

void limen::AutosaveBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	limen::io::declare( self, limen::io::Input{ "Save", Kind::NONE, "the game saved now", []( limen::Entity& e, const limen::io::Message& ) { ::save( e ); } } );
	// (after its parameter's seconds, as a wait sent to itself)
	limen::io::declare( self, limen::io::Input{ "SaveDangerous", Kind::FLOAT, "the game saved after this many seconds", []( limen::Entity& e, const limen::io::Message& msg ) {
		limen::io::Message later; later.input = "Save"; later.caller = e.uid();
		limen::io::input( e, later, std::max( 0.0f, msg.parameter.number ) );
	} } );
}
void limen::AutosaveBehavior::tick( limen::Object& self ) {}
void limen::AutosaveBehavior::render( limen::Object& self ) {}
void limen::AutosaveBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::AutosaveBehavior::State::properties() {
	using Self = limen::AutosaveBehavior::State;
	static const auto table = limen::property::table<Self>( "autosave", {
		LIMEN_PROPERTY( name, "autosave.name", "the save's name (each the last of it)" ),
	} );
	return table;
}
void limen::AutosaveBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::AutosaveBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
