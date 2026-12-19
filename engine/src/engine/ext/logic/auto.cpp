#include "behavior.h"
#include <uf/engine/description/description.h>

#include <uf/engine/io/io.h>
#include <uf/engine/record/record.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/property/entity.h>
#include <uf/utils/singletons/pre_main.h>

UF_BEHAVIOR_REGISTER_CPP(ext::AutoBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::AutoBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using Metadata = ext::AutoBehavior::Metadata;
	using Kind = uf::io::Kind;

	// its scene has started: how it was made, then OnMapSpawn (and gone, where it goes: after what it fired, which is sent in turn)
	void start( uf::Entity& e ) {
		auto& m = e.getComponent<Metadata>();
		if ( m.run.fired ) return;
		m.run.fired = true;
		uf::io::fire( e, m.run.restored ? "OnLoadGame" : "OnNewGame" );
		uf::io::fire( e, "OnMapSpawn" );
		if ( !m.remove ) return;
		uf::io::Message kill;
		kill.input = "Kill";
		kill.caller = e.getUid();
		uf::io::input( e, kill );
	}

	void changed( uf::Entity& entity, const uf::property::Property& ) {}
	static uf::StaticInitialization autoProperties( []{ uf::property::bind<ext::AutoBehavior::Metadata>( ::changed ); } );
}

void ext::AutoBehavior::initialize( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	uf::description::load( self, m );
	UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( m );
	uf::io::attach( self );
	for ( const auto& [ name, description ] : std::initializer_list<std::pair<const char*, const char*>>{
		{ "OnMapSpawn", "its scene has started" }, { "OnNewGame", "its scene has started, it made afresh" }, { "OnLoadGame", "its scene has started, it made from a record" },
	} ) uf::io::declare( self, uf::io::Output{ name, Kind::NONE, description } );
	if ( !m.run.fired ) uf::io::atStart( self, ::start );
}
void ext::AutoBehavior::tick( uf::Object& self ) {}
void ext::AutoBehavior::render( uf::Object& self ) {}
void ext::AutoBehavior::destroy( uf::Object& self ) {}
#undef this

const uf::property::Table& ext::AutoBehavior::Metadata::properties() {
	using Self = ext::AutoBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "auto", {
		UF_PROPERTY( remove, "auto.remove", "remove after firing" ),
		UF_PROPERTY( globalState, "auto.globalState", "required global state (unused)" ),
	} );
	return table;
}
// what a record keeps: that it has fired (it is not fired again: a map starts once)
void ext::AutoBehavior::Metadata::pack( uf::Object& self, uf::record::Writer& writer ) {
	if ( !run.fired ) return;
	writer.u8( 1 );
}
void ext::AutoBehavior::Metadata::unpack( uf::Object& self, uf::record::Reader& reader ) {
	const uint8_t said = reader.u8();
	if ( !reader.ok() ) return;
	run.restored = true;
	if ( said == 1 ) run.fired = true;
}
