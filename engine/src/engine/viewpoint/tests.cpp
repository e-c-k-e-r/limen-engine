// `test Viewpoint`: what the scene is seen from as viewpoints are turned on and off
#include "behavior.h"
#include <limen/engine/viewpoint/viewpoint.h>
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/ext/json/json.h>
#include <limen/utils/camera/camera.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/tests/tests.h>
#include <limen/utils/io/fmt.h>

#include <memory>

namespace {
	struct Bench {
		size_t key;
		double clock = 100.0;
		limen::io::State* state;
		limen::stl::vector<std::unique_ptr<limen::Object>> entities;
		explicit Bench( size_t key ) : key( key ), state( limen::io::stateOf( key ) ) { state->clock = &clock; }
		~Bench() { for ( auto& e : entities ) { limen::ViewpointBehavior::destroy( *e ); limen::io::detach( *e ); } entities.clear(); limen::io::forget( key ); }
		limen::Object& make( const char* settings, const pod::Vector3f& at ) {
			auto& e = *entities.emplace_back( std::make_unique<limen::Object>() );
			e.setUid();
			ext::json::Value description;
			ext::json::decode( description, FMT_FORMAT( R"({{ "viewpoint": {{ {} }} }})", settings ) );
			limen::description::describe( e, description );
			e.getComponent<pod::Transform<>>().position = at;
			limen::io::attach( e, key );
			limen::instantiator::attach( "ViewpointBehavior", e );
			limen::ViewpointBehavior::initialize( e );
			limen::io::tick( *state ); // its scene's start
			return e;
		}
		void send( limen::Object& e, const char* input ) { limen::io::Message m; m.input = input; limen::io::input( e, m ); limen::io::tick( *state ); }
	};
}

// one on from its start is seen from, its camera where it is; the latest turned on is seen from, the earlier again as it goes off; one that does
// not hold leaves the player free
TEST(Viewpoint_TheLatestOnIsSeenFromAndTheEarlierAgainAsItGoesOff, {
	Bench b( 0x40B30001 );
	auto& first = b.make( R"("on": true)", { 1, 2, 3 } );
	EXPECT_TRUE( limen::viewpoint::current() == &first );
	EXPECT_TRUE( limen::viewpoint::holds() );
	EXPECT_NEAR( first.getComponent<pod::Camera>().transform.position.z, 3.0f, 1.0e-6f );
	auto& second = b.make( R"("holds": false)", { 4, 5, 6 } );
	EXPECT_TRUE( limen::viewpoint::current() == &first ); // (off until enabled)
	b.send( second, "Enable" );
	EXPECT_TRUE( limen::viewpoint::current() == &second );
	EXPECT_FALSE( limen::viewpoint::holds() );
	b.send( second, "Disable" );
	EXPECT_TRUE( limen::viewpoint::current() == &first );
	b.send( first, "Disable" );
	EXPECT_TRUE( limen::viewpoint::current() == nullptr );
	EXPECT_FALSE( limen::viewpoint::holds() );
})
