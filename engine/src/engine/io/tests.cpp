#include <limen/engine/io/io.h>
#include <limen/engine/description/description.h>
#include <limen/engine/object/object.h>
#include <limen/engine/object/behavior.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/utils/math/transform.h>
#include <limen/ext/json/json.h>
#include <limen/utils/tests/tests.h>
#include <limen/utils/io/fmt.h>

#include <memory>

namespace {
	ext::json::Value json( const char* text ) { ext::json::Value v; ext::json::decode( v, limen::stl::string( text ) ); return v; }

	// a private io scene with its own clock, logging what its entities receive
	struct Bench {
		size_t key;
		double clock = 100.0;
		limen::io::State* state;
		limen::stl::vector<std::unique_ptr<limen::Object>> entities;
		limen::stl::vector<limen::stl::string> log;

		explicit Bench( size_t key ) : key( key ), state( limen::io::stateOf( key ) ) { state->clock = &clock; }
		~Bench() { for ( auto& e : entities ) limen::io::detach( *e ); entities.clear(); limen::io::forget( key ); }
		// an entity from a description, its id in the file test://io
		limen::Object& make( const char* name, const char* description, bool attach = true ) {
			auto& e = *entities.emplace_back( std::make_unique<limen::Object>() );
			e.setUid();
			e.setName( name );
			limen::description::describe( e, json( description ) );
			e.getComponent<limen::io::Links>().scope = limen::io::scopeOf( "test://io" );
			if ( attach ) limen::io::attach( e, key );
			return e;
		}
		// an input it logs as "name:Input=parameter"
		void logs( limen::Object& e, const char* input, limen::io::Kind kind = limen::io::Kind::ANY ) {
			const limen::stl::string name = e.name();
			limen::io::declare( e, limen::io::Input{ input, kind, "", [this, name]( limen::Entity&, const limen::io::Message& m ) {
				log.emplace_back( name + ":" + m.input + ( m.parameter.present() ? "=" + m.parameter.string() : limen::stl::string() ) );
			} } );
		}
		void at( double t ) { clock = t; limen::io::tick( *state ); }
		size_t uidOf( limen::Object& e ) { return e.uid(); }
	};
	bool has( const limen::stl::vector<limen::Entity*>& found, const limen::Object& e ) { return std::find( found.begin(), found.end(), &e ) != found.end(); }
}

// a target is a name in any case with an optional trailing `*`, a class when no name matches, an id "#key" in the sender's file, or a special
TEST(IO_ATargetIsANameAPatternAClassAnIDOrASpecial, {
	Bench b( 0x10A00001 );
	auto& a = b.make( "a", R"({ "io": { "name": "Door_A", "id": "1", "kind": "func_door" } })" );
	auto& c = b.make( "c", R"({ "io": { "name": "door_b", "id": "2", "kind": "func_door" } })" );
	auto& d = b.make( "d", R"({ "io": { "id": "3", "kind": "light" } })" );
	auto& s = *b.state;
	EXPECT_TRUE( has( limen::io::targets( s, "door_a" ), a ) );
	EXPECT_TRUE( has( limen::io::targets( s, "DOOR_A" ), a ) );
	EXPECT_EQ( limen::io::targets( s, "door_a" ).size(), (size_t) 1 );
	const auto pattern = limen::io::targets( s, "door_*" );
	EXPECT_EQ( pattern.size(), (size_t) 2 ); EXPECT_TRUE( has( pattern, a ) && has( pattern, c ) );
	EXPECT_EQ( limen::io::targets( s, "func_door" ).size(), (size_t) 2 ); // no name matches: its class
	EXPECT_TRUE( has( limen::io::targets( s, "Light" ), d ) );
	EXPECT_TRUE( has( limen::io::targets( s, "#3", &a ), d ) ); // in a's file
	EXPECT_TRUE( has( limen::io::targets( s, "test://io#2" ), c ) );
	EXPECT_EQ( limen::io::idOf( d ), limen::stl::string( "test://io#3" ) );
	EXPECT_TRUE( limen::io::byId( s, "test://io#1" ) == &a );
	EXPECT_TRUE( limen::io::byId( s, "#2" ) == &c ); // any file's
	limen::io::Message m; m.activator = c.uid(); m.caller = d.uid();
	EXPECT_TRUE( has( limen::io::targets( s, "!self", &a, m ), a ) );
	EXPECT_TRUE( has( limen::io::targets( s, "!activator", &a, m ), c ) );
	EXPECT_TRUE( has( limen::io::targets( s, "!CALLER", &a, m ), d ) );
	EXPECT_TRUE( limen::io::targets( s, "nothing" ).empty() );
	EXPECT_EQ( limen::io::find( s, "door*", "" ).size(), (size_t) 2 );
	EXPECT_EQ( limen::io::find( s, "", "func_door" ).size(), (size_t) 2 );
	EXPECT_EQ( limen::io::find( s, "door*", "light" ).size(), (size_t) 0 );
	a.getComponent<pod::Transform<>>().position = { 0, 0, 0 };
	c.getComponent<pod::Transform<>>().position = { 10, 0, 0 };
	EXPECT_EQ( limen::io::find( s, "", "func_door", { 0, 0, 0 }, 1.0f ).size(), (size_t) 1 ); // within a metre of the origin: a
	EXPECT_TRUE( has( limen::io::find( s, "", "func_door", { 9, 0, 0 }, 2.0f ), c ) );
})

