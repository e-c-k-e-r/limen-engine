// Packs (`test Pack`): what is added is read back as it was, alone and mounted as the folder it was made of
#include <uf/engine/asset/pack.h>
#include <uf/engine/description/description.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/io/file.h>
#include <uf/utils/io/vfs.h>
#include <uf/utils/tests/tests.h>
#include <uf/engine/asset/asset.h>

#include <algorithm>
#include <cstring>
#if !UF_ENV_DREAMCAST
	#include <filesystem>
#endif

namespace {
	uf::stl::vector<uint8_t> bytesOf( const char* s ) { return uf::stl::vector<uint8_t>( (const uint8_t*) s, (const uint8_t*) s + std::strlen( s ) ); }
	uf::stl::vector<uint8_t> repeated( size_t n ) { uf::stl::vector<uint8_t> v( n ); for ( size_t i = 0; i < n; ++i ) v[i] = (uint8_t) ( i % 7 ); return v; }
	uf::stl::vector<uint8_t> slice( const uf::stl::vector<uint8_t>& v, size_t start, size_t length ) { return uf::stl::vector<uint8_t>( v.begin() + start, v.begin() + start + length ); }
}

TEST(Pack_AnEntryIsReadBackAsItWasAddedCompressedOrNotAndEachStartsOnA32ByteBoundary, {
	const auto plain = bytesOf( "hello" );
	const auto big = repeated( 4096 );
	uf::pack::Writer writer;
	EXPECT_TRUE( writer.add( "a/plain.txt", plain ) );
	EXPECT_TRUE( writer.add( "a/big.bin", big, uf::pack::Format::RAW, uf::pack::Compression::LZ4 ) );
	EXPECT_TRUE( writer.add( "a/big.bin", plain, uf::pack::Format::RAW, uf::pack::Compression::NONE, "min" ) );
	EXPECT_FALSE( writer.add( "a/plain.txt", big ) ); // (there already)

	uf::pack::Reader reader;
	EXPECT_TRUE( reader.open( writer.write() ) );
	EXPECT_EQ( reader.entries().size(), (size_t) 3 );
	const auto* whole = reader.find( "a/big.bin" );
	EXPECT_TRUE( whole && whole->compression == uf::pack::Compression::LZ4 && whole->stored < big.size() );
	const auto* min = reader.find( "a/big.bin", { "strip", "min", "" } );
	EXPECT_TRUE( min && min->variant == "min" );
	EXPECT_TRUE( reader.find( "a/nothing.bin" ) == NULL );

	uf::stl::vector<uint8_t> out;
	EXPECT_TRUE( whole && reader.read( *whole, out ) && out == big );
	EXPECT_TRUE( min && reader.read( *min, out ) && out == plain );
	EXPECT_TRUE( whole && reader.readRange( *whole, 100, 10, out ) && out == slice( big, 100, 10 ) );
	for ( const auto& entry : reader.entries() ) EXPECT_EQ( entry.offset % uf::pack::ALIGNMENT, (uint64_t) 0 );
})

TEST(Pack_TheSameBytesAreStoredOnce, {
	const auto big = repeated( 1000 );
	uf::pack::Writer writer;
	writer.add( "x.bin", big );
	writer.add( "y.bin", big );
	const auto bytes = writer.write();
	EXPECT_LT( bytes.size(), big.size() * 2 );

	uf::pack::Reader reader;
	EXPECT_TRUE( reader.open( bytes.data(), bytes.size() ) );
	const auto* x = reader.find( "x.bin" );
	const auto* y = reader.find( "y.bin" );
	EXPECT_TRUE( x && y && x->offset == y->offset );
})

