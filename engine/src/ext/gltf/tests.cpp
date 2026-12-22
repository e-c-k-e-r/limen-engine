// the gltf loader and vrm spring bones: `test Gltf`, `test Vrm`
#include <limen/engine/description/description.h>
#include <limen/config.h>
#if LIMEN_USE_GLTF
#include <limen/ext/gltf/gltf.h>
#include <limen/engine/animation/animator.h>
#include <limen/utils/tests/tests.h>
#include <fstream>

namespace {
	// instances an import on a root by hand, as the loader does: model, holder, description layers
	void instance( limen::graph::ImportContext& import, limen::Object& root ) {
		auto& origin = root.getComponent<limen::description::Origin>();
		for ( const auto& layer : import.layers ) { origin.over.emplace_back( layer.get() ); origin.own.emplace_back( layer ); }
		auto& instance = root.getComponent<limen::graph::Instance>();
		instance.model = import.model;
		instance.hold.home = &limen::graph::holderOf( import );
		instance.hold.alive = limen::graph::ofHolder<limen::graph::Resources>( import ).mutex;
	}
	struct Vrm {
		limen::stl::string path;
		limen::graph::ImportContext import;
		limen::Object root; // holds the animator and rig
		Vrm( const char* extensions, int hairs = 2 ) {
			path = FMT_FORMAT( "/tmp/uf_vrm_test_{}.gltf", (int) ( (size_t) this & 0xFFFFFF ) );
			limen::stl::string nodes = R"({"name":"head","children":[1]})";
			for ( int i = 1; i <= hairs; ++i ) nodes += FMT_FORMAT( R"(,{{"name":"hair{}","translation":[0.0,-0.1,0.0]{}}})", i, i < hairs ? FMT_FORMAT( R"(,"children":[{}])", i + 1 ) : limen::stl::string( "" ) );
			std::ofstream( path.c_str() ) << FMT_FORMAT( R"({{"asset":{{"version":"2.0"}},"scene":0,"scenes":[{{"nodes":[0]}}],"nodes":[{}],"extensionsUsed":["VRM"],"extensions":{}}})", nodes, extensions );
			ext::json::Value keys;
			keys["graph"]["exporter"]["enabled"] = false;
			import.layers = { limen::description::fromKeys( keys ) };
			ext::gltf::load( import, path );
			::instance( import, root );
			limen::animator::build( root );
		}
		~Vrm() { std::remove( path.c_str() ); }
		limen::Animator& animator() { return *limen::animator::of( root ); }
		pod::Transform<>& pose( int32_t node ) { return limen::animator::pose( &animator(), node ); }
	};
}

TEST(Vrm_ASpringBoneGroupOfVersionZeroIsAChainOfBonesWithTheCollidersOfItsGroups, {
	Vrm model( R"({"VRM":{"secondaryAnimation":{
		"boneGroups":[{"stiffiness":0.5,"gravityPower":0.3,"gravityDir":{"x":0,"y":-1,"z":0.5},"dragForce":0.35,"hitRadius":0.02,"bones":[1],"colliderGroups":[0]}],
		"colliderGroups":[{"node":0,"colliders":[{"offset":{"x":0.1,"y":0.2,"z":0.3},"radius":0.08}]}]}}})" );
	const auto& chains = model.animator().rigging.springChains;
	const auto& colliders = model.animator().rigging.colliders;
	EXPECT_TRUE( chains.size() == 1 );
	EXPECT_TRUE( colliders.size() == 1 );
	if ( chains.size() != 1 || colliders.size() != 1 ) return;
	EXPECT_TRUE( chains[0].bones.size() == 2 && chains[0].bones[0].node == "hair1" && chains[0].bones[1].node == "hair2" );
	EXPECT_NEAR( chains[0].stiffness, 0.5f, 1.0e-6f ); // the extension spells it "stiffiness"
	EXPECT_NEAR( chains[0].gravity, 0.3f, 1.0e-6f );
	EXPECT_NEAR( chains[0].drag, 0.35f, 1.0e-6f );
	EXPECT_NEAR( chains[0].radius, 0.02f, 1.0e-6f );
	EXPECT_NEAR( chains[0].gravityDir.z, -0.5f, 1.0e-6f ); // Unity's z is the other way
	EXPECT_TRUE( chains[0].colliders.size() == 1 && chains[0].colliders[0] == colliders[0].name );
	EXPECT_TRUE( colliders[0].node == "head" );
	EXPECT_NEAR( colliders[0].offset.x, -0.1f, 1.0e-6f );
	EXPECT_NEAR( colliders[0].offset.y, 0.2f, 1.0e-6f );
	EXPECT_NEAR( colliders[0].offset.z, -0.3f, 1.0e-6f );
	EXPECT_NEAR( colliders[0].radius, 0.08f, 1.0e-6f );
})

