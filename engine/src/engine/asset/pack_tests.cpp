// packs, `test Pack`: entries read back as added, alone and mounted as their source folder
#include <limen/engine/asset/pack.h>
#include <limen/engine/description/description.h>
#include <limen/ext/json/json.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/tests/tests.h>
#include <limen/engine/asset/asset.h>

#include <algorithm>
#include <cstring>
#if !LIMEN_ENV_DREAMCAST
	#include <filesystem>
#endif

namespace {
	limen::stl::vector<uint8_t> bytesOf( const char* s ) { return limen::stl::vector<uint8_t>( (const uint8_t*) s, (const uint8_t*) s + std::strlen( s ) ); }
	limen::stl::vector<uint8_t> repeated( size_t n ) { limen::stl::vector<uint8_t> v( n ); for ( size_t i = 0; i < n; ++i ) v[i] = (uint8_t) ( i % 7 ); return v; }
	limen::stl::vector<uint8_t> slice( const limen::stl::vector<uint8_t>& v, size_t start, size_t length ) { return limen::stl::vector<uint8_t>( v.begin() + start, v.begin() + start + length ); }
}

TEST(Pack_AnEntryIsReadBackAsItWasAddedCompressedOrNotAndEachStartsOnA32ByteBoundary, {
	const auto plain = bytesOf( "hello" );
	const auto big = repeated( 4096 );
	limen::pack::Writer writer;
	EXPECT_TRUE( writer.add( "a/plain.txt", plain ) );
	EXPECT_TRUE( writer.add( "a/big.bin", big, limen::pack::Format::RAW, limen::pack::Compression::LZ4 ) );
	EXPECT_TRUE( writer.add( "a/big.bin", plain, limen::pack::Format::RAW, limen::pack::Compression::NONE, "min" ) );
	EXPECT_FALSE( writer.add( "a/plain.txt", big ) ); // (there already)

	limen::pack::Reader reader;
	EXPECT_TRUE( reader.open( writer.write() ) );
	EXPECT_EQ( reader.entries().size(), (size_t) 3 );
	const auto* whole = reader.find( "a/big.bin" );
	EXPECT_TRUE( whole && whole->compression == limen::pack::Compression::LZ4 && whole->stored < big.size() );
	const auto* min = reader.find( "a/big.bin", { "strip", "min", "" } );
	EXPECT_TRUE( min && min->variant == "min" );
	EXPECT_TRUE( reader.find( "a/nothing.bin" ) == NULL );

	limen::stl::vector<uint8_t> out;
	EXPECT_TRUE( whole && reader.read( *whole, out ) && out == big );
	EXPECT_TRUE( min && reader.read( *min, out ) && out == plain );
	EXPECT_TRUE( whole && reader.readRange( *whole, 100, 10, out ) && out == slice( big, 100, 10 ) );
	for ( const auto& entry : reader.entries() ) EXPECT_EQ( entry.offset % limen::pack::ALIGNMENT, (uint64_t) 0 );
})

TEST(Pack_TheSameBytesAreStoredOnce, {
	const auto big = repeated( 1000 );
	limen::pack::Writer writer;
	writer.add( "x.bin", big );
	writer.add( "y.bin", big );
	const auto bytes = writer.write();
	EXPECT_LT( bytes.size(), big.size() * 2 );

	limen::pack::Reader reader;
	EXPECT_TRUE( reader.open( bytes.data(), bytes.size() ) );
	const auto* x = reader.find( "x.bin" );
	const auto* y = reader.find( "y.bin" );
	EXPECT_TRUE( x && y && x->offset == y->offset );
})

TEST(Pack_ACutChangedOrForeignFileIsRefused, {
	limen::pack::Writer writer;
	writer.add( "pack.json", bytesOf( "{}" ), limen::pack::Format::JSON );
	writer.add( "x.bin", repeated( 300 ) );
	const auto bytes = writer.write();

	limen::pack::Reader reader;
	EXPECT_TRUE( reader.open( bytes.data(), bytes.size() ) );
	EXPECT_EQ( reader.header().manifest, 0u );

	auto changed = bytes; changed[sizeof(pod::PackHeader)] ^= 1;
	EXPECT_FALSE( reader.open( changed.data(), changed.size() ) );
	EXPECT_FALSE( reader.why.empty() );

	auto cut = bytes; cut.resize( bytes.size() - 10 );
	EXPECT_FALSE( reader.open( cut.data(), cut.size() ) );

	auto foreign = bytes; foreign[0] = 'X';
	EXPECT_FALSE( reader.open( foreign.data(), foreign.size() ) );
})

