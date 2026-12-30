// Source's choreographed scenes as timelines (ext::valve::scene): every packed scene of a game's scenes.image unpacked (limen::lzma), GLaDOS's
// first lines and triggers read, `test Valve_Scene`
#include <limen/ext/valve/scenes.h>
#include <limen/utils/io/lzma.h>
#include <limen/utils/io/file.h>
#include <limen/utils/tests/tests.h>
#include <cstring>

TEST_WHEN(Valve_SceneImagesUnpackWhole, limen::io::exists( "valve://scenes/scenes.image" ), {
	limen::stl::vector<uint8_t> image;
	EXPECT_TRUE( limen::io::readAsBuffer( image, "valve://scenes/scenes.image" ) );
	if ( image.size() < 20 ) return;
	int32_t scenes = 0, entries = 0;
	std::memcpy( &scenes, image.data() + 8, 4 ); std::memcpy( &entries, image.data() + 16, 4 );
	size_t packed = 0, whole = 0;
	for ( int32_t i = 0; i < scenes; ++i ) {
		int32_t offset = 0, length = 0;
		std::memcpy( &offset, image.data() + entries + i * 16 + 4, 4 ); std::memcpy( &length, image.data() + entries + i * 16 + 8, 4 );
		if ( length < 4 || std::memcmp( image.data() + offset, "LZMA", 4 ) != 0 ) continue;
		++packed;
		limen::stl::vector<uint8_t> scene;
		if ( limen::lzma::decodeValve( image.data() + offset, length, scene ) && scene.size() >= 4 && std::memcmp( scene.data(), "bvcd", 4 ) == 0 ) ++whole;
	}
	EXPECT_GT( packed, (size_t) 0 );
	EXPECT_EQ( whole, packed );
})

TEST_WHEN(Valve_SceneGladosFirstLinesAndTriggers, limen::io::exists( "valve://maps/testchmb_a_00.bsp" ), {
	limen::timeline::Timeline timeline;
	EXPECT_TRUE( ext::valve::scene( "scenes/test_chamber/ai_00_a_entry.vcd", timeline ) );
	size_t said = 0, fired = 0, captioned = 0;
	for ( const auto& event : timeline.events ) {
		if ( event.kind == limen::timeline::Event::SAY ) { ++said; captioned += !event.caption.empty(); EXPECT_EQ( event.actor, limen::stl::string( "Aperture_AI" ) ); }
		else ++fired;
	}
	EXPECT_EQ( said, (size_t) 9 ); // (its two dings among them)
	EXPECT_EQ( fired, (size_t) 2 );
	EXPECT_GE( captioned, (size_t) 7 );
	EXPECT_TRUE( !timeline.events.empty() && timeline.events.front().what == "script:Portal.ding_on" );
	EXPECT_NEAR( timeline.events.front().start, 20.27f, 0.01f );
	// (the engine's load sorts them and finds its end)
	limen::timeline::Timeline loaded;
	EXPECT_TRUE( limen::timeline::load( "scenes/test_chamber/ai_00_a_entry.vcd", loaded ) );
	EXPECT_NEAR( loaded.length, 60.05f, 0.01f );
})

// an actor's parts in a scene (d1_canals' airboat scene): its clips played, its moves to and its turns to face targets, each its actor's
TEST_WHEN(Valve_SceneActorsPartsAreTheirs, limen::io::exists( "valve://maps/d1_canals_06.bsp" ), {
	limen::timeline::Timeline timeline;
	EXPECT_TRUE( ext::valve::scene( "scenes/canals/airboat.vcd", timeline ) );
	size_t n[6] = {};
	for ( const auto& event : timeline.events ) {
		++n[(int) event.kind];
		if ( event.kind >= limen::timeline::Event::PLAY ) { EXPECT_FALSE( event.actor.empty() ); EXPECT_FALSE( event.what.empty() ); }
	}
	EXPECT_EQ( n[limen::timeline::Event::PLAY], (size_t) 3 );
	EXPECT_EQ( n[limen::timeline::Event::MOVE], (size_t) 1 );
	EXPECT_EQ( n[limen::timeline::Event::FACE], (size_t) 1 );
})
