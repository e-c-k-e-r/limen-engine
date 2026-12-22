// breakables on a test clock (`test Breakable`): hurt by impacts, broken once by health or Break, restored broken from a record; Kill is the engine's
#include "behavior.h"
#include <limen/engine/description/description.h>
#include "../volume/behavior.h"
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/engine/record/entity.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/serialize/serializer.h>
#include <limen/utils/tests/tests.h>
#include <limen/utils/io/fmt.h>

#include <algorithm>
#include <memory>

namespace {
	ext::json::Value json( const limen::stl::string& text ) { ext::json::Value v; ext::json::decode( v, text ); return v; }
	limen::stl::string breakable( const char* health, const char* settings ) {
		return FMT_FORMAT( R"({{ "io": {{ "name": "b", "links": [ {{ "relation": "OnBreak", "target": "sink", "data": {{ "input": "Hit", "parameter": "OnBreak" }} }}, {{ "relation": "OnDamaged", "target": "sink", "data": {{ "input": "Hit", "parameter": "OnDamaged" }} }} ] }}, "health": {{ "health": {} }}, "breakable": {{ {} }} }})", health, settings );
	}

	struct Bench {
		size_t key;
		double clock = 100.0;
		limen::io::State* state;
		limen::stl::vector<std::unique_ptr<limen::Object>> entities;
		limen::stl::vector<limen::stl::string> log;
		limen::stl::vector<size_t> by; // activator of each log entry

		explicit Bench( size_t key ) : key( key ), state( limen::io::stateOf( key ) ) {
			state->clock = &clock;
			auto& sink = make( "sink", R"({ "io": { "name": "sink" } })", {} );
			limen::io::declare( sink, limen::io::Input{ "Hit", limen::io::Kind::STRING, "", [this]( limen::Entity&, const limen::io::Message& m ) { log.emplace_back( m.parameter.text ); by.emplace_back( m.activator ); } } );
		}
		~Bench() { for ( auto& e : entities ) limen::io::detach( *e ); entities.clear(); limen::io::forget( key ); }
		limen::Object& make( const char* name, const limen::stl::string& description, std::initializer_list<const char*> behaviors ) {
			auto& e = *entities.emplace_back( std::make_unique<limen::Object>() );
			e.setUid();
			e.setName( name );
			limen::description::describe( e, json( description ) );
			e.getComponent<limen::io::Links>().scope = limen::io::scopeOf( "test://breakable" );
			limen::io::attach( e, key );
			for ( const char* behavior : behaviors ) limen::instantiator::attach( behavior, e );
			for ( const char* behavior : behaviors ) {
				if ( limen::stl::string( behavior ) == "HealthBehavior" ) limen::HealthBehavior::initialize( e );
				if ( limen::stl::string( behavior ) == "BreakableBehavior" ) limen::BreakableBehavior::initialize( e );
			}
			return e;
		}
		// a hitter: a body of a category and mass, in no world so not simulated
		limen::Object& body( const char* name, uint32_t category, float mass ) {
			auto& e = make( name, FMT_FORMAT( R"({{ "io": {{ "name": "{}" }} }})", name ), {} );
			auto& b = e.getComponent<pod::PhysicsBody>();
			b.collider.category = category;
			b.inverseMass = mass > 0.0f ? 1.0f / mass : 0.0f;
			return e;
		}
		void send( limen::Object& e, const char* input, const limen::io::Parameter& parameter = {}, size_t activator = 0 ) {
			limen::io::Message m; m.input = input; m.parameter = parameter; m.activator = activator;
			limen::io::input( e, m );
			limen::io::tick( *state );
		}
		size_t count( const char* entry ) const { return std::count( log.begin(), log.end(), limen::stl::string( entry ) ); }
	};
	limen::BreakableBehavior::State& breakableOf( limen::Object& e ) { return e.getComponent<limen::BreakableBehavior::State>(); }
	float health( limen::Object& e ) { return e.getComponent<limen::HealthBehavior::State>().health; }
	constexpr uint32_t PLAYER = pod::Collider::CATEGORY_PLAYER, DYNAMIC = pod::Collider::CATEGORY_DYNAMIC, STATIC = pod::Collider::CATEGORY_STATIC;
}

