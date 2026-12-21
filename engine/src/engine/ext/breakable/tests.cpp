// breakables on a test clock (`test Breakable`): hurt by impacts, broken once by health or Break, restored broken from a record; Kill is the engine's
#include "behavior.h"
#include <uf/engine/description/description.h>
#include "../volume/behavior.h"
#include <uf/engine/io/io.h>
#include <uf/engine/object/object.h>
#include <uf/engine/instantiator/instantiator.h>
#include <uf/engine/record/entity.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/tests/tests.h>
#include <uf/utils/io/fmt.h>

#include <algorithm>
#include <memory>

namespace {
	ext::json::Value json( const uf::stl::string& text ) { ext::json::Value v; ext::json::decode( v, text ); return v; }
	uf::stl::string breakable( const char* health, const char* settings ) {
		return FMT_FORMAT( R"({{ "io": {{ "name": "b", "links": [ {{ "relation": "OnBreak", "target": "sink", "data": {{ "input": "Hit", "parameter": "OnBreak" }} }}, {{ "relation": "OnDamaged", "target": "sink", "data": {{ "input": "Hit", "parameter": "OnDamaged" }} }} ] }}, "health": {{ "health": {} }}, "breakable": {{ {} }} }})", health, settings );
	}

	struct Bench {
		size_t key;
		double clock = 100.0;
		uf::io::State* state;
		uf::stl::vector<std::unique_ptr<uf::Object>> entities;
		uf::stl::vector<uf::stl::string> log;
		uf::stl::vector<size_t> by; // activator of each log entry

		explicit Bench( size_t key ) : key( key ), state( uf::io::stateOf( key ) ) {
			state->clock = &clock;
			auto& sink = make( "sink", R"({ "io": { "name": "sink" } })", {} );
			uf::io::declare( sink, uf::io::Input{ "Hit", uf::io::Kind::STRING, "", [this]( uf::Entity&, const uf::io::Message& m ) { log.emplace_back( m.parameter.text ); by.emplace_back( m.activator ); } } );
		}
		~Bench() { for ( auto& e : entities ) uf::io::detach( *e ); entities.clear(); uf::io::forget( key ); }
		uf::Object& make( const char* name, const uf::stl::string& description, std::initializer_list<const char*> behaviors ) {
			auto& e = *entities.emplace_back( std::make_unique<uf::Object>() );
			e.setUid();
			e.setName( name );
			uf::description::describe( e, json( description ) );
			e.getComponent<uf::io::Links>().scope = uf::io::scopeOf( "test://breakable" );
			uf::io::attach( e, key );
			for ( const char* behavior : behaviors ) uf::instantiator::bind( behavior, e );
			for ( const char* behavior : behaviors ) {
				if ( uf::stl::string( behavior ) == "HealthBehavior" ) ext::HealthBehavior::initialize( e );
				if ( uf::stl::string( behavior ) == "BreakableBehavior" ) ext::BreakableBehavior::initialize( e );
			}
			return e;
		}
		// a hitter: a body of a category and mass, in no world so not simulated
		uf::Object& body( const char* name, uint32_t category, float mass ) {
			auto& e = make( name, FMT_FORMAT( R"({{ "io": {{ "name": "{}" }} }})", name ), {} );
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
		size_t count( const char* entry ) const { return std::count( log.begin(), log.end(), uf::stl::string( entry ) ); }
	};
	ext::BreakableBehavior::Metadata& breakableOf( uf::Object& e ) { return e.getComponent<ext::BreakableBehavior::Metadata>(); }
	float health( uf::Object& e ) { return e.getComponent<ext::HealthBehavior::Metadata>().health; }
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
	EXPECT_FALSE( ext::BreakableBehavior::hit( window, box, 3.0f ) ); // under 4.5 m/s
	EXPECT_FALSE( ext::BreakableBehavior::hit( window, player, 10.0f ) );
	EXPECT_FALSE( ext::BreakableBehavior::hit( window, wall, 10.0f ) ); // neither moves
	EXPECT_NEAR( health( window ), 15.0f, 0.0f );
	EXPECT_TRUE( ext::BreakableBehavior::hit( window, box, 5.0f ) ); // 5 x 4 x 0.5
	uf::io::tick( *b.state );
	EXPECT_NEAR( health( window ), 5.0f, 1.0e-5f );
	EXPECT_EQ( b.count( "OnDamaged" ), (size_t) 1 );
	EXPECT_FALSE( breakableOf( window ).run.broken );
	EXPECT_TRUE( ext::BreakableBehavior::hit( window, box, 5.0f ) );
	uf::io::tick( *b.state );
	EXPECT_TRUE( breakableOf( window ).run.broken );
	EXPECT_EQ( b.count( "OnBreak" ), (size_t) 1 );
	EXPECT_EQ( b.by.back(), box.getUid() );
	EXPECT_FALSE( ext::BreakableBehavior::hit( window, box, 50.0f ) ); // already broken
	// moving into something static uses its own mass; `immediate` breaks on the first hit; `impact` off takes no impacts
	auto& crate = b.make( "crate", breakable( "10", R"("scale": 0.1)" ), { "HealthBehavior", "BreakableBehavior" } );
	crate.getComponent<pod::PhysicsBody>().inverseMass = 1.0f / 40.0f;
	EXPECT_TRUE( ext::BreakableBehavior::hit( crate, wall, 5.0f ) ); // 5 x 40 x 0.1 = 20
	EXPECT_TRUE( breakableOf( crate ).run.broken );
	auto& glass = b.make( "glass", breakable( "100", R"("immediate": true)" ), { "HealthBehavior", "BreakableBehavior" } );
	EXPECT_TRUE( ext::BreakableBehavior::hit( glass, box, 0.5f ) );
	EXPECT_TRUE( breakableOf( glass ).run.broken );
	auto& still = b.make( "still", breakable( "1", R"("impact": false)" ), { "HealthBehavior", "BreakableBehavior" } );
	EXPECT_FALSE( ext::BreakableBehavior::hit( still, box, 50.0f ) );
})

