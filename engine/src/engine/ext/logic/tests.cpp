// `test Logic`: relays, quest bits, timers, counters, auto and cases on a private I/O clock
#include "behavior.h"
#include <uf/engine/description/description.h>
#include <uf/engine/io/io.h>
#include <uf/engine/object/object.h>
#include <uf/engine/instantiator/instantiator.h>
#include <uf/engine/record/entity.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/tests/tests.h>
#include <uf/utils/io/fmt.h>

#include <algorithm>
#include <memory>

namespace {
	ext::json::Value json( const uf::stl::string& text ) { ext::json::Value v; ext::json::decode( v, text ); return v; }
	// links an output to the sink, which logs `logged`
	uf::stl::string sunk( const char* output, const char* logged, float delay = 0.0f ) {
		return FMT_FORMAT( "{{ \"relation\": \"{}\", \"target\": \"sink\", \"data\": {{ \"input\": \"Hit\", \"parameter\": \"{}\", \"delay\": {} }} }}", output, logged, delay );
	}
	// each output linked to the sink, logged by name
	uf::stl::string linked( std::initializer_list<const char*> outputs ) {
		uf::stl::string links;
		for ( const char* output : outputs ) links += ( links.empty() ? "" : ", " ) + sunk( output, output );
		return links;
	}
	// Dark's: signals along SwitchLink, one link to the sink
	const char* SIGNALS = R"("signals": [ "SwitchLink" ], "links": [ { "relation": "SwitchLink", "target": "sink" } ])";

	struct Bench {
		size_t key;
		double clock = 100.0;
		uf::io::State* state;
		uf::stl::vector<std::unique_ptr<uf::Object>> entities;
		uf::stl::vector<uf::stl::string> log;

		explicit Bench( size_t key ) : key( key ), state( uf::io::stateOf( key ) ) {
			state->clock = &clock;
			auto& sink = make( "sink", R"({ "io": { "name": "sink" } })", {} );
			uf::io::declare( sink, uf::io::Input{ "Hit", uf::io::Kind::STRING, "", [this]( uf::Entity&, const uf::io::Message& m ) { log.emplace_back( m.parameter.text ); } } );
			for ( const char* message : { "TurnOn", "TurnOff", "Toggle" } ) uf::io::declare( sink, uf::io::Input{ message, uf::io::Kind::NONE, "", [this, message]( uf::Entity&, const uf::io::Message& ) { log.emplace_back( message ); } } );
		}
		~Bench() { for ( auto& e : entities ) uf::io::detach( *e ); entities.clear(); uf::io::forget( key ); }
		uf::Object& make( const char* name, const uf::stl::string& description, std::initializer_list<const char*> behaviors ) {
			auto& e = *entities.emplace_back( std::make_unique<uf::Object>() );
			e.setUid();
			e.setName( name );
			uf::description::describe( e, json( description ) );
			e.getComponent<uf::io::Links>().scope = uf::io::scopeOf( "test://logic" );
			uf::io::attach( e, key );
			for ( const char* behavior : behaviors ) uf::instantiator::attach( behavior, e );
			static const std::pair<const char*, void (*)( uf::Object& )> classes[] = {
				{ "RelayBehavior", &ext::RelayBehavior::initialize }, { "QuestBitBehavior", &ext::QuestBitBehavior::initialize }, { "TimerBehavior", &ext::TimerBehavior::initialize },
				{ "CounterBehavior", &ext::CounterBehavior::initialize }, { "AutoBehavior", &ext::AutoBehavior::initialize }, { "CaseBehavior", &ext::CaseBehavior::initialize },
			};
			for ( const char* behavior : behaviors ) for ( const auto& [ named, initialize ] : classes ) if ( uf::stl::string( behavior ) == named ) initialize( e );
			return e;
		}
		void send( uf::Object& e, const char* input, const uf::io::Parameter& parameter = {}, size_t activator = 0, const uf::stl::string& from = "" ) {
			uf::io::Message m; m.input = input; m.parameter = parameter; m.activator = activator; m.from = from;
			uf::io::input( e, m );
			uf::io::tick( *state );
		}
		void run( double seconds, double dt = 0.05 ) {
			for ( double end = clock + seconds - 1.0e-6; clock < end; ) { clock += dt; uf::io::tick( *state ); }
		}
		size_t count( const char* entry ) const { return std::count( log.begin(), log.end(), uf::stl::string( entry ) ); }
	};
	ext::RelayBehavior::Metadata& relay( uf::Object& e ) { return e.getComponent<ext::RelayBehavior::Metadata>(); }
}

