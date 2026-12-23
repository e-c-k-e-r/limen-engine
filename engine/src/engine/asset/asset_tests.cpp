// the loaders the asset system reads files with, and its front door (`test Asset`)
#include <limen/engine/asset/asset.h>
#include <limen/engine/graph/graph.h>
#include <limen/ext/json/json.h>
#include <limen/utils/image/image.h>
#include <limen/utils/io/file.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/tests/tests.h>
#include <limen/utils/init/init.h>
#include <filesystem>

TEST(Asset_AKindIsFoundByItsNameThenItsExtension, {
	const auto* image = limen::asset::loaderOf( "textures/a.PNG" );
	EXPECT_TRUE( image && image->type == limen::asset::Type::IMAGE && image->kind == TYPE_HASH(pod::Image) );
	const auto* json = limen::asset::loaderOf( "a/b.json" );
	EXPECT_TRUE( json && json->type == limen::asset::Type::JSON );
	// a graph saved by the exporter is a .json too, known by its name
	const auto* graph = limen::asset::loaderOf( "maps/x/graph.json" );
	EXPECT_TRUE( graph && graph->type == limen::asset::Type::GRAPH && graph->kind == TYPE_HASH(limen::graph::Staged) );
#if !LIMEN_ENV_DREAMCAST // (the town generator is the PC's)
	const auto* town = limen::asset::loaderOf( "a.town" );
	EXPECT_TRUE( town && town->type == limen::asset::Type::GRAPH );
#endif
	EXPECT_TRUE( limen::asset::loaderOf( "a.nothing" ) == NULL );
	EXPECT_TRUE( limen::asset::resolveToPayload( "sounds/a.ogg" ).type == limen::asset::Type::AUDIO );
	const auto* first = limen::asset::loaderOf( limen::asset::Type::IMAGE );
	EXPECT_TRUE( first && first->kind == TYPE_HASH(pod::Image) );
})

// a service's (an addon's) loader of a kind is read over the engine's until it goes, and the engine's again after
TEST(Asset_AServicesLoaderOfAKindIsReadUntilItGoes, {
	const auto* engine = limen::asset::loaderOf( "a.png", TYPE_HASH(pod::Image) );
	EXPECT_TRUE( engine != NULL && engine->owner == 0 );
	limen::init::Service service( "test:Asset.Loader" );
	service.add(
		[]{ limen::asset::registerLoader( { "png" }, limen::asset::Loader{ limen::asset::Type::IMAGE, TYPE_HASH(pod::Image), []( limen::asset::Payload& ){ return false; } } ); },
		[]{ limen::asset::unregisterLoader( { "png" }, TYPE_HASH(pod::Image) ); } );
	auto handle = limen::init::install( std::move( service ) );
	const auto* over = limen::asset::loaderOf( "a.png", TYPE_HASH(pod::Image) );
	EXPECT_TRUE( over != NULL && over->owner == handle.id );
	EXPECT_TRUE( limen::asset::loaderOf( "a.png" ) == over ); // (asked as nothing, too)
	EXPECT_TRUE( limen::init::remove( handle ) );
	const auto* back = limen::asset::loaderOf( "a.png", TYPE_HASH(pod::Image) );
	EXPECT_TRUE( back != NULL && back->owner == 0 );
})

TEST(Asset_TheFrontDoorReadsAFileOnceAsWhatItIs, {
	// (one the engine ships; the map's entry is given back after, if the map did not have it)
	const limen::stl::string filename = limen::io::root + "entities/light.json";
	const bool had = limen::asset::has( filename );
	auto* json = limen::asset::load<ext::json::Value>( filename );
	EXPECT_TRUE( json != NULL );
	if ( json ) EXPECT_EQ( (*json)["name"].as<limen::stl::string>( "" ), limen::stl::string( "Light" ) );
	EXPECT_TRUE( limen::asset::load<ext::json::Value>( filename ) == json ); // (the map's, read once)
	EXPECT_TRUE( limen::asset::load<pod::Image>( filename ) == NULL ); // (not read as what it is not)
	EXPECT_TRUE( limen::asset::load<ext::json::Value>( limen::io::root + "uf_asset_front_door_missing.json" ) == NULL );
	EXPECT_FALSE( limen::asset::has( limen::io::root + "uf_asset_front_door_missing.json" ) );
	if ( !had ) limen::asset::remove( filename );
})

TEST(Asset_AFileIsReadAsEachKindItsImportersRead, {
#if LIMEN_USE_GLTF
	EXPECT_TRUE( limen::asset::loaderOf( "a.glb", TYPE_HASH(limen::graph::Staged) ) != NULL );
	EXPECT_TRUE( limen::asset::loaderOf( "a.glb" ) && limen::asset::loaderOf( "a.glb" )->kind == TYPE_HASH(limen::graph::Staged) ); // (what a model is, asked as nothing)
	EXPECT_TRUE( limen::asset::loaderOf( "a.glb", TYPE_HASH(pod::Image) ) != NULL ); // (and its images, alone: #image/<n>)
#endif
#if LIMEN_USE_VALVE
	EXPECT_TRUE( limen::asset::loaderOf( "materials/a.vtf", TYPE_HASH(pod::Image) ) != NULL );
	EXPECT_TRUE( limen::asset::loaderOf( "materials/a.vmt", TYPE_HASH(pod::Image) ) != NULL );
	EXPECT_TRUE( limen::asset::loaderOf( "maps/a.bsp", TYPE_HASH(limen::graph::Staged) ) != NULL );
#endif
#if LIMEN_USE_LGS
	EXPECT_TRUE( limen::asset::loaderOf( "fam/a.pcx", TYPE_HASH(pod::Image) ) != NULL );
#endif
	EXPECT_TRUE( limen::asset::loaderOf( "a.png", TYPE_HASH(limen::graph::Staged) ) == NULL );
})

