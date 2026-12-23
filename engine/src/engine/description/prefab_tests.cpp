// prefabs and their instances: a file that imports another is an instance of it, what it adds is its delta (`test Prefab`)
#include <limen/engine/description/description.h>
#include <limen/engine/object/object.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/tests/tests.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/io/vfs.h>

#include <cstring>

namespace {
	const limen::stl::string FOLDER = "user://tmp/prefab_test/";
	limen::stl::string writeFile( const limen::stl::string& name, const char* text ) {
		limen::vfs::mkdir( FOLDER );
		const auto filename = FOLDER + name;
		limen::vfs::write( filename, text, strlen( text ) );
		limen::description::forget( filename ); // may have been read within the same second
		return filename;
	}
	float powerOf( const limen::stl::vector<const limen::description::Description*>& layers ) { return limen::description::jsonOf( layers, "light.power" ).as<float>( -1.0f ); }
	limen::stl::vector<const limen::description::Description*> layersOf( const limen::description::Description& d ) { auto chain = d.chain(); return { chain.rbegin(), chain.rend() }; }
	limen::Object* findNamed( limen::Object& under, const limen::stl::string& name ) {
		limen::Object* found = nullptr;
		under.process( [&]( limen::Entity* e ) { if ( !found && e->name() == name ) found = &e->as<limen::Object>(); } );
		return found;
	}
	// the test's own scene with its file as its ID; the current scene may still be loading as tests start. Free with queueDeletion
	limen::Object& stage() {
		auto& top = *new limen::Object;
		top.load( *limen::description::load( writeFile( "stage.json", R"({ "name": "Stage" })" ) ) );
		return top;
	}
}

// a template's change reaches what imports it: instances refer to it, not to a copy (`test Prefab`)
TEST_WHEN(Prefab_ATemplatesChangeReachesItsInstances, limen::unit_test::writable(), {
	const auto bulb = writeFile( "bulb.json", R"({ "name": "Bulb", "metadata": { "light": { "power": 5 } } })" );
	const auto lamp = writeFile( "lamp.json", R"({ "import": "./bulb.json", "metadata": { "light": { "color": [ 1, 0, 0 ] } } })" );
	const auto* before = limen::description::load( lamp );
	EXPECT_TRUE( before != nullptr );
	if ( !before ) return;
	EXPECT_NEAR( powerOf( layersOf( *before ) ), 5.0f, 1.0e-4f );
	writeFile( "bulb.json", R"({ "name": "Bulb", "metadata": { "light": { "power": 7 } } })" );
	const auto* after = limen::description::load( lamp );
	EXPECT_TRUE( after != nullptr );
	if ( !after ) return;
	EXPECT_NEAR( powerOf( layersOf( *after ) ), 7.0f, 1.0e-4f );
	EXPECT_EQ( after->named(), limen::stl::string( "Bulb" ) );
	(void) bulb;
})

// a prefab's entities are made in each instance, the instance's `entities.<id>` over each, under its `parent`; each is known through the instance
// (scene.json#7/1) (`test Prefab`)
// a prefab a builder names (an importer's `/light.json`) is the description a file's import of it is, by one resolved name, so a graph's JSON written with
// it reads back the same
TEST(Prefab_ABuildersPrefabIsTheFilesImportByOneName, {
	limen::description::Builder built;
	built.prefab( "/light.json" );
	const auto made = built.build();
	const auto* file = limen::description::load( limen::io::resolveURI( "/light.json" ) );
	EXPECT_TRUE( file != nullptr && made.prefabs.size() == 1 && made.prefabs.front() == file );
	if ( !made.prefabs.empty() && made.prefabs.front() ) EXPECT_EQ( made.prefabs.front()->source, limen::io::resolveURI( "/light.json" ) );
})

