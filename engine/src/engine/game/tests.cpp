// what New Game lists, `test Game`
#include <limen/engine/game/game.h>
#include <limen/utils/tests/tests.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/string/ext.h>

#include <algorithm>
#if !LIMEN_ENV_DREAMCAST
	#include <filesystem>
#endif

TEST(Game_AWildcardMatchesAllOfItsText, {
	EXPECT_TRUE( limen::string::globbed( "cs_office.bsp", "*.bsp" ) );
	EXPECT_TRUE( limen::string::globbed( "MEDSCI1.MIS", "*.MIS" ) );
	EXPECT_FALSE( limen::string::globbed( "MEDSCI1.MIS", "*.mis" ) );
	EXPECT_TRUE( limen::string::globbed( "de_dust2.bsp", "de_*.bsp" ) );
	EXPECT_FALSE( limen::string::globbed( "cs_office.bsp", "de_*.bsp" ) );
	EXPECT_TRUE( limen::string::globbed( "a.bsp", "?.bsp" ) );
	EXPECT_FALSE( limen::string::globbed( "a.bsp.bak", "*.bsp" ) );
	EXPECT_TRUE( limen::string::globbed( "", "*" ) );
})

#if !LIMEN_ENV_DREAMCAST
// a template's maps: what each pattern finds in its folder, once, by name; not what the pattern leaves out
TEST_WHEN(Game_ATemplatesMapsAreWhatItsPatternsFind, limen::unit_test::writable(), {
	const limen::stl::string folder = "user://tmp/game_test/";
	const auto disk = limen::vfs::resolveBase( folder );
	std::filesystem::remove_all( disk.c_str() );
	EXPECT_TRUE( limen::vfs::mkdir( folder + "maps" ) );
	for ( const char* name : { "maps/b.bsp", "maps/a.bsp", "maps/a.txt", "maps/c.bsp.bak" } ) limen::io::write( folder + name, limen::stl::vector<uint8_t>{ 1 } );
	pod::Playable playable;
	playable.maps = { "./maps/*.bsp", "./maps/a.*" };
	const auto maps = limen::game::mapsOf( playable, folder );
	EXPECT_EQ( maps.size(), size_t( 3 ) );
	if ( maps.size() == 3 ) {
		EXPECT_EQ( limen::io::filename( maps[0] ), limen::stl::string( "a.bsp" ) );
		EXPECT_EQ( limen::io::filename( maps[1] ), limen::stl::string( "a.txt" ) );
		EXPECT_EQ( limen::io::filename( maps[2] ), limen::stl::string( "b.bsp" ) );
		EXPECT_TRUE( maps[0].starts_with( "user://" ) );
	}
	std::filesystem::remove_all( disk.c_str() );
})
#endif

// the shipped scenes that say they are playable: dctest as one entry, the Source template (its add-on's) as one a map, each started in its template
TEST_WHEN(Game_TheScenesThatSayTheyArePlayableAreListedAndATemplateByItsMaps, limen::vfs::exists( "scene://dctest/scene.json" ) && limen::vfs::exists( "scene://sourceengine/maps/cs_office.bsp" ), {
	const auto games = limen::game::list();
	const auto test = std::find_if( games.begin(), games.end(), []( const pod::Game& g ) { return g.scene == "dctest"; } );
	EXPECT_TRUE( test != games.end() );
	if ( test != games.end() ) { EXPECT_TRUE( test->map.empty() ); EXPECT_TRUE( test->of.empty() ); EXPECT_FALSE( test->name.empty() ); }
	const auto office = std::find_if( games.begin(), games.end(), []( const pod::Game& g ) { return g.name == "cs_office"; } );
	EXPECT_TRUE( office != games.end() );
	if ( office != games.end() ) {
		EXPECT_EQ( office->scene, limen::stl::string( "sourceengine" ) );
		EXPECT_EQ( office->map, limen::stl::string( "scene://sourceengine/maps/cs_office.bsp" ) );
		EXPECT_FALSE( office->of.empty() );
	}
	EXPECT_TRUE( std::none_of( games.begin(), games.end(), []( const pod::Game& g ) { return g.scene.starts_with( "zz_" ); } ) );
})