TEST(Vrm_ASpringBoneOfVersionOneHasItsJointsOwnNumbersAndItsColliderGroups, {
	Vrm model( R"({"VRMC_springBone":{"specVersion":"1.0",
		"colliders":[{"node":0,"shape":{"sphere":{"offset":[0.0,0.1,0.0],"radius":0.09}}},{"node":0,"shape":{"capsule":{"offset":[0,0,0],"radius":0.05,"tail":[0,-0.2,0]}}}],
		"colliderGroups":[{"name":"body","colliders":[1]}],
		"springs":[{"name":"hair","joints":[{"node":1,"hitRadius":0.01,"stiffness":0.8,"gravityPower":0.2,"gravityDir":[0,-1,0],"dragForce":0.3},{"node":2,"hitRadius":0.02,"stiffness":0.4,"dragForce":0.6},{"node":3}],"colliderGroups":[0]}]}})", 3 );
	const auto& chains = model.animator().rigging.springChains;
	const auto& colliders = model.animator().rigging.colliders;
	EXPECT_TRUE( chains.size() == 1 && colliders.size() == 2 );
	if ( chains.size() != 1 || colliders.size() != 2 ) return;
	EXPECT_TRUE( chains[0].name == "hair" );
	EXPECT_TRUE( chains[0].bones.size() == 2 );
	if ( chains[0].bones.size() != 2 ) return;
	EXPECT_TRUE( chains[0].bones[0].node == "hair1" && chains[0].bones[1].node == "hair2" );
	EXPECT_NEAR( chains[0].bones[0].stiffness, 0.8f, 1.0e-6f );
	EXPECT_NEAR( chains[0].bones[1].stiffness, 0.4f, 1.0e-6f );
	EXPECT_NEAR( chains[0].bones[0].gravity, 0.2f, 1.0e-6f );
	EXPECT_NEAR( chains[0].bones[1].drag, 0.6f, 1.0e-6f );
	EXPECT_TRUE( colliders[1].shape == "capsule" && colliders[0].shape == "sphere" );
	EXPECT_NEAR( colliders[1].tail.y, -0.2f, 1.0e-6f );
	EXPECT_TRUE( chains[0].colliders.size() == 1 && chains[0].colliders[0] == colliders[1].name );
})

TEST(Vrm_AModelsSpringBonesRunOnItsNodesAndHangFromTheirHead, {
	Vrm model( R"({"VRM":{"secondaryAnimation":{"boneGroups":[{"stiffiness":0.2,"gravityPower":1.0,"gravityDir":{"x":0,"y":-1,"z":0},"dragForce":0.4,"hitRadius":0.0,"bones":[1],"colliderGroups":[]}],"colliderGroups":[]}}})" );
	auto& root = model.root;
	root.getComponent<limen::graph::DrawDefaults>().skinned = true;
	auto& rig = model.animator().rig;
	rig.stale = true;
	// hair already hangs down, gravity and stiffness hold it: it does not move
	for ( int i = 0; i < 120; ++i ) limen::animator::update( root, 1.0f / 60.0f );
	EXPECT_NEAR( limen::vector::norm( model.pose( 1 ).orientation - pod::Quaternion<>{ 0, 0, 0, 1 } ), 0.0f, 1.0e-3f );
	// head is turned about forward, hair swings and gravity brings it back down
	model.pose( 0 ).orientation = limen::quaternion::axisAngle( pod::Vector3f{ 0, 0, 1 }, 1.0f );
	for ( int i = 0; i < 6; ++i ) limen::animator::update( root, 1.0f / 60.0f );
	auto after = model.pose( 1 ).orientation;
	EXPECT_GT( limen::vector::norm( after - pod::Quaternion<>{ 0, 0, 0, 1 } ), 0.01f );
	EXPECT_TRUE( rig.groups.size() == 1 && rig.groups[0].bones.size() == 2 );
})
namespace {
	// a one-node model with the given gltf materials json
	struct Materials {
		limen::stl::string path;
		limen::graph::ImportContext import;
		Materials( const char* materials ) {
			path = FMT_FORMAT( "/tmp/uf_material_test_{}.gltf", (int) ( (size_t) this & 0xFFFFFF ) );
			std::ofstream( path.c_str() ) << FMT_FORMAT( R"({{"asset":{{"version":"2.0"}},"scene":0,"scenes":[{{"nodes":[0]}}],"nodes":[{{"name":"node"}}],"materials":{}}})", materials );
			ext::json::Value keys;
			keys["graph"]["exporter"]["enabled"] = false;
			import.layers = { limen::description::fromKeys( keys ) };
			ext::gltf::load( import, path );
		}
		~Materials() { std::remove( path.c_str() ); }
		pod::Material& operator[]( size_t i ) { return limen::graph::ofHolder<limen::graph::Resources>( import ).materials[import.model->materials[i]]; }
	};
}

