// prefabs and their instances: what imports a file is an instance of it, what it says over it its delta (`test Prefab`)
#include <uf/engine/description/description.h>
#include <uf/engine/object/object.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/tests/tests.h>
#include <uf/utils/io/fmt.h>
#include <uf/utils/io/vfs.h>

#include <cstring>

namespace {
	const uf::stl::string FOLDER = "user://tmp/prefab_test/";
	uf::stl::string file( const uf::stl::string& name, const char* text ) {
		uf::vfs::mkdir( FOLDER );
		const auto filename = FOLDER + name;
		uf::vfs::write( filename, text, strlen( text ) );
		uf::description::forget( filename ); // (written within the second it may have been read in)
		return filename;
	}
	float powerOf( const uf::stl::vector<const uf::description::Description*>& layers ) { return uf::description::jsonOf( layers, "light.power" ).as<float>( -1.0f ); }
	uf::stl::vector<const uf::description::Description*> layersOf( const uf::description::Description& d ) { auto chain = d.chain(); return { chain.rbegin(), chain.rend() }; }
	uf::Object* named( uf::Object& under, const uf::stl::string& name ) {
		uf::Object* found = nullptr;
		under.process( [&]( uf::Entity* e ) { if ( !found && e->getName() == name ) found = &e->as<uf::Object>(); } );
		return found;
	}
	// a scene of the test's own, its ID its file's (the current scene's is none until it is made: the tests may start while it loads); what a file
	// places under it is known through it, and what goes from it is kept gone by it. Let go with queueDeletion
	uf::Object& stage() {
		auto& top = *new uf::Object;
		top.load( *uf::description::load( file( "stage.json", R"({ "name": "Stage" })" ) ) );
		return top;
	}
}

// what a template says reaches what imports it once it changes: an instance is made of it, not of a copy (`test Prefab`)
TEST(Prefab_ATemplatesChangeReachesItsInstances, {
	const auto bulb = file( "bulb.json", R"({ "name": "Bulb", "metadata": { "light": { "power": 5 } } })" );
	const auto lamp = file( "lamp.json", R"({ "import": "./bulb.json", "metadata": { "light": { "color": [ 1, 0, 0 ] } } })" );
	const auto* before = uf::description::load( lamp );
	EXPECT_TRUE( before != nullptr );
	if ( !before ) return;
	EXPECT_NEAR( powerOf( layersOf( *before ) ), 5.0f, 1.0e-4f );
	file( "bulb.json", R"({ "name": "Bulb", "metadata": { "light": { "power": 7 } } })" );
	const auto* after = uf::description::load( lamp );
	EXPECT_TRUE( after != nullptr );
	if ( !after ) return;
	EXPECT_NEAR( powerOf( layersOf( *after ) ), 7.0f, 1.0e-4f );
	EXPECT_EQ( after->named(), uf::stl::string( "Bulb" ) );
	(void) bulb;
})

