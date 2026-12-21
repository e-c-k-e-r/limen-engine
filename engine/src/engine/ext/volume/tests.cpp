// `test Volume`: triggers, filters, health and volume effects on a private I/O clock
#include "behavior.h"
#include <uf/engine/description/description.h>
#include <uf/engine/io/io.h>
#include <uf/engine/damage/damage.h>
#include <uf/engine/object/object.h>
#include <uf/engine/instantiator/instantiator.h>
#include <uf/engine/record/entity.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/tests/tests.h>
#include <uf/utils/io/fmt.h>

#include <algorithm>
#include <memory>

namespace {
	ext::json::Value json( const uf::stl::string& text ) { ext::json::Value v; ext::json::decode( v, text ); return v; }
	// each output linked to the sink, logged by name
	uf::stl::string linked( std::initializer_list<const char*> outputs ) {
		uf::stl::string links;
		for ( const char* output : outputs ) links += FMT_FORMAT( "{}{{ \"relation\": \"{}\", \"target\": \"sink\", \"data\": {{ \"input\": \"Hit\", \"parameter\": \"{}\" }} }}", links.empty() ? "" : ", ", output, output );
		return links;
	}
	uf::stl::string trigger( const char* name, const char* keys, const char* also = "" ) {
		return FMT_FORMAT( R"({{ "io": {{ "name": "{}", "links": [ {} ] }}, "trigger": {{ {} }}{} }})", name,
			linked( { "OnStartTouch", "OnStartTouchAll", "OnEndTouch", "OnEndTouchAll", "OnTrigger", "OnTouching", "OnNotTouching", "OnHurt", "OnHurtPlayer", "OnPass", "OnFail", "OnDamaged", "OnDeath" } ), keys, also );
	}
	// Dark's: signals along SwitchLink, one link to the sink
	uf::stl::string tripwire( const char* name, const char* keys ) {
		return FMT_FORMAT( R"({{ "io": {{ "name": "{}", "signals": [ "SwitchLink" ], "links": [ {{ "relation": "SwitchLink", "target": "sink" }} ] }}, "trigger": {{ {} }} }})", name, keys );
	}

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
			for ( const char* message : { "TurnOn", "TurnOff" } ) uf::io::declare( sink, uf::io::Input{ message, uf::io::Kind::NONE, "", [this, message]( uf::Entity&, const uf::io::Message& ) { log.emplace_back( message ); } } );
		}
		~Bench() { for ( auto& e : entities ) uf::io::detach( *e ); entities.clear(); uf::io::forget( key ); }
		uf::Object& make( const char* name, const uf::stl::string& description, std::initializer_list<const char*> behaviors ) {
			auto& e = *entities.emplace_back( std::make_unique<uf::Object>() );
			e.setUid();
			e.setName( name );
			uf::description::describe( e, json( description ) );
			e.getComponent<uf::io::Links>().scope = uf::io::scopeOf( "test://volume" );
			uf::io::attach( e, key );
			for ( const char* behavior : behaviors ) uf::instantiator::bind( behavior, e );
			static const std::pair<const char*, void (*)( uf::Object& )> classes[] = {
				{ "TriggerBehavior", &ext::TriggerBehavior::initialize }, { "FilterBehavior", &ext::FilterBehavior::initialize }, { "HealthBehavior", &ext::HealthBehavior::initialize },
				{ "HurtBehavior", &ext::HurtBehavior::initialize }, { "PushBehavior", &ext::PushBehavior::initialize }, { "GravityBehavior", &ext::GravityBehavior::initialize },
				{ "TeleportBehavior", &ext::TeleportBehavior::initialize }, { "RemoveBehavior", &ext::RemoveBehavior::initialize },
			};
			for ( const char* behavior : behaviors ) for ( const auto& [ named, initialize ] : classes ) if ( uf::stl::string( behavior ) == named ) initialize( e );
			return e;
		}
		// a body of a category for a trigger to take; no world, not simulated
		uf::Object& body( const char* name, uint32_t category, float mass, const char* also = "", std::initializer_list<const char*> behaviors = {} ) {
			auto& e = make( name, FMT_FORMAT( R"({{ "io": {{ "name": "{}" }}{} }})", name, also ), behaviors );
			auto& b = e.getComponent<pod::PhysicsBody>();
			b.collider.category = category;
			b.inverseMass = mass > 0.0f ? 1.0f / mass : 0.0f;
			return e;
		}
		void send( uf::Object& e, const char* input, const uf::io::Parameter& parameter = {}, size_t activator = 0 ) {
			uf::io::Message m; m.input = input; m.parameter = parameter; m.activator = activator;
			uf::io::input( e, m );
			uf::io::tick( *state );
		}
		// stands in for its body's contacts: those inside now, and those that entered and left since
		void touch( uf::Object& t, std::initializer_list<uf::Object*> inside, std::initializer_list<uf::Object*> through = {} ) {
			uf::stl::vector<size_t> in, by;
			for ( auto* e : inside ) in.emplace_back( e->getUid() );
			for ( auto* e : through ) by.emplace_back( e->getUid() );
			ext::TriggerBehavior::update( t, in, by );
			uf::io::tick( *state );
		}
		void run( double seconds ) { clock += seconds; uf::io::tick( *state ); }
		size_t count( const char* entry ) const { return std::count( log.begin(), log.end(), uf::stl::string( entry ) ); }
		// the log since the last call is exactly `expected`; clears it
		bool fired( std::initializer_list<const char*> expected ) { uf::stl::vector<uf::stl::string> want( expected.begin(), expected.end() ); const bool same = log == want; log.clear(); return same; }
	};
	constexpr uint32_t PLAYER = pod::Collider::CATEGORY_PLAYER, DYNAMIC = pod::Collider::CATEGORY_DYNAMIC, STATIC = pod::Collider::CATEGORY_STATIC;
}