// sends due now are delivered the same tick, a relay chain too, up to the cap so a loop cannot hang; delayed ones at their time,
// simultaneous ones in send order; a link with `times` fires that many times
TEST(IO_DueNowIsGivenThisTickUpToACapAndDelaysInTheirOrder, {
	Bench b( 0x10A00002 );
	auto& r1 = b.make( "r1", R"({ "io": { "name": "r1", "links": [ { "relation": "OnTrigger", "target": "r2", "data": { "input": "Trigger" } } ] } })" );
	auto& r2 = b.make( "r2", R"({ "io": { "name": "r2", "links": [ { "relation": "OnTrigger", "target": "r3", "data": { "input": "Hit", "parameter": "chain" } } ] } })" );
	auto& r3 = b.make( "r3", R"({ "io": { "name": "r3" } })" );
	limen::io::declare( r2, limen::io::Input{ "trigger", limen::io::Kind::ANY, "", []( limen::Entity& self, const limen::io::Message& m ) { limen::io::fire( self, "OnTrigger", {}, m.activator ); } } );
	b.logs( r3, "Hit" );
	limen::io::fire( r1, "OnTrigger", {}, r1.uid() );
	b.at( 100.0 );
	EXPECT_EQ( b.log.size(), (size_t) 1 );
	if ( !b.log.empty() ) EXPECT_EQ( b.log[0], limen::stl::string( "r3:Hit=chain" ) );

	// a loop: bounded by the cap, the rest continues next tick
	auto& loop = b.make( "loop", R"({ "io": { "name": "loop", "links": [ { "relation": "OnTrigger", "target": "!self", "data": { "input": "Again" } } ] } })" );
	int times = 0;
	limen::io::declare( loop, limen::io::Input{ "Again", limen::io::Kind::ANY, "", [&times]( limen::Entity& self, const limen::io::Message& ) { ++times; limen::io::fire( self, "OnTrigger" ); } } );
	b.state->cap = 5;
	limen::io::fire( loop, "OnTrigger" );
	b.at( 100.0 );
	EXPECT_EQ( times, 5 );
	b.at( 100.0 );
	EXPECT_EQ( times, 10 );
	limen::io::removeLinks( loop, "OnTrigger" );
	b.at( 100.0 );
	b.state->cap = 1024;

	// delays at their time, simultaneous ones in order; times limits fires
	b.log.clear();
	auto& late = b.make( "late", R"({ "io": { "links": [
		{ "relation": "OnTrigger", "target": "r3", "data": { "input": "Hit", "parameter": "half", "delay": 0.5 } },
		{ "relation": "OnTrigger", "target": "r3", "data": { "input": "Hit", "parameter": "fifth1", "delay": 0.2 } },
		{ "relation": "onTRIGGER", "target": "r3", "data": { "input": "Hit", "parameter": "fifth2", "delay": "0.2" } },
		{ "relation": "OnTrigger", "target": "r3", "data": { "input": "Hit", "parameter": "once", "times": 1 } }
	] } })" );
	limen::io::fire( late, "OnTrigger" );
	limen::io::fire( late, "OnTrigger" );
	b.at( 100.1 );
	EXPECT_EQ( b.log.size(), (size_t) 1 ); // once, not twice
	b.at( 100.3 );
	EXPECT_EQ( b.log.size(), (size_t) 5 );
	if ( b.log.size() >= 5 ) { EXPECT_EQ( b.log[1], limen::stl::string( "r3:Hit=fifth1" ) ); EXPECT_EQ( b.log[2], limen::stl::string( "r3:Hit=fifth2" ) ); EXPECT_EQ( b.log[3], limen::stl::string( "r3:Hit=fifth1" ) ); }
	b.at( 100.6 );
	EXPECT_EQ( b.log.size(), (size_t) 7 );
	if ( b.log.size() == 7 ) EXPECT_EQ( b.log[6], limen::stl::string( "r3:Hit=half" ) );
	EXPECT_EQ( late.getComponent<limen::io::Links>().fired[3], 1 );
})

