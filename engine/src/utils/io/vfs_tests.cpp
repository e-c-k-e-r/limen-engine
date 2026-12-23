// The virtual file system's directories (`test Vfs`)
#include <limen/utils/io/file.h>
#include <limen/utils/tests/tests.h>

TEST(Io_DirectoryOfAName, {
	EXPECT_EQ( limen::io::directory( "player.json" ), limen::stl::string( "" ) );
	EXPECT_EQ( limen::io::directory( "ent://player.json" ), limen::stl::string( "ent://" ) );
	EXPECT_EQ( limen::io::directory( "scene://dev/player.json" ), limen::stl::string( "scene://dev/" ) );
	EXPECT_EQ( limen::io::directory( "a/b/c.json" ), limen::stl::string( "a/b/" ) );
})
#if LIMEN_ENV_LINUX
#include <filesystem>

TEST(Vfs_MkdirMakesEveryLevelAndAcceptsOneThatIsThere, {
	const std::filesystem::path base = std::filesystem::path( "/tmp" ) / ( "uf_mkdir_test_" + std::to_string( (size_t) &base ) );
	std::filesystem::remove_all( base );
	const limen::stl::string nested = base.generic_string() + "/maps/level/";
	EXPECT_TRUE( limen::io::mkdir( nested ) );
	EXPECT_TRUE( std::filesystem::is_directory( base / "maps" / "level" ) );
	EXPECT_TRUE( limen::io::mkdir( nested ) ); // already there
	std::filesystem::remove_all( base );
})

#include <limen/utils/io/vfs.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
// a mount from another thread waits for a walk of the mounts to end: a loader thread mounts while others read
TEST(Vfs_AMountFromAnotherThreadWaitsForAWalkOfTheMounts, {
	std::atomic<bool> mounted{ false };
	std::thread other;
	{
		limen::vfs::Lock walking;
		other = std::thread( [&]{
			const auto at = limen::vfs::mount( limen::vfs::createDiskMount( "zztest://", -1000 ), true );
			mounted = true;
			limen::vfs::unmount( at );
		} );
		std::this_thread::sleep_for( std::chrono::milliseconds( 50 ) );
		EXPECT_FALSE( mounted.load() );
	}
	other.join();
	EXPECT_TRUE( mounted.load() );
})
// a folder mounted at a point under its prefix is read, listed and written there by the names a scene's folder has, as a pack at that point is; a
// path off the point is not the mount's (`test Vfs`)
TEST_WHEN(Vfs_AFolderMountedAtAPointIsReadThereByItsNames, limen::unit_test::writable(), {
	const limen::stl::string folder = "user://tmp/zz_vfs_point/world/";
	limen::vfs::mkdir( folder );
	const limen::stl::string text = "{ \"name\": \"zz point\" }";
	limen::vfs::write( folder + "scene.json", text.data(), text.size() );
	{
		const auto mounted = limen::vfs::mount( limen::vfs::createDiskMount( "zzpoint://" + limen::vfs::resolveBase( folder ), 200, "dev/" ), true );
		limen::stl::vector<uint8_t> bytes;
		EXPECT_TRUE( limen::vfs::exists( "zzpoint://dev/scene.json" ) );
		EXPECT_TRUE( limen::vfs::read( "zzpoint://dev//scene.json", bytes ) && limen::stl::string( bytes.begin(), bytes.end() ) == text );
		EXPECT_FALSE( limen::vfs::exists( "zzpoint://scene.json" ) );
		EXPECT_FALSE( limen::vfs::exists( "zzpoint://other/scene.json" ) );
		EXPECT_TRUE( limen::vfs::isPhysical( "zzpoint://dev/scene.json" ) );
		EXPECT_EQ( limen::vfs::resolveBase( "zzpoint://dev/scene.json" ), limen::vfs::resolveBase( folder + "scene.json" ) );
		EXPECT_EQ( limen::vfs::priorityOf( "zzpoint://dev/scene.json" ), 200 );
		const auto listed = limen::vfs::list( "zzpoint://dev/" );
		EXPECT_TRUE( std::find( listed.begin(), listed.end(), limen::stl::string( "dev/scene.json" ) ) != listed.end() );
		const limen::stl::string edited = "{ \"name\": \"zz edited\" }";
		EXPECT_EQ( limen::vfs::write( "zzpoint://dev/scene.json", edited.data(), edited.size() ), edited.size() );
		EXPECT_FALSE( limen::vfs::write( "zzpoint://other/x.json", edited.data(), edited.size() ) > 0 ); // (nothing else under zzpoint:// to write it)
		EXPECT_TRUE( limen::vfs::read( folder + "scene.json", bytes ) && limen::stl::string( bytes.begin(), bytes.end() ) == edited );
	}
	EXPECT_FALSE( limen::vfs::exists( "zzpoint://dev/scene.json" ) );
	std::filesystem::remove_all( limen::vfs::resolveBase( "user://tmp/zz_vfs_point/" ).c_str() );
})
#endif