TEST(Pack_ACutChangedOrForeignFileIsRefused, {
	uf::pack::Writer writer;
	writer.add( "pack.json", bytesOf( "{}" ), uf::pack::Format::JSON );
	writer.add( "x.bin", repeated( 300 ) );
	const auto bytes = writer.write();

	uf::pack::Reader reader;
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

TEST(Pack_ALooseFilesNameSaysWhatItIsInAPack, {
	auto name = uf::pack::nameOf( "models/x/graph.msgpack.lz4" );
	EXPECT_TRUE( name.path == "models/x/graph.json" && name.variant.empty() && name.format == uf::pack::Format::MSGPACK && name.compression == uf::pack::Compression::LZ4 );
	name = uf::pack::nameOf( "meshes.min.bin" );
	EXPECT_TRUE( name.path == "meshes.bin" && name.variant == "min" && name.format == uf::pack::Format::RAW );
	name = uf::pack::nameOf( "a.b/images.dtex.bin" );
	EXPECT_TRUE( name.path == "a.b/images.bin" && name.variant == "dtex" );
	name = uf::pack::nameOf( "lightmap.0.png" ); // (0 is no variant)
	EXPECT_TRUE( name.path == "lightmap.0.png" && name.variant.empty() );

	EXPECT_TRUE( uf::pack::looseOf( "meshes.bin", "min" ) == "meshes.min.bin" );
	EXPECT_TRUE( uf::pack::looseOf( "a.b/images", "dtex" ) == "a.b/images.dtex" );
	EXPECT_TRUE( uf::pack::looseOf( "graph.json", "" ) == "graph.json" );
})

TEST(Pack_APackLaidOutAsDataIsMountedOverItAndWhatItDoesNotHaveIsStillOnDisk, {
	uf::pack::Writer writer;
	writer.add( "scripts/pack_test_only.lua", bytesOf( "return 1" ) );
	writer.add( "materials/pack_test_only.png", bytesOf( "not an image" ) );
	auto reader = std::make_shared<uf::pack::Reader>();
	EXPECT_TRUE( reader->open( writer.write() ) );
	{
		const auto mounted = uf::pack::mountRoot( reader, 300, true );
		EXPECT_EQ( mounted.size(), uf::vfs::schemes.size() );
		EXPECT_TRUE( uf::vfs::exists( "lua://pack_test_only.lua" ) );
		EXPECT_TRUE( uf::vfs::exists( "tex://pack_test_only.png" ) );
		EXPECT_TRUE( uf::vfs::exists( "data://scripts/pack_test_only.lua" ) );
		EXPECT_FALSE( uf::vfs::isPhysical( "lua://pack_test_only.lua" ) );
		// (what is on disk below it is still said to be: by the mount that has it)
		EXPECT_TRUE( uf::vfs::exists( "lua://main.lua" ) );
		EXPECT_TRUE( uf::vfs::isPhysical( "lua://main.lua" ) );
		EXPECT_TRUE( uf::io::resolveURI( "/scripts/pack_test_only.lua" ) == "lua://pack_test_only.lua" );
	}
	EXPECT_FALSE( uf::vfs::exists( "lua://pack_test_only.lua" ) );
})

TEST(Pack_WhatIsWrittenUnderACollectorGoesIntoAPackAsItsFolderHadIt, {
	auto collector = std::make_shared<uf::pack::Collector>();
	const auto mounted = uf::vfs::mount( uf::pack::collect( "collecttest://", collector ), true );
	uf::stl::vector<uint8_t> buffer = repeated( 100 );
	EXPECT_EQ( uf::vfs::write( "collecttest:///models//meshes.min.bin", buffer.data(), buffer.size() ), buffer.size() );
	const auto json = bytesOf( R"({ "a": 1 })" );
	EXPECT_EQ( uf::vfs::write( "collecttest://graph.json", json.data(), json.size() ), json.size() );
	EXPECT_EQ( uf::vfs::write( "collecttest://graph.json", json.data(), json.size() ), json.size() ); // (again: over it)

	uf::pack::Reader reader;
	EXPECT_TRUE( reader.open( collector->writer.write() ) );
	EXPECT_EQ( reader.entries().size(), (size_t) 2 );
	const auto* meshes = reader.find( "models/meshes.bin", { "min" } );
	EXPECT_TRUE( meshes && ( meshes->flags & uf::pack::flags::RANGED ) && meshes->compression == uf::pack::Compression::NONE );
	const auto* graph = reader.find( "graph.json" );
	EXPECT_TRUE( graph && graph->format == uf::pack::Format::JSON );
})

#if !UF_ENV_DREAMCAST
TEST(Pack_AMountedPackIsReadAsTheFolderItWasMadeOf, {
	const uf::stl::string folder = "user://tmp/pack_test/";
	const uf::stl::string file = "user://tmp/pack_test.pack";
	const uf::stl::string disk = uf::vfs::resolveBase( folder ); // (where it is on disk, to clean up)
	std::filesystem::remove_all( disk.c_str() );
	EXPECT_TRUE( uf::vfs::mkdir( folder + "sub" ) );
	const auto json = bytesOf( R"({ "name": "packed", "n": [ 1, 2, 3 ] })" );
	uf::io::write( folder + "graph.json", json );
	uf::io::write( folder + "meshes.bin", repeated( 300 ) );
	uf::io::write( folder + "meshes.min.bin", repeated( 30 ) );
	uf::io::write( folder + "sub/a.txt", bytesOf( "a" ) );

	uf::pack::Writer writer;
	EXPECT_EQ( writer.addFolder( folder ), (size_t) 4 );
	EXPECT_TRUE( writer.write( file ) );
	std::filesystem::remove_all( disk.c_str() );

	auto reader = std::make_shared<uf::pack::Reader>();
	EXPECT_TRUE( reader->open( file ) );
	{
		auto mounted = uf::vfs::mount( uf::pack::mount( "packtest://", reader ), true );
		EXPECT_TRUE( uf::vfs::exists( "packtest://meshes.min.bin" ) );
		EXPECT_TRUE( uf::vfs::exists( "packtest://sub" ) );
		EXPECT_FALSE( uf::vfs::exists( "packtest://meshes.strip.bin" ) );

		uf::stl::vector<uint8_t> out;
		EXPECT_TRUE( uf::vfs::read( "packtest://meshes.min.bin", out ) && out == repeated( 30 ) );
		EXPECT_TRUE( uf::vfs::readRange( "packtest://meshes.bin", 10, 20, out ) && out == slice( repeated( 300 ), 10, 20 ) );
		EXPECT_EQ( uf::vfs::size( "packtest://sub/a.txt" ), (size_t) 1 );

		auto listed = uf::vfs::list( "packtest://", "", true );
		std::sort( listed.begin(), listed.end() );
		EXPECT_TRUE( listed == uf::stl::vector<uf::stl::string>( { "graph.json", "meshes.bin", "meshes.min.bin", "sub/a.txt" } ) );
		EXPECT_EQ( uf::vfs::list( "packtest://", ".bin", false ).size(), (size_t) 2 );

		uf::Serializer read;
		EXPECT_TRUE( read.readFromFile( "packtest://graph.json" ) );
		EXPECT_TRUE( read["name"].as<uf::stl::string>() == "packed" && read["n"].size() == 3 );
	}
	EXPECT_FALSE( uf::vfs::exists( "packtest://meshes.bin" ) ); // (unmounted)

	// stored as msgpack, still read as graph.json
	uf::Serializer source;
	source["name"] = "binary";
	const auto encoded = source.serialize( { "msgpack" } );
	uf::pack::Writer binary;
	binary.add( "graph.json", encoded.data(), encoded.size(), uf::pack::Format::MSGPACK, uf::pack::Compression::LZ4 );
	auto other = std::make_shared<uf::pack::Reader>();
	EXPECT_TRUE( other->open( binary.write() ) );
	{
		auto mounted = uf::vfs::mount( uf::pack::mount( "packtest://", other, "" ), true );
		EXPECT_TRUE( uf::vfs::format( "packtest://graph.json" ) == "msgpack" );
		uf::Serializer read;
		EXPECT_TRUE( read.readFromFile( "packtest://graph.json" ) );
		EXPECT_TRUE( read["name"].as<uf::stl::string>() == "binary" );
	}
	std::filesystem::remove( uf::vfs::resolveBase( file ).c_str() );
})
TEST(Pack_AFolderLaidOutAsDataIsMountedOverIt, {
	const uf::stl::string folder = "user://tmp/addon_test/";
	const uf::stl::string disk = uf::vfs::resolveBase( folder );
	std::filesystem::remove_all( disk.c_str() );
	uf::io::write( folder + "scripts/addon_test_only.lua", bytesOf( "return 2" ) );
	{
		const auto mounted = uf::vfs::mountRoot( disk, 300, true );
		uf::stl::vector<uint8_t> out;
		EXPECT_TRUE( uf::vfs::read( "lua://addon_test_only.lua", out ) && out == bytesOf( "return 2" ) );
		EXPECT_TRUE( uf::vfs::isPhysical( "lua://addon_test_only.lua" ) );
		EXPECT_TRUE( uf::vfs::exists( "lua://main.lua" ) );
	}
	EXPECT_FALSE( uf::vfs::exists( "lua://addon_test_only.lua" ) );
	std::filesystem::remove_all( disk.c_str() );
})

TEST(Pack_APackIsReadAsAFolderOfItsOwnNameAndLoadsAsItsManifestsRoot, {
	const uf::stl::string file = "user://tmp/container_test.pack";
	uf::pack::Writer writer;
	writer.add( "graph.json", bytesOf( R"({ "name": "contained" })" ), uf::pack::Format::JSON, uf::pack::Compression::LZ4 );
	writer.add( "meshes.bin", repeated( 300 ), uf::pack::Format::RAW, uf::pack::Compression::NONE, "", uf::pack::flags::RANGED );
	writer.add( "pack.json", bytesOf( R"({ "root": "graph.json" })" ), uf::pack::Format::JSON );
	EXPECT_TRUE( writer.write( file ) );

	EXPECT_TRUE( uf::vfs::exists( file + "/meshes.bin" ) );
	EXPECT_TRUE( uf::vfs::exists( file ) ); // (the file itself)
	EXPECT_FALSE( uf::vfs::exists( file + "/nothing.bin" ) );
	EXPECT_FALSE( uf::vfs::isPhysical( file + "/meshes.bin" ) );
	uf::stl::vector<uint8_t> out;
	EXPECT_TRUE( uf::vfs::readRange( file + "/meshes.bin", 10, 20, out ) && out == slice( repeated( 300 ), 10, 20 ) );
	EXPECT_EQ( uf::vfs::list( file, ".bin" ).size(), (size_t) 1 );
	EXPECT_EQ( uf::vfs::write( file + "/new.bin", out.data(), out.size() ), (size_t) 0 ); // (read only)

	uf::Serializer read;
	EXPECT_TRUE( read.readFromFile( file + "/graph.json" ) );
	EXPECT_TRUE( read["name"].as<uf::stl::string>() == "contained" );

	EXPECT_TRUE( uf::pack::rootOf( file ) == file + "/graph.json" );
	EXPECT_TRUE( uf::asset::resolveToPayload( file ).filename == file + "/graph.json" );
	std::filesystem::remove( uf::vfs::resolveBase( file ).c_str() );
})

// a release's disc: what the Dreamcast never reads is left out of a pack (the full of what it has a variant of, a file beside its own, a graph's image it
// has the dtex of), the rest as it was, and the header says for what
TEST(Pack_StrippedForTheDreamcastItKeepsWhatTheDreamcastReads, {
	const uf::stl::string file = "user://tmp/strip_test.pack";
	uf::pack::Writer writer;
	writer.add( "models/a/graph.json", bytesOf( R"({ "images": [ { "name": "0", "filename": "image.0.png", "dtex": { "filename": "images.dtex.bin" } }, { "name": "1", "filename": "image.1.png" } ] })" ), uf::pack::Format::JSON, uf::pack::Compression::LZ4 );
	writer.add( "models/a/image.0.png", repeated( 40 ) ); // (its dtex is in images.dtex.bin)
	writer.add( "models/a/image.1.png", repeated( 41 ) ); // (none: kept)
	writer.add( "models/a/images.dtex.bin", repeated( 42 ) );
	writer.add( "models/a/meshes.bin", repeated( 300 ) );
	writer.add( "models/a/meshes.bin", repeated( 30 ), uf::pack::Format::RAW, uf::pack::Compression::NONE, "min" );
	writer.add( "models/b/graph.json", bytesOf( R"({ "metadata": { "renderer": { "minified": false } } })" ), uf::pack::Format::JSON );
	writer.add( "models/b/meshes.bin", repeated( 301 ) ); // (its graph wants it whole: kept)
	writer.add( "models/b/meshes.bin", repeated( 31 ), uf::pack::Format::RAW, uf::pack::Compression::NONE, "min" );
	writer.add( "materials/c/albedo.png", repeated( 50 ) );
	writer.add( "materials/c/albedo.png", repeated( 51 ), uf::pack::Format::RAW, uf::pack::Compression::NONE, "dtex" );
	writer.add( "scenes/d/lightmap.0.png", repeated( 60 ) );
	writer.add( "scenes/d/lightmap.0.dtex", repeated( 61 ) );
	writer.add( "sounds/e.ogg", repeated( 70 ) );
	writer.add( "sounds/e.adp", repeated( 71 ) );
	writer.add( "sounds/f.ogg", repeated( 72 ) ); // (no adp: kept)
	EXPECT_TRUE( writer.write( file ) );

	uf::stl::string why;
	EXPECT_EQ( uf::pack::strip( file, uf::pack::targets::DREAMCAST, &why ), (size_t) 5 );
	EXPECT_TRUE( why.empty() );
	uf::pack::Reader reader;
	EXPECT_TRUE( reader.open( file ) );
	EXPECT_EQ( reader.header().targets, uf::pack::targets::DREAMCAST );
	const auto has = [&]( const char* path, const char* variant = "" ) { return reader.find( path, { variant } ) != NULL; };
	EXPECT_FALSE( has( "models/a/image.0.png" ) ); EXPECT_TRUE( has( "models/a/image.1.png" ) ); EXPECT_TRUE( has( "models/a/images.dtex.bin" ) );
	EXPECT_FALSE( has( "models/a/meshes.bin" ) ); EXPECT_TRUE( has( "models/a/meshes.bin", "min" ) );
	EXPECT_TRUE( has( "models/b/meshes.bin" ) ); EXPECT_TRUE( has( "models/b/meshes.bin", "min" ) );
	EXPECT_FALSE( has( "materials/c/albedo.png" ) ); EXPECT_TRUE( has( "materials/c/albedo.png", "dtex" ) );
	EXPECT_FALSE( has( "scenes/d/lightmap.0.png" ) ); EXPECT_TRUE( has( "scenes/d/lightmap.0.dtex" ) );
	EXPECT_FALSE( has( "sounds/e.ogg" ) ); EXPECT_TRUE( has( "sounds/e.adp" ) ); EXPECT_TRUE( has( "sounds/f.ogg" ) );
	uf::stl::vector<uint8_t> out;
	const auto* kept = reader.find( "models/a/image.1.png" );
	EXPECT_TRUE( kept && reader.read( *kept, out ) && out == repeated( 41 ) );
	EXPECT_EQ( uf::pack::strip( file, uf::pack::targets::DREAMCAST ), (size_t) 0 ); // (nothing more)
	std::filesystem::remove( uf::vfs::resolveBase( file ).c_str() );
})

// a pack's manifest is its struct: bytes in a pack, JSON in a folder, read back as it was; an older JSON's (a square's size as one number, slots by name) read too
TEST(Pack_AManifestIsBytesInAPackAndJsonInAFolder, {
	uf::pack::Manifest manifest;
	manifest.name = "office"; manifest.kind = "scene"; manifest.scene = "scene.json"; manifest.root = "graph.json"; manifest.size = { 2, 3 };
	manifest.dtex = { "albedo:RGB565" };
	const uf::stl::string file = "user://tmp/manifest_test.pack";
	uf::pack::Writer writer;
	writer.add( "pack.json", uf::pack::bytesOf( manifest ), uf::pack::Format::NATIVE );
	EXPECT_TRUE( writer.write( file ) );
	uf::pack::Manifest read;
	EXPECT_TRUE( uf::pack::manifestOf( file, read ) );
	EXPECT_TRUE( read.name == "office" && read.kind == "scene" && read.scene == "scene.json" && read.root == "graph.json" );
	EXPECT_TRUE( read.size.x == 2 && read.size.y == 3 && read.dtex.size() == 1 && read.dtex[0] == "albedo:RGB565" );
	std::filesystem::remove( uf::vfs::resolveBase( file ).c_str() );
	const uf::stl::string folder = "user://tmp/manifest_test";
	uf::io::mkdir( folder );
	const auto text = uf::pack::jsonOf( manifest );
	uf::io::write( folder + "/pack.json", text.data(), text.size() );
	uf::pack::Manifest unpacked;
	EXPECT_TRUE( uf::pack::manifestOf( folder, unpacked ) && unpacked.scene == "scene.json" && unpacked.size.y == 3 );
	const uf::stl::string older = R"({ "root": "material.bin", "kind": "material", "size": 2, "slots": { "albedo": { "dtex": "ARGB4444" } } })";
	uf::io::write( folder + "/pack.json", older.data(), older.size() );
	EXPECT_TRUE( uf::pack::manifestOf( folder, unpacked ) && unpacked.size.x == 2 && unpacked.size.y == 2 && unpacked.dtex.size() == 1 && unpacked.dtex[0] == "albedo:ARGB4444" );
	std::filesystem::remove_all( uf::vfs::resolveBase( folder ).c_str() );
})
// a pack unpacks into the folder it was (its descriptions and manifest as JSON, what is beside a description said from there), and that folder packs
// back into the same bytes for them
TEST(Pack_APackUnpacksIntoItsFolderAndPacksBack, {
	const uf::stl::string file = "user://tmp/unpack_test.pack", folder = "user://tmp/unpack_test";
	ext::json::Value scene;
	ext::json::decode( scene, uf::stl::string( R"({ "name": "Unpacked", "assets": [ "./thing.lua" ] })" ) );
	const auto described = uf::description::streamOf( scene, file + "/scene.json" );
	uf::pack::Manifest manifest;
	manifest.kind = "scene"; manifest.scene = "scene.json";
	uf::pack::Writer writer;
	writer.add( "scene.json", described, uf::pack::Format::NATIVE );
	writer.add( "thing.lua", bytesOf( "return 1" ) );
	writer.add( "pack.json", uf::pack::bytesOf( manifest ), uf::pack::Format::NATIVE );
	EXPECT_TRUE( writer.write( file ) );
	EXPECT_EQ( uf::pack::unpack( file, folder ), (size_t) 3 );
	uf::Serializer json;
	EXPECT_TRUE( json.readFromFile( folder + "/scene.json" ) );
	EXPECT_TRUE( json["assets"].size() == 1 && ( json["assets"][0].is<uf::stl::string>() ? json["assets"][0].as<uf::stl::string>() : json["assets"][0]["filename"].as<uf::stl::string>( "" ) ) == "./thing.lua" );
	uf::pack::Manifest unpacked;
	EXPECT_TRUE( uf::pack::manifestOf( folder, unpacked ) && unpacked.scene == "scene.json" );
	uf::pack::Writer again;
	EXPECT_EQ( again.addFolder( folder ), (size_t) 3 );
	const auto bytes = again.write();
	uf::pack::Reader reader;
	EXPECT_TRUE( reader.open( bytes.data(), bytes.size() ) );
	const auto* entry = reader.find( "scene.json" );
	EXPECT_TRUE( entry && entry->format == uf::pack::Format::NATIVE );
	uf::stl::vector<uint8_t> read;
	if ( entry ) EXPECT_TRUE( reader.read( *entry, read ) && read == uf::description::streamOf( scene, folder + "/scene.json" ) );
	std::filesystem::remove( uf::vfs::resolveBase( file ).c_str() );
	std::filesystem::remove_all( uf::vfs::resolveBase( folder ).c_str() );
})
// a model's export is beside it under data/ (its extension .pack, or a folder of its name); one from a mount is at its path there as data/ lays it out,
// under scenes/ where that is none of data/'s; one of an export is that export
TEST(Pack_AnExportIsBesideItsSourceOrUnderScenesByItsPathInItsMount, {
	EXPECT_TRUE( uf::asset::exportOf( "scene://sourceengine/maps/cs_office.bsp" ) == "scene://sourceengine/maps/cs_office.pack" );
	EXPECT_TRUE( uf::asset::exportOf( "scene://sourceengine/maps/cs_office.bsp", false ) == "scene://sourceengine/maps/cs_office/graph.json" );
	EXPECT_TRUE( uf::asset::exportOf( "scene://dark/mis/medsci1.mis" ) == "scene://dark/mis/medsci1.pack" );
	EXPECT_TRUE( uf::asset::exportOf( "scene://dev.glb" ) == "scene://dev.pack" );
	EXPECT_TRUE( uf::asset::exportOf( "valve://maps/cs_office.bsp" ) == "scene://maps/cs_office.pack" );
	EXPECT_TRUE( uf::asset::exportOf( "valve://maps/cs_office.bsp", false ) == "scene://maps/cs_office/graph.json" );
	EXPECT_TRUE( uf::asset::exportOf( "game://Data/MEDSCI1.mis" ) == "scene://Data/MEDSCI1.pack" );
	EXPECT_TRUE( uf::asset::exportOf( "valve://models/props/chair.mdl" ) == "mdl://props/chair.pack" );
	EXPECT_TRUE( uf::asset::exportOf( "valve://sound/doors/default_move.wav" ) == "snd://doors/default_move.wav" );
	EXPECT_TRUE( uf::asset::exportLayoutOf( "valve://maps/cs_office.bsp", false ) == "scenes/maps/cs_office/graph.json" );
	EXPECT_TRUE( uf::asset::exportOf( "scene://sourceengine/maps/cs_office/graph.json" ) == "scene://sourceengine/maps/cs_office.pack" );
	EXPECT_TRUE( uf::asset::exportOf( "scene://sourceengine/maps/cs_office.pack/graph.json", false ) == "scene://sourceengine/maps/cs_office/graph.json" );
})
// a scene of one file: laid out as data/ is, mounted over it, read by the names its folder had (a folder's path joined to a name too), its model's export
// read for its source, and written again in place, what its mounts read then the new one
TEST(Pack_ASceneOfOneFileIsMountedOverDataAndWrittenAgainInPlace, {
	const uf::stl::string file = "user://tmp/scene_test.pack";
	uf::pack::Writer writer;
	writer.add( "scenes/pack_test/scene.json", bytesOf( R"({ "said": 1 })" ), uf::pack::Format::JSON, uf::pack::Compression::LZ4 );
	writer.add( "scenes/pack_test/world/graph.json", bytesOf( R"({ "name": "world" })" ), uf::pack::Format::JSON, uf::pack::Compression::LZ4 );
	writer.add( "scenes/pack_test/world/meshes.bin", repeated( 300 ), uf::pack::Format::RAW, uf::pack::Compression::NONE, "", uf::pack::flags::RANGED );
	writer.add( "pack.json", bytesOf( R"({ "root": "scenes/pack_test/scene.json" })" ), uf::pack::Format::JSON );
	EXPECT_TRUE( writer.write( file ) );
	EXPECT_TRUE( uf::vfs::layoutOf( "scene://pack_test/scene.json" ) == "scenes/pack_test/scene.json" );
	EXPECT_TRUE( uf::vfs::uriOf( "scenes/pack_test/scene.json" ) == "scene://pack_test/scene.json" );
	auto reader = std::make_shared<uf::pack::Reader>();
	EXPECT_TRUE( reader->open( file ) );
	{
		const auto mounted = uf::pack::mountRoot( reader, 300, true );
		EXPECT_EQ( uf::vfs::priorityOf( "scene://pack_test/scene.json" ), 300 );
		uf::stl::vector<uint8_t> out;
		EXPECT_TRUE( uf::vfs::readRange( "scene://pack_test/world//meshes.bin", 10, 20, out ) && out == slice( repeated( 300 ), 10, 20 ) );
		EXPECT_TRUE( uf::asset::readable( "scene://pack_test/world.glb" ) == "scene://pack_test/world/graph.json" );

		EXPECT_TRUE( uf::pack::update( file, { { "scenes/pack_test/scene.json", R"({ "said": 2 })" } } ) );
		uf::Serializer read;
		EXPECT_TRUE( read.readFromFile( "scene://pack_test/scene.json" ) );
		EXPECT_EQ( read["said"].as<int>( 0 ), 2 );
		EXPECT_TRUE( uf::vfs::exists( "scene://pack_test/world/meshes.bin" ) ); // (what was not written again is still in it)
	}
	EXPECT_FALSE( uf::vfs::exists( "scene://pack_test/scene.json" ) );
	std::filesystem::remove( uf::vfs::resolveBase( file ).c_str() );
})

#endif

// a pack looked for before it is written is read once it is, and one written over at once (within the second it was read in) is read as it is now
// (`test Pack`)
TEST(Pack_APackWrittenIsReadAsWritten, {
	const uf::stl::string folder = "user://tmp/pack_written/";
	uf::vfs::mkdir( folder );
	const auto file = folder + "late.pack";
	uf::vfs::remove( file ); // (the last run's)
	EXPECT_FALSE( uf::vfs::exists( file + "/a.txt" ) ); // (looked for: there is none)
	uf::pack::Writer first;
	first.add( "a.txt", "one", 3 );
	EXPECT_TRUE( first.write( file ) );
	EXPECT_TRUE( uf::vfs::exists( file + "/a.txt" ) );
	uf::pack::Writer second;
	second.add( "b.txt", "two!", 4 );
	EXPECT_TRUE( second.write( file ) );
	EXPECT_TRUE( uf::vfs::exists( file + "/b.txt" ) );
	EXPECT_FALSE( uf::vfs::exists( file + "/a.txt" ) );
	uf::stl::vector<uint8_t> bytes;
	EXPECT_TRUE( uf::vfs::read( file + "/b.txt", bytes ) );
	EXPECT_EQ( uf::stl::string( bytes.begin(), bytes.end() ), uf::stl::string( "two!" ) );
	const auto reader = uf::pack::containerOf( file );
	EXPECT_TRUE( reader && reader->find( "b.txt" ) );
})
