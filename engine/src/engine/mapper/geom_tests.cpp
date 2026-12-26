#include <limen/engine/mapper/geom.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/image/image.h>
#include <limen/engine/description/description.h>
#include <limen/utils/tests/tests.h>

namespace {
	// an import into a store of its own, `storage.own`
	struct ImportHolder {
		limen::graph::ImportContext import;
		ImportHolder() { limen::graph::storeOf( import ); }
		limen::graph::Resources& resources() { return limen::graph::ofHolder<limen::graph::Resources>( import ); }
	};
	const limen::stl::string FOLDER = "user://tmp/geom_test/";
	// a node's description keys as its importer declared them
	ext::json::Value keysOf( const pod::Node& node ) { auto file = node.description ? limen::description::toJson( *node.description ) : ext::json::Value(); return ext::json::isObject( file ) && file.contains( "metadata" ) ? file["metadata"] : ext::json::object(); }

	// a room (a box turned inside out), a floor and walls of their own materials, and stairs that move
	pod::Geom room() {
		pod::Geom geom;
		pod::Geom::Object walls;
		walls.name = "room";
		walls.region = "hall";
		const int32_t floor = limen::polymesh::material( walls.mesh, "./floor.png" ), wall = limen::polymesh::material( walls.mesh, "materials/wall" LIMEN_PACK_SUFFIX );
		const auto faces = limen::polymesh::box( walls.mesh, { -4, 0, -4 }, { 4, 3, 4 }, wall );
		walls.mesh.faces[faces[0]].material = floor;
		limen::polymesh::flip( walls.mesh );
		limen::geom::add( geom, std::move( walls ) );
		pod::Geom::Object stairs;
		stairs.transform.position = { 1, 0, -2 };
		stairs.collision = pod::Geom::HULL;
		stairs.color = { 1.0f, 0.5f, 0.25f, 1.0f };
		limen::polymesh::stairs( stairs.mesh, { 0, 0, 0 }, { 1, 1, 2 }, 4 );
		limen::geom::add( geom, std::move( stairs ) );
		return geom;
	}
}

// a .geom's bytes and JSON hold the same objects by the same IDs; a hand-written object without an ID or with a taken one gets the next free
TEST(Geom_BytesAndJsonHoldTheSame, {
	const auto geom = room();
	EXPECT_EQ( geom.objects[0].id, 1u ); EXPECT_EQ( geom.objects[1].id, 2u ); EXPECT_EQ( geom.next, 3u );
	limen::stl::writer w;
	limen::geom::toStream( geom, w );
	const auto bytes = w.data();
	pod::Geom back;
	limen::stl::reader r( bytes.data(), bytes.size() );
	EXPECT_TRUE( limen::geom::fromStream( r, back ) );
	const auto json = limen::geom::encode( geom );
	EXPECT_TRUE( limen::geom::encode( back ) == json );
	pod::Geom edited;
	EXPECT_TRUE( limen::geom::decode( json, edited ) );
	limen::stl::writer again;
	limen::geom::toStream( edited, again );
	EXPECT_TRUE( again.data() == bytes );
	EXPECT_EQ( back.objects[1].collision, (uint8_t) pod::Geom::HULL );
	EXPECT_EQ( back.objects[0].region, limen::stl::string( "hall" ) );
	EXPECT_EQ( back.objects[1].transform.position.z, -2.0f );
	EXPECT_TRUE( back.objects[1].color == pod::Vector4f( { 1.0f, 0.5f, 0.25f, 1.0f } ) );
	EXPECT_TRUE( back.objects[0].color == pod::Vector4f( { 1, 1, 1, 1 } ) );

	auto byHand = json;
	byHand["objects"][1]["id"] = 1;
	byHand["objects"].emplace_back( json["objects"][0] );
	byHand["objects"][2].erase( "id" );
	EXPECT_TRUE( limen::geom::decode( byHand, edited ) );
	EXPECT_EQ( edited.objects[0].id, 1u ); EXPECT_EQ( edited.objects[1].id, 3u ); EXPECT_EQ( edited.objects[2].id, 4u ); EXPECT_EQ( edited.next, 5u );
})