TEST(Gltf_AMaterialHasWhatGoesThroughItAndWhatBendsItFromItsExtensions, {
	Materials model( R"([
		{"name":"glass","pbrMetallicRoughness":{"baseColorFactor":[0.9,0.95,1.0,1.0],"metallicFactor":0.0,"roughnessFactor":0.05},
			"extensions":{"KHR_materials_transmission":{"transmissionFactor":0.75},"KHR_materials_ior":{"ior":1.33},"KHR_materials_volume":{"thicknessFactor":0.2}}},
		{"name":"plain","pbrMetallicRoughness":{"baseColorFactor":[1,1,1,1]}},
		{"name":"mapped","extensions":{"KHR_materials_transmission":{"transmissionFactor":1.0,"transmissionTexture":{"index":0}}}},
		{"name":"tinted","emissiveFactor":[1.0,0.5,0.25],"extensions":{"KHR_materials_volume":{"thicknessFactor":0.5,"attenuationDistance":2.0,"attenuationColor":[0.5,0.25,1.0]},"KHR_materials_emissive_strength":{"emissiveStrength":10.0}}},
		{"name":"clear","extensions":{"KHR_materials_volume":{"thicknessFactor":0.5}}}])" );
	EXPECT_TRUE( model.import.model->materials.size() == 5 );
	if ( model.import.model->materials.size() != 5 ) return;
	// absorption per metre is -ln of the colour over the distance: half left at 2 m is ln 2 / 2; none without both
	EXPECT_NEAR( model[3].factorAbsorption.x, std::log( 2.0f ) / 2.0f, 1.0e-5f );
	EXPECT_NEAR( model[3].factorAbsorption.y, std::log( 4.0f ) / 2.0f, 1.0e-5f );
	EXPECT_NEAR( model[3].factorAbsorption.z, 0.0f, 1.0e-5f );
	EXPECT_NEAR( model[3].factorThickness, 0.5f, 1.0e-6f );
	EXPECT_NEAR( model[4].factorAbsorption.x + model[4].factorAbsorption.y + model[4].factorAbsorption.z, 0.0f, 1.0e-6f );
	EXPECT_NEAR( model[0].factorAbsorption.x, 0.0f, 1.0e-6f );
	// emission above one: colour times strength
	EXPECT_NEAR( model[3].colorEmissive.x, 10.0f, 1.0e-5f );
	EXPECT_NEAR( model[3].colorEmissive.y, 5.0f, 1.0e-5f );
	EXPECT_NEAR( model[3].colorEmissive.z, 2.5f, 1.0e-5f );
	EXPECT_NEAR( model[0].colorEmissive.x, 0.0f, 1.0e-6f );
	EXPECT_NEAR( model[0].factorTransmission, 0.75f, 1.0e-6f );
	EXPECT_NEAR( model[0].factorIor, 1.33f, 1.0e-6f );
	EXPECT_NEAR( model[0].factorThickness, 0.2f, 1.0e-6f );
	EXPECT_TRUE( model[0].indexTransmission == -1 );
	EXPECT_NEAR( model[1].factorTransmission, 0.0f, 1.0e-6f );
	EXPECT_NEAR( model[1].factorIor, 1.5f, 1.0e-6f );
	EXPECT_NEAR( model[1].factorThickness, 0.0f, 1.0e-6f );
	EXPECT_TRUE( model[2].indexTransmission == 0 );
})

