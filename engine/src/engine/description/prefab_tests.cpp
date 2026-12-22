// prefabs and their instances: a file that imports another is an instance of it, what it adds is its delta (`test Prefab`)
#include <uf/engine/description/description.h>
#include <uf/engine/object/object.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/tests/tests.h>
#include <uf/utils/io/fmt.h>
#include <uf/utils/io/vfs.h>

#include <cstring>

namespace {
	const uf::stl::string FOLDER = "user://tmp/prefab_test/";
	uf::stl::string writeFile( const uf::stl::string& name, const char* text ) {
		uf::vfs::mkdir( FOLDER );
		const auto filename = FOLDER + name;
		uf::vfs::write( filename, text, strlen( text ) );
		uf::description::forget( filename ); // may have been read within the same second
		return filename;
	}
	float powerOf( const uf::stl::vector<const uf::description::Description*>& layers ) { return uf::description::jsonOf( layers, "light.power" ).as<float>( -1.0f ); }
	uf::stl::vector<const uf::description::Description*> layersOf( const uf::description::Description& d ) { auto chain = d.chain(); return { chain.rbegin(), chain.rend() }; }
	uf::Object* findNamed( uf::Object& under, const uf::stl::string& name ) {
		uf::Object* found = nullptr;
		under.process( [&]( uf::Entity* e ) { if ( !found && e->getName() == name ) found = &e->as<uf::Object>(); } );
		return found;
	}
	// the test's own scene with its file as its ID; the current scene may still be loading as tests start. Free with queueDeletion
	uf::Object& stage() {
		auto& top = *new uf::Object;
		top.load( *uf::description::load( writeFile( "stage.json", R"({ "name": "Stage" })" ) ) );
		return top;
	}
}

// a template's change reaches what imports it: instances refer to it, not to a copy (`test Prefab`)
TEST(Prefab_ATemplatesChangeReachesItsInstances, {
	const auto bulb = writeFile( "bulb.json", R"({ "name": "Bulb", "metadata": { "light": { "power": 5 } } })" );
	const auto lamp = writeFile( "lamp.json", R"({ "import": "./bulb.json", "metadata": { "light": { "color": [ 1, 0, 0 ] } } })" );
	const auto* before = uf::description::load( lamp );
	EXPECT_TRUE( before != nullptr );
	if ( !before ) return;
	EXPECT_NEAR( powerOf( layersOf( *before ) ), 5.0f, 1.0e-4f );
	writeFile( "bulb.json", R"({ "name": "Bulb", "metadata": { "light": { "power": 7 } } })" );
	const auto* after = uf::description::load( lamp );
	EXPECT_TRUE( after != nullptr );
	if ( !after ) return;
	EXPECT_NEAR( powerOf( layersOf( *after ) ), 7.0f, 1.0e-4f );
	EXPECT_EQ( after->named(), uf::stl::string( "Bulb" ) );
	(void) bulb;
})

// a prefab's entities are made in each instance, the instance's `entities.<id>` over each, under its `parent`; each is known through the instance
// (scene.json#7/1) (`test Prefab`)
// a prefab a builder names (an importer's `/light.json`) is the description a file's import of it is, by one resolved name, so a graph's JSON written with
// it reads back the same
TEST(Prefab_ABuildersPrefabIsTheFilesImportByOneName, {
	uf::description::Builder built;
	built.prefab( "/light.json" );
	const auto made = built.build();
	const auto* file = uf::description::load( uf::io::resolveURI( "/light.json" ) );
	EXPECT_TRUE( file != nullptr && made.prefabs.size() == 1 && made.prefabs.front() == file );
	if ( !made.prefabs.empty() && made.prefabs.front() ) EXPECT_EQ( made.prefabs.front()->source, uf::io::resolveURI( "/light.json" ) );
})

