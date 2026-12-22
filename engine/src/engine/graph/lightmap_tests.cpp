#include <limen/engine/graph/graph.h>
#include <limen/utils/math/quant.h>
#include <limen/utils/tests/tests.h>

namespace {
	// a texel as RGBE
	void texel( uint8_t* out, float r, float g, float b ) { limen::quant::encodeRGBE( { r, g, b }, out ); }
	pod::Vector3f at( const limen::stl::vector<uint8_t>& pixels, size_t i ) { return limen::quant::decodeRGBE( &pixels[i * 4] ); }
	pod::LightmapTile::Layer layerOf( int32_t id, size_t texels, float r, float g, float b ) {
		pod::LightmapTile::Layer layer;
		layer.id = id;
		layer.pixels.resize( texels * 4 );
		for ( size_t i = 0; i < texels; ++i ) texel( &layer.pixels[i * 4], r, g, b );
		return layer;
	}
	limen::stl::vector<uint8_t> baseOf( size_t texels, float r, float g, float b ) {
		limen::stl::vector<uint8_t> pixels( texels * 4 );
		for ( size_t i = 0; i < texels; ++i ) texel( &pixels[i * 4], r, g, b );
		return pixels;
	}
	pod::LightmapTile tileOf( uint32_t x, uint32_t y, uint32_t w, uint32_t h, float baseLight, int32_t id, float layerLight ) {
		pod::LightmapTile tile;
		tile.coord = { x, y }; tile.size = { w, h };
		tile.base = baseOf( (size_t) w * h, baseLight, baseLight, baseLight );
		tile.layers.push_back( layerOf( id, (size_t) w * h, layerLight, 0.0f, 0.0f ) );
		return tile;
	}
}

TEST(Lightmap_RgbeKeepsALightToItsPrecision, {
	const pod::Vector3f samples[] = { { 0.5f, 0.25f, 0.125f }, { 1.5f, 3.0f, 0.75f }, { 0.004f, 0.003f, 0.001f }, { 3.7f, 3.6f, 2.4f } };
	for ( auto& light : samples ) {
		uint8_t rgbe[4];
		limen::quant::encodeRGBE( light, rgbe );
		const auto back = limen::quant::decodeRGBE( rgbe );
		const float most = std::max( light.x, std::max( light.y, light.z ) );
		EXPECT_NEAR( back.x, light.x, most / 120.0f );
		EXPECT_NEAR( back.y, light.y, most / 120.0f );
		EXPECT_NEAR( back.z, light.z, most / 120.0f );
	}
	uint8_t dark[4] = { 1, 2, 3, 4 };
	limen::quant::encodeRGBE( { 0, 0, 0 }, dark );
	EXPECT_EQ( (int) dark[3], 0 );
})

TEST(Lightmap_ALayerAddsItsLightByTheLevelOfItsLightNotBefore, {
	pod::LightLayers lights;
	pod::LightmapTile tile = tileOf( 0, 0, 2, 2, 0.2f, 32, 0.4f );
	limen::stl::vector<uint8_t> out( 16 );

	limen::lightmap::composite( tile, lights, out.data() );
	EXPECT_NEAR( at( out, 0 ).x, 0.6f, 0.01f );
	EXPECT_NEAR( at( out, 0 ).y, 0.2f, 0.01f );

	lights.levels[32] = 0.5f;
	limen::lightmap::composite( tile, lights, out.data() );
	EXPECT_NEAR( at( out, 3 ).x, 0.4f, 0.01f );

	// off: exactly the base
	lights.levels[32] = 0.0f;
	limen::lightmap::composite( tile, lights, out.data() );
	EXPECT_TRUE( std::memcmp( out.data(), tile.base.data(), 16 ) == 0 );

	// another light's level does not affect it
	lights.levels[32] = 1.0f; lights.levels[33] = 0.0f;
	limen::lightmap::composite( tile, lights, out.data() );
	EXPECT_NEAR( at( out, 1 ).x, 0.6f, 0.01f );
})

