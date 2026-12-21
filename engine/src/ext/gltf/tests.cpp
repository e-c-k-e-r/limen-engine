// the glTF loader and a VRM model's spring bones (`test Vrm`)
#include <uf/engine/description/description.h>
#include <uf/config.h>
#if UF_USE_GLTF
#include <uf/ext/gltf/gltf.h>
#include <uf/engine/animation/animator.h>
#include <uf/utils/tests/tests.h>
#include <fstream>

namespace {
	// an instance of what an import read, on a root, by hand: its model, where it was put, what it is said to be (as the loader's root has them)
	void instance( uf::graph::ImportContext& import, uf::Object& root ) {
		auto& origin = root.getComponent<uf::description::Origin>();
		for ( const auto& layer : import.layers ) { origin.over.emplace_back( layer.get() ); origin.own.emplace_back( layer ); }
		auto& instance = root.getComponent<uf::graph::Instance>();
		instance.model = import.model;
		instance.hold.home = &uf::graph::holderOf( import );
		instance.hold.alive = uf::graph::ofHolder<uf::graph::Resources>( import ).mutex;
	}
	struct Vrm {
		uf::stl::string path;
		uf::graph::ImportContext import;
		uf::Object root; // (its rig: its root's Animator's, as process gives it)
		Vrm( const char* extensions, int hairs = 2 ) {
			path = FMT_FORMAT( "/tmp/uf_vrm_test_{}.gltf", (int) ( (size_t) this & 0xFFFFFF ) );
			uf::stl::string nodes = R"({"name":"head","children":[1]})";
			for ( int i = 1; i <= hairs; ++i ) nodes += FMT_FORMAT( R"(,{{"name":"hair{}","translation":[0.0,-0.1,0.0]{}}})", i, i < hairs ? FMT_FORMAT( R"(,"children":[{}])", i + 1 ) : uf::stl::string( "" ) );
			std::ofstream( path.c_str() ) << FMT_FORMAT( R"({{"asset":{{"version":"2.0"}},"scene":0,"scenes":[{{"nodes":[0]}}],"nodes":[{}],"extensionsUsed":["VRM"],"extensions":{}}})", nodes, extensions );
			ext::json::Value said;
			said["graph"]["exporter"]["enabled"] = false;
			import.layers = { uf::description::fromKeys( said ) };
			ext::gltf::load( import, path );
			::instance( import, root );
			uf::animator::build( root );
		}
		~Vrm() { std::remove( path.c_str() ); }
		uf::Animator& animator() { return *uf::animator::of( root ); }
		pod::Transform<>& pose( int32_t node ) { return uf::animator::pose( &animator(), node ); }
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
	root.getComponent<uf::graph::DrawDefaults>().skinned = true;
	auto& rig = model.animator().rig;
	rig.stale = true;
	// hair already hangs down, gravity and stiffness hold it: it does not move
	for ( int i = 0; i < 120; ++i ) uf::graph::updateAnimation( root, 1.0f / 60.0f );
	EXPECT_NEAR( uf::vector::norm( model.pose( 1 ).orientation - pod::Quaternion<>{ 0, 0, 0, 1 } ), 0.0f, 1.0e-3f );
	// head is turned about forward, hair swings and gravity brings it back down
	model.pose( 0 ).orientation = uf::quaternion::axisAngle( pod::Vector3f{ 0, 0, 1 }, 1.0f );
	for ( int i = 0; i < 6; ++i ) uf::graph::updateAnimation( root, 1.0f / 60.0f );
	auto after = model.pose( 1 ).orientation;
	EXPECT_GT( uf::vector::norm( after - pod::Quaternion<>{ 0, 0, 0, 1 } ), 0.01f );
	EXPECT_TRUE( rig.groups.size() == 1 && rig.groups[0].bones.size() == 2 );
})
namespace {
	// a model of one node, with the materials that are given (glTF's JSON of them)
	struct Materials {
		uf::stl::string path;
		uf::graph::ImportContext graph;
		Materials( const char* materials ) {
			path = FMT_FORMAT( "/tmp/uf_material_test_{}.gltf", (int) ( (size_t) this & 0xFFFFFF ) );
			std::ofstream( path.c_str() ) << FMT_FORMAT( R"({{"asset":{{"version":"2.0"}},"scene":0,"scenes":[{{"nodes":[0]}}],"nodes":[{{"name":"node"}}],"materials":{}}})", materials );
			ext::json::Value said;
			said["graph"]["exporter"]["enabled"] = false;
			graph.layers = { uf::description::fromKeys( said ) };
			ext::gltf::load( graph, path );
		}
		~Materials() { std::remove( path.c_str() ); }
		pod::Material& operator[]( size_t i ) { return uf::graph::ofHolder<uf::graph::Resources>( graph ).materials[graph.model->materials[i]]; }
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
	EXPECT_TRUE( model.graph.model->materials.size() == 5 );
	if ( model.graph.model->materials.size() != 5 ) return;
	// absorption per metre is ln(left) over distance: a half in two metres is ln(2) / 2, none without a distance or colour taken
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

// a node's extras (Blender's custom properties) are its description (its metadata), a material's are said of it as a delta; what places the model says of
// them by their index is put over them as it is processed (`test Gltf`)
TEST(Gltf_ANodesExtrasAreItsDescriptionAndAMaterialsAreItsDeltaUnderWhatIsSaidById, {
	uf::graph::ImportContext graph;
	const uf::stl::string path = FMT_FORMAT( "/tmp/uf_extras_test_{}.gltf", (int) ( (size_t) &graph & 0xFFFFFF ) );
	std::ofstream( path.c_str() ) << R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0,1]}],
		"nodes":[{"name":"crate","extras":{"physics":{"type":"obb","mass":10,"extent":[0.4,0.4,0.4]},"holdable":true}},{"name":"plain","extras":{"id":42}}],
		"materials":[{"name":"lamp","emissiveFactor":[1,1,1],"extras":{"emissive":[14,13,11,1],"fRoughness":0.25,"note":"not a field"}}]})";
	ext::json::Value said;
	said["graph"]["exporter"]["enabled"] = false;
	said["graph"]["nodes"]["n0"]["metadata"]["physics"]["mass"] = 2; // (what places it: by its ID, its place where it says none)
	said["graph"]["materials"]["0"]["fRoughness"] = 0.75;
	graph.layers = { uf::description::fromKeys( said ) };
	ext::gltf::load( graph, path );
	std::remove( path.c_str() );
	EXPECT_TRUE( graph.model->nodes.size() == 2 && graph.model->materials.size() == 1 );
	if ( graph.model->nodes.size() == 2 && graph.model->materials.size() == 1 ) {
		const auto keysOf = []( const pod::Node& node ) { auto file = node.description ? uf::description::toJson( *node.description ) : ext::json::Value(); return ext::json::isObject( file ) && file.contains( "metadata" ) ? file["metadata"] : ext::json::object(); };
		EXPECT_EQ( keysOf( graph.model->nodes[0] )["physics"]["type"].as<uf::stl::string>( "" ), uf::stl::string( "obb" ) );
		EXPECT_NEAR( keysOf( graph.model->nodes[0] )["physics"]["extent"][1].as<float>( 0 ), 0.4f, 1.0e-6f );
		EXPECT_TRUE( keysOf( graph.model->nodes[0] )["holdable"].as<bool>( false ) );
		EXPECT_FALSE( ext::json::isObject( keysOf( graph.model->nodes[1] )["physics"] ) );
		// (its ID: its extras' `id`, else its place)
		EXPECT_EQ( uf::graph::idOf( *graph.model, 0 ), uf::stl::string( "n0" ) );
		EXPECT_EQ( uf::graph::idOf( *graph.model, 1 ), uf::stl::string( "42" ) );
		auto& resources = uf::graph::ofHolder<uf::graph::Resources>( graph );
		auto& material = resources.materials[graph.model->materials[0]];
		EXPECT_NEAR( material.colorEmissive.x, 14.0f, 1.0e-5f ); // (its extras' radiance, over its factor of one)
		EXPECT_NEAR( material.colorEmissive.w, 1.0f, 1.0e-6f );
		EXPECT_NEAR( material.factorRoughness, 0.25f, 1.0e-6f );
		// what places it, over them
		if ( const auto* delta = uf::graph::materialDeltaOf( graph, 0 ) ) uf::graph::applyMaterial( material, *delta, resources );
		EXPECT_NEAR( material.factorRoughness, 0.75f, 1.0e-6f );
		EXPECT_NEAR( material.colorEmissive.y, 13.0f, 1.0e-5f );
		uf::Object parent; // (the root of its instance)
		::instance( graph, parent );
		uf::graph::process( parent, 0, parent );
		EXPECT_TRUE( uf::graph::entityOf( parent, 0 ) != NULL );
		if ( auto* made = uf::graph::entityOf( parent, 0 ) ) {
			auto& entity = *made;
			EXPECT_NEAR( uf::description::jsonOf( entity, "physics.mass" ).as<float>( 0 ), 2.0f, 1.0e-6f );
			EXPECT_EQ( uf::description::jsonOf( entity, "physics.type" ).as<uf::stl::string>( "" ), uf::stl::string( "obb" ) );
		}
		for ( auto* child : uf::Entity::container_t( parent.getChildren() ) ) { parent.removeChild( *child ); delete (uf::Object*) child; }
	}
})
#endif
