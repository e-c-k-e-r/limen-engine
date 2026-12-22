// a text message on a test clock (`test TextMessage`): what shows it, and its output when shown
#include "behavior.h"
#include <limen/engine/description/description.h>
#include "../logic/behavior.h"
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/utils/serialize/serializer.h>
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