// Break breaks it once with OnBreak by its activator, whatever its health, and is the only way at zero health; health inputs hurt it to breaking
// the engine's Kill is not its own: it removes it without OnBreak
TEST(Breakable_BreakBreaksItOnceAndKillIsNotItsOwn, {
	Bench b( 0x42520002 );
	auto& only = b.make( "b", breakable( "0", "" ), { "HealthBehavior", "BreakableBehavior" } );
	b.send( only, "RemoveHealth", uf::io::Parameter::of( 50.0f ) );
	EXPECT_FALSE( breakableOf( only ).run.broken ); // zero health: it cannot be hurt
	b.send( only, "Break", {}, 77 );
	EXPECT_TRUE( breakableOf( only ).run.broken );
	EXPECT_EQ( b.count( "OnBreak" ), (size_t) 1 );
	EXPECT_EQ( b.by.back(), (size_t) 77 );
	b.send( only, "Break" );
	EXPECT_EQ( b.count( "OnBreak" ), (size_t) 1 );
	auto& hurt = b.make( "hurt", breakable( "10", "" ), { "HealthBehavior", "BreakableBehavior" } );
	b.send( hurt, "RemoveHealth", uf::io::Parameter::of( 4.0f ) );
	EXPECT_FALSE( breakableOf( hurt ).run.broken );
	b.send( hurt, "SetHealth", uf::io::Parameter::of( 0.0f ) );
	EXPECT_TRUE( breakableOf( hurt ).run.broken );
	EXPECT_EQ( b.count( "OnBreak" ), (size_t) 2 );
	EXPECT_FALSE( uf::io::takes( hurt, "Kill" ) ); // the engine's: removes it silently
	EXPECT_TRUE( uf::io::takes( hurt, "Break" ) );
})

// a record keeps that it is broken: restored broken, without its OnBreak
TEST(Breakable_ARecordKeepsThatItIsBroken, {
	Bench b( 0x42520003 );
	const auto description = breakable( "10", "" );
	auto& a = b.make( "a", description, { "HealthBehavior", "BreakableBehavior" } );
	EXPECT_TRUE( uf::record::capture( a, a.getComponent<pod::Transform<>>() ).kind == uf::record::Kind::PRISTINE );
	b.send( a, "Break" );
	const auto captured = uf::record::capture( a, a.getComponent<pod::Transform<>>() );
	EXPECT_TRUE( captured.kind == uf::record::Kind::DIRTY );
	auto& again = b.make( "again", description, { "HealthBehavior", "BreakableBehavior" } );
	EXPECT_TRUE( uf::record::apply( again, captured.bytes ) && uf::record::settle( again, captured.bytes ) );
	uf::io::tick( *b.state );
	EXPECT_TRUE( breakableOf( again ).run.broken );
	EXPECT_EQ( b.count( "OnBreak" ), (size_t) 1 );
	b.send( again, "Break" );
	EXPECT_EQ( b.count( "OnBreak" ), (size_t) 1 );
})