// arrivals fire OnStartTouch, the first also All; OnTrigger again each wait while occupied; departures OnEndTouch, the last also All; TouchTest
TEST(Volume_ATriggerFiresWhoComesAndGoesAndTriggersAgainEachWait, {
	Bench b( 0x50A00001 );
	auto& t = b.make( "t", trigger( "t", R"("who": 1, "wait": 1)" ), { "TriggerBehavior" } );
	auto& p = b.body( "p", PLAYER, 80.0f );
	auto& q = b.body( "q", PLAYER, 80.0f );
	b.touch( t, { &p } );
	EXPECT_TRUE( b.fired( { "OnStartTouch", "OnStartTouchAll", "OnTrigger" } ) );
	b.run( 0.5 ); b.touch( t, { &p } );
	EXPECT_TRUE( b.fired( {} ) ); // waiting
	b.run( 0.6 ); b.touch( t, { &p } );
	EXPECT_TRUE( b.fired( { "OnTrigger" } ) ); // a wait later, still inside
	b.touch( t, { &p, &q } );
	EXPECT_TRUE( b.fired( { "OnStartTouch" } ) );
	b.send( t, "TouchTest" );
	EXPECT_TRUE( b.fired( { "OnTouching" } ) );
	b.touch( t, { &q } );
	EXPECT_TRUE( b.fired( { "OnEndTouch" } ) );
	b.touch( t, {} );
	EXPECT_TRUE( b.fired( { "OnEndTouch", "OnEndTouchAll" } ) );
	b.send( t, "TouchTest" );
	EXPECT_TRUE( b.fired( { "OnNotTouching" } ) );
	b.run( 2.0 ); b.touch( t, {} );
	EXPECT_TRUE( b.fired( {} ) ); // empty: no OnTrigger
	// one that entered and left between two updates still arrives and departs
	b.touch( t, {}, { &p } );
	EXPECT_TRUE( b.fired( { "OnStartTouch", "OnStartTouchAll", "OnTrigger", "OnEndTouch", "OnEndTouchAll" } ) );
	EXPECT_TRUE( ext::TriggerBehavior::touching( t ).empty() );
})