TEST(Pack_ALooseFilesNameGivesItsPathFormatAndVariantInAPack, {
	auto name = limen::pack::nameOf( "models/x/graph.msgpack.lz4" );
	EXPECT_TRUE( name.path == "models/x/graph.json" && name.variant.empty() && name.format == limen::pack::Format::MSGPACK && name.compression == limen::pack::Compression::LZ4 );
	name = limen::pack::nameOf( "meshes.min.bin" );
	EXPECT_TRUE( name.path == "meshes.bin" && name.variant == "min" && name.format == limen::pack::Format::RAW );
	name = limen::pack::nameOf( "a.b/images.dtex.bin" );
	EXPECT_TRUE( name.path == "a.b/images.bin" && name.variant == "dtex" );
	name = limen::pack::nameOf( "lightmap.0.png" ); // (0 is no variant)
	EXPECT_TRUE( name.path == "lightmap.0.png" && name.variant.empty() );

	EXPECT_TRUE( limen::pack::looseOf( "meshes.bin", "min" ) == "meshes.min.bin" );
	EXPECT_TRUE( limen::pack::looseOf( "a.b/images", "dtex" ) == "a.b/images.dtex" );
	EXPECT_TRUE( limen::pack::looseOf( "graph.json", "" ) == "graph.json" );
})

TEST(Pack_APackLaidOutAsDataIsMountedOverItAndWhatItDoesNotHaveIsStillOnDisk, {
	limen::pack::Writer writer;
	writer.add( "scripts/pack_test_only.lua", bytesOf( "return 1" ) );
	writer.add( "materials/pack_test_only.png", bytesOf( "not an image" ) );
	auto reader = std::make_shared<limen::pack::Reader>();
	EXPECT_TRUE( reader->open( writer.write() ) );
	{
		const auto mounted = limen::pack::mountRoot( reader, 300, true );
		EXPECT_EQ( mounted.size(), limen::vfs::schemes.size() );
		EXPECT_TRUE( limen::vfs::exists( "lua://pack_test_only.lua" ) );
		EXPECT_TRUE( limen::vfs::exists( "tex://pack_test_only.png" ) );
		EXPECT_TRUE( limen::vfs::exists( "data://scripts/pack_test_only.lua" ) );
		EXPECT_FALSE( limen::vfs::isPhysical( "lua://pack_test_only.lua" ) );
		// files on disk below it still exist through their own mount
		EXPECT_TRUE( limen::vfs::exists( "lua://main.lua" ) );
		EXPECT_TRUE( limen::vfs::isPhysical( "lua://main.lua" ) );
		EXPECT_TRUE( limen::io::resolveURI( "/scripts/pack_test_only.lua" ) == "lua://pack_test_only.lua" );
	}
	EXPECT_FALSE( limen::vfs::exists( "lua://pack_test_only.lua" ) );
})

TEST_WHEN(Pack_WhatIsWrittenUnderACollectorGoesIntoAPackAsItsFolderHadIt, limen::unit_test::writable(), {
	auto collector = std::make_shared<limen::pack::Collector>();
	const auto mounted = limen::vfs::mount( limen::pack::collect( "collecttest://", collector ), true );
	limen::stl::vector<uint8_t> buffer = repeated( 100 );
	EXPECT_EQ( limen::vfs::write( "collecttest:///models//meshes.min.bin", buffer.data(), buffer.size() ), buffer.size() );
	const auto json = bytesOf( R"({ "a": 1 })" );
	EXPECT_EQ( limen::vfs::write( "collecttest://graph.json", json.data(), json.size() ), json.size() );
	EXPECT_EQ( limen::vfs::write( "collecttest://graph.json", json.data(), json.size() ), json.size() ); // (again: over it)

	limen::pack::Reader reader;
	EXPECT_TRUE( reader.open( collector->writer.write() ) );
	EXPECT_EQ( reader.entries().size(), (size_t) 2 );
	const auto* meshes = reader.find( "models/meshes.bin", { "min" } );
	EXPECT_TRUE( meshes && ( meshes->flags & limen::pack::flags::RANGED ) && meshes->compression == limen::pack::Compression::NONE );
	const auto* graph = reader.find( "graph.json" );
	EXPECT_TRUE( graph && graph->format == limen::pack::Format::JSON );
})