// a part with no name, or one an earlier part of its kind has, is named by its kind and place; a node given by a matrix is placed by it
TEST(Gltf_AnUnnamedOrRepeatedPartIsNamedByItsPlaceAndANodesMatrixPlacesIt, {
	limen::graph::ImportContext import;
	const limen::stl::string path = FMT_FORMAT( "/tmp/uf_names_test_{}.gltf", (int) ( (size_t) &import & 0xFFFFFF ) );
	// turned a quarter about y, twice as big, at 1 2 3
	std::ofstream( path.c_str() ) << R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
		"nodes":[{"name":"placed","matrix":[0,0,-2,0, 0,2,0,0, 2,0,0,0, 1,2,3,1]}],
		"materials":[{},{},{"name":"brick"},{"name":"brick"}]})";
	ext::json::Value keys;
	keys["graph"]["exporter"]["enabled"] = false;
	keys["graph"]["renderer"]["invert"] = false;
	keys["graph"]["storage"]["own"] = true;
	import.layers = { limen::description::fromKeys( keys ) };
	ext::gltf::load( import, path );
	std::remove( path.c_str() );
	EXPECT_TRUE( import.model->materials == limen::stl::vector<limen::stl::string>( { "material/0", "material/1", "brick", "material/3" } ) );
	EXPECT_EQ( limen::graph::ofHolder<limen::graph::Resources>( import ).materials.map.size(), (size_t) 4 );
	EXPECT_TRUE( import.model->nodes.size() == 1 );
	if ( import.model->nodes.size() != 1 ) return;
	const auto local = limen::graph::localOf( import, 0 );
	EXPECT_NEAR( local.position.x, 1.0f, 1.0e-5f ); EXPECT_NEAR( local.position.y, 2.0f, 1.0e-5f ); EXPECT_NEAR( local.position.z, 3.0f, 1.0e-5f );
	EXPECT_NEAR( local.scale.x, 2.0f, 1.0e-5f ); EXPECT_NEAR( local.scale.y, 2.0f, 1.0e-5f ); EXPECT_NEAR( local.scale.z, 2.0f, 1.0e-5f );
	const auto x = limen::quaternion::rotate( local.orientation, pod::Vector3f{ 1, 0, 0 } );
	EXPECT_NEAR( x.x, 0.0f, 1.0e-5f ); EXPECT_NEAR( x.z, -1.0f, 1.0e-5f );
})

// a sampler's filter is its image's unless the graph's `renderer.filter` says one, and an image's own delta says over both; none said: linear
TEST(Gltf_ASamplersFilterIsItsImagesUnlessTheGraphOrTheImagesDeltaSaysOne, {
	const limen::stl::string path = FMT_FORMAT( "/tmp/uf_filter_test_{}.gltf", (int) ( (size_t) &path & 0xFFFFFF ) );
	const limen::stl::string png = "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNkYPhfDwAChwGA60e6kgAAAABJRU5ErkJggg==";
	std::ofstream( path.c_str() ) << limen::stl::string( R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[]}],"images":[{"name":"near","uri":")" ) + png
		+ R"("},{"name":"plain","uri":")" + png + R"("}],"samplers":[{"magFilter":9728,"minFilter":9728}],"textures":[{"source":0,"sampler":0},{"source":1}]})";
	const auto filterOf = [&]( const char* graph, const char* image ) -> int {
		limen::graph::ImportContext import;
		ext::json::Value keys;
		ext::json::decode( keys["graph"], limen::stl::string( graph ) );
		keys["graph"]["exporter"]["enabled"] = false;
		keys["graph"]["storage"]["own"] = true;
		keys["graph"]["stream"]["enabled"] = false;
		import.layers = { limen::description::fromKeys( keys ) };
		ext::gltf::load( import, path );
		limen::Object root;
		limen::graph::instantiate( import, root );
		const auto& images = limen::graph::ofHolder<limen::graph::Resources>( import ).images.map;
		const auto found = images.find( image );
		return found == images.end() ? -1 : (int) found->second.desc.filter;
	};
	const int nearest = (int) limen::renderer::TextureFilter::NEAREST, linear = (int) limen::renderer::TextureFilter::LINEAR;
	EXPECT_EQ( filterOf( "{}", "near" ), nearest );
	EXPECT_EQ( filterOf( "{}", "plain" ), linear );
	EXPECT_EQ( filterOf( R"({ "renderer": { "filter": "linear" } })", "near" ), linear );
	EXPECT_EQ( filterOf( R"({ "renderer": { "filter": "nearest" } })", "plain" ), nearest );
	EXPECT_EQ( filterOf( R"({ "renderer": { "filter": "linear" }, "images": { "0": { "filter": "nearest" } } })", "near" ), nearest );
	std::remove( path.c_str() );
})