// a parameter is converted to its input's kind, Source strings parsed as numbers, ANY passed as sent with its caller; a link with none passes the output's
TEST(IO_AParameterIsConvertedToItsInputsKind, {
	Bench b( 0x10A00003 );
	auto& source = b.make( "source", R"({ "io": { "links": [
		{ "relation": "OnA", "target": "sink", "data": { "input": "Speed", "parameter": "0.5" } },
		{ "relation": "OnA", "target": "sink", "data": { "input": "Place", "parameter": "1 2,3" } },
		{ "relation": "OutValue", "target": "sink", "data": { "input": "Speed" } },
		{ "relation": "OnA", "target": "old", "data": { "input": "Hit", "parameter": "x" } }
	] } })" );
	auto& sink = b.make( "sink", R"({ "io": { "name": "sink" } })" );
	auto& old = b.make( "old", R"({ "io": { "name": "old" } })" );
	float speed = -1.0f; pod::Vector3f place = {};
	limen::io::declare( sink, limen::io::Input{ "Speed", limen::io::Kind::FLOAT, "", [&]( limen::Entity&, const limen::io::Message& m ) { speed = m.parameter.kind == limen::io::Kind::FLOAT ? m.parameter.number : -2.0f; } } );
	limen::io::declare( sink, limen::io::Input{ "Place", limen::io::Kind::VECTOR, "", [&]( limen::Entity&, const limen::io::Message& m ) { place = m.parameter.vector; } } );
	limen::stl::string heard;
	limen::io::declare( old, limen::io::Input{ "Hit", limen::io::Kind::ANY, "", [&]( limen::Entity&, const limen::io::Message& m ) { heard = m.input + "=" + m.parameter.string() + ( m.caller == source.uid() ? " from source" : "" ); } } );
	limen::io::fire( source, "OnA" );
	b.at( 100.0 );
	EXPECT_FLOAT_EQ( speed, 0.5f );
	EXPECT_FLOAT_EQ( place.y, 2.0f ); EXPECT_FLOAT_EQ( place.z, 3.0f );
	EXPECT_EQ( heard, limen::stl::string( "Hit=x from source" ) );
	limen::io::fire( source, "OutValue", limen::io::Parameter::of( (int32_t) 7 ) );
	b.at( 100.0 );
	EXPECT_FLOAT_EQ( speed, 7.0f );
})

