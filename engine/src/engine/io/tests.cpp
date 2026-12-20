#include <uf/engine/io/io.h>
#include <uf/engine/description/description.h>
#include <uf/engine/object/object.h>
#include <uf/engine/record/record.h>
#include <uf/engine/record/entity.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/tests/tests.h>
#include <uf/utils/io/fmt.h>

#include <memory>

namespace {
	ext::json::Value json( const char* text ) { ext::json::Value v; ext::json::decode( v, uf::stl::string( text ) ); return v; }

	// a scene's I/O of its own (not the one running), on a clock of its own; what its entities are given, logged
	struct Bench {
		size_t key;
		double clock = 100.0;
		uf::io::State* state;
		uf::stl::vector<std::unique_ptr<uf::Object>> made;
		uf::stl::vector<uf::stl::string> log;

		explicit Bench( size_t key ) : key( key ), state( uf::io::stateOf( key ) ) { state->clock = &clock; }
		~Bench() { for ( auto& e : made ) uf::io::detach( *e ); made.clear(); uf::io::forget( key ); }
		// one said as its description says, in the file test://io (its ID's)
		uf::Object& make( const char* name, const char* description, bool attach = true ) {
			auto& e = *made.emplace_back( std::make_unique<uf::Object>() );
			e.setUid();
			e.setName( name );
			uf::description::describe( e, json( description ) );
			e.getComponent<uf::io::Links>().scope = uf::io::scopeOf( "test://io" );
			if ( attach ) uf::io::attach( e, key );
			return e;
		}
		// an input it logs ("name:Input=parameter"), of a kind
		void logs( uf::Object& e, const char* input, uf::io::Kind kind = uf::io::Kind::ANY ) {
			const uf::stl::string name = e.getName();
			uf::io::declare( e, uf::io::Input{ input, kind, "", [this, name]( uf::Entity&, const uf::io::Message& m ) {
				log.emplace_back( name + ":" + m.input + ( m.parameter.present() ? "=" + m.parameter.string() : uf::stl::string() ) );
			} } );
		}
		void at( double t ) { clock = t; uf::io::tick( *state ); }
		size_t uidOf( uf::Object& e ) { return e.getUid(); }
	};
	bool has( const uf::stl::vector<uf::Entity*>& found, const uf::Object& e ) { return std::find( found.begin(), found.end(), &e ) != found.end(); }
}

// a target is a name (any case, a trailing `*`), a class when no name is it, an ID ("#key" in the sender's file), or a special (`test IO`)
TEST(IO_ATargetIsANameAPatternAClassAnIDOrASpecial, {
	Bench b( 0x10A00001 );
	auto& a = b.make( "a", R"({ "io": { "name": "Door_A", "id": "1", "kind": "func_door" } })" );
	auto& c = b.make( "c", R"({ "io": { "name": "door_b", "id": "2", "kind": "func_door" } })" );
	auto& d = b.make( "d", R"({ "io": { "id": "3", "kind": "light" } })" );
	auto& s = *b.state;
	EXPECT_TRUE( has( uf::io::targets( s, "door_a" ), a ) );
	EXPECT_TRUE( has( uf::io::targets( s, "DOOR_A" ), a ) );
	EXPECT_EQ( uf::io::targets( s, "door_a" ).size(), (size_t) 1 );
	const auto pattern = uf::io::targets( s, "door_*" );
	EXPECT_EQ( pattern.size(), (size_t) 2 ); EXPECT_TRUE( has( pattern, a ) && has( pattern, c ) );
	EXPECT_EQ( uf::io::targets( s, "func_door" ).size(), (size_t) 2 ); // (no name is it: its class)
	EXPECT_TRUE( has( uf::io::targets( s, "Light" ), d ) );
	EXPECT_TRUE( has( uf::io::targets( s, "#3", &a ), d ) ); // (in a's file)
	EXPECT_TRUE( has( uf::io::targets( s, "test://io#2" ), c ) );
	EXPECT_EQ( uf::io::idOf( d ), uf::stl::string( "test://io#3" ) );
	EXPECT_TRUE( uf::io::byId( s, "test://io#1" ) == &a );
	EXPECT_TRUE( uf::io::byId( s, "#2" ) == &c ); // (any file's)
	uf::io::Message m; m.activator = c.getUid(); m.caller = d.getUid();
	EXPECT_TRUE( has( uf::io::targets( s, "!self", &a, m ), a ) );
	EXPECT_TRUE( has( uf::io::targets( s, "!activator", &a, m ), c ) );
	EXPECT_TRUE( has( uf::io::targets( s, "!CALLER", &a, m ), d ) );
	EXPECT_TRUE( uf::io::targets( s, "nothing" ).empty() );
	EXPECT_EQ( uf::io::find( s, "door*", "" ).size(), (size_t) 2 );
	EXPECT_EQ( uf::io::find( s, "", "func_door" ).size(), (size_t) 2 );
	EXPECT_EQ( uf::io::find( s, "door*", "light" ).size(), (size_t) 0 );
	a.getComponent<pod::Transform<>>().position = { 0, 0, 0 };
	c.getComponent<pod::Transform<>>().position = { 10, 0, 0 };
	EXPECT_EQ( uf::io::find( s, "", "func_door", { 0, 0, 0 }, 1.0f ).size(), (size_t) 1 ); // (within a metre of the origin: a)
	EXPECT_TRUE( has( uf::io::find( s, "", "func_door", { 9, 0, 0 }, 2.0f ), c ) );
})

