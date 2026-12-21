#include <uf/engine/mapper/geom.h>
#include <uf/utils/io/vfs.h>
#include <uf/utils/image/image.h>
#include <uf/engine/description/description.h>
#include <uf/utils/tests/tests.h>

namespace {
	// an import that reads into a store of its own (`storage.own`: kept)
	struct GraphHolder {
		uf::graph::ImportContext graph;
		GraphHolder() { uf::graph::storeOf( graph ); }
		uf::graph::Resources& resources() { return uf::graph::ofHolder<uf::graph::Resources>( graph ); }
	};
	const uf::stl::string FOLDER = "user://tmp/geom_test/";
	// what its importer said of a node: its description's keys
	ext::json::Value keysOf( const pod::Node& node ) { auto file = node.description ? uf::description::toJson( *node.description ) : ext::json::Value(); return ext::json::isObject( file ) && file.contains( "metadata" ) ? file["metadata"] : ext::json::object(); }

	// a room (a box turned inside out), a floor and walls of their own materials, and stairs that move
	pod::Geom room() {
		pod::Geom geom;
		pod::Geom::Object walls;
		walls.name = "room";
		walls.region = "hall";
		const int32_t floor = uf::polymesh::material( walls.mesh, "./floor.png" ), wall = uf::polymesh::material( walls.mesh, "materials/wall.pack" );
		const auto faces = uf::polymesh::box( walls.mesh, { -4, 0, -4 }, { 4, 3, 4 }, wall );
		walls.mesh.faces[faces[0]].material = floor;
		uf::polymesh::flip( walls.mesh );
		uf::geom::add( geom, std::move( walls ) );
		pod::Geom::Object stairs;
		stairs.transform.position = { 1, 0, -2 };
		stairs.collision = pod::Geom::HULL;
		stairs.color = { 1.0f, 0.5f, 0.25f, 1.0f };
		uf::polymesh::stairs( stairs.mesh, { 0, 0, 0 }, { 1, 1, 2 }, 4 );
		uf::geom::add( geom, std::move( stairs ) );
		return geom;
	}
}

// a .geom's bytes and its JSON say the same; read back, the same objects by the same IDs (one said by hand with none, or one taken, the next free)
TEST(Geom_BytesAndJsonSayTheSame, {
	const auto geom = room();
	EXPECT_EQ( geom.objects[0].id, 1u ); EXPECT_EQ( geom.objects[1].id, 2u ); EXPECT_EQ( geom.next, 3u );
	uf::stl::writer w;
	uf::geom::toStream( geom, w );
	const auto bytes = w.data();
	pod::Geom back;
	uf::stl::reader r( bytes.data(), bytes.size() );
	EXPECT_TRUE( uf::geom::fromStream( r, back ) );
	const auto json = uf::geom::encode( geom );
	EXPECT_TRUE( uf::geom::encode( back ) == json );
	pod::Geom edited;
	EXPECT_TRUE( uf::geom::decode( json, edited ) );
	uf::stl::writer again;
	uf::geom::toStream( edited, again );
	EXPECT_TRUE( again.data() == bytes );
	EXPECT_EQ( back.objects[1].collision, (uint8_t) pod::Geom::HULL );
	EXPECT_EQ( back.objects[0].region, uf::stl::string( "hall" ) );
	EXPECT_EQ( back.objects[1].transform.position.z, -2.0f );
	EXPECT_TRUE( back.objects[1].color == pod::Vector4f( { 1.0f, 0.5f, 0.25f, 1.0f } ) );
	EXPECT_TRUE( back.objects[0].color == pod::Vector4f( { 1, 1, 1, 1 } ) );

	auto byHand = json;
	byHand["objects"][1]["id"] = 1;
	byHand["objects"].emplace_back( json["objects"][0] );
	byHand["objects"][2].erase( "id" );
	EXPECT_TRUE( uf::geom::decode( byHand, edited ) );
	EXPECT_EQ( edited.objects[0].id, 1u ); EXPECT_EQ( edited.objects[1].id, 3u ); EXPECT_EQ( edited.objects[2].id, 4u ); EXPECT_EQ( edited.next, 5u );
})

