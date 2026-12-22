// The virtual file system's directories (`test Vfs`)
#include <uf/utils/io/file.h>
#include <uf/utils/tests/tests.h>

TEST(Io_DirectoryOfAName, {
	EXPECT_EQ( uf::io::directory( "player.json" ), uf::stl::string( "" ) );
	EXPECT_EQ( uf::io::directory( "ent://player.json" ), uf::stl::string( "ent://" ) );
	EXPECT_EQ( uf::io::directory( "scene://dev/player.json" ), uf::stl::string( "scene://dev/" ) );
	EXPECT_EQ( uf::io::directory( "a/b/c.json" ), uf::stl::string( "a/b/" ) );
})
#if UF_ENV_LINUX
#include <filesystem>

TEST(Vfs_MkdirMakesEveryLevelAndAcceptsOneThatIsThere, {
	const std::filesystem::path base = std::filesystem::path( "/tmp" ) / ( "uf_mkdir_test_" + std::to_string( (size_t) &base ) );
	std::filesystem::remove_all( base );
	const uf::stl::string nested = base.generic_string() + "/maps/level/";
	EXPECT_TRUE( uf::io::mkdir( nested ) );
	EXPECT_TRUE( std::filesystem::is_directory( base / "maps" / "level" ) );
	EXPECT_TRUE( uf::io::mkdir( nested ) ); // already there
	std::filesystem::remove_all( base );
})

#include <uf/utils/io/vfs.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
// a mount from another thread waits for a walk of the mounts to end: a loader thread mounts while others read
TEST(Vfs_AMountFromAnotherThreadWaitsForAWalkOfTheMounts, {
	std::atomic<bool> mounted{ false };
	std::thread other;
	{
		uf::vfs::Lock walking;
		other = std::thread( [&]{
			const auto at = uf::vfs::mount( uf::vfs::createDiskMount( "zztest://", -1000 ), true );
			mounted = true;
			uf::vfs::unmount( at );
		} );
		std::this_thread::sleep_for( std::chrono::milliseconds( 50 ) );
		EXPECT_FALSE( mounted.load() );
	}
	other.join();
	EXPECT_TRUE( mounted.load() );
})
// a folder mounted at a point under its prefix is read, listed and written there by the names a scene's folder has, as a pack at that point is; a
// path off the point is not the mount's (`test Vfs`)
TEST(Vfs_AFolderMountedAtAPointIsReadThereByItsNames, {
	const uf::stl::string folder = "user://tmp/zz_vfs_point/world/";
	uf::vfs::mkdir( folder );
	const uf::stl::string text = "{ \"name\": \"zz point\" }";
	uf::vfs::write( folder + "scene.json", text.data(), text.size() );
	{
		const auto mounted = uf::vfs::mount( uf::vfs::createDiskMount( "zzpoint://" + uf::vfs::resolveBase( folder ), 200, "dev/" ), true );
		uf::stl::vector<uint8_t> bytes;
		EXPECT_TRUE( uf::vfs::exists( "zzpoint://dev/scene.json" ) );
		EXPECT_TRUE( uf::vfs::read( "zzpoint://dev//scene.json", bytes ) && uf::stl::string( bytes.begin(), bytes.end() ) == text );
		EXPECT_FALSE( uf::vfs::exists( "zzpoint://scene.json" ) );
		EXPECT_FALSE( uf::vfs::exists( "zzpoint://other/scene.json" ) );
		EXPECT_TRUE( uf::vfs::isPhysical( "zzpoint://dev/scene.json" ) );
		EXPECT_EQ( uf::vfs::resolveBase( "zzpoint://dev/scene.json" ), uf::vfs::resolveBase( folder + "scene.json" ) );
		EXPECT_EQ( uf::vfs::priorityOf( "zzpoint://dev/scene.json" ), 200 );
		const auto listed = uf::vfs::list( "zzpoint://dev/" );
		EXPECT_TRUE( std::find( listed.begin(), listed.end(), uf::stl::string( "dev/scene.json" ) ) != listed.end() );
		const uf::stl::string edited = "{ \"name\": \"zz edited\" }";
		EXPECT_EQ( uf::vfs::write( "zzpoint://dev/scene.json", edited.data(), edited.size() ), edited.size() );
		EXPECT_FALSE( uf::vfs::write( "zzpoint://other/x.json", edited.data(), edited.size() ) > 0 ); // (nothing else under zzpoint:// to write it)
		EXPECT_TRUE( uf::vfs::read( folder + "scene.json", bytes ) && uf::stl::string( bytes.begin(), bytes.end() ) == edited );
	}
	EXPECT_FALSE( uf::vfs::exists( "zzpoint://dev/scene.json" ) );
	std::filesystem::remove_all( uf::vfs::resolveBase( "user://tmp/zz_vfs_point/" ).c_str() );
})
#endif
