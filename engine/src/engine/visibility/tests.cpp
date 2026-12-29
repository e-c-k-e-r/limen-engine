// `test Visibility`: its fades on a private I/O clock
#include "behavior.h"
#include <limen/engine/description/description.h>
#include <limen/engine/drawable/drawable.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/ext/json/json.h>
#include <limen/utils/tests/tests.h>
#include <limen/utils/io/fmt.h>

#include <memory>

namespace {
	struct Bench {
		size_t key;
		double clock = 100.0;
		limen::io::State* state;
		limen::stl::vector<std::unique_ptr<limen::Object>> entities;
		limen::stl::vector<limen::stl::string> log;

		explicit Bench( size_t key ) : key( key ), state( limen::io::stateOf( key ) ) { state->clock = &clock; }
		~Bench() { for ( auto& e : entities ) limen::io::detach( *e ); entities.clear(); limen::io::forget( key ); }
		// one with these settings, its OnFadedIn and OnFadedOut logged
		limen::Object& make( const char* settings ) {
			auto& e = *entities.emplace_back( std::make_unique<limen::Object>() );
			e.setUid();
			ext::json::Value description;
			ext::json::decode( description, FMT_FORMAT( R"({{ "io": {{ "name": "v", "links": [ {{ "relation": "OnFadedIn", "target": "!self", "data": {{ "input": "In" }} }}, {{ "relation": "OnFadedOut", "target": "!self", "data": {{ "input": "Out" }} }} ] }}, "visibility": {{ {} }} }})", settings ) );
			limen::description::describe( e, description );
			e.getComponent<limen::io::Links>().scope = limen::io::scopeOf( "test://visibility" );
			limen::io::attach( e, key );
			e.getComponent<pod::Drawable>(); // (what it draws: none here, its colour kept)
			limen::instantiator::attach( "VisibilityBehavior", e );
			limen::VisibilityBehavior::initialize( e );
			limen::io::declare( e, limen::io::Input{ "In", limen::io::Kind::NONE, "", [this]( limen::Entity&, const limen::io::Message& ) { log.emplace_back( "in" ); } } );
			limen::io::declare( e, limen::io::Input{ "Out", limen::io::Kind::NONE, "", [this]( limen::Entity&, const limen::io::Message& ) { log.emplace_back( "out" ); } } );
			limen::io::tick( *state ); // its scene's start
			return e;
		}
		void send( limen::Object& e, const char* input, float number = 0.0f ) { limen::io::Message m; m.input = input; m.parameter = limen::io::Parameter::of( number ); limen::io::input( e, m ); limen::io::tick( *state ); }
		void run( double seconds, double dt = 0.01 ) { for ( double end = clock + seconds - 1.0e-6; clock < end; ) { clock += dt; limen::io::tick( *state ); } }
	};
	float colourOf( limen::Object& e ) { return e.getComponent<pod::Drawable>().overrides.color.w; }
}

// one unseen from its start fades in at its rate to its alpha, its draws' colour with it, then out over the seconds it is told
TEST(Visibility_ItFadesIntoSightAtItsRateAndOutOverTheSecondsItIsTold, {
	Bench b( 0x40B10001 );
	auto& e = b.make( R"("shown": false, "alpha": 0.8, "rate": 0.4)" );
	EXPECT_NEAR( limen::VisibilityBehavior::alphaOf( e ), 0.0f, 1.0e-6f );
	EXPECT_NEAR( colourOf( e ), 0.0f, 1.0e-6f );
	b.send( e, "FadeIn" );
	b.run( 1.0 );
	EXPECT_NEAR( limen::VisibilityBehavior::alphaOf( e ), 0.4f, 0.05f ); // (half way, a second in)
	EXPECT_TRUE( b.log.empty() );
	b.run( 1.2 );
	EXPECT_NEAR( limen::VisibilityBehavior::alphaOf( e ), 0.8f, 1.0e-6f );
	EXPECT_NEAR( colourOf( e ), 0.8f, 1.0e-6f );
	EXPECT_TRUE( b.log == limen::stl::vector<limen::stl::string>( { "in" } ) );
	b.send( e, "FadeOut", 0.5f );
	b.run( 0.25 );
	EXPECT_NEAR( limen::VisibilityBehavior::alphaOf( e ), 0.4f, 0.06f );
	b.run( 0.4 );
	EXPECT_NEAR( limen::VisibilityBehavior::alphaOf( e ), 0.0f, 1.0e-6f );
	EXPECT_TRUE( b.log == limen::stl::vector<limen::stl::string>( { "in", "out" } ) );
	// (seen from its start: as opaque as it says)
	auto& shown = b.make( R"("alpha": 0.5)" );
	EXPECT_NEAR( colourOf( shown ), 0.5f, 1.0e-6f );
})
