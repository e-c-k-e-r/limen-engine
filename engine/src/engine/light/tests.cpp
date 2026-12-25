// What a shadow map is drawn again for (`test Shadows`)
#include <limen/engine/light/behavior.h>
#include <limen/engine/description/description.h>
#include <limen/engine/graph/graph.h>
#include <limen/utils/math/quaternion.h>
#include <limen/utils/tests/tests.h>
#include <limen/engine/property/property.h>

namespace {
	using Candidate = limen::LightBehavior::ShadowCandidate;
	Candidate make( size_t index, bool never, bool dirty, uint64_t drawn ) { Candidate c; c.index = index; c.never = never; c.dirty = dirty; c.drawn = drawn; return c; }
}

TEST(Shadows_AMapThatNothingChangedInIsNotDrawn, {
	limen::stl::vector<Candidate> candidates = { make( 0, false, false, 10 ), make( 1, false, false, 3 ), make( 2, false, false, 0 ) };
	EXPECT_EQ( limen::LightBehavior::chooseRedraws( candidates, 4, 1000, 30 ).size(), size_t( 0 ) );
	EXPECT_EQ( limen::LightBehavior::chooseRedraws( {}, 4, 1000, 30 ).size(), size_t( 0 ) );
})

TEST(Shadows_AMapThatWasNeverDrawnGoesFirst, {
	limen::stl::vector<Candidate> candidates = { make( 0, false, true, 5 ), make( 1, false, true, 9 ), make( 2, true, true, 0 ) };
	const auto out = limen::LightBehavior::chooseRedraws( candidates, 8, 1000, 30 );
	EXPECT_EQ( out.size(), size_t( 3 ) );
	EXPECT_EQ( out[0], size_t( 2 ) );
	EXPECT_EQ( out[1], size_t( 0 ) ); // drawn at 5, longer ago than 9
	EXPECT_EQ( out[2], size_t( 1 ) );
})

TEST(Shadows_OneThatHasWaitedTooLongGoesBeforeTheNearest, {
	// after 30 frames a starved far map is drawn before the nearest ones
	limen::stl::vector<Candidate> candidates = { make( 0, false, true, 990 ), make( 1, false, true, 940 ), make( 2, false, true, 995 ), make( 3, false, true, 900 ) };
	const auto out = limen::LightBehavior::chooseRedraws( candidates, 3, 1000, 30 );
	EXPECT_EQ( out.size(), size_t( 3 ) );
	EXPECT_EQ( out[0], size_t( 3 ) ); // 100 frames
	EXPECT_EQ( out[1], size_t( 1 ) ); // 60
	EXPECT_EQ( out[2], size_t( 0 ) );
})

TEST(Shadows_OnesThatChangedAreDrawnNearestFirst, {
	// the ones that were drawn a few frames ago are drawn again as they come: the nearest first
	limen::stl::vector<Candidate> candidates = { make( 4, false, true, 999 ), make( 2, false, true, 990 ), make( 6, false, true, 995 ) };
	const auto out = limen::LightBehavior::chooseRedraws( candidates, 2, 1000, 30 );
	EXPECT_EQ( out.size(), size_t( 2 ) );
	EXPECT_EQ( out[0], size_t( 4 ) );
	EXPECT_EQ( out[1], size_t( 2 ) );
})

TEST(Shadows_OnesDrawnAtTheSameTimeGoNearestFirst, {
	// with the cache off all are as old as each other, the nearest `update` are drawn each frame
	limen::stl::vector<Candidate> candidates = { make( 7, false, true, 0 ), make( 3, false, true, 0 ), make( 5, false, true, 0 ), make( 1, false, true, 0 ) };
	const auto out = limen::LightBehavior::chooseRedraws( candidates, 3, 1000, 30 );
	EXPECT_EQ( out.size(), size_t( 3 ) );
	EXPECT_EQ( out[0], size_t( 7 ) );
	EXPECT_EQ( out[1], size_t( 3 ) );
	EXPECT_EQ( out[2], size_t( 5 ) );
})