#if !LIMEN_ENV_DREAMCAST
TEST_WHEN(Pack_AMountedPackIsReadAsItsSourceFolder, limen::unit_test::writable(), {
	const limen::stl::string folder = "user://tmp/pack_test/";
	const limen::stl::string file = "user://tmp/pack_test" LIMEN_PACK_SUFFIX;
	const limen::stl::string disk = limen::vfs::resolveBase( folder ); // (where it is on disk, to clean up)
	std::filesystem::remove_all( disk.c_str() );
	EXPECT_TRUE( limen::vfs::mkdir( folder + "sub" ) );
	const auto json = bytesOf( R"({ "name": "packed", "n": [ 1, 2, 3 ] })" );
	limen::io::write( folder + "graph.json", json );
	limen::io::write( folder + "meshes.bin", repeated( 300 ) );
	limen::io::write( folder + "meshes.min.bin", repeated( 30 ) );
	limen::io::write( folder + "sub/a.txt", bytesOf( "a" ) );

	limen::pack::Writer writer;
	EXPECT_EQ( writer.addFolder( folder ), (size_t) 4 );
	EXPECT_TRUE( writer.write( file ) );
	std::filesystem::remove_all( disk.c_str() );

	auto reader = std::make_shared<limen::pack::Reader>();
	EXPECT_TRUE( reader->open( file ) );
	{
		auto mounted = limen::vfs::mount( limen::pack::mount( "packtest://", reader ), true );
		EXPECT_TRUE( limen::vfs::exists( "packtest://meshes.min.bin" ) );
		EXPECT_TRUE( limen::vfs::exists( "packtest://sub" ) );
		EXPECT_FALSE( limen::vfs::exists( "packtest://meshes.strip.bin" ) );

		limen::stl::vector<uint8_t> out;
		EXPECT_TRUE( limen::vfs::read( "packtest://meshes.min.bin", out ) && out == repeated( 30 ) );
		EXPECT_TRUE( limen::vfs::readRange( "packtest://meshes.bin", 10, 20, out ) && out == slice( repeated( 300 ), 10, 20 ) );
		EXPECT_EQ( limen::vfs::size( "packtest://sub/a.txt" ), (size_t) 1 );

		auto listed = limen::vfs::list( "packtest://", "", true );
		std::sort( listed.begin(), listed.end() );
		EXPECT_TRUE( listed == limen::stl::vector<limen::stl::string>( { "graph.json", "meshes.bin", "meshes.min.bin", "sub/a.txt" } ) );
		EXPECT_EQ( limen::vfs::list( "packtest://", ".bin", false ).size(), (size_t) 2 );

		ext::json::Value read;
		EXPECT_TRUE( ext::json::read( "packtest://graph.json", read ) );
		EXPECT_TRUE( read["name"].as<limen::stl::string>() == "packed" && read["n"].size() == 3 );
	}
	EXPECT_FALSE( limen::vfs::exists( "packtest://meshes.bin" ) ); // (unmounted)

	// stored as msgpack, still read as graph.json
	ext::json::Value source;
	source["name"] = "binary";
	const auto encoded = ext::json::encode( source, { "msgpack" } );
	limen::pack::Writer binary;
	binary.add( "graph.json", encoded.data(), encoded.size(), limen::pack::Format::MSGPACK, limen::pack::Compression::LZ4 );
	auto other = std::make_shared<limen::pack::Reader>();
	EXPECT_TRUE( other->open( binary.write() ) );
	{
		auto mounted = limen::vfs::mount( limen::pack::mount( "packtest://", other, "" ), true );
		EXPECT_TRUE( limen::vfs::format( "packtest://graph.json" ) == "msgpack" );
		ext::json::Value read;
		EXPECT_TRUE( ext::json::read( "packtest://graph.json", read ) );
		EXPECT_TRUE( read["name"].as<limen::stl::string>() == "binary" );
	}
	std::filesystem::remove( limen::vfs::resolveBase( file ).c_str() );
})
TEST_WHEN(Pack_AFolderLaidOutAsDataIsMountedOverIt, limen::unit_test::writable(), {
	const limen::stl::string folder = "user://tmp/addon_test/";
	const limen::stl::string disk = limen::vfs::resolveBase( folder );
	std::filesystem::remove_all( disk.c_str() );
	limen::io::write( folder + "scripts/addon_test_only.lua", bytesOf( "return 2" ) );
	{
		const auto mounted = limen::vfs::mountRoot( disk, 300, true );
		limen::stl::vector<uint8_t> out;
		EXPECT_TRUE( limen::vfs::read( "lua://addon_test_only.lua", out ) && out == bytesOf( "return 2" ) );
		EXPECT_TRUE( limen::vfs::isPhysical( "lua://addon_test_only.lua" ) );
		EXPECT_TRUE( limen::vfs::exists( "lua://main.lua" ) );
	}
	EXPECT_FALSE( limen::vfs::exists( "lua://addon_test_only.lua" ) );
	std::filesystem::remove_all( disk.c_str() );
})