TEST(Lightmap_AFaceLitOnlyBySwitchedLightsIsDarkWhenTheyAreOff, {
	pod::LightLayers lights;
	pod::LightmapTile tile;
	tile.size = { 2, 1 };
	tile.layers.push_back( layerOf( 40, 2, 0.5f, 0.5f, 0.5f ) ); // no base: no style 0 light reached it
	limen::stl::vector<uint8_t> out( 8, 0xAA );

	lights.levels[40] = 0.0f;
	limen::lightmap::composite( tile, lights, out.data() );
	EXPECT_EQ( (int) out[3], 0 ); EXPECT_EQ( (int) out[7], 0 );

	lights.levels[40] = 1.0f;
	limen::lightmap::composite( tile, lights, out.data() );
	EXPECT_NEAR( at( out, 0 ).x, 0.5f, 0.01f );
})

TEST(Lightmap_AChangeOfALightRecompositesTheTilesThatHaveIt, {
	// an import's own store, its levels set through it
	limen::graph::ImportContext import;
	auto& store = limen::graph::storeOf( import );
	auto& resources = store.getComponent<limen::graph::Resources>();
	auto& layers = store.getComponent<pod::LightLayers>();
	// an atlas of 8 x 4: a tile of 2 x 2 at (1, 1) with the light 5, another at (5, 1) with the light 6
	const size_t width = 8, height = 4;
	limen::stl::vector<uint8_t> atlas( width * height * 4, 0 );
	auto& image = resources.images["atlas"].data;
	pod::LightmapTile a = tileOf( 1, 1, 2, 2, 0.1f, 5, 0.3f ), b = tileOf( 5, 1, 2, 2, 0.1f, 6, 0.3f );
	for ( auto* tile : { &a, &b } ) {
		limen::stl::vector<uint8_t> out( 16 );
		limen::lightmap::composite( *tile, layers, out.data() );
		for ( uint32_t y = 0; y < 2; ++y ) std::memcpy( &atlas[( ( tile->coord.y + y ) * width + tile->coord.x ) * 4], &out[y * 8], 8 );
	}
	limen::image::load( image, atlas.data(), { (unsigned) width, (unsigned) height }, 8, 4 );
	layers.atlases["atlas"] = { a, b };
	auto texel = [&]( size_t x, size_t y ) { return limen::quant::decodeRGBE( image.pixels.data() + ( y * width + x ) * 4 ); };

	EXPECT_NEAR( texel( 1, 1 ).x, 0.4f, 0.01f );
	EXPECT_NEAR( texel( 5, 1 ).x, 0.4f, 0.01f );

	// nothing changed: nothing recomposited
	EXPECT_EQ( limen::graph::updateLightmaps( layers, resources, false ), (size_t) 0 );

	limen::graph::setLightLevel( store, 5, 0.0f );
	EXPECT_EQ( limen::graph::updateLightmaps( layers, resources, false ), (size_t) 1 );
	EXPECT_NEAR( texel( 1, 1 ).x, 0.1f, 0.01f );
	EXPECT_NEAR( texel( 2, 2 ).x, 0.1f, 0.01f );
	EXPECT_NEAR( texel( 5, 1 ).x, 0.4f, 0.01f );
	EXPECT_EQ( (int) image.pixels.data()[3], 0 ); // padding stays empty

	// the same level again, or no update: nothing more recomposited
	limen::graph::setLightLevel( store, 5, 0.0f );
	EXPECT_EQ( limen::graph::updateLightmaps( layers, resources, false ), (size_t) 0 );

	// on again, and half of the other
	limen::graph::setLightLevel( store, 5, 1.0f );
	limen::graph::setLightLevel( store, 6, 0.5f );
	EXPECT_EQ( limen::graph::updateLightmaps( layers, resources, false ), (size_t) 2 );
	EXPECT_NEAR( texel( 1, 1 ).x, 0.4f, 0.01f );
	EXPECT_NEAR( texel( 6, 2 ).x, 0.25f, 0.01f );

	// a light no tile has changes nothing
	limen::graph::setLightLevel( store, 99, 0.0f );
	EXPECT_EQ( limen::graph::updateLightmaps( layers, resources, false ), (size_t) 0 );
})