TEST(Shadows_ABudgetOfNoneDrawsNone, {
	limen::stl::vector<Candidate> candidates = { make( 0, true, true, 0 ) };
	EXPECT_EQ( limen::LightBehavior::chooseRedraws( candidates, 0, 1000, 30 ).size(), size_t( 0 ) );
})

TEST(Shadows_ASunsCascadeKeyChangesOnlyAcrossATexelOrWithTheLight, {
	const limen::stl::vector<float> cascades = { 6.0f, 20.0f };
	const pod::Quaternion<> orientation = limen::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, 0.8f );
	const size_t resolution = 2048;
	const pod::Vector3f eye = { 10.3f, 2.0f, 5.1f };
	const uint64_t key = limen::LightBehavior::cascadeKey( cascades, orientation, eye, resolution );
	EXPECT_EQ( limen::LightBehavior::cascadeKey( cascades, orientation, eye, resolution ), key );
	EXPECT_EQ( limen::LightBehavior::cascadeKey( cascades, orientation, pod::Vector3f{ 10.3f + 1.0e-5f, 2.0f, 5.1f }, resolution ), key );
	// across a texel is another map
	EXPECT_TRUE( limen::LightBehavior::cascadeKey( cascades, orientation, pod::Vector3f{ 10.3f + 0.5f, 2.0f, 5.1f }, resolution ) != key );
	// as are other cascades or another sun angle
	EXPECT_TRUE( limen::LightBehavior::cascadeKey( cascades, limen::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, 0.9f ), eye, resolution ) != key );
	EXPECT_TRUE( limen::LightBehavior::cascadeKey( { 6.0f, 21.0f }, orientation, eye, resolution ) != key );
})

// during a bake a sun's maps cover the world box: they follow the box and the sun's angle, not the eye
TEST(Shadows_ASunsMapsOfTheWorldDoNotFollowTheEye, {
	const limen::stl::vector<float> cascades = { 6.0f, 20.0f };
	const pod::Quaternion<> orientation = limen::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, 0.8f );
	const pod::AABB world = { { -20, -1, -12 }, { 20, 15, 12 } };
	const uint64_t key = limen::LightBehavior::cascadeKey( cascades, orientation, pod::Vector3f{ 0, 2, 0 }, 2048, &world );
	EXPECT_EQ( limen::LightBehavior::cascadeKey( cascades, orientation, pod::Vector3f{ 15, 2, -8 }, 2048, &world ), key );
	EXPECT_TRUE( limen::LightBehavior::cascadeKey( cascades, orientation, pod::Vector3f{ 0, 2, 0 }, 2048 ) != key );
	const pod::AABB grown = { { -20, -1, -12 }, { 21, 15, 12 } };
	EXPECT_TRUE( limen::LightBehavior::cascadeKey( cascades, orientation, pod::Vector3f{ 0, 2, 0 }, 2048, &grown ) != key );
	EXPECT_TRUE( limen::LightBehavior::cascadeKey( cascades, limen::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, 0.9f ), pod::Vector3f{ 0, 2, 0 }, 2048, &world ) != key );
})

// a light's reach: `range`, else its shadow camera's planes when bounded; [ near, 0 ], the default's far plane at infinity, keeps the default (`test Shadows`)
TEST(Shadows_ALightReachesItsRangeElseItsBoundedPlanes, {
	limen::Object self;
	const auto reach = [&]( const char* text ) {
		limen::LightBehavior::State metadata;
		ext::json::Value json;
		ext::json::decode( json, limen::stl::string( text ) );
		limen::description::read( json, metadata );
		limen::LightBehavior::reached( metadata );
		return std::max( metadata.radius.x, metadata.radius.y );
	};
	EXPECT_NEAR( reach( R"({ "light": { "radius": [ 0.5, 0 ] } })" ), 32.0f, 1.0e-4f ); // unbounded: the default
	EXPECT_NEAR( reach( R"({ "light": { "radius": [ 12, 0.001 ] } })" ), 12.0f, 1.0e-4f ); // an importer's range, near order
	EXPECT_NEAR( reach( R"({ "light": { "radius": [ 0.5, 0 ], "range": 7 } })" ), 7.0f, 1.0e-4f );
	EXPECT_NEAR( reach( R"({ "light": {} })" ), 32.0f, 1.0e-4f );
})