TEST_WHEN(Pack_APackIsReadAsAFolderOfItsOwnNameAndLoadsAsItsManifestsRoot, limen::unit_test::writable(), {
	const limen::stl::string file = "user://tmp/container_test" LIMEN_PACK_SUFFIX;
	limen::pack::Writer writer;
	writer.add( "graph.json", bytesOf( R"({ "name": "contained" })" ), limen::pack::Format::JSON, limen::pack::Compression::LZ4 );
	writer.add( "meshes.bin", repeated( 300 ), limen::pack::Format::RAW, limen::pack::Compression::NONE, "", limen::pack::flags::RANGED );
	writer.add( "pack.json", bytesOf( R"({ "root": "graph.json" })" ), limen::pack::Format::JSON );
	EXPECT_TRUE( writer.write( file ) );

	EXPECT_TRUE( limen::vfs::exists( file + "/meshes.bin" ) );
	EXPECT_TRUE( limen::vfs::exists( file ) ); // (the file itself)
	EXPECT_FALSE( limen::vfs::exists( file + "/nothing.bin" ) );
	EXPECT_FALSE( limen::vfs::isPhysical( file + "/meshes.bin" ) );
	limen::stl::vector<uint8_t> out;
	EXPECT_TRUE( limen::vfs::readRange( file + "/meshes.bin", 10, 20, out ) && out == slice( repeated( 300 ), 10, 20 ) );
	EXPECT_EQ( limen::vfs::list( file, ".bin" ).size(), (size_t) 1 );
	EXPECT_EQ( limen::vfs::write( file + "/new.bin", out.data(), out.size() ), (size_t) 0 ); // (read only)

	ext::json::Value read;
	EXPECT_TRUE( ext::json::read( file + "/graph.json", read ) );
	EXPECT_TRUE( read["name"].as<limen::stl::string>() == "contained" );

	EXPECT_TRUE( limen::pack::rootOf( file ) == file + "/graph.json" );
	EXPECT_TRUE( limen::asset::resolveToPayload( file ).filename == file + "/graph.json" );
	std::filesystem::remove( limen::vfs::resolveBase( file ).c_str() );
})