// once: nothing after its first OnTrigger, restored from its record
TEST(Volume_ATriggerOnceFiresNothingAfterItsFirst, {
	Bench b( 0x50A00002 );
	const auto description = trigger( "t", R"("once": true)" );
	auto& t = b.make( "t", description, { "TriggerBehavior" } );
	auto& p = b.body( "p", PLAYER, 80.0f );
	b.touch( t, { &p } );
	EXPECT_TRUE( b.fired( { "OnStartTouch", "OnStartTouchAll", "OnTrigger" } ) );
	b.touch( t, {} );
	b.run( 5.0 ); b.touch( t, { &p } );
	EXPECT_TRUE( b.fired( {} ) );
	EXPECT_TRUE( t.getComponent<ext::TriggerBehavior::Metadata>().run.spent );
	EXPECT_EQ( ext::TriggerBehavior::maskOf( 1 ), (uint32_t) pod::Collider::CATEGORY_PLAYER );
	const auto captured = uf::record::capture( t, t.getComponent<pod::Transform<>>() );
	EXPECT_TRUE( captured.kind == uf::record::Kind::DIRTY );
	auto& again = b.make( "again", description, { "TriggerBehavior" } );
	EXPECT_TRUE( uf::record::apply( again, captured.bytes ) && uf::record::settle( again, captured.bytes ) );
	b.touch( again, { &p } );
	EXPECT_TRUE( b.fired( {} ) );
	// an unfinished wait is recorded too
	auto& w = b.make( "w", trigger( "w", R"("wait": 4)" ), { "TriggerBehavior" } );
	b.touch( w, { &p } ); b.touch( w, {} ); b.log.clear();
	const auto waiting = uf::record::capture( w, w.getComponent<pod::Transform<>>() );
	auto& later = b.make( "later", trigger( "later", R"("wait": 4)" ), { "TriggerBehavior" } );
	EXPECT_TRUE( uf::record::apply( later, waiting.bytes ) && uf::record::settle( later, waiting.bytes ) );
	b.run( 1.0 ); b.touch( later, { &p } );
	EXPECT_TRUE( b.fired( { "OnStartTouch", "OnStartTouchAll" } ) ); // 3 s still to wait
	b.run( 3.5 ); b.touch( later, { &p } );
	EXPECT_TRUE( b.fired( { "OnTrigger" } ) );
})

// it takes bodies whose category its flags select and its filter passes; its body's mask follows its flags
TEST(Volume_ATriggerTakesWhatItsFlagsAndFilterSelect, {
	Bench b( 0x50A00003 );
	auto& players = b.make( "players", trigger( "players", R"("who": 1)" ), { "TriggerBehavior" } );
	auto& props = b.make( "props", trigger( "props", R"("who": 8)" ), { "TriggerBehavior" } );
	auto& all = b.make( "all", trigger( "all", R"("who": 64)" ), { "TriggerBehavior" } );
	auto& p = b.body( "p", PLAYER, 80.0f );
	auto& box = b.body( "box", DYNAMIC, 10.0f );
	auto& wall = b.body( "wall", STATIC, 0.0f );
	EXPECT_TRUE( ext::TriggerBehavior::takes( players, p ) && !ext::TriggerBehavior::takes( players, box ) );
	EXPECT_TRUE( ext::TriggerBehavior::takes( props, box ) && !ext::TriggerBehavior::takes( props, p ) && !ext::TriggerBehavior::takes( props, wall ) );
	EXPECT_TRUE( ext::TriggerBehavior::takes( all, p ) && ext::TriggerBehavior::takes( all, box ) && !ext::TriggerBehavior::takes( all, wall ) );
	EXPECT_EQ( ext::TriggerBehavior::maskOf( 8 ), (uint32_t) ( pod::Collider::CATEGORY_DYNAMIC | pod::Collider::CATEGORY_RAGDOLL ) );
	EXPECT_EQ( ext::TriggerBehavior::maskOf( 3 ), (uint32_t) ( pod::Collider::CATEGORY_PLAYER | pod::Collider::CATEGORY_NPC ) );
	b.touch( props, { &p, &box } );
	EXPECT_TRUE( ext::TriggerBehavior::touching( props ) == uf::stl::vector<size_t>( { box.getUid() } ) );
	// a filter by name: only `p*`
	b.make( "f", R"({ "io": { "name": "f" }, "filter": { "names": [ "P*" ] } })", { "FilterBehavior" } );
	auto& filtered = b.make( "filtered", trigger( "filtered", R"("who": 1, "filter": "f")" ), { "TriggerBehavior" } );
	auto& x = b.body( "x", PLAYER, 80.0f );
	b.log.clear();
	b.touch( filtered, { &x, &p } );
	EXPECT_TRUE( ext::TriggerBehavior::touching( filtered ) == uf::stl::vector<size_t>( { p.getUid() } ) );
	EXPECT_TRUE( b.fired( { "OnStartTouch", "OnStartTouchAll", "OnTrigger" } ) );
	// a missing filter passes everything, as Source
	auto& nowhere = b.make( "nowhere", trigger( "nowhere", R"("who": 1, "filter": "missing")" ), { "TriggerBehavior" } );
	EXPECT_TRUE( ext::TriggerBehavior::takes( nowhere, x ) );
})

