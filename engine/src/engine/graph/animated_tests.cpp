// animated textures: which frame plays when, a texture's slot and scroll as it plays, its description: `test Animated`
#include <limen/engine/graph/animated.h>
#include <limen/engine/description/description.h>
#include <limen/utils/tests/tests.h>

namespace {
	limen::graph::TextureAnimation playing( size_t frames, float seconds, uint8_t mode, bool reverse = false ) {
		limen::graph::TextureAnimation animation;
		animation.texture = "screen";
		for ( size_t i = 0; i < frames; ++i ) animation.frames.emplace_back( i ? "screen_" + std::to_string( i ) : "screen" );
		animation.seconds = seconds; animation.mode = mode; animation.reverse = reverse;
		return animation;
	}
	// a registry of a texture over the first of three flat images, behind a cube one, the animation over them
	void registry( limen::graph::Resources& resources ) {
		for ( const char* key : { "sky", "screen", "screen_1", "screen_2" } ) resources.images[key].kind = limen::renderer::TextureKind::FLAT;
		resources.images["sky"].kind = limen::renderer::TextureKind::CUBE;
		resources.textures["other"].index = 0;
		resources.textures["screen"].index = 0; // its own image's slot among the flat ones
	}
}

TEST(Animated_AFrameIsShownItsSecondsInTurn, {
	using A = limen::graph::TextureAnimation;
	const auto loop = ::playing( 3, 0.25f, A::LOOP );
	EXPECT_EQ( limen::graph::frameAt( loop, 0.0 ), (size_t) 0 );
	EXPECT_EQ( limen::graph::frameAt( loop, 0.3 ), (size_t) 1 );
	EXPECT_EQ( limen::graph::frameAt( loop, 0.6 ), (size_t) 2 );
	EXPECT_EQ( limen::graph::frameAt( loop, 0.8 ), (size_t) 0 );
	const auto bounce = ::playing( 3, 1.0f, A::BOUNCE );
	size_t seen[6];
	for ( size_t i = 0; i < 6; ++i ) seen[i] = limen::graph::frameAt( bounce, i + 0.5 );
	EXPECT_TRUE( seen[0] == 0 && seen[1] == 1 && seen[2] == 2 && seen[3] == 1 && seen[4] == 0 && seen[5] == 1 );
	const auto once = ::playing( 3, 1.0f, A::ONCE );
	EXPECT_EQ( limen::graph::frameAt( once, 100.0 ), (size_t) 2 );
	const auto back = ::playing( 3, 1.0f, A::LOOP, true );
	EXPECT_EQ( limen::graph::frameAt( back, 0.5 ), (size_t) 2 );
	EXPECT_EQ( limen::graph::frameAt( back, 1.5 ), (size_t) 1 );
	EXPECT_EQ( limen::graph::frameAt( ::playing( 1, 1.0f, A::LOOP ), 7.0 ), (size_t) 0 );
})

TEST(Animated_ATexturePlaysItsFramesSlotsAndScrollThenStopsWithIt, {
	limen::graph::Resources resources;
	::registry( resources );
	limen::graph::TextureAnimations said, played;
	said.list.emplace_back( ::playing( 3, 1.0f, limen::graph::TextureAnimation::LOOP ) );
	said.list.back().scroll = { 0.25f, 0.0f };
	limen::graph::addAnimations( played, said );
	EXPECT_TRUE( limen::graph::animationOf( played, "screen" ) != NULL && limen::graph::animationOf( played, "other" ) == NULL );

	EXPECT_FALSE( limen::graph::animateTextures( played, resources, 0.0 ) ); // its first frame, unmoved: as placed
	EXPECT_TRUE( limen::graph::animateTextures( played, resources, 1.5 ) );
	EXPECT_EQ( resources.textures["screen"].index, 1 ); // the cube is no flat slot
	EXPECT_NEAR( resources.textures["screen"].lerp.x, 0.375f, 1.0e-6f );
	EXPECT_NEAR( resources.textures["screen"].lerp.z, 1.375f, 1.0e-6f );
	EXPECT_FALSE( limen::graph::animateTextures( played, resources, 1.5 ) ); // nothing new
	EXPECT_TRUE( limen::graph::animateTextures( played, resources, 2.5 ) );
	EXPECT_EQ( resources.textures["screen"].index, 2 );
	EXPECT_EQ( resources.textures["other"].index, 0 );
	// another instance of its model's does not start it again
	limen::graph::addAnimations( played, said );
	EXPECT_FALSE( limen::graph::animateTextures( played, resources, 2.5 ) );
	// its texture given back: dropped
	resources.textures.erase( "screen" );
	EXPECT_FALSE( limen::graph::animateTextures( played, resources, 3.5 ) );
	EXPECT_TRUE( played.played.empty() );
})

