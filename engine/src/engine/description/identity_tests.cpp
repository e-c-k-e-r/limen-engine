// persistent IDs of placed entities, the same whatever form they are read from (`test Identity`)
#include <uf/engine/description/description.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/object/object.h>
#include <uf/engine/record/archive.h>
#include <uf/utils/tests/tests.h>
#include <uf/utils/io/fmt.h>

#include <memory>

namespace {
	ext::json::Value parse( const char* text ) { ext::json::Value v; ext::json::decode( v, uf::stl::string( text ) ); return v; }
	// a model's nodes from an importer's metadata, each, described as a load describes them
	void describeNodes( uf::graph::ImportContext& import, std::initializer_list<const char*> nodeKeys ) {
		for ( const char* metadata : nodeKeys ) {
			const int32_t index = (int32_t) import.model->nodes.size();
			uf::graph::builderOf( import, uf::graph::ownModel( import ).nodes.emplace_back() ).name( FMT_FORMAT( "node{}", index ) );
			ext::json::Value keys;
			ext::json::decode( keys, uf::stl::string( metadata ) );
			uf::graph::describeKeys( import, index, keys );
		}
		uf::graph::describe( import );
	}
	// an entity under another as an instance's node, as its spawn makes it
	uf::Object& nodeEntity( uf::Object& parent, uf::Object& root, int32_t index ) {
		auto* entity = new uf::Object;
		parent.addChild( *entity );
		uf::graph::setEntity( root, index, entity );
		entity->getComponent<uf::description::Origin>().description = uf::graph::modelOf( root ).nodes[index].description.get();
		return *entity;
	}
	void deleteChildren( uf::Object& root ) {
		for ( auto* child : uf::Entity::container_t( root.getChildren() ) ) { deleteChildren( child->as<uf::Object>() ); root.removeChild( *child ); delete (uf::Object*) child; }
	}
}

// a node's ID is its importer's (an I/O id such as a hammerid or Dark object id; a glTF extras id; l/s for a Source entity's or static prop's place),
// else n<index>; a node repeating an earlier node's ID gets none, and its model keeps no `id` key for it (`test Identity`)
TEST(Identity_ANodesIdIsItsImportersElseItsPlaceAndADuplicateHasNone, {
	uf::graph::ImportContext import;
	uf::graph::ownModel( import ).uri = "ids";
	describeNodes( import, { R"({ "io": { "id": 1234 } })", R"({ "id": "l7" })", R"({ "id": "s3" })", R"({})", R"({ "io": { "id": 1234 } })", R"({ "id": 99 })" } );
	const auto& model = *import.model;
	EXPECT_EQ( uf::graph::idOf( model, 0 ), uf::stl::string( "1234" ) );
	EXPECT_EQ( uf::graph::idOf( model, 1 ), uf::stl::string( "l7" ) );
	EXPECT_EQ( uf::graph::idOf( model, 2 ), uf::stl::string( "s3" ) );
	EXPECT_EQ( uf::graph::idOf( model, 3 ), uf::stl::string( "n3" ) );
	EXPECT_EQ( uf::graph::idOf( model, 4 ), uf::stl::string( "" ) ); // 1234 again
	EXPECT_EQ( uf::graph::idOf( model, 5 ), uf::stl::string( "99" ) );
	EXPECT_EQ( uf::graph::nodeOf( model, "s3" ), 2 );
	EXPECT_EQ( uf::graph::nodeOf( model, "n4" ), -1 );
	EXPECT_FALSE( uf::description::toJson( *model.nodes[1].description )["metadata"].contains( "id" ) );
})