TEST(Lightmap_TheStylesTheEngineRunsFollowTheirPatterns, {
	// style 9 is "aaaaaaaazzzzzzzz": dark for 0.8 s, then two and a half times as bright
	EXPECT_NEAR( limen::lightmap::preset( 9, 0.0 ), 0.0f, 1.0e-6f );
	EXPECT_NEAR( limen::lightmap::preset( 9, 0.79 ), 0.0f, 1.0e-6f );
	EXPECT_NEAR( limen::lightmap::preset( 9, 0.81 ), 25.0f / 12.0f, 1.0e-5f );
	EXPECT_NEAR( limen::lightmap::preset( 9, 1.61 ), 0.0f, 1.0e-6f ); // and round again
	EXPECT_NEAR( limen::lightmap::preset( 0, 3.0 ), 1.0f, 1.0e-6f ); // 0 is steady, 'm' is as baked

	limen::graph::ImportContext import;
	auto& store = limen::graph::storeOf( import );
	auto& resources = store.getComponent<limen::graph::Resources>();
	auto& layers = store.getComponent<pod::LightLayers>();
	limen::image::load( resources.images["atlas"].data, limen::stl::vector<uint8_t>( 16, 0 ).data(), { 2, 2 }, 8, 4 );
	layers.atlases["atlas"] = { tileOf( 0, 0, 2, 2, 0.1f, 9, 0.3f ) };
	layers.presetStyles = true;
	limen::graph::updateLightmaps( layers, resources, false );
	EXPECT_NEAR( limen::lightmap::level( layers, 9 ), limen::lightmap::preset( 9, limen::time::simulation::current ), 1.0e-5f ); // the styles run on the simulation's clock
	// a style that is not a preset is not run
	limen::graph::setLightLevel( store, 40, 0.25f );
	limen::graph::updateLightmaps( layers, resources, false );
	EXPECT_NEAR( limen::lightmap::level( layers, 40 ), 0.25f, 1.0e-6f );
})

TEST(Lightmap_TheLayersTakeWhatTheirPixelsDo, {
	pod::LightLayers lights;
	EXPECT_TRUE( lights.empty() );
	lights.atlases["a"] = { tileOf( 0, 0, 4, 2, 0.1f, 5, 0.3f ) };
	EXPECT_EQ( lights.bytes(), (size_t) ( 4 * 2 * 4 * 2 ) );
})

