#include "behavior.h"
#include <uf/engine/description/description.h>

#include <uf/engine/io/io.h>
#include <uf/engine/record/record.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/property/entity.h>
#include <uf/utils/singletons/pre_main.h>

#include <algorithm>
#include <tuple>

UF_BEHAVIOR_REGISTER_CPP(ext::CounterBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::CounterBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using Metadata = ext::CounterBehavior::Metadata;
	using Kind = uf::io::Kind;

	bool bounded( const Metadata& m ) { return m.min != 0.0f || m.max != 0.0f; }
	// a bound set, the other moved past it where it was (Source's SetHitMax: a min over it is it)
	void bound( Metadata& m, float value, bool most ) {
		if ( most ) { m.max = value; if ( m.max < m.min ) m.min = m.max; }
		else { m.min = value; if ( m.max < m.min ) m.max = m.min; }
	}

	void changed( uf::Entity& entity, const uf::property::Property& ) {}
	static uf::StaticInitialization counterProperties( []{ uf::property::bind<ext::CounterBehavior::Metadata>( ::changed ); } );
}

// Source's UpdateOutValue: a hit as it gets to a bound (until it has left it), then held to them; OnChangedFrom* as it leaves one
void ext::CounterBehavior::update( uf::Object& self, float value, size_t activator ) {
	auto& m = this->getComponent<Metadata>();
	auto& run = m.run;
	if ( ::bounded( m ) ) {
		if ( value >= m.max ) { if ( !run.hitMax ) { run.hitMax = true; uf::io::fire( self, "OnHitMax", {}, activator ); } }
		else run.hitMax = false;
		if ( value <= m.min ) { if ( !run.hitMin ) { run.hitMin = true; uf::io::fire( self, "OnHitMin", {}, activator ); } }
		else run.hitMin = false;
		value = std::clamp( value, m.min, m.max );
		if ( m.value == m.min && value != m.min ) uf::io::fire( self, "OnChangedFromMin", {}, activator );
		if ( m.value == m.max && value != m.max ) uf::io::fire( self, "OnChangedFromMax", {}, activator );
	}
	m.value = value;
	uf::io::fire( self, "OutValue", uf::io::Parameter::of( m.value ), activator );
}

