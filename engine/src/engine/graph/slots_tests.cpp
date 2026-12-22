// the image a material's texture place resolves to: `test GraphPlace`
#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/residency.h>
#include <limen/utils/tests/tests.h>
#include "graph_internal.h"
#include <deque>

TEST(GraphPlace_ATexturePlaceIsOfTheImageAtTheSlotOfItsTexture, {
	limen::graph::Resources resources;
	const auto flat = limen::renderer::TextureKind::FLAT, cube = limen::renderer::TextureKind::CUBE;
	resources.images["a"].kind = flat;
	resources.images["b"].kind = cube;
	resources.images["c"].kind = flat;
	resources.images["d"].kind = cube;
	resources.images["e"].kind = flat;
	// textures in an order that is neither the images' nor the graph's
	resources.textures["te"].index = 2; // e is the third of the flat images
	resources.textures["tb"].index = 0; // b is the first of the cube maps
	resources.textures["td"].index = 1;
	resources.textures["ta"].index = 0;
	resources.textures["tc"].index = 1;
	auto slots = limen::graph::textureSlots( resources );
	EXPECT_EQ( slots.flat.size(), size_t(3) );
	EXPECT_EQ( slots.cube.size(), size_t(2) );
	EXPECT_EQ( limen::graph::imageOf( resources, slots, 0, false ), limen::stl::string( "e" ) );
	EXPECT_EQ( limen::graph::imageOf( resources, slots, 1, true ), limen::stl::string( "b" ) );
	EXPECT_EQ( limen::graph::imageOf( resources, slots, 2, true ), limen::stl::string( "d" ) );
	EXPECT_EQ( limen::graph::imageOf( resources, slots, 3, false ), limen::stl::string( "a" ) );
	EXPECT_EQ( limen::graph::imageOf( resources, slots, 4, false ), limen::stl::string( "c" ) );
	// none for no place, a place past the textures, a slot past the images
	resources.textures["tx"].index = 9;
	resources.textures["ty"].index = -1;
	slots = limen::graph::textureSlots( resources );
	EXPECT_TRUE( limen::graph::imageOf( resources, slots, -1, false ).empty() );
	EXPECT_TRUE( limen::graph::imageOf( resources, slots, 40, false ).empty() );
	EXPECT_TRUE( limen::graph::imageOf( resources, slots, 5, false ).empty() );
	EXPECT_TRUE( limen::graph::imageOf( resources, slots, 6, false ).empty() );
	// a released image is a hole that keeps its slot: no image
	pod::ImageTexture hole;
	hole.kind = flat;
	resources.images.erase( "c", hole );
	slots = limen::graph::textureSlots( resources );
	EXPECT_TRUE( limen::graph::imageOf( resources, slots, 4, false ).empty() );
	EXPECT_EQ( limen::graph::imageOf( resources, slots, 0, false ), limen::stl::string( "e" ) );
})