// a release disc: what the Dreamcast never reads is dropped from a pack, full files it has a variant of, files with a sibling it reads,
// graph images it has a dtex of; the rest stays and the header marks the target
TEST_WHEN(Pack_StrippedForTheDreamcastItKeepsWhatTheDreamcastReads, limen::unit_test::writable(), {
	const limen::stl::string file = "user://tmp/strip_test" LIMEN_PACK_SUFFIX;
	limen::pack::Writer writer;
	writer.add( "models/a/graph.json", bytesOf( R"({ "images": [ { "name": "0", "filename": "image.0.png", "dtex": { "filename": "images.dtex.bin" } }, { "name": "1", "filename": "image.1.png" } ] })" ), limen::pack::Format::JSON, limen::pack::Compression::LZ4 );
	writer.add( "models/a/image.0.png", repeated( 40 ) ); // its dtex is in images.dtex.bin
	writer.add( "models/a/image.1.png", repeated( 41 ) ); // no dtex: retained
	writer.add( "models/a/images.dtex.bin", repeated( 42 ) );
	writer.add( "models/a/meshes.bin", repeated( 300 ) );
	writer.add( "models/a/meshes.bin", repeated( 30 ), limen::pack::Format::RAW, limen::pack::Compression::NONE, "min" );
	writer.add( "models/b/graph.json", bytesOf( R"({ "imported": { "metadata": { "graph": { "renderer": { "minified": false } } } } })" ), limen::pack::Format::JSON );
	writer.add( "models/b/meshes.bin", repeated( 301 ) ); // its graph wants it whole: retained
	writer.add( "models/b/meshes.bin", repeated( 31 ), limen::pack::Format::RAW, limen::pack::Compression::NONE, "min" );
	writer.add( "materials/c/albedo.png", repeated( 50 ) );
	writer.add( "materials/c/albedo.png", repeated( 51 ), limen::pack::Format::RAW, limen::pack::Compression::NONE, "dtex" );
	writer.add( "scenes/d/lightmap.0.png", repeated( 60 ) );
	writer.add( "scenes/d/lightmap.0.dtex", repeated( 61 ) );
	writer.add( "sounds/e.ogg", repeated( 70 ) );
	writer.add( "sounds/e.adp", repeated( 71 ) );
	writer.add( "sounds/f.ogg", repeated( 72 ) ); // no adp: retained
	EXPECT_TRUE( writer.write( file ) );

	limen::stl::string why;
	EXPECT_EQ( limen::pack::strip( file, limen::pack::targets::DREAMCAST, &why ), (size_t) 5 );
	EXPECT_TRUE( why.empty() );
	limen::pack::Reader reader;
	EXPECT_TRUE( reader.open( file ) );
	EXPECT_EQ( reader.header().targets, limen::pack::targets::DREAMCAST );
	const auto has = [&]( const char* path, const char* variant = "" ) { return reader.find( path, { variant } ) != NULL; };
	EXPECT_FALSE( has( "models/a/image.0.png" ) ); EXPECT_TRUE( has( "models/a/image.1.png" ) ); EXPECT_TRUE( has( "models/a/images.dtex.bin" ) );
	EXPECT_FALSE( has( "models/a/meshes.bin" ) ); EXPECT_TRUE( has( "models/a/meshes.bin", "min" ) );
	EXPECT_TRUE( has( "models/b/meshes.bin" ) ); EXPECT_TRUE( has( "models/b/meshes.bin", "min" ) );
	EXPECT_FALSE( has( "materials/c/albedo.png" ) ); EXPECT_TRUE( has( "materials/c/albedo.png", "dtex" ) );
	EXPECT_FALSE( has( "scenes/d/lightmap.0.png" ) ); EXPECT_TRUE( has( "scenes/d/lightmap.0.dtex" ) );
	EXPECT_FALSE( has( "sounds/e.ogg" ) ); EXPECT_TRUE( has( "sounds/e.adp" ) ); EXPECT_TRUE( has( "sounds/f.ogg" ) );
	limen::stl::vector<uint8_t> out;
	const auto* retained = reader.find( "models/a/image.1.png" );
	EXPECT_TRUE( retained && reader.read( *retained, out ) && out == repeated( 41 ) );
	EXPECT_EQ( limen::pack::strip( file, limen::pack::targets::DREAMCAST ), (size_t) 0 ); // nothing more
	std::filesystem::remove( limen::vfs::resolveBase( file ).c_str() );
})