// a relay waits for its last output before passing again, unless it refires fast; once is spent; EnableRefire ends a wait
TEST(Logic_ARelayWaitsForItsLastOutputBeforeItPassesAgain, {
	Bench b( 0x40A00001 );
	auto& r = b.make( "r", FMT_FORMAT( R"({{ "io": {{ "name": "r", "links": [ {}, {} ] }} }})", sunk( "OnTrigger", "now" ), sunk( "OnTrigger", "late", 1.0f ) ), { "RelayBehavior" } );
	b.send( r, "Trigger" );
	EXPECT_EQ( b.count( "now" ), (size_t) 1 );
	b.run( 0.5 );
	b.send( r, "Trigger" ); // waiting: nothing
	EXPECT_EQ( b.count( "now" ), (size_t) 1 );
	b.run( 0.6 );
	EXPECT_EQ( b.count( "late" ), (size_t) 1 );
	b.send( r, "Trigger" );
	EXPECT_EQ( b.count( "now" ), (size_t) 2 );
	b.send( r, "EnableRefire" ); b.send( r, "Trigger" );
	EXPECT_EQ( b.count( "now" ), (size_t) 3 );
	auto& fast = b.make( "fast", FMT_FORMAT( R"({{ "io": {{ "name": "fast", "links": [ {}, {} ] }}, "relay": {{ "refire": "fast" }} }})", sunk( "OnTrigger", "quick" ), sunk( "OnTrigger", "slow", 1.0f ) ), { "RelayBehavior" } );
	b.send( fast, "Trigger" ); b.send( fast, "Trigger" );
	EXPECT_EQ( b.count( "quick" ), (size_t) 2 );
	auto& once = b.make( "once", FMT_FORMAT( R"({{ "io": {{ "name": "once", "links": [ {} ] }}, "relay": {{ "once": true }} }})", sunk( "OnTrigger", "single" ) ), { "RelayBehavior" } );
	b.send( once, "Trigger" ); b.run( 0.1 ); b.send( once, "Trigger" ); b.send( once, "EnableRefire" ); b.send( once, "Trigger" );
	EXPECT_EQ( b.count( "single" ), (size_t) 1 );
	EXPECT_TRUE( relay( once ).run.spent );
	// disabled: nothing; Toggle without forward enables it
	auto& off = b.make( "off", FMT_FORMAT( R"({{ "io": {{ "name": "off", "links": [ {} ] }}, "relay": {{ "enabled": false, "refire": "fast" }} }})", sunk( "OnTrigger", "offed" ) ), { "RelayBehavior" } );
	b.send( off, "Trigger" );
	EXPECT_EQ( b.count( "offed" ), (size_t) 0 );
	b.send( off, "Toggle" ); b.send( off, "Trigger" );
	EXPECT_EQ( b.count( "offed" ), (size_t) 1 );
})

