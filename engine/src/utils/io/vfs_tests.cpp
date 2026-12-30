// The virtual file system's directories (`test Vfs`)
#include <limen/utils/io/file.h>
#include <limen/utils/init/init.h>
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

// an addon's folder over data/: read where it has a file, never written to, and a folder (data:// itself) is data/'s; a/../b is b
TEST_WHEN(Vfs_AnOverlayAnswersForItsFilesAndTakesNoWrite, limen::unit_test::writable(), {
	EXPECT_EQ( limen::io::normalize( "data://scenes/a/../b/c.json" ), limen::stl::string( "data://scenes/b/c.json" ) );
	EXPECT_EQ( limen::io::normalize( "../x/y" ), limen::stl::string( "../x/y" ) );
	EXPECT_EQ( limen::io::normalize( "a/b/../../../c" ), limen::stl::string( "../c" ) );
	EXPECT_EQ( limen::io::normalize( "sys:///home/../tmp/" ), limen::stl::string( "sys:///tmp/" ) );

	const limen::stl::string over = "user://tmp/zz_vfs_overlay/";
	limen::vfs::mkdir( over );
	const limen::stl::string text = "{ \"name\": \"zz overlay\" }";
	limen::vfs::write( over + "zz_overlay_only.json", text.data(), text.size() );
	const auto base = limen::vfs::resolveBase( "data://" );
	{
		const auto mounted = limen::vfs::mountRoot( limen::vfs::resolveBase( over ), 1000, true, true );
		EXPECT_TRUE( limen::vfs::exists( "data://zz_overlay_only.json" ) );
		EXPECT_EQ( limen::vfs::resolveBase( "data://zz_overlay_only.json" ), limen::vfs::resolveBase( over + "zz_overlay_only.json" ) );
		EXPECT_EQ( limen::vfs::resolveBase( "data://" ), base ); // (a folder: data/'s)
		const limen::stl::string written = "zz";
		EXPECT_EQ( limen::vfs::write( "data://zz_overlay_written.txt", written.data(), written.size() ), written.size() );
		EXPECT_TRUE( std::filesystem::exists( ( base + "zz_overlay_written.txt" ).c_str() ) ); // (data/'s, not the overlay's)
		EXPECT_FALSE( std::filesystem::exists( ( limen::vfs::resolveBase( over ) + "zz_overlay_written.txt" ).c_str() ) );
		std::filesystem::remove( ( base + "zz_overlay_written.txt" ).c_str() );
	}
	EXPECT_FALSE( limen::vfs::exists( "data://zz_overlay_only.json" ) );
	std::filesystem::remove_all( limen::vfs::resolveBase( over ).c_str() );
})

// a mount says what mounted it (an addon's service, as its library's mountAll runs): the add-on a file is served by
TEST(Vfs_AMountSaysWhatMountedIt, {
	limen::vfs::Mount mounted;
	limen::init::Service service( "test:Vfs.Owner" );
	service.add( [&]{ mounted = limen::vfs::mount( limen::vfs::createDiskMount( "zzowned://" + limen::vfs::resolveBase( "data://" ), 300 ) ); }, [&]{ limen::vfs::unmount( mounted ); } );
	const auto handle = limen::init::install( std::move( service ) );
	EXPECT_EQ( limen::vfs::ownerOf( "zzowned://scenes/dctest/scene.json" ), handle.id );
	EXPECT_EQ( limen::vfs::ownerOf( "data://scenes/dctest/scene.json" ), (uint64_t) 0 ); // (the engine's)
	EXPECT_EQ( limen::vfs::ownerOf( "zzowned://no/such/file" ), (uint64_t) 0 );
	EXPECT_TRUE( limen::init::remove( handle ) );
	EXPECT_FALSE( limen::vfs::exists( "zzowned://scenes/dctest/scene.json" ) );
})

// of two mounts of one priority with a file of one name, the first mounted is read; one raised is read first, and lowered again it is read after the
// first again (a Source map's own game first, then back to the order the games were mounted in)
TEST(Vfs_AMountRaisedIsReadFirstAndLoweredAgainKeepsTheOrderItWasMountedIn, {
	const std::filesystem::path base = std::filesystem::path( "/tmp" ) / ( "uf_order_test_" + std::to_string( (size_t) &base ) );
	std::filesystem::remove_all( base );
	for ( const char* side : { "a", "b" } ) {
		std::filesystem::create_directories( base / side );
		limen::stl::vector<uint8_t> text( side, side + 1 );
		limen::io::write( ( base / side / "same.txt" ).generic_string(), text.data(), text.size() );
	}
	const auto a = limen::vfs::mount( limen::vfs::createDiskMount( "zzorder://" + ( base / "a" ).generic_string() + "/", 5 ), true );
	const auto b = limen::vfs::mount( limen::vfs::createDiskMount( "zzorder://" + ( base / "b" ).generic_string() + "/", 5 ), true );
	const auto read = []{ limen::stl::vector<uint8_t> buffer; limen::vfs::read( "zzorder://same.txt", buffer ); return limen::stl::string( buffer.begin(), buffer.end() ); };
	EXPECT_TRUE( read() == "a" );
	EXPECT_EQ( limen::vfs::mountOf( "zzorder://same.txt" ), a.hash );
	EXPECT_TRUE( limen::vfs::setPriority( b, 6 ) );
	EXPECT_TRUE( read() == "b" );
	EXPECT_EQ( limen::vfs::mountOf( "zzorder://same.txt" ), b.hash );
	EXPECT_TRUE( limen::vfs::setPriority( b, 5 ) );
	EXPECT_TRUE( read() == "a" );
	EXPECT_EQ( limen::vfs::mountOf( "zzorder://no/such/file" ), (size_t) 0 );
	limen::vfs::unmount( a ); limen::vfs::unmount( b );
	std::filesystem::remove_all( base );
})
#endif
