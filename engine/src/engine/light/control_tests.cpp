// switched and patterned lights on a test clock (`test LightControl`): letter levels, on and off, a fade, a power edit under a pattern,
// a Dark host's lights and its use, records
#include "control.h"
#include <limen/engine/description/description.h>
#include <limen/engine/light/behavior.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/engine/record/entity.h>
#include <limen/ext/json/json.h>
#include <limen/utils/tests/tests.h>
#include <limen/utils/io/fmt.h>

#include <memory>

namespace {
	ext::json::Value json( const limen::stl::string& text ) { ext::json::Value v; ext::json::decode( v, text ); return v; }

	struct Bench {
		size_t key;
		double clock = 100.0;
		limen::io::State* state;
		limen::stl::vector<std::unique_ptr<limen::Object>> entities;
		limen::stl::vector<limen::stl::string> log;

		explicit Bench( size_t key ) : key( key ), state( limen::io::stateOf( key ) ) {
			state->clock = &clock;
			auto& sink = make( "sink", R"({ "io": { "name": "sink" } })", false );
			for ( const char* message : { "TurnOn", "TurnOff" } ) limen::io::declare( sink, limen::io::Input{ message, limen::io::Kind::NONE, "", [this, message]( limen::Entity&, const limen::io::Message& ) { log.emplace_back( message ); } } );
		}
		~Bench() { for ( auto& e : entities ) { while ( !e->getChildren().empty() ) e->removeChild( *e->getChildren().front() ); limen::io::detach( *e ); } entities.clear(); limen::io::forget( key ); }
		limen::Object& make( const char* name, const limen::stl::string& description, bool controls = true, float power = 5.0f ) {
			auto& e = *entities.emplace_back( std::make_unique<limen::Object>() );
			e.setUid();
			e.setName( name );
			auto descriptionJson = json( description );
			if ( power > 0.0f ) descriptionJson["light"]["power"] = power; // in its description: a record keeps only what differs
			limen::description::describe( e, descriptionJson );
			e.getComponent<limen::io::Links>().scope = limen::io::scopeOf( "test://light" );
			limen::io::attach( e, key );
			if ( power > 0.0f ) e.getComponent<limen::LightBehavior::State>().power = power;
			if ( controls ) { limen::instantiator::attach( "LightControlBehavior", e ); limen::LightControlBehavior::initialize( e ); }
			return e;
		}
		void send( limen::Object& e, const char* input, const limen::io::Parameter& parameter = {}, size_t activator = 0 ) {
			limen::io::Message m; m.input = input; m.parameter = parameter; m.activator = activator;
			limen::io::input( e, m );
			limen::io::tick( *state );
		}
		// moves the clock to a time and returns its light's level then
		float at( limen::Object& e, double time ) { clock = time; limen::io::tick( *state ); limen::LightControlBehavior::advance( e, clock ); return level( e ); }
		static float level( limen::Object& e ) { return e.getComponent<limen::LightBehavior::State>().level; }
	};
	constexpr float Z = 25.0f / 12.0f;
}

// a letter per tenth of a second, 'a' dark, 'm' as authored, 'z' 2.5x, looping; steady: asleep until an input, else until its next letter
TEST(LightControl_APatternIsALetterATenthOfASecond, {
	EXPECT_NEAR( limen::LightControlBehavior::levelOf( "m", 3.0 ), 1.0f, 1.0e-6f );
	EXPECT_NEAR( limen::LightControlBehavior::levelOf( "az", 100.0 ), 0.0f, 1.0e-6f );
	EXPECT_NEAR( limen::LightControlBehavior::levelOf( "az", 100.15 ), Z, 1.0e-6f );
	EXPECT_NEAR( limen::LightControlBehavior::levelOf( "az", 100.2 ), 0.0f, 1.0e-6f );
	Bench b( 0x4C430001 );
	auto& l = b.make( "l", R"({ "lightControl": { "pattern": "AZ" } })" ); // any case
	EXPECT_NEAR( b.at( l, 100.0 ), 0.0f, 1.0e-6f );
	EXPECT_NEAR( b.at( l, 100.1 ), Z, 1.0e-6f );
	double next = 0.0;
	limen::LightControlBehavior::level( l, 100.12, &next );
	EXPECT_NEAR( next, 100.2, 1.0e-6 );
	auto& steady = b.make( "steady", R"({ "lightControl": {} })" );
	EXPECT_NEAR( b.at( steady, 101.0 ), 1.0f, 1.0e-6f );
	limen::LightControlBehavior::level( steady, 101.0, &next );
	EXPECT_LT( next, 0.0 );
	EXPECT_NEAR( steady.getComponent<limen::LightBehavior::State>().power, 5.0f, 0.0f ); // power is never written
})

// off is dark, on is its pattern again; SetPattern lights it; one dark at first is
TEST(LightControl_OffIsDarkAndSetPatternLightsIt, {
	Bench b( 0x4C430002 );
	auto& l = b.make( "l", R"({ "lightControl": {} })" );
	b.at( l, 100.0 );
	b.send( l, "TurnOff" );
	EXPECT_NEAR( Bench::level( l ), 0.0f, 0.0f );
	b.send( l, "Toggle" );
	EXPECT_NEAR( Bench::level( l ), 1.0f, 1.0e-6f );
	b.send( l, "TurnOff" );
	b.send( l, "SetPattern", limen::io::Parameter( "z" ) );
	EXPECT_NEAR( Bench::level( l ), Z, 1.0e-6f );
	auto& dark = b.make( "dark", R"({ "lightControl": { "on": false } })" );
	EXPECT_NEAR( b.at( dark, 100.5 ), 0.0f, 0.0f );
	b.send( dark, "TurnOn" );
	EXPECT_NEAR( Bench::level( dark ), 1.0f, 1.0e-6f );
})

