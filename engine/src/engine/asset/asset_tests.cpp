// the loaders the asset system reads files with, and its front door (`test Asset`)
#include <uf/engine/asset/asset.h>
#include <uf/engine/graph/graph.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/image/image.h>
#include <uf/utils/io/file.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/io/vfs.h>
#include <uf/utils/tests/tests.h>
#include <filesystem>

TEST(Asset_AKindIsFoundByItsNameThenItsExtension, {
	const auto* image = uf::asset::loaderOf( "textures/a.PNG" );
	EXPECT_TRUE( image && image->type == uf::asset::Type::IMAGE && image->kind == TYPE_HASH(uf::Image) );
	const auto* json = uf::asset::loaderOf( "a/b.json" );
	EXPECT_TRUE( json && json->type == uf::asset::Type::JSON );
	// a graph saved by the exporter is a .json too, known by its name
	const auto* graph = uf::asset::loaderOf( "maps/x/graph.json" );
	EXPECT_TRUE( graph && graph->type == uf::asset::Type::GRAPH && graph->kind == TYPE_HASH(uf::graph::Staged) );
	const auto* town = uf::asset::loaderOf( "a.town" );
	EXPECT_TRUE( town && town->type == uf::asset::Type::GRAPH );
	EXPECT_TRUE( uf::asset::loaderOf( "a.nothing" ) == NULL );
	EXPECT_TRUE( uf::asset::resolveToPayload( "sounds/a.ogg" ).type == uf::asset::Type::AUDIO );
	const auto* first = uf::asset::loaderOf( uf::asset::Type::IMAGE );
	EXPECT_TRUE( first && first->kind == TYPE_HASH(uf::Image) );
})

TEST(Asset_TheFrontDoorReadsAFileOnceAsWhatItIs, {
	// (one the engine ships; the map's entry is given back after, if the map did not have it)
	const uf::stl::string filename = uf::io::root + "entities/light.json";
	const bool had = uf::asset::has( filename );
	auto* json = uf::asset::load<uf::Serializer>( filename );
	EXPECT_TRUE( json != NULL );
	if ( json ) EXPECT_EQ( (*json)["type"].as<uf::stl::string>( "" ), uf::stl::string( "Object" ) );
	EXPECT_TRUE( uf::asset::load<uf::Serializer>( filename ) == json ); // (the map's, read once)
	EXPECT_TRUE( uf::asset::load<uf::Image>( filename ) == NULL ); // (not read as what it is not)
	EXPECT_TRUE( uf::asset::load<uf::Serializer>( uf::io::root + "uf_asset_front_door_missing.json" ) == NULL );
	EXPECT_FALSE( uf::asset::has( uf::io::root + "uf_asset_front_door_missing.json" ) );
	if ( !had ) uf::asset::remove( filename );
})

TEST(Asset_AFileIsReadAsEachKindItsImportersRead, {
#if UF_USE_GLTF
	EXPECT_TRUE( uf::asset::loaderOf( "a.glb", TYPE_HASH(uf::graph::Staged) ) != NULL );
	EXPECT_TRUE( uf::asset::loaderOf( "a.glb" ) && uf::asset::loaderOf( "a.glb" )->kind == TYPE_HASH(uf::graph::Staged) ); // (what a model is, asked as nothing)
	EXPECT_TRUE( uf::asset::loaderOf( "a.glb", TYPE_HASH(uf::Image) ) != NULL ); // (and its images, alone: #image/<n>)
#endif
#if UF_USE_VALVE
	EXPECT_TRUE( uf::asset::loaderOf( "materials/a.vtf", TYPE_HASH(uf::Image) ) != NULL );
	EXPECT_TRUE( uf::asset::loaderOf( "materials/a.vmt", TYPE_HASH(uf::Image) ) != NULL );
	EXPECT_TRUE( uf::asset::loaderOf( "maps/a.bsp", TYPE_HASH(uf::graph::Staged) ) != NULL );
#endif
#if UF_USE_LGS
	EXPECT_TRUE( uf::asset::loaderOf( "fam/a.pcx", TYPE_HASH(uf::Image) ) != NULL );
#endif
	EXPECT_TRUE( uf::asset::loaderOf( "a.png", TYPE_HASH(uf::graph::Staged) ) == NULL );
})

#if UF_USE_VALVE
// (when Half-Life 2's textures are mounted)
TEST_WHEN(Asset_ASourceMaterialIsReadAloneAsItsAlbedo, uf::asset::exists( "valve://materials/brick/brickwall001a.vmt" ), {
	const uf::stl::string uri = "valve://materials/brick/brickwall001a.vmt";
	const bool had = uf::asset::has( uri );
	auto* image = uf::asset::load<uf::Image>( uri );
	EXPECT_TRUE( image != NULL );
	if ( image ) { EXPECT_GT( image->getDimensions().x, 0u ); EXPECT_GT( image->getPixels().size(), size_t(0) ); }
	if ( !had ) uf::asset::remove( uri );
})
#endif