// node extras are its description, material extras a delta; the description's deltas by id override them
TEST(Gltf_ANodesExtrasAreItsDescriptionAndAMaterialsAreItsDeltaUnderTheDescriptionsById, {
	limen::graph::ImportContext import;
	const limen::stl::string path = FMT_FORMAT( "/tmp/uf_extras_test_{}.gltf", (int) ( (size_t) &import & 0xFFFFFF ) );
	std::ofstream( path.c_str() ) << R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0,1]}],
		"nodes":[{"name":"crate","extras":{"physics":{"type":"obb","mass":10,"extent":[0.4,0.4,0.4]},"holdable":true}},{"name":"plain","extras":{"id":42}}],
		"materials":[{"name":"lamp","emissiveFactor":[1,1,1],"extras":{"emissive":[14,13,11,1],"fRoughness":0.25,"note":"not a field"}}]})";
	ext::json::Value keys;
	keys["graph"]["exporter"]["enabled"] = false;
	keys["graph"]["nodes"]["n0"]["metadata"]["physics"]["mass"] = 2; // by node id
	keys["graph"]["materials"]["0"]["fRoughness"] = 0.75;
	import.layers = { limen::description::fromKeys( keys ) };
	ext::gltf::load( import, path );
	std::remove( path.c_str() );
	EXPECT_TRUE( import.model->nodes.size() == 2 && import.model->materials.size() == 1 );
	if ( import.model->nodes.size() == 2 && import.model->materials.size() == 1 ) {
		const auto keysOf = []( const pod::Node& node ) { auto file = node.description ? limen::description::toJson( *node.description ) : ext::json::Value(); return ext::json::isObject( file ) && file.contains( "metadata" ) ? file["metadata"] : ext::json::object(); };
		EXPECT_EQ( keysOf( import.model->nodes[0] )["physics"]["type"].as<limen::stl::string>( "" ), limen::stl::string( "obb" ) );
		EXPECT_NEAR( keysOf( import.model->nodes[0] )["physics"]["extent"][1].as<float>( 0 ), 0.4f, 1.0e-6f );
		EXPECT_TRUE( keysOf( import.model->nodes[0] )["holdable"].as<bool>( false ) );
		EXPECT_FALSE( ext::json::isObject( keysOf( import.model->nodes[1] )["physics"] ) );
		// id: the extras' `id`, else the node index
		EXPECT_EQ( limen::graph::idOf( *import.model, 0 ), limen::stl::string( "n0" ) );
		EXPECT_EQ( limen::graph::idOf( *import.model, 1 ), limen::stl::string( "42" ) );
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
		auto& material = resources.materials[import.model->materials[0]];
		EXPECT_NEAR( material.colorEmissive.x, 14.0f, 1.0e-5f ); // extras' radiance overrides the factor
		EXPECT_NEAR( material.colorEmissive.w, 1.0f, 1.0e-6f );
		EXPECT_NEAR( material.factorRoughness, 0.25f, 1.0e-6f );
		// the description's delta overrides the extras
		if ( const auto* delta = limen::graph::materialDeltaOf( import, 0 ) ) limen::graph::applyMaterial( material, *delta, resources );
		EXPECT_NEAR( material.factorRoughness, 0.75f, 1.0e-6f );
		EXPECT_NEAR( material.colorEmissive.y, 13.0f, 1.0e-5f );
		limen::Object parent; // the instance root
		::instance( import, parent );
		limen::graph::makeSubtree( parent, 0, parent );
		EXPECT_TRUE( limen::graph::entityOf( parent, 0 ) != NULL );
		if ( auto* found = limen::graph::entityOf( parent, 0 ) ) {
			auto& entity = *found;
			EXPECT_NEAR( limen::description::jsonOf( entity, "physics.mass" ).as<float>( 0 ), 2.0f, 1.0e-6f );
			EXPECT_EQ( limen::description::jsonOf( entity, "physics.type" ).as<limen::stl::string>( "" ), limen::stl::string( "obb" ) );
		}
		for ( auto* child : limen::Entity::container_t( parent.getChildren() ) ) { parent.removeChild( *child ); delete (limen::Object*) child; }
	}
})