// a Dark relay passes signals along its links after its delay, TrapDelay's DelayTime, each in turn; an inverted one swaps on and off
TEST(Logic_ADelayedRelayWaitsItsDelayAndAnInvertedOneSwaps, {
	Bench b( 0x40A00002 );
	auto& d = b.make( "d", FMT_FORMAT( R"({{ "io": {{ "name": "d", {} }}, "relay": {{ "delay": 2, "forward": true, "refire": "fast" }} }})", SIGNALS ), { "RelayBehavior" } );
	b.send( d, "TurnOn" );
	b.run( 1.9 );
	EXPECT_EQ( b.count( "TurnOn" ), (size_t) 0 );
	b.send( d, "TurnOff" ); b.send( d, "Toggle" );
	b.run( 0.2 );
	EXPECT_EQ( b.count( "TurnOn" ), (size_t) 1 );
	EXPECT_EQ( b.count( "TurnOff" ), (size_t) 0 ); // due 2 s after it was sent
	b.run( 2.0 );
	EXPECT_EQ( b.count( "TurnOff" ), (size_t) 1 );
	EXPECT_EQ( b.count( "Toggle" ), (size_t) 1 ); // forwarded
	b.log.clear();
	auto& n = b.make( "n", FMT_FORMAT( R"({{ "io": {{ "name": "n", {} }}, "relay": {{ "invert": true, "forward": true, "refire": "fast" }} }})", SIGNALS ), { "RelayBehavior" } );
	b.send( n, "TurnOn" ); b.send( n, "TurnOff" ); b.send( n, "Toggle" );
	EXPECT_TRUE( b.log == uf::stl::vector<uf::stl::string>( { "TurnOff", "TurnOn", "Toggle" } ) );
})