TEST_WHEN(Prefab_ANestedDeltaReachesItsEntity, limen::unit_test::writable(), {
	writeFile( "fixture.json", R"({ "name": "Fixture", "entities": { "1": { "name": "Bulb", "metadata": { "light": { "power": 5 } } }, "2": { "name": "Shade", "parent": 1 } } })" );
	const auto scene = writeFile( "scene.json", R"({ "name": "Room", "entities": { "7": { "import": "./fixture.json", "entities": { "1": { "metadata": { "light": { "power": 9 } } } } }, "8": { "import": "./fixture.json" } } })" );
	const auto* room = limen::description::load( scene );
	EXPECT_TRUE( room != nullptr );
	if ( !room ) return;
	auto& stage = ::stage();
	auto& root = *new limen::Object; // under a scene, as a scene's file is
	stage.addChild( root );
	root.getComponent<limen::description::Origin>().fromFile = true; // a whole file: its ID is its file
	root.load( *room );
	limen::Object* seven = nullptr, *eight = nullptr;
	for ( auto* child : root.getChildren() ) {
		const auto id = limen::description::idOf( *child );
		if ( id == scene + "#7" ) seven = &child->as<limen::Object>();
		if ( id == scene + "#8" ) eight = &child->as<limen::Object>();
	}
	EXPECT_TRUE( seven && eight );
	if ( seven && eight ) {
		auto* bulb = findNamed( *seven, "Bulb" ), *plain = findNamed( *eight, "Bulb" );
		EXPECT_TRUE( bulb && plain );
		if ( bulb && plain ) {
			EXPECT_NEAR( limen::description::jsonOf( *bulb, "light.power" ).as<float>( -1.0f ), 9.0f, 1.0e-4f );
			EXPECT_NEAR( limen::description::jsonOf( *plain, "light.power" ).as<float>( -1.0f ), 5.0f, 1.0e-4f ); // the other instance keeps the prefab's
			EXPECT_EQ( limen::description::idOf( *bulb ), scene + "#7/1" );
			auto* shade = findNamed( *bulb, "Shade" );
			EXPECT_TRUE( shade != nullptr ); // under its parent
			if ( shade ) EXPECT_EQ( limen::description::idOf( *shade ), scene + "#7/2" );
		}
	}
	stage.queueDeletion();
})

#include <limen/engine/record/entity.h>
// a file's entity removed by the game is recorded gone by its scene, by ID, for saves (`test Prefab`)
TEST_WHEN(Record_APlacedEntityRemovedByTheGameIsRecordedGone, limen::unit_test::writable(), {
	const auto room = writeFile( "gone.json", R"({ "name": "Room", "entities": { "1": { "name": "One" }, "2": { "name": "Two" } } })" );
	const auto* d = limen::description::load( room );
	EXPECT_TRUE( d != nullptr );
	if ( !d ) return;
	auto& scene = ::stage();
	auto& root = *new limen::Object;
	scene.addChild( root );
	root.getComponent<limen::description::Origin>().fromFile = true;
	root.load( *d );
	auto* one = findNamed( root, "One" );
	EXPECT_TRUE( one != nullptr );
	if ( one ) {
		const auto id = limen::description::idOf( *one );
		EXPECT_EQ( id, room + "#1" );
		one->queueDeletion();
		EXPECT_TRUE( limen::record::goneOf( scene ).count( id ) > 0 );
	}
	scene.queueDeletion(); // its gone set goes with it
})

// a description file's bytes, what the Dreamcast reads instead of its JSON, are the same description, and are refused once the JSON changes (`test Prefab`)
TEST_WHEN(Description_ANativeFileIsItsJsonUntilItChanges, limen::unit_test::writable(), {
	const auto bulb = writeFile( "native_bulb.json", R"({ "name": "Bulb", "metadata": { "light": { "power": 5 } } })" );
	const auto lamp = writeFile( "native_lamp.json", R"({ "import": "./native_bulb.json", "name": "Lamp", "metadata": { "light": { "color": [ 1, 0, 0 ] } }, "entities": { "1": { "name": "Shade" } } })" );
	EXPECT_FALSE( limen::description::nativeOf( lamp ).empty() );
	EXPECT_TRUE( limen::description::convert( bulb ) && limen::description::convert( lamp ) );
	limen::description::Description read;
	EXPECT_TRUE( limen::description::readNative( lamp, read ) );
	const auto* json = limen::description::load( lamp );
	EXPECT_TRUE( json != nullptr );
	if ( json ) EXPECT_TRUE( limen::description::toStream( read ) == limen::description::toStream( *json ) );
	EXPECT_EQ( read.source, lamp );
	EXPECT_NEAR( powerOf( layersOf( read ) ), 5.0f, 1.0e-4f ); // its import is read too
	writeFile( "native_lamp.json", R"({ "import": "./native_bulb.json", "name": "Lamp", "metadata": { "light": { "power": 8 } } })" );
	limen::description::Description stale;
	EXPECT_FALSE( limen::description::readNative( lamp, stale ) );
})
