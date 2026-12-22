#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/singletons/pre_main.h>

#include <algorithm>
#include <tuple>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::CounterBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::CounterBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::CounterBehavior::State;
	using Kind = limen::io::Kind;

	bool bounded( const State& m ) { return m.min != 0.0f || m.max != 0.0f; }
	// Source's SetHitMax: setting one bound past the other moves the other with it
	void bound( State& m, float value, bool most ) {
		if ( most ) { m.max = value; if ( m.max < m.min ) m.min = m.max; }
		else { m.min = value; if ( m.max < m.min ) m.max = m.min; }
	}

	void changed( limen::Entity& entity, const limen::property::Property& ) {}
	static limen::StaticInitialization counterProperties( []{ limen::property::bind<limen::CounterBehavior::State>( ::changed ); } );
}

// Source's UpdateOutValue: a hit fires once on reaching a bound until it leaves; OnChangedFrom* on leaving one
void limen::CounterBehavior::update( limen::Object& self, float value, size_t activator ) {
	auto& m = this->getComponent<State>();
	auto& run = m.run;
	if ( ::bounded( m ) ) {
		if ( value >= m.max ) { if ( !run.hitMax ) { run.hitMax = true; limen::io::fire( self, "OnHitMax", {}, activator ); } }
		else run.hitMax = false;
		if ( value <= m.min ) { if ( !run.hitMin ) { run.hitMin = true; limen::io::fire( self, "OnHitMin", {}, activator ); } }
		else run.hitMin = false;
		value = std::clamp( value, m.min, m.max );
		if ( m.value == m.min && value != m.min ) limen::io::fire( self, "OnChangedFromMin", {}, activator );
		if ( m.value == m.max && value != m.max ) limen::io::fire( self, "OnChangedFromMax", {}, activator );
	}
	m.value = value;
	limen::io::fire( self, "OutValue", limen::io::Parameter::of( m.value ), activator );
}

void limen::CounterBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	if ( m.min > m.max ) std::swap( m.min, m.max );
	if ( ::bounded( m ) ) m.value = std::clamp( m.value, m.min, m.max );
	limen::io::attach( self );

	const auto in = [&]( const char* name, Kind kind, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, kind, description, handler } ); };
	const auto meta = []( limen::Entity& e ) -> State& { return e.getComponent<State>(); };
	// value changes do nothing while disabled
	const auto math = [&]( const char* name, const char* description, float (*op)( float, float ) ) {
		in( name, Kind::FLOAT, description, [=]( limen::Entity& e, const limen::io::Message& msg ) {
			auto& m = meta( e );
			if ( m.enabled ) update( e.as<limen::Object>(), op( m.value, msg.parameter.number ), msg.activator );
		} );
	};
	math( "Add", "its value is more by this", []( float v, float p ) { return v + p; } );
	math( "Subtract", "its value is less by this", []( float v, float p ) { return v - p; } );
	math( "Multiply", "its value is times this", []( float v, float p ) { return v * p; } );
	math( "Divide", "its value is over this (0: as it is)", []( float v, float p ) { return p != 0.0f ? v / p : v; } );
	math( "SetValue", "its value is this", []( float, float p ) { return p; } );
	in( "SetValueNoFire", Kind::FLOAT, "its value is this (held to its bounds), nothing said", [=]( limen::Entity& e, const limen::io::Message& msg ) {
		auto& m = meta( e );
		if ( m.enabled ) m.value = ::bounded( m ) ? std::clamp( msg.parameter.number, m.min, m.max ) : msg.parameter.number;
	} );
	in( "SetHitMax", Kind::FLOAT, "its most is this, and its value is held to it", [=]( limen::Entity& e, const limen::io::Message& msg ) { auto& m = meta( e ); ::bound( m, msg.parameter.number, true ); update( e.as<limen::Object>(), m.value, msg.activator ); } );
	in( "SetHitMin", Kind::FLOAT, "its least is this, and its value is held to it", [=]( limen::Entity& e, const limen::io::Message& msg ) { auto& m = meta( e ); ::bound( m, msg.parameter.number, false ); update( e.as<limen::Object>(), m.value, msg.activator ); } );
	in( "SetMaxValueNoFire", Kind::FLOAT, "its most is this, nothing said", [=]( limen::Entity& e, const limen::io::Message& msg ) { ::bound( meta( e ), msg.parameter.number, true ); } );
	in( "SetMinValueNoFire", Kind::FLOAT, "its least is this, nothing said", [=]( limen::Entity& e, const limen::io::Message& msg ) { ::bound( meta( e ), msg.parameter.number, false ); } );
	in( "GetValue", Kind::NONE, "OnGetValue says its value", [=]( limen::Entity& e, const limen::io::Message& msg ) { limen::io::fire( e, "OnGetValue", limen::io::Parameter::of( meta( e ).value ), msg.activator ); } );
	in( "Enable", Kind::NONE, "its value may change", [=]( limen::Entity& e, const limen::io::Message& ) { meta( e ).enabled = true; } );
	in( "Disable", Kind::NONE, "its value does not change", [=]( limen::Entity& e, const limen::io::Message& ) { meta( e ).enabled = false; } );
	for ( const auto& [ name, kind, description ] : std::initializer_list<std::tuple<const char*, Kind, const char*>>{
		{ "OutValue", Kind::FLOAT, "its value, each time it is changed" }, { "OnGetValue", Kind::FLOAT, "its value, when it is asked" },
		{ "OnHitMin", Kind::NONE, "its value gets to its least" }, { "OnHitMax", Kind::NONE, "its value gets to its most" },
		{ "OnChangedFromMin", Kind::NONE, "its value leaves its least" }, { "OnChangedFromMax", Kind::NONE, "its value leaves its most" },
	} ) limen::io::declare( self, limen::io::Output{ name, kind, description } );
}
void limen::CounterBehavior::tick( limen::Object& self ) {}
void limen::CounterBehavior::render( limen::Object& self ) {}
void limen::CounterBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::CounterBehavior::State::properties() {
	using Self = limen::CounterBehavior::State;
	static const auto table = limen::property::table<Self>( "counter", {
		LIMEN_PROPERTY( value, "counter.value", "value (initial and current)" ),
		LIMEN_PROPERTY( min, "counter.min", "minimum; min and max 0 = unbounded" ),
		LIMEN_PROPERTY( max, "counter.max", "maximum; min and max 0 = unbounded" ),
		LIMEN_PROPERTY( enabled, "counter.enabled", "value can change" ),
	} );
	return table;
}
// runtime state: whether it is at its bounds
void limen::CounterBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	if ( !run.hitMin && !run.hitMax ) return;
	writer.u8( 2 );
	writer.u8( ( run.hitMin ? 1 : 0 ) | ( run.hitMax ? 2 : 0 ) );
}
void limen::CounterBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	const uint8_t version = reader.u8();
	if ( version == 2 ) {
		const uint8_t flags = reader.u8();
		if ( reader.ok() ) { run.hitMin = flags & 1; run.hitMax = flags & 2; }
		return;
	}
	if ( version != 1 ) return; // 1 also held its properties
	const uint8_t flags = reader.u8();
	const float at = reader.f32(), least = reader.f32(), most = reader.f32();
	if ( !reader.ok() ) return;
	enabled = flags & 1;
	run.hitMin = flags & 2;
	run.hitMax = flags & 4;
	value = at; min = least; max = most;
}
