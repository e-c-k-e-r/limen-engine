// what a placed entity is known by whatever form it is read from, and what follows it by that (`test Identity`)
#include <uf/engine/description/description.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/object/object.h>
#include <uf/engine/record/archive.h>
#include <uf/utils/tests/tests.h>
#include <uf/utils/io/fmt.h>

#include <memory>

namespace {
	ext::json::Value parsed( const char* text ) { ext::json::Value v; ext::json::decode( v, uf::stl::string( text ) ); return v; }
	// a graph's nodes as an importer says them (each its metadata), described as its load describes them
	void described( pod::Graph& graph, std::initializer_list<const char*> said ) {
		for ( const char* metadata : said ) {
			auto& node = graph.nodes.emplace_back();
			node.index = (int32_t) graph.nodes.size() - 1;
			node.name = FMT_FORMAT( "node{}", node.index );
			ext::json::Value keys;
			ext::json::decode( keys, uf::stl::string( metadata ) );
			uf::graph::describeKeys( graph, node.index, keys );
		}
		uf::graph::describe( graph );
	}
	// an entity under another, as a graph's node's
	uf::Object& nodeEntity( uf::Object& parent, pod::Graph& graph, int32_t index ) {
		auto* entity = new uf::Object;
		parent.addChild( *entity );
		graph.nodes[index].entity = entity;
		entity->getComponent<uf::description::Origin>().description = graph.nodes[index].description.get(); // (as its spawn makes it)
		return *entity;
	}
	void letGo( uf::Object& root ) {
		root.process( []( uf::Entity* entity ) { if ( entity->hasComponent<pod::Graph>() ) { auto& graph = entity->getComponent<pod::Graph>(); for ( auto& node : graph.nodes ) node.entity = NULL; graph.root.entity = NULL; } } );
		for ( auto* child : uf::Entity::container_t( root.getChildren() ) ) { letGo( child->as<uf::Object>() ); root.removeChild( *child ); delete (uf::Object*) child; }
	}
}

// a node's ID is what its importer said (its I/O's: a hammerid, a Dark object's; its own: a glTF node's extras, l/s a Source entity's or static prop's
// place), else its place (n<index>); a node that says one another said first has none, and its graph keeps no `id` of it (`test Identity`)
TEST(Identity_ANodesIdIsItsImportersElseItsPlaceAndADuplicateHasNone, {
	pod::Graph graph;
	graph.name = "ids";
	described( graph, { R"({ "io": { "id": 1234 } })", R"({ "id": "l7" })", R"({ "id": "s3" })", R"({})", R"({ "io": { "id": 1234 } })", R"({ "id": 99 })" } );
	EXPECT_EQ( uf::graph::idOf( graph, 0 ), uf::stl::string( "1234" ) );
	EXPECT_EQ( uf::graph::idOf( graph, 1 ), uf::stl::string( "l7" ) );
	EXPECT_EQ( uf::graph::idOf( graph, 2 ), uf::stl::string( "s3" ) );
	EXPECT_EQ( uf::graph::idOf( graph, 3 ), uf::stl::string( "n3" ) );
	EXPECT_EQ( uf::graph::idOf( graph, 4 ), uf::stl::string( "" ) ); // (1234 again)
	EXPECT_EQ( uf::graph::idOf( graph, 5 ), uf::stl::string( "99" ) );
	EXPECT_EQ( uf::graph::nodeOf( graph, "s3" ), 2 );
	EXPECT_EQ( uf::graph::nodeOf( graph, "n4" ), -1 );
	EXPECT_FALSE( uf::description::toJson( *graph.nodes[1].description )["metadata"].contains( "id" ) );
})

// a node's ID is in the URI its graph is placed by (not its export's name); placed again by one of its file's entities, through that one; a file whole
// is its own ID; what a script made has none (`test Identity`)
TEST(Identity_TheFileIsWhatPlacesIt, {
	auto file = std::make_shared<const uf::description::Description>( uf::description::fromJson( parsed( R"({ "entities": { "7": { "name": "Seven" } } })" ), "test://ids/scene.json" ) );
	EXPECT_EQ( file->entities.size(), (size_t) 1 );
	if ( file->entities.size() != 1 ) return;
	uf::Object scene;
	{
		auto& made = scene.getComponent<uf::description::Origin>();
		made.description = file.get();
	}
	EXPECT_EQ( uf::description::idOf( scene ), uf::stl::string( "test://ids/scene.json" ) );

	auto& world = scene.getComponent<pod::Graph>();
	world.name = "test://ids/world/graph.json";
	world.settings.placedUri = "test://ids/world.bsp";
	world.root.entity = &scene;
	described( world, { R"({ "io": { "id": 1234 } })" } );
	auto& door = nodeEntity( scene, world, 0 );
	EXPECT_EQ( uf::description::idOf( door ), uf::stl::string( "test://ids/world.bsp#1234" ) );
	EXPECT_EQ( uf::description::idOf( world, 0 ), uf::stl::string( "test://ids/world.bsp#1234" ) ); // (away too)

	auto* seven = new uf::Object;
	scene.addChild( *seven );
	{
		auto& made = seven->getComponent<uf::description::Origin>();
		made.description = &file->entities[0];
		made.fromFile = true;
	}
	EXPECT_EQ( uf::description::idOf( *seven ), uf::stl::string( "test://ids/scene.json#7" ) );
	auto& again = seven->getComponent<pod::Graph>();
	again.settings.placedUri = "test://ids/world.bsp";
	again.root.entity = seven;
	described( again, { R"({ "io": { "id": 1234 } })" } );
	auto& inner = nodeEntity( *seven, again, 0 );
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
		auto& made = scripted->getComponent<uf::description::Origin>();
		made.description = file.get(); // (a file, but not placed by what it is under)
	}
	EXPECT_EQ( uf::description::idOf( *scripted ), uf::stl::string( "" ) );
	letGo( scene );
})

// a record is given back to its node by its ID, wherever its node is in a graph exported again (`test Identity`)
TEST(Identity_ARecordFollowsAReorderedNode, {
	pod::Graph before;
	described( before, { R"({ "io": { "id": 5 } })", R"({ "io": { "id": 6 } })" } );
	uf::record::Entry entry;
	entry.id = uf::graph::idOf( before, 1 );
	entry.name = before.nodes[1].name;
	entry.bytes = { 1, 2, 3 };
	const auto data = uf::record::archive( "test://ids/world.bsp", { entry } );
	pod::Graph after;
	described( after, { R"({ "io": { "id": 7 } })", R"({ "io": { "id": 6 } })", R"({ "io": { "id": 5 } })" } );
	uf::stl::vector<uf::record::Entry> read;
	uf::stl::string why;
	EXPECT_TRUE( uf::record::unarchive( data, "test://ids/world.bsp", read, &why ) );
	EXPECT_EQ( read.size(), (size_t) 1 );
	if ( read.size() == 1 ) {
		EXPECT_EQ( uf::graph::nodeOf( after, read[0].id ), 1 );
		EXPECT_TRUE( read[0].bytes == entry.bytes );
	}
})