// an impact hurts it by speed times the hitting mass, scaled; slow hits, the player's and massless ones do not; at zero health it breaks,
// activated by the hitter
TEST(Breakable_AnImpactHurtsItAndBreaksIt, {
	Bench b( 0x42520001 );
	auto& window = b.make( "b", breakable( "15", R"("scale": 0.5)" ), { "HealthBehavior", "BreakableBehavior" } );
	auto& box = b.body( "box", DYNAMIC, 4.0f );
	auto& player = b.body( "player", PLAYER, 80.0f );
	auto& wall = b.body( "wall", STATIC, 0.0f );
	EXPECT_FALSE( limen::BreakableBehavior::hit( window, box, 3.0f ) ); // under 4.5 m/s
	EXPECT_FALSE( limen::BreakableBehavior::hit( window, player, 10.0f ) );
	EXPECT_FALSE( limen::BreakableBehavior::hit( window, wall, 10.0f ) ); // neither moves
	EXPECT_NEAR( health( window ), 15.0f, 0.0f );
	EXPECT_TRUE( limen::BreakableBehavior::hit( window, box, 5.0f ) ); // 5 x 4 x 0.5
	limen::io::tick( *b.state );
	EXPECT_NEAR( health( window ), 5.0f, 1.0e-5f );
	EXPECT_EQ( b.count( "OnDamaged" ), (size_t) 1 );
	EXPECT_FALSE( breakableOf( window ).run.broken );
	EXPECT_TRUE( limen::BreakableBehavior::hit( window, box, 5.0f ) );
	limen::io::tick( *b.state );
	EXPECT_TRUE( breakableOf( window ).run.broken );
	EXPECT_EQ( b.count( "OnBreak" ), (size_t) 1 );
	EXPECT_EQ( b.by.back(), box.uid() );
	EXPECT_FALSE( limen::BreakableBehavior::hit( window, box, 50.0f ) ); // already broken
	// moving into something static uses its own mass; `immediate` breaks on the first hit; `impact` off takes no impacts
	auto& crate = b.make( "crate", breakable( "10", R"("scale": 0.1)" ), { "HealthBehavior", "BreakableBehavior" } );
	crate.getComponent<pod::PhysicsBody>().inverseMass = 1.0f / 40.0f;
	EXPECT_TRUE( limen::BreakableBehavior::hit( crate, wall, 5.0f ) ); // 5 x 40 x 0.1 = 20
	EXPECT_TRUE( breakableOf( crate ).run.broken );
	auto& glass = b.make( "glass", breakable( "100", R"("immediate": true)" ), { "HealthBehavior", "BreakableBehavior" } );
	EXPECT_TRUE( limen::BreakableBehavior::hit( glass, box, 0.5f ) );
	EXPECT_TRUE( breakableOf( glass ).run.broken );
	auto& still = b.make( "still", breakable( "1", R"("impact": false)" ), { "HealthBehavior", "BreakableBehavior" } );
	EXPECT_FALSE( limen::BreakableBehavior::hit( still, box, 50.0f ) );
})

// Break breaks it once with OnBreak by its activator, whatever its health, and is the only way at zero health; health inputs hurt it to breaking
// the engine's Kill is not its own: it removes it without OnBreak
TEST(Breakable_BreakBreaksItOnceAndKillIsNotItsOwn, {
	Bench b( 0x42520002 );
	auto& only = b.make( "b", breakable( "0", "" ), { "HealthBehavior", "BreakableBehavior" } );
	b.send( only, "RemoveHealth", limen::io::Parameter::of( 50.0f ) );
	EXPECT_FALSE( breakableOf( only ).run.broken ); // zero health: it cannot be hurt
	b.send( only, "Break", {}, 77 );
	EXPECT_TRUE( breakableOf( only ).run.broken );
	EXPECT_EQ( b.count( "OnBreak" ), (size_t) 1 );
	EXPECT_EQ( b.by.back(), (size_t) 77 );
	b.send( only, "Break" );
	EXPECT_EQ( b.count( "OnBreak" ), (size_t) 1 );
	auto& hurt = b.make( "hurt", breakable( "10", "" ), { "HealthBehavior", "BreakableBehavior" } );
	b.send( hurt, "RemoveHealth", limen::io::Parameter::of( 4.0f ) );
	EXPECT_FALSE( breakableOf( hurt ).run.broken );
	b.send( hurt, "SetHealth", limen::io::Parameter::of( 0.0f ) );
	EXPECT_TRUE( breakableOf( hurt ).run.broken );
	EXPECT_EQ( b.count( "OnBreak" ), (size_t) 2 );
	EXPECT_FALSE( limen::io::takes( hurt, "Kill" ) ); // the engine's: removes it silently
	EXPECT_TRUE( limen::io::takes( hurt, "Break" ) );
})

// a record keeps that it is broken: restored broken, without its OnBreak
TEST(Breakable_ARecordKeepsThatItIsBroken, {
	Bench b( 0x42520003 );
	const auto description = breakable( "10", "" );
	auto& a = b.make( "a", description, { "HealthBehavior", "BreakableBehavior" } );
	EXPECT_TRUE( limen::record::capture( a, a.getComponent<pod::Transform<>>() ).kind == limen::record::Kind::PRISTINE );
	b.send( a, "Break" );
	const auto captured = limen::record::capture( a, a.getComponent<pod::Transform<>>() );
	EXPECT_TRUE( captured.kind == limen::record::Kind::DIRTY );
	auto& again = b.make( "again", description, { "HealthBehavior", "BreakableBehavior" } );
	EXPECT_TRUE( limen::record::apply( again, captured.bytes ) && limen::record::settle( again, captured.bytes ) );
	limen::io::tick( *b.state );
	EXPECT_TRUE( breakableOf( again ).run.broken );
	EXPECT_EQ( b.count( "OnBreak" ), (size_t) 1 );
	b.send( again, "Break" );
	EXPECT_EQ( b.count( "OnBreak" ), (size_t) 1 );
})