// Dark's: enter and exit signals per arrival and departure; mono only for the first and the last; inverted; once spent by its first signal
TEST(Volume_ATriggersSignalsAreItsTripFlags, {
	Bench b( 0x50A00004 );
	auto& p = b.body( "p", PLAYER, 80.0f );
	auto& q = b.body( "q", PLAYER, 80.0f );
	auto& enter = b.make( "enter", tripwire( "enter", R"("enter": "on", "exit": "off")" ), { "TriggerBehavior" } );
	b.touch( enter, { &p } ); b.touch( enter, { &p, &q } );
	EXPECT_TRUE( b.fired( { "TurnOn", "TurnOn" } ) );
	b.touch( enter, {} );
	EXPECT_TRUE( b.fired( { "TurnOff", "TurnOff" } ) );
	auto& mono = b.make( "mono", tripwire( "mono", R"("enter": "on", "exit": "on", "mono": true)" ), { "TriggerBehavior" } );
	b.touch( mono, { &p } ); b.touch( mono, { &p, &q } ); b.touch( mono, { &q } );
	EXPECT_TRUE( b.fired( { "TurnOn" } ) );
	b.touch( mono, {} );
	EXPECT_TRUE( b.fired( { "TurnOn" } ) ); // exit on, for the last out
	auto& inverted = b.make( "inverted", tripwire( "inverted", R"("enter": "on", "exit": "off", "invert": true)" ), { "TriggerBehavior" } );
	b.touch( inverted, { &p } ); b.touch( inverted, {} );
	EXPECT_TRUE( b.fired( { "TurnOff", "TurnOn" } ) );
	auto& once = b.make( "once", tripwire( "once", R"("enter": "on", "exit": "off", "once": true)" ), { "TriggerBehavior" } );
	b.touch( once, { &p } ); b.touch( once, {} ); b.run( 1.0 ); b.touch( once, { &q } );
	EXPECT_TRUE( b.fired( { "TurnOn" } ) );
	auto& leaving = b.make( "leaving", tripwire( "leaving", R"("enter": "none", "exit": "on", "once": true)" ), { "TriggerBehavior" } );
	b.touch( leaving, { &p } );
	EXPECT_TRUE( b.fired( {} ) );
	b.touch( leaving, {} ); b.touch( leaving, { &p } ); b.touch( leaving, {} );
	EXPECT_TRUE( b.fired( { "TurnOn" } ) ); // spent by its first signal, on leaving
})

// disabled, occupants leave and nothing arrives until enabled
TEST(Volume_ADisabledTriggerLetsWhatIsInItLeave, {
	Bench b( 0x50A00005 );
	auto& t = b.make( "t", trigger( "t", R"("wait": 0.2)" ), { "TriggerBehavior" } );
	auto& p = b.body( "p", PLAYER, 80.0f );
	b.touch( t, { &p } ); b.log.clear();
	b.send( t, "Disable" );
	EXPECT_TRUE( b.fired( { "OnEndTouch", "OnEndTouchAll" } ) );
	b.run( 1.0 ); b.touch( t, { &p } );
	EXPECT_TRUE( b.fired( {} ) );
	b.send( t, "Toggle" ); b.touch( t, { &p } );
	EXPECT_TRUE( b.fired( { "OnStartTouch", "OnStartTouchAll", "OnTrigger" } ) );
	auto& off = b.make( "off", trigger( "off", R"("enabled": false)" ), { "TriggerBehavior" } );
	b.touch( off, { &p } );
	EXPECT_TRUE( b.fired( {} ) );
})