// what a link delivers that is due now is given in the same tick (a chain of relays: not a tick a hop), up to the cap (a loop is not a hang); a later one
// in its time, those due at once in the order they were sent; a link of `times` fires so many times (`test IO`)
TEST(IO_DueNowIsGivenThisTickUpToACapAndDelaysInTheirOrder, {
	Bench b( 0x10A00002 );
	auto& r1 = b.make( "r1", R"({ "io": { "name": "r1", "links": [ { "relation": "OnTrigger", "target": "r2", "data": { "input": "Trigger" } } ] } })" );
	auto& r2 = b.make( "r2", R"({ "io": { "name": "r2", "links": [ { "relation": "OnTrigger", "target": "r3", "data": { "input": "Hit", "parameter": "chain" } } ] } })" );
	auto& r3 = b.make( "r3", R"({ "io": { "name": "r3" } })" );
	uf::io::declare( r2, uf::io::Input{ "trigger", uf::io::Kind::ANY, "", []( uf::Entity& self, const uf::io::Message& m ) { uf::io::fire( self, "OnTrigger", {}, m.activator ); } } );
	b.logs( r3, "Hit" );
	uf::io::fire( r1, "OnTrigger", {}, r1.getUid() );
	b.at( 100.0 );
	EXPECT_EQ( b.log.size(), (size_t) 1 );
	if ( !b.log.empty() ) EXPECT_EQ( b.log[0], uf::stl::string( "r3:Hit=chain" ) );

	// a loop: bounded by the cap, what is left goes on next tick
	auto& loop = b.make( "loop", R"({ "io": { "name": "loop", "links": [ { "relation": "OnTrigger", "target": "!self", "data": { "input": "Again" } } ] } })" );
	int times = 0;
	uf::io::declare( loop, uf::io::Input{ "Again", uf::io::Kind::ANY, "", [&times]( uf::Entity& self, const uf::io::Message& ) { ++times; uf::io::fire( self, "OnTrigger" ); } } );
	b.state->cap = 5;
	uf::io::fire( loop, "OnTrigger" );
	b.at( 100.0 );
	EXPECT_EQ( times, 5 );
	b.at( 100.0 );
	EXPECT_EQ( times, 10 );
	uf::io::removeLinks( loop, "OnTrigger" );
	b.at( 100.0 );
	b.state->cap = 1024;

	// delays: in their time, those at once in order; times: so many
	b.log.clear();
	auto& late = b.make( "late", R"({ "io": { "links": [
		{ "relation": "OnTrigger", "target": "r3", "data": { "input": "Hit", "parameter": "half", "delay": 0.5 } },
		{ "relation": "OnTrigger", "target": "r3", "data": { "input": "Hit", "parameter": "fifth1", "delay": 0.2 } },
		{ "relation": "onTRIGGER", "target": "r3", "data": { "input": "Hit", "parameter": "fifth2", "delay": "0.2" } },
		{ "relation": "OnTrigger", "target": "r3", "data": { "input": "Hit", "parameter": "once", "times": 1 } }
	] } })" );
	uf::io::fire( late, "OnTrigger" );
	uf::io::fire( late, "OnTrigger" );
	b.at( 100.1 );
	EXPECT_EQ( b.log.size(), (size_t) 1 ); // (once, not twice)
	b.at( 100.3 );
	EXPECT_EQ( b.log.size(), (size_t) 5 );
	if ( b.log.size() >= 5 ) { EXPECT_EQ( b.log[1], uf::stl::string( "r3:Hit=fifth1" ) ); EXPECT_EQ( b.log[2], uf::stl::string( "r3:Hit=fifth2" ) ); EXPECT_EQ( b.log[3], uf::stl::string( "r3:Hit=fifth1" ) ); }
	b.at( 100.6 );
	EXPECT_EQ( b.log.size(), (size_t) 7 );
	if ( b.log.size() == 7 ) EXPECT_EQ( b.log[6], uf::stl::string( "r3:Hit=half" ) );
	EXPECT_EQ( late.getComponent<uf::io::Links>().fired[3], 1 );
})

