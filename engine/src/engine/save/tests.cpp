// saved games, `test Save`
#include <limen/engine/save/save.h>
#include <limen/engine/asset/pack.h>
#include <limen/engine/record/archive.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/description/description.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/hook/payloads.h>
#include <limen/utils/tests/tests.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/fmt.h>

#include <algorithm>
#if !LIMEN_ENV_DREAMCAST
	#include <filesystem>
#endif

#if !LIMEN_ENV_DREAMCAST
namespace {
	void removeFile( const limen::stl::string& file ) { std::filesystem::remove( limen::vfs::resolveBase( file ).c_str() ); }
}

// a save of the scene as it is: a pack whose manifest says what to load and when, holding the scene's records; Load Game lists it
TEST_WHEN(Save_ASaveIsAPackThatSaysWhatToLoadAndHoldsTheRecords, !limen::scene::scenes.empty(), {
	const auto& loaded = limen::scene::current().getComponent<limen::SceneBehavior::State>();
	const auto report = limen::save::write( "zz_save_test" );
	EXPECT_TRUE( report.why.empty() );
	EXPECT_EQ( report.save.file, limen::stl::string( "user://saves/zz_save_test" LIMEN_PACK_SUFFIX ) );
	if ( report.save.file.empty() ) return;
	limen::pack::Manifest manifest;
	EXPECT_TRUE( limen::pack::manifestOf( report.save.file, manifest ) );
	EXPECT_EQ( manifest.scene, loaded.name );
	EXPECT_EQ( manifest.map, loaded.map );
	EXPECT_TRUE( manifest.time > 0 );
	EXPECT_FALSE( manifest.name.empty() );
	limen::pack::Reader reader;
	EXPECT_TRUE( reader.open( report.save.file ) );
	limen::stl::vector<uint8_t> records;
	const auto* entry = reader.find( "records" );
	EXPECT_TRUE( entry && reader.read( *entry, records ) );
	limen::stl::vector<limen::record::Entry> entries;
	EXPECT_TRUE( limen::record::unarchive( records, manifest.map.empty() ? manifest.scene : manifest.scene + " " + manifest.map, entries ) );
	EXPECT_EQ( entries.size(), report.records );
	const auto saves = limen::save::list();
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
TEST_WHEN(Save_WhatIsNotASaveIsNotLoaded, limen::unit_test::writable(), {
	const auto before = limen::save::status();
	EXPECT_FALSE( limen::save::load( "zz_no_such_save" ).empty() );
	const limen::stl::string file = "user://saves/zz_not_a_save" LIMEN_PACK_SUFFIX;
	limen::pack::Manifest manifest;
	manifest.name = "not a save";
	limen::pack::Writer writer;
	writer.add( "pack.json", limen::pack::bytesOf( manifest ), limen::pack::Format::NATIVE );
	limen::io::mkdir( "user://saves/" );
	EXPECT_TRUE( writer.write( file ) );
	EXPECT_FALSE( limen::save::load( file ).empty() );
	const auto saves = limen::save::list();
	EXPECT_TRUE( std::none_of( saves.begin(), saves.end(), [&]( const pod::Save& s ) { return s.file == file; } ) );
	EXPECT_EQ( limen::save::status(), before ); // nothing waits
	removeFile( file );
})

// a save of a spawned entity: its spawned entry says what it is made from and under, and its record is under its ID; made again from that entry
// and given that record it says the same again, its queued hook included, as the player given its own record does: a save made right after a load
// holds what the load gave (`test Save`)
TEST_WHEN(Save_ASpawnAndThePlayerGivenWhatASaveKeptSayTheSameAgain, !limen::scene::scenes.empty(), {
	auto& scene = limen::scene::current();
	ext::json::Value json;
	ext::json::decode( json, limen::stl::string( R"({ "name": "zz spawned", "transform": { "position": [ 1, 2, 3 ] } })" ) );
	auto& spawned = scene.loadChild( json, false ).as<limen::Object>();
	EXPECT_TRUE( limen::description::spawn( spawned ) > 0 );
	spawned.initialize();
	spawned.getComponent<pod::Transform<>>().position = { 4, 5, 6 };
	pod::payloads::sceneLoad load;
	load.scene = "zz";
	spawned.queueHook( "test:Save.Again.%UID%", load, 20.0f );
	const auto id = limen::description::idOf( spawned );

	const auto report = limen::save::write( "zz_save_spawned" );
	EXPECT_TRUE( report.why.empty() );
	EXPECT_TRUE( report.spawned >= 1 );
	if ( report.save.file.empty() ) { spawned.queueDeletion(); return; }
	limen::pack::Reader reader;
	EXPECT_TRUE( reader.open( report.save.file ) );
	limen::stl::vector<uint8_t> list, records;
	const auto* listed = reader.find( "spawned" );
	EXPECT_TRUE( listed && reader.read( *listed, list ) );
	const auto* recorded = reader.find( "records" );
	EXPECT_TRUE( recorded && reader.read( *recorded, records ) );
	limen::stl::vector<limen::record::Entry> entries;
	const auto& loaded = scene.getComponent<limen::SceneBehavior::State>();
	EXPECT_TRUE( limen::record::unarchive( records, loaded.map.empty() ? loaded.name : loaded.name + " " + loaded.map, entries ) );
	const auto entry = std::find_if( entries.begin(), entries.end(), [&]( const limen::record::Entry& e ) { return e.id == id; } );
	EXPECT_TRUE( entry != entries.end() );
	removeFile( report.save.file );

	limen::description::Spawn first;
	EXPECT_TRUE( limen::description::spawnOf( spawned, first ) );
	EXPECT_TRUE( first.source.empty() && !first.description.empty() ); // made by code: its description's bytes
	EXPECT_EQ( first.parent, limen::description::idOf( scene ) );
	const auto record = limen::record::captureSpawned( spawned );
	spawned.queueDeletion();
	auto* again = limen::description::respawn( scene, first );
	EXPECT_TRUE( again != nullptr );
	if ( !again ) return;
	EXPECT_EQ( limen::description::idOf( *again ), id );
	EXPECT_TRUE( limen::record::apply( *again, record.bytes ) && limen::record::settle( *again, record.bytes ) );
	limen::description::Spawn second;
	EXPECT_TRUE( limen::description::spawnOf( *again, second ) );
	EXPECT_TRUE( second.id == first.id && second.parent == first.parent && second.source == first.source && second.description == first.description );
	EXPECT_TRUE( limen::record::captureSpawned( *again ).bytes == record.bytes );
	EXPECT_EQ( again->getComponent<limen::ObjectBehavior::State>().hooks.queue.size(), size_t(1) );
	again->queueDeletion();

	auto& player = scene.getPlayer();
	if ( (limen::Entity*) &player == (limen::Entity*) &scene ) return;
	auto& object = player.as<limen::Object>();
	const auto own = limen::record::captureSpawned( object );
	EXPECT_TRUE( limen::record::apply( object, own.bytes ) && limen::record::settle( object, own.bytes ) );
	EXPECT_TRUE( limen::record::captureSpawned( object ).bytes == own.bytes );
})
#endif