// skin joints outside the instanced scene are animator joints, parented as in the file, never entities
TEST(Gltf_ASkinsJointsOutsideItsSceneAreJointsOfItsAnimatorAndNotEntities, {
	limen::graph::ImportContext import;
	const limen::stl::string path = FMT_FORMAT( "/tmp/uf_joints_test_{}.gltf", (int) ( (size_t) &import & 0xFFFFFF ) );
	std::ofstream( path.c_str() ) << R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]},{"nodes":[1]}],
		"nodes":[{"name":"body","skin":0},{"name":"hip","translation":[0.0,1.0,0.0],"children":[2]},{"name":"knee","translation":[0.0,0.5,0.0]},{"name":"elsewhere"}],
		"skins":[{"name":"legs","joints":[1,2]}]})";
	ext::json::Value keys;
	keys["graph"]["exporter"]["enabled"] = false;
	import.layers = { limen::description::fromKeys( keys ) };
	ext::gltf::load( import, path );
	std::remove( path.c_str() );
	const auto& model = *import.model;
	EXPECT_TRUE( model.nodes.size() == 4 && model.root.children.size() == 1 );
	if ( model.nodes.size() != 4 || model.root.children.size() != 1 ) return;
	EXPECT_EQ( model.root.children[0], 0 );
	EXPECT_EQ( limen::graph::nameOf( model, 1 ), limen::stl::string( "hip" ) );
	EXPECT_EQ( limen::graph::nameOf( model, 2 ), limen::stl::string( "knee" ) );
	EXPECT_EQ( model.nodes[2].parent, 1 );
	EXPECT_EQ( model.nodes[1].parent, -1 );
	EXPECT_NEAR( limen::graph::localOf( model, 2 ).position.y, 0.5f, 1.0e-6f );
	EXPECT_EQ( limen::graph::nameOf( model, 3 ), limen::stl::string( "" ) ); // outside the scene and not a joint: not imported
	limen::Object root;
	::instance( import, root );
	auto* animator = limen::animator::build( root );
	auto* hip = limen::animator::jointOf( animator, 1 );
	auto* knee = limen::animator::jointOf( animator, 2 );
	EXPECT_TRUE( hip != NULL && knee != NULL );
	if ( !hip || !knee ) return;
	EXPECT_EQ( knee->name, limen::stl::string( "knee" ) );
	EXPECT_EQ( knee->parent, animator->jointOf[1] );
	EXPECT_NEAR( knee->rest.position.y, 0.5f, 1.0e-6f );
	EXPECT_NEAR( limen::matrix::multiply<float>( limen::animator::world( animator, 2 ), pod::Vector3f{ 0, 0, 0 }, 1.0f ).y, 1.5f, 1.0e-5f );
	// the scene's node is an entity, the joints are not
	for ( auto index : model.root.children ) limen::graph::makeSubtree( root, index, root );
	EXPECT_TRUE( limen::graph::entityOf( root, 0 ) != NULL );
	EXPECT_TRUE( limen::graph::entityOf( root, 1 ) == NULL && limen::graph::entityOf( root, 2 ) == NULL && limen::graph::entityOf( root, 3 ) == NULL );
	for ( auto* child : limen::Entity::container_t( root.getChildren() ) ) { root.removeChild( *child ); delete (limen::Object*) child; }
})
#endif