// a parameter is made the kind its input says (Source's strings read as numbers; any: as it was said, with who sent it); a link that says none gives
// its output's (`test IO`)
TEST(IO_AParameterIsTheKindItsInputSays, {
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
	uf::io::declare( sink, uf::io::Input{ "Speed", uf::io::Kind::FLOAT, "", [&]( uf::Entity&, const uf::io::Message& m ) { speed = m.parameter.kind == uf::io::Kind::FLOAT ? m.parameter.number : -2.0f; } } );
	uf::io::declare( sink, uf::io::Input{ "Place", uf::io::Kind::VECTOR, "", [&]( uf::Entity&, const uf::io::Message& m ) { place = m.parameter.vector; } } );
	uf::stl::string heard;
	uf::io::declare( old, uf::io::Input{ "Hit", uf::io::Kind::ANY, "", [&]( uf::Entity&, const uf::io::Message& m ) { heard = m.input + "=" + m.parameter.string() + ( m.caller == source.getUid() ? " from source" : "" ); } } );
	uf::io::fire( source, "OnA" );
	b.at( 100.0 );
	EXPECT_FLOAT_EQ( speed, 0.5f );
	EXPECT_FLOAT_EQ( place.y, 2.0f ); EXPECT_FLOAT_EQ( place.z, 3.0f );
	EXPECT_EQ( heard, uf::stl::string( "Hit=x from source" ) );
	uf::io::fire( source, "OutValue", uf::io::Parameter::of( (int32_t) 7 ) );
	b.at( 100.0 );
	EXPECT_FLOAT_EQ( speed, 7.0f );
})