// a node's ID is under its root's ID, not its graph's file nor its export's name: a whole file's, or one of a file's entities' when that places it; a
// whole file is its own ID; a scripted entity has none (`test Identity`)
TEST(Identity_TheFileIsWhatPlacesIt, {
	auto file = std::make_shared<const uf::description::Description>( uf::description::fromJson( parse( R"({ "entities": { "7": { "name": "Seven" } } })" ), "test://ids/scene.json" ) );
	EXPECT_EQ( file->entities.size(), (size_t) 1 );
	if ( file->entities.size() != 1 ) return;
	uf::Object scene;
	{
		auto& origin = scene.getComponent<uf::description::Origin>();
		origin.description = file.get();
	}
	EXPECT_EQ( uf::description::idOf( scene ), uf::stl::string( "test://ids/scene.json" ) );

	// the scene roots the world's instance
	uf::graph::ImportContext world;
	uf::graph::ownModel( world ).uri = "test://ids/world/graph.json";
	describeNodes( world, { R"({ "io": { "id": 1234 } })" } );
	auto& instance = scene.getComponent<uf::graph::Instance>();
	instance.model = world.model;
	instance.uri = "test://ids/world.bsp";
	auto& door = nodeEntity( scene, scene, 0 );
	EXPECT_EQ( uf::description::idOf( door ), uf::stl::string( "test://ids/scene.json#1234" ) );
	EXPECT_EQ( uf::description::idOf( scene, 0 ), uf::stl::string( "test://ids/scene.json#1234" ) ); // also while away

	auto* seven = new uf::Object;
	scene.addChild( *seven );
	{
		auto& origin = seven->getComponent<uf::description::Origin>();
		origin.description = &file->entities[0];
		origin.fromFile = true;
	}
	EXPECT_EQ( uf::description::idOf( *seven ), uf::stl::string( "test://ids/scene.json#7" ) );
	// one of the file's entities loading a model roots that instance
	uf::graph::ImportContext again;
	describeNodes( again, { R"({ "io": { "id": 1234 } })" } );
	auto& innerInstance = seven->getComponent<uf::graph::Instance>();
	innerInstance.model = again.model;
	innerInstance.uri = "test://ids/world.bsp";
	auto& inner = nodeEntity( *seven, *seven, 0 );
	const auto id = uf::description::idOf( inner );
	EXPECT_EQ( id, uf::stl::string( "test://ids/scene.json#7/1234" ) );
	const auto [ scope, key ] = uf::description::split( id );
	EXPECT_EQ( scope, uf::stl::string( "test://ids/scene.json#7" ) );
	EXPECT_EQ( key, uf::stl::string( "1234" ) );
	EXPECT_EQ( uf::description::join( scope, key ), id );
	EXPECT_EQ( uf::description::split( "test://ids/world.bsp#1234" ).first, uf::stl::string( "test://ids/world.bsp" ) );

	auto* scripted = new uf::Object;
	scene.addChild( *scripted );
	{
		auto& origin = scripted->getComponent<uf::description::Origin>();
		origin.description = file.get(); // a file, but not placed by its parent
	}
	EXPECT_EQ( uf::description::idOf( *scripted ), uf::stl::string( "" ) );
	deleteChildren( scene );
})

// a file two nodes list is an entity under each, identified by the node it is under, still as a file (its edits are saved into it); a file its scene
// lists is identified by the file alone (`test Identity`)
TEST(Identity_AFileTwoNodesListIsIdentifiedByTheNodeItIsUnder, {
	auto file = std::make_shared<const uf::description::Description>( uf::description::fromJson( parse( R"({})" ), "test://ids/scene.json" ) );
	auto lamp = std::make_shared<const uf::description::Description>( uf::description::fromJson( parse( R"({ "name": "lamp" })" ), "test://ids/lamp.json" ) );
	uf::Object scene;
	scene.getComponent<uf::description::Origin>().description = file.get();
	uf::graph::ImportContext world;
	uf::graph::ownModel( world ).uri = "test://ids/world/graph.json";
	describeNodes( world, { R"({ "io": { "id": 1 } })", R"({ "io": { "id": 2 } })" } );
	auto& instance = scene.getComponent<uf::graph::Instance>();
	instance.model = world.model;
	instance.uri = "test://ids/world.bsp";
	const auto listed = [&]( uf::Object& parent ) -> uf::Object& {
		auto* child = new uf::Object;
		parent.addChild( *child );
		auto& origin = child->getComponent<uf::description::Origin>();
		origin.description = lamp.get();
		origin.fromFile = true;
		return *child;
	};
	auto& one = listed( nodeEntity( scene, scene, 0 ) );
	auto& two = listed( nodeEntity( scene, scene, 1 ) );
	auto& placed = listed( scene );
	const auto a = uf::description::idOf( one ), b = uf::description::idOf( two );
	EXPECT_FALSE( a.empty() || b.empty() );
	EXPECT_TRUE( a != b );
	EXPECT_TRUE( a.starts_with( "test://ids/lamp.json" ) && a.find( '#' ) == uf::stl::string::npos );
	EXPECT_EQ( uf::description::idOf( placed ), uf::stl::string( "test://ids/lamp.json" ) );
	deleteChildren( scene );
})

