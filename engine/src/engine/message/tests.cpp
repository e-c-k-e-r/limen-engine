// a text message on a test clock (`test TextMessage`): what shows it, and its output when shown
#include "behavior.h"
#include <limen/engine/description/description.h>
#include "../logic/behavior.h"
#include <limen/engine/io/io.h>
#include <limen/engine/record/record.h>
#include <limen/engine/object/object.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/ext/json/json.h>
#include <limen/utils/tests/tests.h>
#include <limen/utils/io/fmt.h>

#include <algorithm>
#include <memory>

namespace {
	ext::json::Value json( const limen::stl::string& text ) { ext::json::Value v; ext::json::decode( v, text ); return v; }
	// its OnShowMessage linked to the sink, which logs its parameters
	const char* SHOWN = R"({ "relation": "OnShowMessage", "target": "sink", "data": { "input": "Hit" } })";

	struct Bench {
		size_t key;
		double clock = 100.0;
		limen::io::State* state;
		limen::stl::vector<std::unique_ptr<limen::Object>> entities;
		limen::stl::vector<limen::stl::string> log;
		size_t activator = 0;

		explicit Bench( size_t key ) : key( key ), state( limen::io::stateOf( key ) ) {
			state->clock = &clock;
			auto& sink = make( "sink", R"({ "io": { "name": "sink" } })", {} );
			limen::io::declare( sink, limen::io::Input{ "Hit", limen::io::Kind::STRING, "", [this]( limen::Entity&, const limen::io::Message& m ) { log.emplace_back( m.parameter.text ); activator = m.activator; } } );
			limen::io::declare( sink, limen::io::Input{ "TurnOn", limen::io::Kind::NONE, "", [this]( limen::Entity&, const limen::io::Message& ) { log.emplace_back( "TurnOn" ); } } );
		}
		~Bench() { for ( auto& e : entities ) limen::io::detach( *e ); entities.clear(); limen::io::forget( key ); }
		limen::Object& make( const char* name, const limen::stl::string& description, std::initializer_list<const char*> behaviors ) {
			auto& e = *entities.emplace_back( std::make_unique<limen::Object>() );
			e.setUid();
			e.setName( name );
			limen::description::describe( e, json( description ) );
			e.getComponent<limen::io::Links>().scope = limen::io::scopeOf( "test://message" );
			limen::io::attach( e, key );
			for ( const char* behavior : behaviors ) limen::instantiator::attach( behavior, e );
			static const std::pair<const char*, void (*)( limen::Object& )> classes[] = {
				{ "TextMessageBehavior", &limen::TextMessageBehavior::initialize }, { "RelayBehavior", &limen::RelayBehavior::initialize },
				{ "LogBehavior", &limen::LogBehavior::initialize },
			};
			for ( const char* behavior : behaviors ) for ( const auto& [ named, initialize ] : classes ) if ( limen::stl::string( behavior ) == named ) initialize( e );
			return e;
		}
		void send( limen::Object& e, const char* input, size_t by = 0 ) {
			limen::io::Message m; m.input = input; m.activator = by;
			limen::io::input( e, m );
			limen::io::tick( *state );
		}
		size_t count( const char* entry ) const { return std::count( log.begin(), log.end(), limen::stl::string( entry ) ); }
	};
}

// Display shows it: OnShowMessage with its text, the activator passed on; its properties are its description's
TEST(TextMessage_DisplayFiresItsTextWithWhatBeganIt, {
	Bench b( 0x7E570001 );
	auto& t = b.make( "t", FMT_FORMAT( R"({{ "io": {{ "name": "t", "links": [ {} ] }}, "textMessage": {{ "text": "Processing code to open door.", "time": 3, "colour": [ 1, 0.5, 0 ] }} }})", SHOWN ), { "TextMessageBehavior" } );
	const auto& m = t.getComponent<limen::TextMessageBehavior::State>();
	EXPECT_NEAR( m.time, 3.0f, 0.0f );
	EXPECT_NEAR( m.colour.y, 0.5f, 0.0f );
	EXPECT_FALSE( m.use );
	b.send( t, "Display", 4242 );
	EXPECT_EQ( b.count( "Processing code to open door." ), (size_t) 1 );
	EXPECT_EQ( b.activator, (size_t) 4242 );
	EXPECT_TRUE( limen::io::takes( t, "Display" ) );
	EXPECT_FALSE( limen::io::takes( t, "TurnOn" ) ); // no signals: not a Dark one
})
// a Dark one with link signals: TurnOn shows it; a use shows it only with `use` set
TEST(TextMessage_ADarkOneIsShownByTurnOnAndByAUseWhenUseIsSet, {
	Bench b( 0x7E570002 );
	auto& dark = b.make( "dark", FMT_FORMAT( R"({{ "io": {{ "name": "dark", "signals": [ "SwitchLink" ], "links": [ {} ] }}, "textMessage": {{ "text": "Poweroff" }} }})", SHOWN ), { "TextMessageBehavior" } );
	b.send( dark, "TurnOn" );
	EXPECT_EQ( b.count( "Poweroff" ), (size_t) 1 );
	EXPECT_FALSE( limen::io::takes( dark, "Use" ) ); // a use is the entity's OnUse
	b.send( dark, "Use" );
	EXPECT_EQ( b.count( "Poweroff" ), (size_t) 1 );
	auto& used = b.make( "used", FMT_FORMAT( R"({{ "io": {{ "name": "used", "links": [ {} ] }}, "textMessage": {{ "text": "frobbed", "use": true }} }})", SHOWN ), { "TextMessageBehavior" } );
	limen::io::use( used, 77 );
	limen::io::tick( *b.state );
	EXPECT_EQ( b.count( "frobbed" ), (size_t) 1 );
	EXPECT_EQ( b.activator, (size_t) 77 );
})
// two classes on one entity each take a TurnOn, in declaration order: a Dark object of two scripts, a forwarding relay and a message
TEST(TextMessage_StackedWithARelayBothTakeOneTurnOn, {
	Bench b( 0x7E570003 );
	auto& both = b.make( "both", FMT_FORMAT( R"({{ "io": {{ "name": "both", "signals": [ "SwitchLink" ], "links": [ {}, {{ "relation": "SwitchLink", "target": "sink" }} ] }}, "relay": {{ "forward": true, "refire": "fast" }}, "textMessage": {{ "text": "both" }} }})", SHOWN ), { "RelayBehavior", "TextMessageBehavior" } );
	b.send( both, "TurnOn" );
	EXPECT_EQ( b.count( "TurnOn" ), (size_t) 1 ); // the relay's, forwarded
	EXPECT_EQ( b.count( "both" ), (size_t) 1 ); // the message's
	EXPECT_EQ( b.log.size(), (size_t) 2 );
	if ( b.log.size() == 2 ) EXPECT_EQ( b.log[0], limen::stl::string( "TurnOn" ) ); // the relay declared first
})