TEST(Lightmap_TheLayersOfAGraphComeBackFromWhatIsSavedOfThem, {
	pod::LightLayers lights;
	pod::LightmapTile a = tileOf( 1, 2, 3, 2, 0.1f, 33, 0.3f );
	a.layers.push_back( layerOf( 34, 6, 0.0f, 0.2f, 0.0f ) );
	pod::LightmapTile b;
	b.coord = { 7, 0 }; b.size = { 2, 1 };
	b.layers.push_back( layerOf( 40, 2, 0.5f, 0.5f, 0.5f ) ); // no base
	lights.atlases["level:lightmap.node_3"] = { a, b };
	lights.atlases["level:lightmap.model_1"] = { tileOf( 0, 0, 2, 2, 0.2f, 5, 0.1f ) };
	lights.atlases["not a lightmap of this graph"] = { tileOf( 0, 0, 1, 1, 0.2f, 9, 0.1f ) };
	lights.levels[40] = 0.0f; lights.levels[33] = 0.5f;
	lights.presetStyles = true;

	// only the atlases of the graph are saved
	limen::graph::Manifest::LightLayers layout;
	limen::stl::vector<uint8_t> blob;
	EXPECT_TRUE( limen::lightmap::pack( lights, { "level:lightmap.node_3", "level:lightmap.model_1", "an image with none" }, "level:", layout, blob ) );
	EXPECT_GT( blob.size(), (size_t) 0 );
	EXPECT_EQ( layout.atlases.size(), (size_t) 2 );
	EXPECT_EQ( layout.atlases[0].image, limen::stl::string( "lightmap.node_3" ) ); // saved without the graph's key

	// round trip, keys prefixed with the graph's once
	pod::LightLayers back;
	EXPECT_TRUE( limen::lightmap::unpack( layout, blob, []( const limen::stl::string& name ) { return "level:" + name; }, back ) );
	EXPECT_EQ( back.atlases.size(), (size_t) 2 );
	EXPECT_EQ( back.atlases.count( "not a lightmap of this graph" ), (size_t) 0 );
	auto& tiles = back.atlases["level:lightmap.node_3"];
	EXPECT_EQ( tiles.size(), (size_t) 2 );
	EXPECT_EQ( (int) tiles[0].coord.x, 1 ); EXPECT_EQ( (int) tiles[0].coord.y, 2 );
	EXPECT_EQ( (int) tiles[0].size.x, 3 ); EXPECT_EQ( (int) tiles[0].size.y, 2 );
	EXPECT_TRUE( tiles[0].base == a.base );
	EXPECT_EQ( tiles[0].layers.size(), (size_t) 2 );
	EXPECT_EQ( tiles[0].layers[1].id, 34 );
	EXPECT_TRUE( tiles[0].layers[0].pixels == a.layers[0].pixels );
	EXPECT_TRUE( tiles[1].base.empty() );
	EXPECT_EQ( tiles[1].layers[0].id, 40 );
	EXPECT_FLOAT_EQ( limen::lightmap::level( back, 40 ), 0.0f );
	EXPECT_FLOAT_EQ( limen::lightmap::level( back, 33 ), 0.5f );
	EXPECT_TRUE( back.presetStyles );
	EXPECT_EQ( back.bytes(), (size_t) 112 );

	// the same tile makes the same light
	limen::stl::vector<uint8_t> before( 3 * 2 * 4 ), after( 3 * 2 * 4 );
	limen::lightmap::composite( a, lights, before.data() );
	limen::lightmap::composite( tiles[0], back, after.data() );
	EXPECT_TRUE( before == after );
})

TEST(Lightmap_LayersThatAreNotWholeAreNotTaken, {
	pod::LightLayers lights;
	lights.atlases["a"] = { tileOf( 0, 0, 2, 2, 0.2f, 5, 0.1f ) };
	limen::graph::Manifest::LightLayers layout;
	limen::stl::vector<uint8_t> blob;
	EXPECT_TRUE( limen::lightmap::pack( lights, { "a" }, "", layout, blob ) );

	blob.resize( blob.size() - 5 );
	pod::LightLayers back;
	back.levels[1] = 0.25f;
	const auto asSaved = []( const limen::stl::string& name ) { return name; };
	EXPECT_FALSE( limen::lightmap::unpack( layout, blob, asSaved, back ) );
	EXPECT_TRUE( back.atlases.empty() ); // a truncated blob adds nothing
	EXPECT_FLOAT_EQ( limen::lightmap::level( back, 1 ), 0.25f ); // and the target is untouched

	limen::graph::Manifest::LightLayers nothing;
	limen::stl::vector<uint8_t> none;
	EXPECT_FALSE( limen::lightmap::pack( pod::LightLayers{}, { "a" }, "", nothing, none ) );
	const limen::graph::Manifest::LightLayers empty;
	EXPECT_FALSE( limen::lightmap::unpack( empty, none, asSaved, back ) );
})