// a manifest is bytes in a pack and JSON in a folder, read back the same
TEST_WHEN(Pack_AManifestIsBytesInAPackAndJsonInAFolder, limen::unit_test::writable(), {
	limen::pack::Manifest manifest;
	manifest.name = "office"; manifest.scene = "scene.json"; manifest.root = "graph.json"; manifest.size = { 2, 3 };
	manifest.dtex = { "albedo:RGB565" };
	manifest.addons = { "dark", "source" }; // (an export read through add-ons: loading it needs them on)
	manifest.commons = { "dark" }; // (and one reading an add-on's common pack: it needs that)
	const limen::stl::string file = "user://tmp/manifest_test" LIMEN_PACK_SUFFIX;
	limen::pack::Writer writer;
	writer.add( "pack.json", limen::pack::bytesOf( manifest ), limen::pack::Format::NATIVE );
	EXPECT_TRUE( writer.write( file ) );
	limen::pack::Manifest read;
	EXPECT_TRUE( limen::pack::manifestOf( file, read ) );
	EXPECT_TRUE( read.name == "office" && read.scene == "scene.json" && read.root == "graph.json" );
	EXPECT_TRUE( read.size.x == 2 && read.size.y == 3 && read.dtex.size() == 1 && read.dtex[0] == "albedo:RGB565" );
	EXPECT_TRUE( read.addons.size() == 2 && read.addons[0] == "dark" && read.addons[1] == "source" );
	EXPECT_TRUE( read.commons.size() == 1 && read.commons[0] == "dark" );
	std::filesystem::remove( limen::vfs::resolveBase( file ).c_str() );
	const limen::stl::string folder = "user://tmp/manifest_test";
	limen::io::mkdir( folder );
	const auto text = limen::pack::jsonOf( manifest );
	limen::io::write( folder + "/pack.json", text.data(), text.size() );
	limen::pack::Manifest unpacked;
	EXPECT_TRUE( limen::pack::manifestOf( folder, unpacked ) && unpacked.scene == "scene.json" && unpacked.size.y == 3 );
	EXPECT_TRUE( unpacked.addons.size() == 2 && unpacked.addons[1] == "source" );
	std::filesystem::remove_all( limen::vfs::resolveBase( folder ).c_str() );
})
// an add-on's common pack (what its game's files are as the engine reads them, laid out as data/) mounts over data/ and comes off again
TEST_WHEN(Pack_AnAddonsCommonPackIsReadAsData, limen::unit_test::writable(), {
	const limen::stl::string addon = "zz_common_test", file = limen::pack::commonOf( addon );
	EXPECT_EQ( file, limen::stl::string( "addons://zz_common_test/common" LIMEN_PACK_SUFFIX ) );
	EXPECT_FALSE( limen::pack::mountCommon( addon ) ); // (none yet)
	EXPECT_TRUE( limen::io::mkdir( "addons://" + addon ) );
	limen::pack::Writer writer;
	const limen::stl::string text = "from the game";
	writer.add( "scenes/zz_common_test/thing.txt", text.data(), text.size() );
	EXPECT_TRUE( limen::pack::replace( file, writer ) );
	EXPECT_TRUE( limen::pack::mountCommon( addon ) );
	EXPECT_TRUE( limen::pack::commonMounted( addon ) );
	limen::stl::string read;
	EXPECT_TRUE( limen::io::readAsString( read, "scene://zz_common_test/thing.txt" ) && read == text );
	// written again with more in it, it is read anew
	const limen::stl::string more = "and more";
	writer.add( "scenes/zz_common_test/more.txt", more.data(), more.size() );
	EXPECT_TRUE( limen::pack::replace( file, writer ) );
	EXPECT_TRUE( limen::io::readAsString( read, "scene://zz_common_test/more.txt" ) && read == more );
	// a game mounted (a VPK's priority) is read over it: the pack stands in where the game is not
	EXPECT_TRUE( limen::io::mkdir( "user://tmp/zz_common_game/zz_common_test" ) );
	const limen::stl::string own = "the game's own";
	limen::io::write( "user://tmp/zz_common_game/zz_common_test/thing.txt", own.data(), own.size() );
	const auto game = limen::vfs::mount( limen::vfs::createDiskMount( "scene://" + limen::vfs::resolveBase( "user://tmp/zz_common_game" ), 10 ) );
	EXPECT_TRUE( limen::io::readAsString( read, "scene://zz_common_test/thing.txt" ) && read == own );
	limen::vfs::unmount( game );
	EXPECT_TRUE( limen::io::readAsString( read, "scene://zz_common_test/thing.txt" ) && read == text );
	std::filesystem::remove_all( limen::vfs::resolveBase( "user://tmp/zz_common_game" ).c_str() );
	EXPECT_TRUE( limen::pack::unmountCommon( addon ) );
	EXPECT_FALSE( limen::pack::commonMounted( addon ) );
	EXPECT_FALSE( limen::vfs::exists( "scene://zz_common_test/thing.txt" ) );
	std::filesystem::remove_all( limen::vfs::resolveBase( "addons://" + addon ).c_str() );
})
// a pack unpacks into its folder, descriptions and manifest as JSON with sibling paths relative to them, and the folder packs back
// into the same bytes
TEST_WHEN(Pack_APackUnpacksIntoItsFolderAndPacksBack, limen::unit_test::writable(), {
	const limen::stl::string file = "user://tmp/unpack_test" LIMEN_PACK_SUFFIX, folder = "user://tmp/unpack_test";
	ext::json::Value scene;
	ext::json::decode( scene, limen::stl::string( R"({ "name": "Unpacked", "assets": [ "./thing.lua" ] })" ) );
	const auto described = limen::description::streamOf( scene, file + "/scene.json" );
	limen::pack::Manifest manifest;
	manifest.scene = "scene.json";
	limen::pack::Writer writer;
	writer.add( "scene.json", described, limen::pack::Format::NATIVE );
	writer.add( "thing.lua", bytesOf( "return 1" ) );
	writer.add( "pack.json", limen::pack::bytesOf( manifest ), limen::pack::Format::NATIVE );
	EXPECT_TRUE( writer.write( file ) );
	EXPECT_EQ( limen::pack::unpack( file, folder ), (size_t) 3 );
	ext::json::Value json;
	EXPECT_TRUE( ext::json::read( folder + "/scene.json", json ) );
	EXPECT_TRUE( json["assets"].size() == 1 && ( json["assets"][0].is<limen::stl::string>() ? json["assets"][0].as<limen::stl::string>() : json["assets"][0]["filename"].as<limen::stl::string>( "" ) ) == "./thing.lua" );
	limen::pack::Manifest unpacked;
	EXPECT_TRUE( limen::pack::manifestOf( folder, unpacked ) && unpacked.scene == "scene.json" );
	limen::pack::Writer again;
	EXPECT_EQ( again.addFolder( folder ), (size_t) 3 );
	const auto bytes = again.write();
	limen::pack::Reader reader;
	EXPECT_TRUE( reader.open( bytes.data(), bytes.size() ) );
	const auto* entry = reader.find( "scene.json" );
	EXPECT_TRUE( entry && entry->format == limen::pack::Format::NATIVE );
	limen::stl::vector<uint8_t> read;
	if ( entry ) EXPECT_TRUE( reader.read( *entry, read ) && read == limen::description::streamOf( scene, folder + "/scene.json" ) );
	std::filesystem::remove( limen::vfs::resolveBase( file ).c_str() );
	std::filesystem::remove_all( limen::vfs::resolveBase( folder ).c_str() );
})
// a model's export is beside it under data/ (its extension .pack, or a folder of its name); one from a mount is at its path there as data/ lays it out,
// under scenes/ where that is none of data/'s; one of an export is that export
TEST(Pack_AnExportIsBesideItsSourceOrUnderScenesByItsPathInItsMount, {
	EXPECT_TRUE( limen::asset::exportOf( "scene://sourceengine/maps/cs_office.bsp" ) == "scene://sourceengine/maps/cs_office" LIMEN_PACK_SUFFIX );
	EXPECT_TRUE( limen::asset::exportOf( "scene://sourceengine/maps/cs_office.bsp", false ) == "scene://sourceengine/maps/cs_office/graph.json" );
	EXPECT_TRUE( limen::asset::exportOf( "scene://dark/mis/medsci1.mis" ) == "scene://dark/mis/medsci1" LIMEN_PACK_SUFFIX );
	EXPECT_TRUE( limen::asset::exportOf( "scene://dev.glb" ) == "scene://dev" LIMEN_PACK_SUFFIX );
	EXPECT_TRUE( limen::asset::exportOf( "valve://maps/cs_office.bsp" ) == "scene://maps/cs_office" LIMEN_PACK_SUFFIX );
	EXPECT_TRUE( limen::asset::exportOf( "valve://maps/cs_office.bsp", false ) == "scene://maps/cs_office/graph.json" );
	EXPECT_TRUE( limen::asset::exportOf( "game://Data/MEDSCI1.mis" ) == "scene://Data/MEDSCI1" LIMEN_PACK_SUFFIX );
	EXPECT_TRUE( limen::asset::exportOf( "valve://models/props/chair.mdl" ) == "mdl://props/chair" LIMEN_PACK_SUFFIX );
	EXPECT_TRUE( limen::asset::exportOf( "valve://sound/doors/default_move.wav" ) == "snd://doors/default_move.wav" );
	EXPECT_TRUE( limen::asset::exportLayoutOf( "valve://maps/cs_office.bsp", false ) == "scenes/maps/cs_office/graph.json" );
	EXPECT_TRUE( limen::asset::exportOf( "scene://sourceengine/maps/cs_office/graph.json" ) == "scene://sourceengine/maps/cs_office" LIMEN_PACK_SUFFIX );
	EXPECT_TRUE( limen::asset::exportOf( "scene://sourceengine/maps/cs_office" LIMEN_PACK_SUFFIX "/graph.json", false ) == "scene://sourceengine/maps/cs_office/graph.json" );
})
// a scene of one file: laid out as data/ is, mounted over it, read by the names its folder had (a folder's path joined to a name too), its model's export
// read for its source, and written again in place, what its mounts read then the new one
TEST_WHEN(Pack_ASceneOfOneFileIsMountedOverDataAndWrittenAgainInPlace, limen::unit_test::writable(), {
	const limen::stl::string file = "user://tmp/scene_test" LIMEN_PACK_SUFFIX;
	limen::pack::Writer writer;
	writer.add( "scenes/pack_test/scene.json", bytesOf( R"({ "said": 1 })" ), limen::pack::Format::JSON, limen::pack::Compression::LZ4 );
	writer.add( "scenes/pack_test/world/graph.json", bytesOf( R"({ "name": "world" })" ), limen::pack::Format::JSON, limen::pack::Compression::LZ4 );
	writer.add( "scenes/pack_test/world/meshes.bin", repeated( 300 ), limen::pack::Format::RAW, limen::pack::Compression::NONE, "", limen::pack::flags::RANGED );
	writer.add( "pack.json", bytesOf( R"({ "root": "scenes/pack_test/scene.json" })" ), limen::pack::Format::JSON );
	EXPECT_TRUE( writer.write( file ) );
	EXPECT_TRUE( limen::vfs::layoutOf( "scene://pack_test/scene.json" ) == "scenes/pack_test/scene.json" );
	EXPECT_TRUE( limen::vfs::uriOf( "scenes/pack_test/scene.json" ) == "scene://pack_test/scene.json" );
	auto reader = std::make_shared<limen::pack::Reader>();
	EXPECT_TRUE( reader->open( file ) );
	{
		const auto mounted = limen::pack::mountRoot( reader, 300, true );
		EXPECT_EQ( limen::vfs::priorityOf( "scene://pack_test/scene.json" ), 300 );
		limen::stl::vector<uint8_t> out;
		EXPECT_TRUE( limen::vfs::readRange( "scene://pack_test/world//meshes.bin", 10, 20, out ) && out == slice( repeated( 300 ), 10, 20 ) );
		EXPECT_TRUE( limen::asset::readable( "scene://pack_test/world.glb" ) == "scene://pack_test/world/graph.json" );

		EXPECT_TRUE( limen::pack::update( file, { { "scenes/pack_test/scene.json", R"({ "said": 2 })" } } ) );
		ext::json::Value read;
		EXPECT_TRUE( ext::json::read( "scene://pack_test/scene.json", read ) );
		EXPECT_EQ( read["said"].as<int>( 0 ), 2 );
		EXPECT_TRUE( limen::vfs::exists( "scene://pack_test/world/meshes.bin" ) ); // (what was not written again is still in it)
	}
	EXPECT_FALSE( limen::vfs::exists( "scene://pack_test/scene.json" ) );
	std::filesystem::remove( limen::vfs::resolveBase( file ).c_str() );
})

