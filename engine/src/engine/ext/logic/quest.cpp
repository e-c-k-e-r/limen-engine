#include "behavior.h"
#include <uf/engine/description/description.h>

#include <uf/engine/io/io.h>
#include <uf/engine/record/record.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/property/entity.h>
#include <uf/utils/singletons/pre_main.h>

UF_BEHAVIOR_REGISTER_CPP(ext::QuestBitBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::QuestBitBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using Metadata = ext::QuestBitBehavior::Metadata;
	using Kind = uf::io::Kind;

	void set( uf::Entity& e, int32_t value ) {
		const auto& m = e.getComponent<Metadata>();
		auto* state = uf::io::stateOf( e );
		if ( state && !m.name.empty() ) uf::io::quest( *state, m.name, value );
	}

	void changed( uf::Entity& entity, const uf::property::Property& ) {}
	static uf::StaticInitialization questProperties( []{ uf::property::bind<ext::QuestBitBehavior::Metadata>( ::changed ); } );
}

void ext::QuestBitBehavior::initialize( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	uf::description::load( self, m );
	UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( m );
	uf::io::attach( self );

	const auto in = [&]( const char* name, Kind kind, const char* description, uf::io::Handler handler ) { uf::io::declare( self, uf::io::Input{ name, kind, description, handler } ); };
	in( "TurnOn", Kind::NONE, "its bit is set to its value", []( uf::Entity& e, const uf::io::Message& ) { ::set( e, e.getComponent<Metadata>().value ); } );
	in( "TurnOff", Kind::NONE, "its bit is cleared", []( uf::Entity& e, const uf::io::Message& ) { ::set( e, 0 ); } );
	in( "SetValue", Kind::INT, "its bit is set to this (0 clears it)", []( uf::Entity& e, const uf::io::Message& msg ) { ::set( e, msg.parameter.integer ); } );
	in( "Use", Kind::NONE, "a use: its bit is set to its value, where a use does", []( uf::Entity& e, const uf::io::Message& ) { const auto& m = e.getComponent<Metadata>(); if ( m.use ) ::set( e, m.value ); } );
}
void ext::QuestBitBehavior::tick( uf::Object& self ) {}
void ext::QuestBitBehavior::render( uf::Object& self ) {}
void ext::QuestBitBehavior::destroy( uf::Object& self ) {}
#undef this

const uf::property::Table& ext::QuestBitBehavior::Metadata::properties() {
	using Self = ext::QuestBitBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "quest", {
		UF_PROPERTY( name, "quest.name", "quest bit name" ),
		UF_PROPERTY( value, "quest.value", "value TurnOn sets" ),
		UF_PROPERTY( use, "quest.use", "use sets it" ),
	} );
	return table;
}
// what a record keeps: nothing (the bit is its scene's)
void ext::QuestBitBehavior::Metadata::pack( uf::Object& self, uf::record::Writer& writer ) {}
void ext::QuestBitBehavior::Metadata::unpack( uf::Object& self, uf::record::Reader& reader ) {}