// what is sent to an ID that is not here is kept for it and given when it is made (and ready); one taken out (a region's) gets what is sent to its
// name too (`test IO`)
TEST(IO_WhatIsSentToOneNotHereIsGivenWhenItIsMade, {
	Bench b( 0x10A00004 );
	auto& source = b.make( "source", R"({ "io": { "links": [ { "relation": "OnA", "target": "#7", "data": { "input": "Hit", "parameter": "mail" } }, { "relation": "OnB", "target": "named", "data": { "input": "Hit", "parameter": "named" } } ] } })" );
	uf::io::fire( source, "OnA" );
	b.at( 100.0 );
	EXPECT_EQ( b.state->mail.count( "test://io#7" ), (size_t) 1 );
	auto& seven = b.make( "seven", R"({ "io": { "id": 7, "name": "named" } })", false );
	b.logs( seven, "Hit" );
	uf::io::attach( seven, b.key );
	EXPECT_EQ( b.state->mail.count( "test://io#7" ), (size_t) 0 );
	b.at( 100.1 );
	EXPECT_EQ( b.log.size(), (size_t) 1 );
	if ( !b.log.empty() ) EXPECT_EQ( b.log[0], uf::stl::string( "seven:Hit=mail" ) );
	// taken out: what its name is sent waits for it
	uf::io::away( seven );
	EXPECT_FALSE( uf::io::attached( seven ) );
	uf::io::fire( source, "OnB" );
	b.at( 100.2 );
	EXPECT_EQ( b.log.size(), (size_t) 1 );
	uf::io::attach( seven, b.key );
	b.at( 100.3 );
	EXPECT_EQ( b.log.size(), (size_t) 2 );
	if ( b.log.size() == 2 ) EXPECT_EQ( b.log[1], uf::stl::string( "seven:Hit=named" ) );
})

// what links to it: by its name, its ID, a pattern; and what its map says links to it from what is not here (Dark's incoming) (`test IO`)
TEST(IO_WhatLinksToItIsKnown, {
	Bench b( 0x10A00005 );
	auto& target = b.make( "target", R"({ "io": { "name": "Gate", "id": 20, "from": [ { "relation": "SwitchLink", "target": "#99" } ] } })" );
	b.make( "byName", R"({ "io": { "links": [ { "relation": "OnA", "target": "gate", "data": { "input": "Open" } } ] } })" );
	b.make( "byId", R"({ "io": { "links": [ { "relation": "SwitchLink", "target": "#20" } ] } })" );
	b.make( "byPattern", R"({ "io": { "links": [ { "relation": "OnB", "target": "ga*", "data": { "input": "Close" } } ] } })" );
	b.make( "other", R"({ "io": { "links": [ { "relation": "OnA", "target": "elsewhere", "data": { "input": "Open" } } ] } })" );
	auto all = uf::io::incoming( target );
	EXPECT_EQ( all.size(), (size_t) 4 );
	auto switches = uf::io::incoming( target, "switchlink" );
	EXPECT_EQ( switches.size(), (size_t) 2 );
	size_t away = 0; for ( auto& l : switches ) away += l.source == nullptr && l.from == "test://io#99";
	EXPECT_EQ( away, (size_t) 1 );
})

// AddOutput "OnX target:input:parameter:delay:times" is a link made; "key value" a property set; FireUser fires OnUser; CancelPending takes back
// what it sent that waits (`test IO`)
TEST(IO_TheEngineInputsEveryEntityTakes, {
	Bench b( 0x10A00006 );
	auto& relay = b.make( "relay", R"({ "io": { "name": "relay", "links": [ { "relation": "OnUser2", "target": "sink", "data": { "input": "Hit", "parameter": "user2" } }, { "relation": "OnLate", "target": "sink", "data": { "input": "Hit", "delay": 1 } } ] } })" );
	auto& sink = b.make( "sink", R"({ "io": { "name": "sink" } })" );
	b.logs( sink, "Hit" );
	uf::io::Message m; m.input = "AddOutput"; m.parameter = uf::io::Parameter( "OnFoo sink:Hit:added:0:1" );
	uf::io::input( relay, m );
	m.input = "fireuser2"; m.parameter = {};
	uf::io::input( relay, m );
	b.at( 100.0 );
	EXPECT_EQ( relay.getComponent<uf::io::Links>().links.size(), (size_t) 3 );
	uf::io::fire( relay, "OnFoo" ); uf::io::fire( relay, "OnFoo" );
	b.at( 100.0 );
	EXPECT_EQ( b.log.size(), (size_t) 2 );
	if ( b.log.size() == 2 ) { EXPECT_EQ( b.log[0], uf::stl::string( "sink:Hit=user2" ) ); EXPECT_EQ( b.log[1], uf::stl::string( "sink:Hit=added" ) ); }
	uf::io::fire( relay, "OnLate" );
	m.input = "CancelPending";
	uf::io::input( relay, m );
	b.at( 100.0 ); b.at( 102.0 );
	EXPECT_EQ( b.log.size(), (size_t) 2 );
	m.input = "AddOutput"; m.parameter = uf::io::Parameter( "io.name renamed" );
	uf::io::input( relay, m );
	b.at( 102.0 );
	EXPECT_EQ( relay.getComponent<uf::io::Links>().name, uf::stl::string( "renamed" ) );
	EXPECT_TRUE( has( uf::io::targets( *b.state, "renamed" ), relay ) );
	EXPECT_TRUE( uf::io::find( *b.state, "relay", "" ).empty() ); // (its old name is not it: its class still is, which is its entity's name)
})

// a Dark link is a link: its flavour the relation, an object's ID the target, its data the relation's (TPath's speed); a broadcast along it delivers
// the message, with its sender's ID (`test IO`)
TEST(IO_ADarkLinkIsALinkAndABroadcastDeliversItsMessage, {
	Bench b( 0x10A00007 );
	// (as its importer says them: an object's ID, its links by flavour to IDs, a TPath's data)
	auto& button = b.make( "button", R"({ "io": { "id": 10, "links": [
		{ "relation": "SwitchLink", "target": "#11" },
		{ "relation": "TPath", "target": "#12", "data": { "speed": 1.5, "pause": 0.25 } }
	] } })" );
	auto& door = b.make( "door", R"({ "io": { "id": 11 } })" );
	auto& point = b.make( "point", R"({ "io": { "id": 12 } })" );
	EXPECT_EQ( button.getComponent<uf::io::Links>().links.size(), (size_t) 2 );
	const auto paths = uf::io::linksOf( button, "tpath" );
	EXPECT_EQ( paths.size(), (size_t) 1 );
	if ( !paths.empty() ) EXPECT_EQ( paths[0]->target, uf::stl::string( "#12" ) );
	uf::stl::string heard, from;
	uf::io::declare( door, uf::io::Input{ "TurnOn", uf::io::Kind::NONE, "", [&]( uf::Entity&, const uf::io::Message& m ) { heard = m.input; from = m.from; } } );
	int pointed = 0;
	uf::io::declare( point, uf::io::Input{ "TurnOn", uf::io::Kind::NONE, "", [&]( uf::Entity&, const uf::io::Message& ) { ++pointed; } } );
	uf::io::broadcast( button, { "ControlDevice", "SwitchLink" }, "TurnOn" );
	b.at( 100.0 );
	EXPECT_EQ( heard, uf::stl::string( "TurnOn" ) );
	EXPECT_EQ( from, uf::stl::string( "test://io#10" ) ); // (its sender's ID)
	EXPECT_EQ( pointed, 0 ); // (not along TPath)
	// what says no input it takes is nothing to it (no script hears it as it did)
	uf::io::broadcast( button, { "SwitchLink" }, "Frobbed" );
	b.at( 100.0 );
	EXPECT_EQ( heard, uf::stl::string( "TurnOn" ) );
})