TEST(Animated_ATexturesAnimationIsReadFromItsGraphsDescription, {
	ext::json::Value keys;
	ext::json::decode( keys, limen::stl::string( R"({ "textures": { "animated": [ { "texture": "screen", "frames": [ "screen", "screen_1" ], "seconds": 0.2, "mode": "bounce", "scroll": [ 0.5, 0 ] } ] } })" ) );
	const auto described = limen::description::fromKeys( keys );
	limen::graph::TextureAnimations read;
	limen::description::load( { described.get() }, limen::graph::TextureAnimations::properties(), &read );
	EXPECT_EQ( read.list.size(), (size_t) 1 );
	if ( read.list.size() != 1 ) return;
	const auto& animation = read.list[0];
	EXPECT_TRUE( animation.texture == "screen" && animation.frames.size() == 2 && animation.frames[1] == "screen_1" );
	EXPECT_NEAR( animation.seconds, 0.2f, 1.0e-6f );
	EXPECT_EQ( animation.mode, (uint8_t) limen::graph::TextureAnimation::BOUNCE );
	EXPECT_NEAR( animation.scroll.x, 0.5f, 1.0e-6f );
})

// a material's colour swung as Source's Sine swings it: a channel from its middle (a quarter period up to its most, three quarters down to its least),
// times its scale; all three of a colour's by -1; one given back stops; read from its graph's `materials.animated`
TEST(Animated_AMaterialsColourSwingsAsASineAndIsReadFromItsDescription, {
	ext::json::Value keys;
	ext::json::decode( keys, limen::stl::string( R"({ "materials": { "animated": [ { "material": "monitor", "channel": 1, "min": 0.3, "max": 0.4, "period": 1, "scale": 2.5 }, { "material": "monitor", "channel": -1, "min": 0, "max": 1, "period": 4 } ] } })" ) );
	const auto described = limen::description::fromKeys( keys );
	limen::graph::MaterialAnimations read, played;
	limen::description::load( { described.get() }, limen::graph::MaterialAnimations::properties(), &read );
	EXPECT_EQ( read.list.size(), (size_t) 2 );
	if ( read.list.size() != 2 ) return;
	const auto& g = read.list[0];
	EXPECT_NEAR( limen::graph::swingAt( g, 0.0 ), 0.35f * 2.5f, 1.0e-5f );
	EXPECT_NEAR( limen::graph::swingAt( g, 0.25 ), 0.4f * 2.5f, 1.0e-5f );
	EXPECT_NEAR( limen::graph::swingAt( g, 0.75 ), 0.3f * 2.5f, 1.0e-5f );
	limen::graph::addAnimations( played, read );
	limen::graph::Resources resources;
	resources.materials["monitor"].colorBase = { 0, 0, 0, 1 };
	EXPECT_TRUE( limen::graph::animateMaterials( played, resources, 1.0 ) ); // (a quarter of the 4 s swing: all three at 1, then green swung)
	const auto colour = resources.materials["monitor"].colorBase;
	EXPECT_NEAR( colour[0], 1.0f, 1.0e-5f ); EXPECT_NEAR( colour[2], 1.0f, 1.0e-5f );
	EXPECT_NEAR( colour[1], 1.0f, 1.0e-5f ); // (the later swing over the earlier: as listed)
	EXPECT_FALSE( limen::graph::animateMaterials( played, resources, 1.0 ) ); // (as it was)
	resources.materials.erase( "monitor" );
	EXPECT_FALSE( limen::graph::animateMaterials( played, resources, 2.0 ) );
	EXPECT_TRUE( played.played.empty() );
})
