// What a shadow map is drawn again for (`test Shadows`)
#include "behavior.h"
#include <uf/engine/description/description.h>
#include <uf/engine/graph/graph.h>
#include <uf/utils/math/quaternion.h>
#include <uf/utils/tests/tests.h>
#include <uf/engine/property/property.h>

namespace {
	using Candidate = ext::LightBehavior::ShadowCandidate;
	Candidate make( size_t index, bool never, bool dirty, uint64_t drawn ) { Candidate c; c.index = index; c.never = never; c.dirty = dirty; c.drawn = drawn; return c; }
}

TEST(Shadows_AMapThatNothingChangedInIsNotDrawn, {
	uf::stl::vector<Candidate> candidates = { make( 0, false, false, 10 ), make( 1, false, false, 3 ), make( 2, false, false, 0 ) };
	EXPECT_EQ( ext::LightBehavior::chooseRedraws( candidates, 4, 1000, 30 ).size(), size_t( 0 ) );
	EXPECT_EQ( ext::LightBehavior::chooseRedraws( {}, 4, 1000, 30 ).size(), size_t( 0 ) );
})

TEST(Shadows_AMapThatWasNeverDrawnGoesFirst, {
	uf::stl::vector<Candidate> candidates = { make( 0, false, true, 5 ), make( 1, false, true, 9 ), make( 2, true, true, 0 ) };
	const auto out = ext::LightBehavior::chooseRedraws( candidates, 8, 1000, 30 );
	EXPECT_EQ( out.size(), size_t( 3 ) );
	EXPECT_EQ( out[0], size_t( 2 ) );
	EXPECT_EQ( out[1], size_t( 0 ) ); // drawn at 5, longer ago than 9
	EXPECT_EQ( out[2], size_t( 1 ) );
})

TEST(Shadows_OneThatHasWaitedTooLongGoesBeforeTheNearest, {
	// after 30 frames a starved far map is drawn before the nearest ones
	uf::stl::vector<Candidate> candidates = { make( 0, false, true, 990 ), make( 1, false, true, 940 ), make( 2, false, true, 995 ), make( 3, false, true, 900 ) };
	const auto out = ext::LightBehavior::chooseRedraws( candidates, 3, 1000, 30 );
	EXPECT_EQ( out.size(), size_t( 3 ) );
	EXPECT_EQ( out[0], size_t( 3 ) ); // 100 frames
	EXPECT_EQ( out[1], size_t( 1 ) ); // 60
	EXPECT_EQ( out[2], size_t( 0 ) );
})

TEST(Shadows_OnesThatChangedAreDrawnNearestFirst, {
	// the ones that were drawn a few frames ago are drawn again as they come: the nearest first
	uf::stl::vector<Candidate> candidates = { make( 4, false, true, 999 ), make( 2, false, true, 990 ), make( 6, false, true, 995 ) };
	const auto out = ext::LightBehavior::chooseRedraws( candidates, 2, 1000, 30 );
	EXPECT_EQ( out.size(), size_t( 2 ) );
	EXPECT_EQ( out[0], size_t( 4 ) );
	EXPECT_EQ( out[1], size_t( 2 ) );
})

TEST(Shadows_OnesDrawnAtTheSameTimeGoNearestFirst, {
	// with the cache off all are as old as each other, the nearest `update` are drawn each frame
	uf::stl::vector<Candidate> candidates = { make( 7, false, true, 0 ), make( 3, false, true, 0 ), make( 5, false, true, 0 ), make( 1, false, true, 0 ) };
	const auto out = ext::LightBehavior::chooseRedraws( candidates, 3, 1000, 30 );
	EXPECT_EQ( out.size(), size_t( 3 ) );
	EXPECT_EQ( out[0], size_t( 7 ) );
	EXPECT_EQ( out[1], size_t( 3 ) );
	EXPECT_EQ( out[2], size_t( 5 ) );
})

TEST(Shadows_ABudgetOfNoneDrawsNone, {
	uf::stl::vector<Candidate> candidates = { make( 0, true, true, 0 ) };
	EXPECT_EQ( ext::LightBehavior::chooseRedraws( candidates, 0, 1000, 30 ).size(), size_t( 0 ) );
})

