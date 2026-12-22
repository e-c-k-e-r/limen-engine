// what New Game lists, `test Game`
#include <uf/engine/game/game.h>
#include <uf/utils/tests/tests.h>
#include <uf/utils/io/vfs.h>
#include <uf/utils/io/file.h>
#include <uf/utils/io/fmt.h>
#include <uf/utils/string/ext.h>

#include <algorithm>
#if !UF_ENV_DREAMCAST
	#include <filesystem>
#endif

TEST(Game_AWildcardMatchesAllOfItsText, {
	EXPECT_TRUE( uf::string::globbed( "cs_office.bsp", "*.bsp" ) );
	EXPECT_TRUE( uf::string::globbed( "MEDSCI1.MIS", "*.MIS" ) );
	EXPECT_FALSE( uf::string::globbed( "MEDSCI1.MIS", "*.mis" ) );
	EXPECT_TRUE( uf::string::globbed( "de_dust2.bsp", "de_*.bsp" ) );
	EXPECT_FALSE( uf::string::globbed( "cs_office.bsp", "de_*.bsp" ) );
	EXPECT_TRUE( uf::string::globbed( "a.bsp", "?.bsp" ) );
	EXPECT_FALSE( uf::string::globbed( "a.bsp.bak", "*.bsp" ) );
	EXPECT_TRUE( uf::string::globbed( "", "*" ) );
})

#if !UF_ENV_DREAMCAST
// a template's maps: what each pattern finds in its folder, once, by name; not what the pattern leaves out
TEST(Game_ATemplatesMapsAreWhatItsPatternsFind, {
	const uf::stl::string folder = "user://tmp/game_test/";
	const auto disk = uf::vfs::resolveBase( folder );
	std::filesystem::remove_all( disk.c_str() );
	EXPECT_TRUE( uf::vfs::mkdir( folder + "maps" ) );
	for ( const char* name : { "maps/b.bsp", "maps/a.bsp", "maps/a.txt", "maps/c.bsp.bak" } ) uf::io::write( folder + name, uf::stl::vector<uint8_t>{ 1 } );
	pod::Playable playable;
	playable.maps = { "./maps/*.bsp", "./maps/a.*" };
	const auto maps = uf::game::mapsOf( playable, folder );
	EXPECT_EQ( maps.size(), size_t( 3 ) );
	if ( maps.size() == 3 ) {
		EXPECT_EQ( uf::io::filename( maps[0] ), uf::stl::string( "a.bsp" ) );
		EXPECT_EQ( uf::io::filename( maps[1] ), uf::stl::string( "a.txt" ) );
		EXPECT_EQ( uf::io::filename( maps[2] ), uf::stl::string( "b.bsp" ) );
		EXPECT_TRUE( maps[0].starts_with( "user://" ) );
	}
	std::filesystem::remove_all( disk.c_str() );
})
#endif

// the shipped scenes that say they are playable: dev as one entry, the Source template as one a map, each started in its template
TEST_WHEN(Game_TheScenesThatSayTheyArePlayableAreListedAndATemplateByItsMaps, uf::vfs::exists( "scene://dev/scene.json" ) && uf::vfs::exists( "scene://sourceengine/maps/cs_office.bsp" ), {
	const auto games = uf::game::list();
	const auto dev = std::find_if( games.begin(), games.end(), []( const pod::Game& g ) { return g.scene == "dev"; } );
	EXPECT_TRUE( dev != games.end() );
	if ( dev != games.end() ) { EXPECT_TRUE( dev->map.empty() ); EXPECT_TRUE( dev->of.empty() ); EXPECT_FALSE( dev->name.empty() ); }
	const auto office = std::find_if( games.begin(), games.end(), []( const pod::Game& g ) { return g.name == "cs_office"; } );
	EXPECT_TRUE( office != games.end() );
	if ( office != games.end() ) {
		EXPECT_EQ( office->scene, uf::stl::string( "sourceengine" ) );
		EXPECT_EQ( office->map, uf::stl::string( "scene://sourceengine/maps/cs_office.bsp" ) );
		EXPECT_FALSE( office->of.empty() );
	}
	EXPECT_TRUE( std::none_of( games.begin(), games.end(), []( const pod::Game& g ) { return g.scene.starts_with( "zz_" ); } ) );
})