// older files: "sun" for directional, a cone from its fov, a square map size as one number, an importer's plain bias number ignored;
// a save writes only what differs and reads back the same (`test Shadows`)
TEST(Shadows_ALightsPropertiesReadAnOlderFileAndSaveWhatDiffers, {
	limen::Object self;
	limen::LightBehavior::State metadata;
	ext::json::Value json;
	ext::json::decode( json, limen::stl::string( R"({ "light": { "type": "sun", "fov": 60, "dynamic": true, "bias": 0.5, "resolution": 512, "color": [ 1, 0, 0 ], "power": 3 },
		"system": { "renderer": { "mode": "once" } } })" ) );
	limen::description::read( json, metadata );
	limen::LightBehavior::reached( metadata );
	EXPECT_EQ( metadata.type, limen::LightBehavior::DIRECTIONAL ); EXPECT_TRUE( metadata.dynamic );
	EXPECT_NEAR( metadata.coneOuter, 30.0f, 1.0e-4f ); EXPECT_NEAR( metadata.coneInner, 22.5f, 1.0e-4f );
	EXPECT_EQ( metadata.resolution.x, 512u ); EXPECT_EQ( metadata.resolution.y, 512u );
	EXPECT_NEAR( metadata.map.constant, 0.00005f, 1.0e-7f ); EXPECT_NEAR( metadata.bias, 0.0f, 1.0e-7f );
	EXPECT_EQ( metadata.renderer.mode, limen::stl::string( "once" ) );

	ext::json::Value saved;
	limen::property::save( metadata, saved );
	EXPECT_EQ( saved["light"]["type"].as<limen::stl::string>( "" ), limen::stl::string( "directional" ) );
	EXPECT_FALSE( saved["light"].contains( "global" ) ); // default
	EXPECT_FALSE( saved["light"].contains( "attenuation" ) );
	limen::LightBehavior::State again;
	ext::json::Value back = saved;
	limen::description::read( back, again );
	limen::LightBehavior::reached( again );
	for ( const auto& property : limen::LightBehavior::State::properties().properties ) EXPECT_TRUE( property.codec->equal( property.in( &metadata ), property.in( &again ) ) );

	// its shadow camera's planes stay as written, a far of 0 at infinity, whatever its reach
	limen::LightBehavior::State planes;
	ext::json::Value infinite; ext::json::decode( infinite, limen::stl::string( R"({ "light": { "radius": [ 0.5, 0 ] } })" ) );
	limen::description::read( infinite, planes );
	limen::LightBehavior::reached( planes );
	EXPECT_NEAR( planes.planes.x, 0.5f, 1.0e-6f ); EXPECT_NEAR( planes.planes.y, 0.0f, 1.0e-6f );
	EXPECT_NEAR( std::max( planes.radius.x, planes.radius.y ), 32.0f, 1.0e-4f );
})

// an entity's light is set by property name through its binding; an unknown name is an error (`test Shadows`)
TEST(Shadows_AnEntitysLightIsSetByItsPropertysName, {
	limen::Object self;
	auto& metadata = self.getComponent<limen::LightBehavior::State>();
	EXPECT_EQ( limen::property::set( self, "light.power", ext::json::Value( 7.5 ) ), limen::stl::string( "" ) );
	EXPECT_NEAR( metadata.power, 7.5f, 1.0e-4f );
	EXPECT_EQ( limen::property::get( self, "light.type" ).as<limen::stl::string>( "" ), limen::stl::string( "point" ) );
	EXPECT_FALSE( limen::property::set( self, "light.power", ext::json::Value( -1.0 ) ).empty() );
	EXPECT_FALSE( limen::property::set( self, "light.wattage", ext::json::Value( 1.0 ) ).empty() );
	bool listed = false;
	for ( const auto& bound : limen::property::of( self ) ) listed = listed || bound.binding->table == &limen::LightBehavior::State::properties();
	EXPECT_TRUE( listed );
})