// what a record keeps of it: how many times its links fired, what it sent that waits (given back once, however often its record is), the links it
// was given while it ran; and what was sent to one not here (`test IO`)
TEST(IO_ARecordKeepsItsCountsWhatWaitsAndItsLinks, {
	uf::stl::vector<uint8_t> bytes;
	{
		Bench b( 0x10A00008 );
		auto& relay = b.make( "relay", R"({ "io": { "id": 1, "links": [ { "relation": "OnA", "target": "sink", "data": { "input": "Hit", "parameter": "once", "times": 1 } }, { "relation": "OnB", "target": "sink", "data": { "input": "Hit", "parameter": "late", "delay": 2 } } ] } })" );
		b.make( "sink", R"({ "io": { "name": "sink" } })" );
		uf::io::fire( relay, "OnA" );
		uf::io::fire( relay, "OnB" );
		uf::io::addOutput( relay, "OnC sink:Hit:added" );
		b.at( 100.5 );
		EXPECT_TRUE( uf::io::dirty( relay ) );
		uf::record::Writer writer;
		uf::io::pack( relay, writer );
		bytes = writer.data();
	}
	Bench b( 0x10A00009 );
	auto& relay = b.make( "relay", R"({ "io": { "id": 1, "links": [ { "relation": "OnA", "target": "sink", "data": { "input": "Hit", "parameter": "once", "times": 1 } }, { "relation": "OnB", "target": "sink", "data": { "input": "Hit", "parameter": "late", "delay": 2 } } ] } })" );
	auto& sink = b.make( "sink", R"({ "io": { "name": "sink" } })" );
	b.logs( sink, "Hit" );
	EXPECT_FALSE( uf::io::dirty( relay ) );
	for ( int i = 0; i < 2; ++i ) { uf::record::Reader reader( bytes ); uf::io::unpack( relay, reader ); EXPECT_TRUE( reader.ok() ); }
	const auto& links = relay.getComponent<uf::io::Links>();
	EXPECT_EQ( links.links.size(), (size_t) 3 );
	EXPECT_EQ( links.fired.size() > 0 ? links.fired[0] : -1, 1 );
	EXPECT_EQ( b.state->queue.size(), (size_t) 1 ); // (once)
	uf::io::fire( relay, "OnA" ); // (spent)
	uf::io::fire( relay, "OnC" );
	b.at( 100.0 );
	EXPECT_EQ( b.log.size(), (size_t) 1 );
	b.at( 101.6 );
	EXPECT_EQ( b.log.size(), (size_t) 2 ); // (what waited 1.5 s more)
	if ( b.log.size() == 2 ) { EXPECT_EQ( b.log[0], uf::stl::string( "sink:Hit=added" ) ); EXPECT_EQ( b.log[1], uf::stl::string( "sink:Hit=late" ) ); }

	// mail, beside the record of one not here
	uf::io::fire( relay, "OnZ" );
	uf::io::Message m; m.input = "Hit"; m.parameter = uf::io::Parameter( "boxed" );
	uf::io::Pending kept; kept.serial = 12345; kept.message = m;
	b.state->mail["test://io#5"].emplace_back( kept );
	uf::record::Writer writer;
	EXPECT_TRUE( uf::io::packMail( *b.state, "test://io#5", writer ) );
	b.state->mail.clear();
	auto& five = b.make( "five", R"({ "io": { "id": 5 } })" );
	b.logs( five, "Hit" );
	uf::record::Reader reader( writer.data() );
	uf::io::unpack( five, reader );
	b.at( 101.7 );
	EXPECT_EQ( b.log.size(), (size_t) 3 );
	if ( b.log.size() == 3 ) EXPECT_EQ( b.log[2], uf::stl::string( "five:Hit=boxed" ) );

	// as a region keeps it: its record (captured, settled), with mail put beside the record of one that is away
	uf::io::addOutput( relay, "OnD sink:Hit:recorded:5" );
	uf::io::fire( relay, "OnD" );
	const auto capture = uf::record::capture( relay, pod::Transform<>{} );
	EXPECT_TRUE( capture.kind == uf::record::Kind::DIRTY );
	uf::record::Writer more;
	kept.serial = 54321; kept.message.parameter = uf::io::Parameter( "beside" );
	b.state->mail["test://io#6"].emplace_back( kept );
	EXPECT_TRUE( uf::io::packMail( *b.state, "test://io#6", more ) );
	const auto recorded = uf::record::withSection( capture.bytes, uf::io::section(), more.data() );
	auto& copy = b.make( "copy", R"({ "io": { "id": 6 } })" );
	b.logs( copy, "Hit" );
	EXPECT_TRUE( uf::record::settle( copy, recorded ) );
	EXPECT_EQ( copy.getComponent<uf::io::Links>().links.size(), (size_t) 4 ); // (its links, as they were when it was captured)
	b.at( 101.8 );
	EXPECT_EQ( b.log.size(), (size_t) 4 );
	if ( b.log.size() == 4 ) EXPECT_EQ( b.log[3], uf::stl::string( "copy:Hit=beside" ) );
	EXPECT_TRUE( uf::record::withSection( {}, uf::io::section(), more.data() ).size() > more.size() ); // (a record of only it)
})