TEST(Shadows_ASunsCascadesAreAsTheirMapsAreMade, {
	const uf::stl::vector<float> cascades = { 6.0f, 20.0f };
	const pod::Quaternion<> orientation = uf::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, 0.8f );
	const size_t resolution = 2048;
	const pod::Vector3f eye = { 10.3f, 2.0f, 5.1f };
	const uint64_t key = ext::LightBehavior::cascadeKey( cascades, orientation, eye, resolution );
	EXPECT_EQ( ext::LightBehavior::cascadeKey( cascades, orientation, eye, resolution ), key );
	EXPECT_EQ( ext::LightBehavior::cascadeKey( cascades, orientation, pod::Vector3f{ 10.3f + 1.0e-5f, 2.0f, 5.1f }, resolution ), key );
	// across a texel is another map
	EXPECT_TRUE( ext::LightBehavior::cascadeKey( cascades, orientation, pod::Vector3f{ 10.3f + 0.5f, 2.0f, 5.1f }, resolution ) != key );
	// and another light, or another turn of the sun, is another
	EXPECT_TRUE( ext::LightBehavior::cascadeKey( cascades, uf::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, 0.9f ), eye, resolution ) != key );
	EXPECT_TRUE( ext::LightBehavior::cascadeKey( { 6.0f, 21.0f }, orientation, eye, resolution ) != key );
})

// while a bake goes on, a sun's maps are of the world's box: where the eye is says nothing of them, the box and the sun's turn do
TEST(Shadows_ASunsMapsOfTheWorldDoNotFollowTheEye, {
	const uf::stl::vector<float> cascades = { 6.0f, 20.0f };
	const pod::Quaternion<> orientation = uf::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, 0.8f );
	const pod::AABB world = { { -20, -1, -12 }, { 20, 15, 12 } };
	const uint64_t key = ext::LightBehavior::cascadeKey( cascades, orientation, pod::Vector3f{ 0, 2, 0 }, 2048, &world );
	EXPECT_EQ( ext::LightBehavior::cascadeKey( cascades, orientation, pod::Vector3f{ 15, 2, -8 }, 2048, &world ), key );
	EXPECT_TRUE( ext::LightBehavior::cascadeKey( cascades, orientation, pod::Vector3f{ 0, 2, 0 }, 2048 ) != key );
	const pod::AABB grown = { { -20, -1, -12 }, { 21, 15, 12 } };
	EXPECT_TRUE( ext::LightBehavior::cascadeKey( cascades, orientation, pod::Vector3f{ 0, 2, 0 }, 2048, &grown ) != key );
	EXPECT_TRUE( ext::LightBehavior::cascadeKey( cascades, uf::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, 0.9f ), pod::Vector3f{ 0, 2, 0 }, 2048, &world ) != key );
})

// how far a light reaches (the scene's range of it): `range`, or its shadow camera's planes when they are bounded; [ near, 0 ] (a far plane at
// infinity, the default light's) leaves it as it was (`test Shadows`)
TEST(Shadows_ALightReachesAsItsRangeOrItsBoundedPlanesSay, {
	uf::Object self;
	const auto reach = [&]( const char* text ) {
		ext::LightBehavior::Metadata metadata;
		uf::Serializer json;
		json.deserialize( uf::stl::string( text ) );
		uf::description::read( json, metadata );
		metadata.reached();
		return std::max( metadata.radius.x, metadata.radius.y );
	};
	EXPECT_NEAR( reach( R"({ "light": { "radius": [ 0.5, 0 ] } })" ), 32.0f, 1.0e-4f ); // (unbounded: the default)
	EXPECT_NEAR( reach( R"({ "light": { "radius": [ 12, 0.001 ] } })" ), 12.0f, 1.0e-4f ); // (an importer's: its range, its near)
	EXPECT_NEAR( reach( R"({ "light": { "radius": [ 0.5, 0 ], "range": 7 } })" ), 7.0f, 1.0e-4f );
	EXPECT_NEAR( reach( R"({ "light": {} })" ), 32.0f, 1.0e-4f );
})