// a power edit while a pattern runs is kept: the pattern is its level, not its power
TEST(LightControl_APowerEditSurvivesAPattern, {
	Bench b( 0x4C430003 );
	auto& l = b.make( "l", R"({ "lightControl": { "pattern": "az" } })" );
	b.at( l, 100.0 );
	l.getComponent<limen::LightBehavior::State>().power = 10.0f;
	EXPECT_NEAR( b.at( l, 100.1 ), Z, 1.0e-6f );
	EXPECT_NEAR( b.at( l, 100.2 ), 0.0f, 1.0e-6f );
	EXPECT_NEAR( b.at( l, 100.3 ), Z, 1.0e-6f );
	const auto& light = l.getComponent<limen::LightBehavior::State>();
	EXPECT_NEAR( light.power, 10.0f, 0.0f );
	EXPECT_NEAR( light.power * light.level, 10.0f * Z, 1.0e-5f );
})

// FadeToPattern: from its pattern's first letter to the new one's, a letter each `fade` seconds, the first at once, then the new pattern
TEST(LightControl_AFadeGoesALetterAtATime, {
	Bench b( 0x4C430004 );
	auto& l = b.make( "l", R"({ "lightControl": { "pattern": "m" } })" );
	b.at( l, 100.0 );
	b.send( l, "FadeToPattern", limen::io::Parameter( "aaz" ) );
	EXPECT_NEAR( Bench::level( l ), 11.0f / 12.0f, 1.0e-6f ); // 'l'
	EXPECT_NEAR( b.at( l, 100.05 ), 11.0f / 12.0f, 1.0e-6f );
	EXPECT_NEAR( b.at( l, 100.35 ), 8.0f / 12.0f, 1.0e-6f ); // 'i'
	double next = 0.0;
	limen::LightControlBehavior::level( l, 100.35, &next );
	EXPECT_NEAR( next, 100.4, 1.0e-6 );
	EXPECT_NEAR( b.at( l, 101.25 ), limen::LightControlBehavior::levelOf( "aaz", 101.25 ), 1.0e-6f ); // over: its pattern
	EXPECT_EQ( l.getComponent<limen::LightControlBehavior::State>().run.to, 0 );
})

// a Dark host drives its children's lights and its layer; a use switches it and signals its links on or off
TEST(LightControl_AHostSwitchesItsChildrensLightsAndItsLayerByAUse, {
	Bench b( 0x4C430005 );
	auto& light = b.make( "host_light", R"({})", false );
	auto& host = b.make( "host", R"({ "io": { "signals": [ "SwitchLink" ], "links": [ { "relation": "SwitchLink", "target": "sink" } ] }, "lightControl": { "lights": "children", "layer": 1940, "use": true } })", true, 0.0f );
	host.addChild( light );
	b.clock = 100.0; limen::LightControlBehavior::advance( host, b.clock );
	EXPECT_FALSE( host.hasComponent<limen::LightBehavior::State>() ); // the host has no light of its own
	EXPECT_NEAR( Bench::level( light ), 1.0f, 1.0e-6f );
	EXPECT_TRUE( limen::io::takes( host, "Use" ) );
	b.send( host, "Use", {}, light.uid() );
	EXPECT_NEAR( Bench::level( light ), 0.0f, 0.0f );
	EXPECT_NEAR( host.getComponent<limen::LightControlBehavior::State>().run.layered, 0.0f, 0.0f );
	EXPECT_TRUE( b.log == limen::stl::vector<limen::stl::string>( { "TurnOff" } ) );
	b.send( host, "Use", {}, light.uid() );
	EXPECT_NEAR( Bench::level( light ), 1.0f, 1.0e-6f );
	EXPECT_NEAR( host.getComponent<limen::LightControlBehavior::State>().run.layered, 1.0f, 1.0e-6f );
	EXPECT_TRUE( b.log == limen::stl::vector<limen::stl::string>( { "TurnOff", "TurnOn" } ) );
	auto& source = b.make( "source", R"({ "lightControl": {} })" );
	EXPECT_FALSE( limen::io::takes( source, "Use" ) ); // Source's lights take no use
})

// a record keeps on and pattern, and nothing while unchanged
TEST(LightControl_ARecordKeepsItsSwitchAndPattern, {
	Bench b( 0x4C430006 );
	const char* description = R"({ "lightControl": { "pattern": "m" } })";
	auto& l = b.make( "l", description );
	b.at( l, 100.0 );
	EXPECT_TRUE( limen::record::capture( l, l.getComponent<pod::Transform<>>() ).kind == limen::record::Kind::PRISTINE );
	b.send( l, "SetPattern", limen::io::Parameter( "az" ) );
	b.send( l, "TurnOff" );
	const auto captured = limen::record::capture( l, l.getComponent<pod::Transform<>>() );
	EXPECT_TRUE( captured.kind == limen::record::Kind::DIRTY );
	auto& again = b.make( "again", description );
	EXPECT_TRUE( limen::record::apply( again, captured.bytes ) && limen::record::settle( again, captured.bytes ) );
	const auto& m = again.getComponent<limen::LightControlBehavior::State>();
	EXPECT_FALSE( m.on );
	EXPECT_EQ( m.pattern, limen::stl::string( "az" ) );
	EXPECT_NEAR( b.at( again, 100.1 ), 0.0f, 0.0f );
	b.send( again, "TurnOn" );
	EXPECT_NEAR( b.at( again, 100.1 ), Z, 1.0e-6f );
})
