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
#endif