// read as a graph from bytes or JSON alike: a node per object by ID, a draw per material, a plain one if unreadable, its declared body,
// its lightmaps unwrapped unless it is held (the editor's, unsaved), which has none
TEST_WHEN(Geom_ReadAsAGraph, limen::unit_test::writable(), {
	limen::vfs::mkdir( FOLDER );
	{
		pod::Image floor;
		pod::Image::container_t pixels( 4 * 4 * 4, 200 );
		limen::image::load( floor, pixels, { 4, 4 }, 8, 4 );
		EXPECT_TRUE( limen::image::save( floor, FOLDER + "floor.png" ) );
	}
	const auto geom = room();
	for ( const bool json : { false, true } ) {
		const auto file = FOLDER + ( json ? "room_json.geom" : "room.geom" );
		EXPECT_TRUE( limen::geom::write( file, geom, json ) );
		pod::Geom read;
		EXPECT_TRUE( limen::geom::read( file, read ) );
		EXPECT_TRUE( limen::geom::encode( read ) == limen::geom::encode( geom ) );

		ImportHolder holder;
		ext::json::Value keys;
		keys["graph"]["storage"]["own"] = true;
		keys["graph"]["exporter"]["unwrap"] = "meshes"; // /model.json's default for every model; no .geom mesh is tagged, so all
		holder.import.layers = { limen::description::fromKeys( keys ) };
		limen::graph::load( holder.import, file );
		auto& import = holder.import;
		const auto& model = *import.model;
		EXPECT_EQ( model.nodes.size(), (size_t) 2 );
		if ( model.nodes.size() != 2 ) continue;
		EXPECT_EQ( limen::graph::idOf( model, 0 ), limen::stl::string( "1" ) );
		EXPECT_EQ( limen::graph::idOf( model, 1 ), limen::stl::string( "2" ) );
		EXPECT_EQ( limen::graph::nodeOf( model, "2" ), 1 );
		EXPECT_EQ( limen::graph::nameOf( import, 0 ), limen::stl::string( "room" ) );
		EXPECT_EQ( limen::graph::nameOf( import, 1 ), limen::stl::string( "geom2" ) );
		EXPECT_EQ( ::keysOf( model.nodes[0] )["physics"]["type"].as<limen::stl::string>( "" ), limen::stl::string( "mesh" ) );
		EXPECT_EQ( ::keysOf( model.nodes[1] )["physics"]["type"].as<limen::stl::string>( "" ), limen::stl::string( "hull" ) );
		EXPECT_EQ( limen::graph::localOf( import, 1 ).position.x, 1.0f );
		EXPECT_EQ( ::keysOf( model.nodes[1] )["color"][1].as<float>( 0 ), 0.5f ); // the object's colour on its node
		EXPECT_FALSE( ::keysOf( model.nodes[0] ).contains( "color" ) ); // white: unset
		EXPECT_EQ( model.materials.size(), (size_t) 3 ); // floor, wall, and the stairs' default
		const auto floor = limen::io::resolveURI( "./floor.png", limen::io::directory( file ) );
		EXPECT_TRUE( std::find( model.materials.begin(), model.materials.end(), floor ) != model.materials.end() );
		EXPECT_GT( holder.resources().images[floor + "#albedo"].data.pixels.size(), (size_t) 0 );
		EXPECT_EQ( holder.resources().materials[floor].indexAlbedo, 0 );
		// the stairs' default is plain white and opaque, not colourless and invisible
		for ( const auto& name : model.materials ) if ( name.ends_with( "/default" ) ) { EXPECT_EQ( holder.resources().materials[name].colorBase.w, 1.0f ); EXPECT_EQ( holder.resources().materials[name].modeAlpha, pod::Material::AlphaMode::OPAQUE ); }
		EXPECT_EQ( model.meshes.size(), (size_t) 2 );
		EXPECT_EQ( holder.resources().primitives[model.meshes[model.nodes[0].mesh]].size(), (size_t) 2 );
		EXPECT_EQ( holder.resources().primitives[model.meshes[model.nodes[1].mesh]].size(), (size_t) 1 );
		EXPECT_EQ( (int) import.importer.unwrap, (int) limen::graph::Importer::ALL );
	}
	{
		const auto file = FOLDER + "room.geom";
		limen::geom::hold( file, &geom );
		ImportHolder holder;
		ext::json::Value keys;
		keys["graph"]["storage"]["own"] = true;
		keys["graph"]["exporter"]["unwrap"] = "meshes";
		holder.import.layers = { limen::description::fromKeys( keys ) };
		limen::graph::load( holder.import, file );
		limen::geom::hold( file, NULL );
		EXPECT_EQ( holder.import.model->meshes.size(), (size_t) 2 );
		EXPECT_EQ( (int) holder.import.importer.unwrap, (int) limen::graph::Importer::NONE );
	}
})
