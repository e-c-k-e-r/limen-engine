// Source's particle systems (ext::valve::readPcf): Portal's portals.pcf read as the engine's emitters, `test Valve_Pcf`
#include <limen/ext/valve/pcf.h>
#include <limen/ext/valve/vtf.h>
#include <limen/utils/io/file.h>
#include <limen/utils/tests/tests.h>
#include <cmath>

TEST_WHEN(Valve_PcfPortalsEffectsAreEmitters, limen::io::exists( "valve://particles/portals.pcf" ), {
	limen::stl::vector<uint8_t> bytes;
	EXPECT_TRUE( limen::io::readAsBuffer( bytes, "valve://particles/portals.pcf" ) );
	limen::stl::unordered_map<limen::stl::string, ext::valve::ParticleEffect> effects;
	EXPECT_TRUE( ext::valve::readPcf( bytes, effects ) );
	// the blue portal's edge: 300 a second on a flattened sphere's surface, sprite trails, fading out, its material its picture
	const auto found = effects.find( "portal_1_edge" );
	EXPECT_TRUE( found != effects.end() && !found->second.parts.empty() );
	if ( found == effects.end() || found->second.parts.empty() ) return;
	const auto& part = found->second.parts.front();
	EXPECT_NEAR( part.settings.rate, 300.0f, 1.0e-3f );
	EXPECT_EQ( part.settings.shape, pod::ParticleSettings::SPHERE );
	EXPECT_TRUE( part.settings.surface );
	EXPECT_EQ( part.settings.facing, pod::ParticleSettings::VELOCITY );
	EXPECT_NEAR( part.settings.colorEnd.w, 0.0f, 1.0e-6f );
	EXPECT_EQ( part.image, limen::stl::string( "valve://materials/effects/portal_1_particle.vmt" ) );
	// a child's own part after its parent's
	const auto close = effects.find( "portal_2_close" );
	EXPECT_TRUE( close != effects.end() && close->second.parts.size() >= 2 );
})

TEST_WHEN(Valve_PcfEffectsByNameAreTheGames, limen::io::exists( "valve://particles/cleansers.pcf" ), {
	// every mounted game's, Portal's emancipation grid's sparks among them
	limen::stl::vector<limen::particles::Part> parts;
	EXPECT_TRUE( limen::particles::effect( "portal_cleanser", parts ) );
	EXPECT_TRUE( !parts.empty() );
	// a sheet of streaks flowing across it: a box of offsets 128 units across its field and 2 through it, along its forward either way up to 100 units
	// a second, gone with its fade at a second
	if ( !parts.empty() ) {
		const auto& s = parts.front().settings;
		EXPECT_EQ( s.shape, pod::ParticleSettings::BOX );
		EXPECT_NEAR( s.extents.x, 0.0254f, 1.0e-4f );
		EXPECT_NEAR( s.extents.y, 1.6256f, 1.0e-3f );
		EXPECT_NEAR( s.extents.z, 1.6256f, 1.0e-3f );
		EXPECT_NEAR( s.spread, 0.0f, 1.0e-6f );
		EXPECT_NEAR( std::fabs( s.direction.z ), 1.0f, 1.0e-5f );
		EXPECT_NEAR( s.speed.x, -2.54f, 1.0e-3f );
		EXPECT_NEAR( s.speed.y, 2.54f, 1.0e-3f );
		EXPECT_NEAR( s.lifetime.x, 1.0f, 1.0e-5f );
	}
	EXPECT_TRUE( !limen::particles::effect( "no_such_effect", parts ) );
})

// the mist over Portal's goo: its smoke a sheet's single frames (particle/smoke1's VTF 7.3, its picture after its sheet), each particle one of them at
// random, lying level (render_animated_sprites' orientation_type 2), `test Valve_PcfMist`
TEST_WHEN(Valve_PcfMistIsLevelSheetFramesAtRandom, limen::io::exists( "valve://particles/environment.pcf" ) && limen::io::exists( "valve://materials/particle/smoke1/smoke1.vtf" ), {
	limen::stl::vector<limen::particles::Part> parts;
	EXPECT_TRUE( limen::particles::effect( "water_mist_1024_512", parts ) );
	if ( parts.empty() ) return;
	const auto& part = parts.front();
	EXPECT_EQ( part.settings.facing, pod::ParticleSettings::LEVEL );
	EXPECT_LT( part.fps, 0.0f );
	EXPECT_EQ( part.columns, 6u );
	EXPECT_EQ( part.rows, 1u );
	EXPECT_NEAR( part.region.w, 0.662f, 0.01f ); // (its frames in its top two thirds)
	// its picture read from where its resources say, after its sheet: smoke, not the sheet's numbers
	pod::Image image;
	EXPECT_TRUE( ext::valve::loadVtf( image, "valve://materials/particle/smoke1/smoke1.vtf" ) );
	size_t clear = 0;
	for ( size_t i = 3; i < image.pixels.size(); i += 4 ) clear += image.pixels[i] == 0;
	EXPECT_GT( clear, image.pixels.size() / 4 / 4 ); // (much of a puff's sheet is clear)
})