TEST(Prefab_ANestedDeltaReachesItsEntity, {
	writeFile( "fixture.json", R"({ "name": "Fixture", "entities": { "1": { "name": "Bulb", "metadata": { "light": { "power": 5 } } }, "2": { "name": "Shade", "parent": 1 } } })" );
	const auto scene = writeFile( "scene.json", R"({ "name": "Room", "entities": { "7": { "import": "./fixture.json", "entities": { "1": { "metadata": { "light": { "power": 9 } } } } }, "8": { "import": "./fixture.json" } } })" );
	const auto* room = uf::description::load( scene );
	EXPECT_TRUE( room != nullptr );
	if ( !room ) return;
	auto& stage = ::stage();
	auto& root = *new uf::Object; // under a scene, as a scene's file is
	stage.addChild( root );
	root.getComponent<uf::description::Origin>().fromFile = true; // a whole file: its ID is its file
	root.load( *room );
	uf::Object* seven = nullptr, *eight = nullptr;
	for ( auto* child : root.getChildren() ) {
		const auto id = uf::description::idOf( *child );
		if ( id == scene + "#7" ) seven = &child->as<uf::Object>();
		if ( id == scene + "#8" ) eight = &child->as<uf::Object>();
	}
	EXPECT_TRUE( seven && eight );
	if ( seven && eight ) {
		auto* bulb = findNamed( *seven, "Bulb" ), *plain = findNamed( *eight, "Bulb" );
		EXPECT_TRUE( bulb && plain );
		if ( bulb && plain ) {
			EXPECT_NEAR( uf::description::jsonOf( *bulb, "light.power" ).as<float>( -1.0f ), 9.0f, 1.0e-4f );
			EXPECT_NEAR( uf::description::jsonOf( *plain, "light.power" ).as<float>( -1.0f ), 5.0f, 1.0e-4f ); // the other instance keeps the prefab's
			EXPECT_EQ( uf::description::idOf( *bulb ), scene + "#7/1" );
			auto* shade = findNamed( *bulb, "Shade" );
			EXPECT_TRUE( shade != nullptr ); // under its parent
			if ( shade ) EXPECT_EQ( uf::description::idOf( *shade ), scene + "#7/2" );
		}
	}
	stage.queueDeletion();
})

#include <uf/engine/record/entity.h>
// a file's entity removed by the game is recorded gone by its scene, by ID, for saves (`test Prefab`)
TEST(Record_APlacedEntityRemovedByTheGameIsRecordedGone, {
	const auto room = writeFile( "gone.json", R"({ "name": "Room", "entities": { "1": { "name": "One" }, "2": { "name": "Two" } } })" );
	const auto* d = uf::description::load( room );
	EXPECT_TRUE( d != nullptr );
	if ( !d ) return;
	auto& scene = ::stage();
	auto& root = *new uf::Object;
	scene.addChild( root );
	root.getComponent<uf::description::Origin>().fromFile = true;
	root.load( *d );
	auto* one = findNamed( root, "One" );
	EXPECT_TRUE( one != nullptr );
	if ( one ) {
		const auto id = uf::description::idOf( *one );
		EXPECT_EQ( id, room + "#1" );
		one->queueDeletion();
		EXPECT_TRUE( uf::record::goneOf( scene ).count( id ) > 0 );
	}
	scene.queueDeletion(); // its gone set goes with it
})

// a description file's bytes, what the Dreamcast reads instead of its JSON, are the same description, and are refused once the JSON changes (`test Prefab`)
TEST(Description_ANativeFileIsItsJsonUntilItChanges, {
	const auto bulb = writeFile( "native_bulb.json", R"({ "name": "Bulb", "metadata": { "light": { "power": 5 } } })" );
	const auto lamp = writeFile( "native_lamp.json", R"({ "import": "./native_bulb.json", "name": "Lamp", "metadata": { "light": { "color": [ 1, 0, 0 ] } }, "entities": { "1": { "name": "Shade" } } })" );
	EXPECT_FALSE( uf::description::nativeOf( lamp ).empty() );
	EXPECT_TRUE( uf::description::convert( bulb ) && uf::description::convert( lamp ) );
	uf::description::Description read;
	EXPECT_TRUE( uf::description::readNative( lamp, read ) );
	const auto* json = uf::description::load( lamp );
	EXPECT_TRUE( json != nullptr );
	if ( json ) EXPECT_TRUE( uf::description::toStream( read ) == uf::description::toStream( *json ) );
	EXPECT_EQ( read.source, lamp );
	EXPECT_NEAR( powerOf( layersOf( read ) ), 5.0f, 1.0e-4f ); // its import is read too
	writeFile( "native_lamp.json", R"({ "import": "./native_bulb.json", "name": "Lamp", "metadata": { "light": { "power": 8 } } })" );
	uf::description::Description stale;
	EXPECT_FALSE( uf::description::readNative( lamp, stale ) );
})