#endif

// a pack looked for before it is written is read once it is, and one written over at once (within the second it was read in) is read as it is now
// (`test Pack`)
TEST_WHEN(Pack_APackWrittenIsReadAsWritten, limen::unit_test::writable(), {
	const limen::stl::string folder = "user://tmp/pack_written/";
	limen::vfs::mkdir( folder );
	const auto file = folder + "late" LIMEN_PACK_SUFFIX;
	limen::vfs::remove( file ); // (the last run's)
	EXPECT_FALSE( limen::vfs::exists( file + "/a.txt" ) ); // (looked for: there is none)
	limen::pack::Writer first;
	first.add( "a.txt", "one", 3 );
	EXPECT_TRUE( first.write( file ) );
	EXPECT_TRUE( limen::vfs::exists( file + "/a.txt" ) );
	limen::pack::Writer second;
	second.add( "b.txt", "two!", 4 );
	EXPECT_TRUE( second.write( file ) );
	EXPECT_TRUE( limen::vfs::exists( file + "/b.txt" ) );
	EXPECT_FALSE( limen::vfs::exists( file + "/a.txt" ) );
	limen::stl::vector<uint8_t> bytes;
	EXPECT_TRUE( limen::vfs::read( file + "/b.txt", bytes ) );
	EXPECT_EQ( limen::stl::string( bytes.begin(), bytes.end() ), limen::stl::string( "two!" ) );
	const auto reader = limen::pack::containerOf( file );
	EXPECT_TRUE( reader && reader->find( "b.txt" ) );
})
