// saved games, `test Save`
#include <uf/engine/save/save.h>
#include <uf/engine/asset/pack.h>
#include <uf/engine/record/archive.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/description/description.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/hook/payloads.h>
#include <uf/utils/tests/tests.h>
#include <uf/utils/io/vfs.h>
#include <uf/utils/io/file.h>
#include <uf/utils/io/fmt.h>

#include <algorithm>
#if !UF_ENV_DREAMCAST
	#include <filesystem>
#endif

#if !UF_ENV_DREAMCAST
namespace {
	void removeFile( const uf::stl::string& file ) { std::filesystem::remove( uf::vfs::resolveBase( file ).c_str() ); }
}

// a save of the scene as it is: a pack whose manifest says what to load and when, holding the scene's records; Load Game lists it
TEST_WHEN(Save_ASaveIsAPackThatSaysWhatToLoadAndHoldsTheRecords, !uf::scene::scenes.empty(), {
	const auto& loaded = uf::scene::getCurrentScene().getComponent<uf::SceneBehavior::Metadata>();
	const auto report = uf::save::write( "zz_save_test" );
	EXPECT_TRUE( report.why.empty() );
	EXPECT_EQ( report.save.file, uf::stl::string( "user://saves/zz_save_test.pack" ) );
	if ( report.save.file.empty() ) return;
	uf::pack::Manifest manifest;
	EXPECT_TRUE( uf::pack::manifestOf( report.save.file, manifest ) );
	EXPECT_EQ( manifest.scene, loaded.name );
	EXPECT_EQ( manifest.map, loaded.map );
	EXPECT_TRUE( manifest.time > 0 );
	EXPECT_FALSE( manifest.name.empty() );
	uf::pack::Reader reader;
	EXPECT_TRUE( reader.open( report.save.file ) );
	uf::stl::vector<uint8_t> records;
	const auto* entry = reader.find( "records" );
	EXPECT_TRUE( entry && reader.read( *entry, records ) );
	uf::stl::vector<uf::record::Entry> entries;
	EXPECT_TRUE( uf::record::unarchive( records, manifest.map.empty() ? manifest.scene : manifest.scene + " " + manifest.map, entries ) );
	EXPECT_EQ( entries.size(), report.records );
	const auto saves = uf::save::list();
	const auto found = std::find_if( saves.begin(), saves.end(), [&]( const pod::Save& s ) { return s.file == report.save.file; } );
	EXPECT_TRUE( found != saves.end() );
	if ( found != saves.end() ) {
		EXPECT_EQ( found->time, manifest.time );
		EXPECT_EQ( found->scene, manifest.scene );
		EXPECT_FALSE( found->date.empty() );
	}
	for ( size_t i = 1; i < saves.size(); ++i ) EXPECT_TRUE( saves[i - 1].time >= saves[i].time ); // newest first
	removeFile( report.save.file );
})

// what is not a save loads nothing: no file, or a pack that names no scene
TEST(Save_WhatIsNotASaveIsNotLoaded, {
	const auto before = uf::save::status();
	EXPECT_FALSE( uf::save::load( "zz_no_such_save" ).empty() );
	const uf::stl::string file = "user://saves/zz_not_a_save.pack";
	uf::pack::Manifest manifest;
	manifest.name = "not a save";
	uf::pack::Writer writer;
	writer.add( "pack.json", uf::pack::bytesOf( manifest ), uf::pack::Format::NATIVE );
	uf::io::mkdir( "user://saves/" );
	EXPECT_TRUE( writer.write( file ) );
	EXPECT_FALSE( uf::save::load( file ).empty() );
	const auto saves = uf::save::list();
	EXPECT_TRUE( std::none_of( saves.begin(), saves.end(), [&]( const pod::Save& s ) { return s.file == file; } ) );
	EXPECT_EQ( uf::save::status(), before ); // nothing waits
	removeFile( file );
})