// filters by name, class, all or any members, negated; TestActivator
TEST(Volume_AFilterPassesByNameClassAndMembers, {
	Bench b( 0x50A00006 );
	auto& named = b.make( "named", R"({ "io": { "name": "named" }, "filter": { "names": [ "barney" ] } })", { "FilterBehavior" } );
	auto& classed = b.make( "classed", R"({ "io": { "name": "classed" }, "filter": { "classes": [ "npc_*" ] } })", { "FilterBehavior" } );
	auto& both = b.make( "both", R"({ "io": { "name": "both" }, "filter": { "members": [ "named", "classed" ] } })", { "FilterBehavior" } );
	auto& either = b.make( "either", R"({ "io": { "name": "either" }, "filter": { "members": [ "named", "classed" ], "any": true } })", { "FilterBehavior" } );
	auto& not_ = b.make( "not", FMT_FORMAT( R"({{ "io": {{ "name": "not", "links": [ {} ] }}, "filter": {{ "names": [ "barney" ], "negate": true }} }})", linked( { "OnPass", "OnFail" } ) ), { "FilterBehavior" } );
	auto& barney = b.make( "barney", R"({ "io": { "name": "Barney", "kind": "npc_barney" } })", {} );
	auto& alyx = b.make( "alyx", R"({ "io": { "name": "alyx", "kind": "npc_alyx" } })", {} );
	auto& crate = b.make( "crate", R"({ "io": { "name": "crate", "kind": "prop_physics" } })", {} );
	EXPECT_TRUE( ext::FilterBehavior::passes( named, barney ) && !ext::FilterBehavior::passes( named, alyx ) );
	EXPECT_TRUE( ext::FilterBehavior::passes( classed, alyx ) && !ext::FilterBehavior::passes( classed, crate ) );
	EXPECT_TRUE( ext::FilterBehavior::passes( both, barney ) && !ext::FilterBehavior::passes( both, alyx ) );
	EXPECT_TRUE( ext::FilterBehavior::passes( either, alyx ) && !ext::FilterBehavior::passes( either, crate ) );
	EXPECT_TRUE( !ext::FilterBehavior::passes( not_, barney ) && ext::FilterBehavior::passes( not_, crate ) );
	b.send( not_, "TestActivator", {}, crate.getUid() ); b.send( not_, "TestActivator", {}, barney.getUid() );
	EXPECT_TRUE( b.fired( { "OnPass", "OnFail" } ) );
})

// health taken and given up to max, with outputs; dies once, then takes nothing; none initially cannot be hurt; restored from a record
TEST(Volume_HealthIsTakenAndGivenAndDiesOnce, {
	Bench b( 0x50A00007 );
	const auto description = FMT_FORMAT( R"({{ "io": {{ "name": "h", "links": [ {} ] }}, "health": {{ "health": 10 }} }})", linked( { "OnDamaged", "OnHealthChanged", "OnDeath" } ) );
	auto& h = b.make( "h", description, { "HealthBehavior" } );
	auto& m = h.getComponent<ext::HealthBehavior::Metadata>();
	EXPECT_FLOAT_EQ( m.max, 10.0f );
	EXPECT_TRUE( uf::damage::apply( h, 4.0f ) );
	uf::io::tick( *b.state );
	EXPECT_FLOAT_EQ( m.health, 6.0f );
	EXPECT_TRUE( b.fired( { "OnDamaged", "OnHealthChanged" } ) );
	EXPECT_TRUE( uf::damage::apply( h, -10.0f ) );
	EXPECT_FLOAT_EQ( m.health, 10.0f ); // capped at max
	b.send( h, "RemoveHealth", uf::io::Parameter::of( 3.0f ) );
	EXPECT_FLOAT_EQ( m.health, 7.0f );
	b.send( h, "AddHealth", uf::io::Parameter::of( 1.0f ) );
	EXPECT_FLOAT_EQ( m.health, 8.0f );
	b.log.clear();
	EXPECT_TRUE( uf::damage::apply( h, 20.0f ) );
	uf::io::tick( *b.state );
	EXPECT_FLOAT_EQ( m.health, 0.0f );
	EXPECT_TRUE( b.fired( { "OnDamaged", "OnHealthChanged", "OnDeath" } ) );
	EXPECT_FALSE( uf::damage::apply( h, 1.0f ) ); // dead
	EXPECT_FALSE( uf::damage::apply( h, -5.0f ) );
	b.send( h, "SetHealth", uf::io::Parameter::of( 5.0f ) );
	EXPECT_FLOAT_EQ( m.health, 0.0f );
	auto& none = b.make( "none", R"({ "health": {} })", { "HealthBehavior" } );
	EXPECT_FALSE( uf::damage::apply( none, 1.0f ) );
	auto& bare = b.make( "bare", R"({})", {} );
	EXPECT_FALSE( uf::damage::apply( bare, 1.0f ) );
	auto& again = b.make( "again", description, { "HealthBehavior" } );
	b.send( again, "SetHealth", uf::io::Parameter::of( 2.0f ) );
	const auto hurtOne = uf::record::capture( again, again.getComponent<pod::Transform<>>() );
	auto& later = b.make( "later", description, { "HealthBehavior" } );
	EXPECT_TRUE( uf::record::apply( later, hurtOne.bytes ) && uf::record::settle( later, hurtOne.bytes ) );
	EXPECT_FLOAT_EQ( later.getComponent<ext::HealthBehavior::Metadata>().health, 2.0f );
})