// a log is played by Play once by its id (the scene's quest bit log:<id>, whichever entity holds it: two rooms of one e-mail); one with no id each
// time; a Dark one by TurnOn; a use plays one with `use` (one it `take`s is gone after: a scene's entity, not these)
TEST(Log_ItIsPlayedOnceByItsIdWhoeverHoldsIt, {
	Bench b( 0x7E570009 );
	const char* PLAYED = R"({ "relation": "OnPlay", "target": "sink", "data": { "input": "Hit", "parameter": "played" } })";
	auto& a = b.make( "a", FMT_FORMAT( R"({{ "io": {{ "name": "a", "links": [ {} ] }}, "log": {{ "id": "Em0201", "title": "POLITO", "text": "Move it!" }} }})", PLAYED ), { "LogBehavior" } );
	auto& twin = b.make( "twin", FMT_FORMAT( R"({{ "io": {{ "name": "twin", "signals": [ "SwitchLink" ], "links": [ {} ] }}, "log": {{ "id": "Em0201" }} }})", PLAYED ), { "LogBehavior" } );
	auto& each = b.make( "each", FMT_FORMAT( R"({{ "io": {{ "name": "each", "links": [ {} ] }}, "log": {{ "text": "again" }} }})", PLAYED ), { "LogBehavior" } );
	auto& disc = b.make( "disc", FMT_FORMAT( R"({{ "io": {{ "name": "disc", "links": [ {} ] }}, "log": {{ "id": "Log0201", "use": true }} }})", PLAYED ), { "LogBehavior" } );
	EXPECT_EQ( a.getComponent<limen::LogBehavior::State>().title, limen::stl::string( "POLITO" ) );
	b.send( a, "Play" );
	EXPECT_EQ( b.count( "played" ), (size_t) 1 );
	EXPECT_TRUE( limen::LogBehavior::played( a ) && limen::LogBehavior::played( twin ) );
	b.send( a, "Play" ); b.send( twin, "TurnOn" );
	EXPECT_EQ( b.count( "played" ), (size_t) 1 );
	b.send( each, "Play" ); b.send( each, "Play" );
	EXPECT_EQ( b.count( "played" ), (size_t) 3 );
	EXPECT_FALSE( limen::io::takes( a, "Use" ) );
	limen::io::use( disc, 77 );
	limen::io::tick( *b.state );
	EXPECT_EQ( b.count( "played" ), (size_t) 4 );
})

// the log book keeps a log once by its id, in the order they came, and its record carries them (a save, a level change)
TEST(Log_TheLogBookKeepsEachOnceAndItsRecordCarriesThem, {
	limen::Object self, again;
	auto& book = self.getComponent<limen::LogBookBehavior::State>();
	limen::LogBehavior::State e, l;
	e.id = "Em0206"; e.group = "Deck 2"; e.title = "POLITO 12.JUL.14\nre: Access to Deck 1\n"; e.text = "Get going!"; e.sound = "SND://vemails/english/em0206.wav"; e.seconds = 13.6f;
	l.id = "Log0202"; l.group = "Deck 2"; l.title = "DELACROIX 08.JUL.14\nre: Not ready\n";
	EXPECT_TRUE( limen::LogBookBehavior::add( self, e ) );
	EXPECT_TRUE( limen::LogBookBehavior::add( self, l ) );
	EXPECT_FALSE( limen::LogBookBehavior::add( self, e ) );
	EXPECT_EQ( book.entries.size(), (size_t) 2 );
	limen::record::Writer writer;
	book.pack( self, writer );
	auto& other = again.getComponent<limen::LogBookBehavior::State>();
	limen::record::Reader reader( writer.data() );
	other.unpack( again, reader );
	EXPECT_EQ( other.entries.size(), (size_t) 2 );
	if ( other.entries.size() != 2 ) return;
	EXPECT_TRUE( other.entries[0].id == "Em0206" && other.entries[0].group == "Deck 2" && other.entries[0].text == "Get going!" && other.entries[0].sound == e.sound );
	EXPECT_NEAR( other.entries[0].seconds, 13.6f, 1.0e-5f );
	EXPECT_TRUE( other.entries[1].id == "Log0202" && other.entries[1].title == l.title );
	EXPECT_FALSE( limen::LogBookBehavior::replay( again, 2 ) );
})