// read as a graph, from its bytes or its JSON alike: a node each object by its ID, a draw each material it has (one not read, a plain one), its body as said,
// its lightmaps laid out
TEST(Geom_ReadAsAGraph, {
	uf::vfs::mkdir( FOLDER );
	{
		uf::Image floor;
		pod::Image::container_t pixels( 4 * 4 * 4, 200 );
		floor.loadFromBuffer( pixels, { 4, 4 }, 8, 4 );
		EXPECT_TRUE( uf::image::save( floor, FOLDER + "floor.png" ) );
	}
	const auto geom = room();
	for ( const bool json : { false, true } ) {
		const auto file = FOLDER + ( json ? "room_json.geom" : "room.geom" );
		EXPECT_TRUE( uf::geom::write( file, geom, json ) );
		pod::Geom read;
		EXPECT_TRUE( uf::geom::read( file, read ) );
		EXPECT_TRUE( uf::geom::encode( read ) == uf::geom::encode( geom ) );

		GraphHolder holder;
		ext::json::Value said;
		said["graph"]["storage"]["own"] = true;
		said["graph"]["exporter"]["unwrap"] = "meshes"; // (what every model is said to by /model.json: none of a .geom's are tagged, so all)
		holder.graph.layers = { uf::description::fromKeys( said ) };
		uf::graph::load( holder.graph, file );
		auto& graph = holder.graph;
		const auto& model = *graph.model;
		EXPECT_EQ( model.nodes.size(), (size_t) 2 );
		if ( model.nodes.size() != 2 ) continue;
		EXPECT_EQ( uf::graph::idOf( model, 0 ), uf::stl::string( "1" ) );
		EXPECT_EQ( uf::graph::idOf( model, 1 ), uf::stl::string( "2" ) );
		EXPECT_EQ( uf::graph::nodeOf( model, "2" ), 1 );
		EXPECT_EQ( uf::graph::nameOf( graph, 0 ), uf::stl::string( "room" ) );
		EXPECT_EQ( uf::graph::nameOf( graph, 1 ), uf::stl::string( "geom2" ) );
		EXPECT_EQ( ::keysOf( model.nodes[0] )["physics"]["type"].as<uf::stl::string>( "" ), uf::stl::string( "mesh" ) );
		EXPECT_EQ( ::keysOf( model.nodes[1] )["physics"]["type"].as<uf::stl::string>( "" ), uf::stl::string( "hull" ) );
		EXPECT_EQ( uf::graph::localOf( graph, 1 ).position.x, 1.0f );
		EXPECT_EQ( ::keysOf( model.nodes[1] )["color"][1].as<float>( 0 ), 0.5f ); // (its object's colour, as its node says it)
		EXPECT_FALSE( ::keysOf( model.nodes[0] ).contains( "color" ) ); // (white: unsaid)
		EXPECT_EQ( model.materials.size(), (size_t) 3 ); // (floor, wall, and the stairs' none)
		const auto floor = uf::io::resolveURI( "./floor.png", uf::io::directory( file ) );
		EXPECT_TRUE( std::find( model.materials.begin(), model.materials.end(), floor ) != model.materials.end() );
		EXPECT_GT( holder.resources().images[floor + "#albedo"].data.getPixels().size(), (size_t) 0 );
		EXPECT_EQ( holder.resources().materials[floor].indexAlbedo, 0 );
		// (the stairs' none: a plain one, white and solid, not one of no colour drawn as nothing)
		for ( const auto& name : model.materials ) if ( name.ends_with( "/default" ) ) { EXPECT_EQ( holder.resources().materials[name].colorBase.w, 1.0f ); EXPECT_EQ( holder.resources().materials[name].modeAlpha, pod::Material::AlphaMode::OPAQUE ); }
		EXPECT_EQ( model.meshes.size(), (size_t) 2 );
		EXPECT_EQ( holder.resources().primitives[model.meshes[model.nodes[0].mesh]].size(), (size_t) 2 );
		EXPECT_EQ( holder.resources().primitives[model.meshes[model.nodes[1].mesh]].size(), (size_t) 1 );
		EXPECT_EQ( (int) graph.importer.unwrap, (int) uf::graph::Importer::ALL );
	}
})