// sends to an absent id are mailed and delivered once it attaches and is ready; one a region took away gets sends to its name too
TEST(IO_WhatIsSentToAnAbsentOneIsDeliveredWhenItAttaches, {
	Bench b( 0x10A00004 );
	auto& source = b.make( "source", R"({ "io": { "links": [ { "relation": "OnA", "target": "#7", "data": { "input": "Hit", "parameter": "mail" } }, { "relation": "OnB", "target": "named", "data": { "input": "Hit", "parameter": "named" } } ] } })" );
	limen::io::fire( source, "OnA" );
	b.at( 100.0 );
	EXPECT_EQ( b.state->mail.count( "test://io#7" ), (size_t) 1 );
	auto& seven = b.make( "seven", R"({ "io": { "id": 7, "name": "named" } })", false );
	b.logs( seven, "Hit" );
	limen::io::attach( seven, b.key );
	EXPECT_EQ( b.state->mail.count( "test://io#7" ), (size_t) 0 );
	b.at( 100.1 );
	EXPECT_EQ( b.log.size(), (size_t) 1 );
	if ( !b.log.empty() ) EXPECT_EQ( b.log[0], limen::stl::string( "seven:Hit=mail" ) );
	// away: sends to its name wait for it
	limen::io::away( seven );
	EXPECT_FALSE( limen::io::attached( seven ) );
	limen::io::fire( source, "OnB" );
	b.at( 100.2 );
	EXPECT_EQ( b.log.size(), (size_t) 1 );
	limen::io::attach( seven, b.key );
	b.at( 100.3 );
	EXPECT_EQ( b.log.size(), (size_t) 2 );
	if ( b.log.size() == 2 ) EXPECT_EQ( b.log[1], limen::stl::string( "seven:Hit=named" ) );
})

// incoming links by name, id or pattern, and the map's links from absent sources, Dark's incoming
TEST(IO_WhatLinksToItIsKnown, {
	Bench b( 0x10A00005 );
	auto& target = b.make( "target", R"({ "io": { "name": "Gate", "id": 20, "from": [ { "relation": "SwitchLink", "target": "#99" } ] } })" );
	b.make( "byName", R"({ "io": { "links": [ { "relation": "OnA", "target": "gate", "data": { "input": "Open" } } ] } })" );
	b.make( "byId", R"({ "io": { "links": [ { "relation": "SwitchLink", "target": "#20" } ] } })" );
	b.make( "byPattern", R"({ "io": { "links": [ { "relation": "OnB", "target": "ga*", "data": { "input": "Close" } } ] } })" );
	b.make( "other", R"({ "io": { "links": [ { "relation": "OnA", "target": "elsewhere", "data": { "input": "Open" } } ] } })" );
	auto all = limen::io::incoming( target );
	EXPECT_EQ( all.size(), (size_t) 4 );
	auto switches = limen::io::incoming( target, "switchlink" );
	EXPECT_EQ( switches.size(), (size_t) 2 );
	size_t away = 0; for ( auto& l : switches ) away += l.source == nullptr && l.from == "test://io#99";
	EXPECT_EQ( away, (size_t) 1 );
})

// AddOutput "OnX target:input:parameter:delay:times" adds a link, "key value" sets a property; FireUser fires OnUser; CancelPending drops its pending sends
TEST(IO_TheEngineInputsEveryEntityTakes, {
	Bench b( 0x10A00006 );
	auto& relay = b.make( "relay", R"({ "io": { "name": "relay", "links": [ { "relation": "OnUser2", "target": "sink", "data": { "input": "Hit", "parameter": "user2" } }, { "relation": "OnLate", "target": "sink", "data": { "input": "Hit", "delay": 1 } } ] } })" );
	auto& sink = b.make( "sink", R"({ "io": { "name": "sink" } })" );
	b.logs( sink, "Hit" );
	limen::io::Message m; m.input = "AddOutput"; m.parameter = limen::io::Parameter( "OnFoo sink:Hit:added:0:1" );
	limen::io::input( relay, m );
	m.input = "fireuser2"; m.parameter = {};
	limen::io::input( relay, m );
	b.at( 100.0 );
	EXPECT_EQ( relay.getComponent<limen::io::Links>().links.size(), (size_t) 3 );
	limen::io::fire( relay, "OnFoo" ); limen::io::fire( relay, "OnFoo" );
	b.at( 100.0 );
	EXPECT_EQ( b.log.size(), (size_t) 2 );
	if ( b.log.size() == 2 ) { EXPECT_EQ( b.log[0], limen::stl::string( "sink:Hit=user2" ) ); EXPECT_EQ( b.log[1], limen::stl::string( "sink:Hit=added" ) ); }
	limen::io::fire( relay, "OnLate" );
	m.input = "CancelPending";
	limen::io::input( relay, m );
	b.at( 100.0 ); b.at( 102.0 );
	EXPECT_EQ( b.log.size(), (size_t) 2 );
	m.input = "AddOutput"; m.parameter = limen::io::Parameter( "io.name renamed" );
	limen::io::input( relay, m );
	b.at( 102.0 );
	EXPECT_EQ( relay.getComponent<limen::io::Links>().name, limen::stl::string( "renamed" ) );
	EXPECT_TRUE( has( limen::io::targets( *b.state, "renamed" ), relay ) );
	EXPECT_TRUE( limen::io::find( *b.state, "relay", "" ).empty() ); // the old name no longer matches; its class, the entity name, still does
})

// a Dark link is a link: flavour as relation, object id as target, the relation's data like TPath's speed; a broadcast delivers its message with the sender's id
TEST(IO_ADarkLinkIsALinkAndABroadcastDeliversItsMessage, {
	Bench b( 0x10A00007 );
	// as the importer writes them: an object id, links by flavour to ids, TPath data
	auto& button = b.make( "button", R"({ "io": { "id": 10, "links": [
		{ "relation": "SwitchLink", "target": "#11" },
		{ "relation": "TPath", "target": "#12", "data": { "speed": 1.5, "pause": 0.25 } }
	] } })" );
	auto& door = b.make( "door", R"({ "io": { "id": 11 } })" );
	auto& point = b.make( "point", R"({ "io": { "id": 12 } })" );
	EXPECT_EQ( button.getComponent<limen::io::Links>().links.size(), (size_t) 2 );
	const auto paths = limen::io::linksOf( button, "tpath" );
	EXPECT_EQ( paths.size(), (size_t) 1 );
	if ( !paths.empty() ) EXPECT_EQ( paths[0]->target, limen::stl::string( "#12" ) );
	limen::stl::string heard, from;
	limen::io::declare( door, limen::io::Input{ "TurnOn", limen::io::Kind::NONE, "", [&]( limen::Entity&, const limen::io::Message& m ) { heard = m.input; from = m.from; } } );
	int pointed = 0;
	limen::io::declare( point, limen::io::Input{ "TurnOn", limen::io::Kind::NONE, "", [&]( limen::Entity&, const limen::io::Message& ) { ++pointed; } } );
	limen::io::broadcast( button, { "ControlDevice", "SwitchLink" }, "TurnOn" );
	b.at( 100.0 );
	EXPECT_EQ( heard, limen::stl::string( "TurnOn" ) );
	EXPECT_EQ( from, limen::stl::string( "test://io#10" ) ); // the sender's id
	EXPECT_EQ( pointed, 0 ); // not along TPath
	// an undeclared input is ignored
	limen::io::broadcast( button, { "SwitchLink" }, "Frobbed" );
	b.at( 100.0 );
	EXPECT_EQ( heard, limen::stl::string( "TurnOn" ) );
})