// a light's properties read an older file as the table does (a sun by its other name, a cone from its fov, a map's size as one number, an importer's bias
// number said nothing of the map's), and a save writes only what differs, which reads back the same (`test Shadows`)
TEST(Shadows_ALightsPropertiesReadAnOlderFileAndSaveWhatDiffers, {
	uf::Object self;
	ext::LightBehavior::Metadata metadata;
	uf::Serializer json;
	json.deserialize( uf::stl::string( R"({ "light": { "type": "sun", "fov": 60, "dynamic": true, "bias": 0.5, "resolution": 512, "color": [ 1, 0, 0 ], "power": 3 },
		"system": { "renderer": { "mode": "once" } } })" ) );
	uf::description::read( json, metadata );
	metadata.reached();
	EXPECT_EQ( metadata.type, 4 ); EXPECT_TRUE( metadata.dynamic );
	EXPECT_NEAR( metadata.coneOuter, 30.0f, 1.0e-4f ); EXPECT_NEAR( metadata.coneInner, 22.5f, 1.0e-4f );
	EXPECT_EQ( metadata.resolution.x, 512u ); EXPECT_EQ( metadata.resolution.y, 512u );
	EXPECT_NEAR( metadata.map.constant, 0.00005f, 1.0e-7f ); EXPECT_NEAR( metadata.bias, 0.0f, 1.0e-7f );
	EXPECT_EQ( metadata.renderer.mode, uf::stl::string( "once" ) );

	ext::json::Value saved;
	uf::property::save( metadata, saved );
	EXPECT_EQ( saved["light"]["type"].as<uf::stl::string>( "" ), uf::stl::string( "directional" ) );
	EXPECT_FALSE( saved["light"].contains( "global" ) ); // (its default)
	EXPECT_FALSE( saved["light"].contains( "attenuation" ) );
	ext::LightBehavior::Metadata again;
	uf::Serializer back; (ext::json::Value&) back = saved;
	uf::description::read( back, again );
	again.reached();
	for ( const auto& property : ext::LightBehavior::Metadata::properties().properties ) EXPECT_TRUE( property.codec->equal( property.in( &metadata ), property.in( &again ) ) );

	// its shadow camera's planes are as written (a far of 0: at infinity, the template's), whatever its reach is
	ext::LightBehavior::Metadata planes;
	uf::Serializer infinite; infinite.deserialize( uf::stl::string( R"({ "light": { "radius": [ 0.5, 0 ] } })" ) );
	uf::description::read( infinite, planes );
	planes.reached();
	EXPECT_NEAR( planes.planes.x, 0.5f, 1.0e-6f ); EXPECT_NEAR( planes.planes.y, 0.0f, 1.0e-6f );
	EXPECT_NEAR( std::max( planes.radius.x, planes.radius.y ), 32.0f, 1.0e-4f );
})

// an entity's light is set by its property's name, through what it is bound to; what it does not have is said (`test Shadows`)
TEST(Shadows_AnEntitysLightIsSetByItsPropertysName, {
	uf::Object self;
	auto& metadata = self.getComponent<ext::LightBehavior::Metadata>();
	EXPECT_EQ( uf::property::set( self, "light.power", ext::json::Value( 7.5 ) ), uf::stl::string( "" ) );
	EXPECT_NEAR( metadata.power, 7.5f, 1.0e-4f );
	EXPECT_EQ( uf::property::get( self, "light.type" ).as<uf::stl::string>( "" ), uf::stl::string( "point" ) );
	EXPECT_FALSE( uf::property::set( self, "light.power", ext::json::Value( -1.0 ) ).empty() );
	EXPECT_FALSE( uf::property::set( self, "light.wattage", ext::json::Value( 1.0 ) ).empty() );
	bool listed = false;
	for ( const auto& bound : uf::property::of( self ) ) listed = listed || bound.binding->table == &ext::LightBehavior::Metadata::properties();
	EXPECT_TRUE( listed );
})