// require all: on once every sender last sent on, an away sender counted by its map's incoming links; off when one turns off; restored from a record
TEST(Logic_ARelayThatRequiresAllWaitsForEachIncludingOneAway, {
	Bench b( 0x40A00003 );
	const auto description = FMT_FORMAT( R"({{ "io": {{ "name": "r", "id": "10", {}, "from": [ {{ "relation": "SwitchLink", "target": "#1" }}, {{ "relation": "SwitchLink", "target": "#2" }} ] }}, "relay": {{ "require": "all", "forward": true, "refire": "fast" }} }})", SIGNALS );
	auto& r = b.make( "r", description, { "RelayBehavior" } );
	auto& a = b.make( "a", R"({ "io": { "name": "a", "id": "1", "signals": [ "SwitchLink" ], "links": [ { "relation": "SwitchLink", "target": "#10" } ] } })", {} );
	uf::io::signal( a, true ); uf::io::tick( *b.state );
	EXPECT_EQ( b.count( "TurnOn" ), (size_t) 0 ); // 2 has sent nothing
	b.send( r, "TurnOn", {}, 0, "test://logic#2" ); // mail 2 sent while away
	EXPECT_EQ( b.count( "TurnOn" ), (size_t) 1 );
	b.send( r, "TurnOn", {}, 0, "test://logic#2" ); // still all on: nothing
	EXPECT_EQ( b.count( "TurnOn" ), (size_t) 1 );
	uf::io::signal( a, false ); uf::io::tick( *b.state );
	EXPECT_EQ( b.count( "TurnOff" ), (size_t) 1 );
	const auto captured = uf::record::capture( r, r.getComponent<pod::Transform<>>() );
	EXPECT_TRUE( captured.kind == uf::record::Kind::DIRTY );
	auto& again = b.make( "again", description, { "RelayBehavior" } );
	EXPECT_TRUE( uf::record::apply( again, captured.bytes ) && uf::record::settle( again, captured.bytes ) );
	EXPECT_EQ( relay( again ).run.lastSent.size(), (size_t) 2 );
	EXPECT_TRUE( relay( again ).run.lastSent["test://logic#2"] );
	EXPECT_FALSE( relay( again ).run.lastSent["test://logic#1"] );
	EXPECT_FALSE( relay( again ).run.on );
})

// a quest filter passes while its bit is set, a negative one while it is not; a QuestBit's TurnOn sets the bit to its value
TEST(Logic_AQuestFilterPassesWhileItsBitIsSet, {
	Bench b( 0x40A00004 );
	auto& q = b.make( "q", R"({ "io": { "name": "q" }, "quest": { "name": "CorePower", "value": 2, "use": false } })", { "QuestBitBehavior" } );
	auto& f = b.make( "f", FMT_FORMAT( R"({{ "io": {{ "name": "f", {} }}, "relay": {{ "require": "quest", "quest": "CorePower", "forward": true, "refire": "fast" }} }})", SIGNALS ), { "RelayBehavior" } );
	auto& n = b.make( "n", R"({ "io": { "name": "n", "links": [ { "relation": "OnTrigger", "target": "sink", "data": { "input": "Hit", "parameter": "negative" } } ] }, "relay": { "require": "notQuest", "quest": "CorePower", "refire": "fast" } })", { "RelayBehavior" } );
	b.send( f, "TurnOn" ); b.send( n, "Trigger" );
	EXPECT_EQ( b.count( "TurnOn" ), (size_t) 0 );
	EXPECT_EQ( b.count( "negative" ), (size_t) 1 );
	b.send( q, "Use" ); // use is off here
	EXPECT_EQ( uf::io::quest( *b.state, "CorePower" ), 0 );
	b.send( q, "TurnOn" );
	EXPECT_EQ( uf::io::quest( *b.state, "CorePower" ), 2 );
	b.send( f, "TurnOn" ); b.send( n, "Trigger" );
	EXPECT_EQ( b.count( "TurnOn" ), (size_t) 1 );
	EXPECT_EQ( b.count( "negative" ), (size_t) 1 );
	b.send( q, "TurnOff" );
	EXPECT_EQ( uf::io::quest( *b.state, "CorePower" ), 0 );
	b.send( q, "SetValue", uf::io::Parameter( "5" ) );
	EXPECT_EQ( uf::io::quest( *b.state, "CorePower" ), 5 );
})

// OnSpawn once at scene start; it spends a once relay, as Source removes it
TEST(Logic_ARelayFiresOnSpawnAtItsScenesStart, {
	Bench b( 0x40A00005 );
	auto& r = b.make( "r", FMT_FORMAT( R"({{ "io": {{ "name": "r", "links": [ {} ] }}, "relay": {{ "once": true }} }})", linked( { "OnSpawn", "OnTrigger" } ) ), { "RelayBehavior" } );
	EXPECT_EQ( b.count( "OnSpawn" ), (size_t) 0 );
	uf::io::tick( *b.state );
	EXPECT_TRUE( b.state->started );
	EXPECT_EQ( b.count( "OnSpawn" ), (size_t) 1 );
	b.run( 1.0 );
	b.send( r, "Trigger" );
	EXPECT_EQ( b.count( "OnSpawn" ), (size_t) 1 );
	EXPECT_EQ( b.count( "OnTrigger" ), (size_t) 0 );
})

// a timer fires every interval from scene start; a reset drops the pending fire by its generation; a disabled one is still
TEST(Logic_ATimersStaleFireIsDropped, {
	Bench b( 0x40A00006 );
	auto& t = b.make( "t", FMT_FORMAT( R"({{ "io": {{ "name": "t", "links": [ {} ] }}, "timer": {{ "interval": 1 }} }})", linked( { "OnTimer", "OnTimerLow", "OnTimerHigh" } ) ), { "TimerBehavior" } );
	b.run( 0.5 );
	b.send( t, "ResetTimer" ); // next at 1.5, the one at 1.0 is stale
	b.run( 0.6 );
	EXPECT_EQ( b.count( "OnTimer" ), (size_t) 0 );
	b.run( 0.5 );
	EXPECT_EQ( b.count( "OnTimer" ), (size_t) 1 );
	b.send( t, "AddToTimer", uf::io::Parameter( "0.5" ) ); // 1.5 to go
	b.run( 1.2 );
	EXPECT_EQ( b.count( "OnTimer" ), (size_t) 1 );
	b.run( 0.4 );
	EXPECT_EQ( b.count( "OnTimer" ), (size_t) 2 );
	b.send( t, "Disable" );
	b.send( t, "FireTimer" ); // disabled: nothing
	b.run( 3.0 );
	EXPECT_EQ( b.count( "OnTimer" ), (size_t) 2 );
	b.send( t, "Enable" ); b.send( t, "FireTimer" );
	EXPECT_EQ( b.count( "OnTimer" ), (size_t) 3 );
	// the record keeps the time left
	b.run( 0.3 );
	const auto captured = uf::record::capture( t, t.getComponent<pod::Transform<>>() );
	EXPECT_TRUE( captured.kind == uf::record::Kind::DIRTY );
	b.send( t, "Disable" );
	auto& again = b.make( "again", FMT_FORMAT( R"({{ "io": {{ "name": "again", "links": [ {} ] }}, "timer": {{ "interval": 1 }} }})", sunk( "OnTimer", "kept" ) ), { "TimerBehavior" } );
	EXPECT_TRUE( uf::record::apply( again, captured.bytes ) && uf::record::settle( again, captured.bytes ) );
	b.run( 0.6 );
	EXPECT_EQ( b.count( "kept" ), (size_t) 0 );
	b.run( 0.2 );
	EXPECT_EQ( b.count( "kept" ), (size_t) 1 ); // 0.7 s after it was restored
	// oscillating: OnTimerLow and OnTimerHigh by turns
	auto& o = b.make( "o", FMT_FORMAT( R"({{ "io": {{ "name": "o", "links": [ {} ] }}, "timer": {{ "interval": 1, "oscillate": true }} }})", linked( { "OnTimerLow", "OnTimerHigh" } ) ), { "TimerBehavior" } );
	b.send( o, "FireTimer" ); b.send( o, "FireTimer" ); b.send( o, "FireTimer" );
	EXPECT_EQ( b.count( "OnTimerLow" ), (size_t) 2 );
	EXPECT_EQ( b.count( "OnTimerHigh" ), (size_t) 1 );
	EXPECT_TRUE( b.log.back() == "OnTimerLow" );
})

// a counter's hits are edges: OnHitMax on arrival, not again until it leaves; OnChangedFromMax on leaving; disabled, nothing changes it
TEST(Logic_ACountersHitsAreEdges, {
	Bench b( 0x40A00007 );
	auto& c = b.make( "c", FMT_FORMAT( R"({{ "io": {{ "name": "c", "links": [ {} ] }}, "counter": {{ "value": 7, "min": 3, "max": 0 }} }})", linked( { "OnHitMax", "OnHitMin", "OnChangedFromMax", "OnChangedFromMin", "OnGetValue" } ) ), { "CounterBehavior" } );
	auto& m = c.getComponent<ext::CounterBehavior::Metadata>();
	EXPECT_FLOAT_EQ( m.min, 0.0f ); EXPECT_FLOAT_EQ( m.max, 3.0f ); EXPECT_FLOAT_EQ( m.value, 3.0f ); // bounds ordered, value clamped
	b.send( c, "SetValue", uf::io::Parameter( "0" ) );
	b.send( c, "Add", uf::io::Parameter( "2" ) );
	b.send( c, "Add", uf::io::Parameter( "1" ) );
	EXPECT_EQ( b.count( "OnHitMax" ), (size_t) 1 );
	b.send( c, "Add", uf::io::Parameter( "5" ) ); // clamped to 3: still there
	EXPECT_EQ( b.count( "OnHitMax" ), (size_t) 1 );
	EXPECT_FLOAT_EQ( m.value, 3.0f );
	b.send( c, "Subtract", uf::io::Parameter( "1" ) );
	EXPECT_EQ( b.count( "OnChangedFromMax" ), (size_t) 2 ); // SetValue 0 left it too
	b.send( c, "Add", uf::io::Parameter( "1" ) );
	EXPECT_EQ( b.count( "OnHitMax" ), (size_t) 2 );
	b.send( c, "Disable" ); b.send( c, "Subtract", uf::io::Parameter( "3" ) );
	EXPECT_FLOAT_EQ( m.value, 3.0f );
	b.send( c, "Enable" ); b.send( c, "Subtract", uf::io::Parameter( "9" ) );
	EXPECT_EQ( b.count( "OnHitMin" ), (size_t) 2 ); // SetValue 0 too
	EXPECT_FLOAT_EQ( m.value, 0.0f );
	b.send( c, "SetMaxValueNoFire", uf::io::Parameter( "10" ) ); b.send( c, "SetValueNoFire", uf::io::Parameter( "12" ) );
	EXPECT_FLOAT_EQ( m.value, 10.0f );
	EXPECT_EQ( b.count( "OnHitMax" ), (size_t) 2 );
	b.send( c, "GetValue" );
	EXPECT_EQ( b.count( "OnGetValue" ), (size_t) 1 );
	// restored from a record
	const auto captured = uf::record::capture( c, c.getComponent<pod::Transform<>>() );
	auto& again = b.make( "again", R"({ "io": { "name": "again" }, "counter": { "min": 3, "max": 0 } })", { "CounterBehavior" } );
	EXPECT_TRUE( uf::record::apply( again, captured.bytes ) && uf::record::settle( again, captured.bytes ) );
	EXPECT_FLOAT_EQ( again.getComponent<ext::CounterBehavior::Metadata>().value, 10.0f );
	EXPECT_FLOAT_EQ( again.getComponent<ext::CounterBehavior::Metadata>().max, 10.0f );
})

// a value's case-insensitive match, else OnDefault; a shuffle picks each linked case once a batch, never the previous batch's last first
TEST(Logic_ACaseShufflesThroughEachOnceABatch, {
	Bench b( 0x40A00008 );
	auto& c = b.make( "c", FMT_FORMAT( R"({{ "io": {{ "name": "c", "links": [ {} ] }}, "case": {{ "cases": [ "Red", "", "3" ] }} }})", linked( { "OnCase01", "OnCase02", "OnCase03", "OnCase04", "OnDefault" } ) ), { "CaseBehavior" } );
	b.send( c, "InValue", uf::io::Parameter( "red" ) ); b.send( c, "InValue", uf::io::Parameter( "3" ) ); b.send( c, "InValue", uf::io::Parameter( "" ) );
	EXPECT_TRUE( b.log == uf::stl::vector<uf::stl::string>( { "OnCase01", "OnCase03", "OnDefault" } ) ); // an empty case matches nothing
	ext::CaseBehavior::Metadata m;
	const uf::stl::vector<uint8_t> cases = { 0, 1, 3, 6 };
	int32_t last = -1;
	for ( uint32_t batch = 0, random = 12345; batch < 40; ++batch ) {
		uf::stl::vector<int32_t> picked;
		for ( size_t i = 0; i < cases.size(); ++i ) { random = random * 1103515245u + 12345u; picked.emplace_back( ext::CaseBehavior::shuffle( m, cases, random >> 16 ) ); }
		auto sorted = picked; std::sort( sorted.begin(), sorted.end() );
		EXPECT_TRUE( sorted == uf::stl::vector<int32_t>( { 0, 1, 3, 6 } ) );
		EXPECT_TRUE( picked.front() != last );
		last = picked.back();
	}
	b.log.clear();
	for ( int i = 0; i < 4; ++i ) b.send( c, "PickRandomShuffle" );
	auto sorted = b.log; std::sort( sorted.begin(), sorted.end() );
	EXPECT_TRUE( sorted == uf::stl::vector<uf::stl::string>( { "OnCase01", "OnCase02", "OnCase03", "OnCase04" } ) ); // the linked cases
})

// auto: OnNewGame then OnMapSpawn, once; restored from its record it does not fire again
TEST(Logic_AnAutoFiresOnceAtItsScenesStart, {
	Bench b( 0x40A00009 );
	const auto description = FMT_FORMAT( R"({{ "io": {{ "name": "a", "links": [ {} ] }} }})", linked( { "OnNewGame", "OnMapSpawn", "OnLoadGame" } ) );
	auto& a = b.make( "a", description, { "AutoBehavior" } );
	uf::io::tick( *b.state );
	EXPECT_TRUE( b.log == uf::stl::vector<uf::stl::string>( { "OnNewGame", "OnMapSpawn" } ) );
	b.run( 1.0 );
	EXPECT_EQ( b.log.size(), (size_t) 2 );
	const auto captured = uf::record::capture( a, a.getComponent<pod::Transform<>>() );
	EXPECT_TRUE( captured.kind == uf::record::Kind::DIRTY );
	auto& again = b.make( "again", description, { "AutoBehavior" } );
	EXPECT_TRUE( uf::record::apply( again, captured.bytes ) && uf::record::settle( again, captured.bytes ) );
	b.run( 1.0 );
	EXPECT_EQ( b.log.size(), (size_t) 2 );
})