// a record goes back to its node by ID wherever the node sits in a re-exported graph (`test Identity`)
TEST(Identity_ARecordFollowsAReorderedNode, {
	uf::graph::ImportContext before;
	describeNodes( before, { R"({ "io": { "id": 5 } })", R"({ "io": { "id": 6 } })" } );
	uf::record::Entry entry;
	entry.id = uf::graph::idOf( *before.model, 1 );
	entry.name = uf::graph::nameOf( *before.model, 1 );
	entry.bytes = { 1, 2, 3 };
	const auto data = uf::record::archive( "test://ids/world.bsp", { entry } );
	uf::graph::ImportContext after;
	describeNodes( after, { R"({ "io": { "id": 7 } })", R"({ "io": { "id": 6 } })", R"({ "io": { "id": 5 } })" } );
	uf::stl::vector<uf::record::Entry> read;
	uf::stl::string why;
	EXPECT_TRUE( uf::record::unarchive( data, "test://ids/world.bsp", read, &why ) );
	EXPECT_EQ( read.size(), (size_t) 1 );
	if ( read.size() == 1 ) {
		EXPECT_EQ( uf::graph::nodeOf( *after.model, read[0].id ), 1 );
		EXPECT_TRUE( read[0].bytes == entry.bytes );
	}
})

// a spawn's ID is r<n> under its scene's, the scene counting them, one a load gives raising the count; what is under it is under its ID; what an
// entity's making makes and a transient one are not spawns, and no file gives an entity a spawn's ID (`test Identity`)
TEST(Identity_ASpawnHasARuntimeIdOfItsOwnUnderItsScene, {
	uf::description::Description sceneFile;
	sceneFile.source = "zz/spawns/scene.json";
	uf::Object scene;
	scene.getComponent<uf::description::Origin>().description = &sceneFile;
	const auto made = []( uf::Object& parent, const char* json ) -> uf::Object& {
		auto* entity = new uf::Object;
		parent.addChild( *entity );
		auto& origin = entity->getComponent<uf::description::Origin>();
		origin.own.emplace_back( std::make_shared<const uf::description::Description>( uf::description::fromJson( parse( json ) ) ) );
		origin.description = origin.own.back().get();
		return *entity;
	};
	auto& first = made( scene, R"({ "name": "first", "entities": { "5": { "name": "part" } } })" );
	EXPECT_EQ( uf::description::spawn( first ), 1u );
	EXPECT_EQ( uf::description::idOf( first ), uf::stl::string( "zz/spawns/scene.json#r1" ) );
	EXPECT_TRUE( uf::description::spawned( first ) );
	auto& given = made( scene, R"({ "name": "given" })" );
	EXPECT_EQ( uf::description::spawn( given, 7 ), 7u );
	auto& next = made( scene, R"({ "name": "next" })" );
	EXPECT_EQ( uf::description::spawn( next ), 8u );
	EXPECT_EQ( scene.getComponent<uf::description::Spawns>().highest, 8u );
	// its file's entity, under its ID
	auto* part = new uf::Object;
	first.addChild( *part );
	auto& partOrigin = part->getComponent<uf::description::Origin>();
	partOrigin.description = &uf::description::originOf( first )->description->entities.front();
	partOrigin.fromFile = true;
	EXPECT_EQ( uf::description::idOf( *part ), uf::stl::string( "zz/spawns/scene.json#r1/5" ) );
	EXPECT_EQ( uf::description::spawn( *part ), 0u ); // its file's
	// made in its maker's making: the maker's, made again with it
	{
		uf::description::Making making;
		auto& own = made( first, R"({ "name": "own" })" );
		EXPECT_EQ( uf::description::spawn( own ), 0u );
		EXPECT_TRUE( uf::description::idOf( own ).empty() );
		EXPECT_TRUE( uf::description::spawned( own ) ); // under a spawn
	}
	// a passing effect, and its flag as a file says it
	auto& effect = made( scene, R"({ "name": "spark", "transient": true })" );
	EXPECT_EQ( uf::description::spawn( effect ), 0u );
	EXPECT_TRUE( uf::description::idOf( effect ).empty() );
	const auto& flagged = *uf::description::originOf( effect )->description;
	EXPECT_TRUE( flagged.transient() );
	EXPECT_TRUE( uf::description::toJson( flagged )["transient"].as<bool>( false ) );
	EXPECT_TRUE( uf::description::fromStream( uf::description::toStream( flagged ) ).transient() );
	// a spawn's ID is never a file's
	EXPECT_EQ( uf::description::Id::of( uf::stl::string( "r12" ) ).text(), uf::stl::string( "r12" ) );
	EXPECT_FALSE( uf::description::Id::of( ext::json::Value( "r12" ) ).valid() );
	uf::description::Report report;
	const auto file = uf::description::fromJson( parse( R"({ "entities": { "r5": { "name": "not one" }, "6": { "name": "six" } } })" ), "zz/spawns/file.json", "", &report );
	EXPECT_EQ( file.entities.size(), size_t(1) );
	EXPECT_FALSE( report.messages.empty() );
	deleteChildren( scene );
})