// a record holds link fire counts, pending sends restored once however often it is read, and runtime links; mail for an absent one is packed beside it
TEST(IO_ARecordKeepsItsCountsWhatWaitsAndItsLinks, {
	limen::stl::vector<uint8_t> bytes;
	{
		Bench b( 0x10A00008 );
		auto& relay = b.make( "relay", R"({ "io": { "id": 1, "links": [ { "relation": "OnA", "target": "sink", "data": { "input": "Hit", "parameter": "once", "times": 1 } }, { "relation": "OnB", "target": "sink", "data": { "input": "Hit", "parameter": "late", "delay": 2 } } ] } })" );
		b.make( "sink", R"({ "io": { "name": "sink" } })" );
		limen::io::fire( relay, "OnA" );
		limen::io::fire( relay, "OnB" );
		limen::io::addOutput( relay, "OnC sink:Hit:added" );
		b.at( 100.5 );
		EXPECT_TRUE( limen::io::dirty( relay ) );
		limen::record::Writer writer;
		limen::io::pack( relay, writer );
		bytes = writer.data();
	}
	Bench b( 0x10A00009 );
	auto& relay = b.make( "relay", R"({ "io": { "id": 1, "links": [ { "relation": "OnA", "target": "sink", "data": { "input": "Hit", "parameter": "once", "times": 1 } }, { "relation": "OnB", "target": "sink", "data": { "input": "Hit", "parameter": "late", "delay": 2 } } ] } })" );
	auto& sink = b.make( "sink", R"({ "io": { "name": "sink" } })" );
	b.logs( sink, "Hit" );
	EXPECT_FALSE( limen::io::dirty( relay ) );
	for ( int i = 0; i < 2; ++i ) { limen::record::Reader reader( bytes ); limen::io::unpack( relay, reader ); EXPECT_TRUE( reader.ok() ); }
	const auto& links = relay.getComponent<limen::io::Links>();
	EXPECT_EQ( links.links.size(), (size_t) 3 );
	EXPECT_EQ( links.fired.size() > 0 ? links.fired[0] : -1, 1 );
	EXPECT_EQ( b.state->queue.size(), (size_t) 1 ); // once
	limen::io::fire( relay, "OnA" ); // spent
	limen::io::fire( relay, "OnC" );
	b.at( 100.0 );
	EXPECT_EQ( b.log.size(), (size_t) 1 );
	b.at( 101.6 );
	EXPECT_EQ( b.log.size(), (size_t) 2 ); // the one with 1.5 s left
	if ( b.log.size() == 2 ) { EXPECT_EQ( b.log[0], limen::stl::string( "sink:Hit=added" ) ); EXPECT_EQ( b.log[1], limen::stl::string( "sink:Hit=late" ) ); }

	// mail beside the record of an absent one
	limen::io::fire( relay, "OnZ" );
	limen::io::Message m; m.input = "Hit"; m.parameter = limen::io::Parameter( "boxed" );
	limen::io::Pending letter; letter.serial = 12345; letter.message = m;
	b.state->mail["test://io#5"].emplace_back( letter );
	limen::record::Writer writer;
	EXPECT_TRUE( limen::io::packMail( *b.state, "test://io#5", writer ) );
	b.state->mail.clear();
	auto& five = b.make( "five", R"({ "io": { "id": 5 } })" );
	b.logs( five, "Hit" );
	limen::record::Reader reader( writer.data() );
	limen::io::unpack( five, reader );
	b.at( 101.7 );
	EXPECT_EQ( b.log.size(), (size_t) 3 );
	if ( b.log.size() == 3 ) EXPECT_EQ( b.log[2], limen::stl::string( "five:Hit=boxed" ) );

	// as a region stores it: a captured and settled record, with mail beside the record of one that is away
	limen::io::addOutput( relay, "OnD sink:Hit:recorded:5" );
	limen::io::fire( relay, "OnD" );
	const auto capture = limen::record::capture( relay, pod::Transform<>{} );
	EXPECT_TRUE( capture.kind == limen::record::Kind::DIRTY );
	limen::record::Writer more;
	letter.serial = 54321; letter.message.parameter = limen::io::Parameter( "beside" );
	b.state->mail["test://io#6"].emplace_back( letter );
	EXPECT_TRUE( limen::io::packMail( *b.state, "test://io#6", more ) );
	const auto recorded = limen::record::withSection( capture.bytes, limen::io::section(), more.data() );
	auto& copy = b.make( "copy", R"({ "io": { "id": 6 } })" );
	b.logs( copy, "Hit" );
	EXPECT_TRUE( limen::record::settle( copy, recorded ) );
	EXPECT_EQ( copy.getComponent<limen::io::Links>().links.size(), (size_t) 4 ); // its links as captured
	b.at( 101.8 );
	EXPECT_EQ( b.log.size(), (size_t) 4 );
	if ( b.log.size() == 4 ) EXPECT_EQ( b.log[3], limen::stl::string( "copy:Hit=beside" ) );
	EXPECT_TRUE( limen::record::withSection( {}, limen::io::section(), more.data() ).size() > more.size() ); // a record of only that section
})