// a link said as an older file says it is read as one, and written as a link (`test IO`)
TEST(IO_OlderConnectionsReadAsLinks, {
	uf::io::Link link;
	EXPECT_TRUE( uf::io::linkOf( json( R"({ "output": "OnTrigger", "target": "door1", "input": "Open", "parameter": "", "delay": 0.5, "times": -1 })" ), link ) );
	EXPECT_EQ( link.relation, uf::stl::string( "OnTrigger" ) ); EXPECT_EQ( link.input, uf::stl::string( "Open" ) ); EXPECT_FLOAT_EQ( link.delay, 0.5f ); EXPECT_EQ( link.times, -1 );
	const auto written = uf::io::jsonOf( link );
	EXPECT_EQ( written["data"]["input"].as<uf::stl::string>( "" ), uf::stl::string( "Open" ) );
	EXPECT_FALSE( written["data"].contains( "times" ) );
	uf::io::Link again;
	EXPECT_TRUE( uf::io::linkOf( written, again ) );
	EXPECT_TRUE( again == link );
	EXPECT_TRUE( uf::io::linkOf( json( R"({ "flavor": "TPath", "target_node": "pt", "target_id": 12, "speed": 2, "pause": 0.5 })" ), link ) );
	EXPECT_EQ( link.target, uf::stl::string( "#12" ) ); // its speed and pause are the path node's (the importer's)
	EXPECT_FALSE( uf::io::linkOf( json( R"({ "target": "x" })" ), link ) );
})