#if LIMEN_USE_VALVE
// (when Half-Life 2's textures are mounted)
TEST_WHEN(Asset_ASourceMaterialIsReadAloneAsItsAlbedo, limen::asset::exists( "valve://materials/brick/brickwall001a.vmt" ), {
	const limen::stl::string uri = "valve://materials/brick/brickwall001a.vmt";
	const bool had = limen::asset::has( uri );
	auto* image = limen::asset::load<pod::Image>( uri );
	EXPECT_TRUE( image != NULL );
	if ( image ) { EXPECT_GT( image->size.x, 0u ); EXPECT_GT( image->pixels.size(), size_t(0) ); }
	if ( !had ) limen::asset::remove( uri );
})
#endif

#if LIMEN_USE_GLTF
// (when the model is there: data/models is not in the repository)
TEST_WHEN(Asset_AModelsImageIsReadAloneByIndexOrName, limen::asset::exists( limen::io::root + "models/cesiumman/CesiumMan.glb" ), {
	const limen::stl::string model = limen::io::root + "models/cesiumman/CesiumMan.glb";
	const limen::stl::string first = model + "#image/0";
	EXPECT_TRUE( limen::asset::load<pod::Image>( model + "#image/Image_0" ) != NULL ); // (by its name)
	if ( !limen::asset::has( first ) ) limen::asset::remove( model + "#image/Image_0" );
	const bool had = limen::asset::has( first );
	auto* image = limen::asset::load<pod::Image>( first );
	EXPECT_TRUE( image != NULL );
	if ( image ) EXPECT_GT( image->size.x, 0u );
	EXPECT_TRUE( limen::asset::load<pod::Image>( model + "#image/7" ) == NULL ); // (it has one)
	EXPECT_TRUE( limen::asset::load<pod::Image>( model + "#mesh/0" ) == NULL );
	EXPECT_FALSE( limen::asset::has( model + "#image/7" ) );
	if ( !had ) limen::asset::remove( first );
})
#endif

#if !LIMEN_ENV_DREAMCAST // (the exporter is not on the Dreamcast)
// (when the exported model is there: saved graphs are not in the repository)
TEST(Asset_ASavedGraphsImageIsReadAloneByName, {
	// (a saved graph of one image, written for it where the asset system reads models: under data/)
	const limen::stl::string base = limen::io::root + "zz_tests/asset-image";
	limen::io::mkdir( base );
	limen::graph::ImportContext written;
	auto& resources = limen::graph::storeOf( written ).getComponent<limen::graph::Resources>();
	limen::graph::ownModel( written ).uri = base + "/model.gltf";
	auto& exporter = written.exporter;
	exporter.compression = "none"; exporter.target = "pc";
	limen::stl::vector<uint8_t> pixels( 4 * 4 * 4, 200 );
	limen::graph::ownModel( written ).images = { "checker" };
	limen::image::load( resources.images["checker"].data, pixels, { 4, 4 }, 8, 4 );
	const limen::stl::string graph = limen::graph::save( written, written.exporter, written.model->uri );
	const limen::stl::string uri = graph + "#image/checker";
	const bool had = limen::asset::has( uri );
	auto* image = limen::asset::load<pod::Image>( uri );
	EXPECT_TRUE( image != NULL );
	if ( image ) EXPECT_GT( image->size.x, 0u );
	EXPECT_TRUE( limen::asset::load<pod::Image>( graph + "#image/nothing" ) == NULL );
	EXPECT_TRUE( limen::asset::loaderOf( graph ) && limen::asset::loaderOf( graph )->kind == TYPE_HASH(limen::graph::Staged) ); // (a saved graph is a graph when not asked as an image)
	if ( !had ) limen::asset::remove( uri );
	std::filesystem::remove_all( limen::vfs::resolveBase( limen::io::root + "zz_tests" ).c_str() );
})
#endif

#if LIMEN_USE_LGS
namespace {
	// a graph of System Shock 2's MEDSCI1 in the scene (loaded by the dark scene)
	bool medsciLoaded() {
		if ( limen::scene::scenes.empty() ) return false;
		for ( auto* entity : limen::scene::current().getGraph() ) if ( limen::graph::instanceOf( std::as_const( *entity ) ) && limen::string::lowercase( limen::graph::modelOf( *entity ).uri ).ends_with( "medsci1.mis" ) ) return true;
		return false;
	}
}
// (when the mission is loaded: its game's archives are mounted while a graph of it is)
TEST_WHEN(Asset_ALoadedMissionsTextureIsReadAlone, ::medsciLoaded(), {
	const limen::stl::string uri = "game://Data/MEDSCI1.MIS#texture/medsci_2/white";
	const bool had = limen::asset::has( uri );
	auto* image = limen::asset::load<pod::Image>( uri );
	EXPECT_TRUE( image != NULL );
	if ( image ) EXPECT_GT( image->size.x, 0u );
	EXPECT_TRUE( limen::asset::load<pod::Image>( "game://Data/MEDSCI1.MIS#texture/nothing/here" ) == NULL );
	if ( !had ) limen::asset::remove( uri );
})
#endif