// a hurt trigger applies half a second of damage on arrival and every half second after; one leaving before its first hit is hurt on the way out
TEST(Volume_AHurtTriggerTakesHalfItsDamageEachHalfSecond, {
	Bench b( 0x50A00008 );
	auto& t = b.make( "t", trigger( "t", R"("who": 9)", R"(, "hurt": { "damage": 10 })" ), { "TriggerBehavior", "HurtBehavior" } );
	auto& p = b.body( "p", PLAYER, 80.0f, R"(, "health": { "health": 100 })", { "HealthBehavior" } );
	auto& box = b.body( "box", DYNAMIC, 10.0f, R"(, "health": { "health": 20 })", { "HealthBehavior" } );
	const auto& health = p.getComponent<ext::HealthBehavior::Metadata>().health;
	b.touch( t, { &p } ); ext::HurtBehavior::during( t ); uf::io::tick( *b.state );
	EXPECT_FLOAT_EQ( health, 95.0f );
	EXPECT_EQ( b.count( "OnHurtPlayer" ), (size_t) 1 );
	b.run( 0.25 ); b.touch( t, { &p } ); ext::HurtBehavior::during( t );
	EXPECT_FLOAT_EQ( health, 95.0f );
	b.run( 0.3 ); b.touch( t, { &p } ); ext::HurtBehavior::during( t ); uf::io::tick( *b.state );
	EXPECT_FLOAT_EQ( health, 90.0f );
	b.touch( t, {} );
	EXPECT_FLOAT_EQ( health, 90.0f ); // hurt last time: not again on the way out
	b.touch( t, {}, { &box } ); // in and out between two updates
	EXPECT_FLOAT_EQ( box.getComponent<ext::HealthBehavior::Metadata>().health, 15.0f );
	EXPECT_EQ( b.count( "OnHurt" ), (size_t) 1 );
	b.send( t, "SetDamage", uf::io::Parameter::of( -4.0f ) ); // heals
	b.run( 1.0 ); b.touch( t, { &p } ); ext::HurtBehavior::during( t );
	EXPECT_FLOAT_EQ( health, 92.0f );
})

// a push raises speed along its direction; gravity scales on arrival and restores on departure, or with keep stays the world's times scale
TEST(Volume_PushAndGravity, {
	const auto close = []( const pod::Vector3f& a, const pod::Vector3f& b ) { return uf::vector::norm( a - b ) < 1.0e-5f; };
	EXPECT_TRUE( close( ext::PushBehavior::pushed( { 0, 0, 0 }, { 1, 0, 0 }, 2.0f ), { 2, 0, 0 } ) );
	EXPECT_TRUE( close( ext::PushBehavior::pushed( { 3, 0, 0 }, { 1, 0, 0 }, 2.0f ), { 3, 0, 0 } ) ); // already faster
	EXPECT_TRUE( close( ext::PushBehavior::pushed( { -1, 1, 0 }, { 1, 0, 0 }, 2.0f ), { 2, 1, 0 } ) );
	Bench b( 0x50A00009 );
	auto world = std::make_unique<pod::World>();
	world->gravity = { 0, -10, 0 };
	auto& weightless = b.make( "weightless", trigger( "weightless", R"("who": 9)", R"(, "gravity": { "scale": 0 })" ), { "TriggerBehavior", "GravityBehavior" } );
	auto& keeping = b.make( "kept", trigger( "kept", R"("who": 9)", R"(, "gravity": { "scale": 0.5, "keep": true })" ), { "TriggerBehavior", "GravityBehavior" } );
	auto& box = b.body( "box", DYNAMIC, 10.0f );
	auto& body = box.getComponent<pod::PhysicsBody>();
	body.world = world.get();
	body.gravity = { 0, -4, 0 }; // its own
	b.touch( weightless, { &box } );
	EXPECT_TRUE( close( uf::physics::getGravity( body ), { 0, 0, 0 } ) );
	b.touch( weightless, {} );
	EXPECT_TRUE( close( uf::physics::getGravity( body ), { 0, -4, 0 } ) );
	b.touch( keeping, { &box } ); b.touch( keeping, {} );
	EXPECT_TRUE( close( uf::physics::getGravity( body ), { 0, -5, 0 } ) ); // half the world's, kept after leaving
	body.world = nullptr;
})