// a prefab's own entities are made in each instance of it, what the instance says of one (`entities.<its id>`) over it, under what its `parent` says;
// each is known through the instance (scene.json#7/1) (`test Prefab`)
TEST(Prefab_ANestedDeltaReachesItsEntity, {
	file( "fixture.json", R"({ "name": "Fixture", "entities": { "1": { "name": "Bulb", "metadata": { "light": { "power": 5 } } }, "2": { "name": "Shade", "parent": 1 } } })" );
	const auto scene = file( "scene.json", R"({ "name": "Room", "entities": { "7": { "import": "./fixture.json", "entities": { "1": { "metadata": { "light": { "power": 9 } } } } }, "8": { "import": "./fixture.json" } } })" );
	const auto* room = uf::description::load( scene );
	EXPECT_TRUE( room != nullptr );
	if ( !room ) return;
	auto& stage = ::stage();
	auto& root = *new uf::Object; // (under a scene, as a scene's file is)
	stage.addChild( root );
	root.getComponent<uf::description::Origin>().fromFile = true; // (a file placed whole: its ID its file)
	root.load( *room );
	uf::Object* seven = nullptr, *eight = nullptr;
	for ( auto* child : root.getChildren() ) {
		const auto id = uf::description::idOf( *child );
		if ( id == scene + "#7" ) seven = &child->as<uf::Object>();
		if ( id == scene + "#8" ) eight = &child->as<uf::Object>();
	}
	EXPECT_TRUE( seven && eight );
	if ( seven && eight ) {
		auto* bulb = named( *seven, "Bulb" ), *plain = named( *eight, "Bulb" );
		EXPECT_TRUE( bulb && plain );
		if ( bulb && plain ) {
			EXPECT_NEAR( uf::description::jsonOf( *bulb, "light.power" ).as<float>( -1.0f ), 9.0f, 1.0e-4f );
			EXPECT_NEAR( uf::description::jsonOf( *plain, "light.power" ).as<float>( -1.0f ), 5.0f, 1.0e-4f ); // (another instance: the prefab's)
			EXPECT_EQ( uf::description::idOf( *bulb ), scene + "#7/1" );
			auto* shade = named( *bulb, "Shade" );
			EXPECT_TRUE( shade != nullptr ); // (under its parent)
			if ( shade ) EXPECT_EQ( uf::description::idOf( *shade ), scene + "#7/2" );
		}
	}
	stage.queueDeletion();
})

#include <uf/engine/record/entity.h>
// one of a file's entities the game takes out is kept gone by its scene, by its ID: what a save says of it (`test Prefab`)
TEST(Record_APlacedEntityTheGameTookOutIsKeptGone, {
	const auto room = file( "gone.json", R"({ "name": "Room", "entities": { "1": { "name": "One" }, "2": { "name": "Two" } } })" );
	const auto* d = uf::description::load( room );
	EXPECT_TRUE( d != nullptr );
	if ( !d ) return;
	auto& scene = ::stage();
	auto& root = *new uf::Object;
	scene.addChild( root );
	root.getComponent<uf::description::Origin>().fromFile = true;
	root.load( *d );
	auto* one = named( root, "One" );
	EXPECT_TRUE( one != nullptr );
	if ( one ) {
		const auto id = uf::description::idOf( *one );
		EXPECT_EQ( id, room + "#1" );
		one->queueDeletion();
		EXPECT_TRUE( uf::record::goneOf( scene ).count( id ) > 0 );
	}
	scene.queueDeletion(); // (its own record of what is gone with it)
})

// a description file's bytes (what the Dreamcast reads in place of its JSON) are the description its JSON is, and are not read once its JSON has
// changed since they were made (`test Prefab`)
TEST(Description_ANativeFileIsItsJsonUntilItChanges, {
	const auto bulb = file( "native_bulb.json", R"({ "name": "Bulb", "metadata": { "light": { "power": 5 } } })" );
	const auto lamp = file( "native_lamp.json", R"({ "import": "./native_bulb.json", "name": "Lamp", "metadata": { "light": { "color": [ 1, 0, 0 ] } }, "entities": { "1": { "name": "Shade" } } })" );
	EXPECT_FALSE( uf::description::nativeOf( lamp ).empty() );
	EXPECT_TRUE( uf::description::convert( bulb ) && uf::description::convert( lamp ) );
	uf::description::Description read;
	EXPECT_TRUE( uf::description::readNative( lamp, read ) );
	const auto* json = uf::description::load( lamp );
	EXPECT_TRUE( json != nullptr );
	if ( json ) EXPECT_TRUE( uf::description::toStream( read ) == uf::description::toStream( *json ) );
	EXPECT_EQ( read.source, lamp );
	EXPECT_NEAR( powerOf( layersOf( read ) ), 5.0f, 1.0e-4f ); // (its import read again)
	file( "native_lamp.json", R"({ "import": "./native_bulb.json", "name": "Lamp", "metadata": { "light": { "power": 8 } } })" );
	uf::description::Description stale;
	EXPECT_FALSE( uf::description::readNative( lamp, stale ) );
})