#if UF_USE_GLTF
// (when the model is there: data/models is not in the repository)
TEST_WHEN(Asset_AModelsImageIsReadAloneByIndexOrName, uf::asset::exists( uf::io::root + "models/cesiumman/CesiumMan.glb" ), {
	const uf::stl::string model = uf::io::root + "models/cesiumman/CesiumMan.glb";
	const uf::stl::string first = model + "#image/0";
	EXPECT_TRUE( uf::asset::load<uf::Image>( model + "#image/Image_0" ) != NULL ); // (by its name)
	if ( !uf::asset::has( first ) ) uf::asset::remove( model + "#image/Image_0" );
	const bool had = uf::asset::has( first );
	auto* image = uf::asset::load<uf::Image>( first );
	EXPECT_TRUE( image != NULL );
	if ( image ) EXPECT_GT( image->getDimensions().x, 0u );
	EXPECT_TRUE( uf::asset::load<uf::Image>( model + "#image/7" ) == NULL ); // (it has one)
	EXPECT_TRUE( uf::asset::load<uf::Image>( model + "#mesh/0" ) == NULL );
	EXPECT_FALSE( uf::asset::has( model + "#image/7" ) );
	if ( !had ) uf::asset::remove( first );
})
#endif

// (when the exported model is there: saved graphs are not in the repository)
TEST(Asset_ASavedGraphsImageIsReadAloneByName, {
	// (a saved graph of one image, written for it where the asset system reads models: under data/)
	const uf::stl::string base = uf::io::root + "zz_tests/asset-image";
	uf::io::mkdir( base );
	uf::graph::ImportContext written;
	auto& resources = uf::graph::storeOf( written ).getComponent<uf::graph::Resources>();
	uf::graph::ownModel( written ).uri = base + "/model.gltf";
	auto& exporter = written.exporter;
	exporter.encoding = "json"; exporter.compression = "none"; exporter.target = "pc";
	uf::stl::vector<uint8_t> pixels( 4 * 4 * 4, 200 );
	uf::graph::ownModel( written ).images = { "checker" };
	resources.images["checker"].data.loadFromBuffer( pixels, { 4, 4 }, 8, 4 );
	const uf::stl::string graph = uf::graph::save( written, written.exporter, written.model->uri );
	const uf::stl::string uri = graph + "#image/checker";
	const bool had = uf::asset::has( uri );
	auto* image = uf::asset::load<uf::Image>( uri );
	EXPECT_TRUE( image != NULL );
	if ( image ) EXPECT_GT( image->getDimensions().x, 0u );
	EXPECT_TRUE( uf::asset::load<uf::Image>( graph + "#image/nothing" ) == NULL );
	EXPECT_TRUE( uf::asset::loaderOf( graph ) && uf::asset::loaderOf( graph )->kind == TYPE_HASH(uf::graph::Staged) ); // (a saved graph is a graph when not asked as an image)
	if ( !had ) uf::asset::remove( uri );
	std::filesystem::remove_all( uf::vfs::resolveBase( uf::io::root + "zz_tests" ).c_str() );
})

#if UF_USE_LGS
namespace {
	// a graph of System Shock 2's MEDSCI1 in the scene (loaded by the dark scene)
	bool medsciLoaded() {
		if ( uf::scene::scenes.empty() ) return false;
		for ( auto* entity : uf::scene::getCurrentScene().getGraph() ) if ( uf::graph::instanceOf( std::as_const( *entity ) ) && uf::string::lowercase( uf::graph::modelOf( *entity ).uri ).ends_with( "medsci1.mis" ) ) return true;
		return false;
	}
}
// (when the mission is loaded: its game's archives are mounted while a graph of it is)
TEST_WHEN(Asset_ALoadedMissionsTextureIsReadAlone, ::medsciLoaded(), {
	const uf::stl::string uri = "game://Data/MEDSCI1.MIS#texture/medsci_2/white";
	const bool had = uf::asset::has( uri );
	auto* image = uf::asset::load<uf::Image>( uri );
	EXPECT_TRUE( image != NULL );
	if ( image ) EXPECT_GT( image->getDimensions().x, 0u );
	EXPECT_TRUE( uf::asset::load<uf::Image>( "game://Data/MEDSCI1.MIS#texture/nothing/here" ) == NULL );
	if ( !had ) uf::asset::remove( uri );
})
#endif