// a teleport moves arrivals to its destination, facing its way; with a landmark, keeping their offset from it; Dark's moves its links' targets to itself
TEST(Volume_ATeleportMovesToItsDestination, {
	Bench b( 0x50A0000A );
	auto& dest = b.make( "dest", R"({ "io": { "name": "dest" } })", {} );
	dest.getComponent<pod::Transform<>>().position = { 5, 0, 0 };
	dest.getComponent<pod::Transform<>>().orientation = uf::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, 1.0f );
	auto& mark = b.make( "mark", R"({ "io": { "name": "mark" } })", {} );
	mark.getComponent<pod::Transform<>>().position = { 1, 0, 0 };
	auto& t = b.make( "t", trigger( "t", R"("who": 9)", R"(, "teleport": { "destination": "dest" })" ), { "TriggerBehavior", "TeleportBehavior" } );
	auto& box = b.body( "box", DYNAMIC, 10.0f );
	b.touch( t, { &box } );
	const auto& at = box.getComponent<pod::Transform<>>();
	EXPECT_NEAR( uf::vector::norm( at.position - pod::Vector3f{ 5, 0, 0 } ), 0.0f, 1.0e-5f );
	EXPECT_NEAR( std::abs( uf::vector::dot( at.orientation, dest.getComponent<pod::Transform<>>().orientation ) ), 1.0f, 1.0e-5f );
	auto& landed = b.make( "landed", trigger( "landed", R"("who": 9)", R"(, "teleport": { "destination": "dest", "landmark": "mark" })" ), { "TriggerBehavior", "TeleportBehavior" } );
	auto& crate = b.body( "crate", DYNAMIC, 10.0f );
	crate.getComponent<pod::Transform<>>().position = { 2, 3, 0 };
	b.touch( landed, { &crate } );
	EXPECT_NEAR( uf::vector::norm( crate.getComponent<pod::Transform<>>().position - pod::Vector3f{ 6, 3, 0 } ), 0.0f, 1.0e-5f );
	EXPECT_NEAR( crate.getComponent<pod::Transform<>>().orientation.w, 1.0f, 1.0e-6f ); // its own facing
	auto& trap = b.make( "trap", R"({ "io": { "name": "trap", "signals": [ "SwitchLink" ], "links": [ { "relation": "SwitchLink", "target": "monster" } ] }, "teleport": { "who": "linked" } })", { "TeleportBehavior" } );
	trap.getComponent<pod::Transform<>>().position = { -3, 1, 2 };
	auto& monster = b.make( "monster", R"({ "io": { "name": "monster" } })", {} );
	b.send( trap, "TurnOn" );
	EXPECT_NEAR( uf::vector::norm( monster.getComponent<pod::Transform<>>().position - pod::Vector3f{ -3, 1, 2 } ), 0.0f, 1.0e-5f );
})

// a remove takes only bodies with mass when dynamic, never the player unless player is set
TEST(Volume_ARemoveTakesOutWhatMovesNotThePlayer, {
	Bench b( 0x50A0000B );
	auto& moving = b.make( "moving", R"({ "remove": {} })", { "RemoveBehavior" } );
	auto& any = b.make( "any", R"({ "remove": { "dynamic": false } })", { "RemoveBehavior" } );
	auto& everyone = b.make( "everyone", R"({ "remove": { "dynamic": false, "player": true } })", { "RemoveBehavior" } );
	auto& p = b.body( "p", PLAYER, 80.0f );
	auto& box = b.body( "box", DYNAMIC, 10.0f );
	auto& window = b.body( "window", STATIC, 0.0f );
	EXPECT_TRUE( ext::RemoveBehavior::removes( moving, box ) && !ext::RemoveBehavior::removes( moving, window ) && !ext::RemoveBehavior::removes( moving, p ) );
	EXPECT_TRUE( ext::RemoveBehavior::removes( any, window ) && !ext::RemoveBehavior::removes( any, p ) );
	EXPECT_TRUE( ext::RemoveBehavior::removes( everyone, p ) );
})