// a save of a spawned entity: its spawned entry says what it is made from and under, and its record is under its ID; made again from that entry
// and given that record it says the same again, its queued hook included, as the player given its own record does: a save made right after a load
// holds what the load gave (`test Save`)
TEST_WHEN(Save_ASpawnAndThePlayerGivenWhatASaveKeptSayTheSameAgain, !uf::scene::scenes.empty(), {
	auto& scene = uf::scene::getCurrentScene();
	uf::Serializer json;
	json.deserialize( uf::stl::string( R"({ "name": "zz spawned", "transform": { "position": [ 1, 2, 3 ] } })" ) );
	auto& spawned = scene.loadChild( json, false ).as<uf::Object>();
	EXPECT_TRUE( uf::description::spawn( spawned ) > 0 );
	spawned.initialize();
	spawned.getComponent<pod::Transform<>>().position = { 4, 5, 6 };
	pod::payloads::sceneLoad load;
	load.scene = "zz";
	spawned.queueHook( "test:Save.Again.%UID%", load, 20.0f );
	const auto id = uf::description::idOf( spawned );

	const auto report = uf::save::write( "zz_save_spawned" );
	EXPECT_TRUE( report.why.empty() );
	EXPECT_TRUE( report.spawned >= 1 );
	if ( report.save.file.empty() ) { spawned.queueDeletion(); return; }
	uf::pack::Reader reader;
	EXPECT_TRUE( reader.open( report.save.file ) );
	uf::stl::vector<uint8_t> list, records;
	const auto* listed = reader.find( "spawned" );
	EXPECT_TRUE( listed && reader.read( *listed, list ) );
	const auto* recorded = reader.find( "records" );
	EXPECT_TRUE( recorded && reader.read( *recorded, records ) );
	uf::stl::vector<uf::record::Entry> entries;
	const auto& loaded = scene.getComponent<uf::SceneBehavior::Metadata>();
	EXPECT_TRUE( uf::record::unarchive( records, loaded.map.empty() ? loaded.name : loaded.name + " " + loaded.map, entries ) );
	const auto entry = std::find_if( entries.begin(), entries.end(), [&]( const uf::record::Entry& e ) { return e.id == id; } );
	EXPECT_TRUE( entry != entries.end() );
	removeFile( report.save.file );

	uf::description::Spawn first;
	EXPECT_TRUE( uf::description::spawnOf( spawned, first ) );
	EXPECT_TRUE( first.source.empty() && !first.description.empty() ); // made by code: its description's bytes
	EXPECT_EQ( first.parent, uf::description::idOf( scene ) );
	const auto record = uf::record::captureSpawned( spawned );
	spawned.queueDeletion();
	auto* again = uf::description::respawn( scene, first );
	EXPECT_TRUE( again != nullptr );
	if ( !again ) return;
	EXPECT_EQ( uf::description::idOf( *again ), id );
	EXPECT_TRUE( uf::record::apply( *again, record.bytes ) && uf::record::settle( *again, record.bytes ) );
	uf::description::Spawn second;
	EXPECT_TRUE( uf::description::spawnOf( *again, second ) );
	EXPECT_TRUE( second.id == first.id && second.parent == first.parent && second.source == first.source && second.description == first.description );
	EXPECT_TRUE( uf::record::captureSpawned( *again ).bytes == record.bytes );
	EXPECT_EQ( again->getComponent<uf::ObjectBehavior::Metadata>().hooks.queue.size(), size_t(1) );
	again->queueDeletion();

	auto& player = scene.getPlayer();
	if ( (uf::Entity*) &player == (uf::Entity*) &scene ) return;
	auto& object = player.as<uf::Object>();
	const auto own = uf::record::captureSpawned( object );
	EXPECT_TRUE( uf::record::apply( object, own.bytes ) && uf::record::settle( object, own.bytes ) );
	EXPECT_TRUE( uf::record::captureSpawned( object ).bytes == own.bytes );
})
#endif