// a link in an older file's form reads as a link and writes in the current form
TEST(IO_OlderConnectionsReadAsLinks, {
	limen::io::Link link;
	EXPECT_TRUE( limen::io::linkOf( json( R"({ "output": "OnTrigger", "target": "door1", "input": "Open", "parameter": "", "delay": 0.5, "times": -1 })" ), link ) );
	EXPECT_EQ( link.relation, limen::stl::string( "OnTrigger" ) ); EXPECT_EQ( link.input, limen::stl::string( "Open" ) ); EXPECT_FLOAT_EQ( link.delay, 0.5f ); EXPECT_EQ( link.times, -1 );
	const auto written = limen::io::jsonOf( link );
	EXPECT_EQ( written["data"]["input"].as<limen::stl::string>( "" ), limen::stl::string( "Open" ) );
	EXPECT_FALSE( written["data"].contains( "times" ) );
	limen::io::Link again;
	EXPECT_TRUE( limen::io::linkOf( written, again ) );
	EXPECT_TRUE( again == link );
	EXPECT_TRUE( limen::io::linkOf( json( R"({ "flavor": "TPath", "target_node": "pt", "target_id": 12, "speed": 2, "pause": 0.5 })" ), link ) );
	EXPECT_EQ( link.target, limen::stl::string( "#12" ) ); // its speed and pause belong to the path node, the importer's job
	EXPECT_FALSE( limen::io::linkOf( json( R"({ "target": "x" })" ), link ) );
})

// the scene starts once its members are loaded, waiting its patience for one that is not; a frozen one (a stowed item: its queued loads wait
// for it to thaw) does not hold it
TEST(IO_TheStartWaitsForWhatIsLoadingButNotForWhatIsFrozen, {
	Bench b( 0x10A00031 );
	auto& item = b.make( "item", R"({ "io": { "name": "item" } })" );
	auto& load = item.getComponent<limen::ObjectBehavior::State>().system.load;
	load.total = 1; load.progress = 0; // (its script not yet read)
	bool started = false;
	limen::io::atStart( item, [&]( limen::Entity& ) { started = true; } );
	b.at( 100.0 ); b.at( 101.0 );
	EXPECT_FALSE( started ); // loading, and its patience not out
	item.freeze( true );
	b.at( 101.5 );
	EXPECT_TRUE( started );
	item.freeze( false );
})