void ext::CounterBehavior::initialize( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	uf::description::load( self, m );
	UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( m );
	// (its bounds in order, what it starts at within them)
	if ( m.min > m.max ) std::swap( m.min, m.max );
	if ( ::bounded( m ) ) m.value = std::clamp( m.value, m.min, m.max );
	uf::io::attach( self );

	const auto in = [&]( const char* name, Kind kind, const char* description, uf::io::Handler handler ) { uf::io::declare( self, uf::io::Input{ name, kind, description, handler } ); };
	const auto meta = []( uf::Entity& e ) -> Metadata& { return e.getComponent<Metadata>(); };
	// (what changes its value does nothing while it is disabled)
	const auto math = [&]( const char* name, const char* description, float (*op)( float, float ) ) {
		in( name, Kind::FLOAT, description, [=]( uf::Entity& e, const uf::io::Message& msg ) {
			auto& m = meta( e );
			if ( m.enabled ) update( e.as<uf::Object>(), op( m.value, msg.parameter.number ), msg.activator );
		} );
	};
	math( "Add", "its value is more by this", []( float v, float p ) { return v + p; } );
	math( "Subtract", "its value is less by this", []( float v, float p ) { return v - p; } );
	math( "Multiply", "its value is times this", []( float v, float p ) { return v * p; } );
	math( "Divide", "its value is over this (0: as it is)", []( float v, float p ) { return p != 0.0f ? v / p : v; } );
	math( "SetValue", "its value is this", []( float, float p ) { return p; } );
	in( "SetValueNoFire", Kind::FLOAT, "its value is this (held to its bounds), nothing said", [=]( uf::Entity& e, const uf::io::Message& msg ) {
		auto& m = meta( e );
		if ( m.enabled ) m.value = ::bounded( m ) ? std::clamp( msg.parameter.number, m.min, m.max ) : msg.parameter.number;
	} );
	in( "SetHitMax", Kind::FLOAT, "its most is this, and its value is held to it", [=]( uf::Entity& e, const uf::io::Message& msg ) { auto& m = meta( e ); ::bound( m, msg.parameter.number, true ); update( e.as<uf::Object>(), m.value, msg.activator ); } );
	in( "SetHitMin", Kind::FLOAT, "its least is this, and its value is held to it", [=]( uf::Entity& e, const uf::io::Message& msg ) { auto& m = meta( e ); ::bound( m, msg.parameter.number, false ); update( e.as<uf::Object>(), m.value, msg.activator ); } );
	in( "SetMaxValueNoFire", Kind::FLOAT, "its most is this, nothing said", [=]( uf::Entity& e, const uf::io::Message& msg ) { ::bound( meta( e ), msg.parameter.number, true ); } );
	in( "SetMinValueNoFire", Kind::FLOAT, "its least is this, nothing said", [=]( uf::Entity& e, const uf::io::Message& msg ) { ::bound( meta( e ), msg.parameter.number, false ); } );
	in( "GetValue", Kind::NONE, "OnGetValue says its value", [=]( uf::Entity& e, const uf::io::Message& msg ) { uf::io::fire( e, "OnGetValue", uf::io::Parameter::of( meta( e ).value ), msg.activator ); } );
	in( "Enable", Kind::NONE, "its value may change", [=]( uf::Entity& e, const uf::io::Message& ) { meta( e ).enabled = true; } );
	in( "Disable", Kind::NONE, "its value does not change", [=]( uf::Entity& e, const uf::io::Message& ) { meta( e ).enabled = false; } );
	for ( const auto& [ name, kind, description ] : std::initializer_list<std::tuple<const char*, Kind, const char*>>{
		{ "OutValue", Kind::FLOAT, "its value, each time it is changed" }, { "OnGetValue", Kind::FLOAT, "its value, when it is asked" },
		{ "OnHitMin", Kind::NONE, "its value gets to its least" }, { "OnHitMax", Kind::NONE, "its value gets to its most" },
		{ "OnChangedFromMin", Kind::NONE, "its value leaves its least" }, { "OnChangedFromMax", Kind::NONE, "its value leaves its most" },
	} ) uf::io::declare( self, uf::io::Output{ name, kind, description } );
}
void ext::CounterBehavior::tick( uf::Object& self ) {}
void ext::CounterBehavior::render( uf::Object& self ) {}
void ext::CounterBehavior::destroy( uf::Object& self ) {}
#undef this

const uf::property::Table& ext::CounterBehavior::Metadata::properties() {
	using Self = ext::CounterBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "counter", {
		UF_PROPERTY( value, "counter.value", "value (initial and current)" ),
		UF_PROPERTY( min, "counter.min", "minimum; min and max 0 = unbounded" ),
		UF_PROPERTY( max, "counter.max", "maximum; min and max 0 = unbounded" ),
		UF_PROPERTY( enabled, "counter.enabled", "value can change" ),
	} );
	return table;
}
// what a record keeps of it besides its properties (its value, its limits, whether it counts): whether it is at its limits
void ext::CounterBehavior::Metadata::pack( uf::Object& self, uf::record::Writer& writer ) {
	if ( !run.hitMin && !run.hitMax ) return;
	writer.u8( 2 );
	writer.u8( ( run.hitMin ? 1 : 0 ) | ( run.hitMax ? 2 : 0 ) );
}
void ext::CounterBehavior::Metadata::unpack( uf::Object& self, uf::record::Reader& reader ) {
	const uint8_t version = reader.u8();
	if ( version == 2 ) {
		const uint8_t flags = reader.u8();
		if ( reader.ok() ) { run.hitMin = flags & 1; run.hitMax = flags & 2; }
		return;
	}
	if ( version != 1 ) return; // (an older record's: its properties too)
	const uint8_t flags = reader.u8();
	const float at = reader.f32(), least = reader.f32(), most = reader.f32();
	if ( !reader.ok() ) return;
	enabled = flags & 1;
	run.hitMin = flags & 2;
	run.hitMax = flags & 4;
	value = at; min = least; max = most;
}
