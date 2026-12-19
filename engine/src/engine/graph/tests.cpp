#include <uf/engine/description/description.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/io/io.h>
#include <uf/utils/renderer/backend.h>
#include <uf/engine/gi/static.h>
#include <uf/engine/graph/visibility.h>
#include <uf/engine/graph/residency.h>
#include <uf/utils/math/physics/impl.h>
#include <uf/utils/time/time.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/tests/tests.h>
#include <uf/utils/io/vfs.h>
#include <filesystem>

#include "graph_internal.h"

#include <deque>
#include <cstring>

// a graph's settings are read from its description, all of them: what it does not say is the template's (entities/model.json), an older key read by its new
// name, a name in any case (`test GraphSettings`)
TEST(GraphSettings_AreReadFromItsDescriptionAndWhatItDoesNotSayIsTheTemplates, {
	pod::Graph graph;
	EXPECT_FALSE( uf::graph::skinned( graph ) );
	EXPECT_FALSE( graph.settings.debug.drawArmature );
	EXPECT_TRUE( graph.settings.renderer.render ); // (the template's)
	EXPECT_TRUE( graph.settings.lights.lightmap == uf::property::Toggle::AUTO );
	graph.metadata.deserialize( uf::stl::string( R"({ "renderer": { "skinned": true, "cull mode": "FRONT", "front face": "ccw" }, "debug": { "draw": { "armature": true } },
		"shaders": { "depth": { "fragmment": "/old/depth.spv" } }, "lights": { "lightmap": false }, "stream": { "enabled": true, "radius": 0 }, "animations": { "animation": "walk" } })" ) );
	graph.rig.stale = false;
	uf::graph::loadSettings( graph );
	EXPECT_TRUE( uf::graph::skinned( graph ) );
	EXPECT_TRUE( graph.settings.debug.drawArmature );
	EXPECT_TRUE( graph.settings.renderer.cull == uf::renderer::Cull::FRONT );
	EXPECT_EQ( graph.settings.renderer.frontFace, (uint8_t) pod::Graph::Settings::CCW );
	EXPECT_EQ( graph.settings.shaders.depth, uf::stl::string( "/old/depth.spv" ) );
	EXPECT_TRUE( graph.settings.lights.lightmap == uf::property::Toggle::OFF );
	EXPECT_TRUE( graph.settings.stream.said.enabled == uf::property::Toggle::ON );
	EXPECT_EQ( graph.settings.animations.said.animation, uf::stl::string( "walk" ) );
	EXPECT_TRUE( graph.rig.stale );
	// read again: what it does not say now is its default again
	graph.metadata.deserialize( uf::stl::string( R"({ "renderer": { "separate": true } })" ) );
	uf::graph::loadSettings( graph );
	EXPECT_FALSE( uf::graph::skinned( graph ) );
	EXPECT_TRUE( graph.settings.renderer.separate );
	EXPECT_EQ( graph.settings.shaders.depth, uf::stl::string( "/graph/depth/frag.spv" ) );
	EXPECT_TRUE( graph.settings.animations.said.animation.empty() );
})

// an older key is found by its new name's property, and written as its new name (the old one taken out) (`test GraphSettings`)
TEST(GraphSettings_AnOlderKeyIsTheSamePropertyAndIsWrittenByItsNewName, {
	const auto& table = pod::Graph::Settings::properties();
	const auto* property = table.find( "shaders.depth.fragmment" );
	EXPECT_TRUE( property && property == table.find( "shaders.depth.fragment" ) );
	pod::Graph::Settings settings;
	EXPECT_EQ( uf::property::set( table, &settings, "shaders.depth.fragmment", ext::json::Value( "/a.spv" ) ), uf::stl::string( "" ) );
	EXPECT_EQ( settings.shaders.depth, uf::stl::string( "/a.spv" ) );
	ext::json::Value said;
	said["shaders"]["depth"]["fragmment"] = "/b.spv";
	uf::property::save( table, &settings, said );
	EXPECT_EQ( said["shaders"]["depth"]["fragment"].as<uf::stl::string>( "" ), uf::stl::string( "/a.spv" ) );
	EXPECT_FALSE( said["shaders"]["depth"].contains( "fragmment" ) );
	// a toggle: true, false, or "auto", written as it was said
	EXPECT_EQ( uf::property::set( table, &settings, "lights.lightmap", ext::json::Value( true ) ), uf::stl::string( "" ) );
	EXPECT_TRUE( uf::property::get( table, &settings, "lights.lightmap" ).as<bool>( false ) );
	EXPECT_EQ( uf::property::set( table, &settings, "stream.enabled", ext::json::Value( "auto" ) ), uf::stl::string( "" ) );
	EXPECT_EQ( uf::property::get( table, &settings, "stream.enabled" ).as<uf::stl::string>( "" ), uf::stl::string( "auto" ) );
	EXPECT_FALSE( uf::property::set( table, &settings, "stream.enabled", ext::json::Value( "sometimes" ) ).empty() );
})

// an entity's graph's settings are its properties at their paths (`graph.renderer.skinned`), and what an export reads it again with is what its entity says with
// what was changed of them over it, not what its importer made (`test GraphSettings`)
TEST(GraphSettings_AnEntitysGraphIsSetByItsPropertysNameAndExportedWithTheChange, {
	uf::Object o;
	{ ext::json::Value said; ext::json::decode( said, uf::stl::string( R"({ "graph": { "renderer": { "cull mode": "front" } } })" ) ); uf::description::describe( o, said ); }
	auto& graph = o.getComponent<pod::Graph>();
	graph.metadata.deserialize( uf::stl::string( R"({ "renderer": { "cull mode": "front" }, "ik": [ { "name": "arm", "joints": [ "a", "b" ] } ] })" ) ); // (its importer's ik)
	uf::graph::loadSettings( graph );
	graph.rig.stale = false;
	EXPECT_EQ( uf::property::set( o, "graph.debug.draw.armature", ext::json::Value( true ) ), uf::stl::string( "" ) );
	EXPECT_TRUE( graph.settings.debug.drawArmature );
	EXPECT_EQ( uf::property::get( o, "graph.renderer.cull mode" ).as<uf::stl::string>( "" ), uf::stl::string( "front" ) );
	EXPECT_EQ( uf::property::set( o, "graph.animations.speed", ext::json::Value( 2.0 ) ), uf::stl::string( "" ) );
	EXPECT_NEAR( graph.settings.animations.said.speed, 2.0f, 1.0e-6f );
	EXPECT_EQ( uf::property::set( o, "graph.ik", ext::json::Value() ), uf::stl::string( "" ) ); // (its default: none)
	EXPECT_TRUE( graph.rig.stale );
	EXPECT_FALSE( uf::property::set( o, "graph.renderer.cull mode", ext::json::Value( "sideways" ) ).empty() );

	auto description = uf::graph::descriptionOf( o );
	EXPECT_TRUE( description["debug"]["draw"]["armature"].as<bool>( false ) );
	EXPECT_NEAR( description["animations"]["speed"].as<float>( 0.0f ), 2.0f, 1.0e-6f );
	EXPECT_EQ( description["renderer"]["cull mode"].as<uf::stl::string>( "" ), uf::stl::string( "front" ) );
	EXPECT_TRUE( description.contains( "ik" ) && ext::json::isNull( description["ik"] ) ); // (taken off: none, said)
})

namespace {
	// a graph with a storage of its own (update() asks for it)
	struct GraphHolder {
		pod::Graph::Storage storage;
		pod::Graph graph;
		GraphHolder() { graph.storage = &storage; }
	};
}

namespace {
	void settle( uf::Object& o ) { o.getComponent<uf::ObjectBehavior::Metadata>(); o.getComponent<pod::Transform<>>(); }
}

TEST(GraphIdle_AGraphThatIsNeitherAnimatedNorStreamedSleeps, {
	uf::Object o;
	GraphHolder holder;
	o.addComponent<pod::Graph>( holder.graph );
	settle( o );
	uf::ObjectBehavior::tick( o );
	EXPECT_TRUE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
})

TEST(GraphIdle_ASkinnedOrStreamedGraphKeepsTicking, {
	{
		uf::Object o;
		GraphHolder holder;
		holder.graph.settings.renderer.skinned = true;
		o.addComponent<pod::Graph>( holder.graph );
		settle( o );
		uf::ObjectBehavior::tick( o );
		EXPECT_FALSE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
	}
	{
		uf::Object o;
		GraphHolder holder;
		holder.graph.settings.stream.enabled = true;
		o.addComponent<pod::Graph>( holder.graph );
		settle( o );
		uf::ObjectBehavior::tick( o );
		EXPECT_FALSE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
	}
})

TEST(GraphIdle_ReallocatedBuffersKeepAGraphAwakeUntilTheyAreBound, {
	uf::Object o;
	GraphHolder holder;
	o.addComponent<pod::Graph>( holder.graph );
	settle( o );
	auto& graph = o.getComponent<pod::Graph>();
	graph.storage->shouldRebind = true;
	uf::ObjectBehavior::tick( o );
	EXPECT_FALSE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
	graph.storage->shouldRebind = false;
	uf::ObjectBehavior::tick( o );
	EXPECT_TRUE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
})

// posed skins and animations beside the queue (`test GraphPose`, `GraphPlayers`)
namespace {
	struct Creature {
		GraphHolder holder;
		pod::Graph& graph = holder.graph;
		pod::Skin* skin = NULL;
		Creature() {
			graph.settings.renderer.skinned = true;
			graph.nodes.resize( 3 );
			for ( int32_t i = 0; i < 3; ++i ) graph.nodes[i].index = i;
			graph.nodes[0].skin = 0; graph.nodes[0].object = 0;
			graph.nodes[1].parent = 0; graph.nodes[2].parent = 1;
			graph.nodes[2].transform.position = { 0, 1, 0 };
			graph.skins.emplace_back( "skin" );
			skin = &holder.storage.skins["skin"];
			skin->joints = { 1, 2 };
			pod::Transform<> rest;
			skin->inverseBindMatrices = { uf::matrix::identity(), {} };
			rest.position = { 0, 1, 0 };
			skin->inverseBindMatrices[1] = uf::matrix::inverse( uf::transform::model( rest ) );
		}
		// where a point goes through the joint
		pod::Vector3f through( size_t joint, const pod::Vector3f& point ) { return uf::matrix::multiply<float>( holder.storage.joints["0"][joint], point, 1.0f ); }
	};
}

TEST(GraphPose_ASkinThatIsNotPosedIsInItsBindPose, {
	Creature c;
	c.graph.nodes[2].transform.orientation = { 0, 0, std::sqrt( 0.5f ), std::sqrt( 0.5f ) };
	uf::graph::updateAnimation( c.graph, 0.0f );
	auto point = c.through( 1, { 0, 2, 0 } );
	EXPECT_NEAR( point.x, 0.0f, 1.0e-4f ); EXPECT_NEAR( point.y, 2.0f, 1.0e-4f );
})

TEST(GraphPose_APosedSkinMakesItsJointsOnceAndAgainWhenToldItMoved, {
	Creature c;
	c.skin->posed = true;
	c.graph.nodes[2].transform.orientation = { 0, 0, std::sqrt( 0.5f ), std::sqrt( 0.5f ) }; // a quarter turn about z
	uf::graph::updateAnimation( c.graph, 0.0f );
	auto point = c.through( 1, { 0, 2, 0 } );
	EXPECT_NEAR( point.x, -1.0f, 1.0e-4f ); EXPECT_NEAR( point.y, 1.0f, 1.0e-4f );
	EXPECT_TRUE( c.skin->settled );

	// a pose does not move: the joints are not made again for a node that was turned back
	c.graph.nodes[2].transform.orientation = { 0, 0, 0, 1 };
	uf::graph::updateAnimation( c.graph, 0.0f );
	point = c.through( 1, { 0, 2, 0 } );
	EXPECT_NEAR( point.x, -1.0f, 1.0e-4f );

	// until it is told
	c.skin->settled = false;
	uf::graph::updateAnimation( c.graph, 0.0f );
	point = c.through( 1, { 0, 2, 0 } );
	EXPECT_NEAR( point.x, 0.0f, 1.0e-4f ); EXPECT_NEAR( point.y, 2.0f, 1.0e-4f );
})

TEST(GraphAnimation_GraphsThatPlayTheSameAnimationEachGoThroughItAtItsOwnTimeAndNotAsManyTimesAsFast, {
	Creature a, b;
	a.holder.storage.skins = b.holder.storage.skins;
	b.graph.storage = &a.holder.storage;
	auto& animation = a.holder.storage.animations["clip"];
	animation.name = "clip"; animation.end = 1.0f;
	auto& sampler = animation.samplers.emplace_back();
	sampler.interpolator = "LINEAR"; sampler.inputs = { 0.0f, 1.0f };
	sampler.outputs = { pod::Vector4f{ 0, 0, 0, 1 }, pod::Vector4f{ 0, 0, std::sqrt( 0.5f ), std::sqrt( 0.5f ) } };
	auto& channel = animation.channels.emplace_back();
	channel.path = "rotation"; channel.node = 2; channel.sampler = 0;
	for ( auto* graph : { &a.graph, &b.graph } ) { graph->animations.emplace_back( "clip" ); graph->sequence.emplace( "clip" ); graph->settings.animations.loop = true; }
	for ( int i = 0; i < 15; ++i ) { uf::graph::updateAnimation( a.graph, 1.0f / 60.0f ); uf::graph::updateAnimation( b.graph, 1.0f / 60.0f ); }
	EXPECT_NEAR( a.graph.settings.animations.time, 0.25f, 1.0e-4f );
	EXPECT_NEAR( b.graph.settings.animations.time, 0.25f, 1.0e-4f );
})

TEST(GraphPlayers_AnAnimationPlaysOnTheNodesOfItsSkinAndLoops, {
	Creature c;
	c.skin->posed = true;
	auto& animation = c.holder.storage.animations["clip"];
	animation.name = "clip";
	animation.end = 1.0f;
	auto& sampler = animation.samplers.emplace_back();
	sampler.interpolator = "LINEAR";
	sampler.inputs = { 0.0f, 1.0f };
	sampler.outputs = { pod::Vector4f{ 0, 0, 0, 1 }, pod::Vector4f{ 0, 0, std::sqrt( 0.5f ), std::sqrt( 0.5f ) } }; // a quarter turn about z in a second
	auto& channel = animation.channels.emplace_back();
	channel.path = "rotation"; channel.node = 2; channel.sampler = 0;
	c.graph.animations.emplace_back( "clip" );
	auto& player = c.graph.players.emplace_back();
	player.name = "clip"; player.skin = 0; player.loop = true;

	// half way: an eighth of a turn, and the joints follow it
	uf::graph::updateAnimation( c.graph, 0.5f );
	EXPECT_NEAR( c.graph.nodes[2].transform.orientation.z, std::sin( 0.125f * 3.14159265f ), 1.0e-3f ); // a turn of 45 degrees: sin of half of it
	auto point = c.through( 1, { 0, 2, 0 } );
	EXPECT_NEAR( point.x, -std::sqrt( 0.5f ), 1.0e-3f ); EXPECT_NEAR( point.y, 1.0f + std::sqrt( 0.5f ), 1.0e-3f );

	// a second and a quarter in: it has started again, a quarter of the way along
	uf::graph::updateAnimation( c.graph, 0.75f );
	EXPECT_NEAR( c.graph.nodes[2].transform.orientation.z, std::sin( 0.0625f * 3.14159265f ), 1.0e-3f );

	// one that does not loop stays at its end
	player.loop = false;
	uf::graph::updateAnimation( c.graph, 5.0f );
	EXPECT_NEAR( c.graph.nodes[2].transform.orientation.z, std::sqrt( 0.5f ), 1.0e-3f );
})

TEST(GraphPose_AJointOfADeepChainIsWhereItsParentsPutIt, {
	GraphHolder holder;
	auto& graph = holder.graph;
	graph.settings.renderer.skinned = true;
	const int32_t count = 41;
	graph.nodes.resize( count );
	for ( int32_t i = 0; i < count; ++i ) {
		graph.nodes[i].index = i;
		graph.nodes[i].parent = i - 1;
		graph.nodes[i].transform.scale = { 1, 1, 1 };
		if ( i > 0 ) { graph.nodes[i].transform.reference = &graph.nodes[i - 1].transform; graph.nodes[i].transform.position = { 0, 0.1f, 0.01f * i }; }
	}
	graph.nodes[0].skin = 0; graph.nodes[0].object = 0;
	graph.skins.emplace_back( "skin" );
	auto& skin = holder.storage.skins["skin"];
	for ( int32_t i = 1; i < count; ++i ) {
		skin.joints.emplace_back( i );
		skin.inverseBindMatrices.emplace_back( uf::matrix::inverse( uf::transform::model( graph.nodes[i].transform ) ) );
	}
	graph.nodes[0].transform.position = { 1, 2, 3 };
	for ( int32_t i = 1; i < count; ++i ) graph.nodes[i].transform.orientation = uf::quaternion::axisAngle( pod::Vector3f{ std::sin( (float) i ), std::cos( (float) i ), 0.5f }, 0.04f * i );
	graph.sequence.emplace( "none" );
	holder.storage.animations["none"].end = 1.0f;
	uf::graph::updateAnimation( graph, 0.0f );
	const pod::Matrix4f inverseModel = uf::matrix::inverse( uf::transform::model( graph.nodes[0].transform ) );
	float worst = 0.0f;
	for ( int32_t i = 1; i < count; ++i ) {
		const pod::Matrix4f expected = inverseModel * uf::transform::model( graph.nodes[i].transform ) * skin.inverseBindMatrices[i - 1];
		const pod::Vector3f point = { 0.3f, -0.2f, 0.7f };
		const auto a = uf::matrix::multiply<float>( holder.storage.joints["0"][i - 1], point, 1.0f ), b = uf::matrix::multiply<float>( expected, point, 1.0f );
		worst = std::max( worst, uf::vector::norm( a - b ) );
	}
	EXPECT_LT( worst, 1.0e-3f );
	for ( auto& node : graph.nodes ) node.transform.reference = NULL;
})

TEST(GraphCache_AMaterialOfACacheFromBeforeTheTransmissionIsReadAsFarAsItWentAndTheRestAreTheDefaults, {
	// 80 bytes a material, caches from before transmission, ior and thickness
	constexpr size_t legacy = 80;
	pod::Material a, b;
	a.colorBase = { 0.5f, 0.25f, 0.125f, 1.0f }; a.factorMetallic = 0.3f; a.factorRoughness = 0.6f; a.indexAlbedo = 7; a.modeAlpha = 2; a.factorAlphaCutoff = 0.4f;
	b.colorEmissive = { 4.0f, 3.0f, 2.0f, 0.0f }; b.indexMetallicRoughness = 11; b.modeCull = 0; b.modeAlpha = 3;
	uf::stl::vector<uint8_t> bytes( 2 * legacy );
	std::memcpy( bytes.data(), &a, legacy );
	std::memcpy( bytes.data() + legacy, &b, legacy );
	auto materials = uf::graph::unpackMaterials( bytes.data(), bytes.size(), 2 );
	EXPECT_TRUE( materials.size() == 2 );
	if ( materials.size() != 2 ) return;
	EXPECT_NEAR( materials[0].colorBase.y, 0.25f, 1.0e-6f );
	EXPECT_NEAR( materials[0].factorMetallic, 0.3f, 1.0e-6f );
	EXPECT_NEAR( materials[0].factorAlphaCutoff, 0.4f, 1.0e-6f );
	EXPECT_TRUE( materials[0].indexAlbedo == 7 && materials[0].modeAlpha == 2 );
	EXPECT_NEAR( materials[1].colorEmissive.x, 4.0f, 1.0e-6f );
	EXPECT_TRUE( materials[1].indexMetallicRoughness == 11 && materials[1].modeCull == 0 && materials[1].modeAlpha == 3 );
	for ( auto& material : materials ) {
		EXPECT_NEAR( material.factorTransmission, 0.0f, 1.0e-6f );
		EXPECT_NEAR( material.factorIor, 1.5f, 1.0e-6f );
		EXPECT_NEAR( material.factorThickness, 0.0f, 1.0e-6f );
		EXPECT_TRUE( material.indexTransmission == -1 );
	}
	a.factorTransmission = 0.75f; a.factorIor = 1.33f; a.factorThickness = 0.2f; a.indexTransmission = 5;
	uf::stl::vector<uint8_t> whole( sizeof(pod::Material) );
	std::memcpy( whole.data(), &a, sizeof(pod::Material) );
	materials = uf::graph::unpackMaterials( whole.data(), whole.size(), 1 );
	EXPECT_TRUE( materials.size() == 1 && materials[0].indexTransmission == 5 );
	if ( materials.size() == 1 ) EXPECT_NEAR( materials[0].factorIor, 1.33f, 1.0e-6f );
	EXPECT_TRUE( uf::graph::unpackMaterials( bytes.data(), legacy - 1, 1 ).empty() );
	EXPECT_TRUE( uf::graph::unpackMaterials( bytes.data(), 0, 0 ).empty() );
	// (112 bytes a material, caches from before its masks: they are none, its mask texture none)
	constexpr size_t masked = 112;
	static_assert( offsetof( pod::Material, indexMask ) == masked, "a material's masks are after what a cache before them has" );
	a.indexMask = 4; a.maskTint = pod::Material::Mask::G;
	materials = uf::graph::unpackMaterials( whole.data(), masked, 1 );
	EXPECT_TRUE( materials.size() == 1 && materials[0].indexTransmission == 5 && materials[0].indexMask == -1 && materials[0].maskTint == pod::Material::Mask::NONE && materials[0].maskGlow == pod::Material::Mask::NONE );
	// (128 bytes, caches from before its blend: none)
	constexpr size_t blended = 128;
	static_assert( offsetof( pod::Material, indexBlendAlbedo ) == blended, "a material's blend is after what a cache before it has" );
	a.indexBlendAlbedo = 9;
	std::memcpy( whole.data(), &a, sizeof(pod::Material) );
	materials = uf::graph::unpackMaterials( whole.data(), blended, 1 );
	EXPECT_TRUE( materials.size() == 1 && materials[0].indexMask == 4 && materials[0].maskTint == pod::Material::Mask::G && materials[0].indexBlendAlbedo == -1 && materials[0].maskBlend == pod::Material::Mask::NONE );
})

// a graph's samplers are written to its cache as what they do, not as a backend's own struct, and read back the same (`test GraphCache`)
#if !UF_ENV_DREAMCAST
TEST(GraphCache_SamplersAreWrittenAsWhatTheyDoAndReadBackTheSame, {
	const uf::stl::string base = "user://cache/tests/graph-samplers"; // where caches go (absolute paths are given a scheme by what they hold); written over each run
	uf::io::mkdir( base );
	GraphHolder written;
	written.graph.name = base + "/model.gltf";
	auto& exporter = written.graph.metadata["exporter"]; // what entities/model.json gives every model
	exporter["pretty"] = false; exporter["encoding"] = "json"; exporter["compression"] = "none"; exporter["quantize"] = false; exporter["precision"] = 4;
	exporter["combined"] = false; exporter["encode buffers"] = true; exporter["unwrap"] = false; exporter["conversion"] = "";
	written.graph.samplers = { "pixels", "tiles" };
	auto& pixels = written.storage.samplers[ "pixels" ];
	pixels.min = pixels.mag = pod::TextureSampler::Filter::NEAREST;
	pixels.u = pixels.v = pixels.w = pod::TextureSampler::Address::CLAMP_TO_EDGE;
	auto& tiles = written.storage.samplers[ "tiles" ];
	tiles.u = pod::TextureSampler::Address::MIRRORED_REPEAT;
	tiles.v = pod::TextureSampler::Address::CLAMP_TO_EDGE;
	written.graph.exporter = uf::graph::exporterOf( written.graph.metadata ); // (as an import reads it as it starts)
	const auto path = uf::graph::save( written.graph, written.graph.name );

	GraphHolder read;
	uf::Serializer metadata;
	metadata["storage"]["own"] = true; // kept in the holder's storage, not handed to the scene's
	uf::graph::load( read.graph, path, metadata );
	EXPECT_EQ( read.graph.samplers.size(), size_t(2) );
	for ( size_t i = 0; i < read.graph.samplers.size() && i < 2; ++i ) {
		const auto& from = written.storage.samplers.map.at( written.graph.samplers[i] );
		const auto& to = read.storage.samplers.map.at( read.graph.samplers[i] );
		EXPECT_TRUE( to.min == from.min && to.mag == from.mag );
		EXPECT_TRUE( to.u == from.u && to.v == from.v && to.w == from.w );
	}
})

// an export says what its reading made of its settings (not what it was given: what loads it says that), and read again with what it was given its settings are
// what they were (`test GraphSettings`)
TEST(GraphSettings_AnExportSaysWhatItsReadingMadeAndIsReadBackTheSame, {
	const uf::stl::string base = "user://cache/tests/graph-settings";
	uf::io::mkdir( base );
	uf::Serializer given; // (an entity's: what loads it)
	given.deserialize( uf::stl::string( R"({ "key": "Model", "storage": { "own": true }, "renderer": { "skinned": true, "cull mode": "front" }, "animations": { "animation": "walk", "speed": 2 },
		"shaders": { "depth": { "fragmment": "/old/depth.spv" } }, "stream": { "enabled": false } })" ) );
	GraphHolder written;
	written.graph.name = base + "/model.gltf";
	written.graph.metadata = given;
	auto& exporter = written.graph.metadata["exporter"];
	exporter["pretty"] = false; exporter["encoding"] = "json"; exporter["compression"] = "none"; exporter["quantize"] = false; exporter["precision"] = 4;
	exporter["combined"] = false; exporter["encode buffers"] = true; exporter["unwrap"] = false; exporter["conversion"] = "";
	exporter["given"] = (const ext::json::Value&) given;
	// what its importer made of it, over what it was given
	written.graph.metadata["ik"][0]["name"] = "arm";
	written.graph.metadata["ik"][0]["joints"][0] = "shoulder"; written.graph.metadata["ik"][0]["joints"][1] = "elbow";
	written.graph.metadata["renderer"]["cull mode"] = "none";
	written.graph.metadata["lights"]["lightmap"] = false;
	written.graph.metadata["baking"]["enabled"] = false;
	uf::graph::loadSettings( written.graph );
	written.graph.exporter = uf::graph::exporterOf( written.graph.metadata ); // (as an import reads it as it starts)
	const auto path = uf::graph::save( written.graph, written.graph.name );

	uf::Serializer exported;
	exported.readFromFile( path );
	auto& said = exported["metadata"];
	EXPECT_TRUE( ext::json::isArray( said["ik"] ) && said["ik"].size() == 1 );
	EXPECT_EQ( said["renderer"]["cull mode"].as<uf::stl::string>( "" ), uf::stl::string( "none" ) );
	EXPECT_FALSE( said["lights"]["lightmap"].as<bool>( true ) );
	EXPECT_FALSE( said["renderer"].contains( "skinned" ) ); // (what loads it says it)
	EXPECT_FALSE( said.contains( "animations" ) );

	GraphHolder read;
	uf::graph::load( read.graph, path, given );
	const auto& table = pod::Graph::Settings::properties();
	for ( const auto& property : table.properties ) {
		const bool same = property.codec->equal( property.in( &written.graph.settings ), property.in( &read.graph.settings ) );
		if ( !same ) UF_MSG_ERROR( "{}: {} written, {} read", property.name, ext::json::encode( uf::property::get( table, &written.graph.settings, property.name ) ), ext::json::encode( uf::property::get( table, &read.graph.settings, property.name ) ) );
		EXPECT_TRUE( same );
	}
	EXPECT_EQ( read.graph.settings.shaders.depth, uf::stl::string( "/old/depth.spv" ) );
	EXPECT_TRUE( read.graph.settings.renderer.cull == uf::renderer::Cull::NONE );
})
#endif
// a node is made with what its description says of it by its ID (`nodes.<id>`: n<index> where its importer gave none) over what its importer made: its metadata member by member, its
// transform, or not at all (`ignore`); a tag by a node's exact name is read once as the same, under what is said by its index; a pattern is not read
// (`test GraphDeltas`)
TEST(GraphDeltas_ANodeIsMadeWithItsDeltaByItsIdAndAnOldTagByItsExactName, {
	GraphHolder held;
	auto& graph = held.graph;
	graph.name = "deltas";
	for ( const char* name : { "crate", "crate", "wall", "gone" } ) { auto& node = graph.nodes.emplace_back(); node.name = name; node.index = (int32_t) graph.nodes.size() - 1; }
	graph.nodes[0].metadata["physics"]["type"] = "obb"; // (its importer's)
	graph.nodes[0].metadata["physics"]["mass"] = 10;
	graph.metadata.deserialize( uf::stl::string( R"({ "nodes": { "n0": { "metadata": { "physics": { "mass": 5 } }, "transform": { "position": [ 1, 2, 3 ] } }, "n3": { "ignore": true } },
		"tags": { "crate": { "physics": { "type": "obb", "mass": 7 } }, "/^wall/": { "physics": { "type": "mesh" } } } })" ) );
	uf::graph::upgrade( graph );
	EXPECT_FALSE( graph.metadata.contains( "tags" ) );
	uf::Object parent;
	for ( int32_t i = 0; i < (int32_t) graph.nodes.size(); ++i ) uf::graph::process( graph, i, parent );
	const auto said = [&]( int32_t i, const char* name ) -> ext::json::Value { return graph.nodes[i].entity ? uf::description::said( *graph.nodes[i].entity, name ) : ext::json::Value(); };
	EXPECT_TRUE( graph.nodes[0].entity && graph.nodes[1].entity && graph.nodes[2].entity );
	EXPECT_TRUE( graph.nodes[3].entity == NULL ); // (taken out)
	if ( graph.nodes[0].entity && graph.nodes[1].entity && graph.nodes[2].entity ) {
		EXPECT_EQ( said( 0, "physics.type" ).as<uf::stl::string>( "" ), uf::stl::string( "obb" ) );
		EXPECT_NEAR( said( 0, "physics.mass" ).as<float>( 0 ), 5.0f, 1.0e-6f ); // (its index's over the tag's, over its importer's)
		EXPECT_NEAR( graph.nodes[0].entity->getComponent<pod::Transform<>>().position.y, 2.0f, 1.0e-6f );
		EXPECT_TRUE( graph.nodes[0].holding );
		EXPECT_NEAR( said( 1, "physics.mass" ).as<float>( 0 ), 7.0f, 1.0e-6f ); // (the tag's, by its name)
		EXPECT_FALSE( graph.nodes[1].holding );
		EXPECT_TRUE( ext::json::isNull( said( 2, "physics.type" ) ) ); // (a pattern's: not read)
	}
	for ( auto* child : uf::Entity::container_t( parent.getChildren() ) ) { parent.removeChild( *child ); delete (uf::Object*) child; }
})

// a map's export from before its importer took its entities' keys out: what the load read of them (a name, links, an ID, what links to it, a song's
// player, an ambient cube) said as the engine's as it is loaded, and the keys taken out; a room's box has no ID (`test GraphDeltas`)
TEST(GraphDeltas_AnOldMapExportsKeysAreSaidAsTheEnginesAndTakenOut, {
	pod::Graph graph;
	graph.name = "old";
	const auto add = [&]( const char* metadata ) { auto& node = graph.nodes.emplace_back(); node.metadata.deserialize( uf::stl::string( metadata ) ); node.name = "node"; return graph.nodes.size() - 1; };
	const auto source = add( R"({ "valve": { "classname": "func_wall", "targetname": "wall", "hammerid": 42, "ambient": [ [1,1,1], [1,1,1], [1,1,1], [1,1,1], [1,1,1], [1,1,1] ],
		"connections": [ { "output": "OnUser1", "target": "door", "input": "Open", "parameter": "", "delay": 0, "times": -1 } ] } })" );
	const auto object = add( R"({ "dark": { "id": 7, "connections": [ { "flavor": "SwitchLink", "target_node": "Door", "target_id": 8 }, { "flavor": "SwitchLink", "target_node": "Door", "target_id": 8 } ],
		"incoming_connections": [ { "flavor": "SwitchLink", "source_id": 9 } ] } })" );
	const auto song = add( R"({ "dark": { "mission song": "song02", "songs": { "song02": { "sections": [] } }, "music markers": [] } })" );
	const auto room = add( R"({ "dark": { "id": 100, "is_room": true }, "region": { "id": 3 } })" );
	const auto scripted = add( R"({ "music": { "song": "song02", "songs": {} }, "assets": [ "lua://dark/music.lua" ], "behaviors": [ "AudioEmitterBehavior" ] })" ); // (a song's export from before its player was the engine's)
	uf::graph::upgrade( graph );
	for ( const auto& node : graph.nodes ) EXPECT_FALSE( node.metadata.contains( "valve" ) || node.metadata.contains( "dark" ) );
	const auto& wall = graph.nodes[source].metadata;
	EXPECT_EQ( wall["io"]["name"].as<uf::stl::string>( "" ), uf::stl::string( "wall" ) );
	EXPECT_EQ( wall["io"]["id"].as<int>( 0 ), 42 );
	const auto outputs = uf::io::linksOf( wall["io"]["links"] );
	EXPECT_EQ( outputs.size(), (size_t) 1 );
	if ( !outputs.empty() ) { EXPECT_EQ( outputs[0].relation, uf::stl::string( "OnUser1" ) ); EXPECT_EQ( outputs[0].input, uf::stl::string( "Open" ) ); }
	EXPECT_EQ( wall["ambient"].size(), (size_t) 6 );
	EXPECT_EQ( uf::graph::idOf( graph, (int32_t) source ), uf::stl::string( "42" ) );
	const auto& dark = graph.nodes[object].metadata;
	EXPECT_EQ( dark["io"]["id"].as<int>( 0 ), 7 );
	const auto links = uf::io::linksOf( dark["io"]["links"] );
	EXPECT_EQ( links.size(), (size_t) 1 ); // (each once)
	if ( !links.empty() ) EXPECT_EQ( links[0].target, uf::stl::string( "#8" ) );
	const auto from = uf::io::linksOf( dark["io"]["from"] );
	EXPECT_EQ( from.size(), (size_t) 1 );
	if ( !from.empty() ) { EXPECT_EQ( from[0].relation, uf::stl::string( "SwitchLink" ) ); EXPECT_EQ( from[0].target, uf::stl::string( "#9" ) ); }
	const auto& music = graph.nodes[song].metadata;
	EXPECT_EQ( music["music"]["song"].as<uf::stl::string>( "" ), uf::stl::string( "song02" ) );
	EXPECT_TRUE( music["music"]["songs"].contains( "song02" ) );
	EXPECT_FALSE( music.contains( "assets" ) ); // (no script: the engine's song player)
	EXPECT_EQ( music["behaviors"][0].as<uf::stl::string>( "" ), uf::stl::string( "AudioEmitterBehavior" ) );
	EXPECT_EQ( music["behaviors"][1].as<uf::stl::string>( "" ), uf::stl::string( "SongBehavior" ) );
	const auto& played = graph.nodes[scripted].metadata;
	EXPECT_FALSE( played.contains( "assets" ) );
	EXPECT_EQ( played["behaviors"].size(), (size_t) 2 );
	EXPECT_EQ( played["behaviors"][1].as<uf::stl::string>( "" ), uf::stl::string( "SongBehavior" ) );
	EXPECT_FALSE( ext::json::isObject( graph.nodes[room].metadata["io"] ) );
	EXPECT_EQ( uf::graph::idOf( graph, (int32_t) room ), FMT_FORMAT( "n{}", room ) ); // (its place)
})

// what tags said is read as deltas by ID: of the nodes of the name (each), a material, an image, a mesh; what names nothing, a pattern and what is no longer
// read are said (`test GraphDeltas`)
TEST(GraphDeltas_TagsAreReadAsDeltasOfEachPartOfTheirNameAndWhatIsNotIsSaid, {
	pod::Graph graph;
	graph.nodes.resize( 3 );
	graph.nodes[0].name = "lamp"; graph.nodes[1].name = "post"; graph.nodes[2].name = "lamp";
	graph.materials = { "plain", "glow" };
	graph.images = { "glow" };
	graph.meshes = { "post" };
	ext::json::Value tags;
	ext::json::decode( tags, uf::stl::string( R"({ "lamp": { "light": { "power": 9 }, "transform": { "scale": [ 2, 2, 2 ] }, "bake": false },
		"glow": { "material": { "emissive": [ 4, 4, 4, 1 ] }, "renderer": { "filter": "nearest" } },
		"post": { "unwrap mesh": true, "lightmap scale": 2, "physics": { "type": "mesh" } },
		"/^l/": { "ignore": true }, "nothing": { "physics": { "type": "obb" } } })" ) );
	uf::stl::vector<uf::stl::string> notes;
	auto out = uf::graph::deltasOfTags( graph, tags, &notes );
	EXPECT_EQ( out["nodes"]["n0"]["metadata"]["light"]["power"].as<int>( 0 ), 9 );
	EXPECT_EQ( out["nodes"]["n2"]["metadata"]["light"]["power"].as<int>( 0 ), 9 );
	EXPECT_NEAR( out["nodes"]["n2"]["transform"]["scale"][0].as<float>( 0 ), 2.0f, 1.0e-6f );
	EXPECT_EQ( out["nodes"]["n1"]["metadata"]["physics"]["type"].as<uf::stl::string>( "" ), uf::stl::string( "mesh" ) );
	EXPECT_TRUE( out["meshes"]["0"]["unwrap"].as<bool>( false ) );
	EXPECT_NEAR( out["meshes"]["0"]["lightmap scale"].as<float>( 0 ), 2.0f, 1.0e-6f );
	EXPECT_NEAR( out["materials"]["1"]["emissive"][0].as<float>( 0 ), 4.0f, 1.0e-6f );
	EXPECT_FALSE( out["materials"].contains( "0" ) );
	EXPECT_EQ( out["images"]["0"]["filter"].as<uf::stl::string>( "" ), uf::stl::string( "nearest" ) );
	const auto noted = [&]( const char* part ) { return std::any_of( notes.begin(), notes.end(), [&]( const uf::stl::string& note ) { return note.find( part ) != uf::stl::string::npos; } ); };
	EXPECT_TRUE( noted( "tags./^l/: a pattern" ) );
	EXPECT_TRUE( noted( "tags.nothing: names nothing" ) );
	EXPECT_TRUE( noted( "tags.lamp.bake: no longer read" ) );
	EXPECT_EQ( notes.size(), size_t(3) );
})

// a material as a delta says it over what it is: its factors, colours, alpha mode by name or number, a texture by its key (`test GraphDeltas`)
TEST(GraphDeltas_AMaterialIsAsItsDeltaSaysOverWhatItIs, {
	pod::Graph::Storage storage;
	storage.textures["tex"].index = 3;
	pod::Material material;
	material.factorRoughness = 0.5f;
	material.colorBase = { 1, 1, 1, 1 };
	ext::json::Value delta;
	ext::json::decode( delta, uf::stl::string( R"({ "emissive": [ 2, 3, 4, 1 ], "fMetallic": 0.25, "modeAlpha": "blend", "iAlbedo": "tex", "iNormal": 5, "unknown": 1 })" ) );
	uf::graph::applyMaterial( material, delta, storage );
	EXPECT_NEAR( material.colorEmissive.y, 3.0f, 1.0e-6f );
	EXPECT_NEAR( material.factorMetallic, 0.25f, 1.0e-6f );
	EXPECT_NEAR( material.factorRoughness, 0.5f, 1.0e-6f ); // (not said: as it was)
	EXPECT_NEAR( material.colorBase.x, 1.0f, 1.0e-6f );
	EXPECT_TRUE( material.modeAlpha == pod::Material::AlphaMode::BLEND );
	EXPECT_TRUE( material.indexAlbedo == 3 && material.indexNormal == 5 );
	ext::json::Value number; number["modeAlpha"] = (int) pod::Material::AlphaMode::MASK;
	uf::graph::applyMaterial( material, number, storage );
	EXPECT_TRUE( material.modeAlpha == pod::Material::AlphaMode::MASK );
	uf::graph::applyMaterial( material, ext::json::Value(), storage ); // (none: as it is)
	EXPECT_TRUE( material.modeAlpha == pod::Material::AlphaMode::MASK );
	// (its mask texture and transmission's by key as the others, where its effects are by name or number)
	ext::json::Value masks;
	ext::json::decode( masks, uf::stl::string( R"({ "iMask": "tex", "iTransmission": "tex", "iBlendAlbedo": "tex", "mTint": "mask.g", "mReflection": "albedo.a", "mGlow": 4, "mBlend": "mask.b" })" ) );
	uf::graph::applyMaterial( material, masks, storage );
	EXPECT_TRUE( material.indexMask == 3 && material.indexTransmission == 3 && material.indexBlendAlbedo == 3 && material.maskBlend == pod::Material::Mask::B );
	EXPECT_TRUE( material.maskTint == pod::Material::Mask::G && material.maskReflection == pod::Material::Mask::ALBEDO_A && material.maskGlow == pod::Material::Mask::A );
	ext::json::Value wrong; wrong["mTint"] = "elsewhere";
	uf::graph::applyMaterial( material, wrong, storage );
	EXPECT_TRUE( material.maskTint == pod::Material::Mask::G ); // (a name of none: as it was)
	EXPECT_TRUE( uf::graph::maskFrom( uf::graph::maskName( pod::Material::Mask::NORMAL_A ) ) == pod::Material::Mask::NORMAL_A );
})

// what places a graph says of its parts by ID (`nodes`, `materials`) is not in its export (what loads it says them), and read again with it they are as
// said; its importer's (a node's extras) are in it (`test GraphDeltas`)
#if !UF_ENV_DREAMCAST
TEST(GraphDeltas_AnExportLeavesWhatIsSaidByIDToWhatLoadsItAndIsReadBackTheSame, {
	const uf::stl::string base = "user://cache/tests/graph-deltas";
	uf::io::mkdir( base );
	uf::Serializer given; // (an entity's: what loads it)
	given.deserialize( uf::stl::string( R"({ "storage": { "own": true }, "nodes": { "n1": { "metadata": { "physics": { "type": "sphere", "radius": 0.5 } }, "transform": { "position": [ 0, 1, 0 ] } } },
		"materials": { "0": { "emissive": [ 1, 2, 3, 1 ] } } })" ) );
	GraphHolder written;
	written.graph.name = base + "/model.gltf";
	written.graph.metadata = given;
	auto& exporter = written.graph.metadata["exporter"];
	exporter["pretty"] = false; exporter["encoding"] = "json"; exporter["compression"] = "none"; exporter["quantize"] = false; exporter["precision"] = 4;
	exporter["combined"] = false; exporter["encode buffers"] = true; exporter["unwrap"] = false; exporter["conversion"] = "";
	exporter["given"] = (const ext::json::Value&) given;
	for ( const char* name : { "box", "ball" } ) { auto& node = written.graph.nodes.emplace_back(); node.name = name; node.index = (int32_t) written.graph.nodes.size() - 1; }
	written.graph.nodes[0].metadata["physics"]["type"] = "obb"; // (its importer's: its extras)
	uf::graph::loadSettings( written.graph );
	written.graph.exporter = uf::graph::exporterOf( written.graph.metadata ); // (as an import reads it as it starts)
	const auto path = uf::graph::save( written.graph, written.graph.name );

	uf::Serializer exported;
	exported.readFromFile( path );
	EXPECT_FALSE( exported["metadata"].contains( "nodes" ) );
	EXPECT_FALSE( exported["metadata"].contains( "materials" ) );

	GraphHolder read;
	uf::graph::load( read.graph, path, given );
	EXPECT_EQ( read.graph.nodes.size(), size_t(2) );
	if ( read.graph.nodes.size() != 2 ) return;
	EXPECT_EQ( read.graph.nodes[0].metadata["physics"]["type"].as<uf::stl::string>( "" ), uf::stl::string( "obb" ) );
	const auto& ball = uf::graph::deltaOf( read.graph, "nodes", 1 );
	EXPECT_TRUE( ext::json::isObject( ball ) && ext::json::encode( ball ) == ext::json::encode( given["nodes"]["n1"] ) );
	const auto& material = uf::graph::deltaOf( read.graph, "materials", 0 );
	EXPECT_TRUE( ext::json::isObject( material ) && ext::json::encode( material ) == ext::json::encode( given["materials"]["0"] ) );
	EXPECT_TRUE( ext::json::isNull( uf::graph::deltaOf( read.graph, "nodes", 0 ) ) );
})
#endif

// how a source is read is what its description says, read once as its import starts: `exporter.unwrap` true, false or "meshes" (an older "tagged", or
// none, the same), `exporter.optimize` true, how, or not ("tagged"), a baker's resolution of two numbers its page's, a Source model's sequences all, one
// or a list (`test GraphImport`)
TEST(GraphImport_HowASourceIsReadIsWhatItsDescriptionSaysInItsOlderFormsToo, {
	const auto of = []( const char* text ) { ext::json::Value json; ext::json::decode( json, uf::stl::string( text ) ); return uf::graph::importerOf( json ); };
	using Importer = pod::Graph::Importer;
	EXPECT_EQ( of( R"({})" ).unwrap, (uint8_t) Importer::MESHES );
	EXPECT_EQ( of( R"({ "exporter": { "unwrap": true } })" ).unwrap, (uint8_t) Importer::ALL );
	EXPECT_EQ( of( R"({ "exporter": { "unwrap": false } })" ).unwrap, (uint8_t) Importer::NONE );
	EXPECT_EQ( of( R"({ "exporter": { "unwrap": "tagged" } })" ).unwrap, (uint8_t) Importer::MESHES );
	EXPECT_EQ( of( R"({ "exporter": { "unwrap": "meshes" } })" ).unwrap, (uint8_t) Importer::MESHES );
	EXPECT_FALSE( of( R"({ "exporter": { "optimize": "tagged" } })" ).optimize.enabled );
	EXPECT_FALSE( of( R"({ "exporter": { "optimize": false } })" ).optimize.enabled );
	{
		const auto all = of( R"({ "exporter": { "optimize": true } })" ).optimize;
		EXPECT_TRUE( all.enabled && all.level == SIZE_MAX && !all.lods );
		const auto how = of( R"({ "exporter": { "optimize": { "simplify": 0.5, "lods": true } } })" ).optimize;
		EXPECT_TRUE( how.enabled && how.lods );
		EXPECT_NEAR( how.simplify, 0.5f, 1.0e-6f );
	}
	EXPECT_EQ( of( R"({ "baking": { "resolution": 512 } })" ).page, 512u );
	EXPECT_EQ( of( R"({ "baking": { "resolution": [ 1024, 256 ] } })" ).page, 1024u );
	EXPECT_EQ( of( R"({})" ).page, 0u );
	const auto read = of( R"({ "baking": { "unwrapper": "xatlas", "unwrap": { "padding": 2, "angle": 30 }, "settings": { "maxIterations": 4, "bilinear": false } },
		"sanitizer": { "winding order": false, "normals": true }, "grid": { "epsilon": 0.001, "clip": false }, "debug": { "print": { "meshes": true }, "parent node transforms": false },
		"valve": { "lod": 2, "scale": 0.5, "body": 1, "skin": 3, "chunks": { "triangles": 100, "metres": 8 } }, "dark": { "creatures": { "idle": false } } })" );
	EXPECT_EQ( read.unwrapper, uf::stl::string( "xatlas" ) );
	EXPECT_EQ( read.unwrapping.padding, 2u );
	EXPECT_NEAR( read.unwrapping.angle, 30.0f, 1.0e-6f );
	EXPECT_EQ( read.xatlas.maxIterations, 4u );
	EXPECT_FALSE( read.xatlas.bilinear );
	EXPECT_TRUE( read.xatlas.rotateCharts ); // (not said: xatlas's own)
	EXPECT_TRUE( !read.sanitizer.windingOrder && read.sanitizer.normals && !read.sanitizer.tangents );
	EXPECT_TRUE( !read.grid.clip && read.grid.cleanup );
	EXPECT_NEAR( read.grid.epsilon, 0.001f, 1.0e-9f );
	EXPECT_TRUE( read.print.meshes && !read.print.images );
	EXPECT_FALSE( read.parented );
	EXPECT_TRUE( read.valve.lod == 2 && read.valve.body == 1 && read.valve.skin == 3 );
	EXPECT_NEAR( read.valve.scale, 0.5f, 1.0e-6f );
	EXPECT_TRUE( read.valve.chunkTriangles == 100u );
	EXPECT_FALSE( read.dark.idle );
	EXPECT_TRUE( uf::property::unsaid( of( R"({})" ).valve.scale ) ); // (the game's)
	EXPECT_TRUE( of( R"({ "valve": { "animations": true } })" ).valve.animations );
	EXPECT_TRUE( of( R"({ "valve": { "animations": "idle" } })" ).valve.sequences == uf::stl::vector<uf::stl::string>{ "idle" } );
	const auto listed = of( R"({ "valve": { "animations": [ "walk", "run" ] } })" ).valve;
	EXPECT_TRUE( !listed.animations && listed.sequences.size() == 2 && listed.sequences[1] == "run" );
})

// how a graph is written is what its description's `exporter` says (a compression of true or false the engine's or none); a scene's is the same table,
// what it says other than its defaults put over a graph's (`test GraphExport`)
TEST(GraphExport_HowItIsWrittenIsWhatItsDescriptionSaysAndAScenesIsTheSameTable, {
	ext::json::Value json;
	ext::json::decode( json, uf::stl::string( R"({ "exporter": { "enabled": true, "path": "out/model", "pack": true, "everything": false, "shared": "tex://shared",
		"compression": false, "precision": 4, "strips": false, "target": "pc", "encode buffers": true, "conversion": "", "quit": true } })" ) );
	const auto exporter = uf::graph::exporterOf( json );
	EXPECT_TRUE( exporter.enabled && exporter.pack && !exporter.strips );
	EXPECT_EQ( exporter.path, uf::stl::string( "out/model" ) );
	EXPECT_FALSE( exporter.everything );
	EXPECT_EQ( exporter.shared, uf::stl::string( "tex://shared" ) );
	EXPECT_EQ( exporter.compression, uf::stl::string( "none" ) );
	EXPECT_EQ( exporter.target, uf::stl::string( "pc" ) );
	EXPECT_EQ( exporter.precision, (uint8_t) 4 );
	ext::json::Value compressed; compressed["exporter"]["compression"] = true;
	EXPECT_EQ( uf::graph::exporterOf( compressed ).compression, uf::stl::string( "auto" ) );
	const auto none = uf::graph::exporterOf( ext::json::Value() );
	EXPECT_TRUE( !none.enabled && !none.pack && none.strips && none.everything && none.shared == "data://" && none.target == "both" );
	// (what a scene says of it, written as a delta: what an export is given over a graph's)
	uf::graph::Exporter scene;
	EXPECT_EQ( uf::property::set( uf::graph::Exporter::properties(), &scene, "exporter.everything", ext::json::Value( false ) ), uf::stl::string( "" ) );
	EXPECT_FALSE( uf::property::set( uf::graph::Exporter::properties(), &scene, "exporter.target", ext::json::Value( "nowhere" ) ).empty() );
	ext::json::Value said;
	uf::property::save( uf::graph::Exporter::properties(), &scene, said );
	EXPECT_TRUE( said["exporter"].size() == 1 && said["exporter"]["everything"].is<bool>() && !said["exporter"]["everything"].as<bool>() );
})

// what an importer made (its surfaces and their sounds, its sky, fog, cube maps, lightmaps, regions, chunks, navigation, a town's houses, its models' masses)
// is written into its export as its description's keys and read back the same; its description is left without them, and how it was read and
// written is not in it (`test GraphExport`)
#if !UF_ENV_DREAMCAST
TEST(GraphExport_WhatItsImporterMadeIsInItsExportAndIsReadBackTheSame, {
	const uf::stl::string base = "user://cache/tests/graph-made";
	uf::io::mkdir( base );
	GraphHolder written;
	written.graph.name = base + "/model.gltf";
	written.graph.exporter.encoding = "json"; written.graph.exporter.compression = "none";
	auto& made = written.graph.made;
	made.surfaces["floor"] = "metal";
	auto& step = made.sounds["metal"]["stepleft"];
	step.waves = { "snd://footstep/1.ogg" }; step.volume = { 0.5f, 0.75f }; step.pitch = { 0.9f, 1.1f };
	made.cubemaps = { "skybox/day" };
	made.sky.image = "skybox/day"; made.sky.fogged = true; made.sky.color = { 10, 20, 30 }; made.sky.start = 1; made.sky.end = 9;
	made.fog.said = true; made.fog.from = 2; made.fog.to = 40; made.fog.most = 0.5f; made.fog.color = { 0.25f, 0.5f, 1 };
	made.lightmaps["lightmap_atlas_0"] = 3;
	auto& region = made.regions.emplace_back();
	region.id = 4; region.bounded = true; region.min = { 0, 0, 0 }; region.max = { 1, 2, 3 }; region.visible = { { 0, 2 }, { 4, 4 } };
	auto& anchored = made.regions.emplace_back();
	anchored.id = 5; anchored.anchored = true; anchored.anchor = { 7, 8, 9 };
	made.chunks = { { 4 }, { 5, 6 } };
	made.models["crate.mdl"].mass = 25; made.models["crate.mdl"].surface = "wood"; made.models["crate.mdl"].centered = true; made.models["crate.mdl"].center = { 0, 0.5f, 0 };
	made.nav.mesh = "AAEC"; made.nav.build = 0.5f; made.nav.seeds = { { 1, 2, 3 } };
	made.nav.places.push_back( { "Plaza", { { 0, 0, 8, 8 } } } );
	auto& house = made.town.houses.emplace_back();
	house.name = "House 1"; house.position = { 1, 0, 1 }; house.door = { 1, 0, 3 }; house.yaw = 0.5f; house.furniture["bed"] = { 1.5f, 0, 0.5f };
	made.town.sky = "skybox/town";
	made.cache = "seed 1";
	written.graph.metadata["renderer"]["cull mode"] = "none"; // (its description's: kept)
	uf::graph::loadSettings( written.graph );
	const auto path = uf::graph::save( written.graph, written.graph.name );

	uf::Serializer exported;
	exported.readFromFile( path );
	auto& said = exported["metadata"];
	EXPECT_EQ( said["surfaces"]["floor"].as<uf::stl::string>( "" ), uf::stl::string( "metal" ) );
	EXPECT_TRUE( ext::json::isArray( said["regions"] ) && said["regions"].size() == 2 );
	EXPECT_EQ( said["valve"]["models"]["crate.mdl"]["surfaceprop"].as<uf::stl::string>( "" ), uf::stl::string( "wood" ) );
	EXPECT_FALSE( said.contains( "exporter" ) );
	EXPECT_FALSE( said.contains( "buffers" ) );
	EXPECT_FALSE( said.contains( "offsets" ) );

	GraphHolder read;
	uf::Serializer metadata;
	metadata["storage"]["own"] = true;
	uf::graph::load( read.graph, path, metadata );
	const auto& back = read.graph.made;
	EXPECT_EQ( back.surfaces.size(), size_t(1) );
	EXPECT_EQ( back.surfaces.count( "floor" ) ? back.surfaces.at( "floor" ) : uf::stl::string(), uf::stl::string( "metal" ) );
	EXPECT_TRUE( back.sounds.count( "metal" ) && back.sounds.at( "metal" ).count( "stepleft" ) );
	if ( back.sounds.count( "metal" ) && back.sounds.at( "metal" ).count( "stepleft" ) ) {
		const auto& sound = back.sounds.at( "metal" ).at( "stepleft" );
		EXPECT_TRUE( sound.waves == step.waves );
		EXPECT_NEAR( sound.volume.y, 0.75f, 1.0e-6f );
		EXPECT_NEAR( sound.pitch.x, 0.9f, 1.0e-6f );
	}
	EXPECT_TRUE( back.cubemaps == made.cubemaps );
	EXPECT_TRUE( back.sky.image == "skybox/day" && back.sky.fogged && back.sky.end == 9.0f && back.sky.color.y == 20.0f );
	EXPECT_TRUE( back.fog.said && back.fog.to == 40.0f && back.fog.most == 0.5f && back.fog.color.z == 1.0f );
	EXPECT_TRUE( back.lightmaps.count( "lightmap_atlas_0" ) && back.lightmaps.at( "lightmap_atlas_0" ) == 3 );
	EXPECT_EQ( back.regions.size(), size_t(2) );
	if ( back.regions.size() == 2 ) {
		EXPECT_TRUE( back.regions[0].id == 4 && back.regions[0].bounded && !back.regions[0].anchored && back.regions[0].max.z == 3.0f );
		EXPECT_TRUE( back.regions[0].visible.size() == 2 && back.regions[0].visible[0].second == 2 && back.regions[0].visible[1].first == 4 );
		EXPECT_TRUE( back.regions[1].id == 5 && !back.regions[1].bounded && back.regions[1].anchored && back.regions[1].anchor.x == 7.0f );
	}
	EXPECT_TRUE( back.chunks == made.chunks );
	EXPECT_TRUE( back.models.count( "crate.mdl" ) && back.models.at( "crate.mdl" ).mass == 25.0f && back.models.at( "crate.mdl" ).centered && back.models.at( "crate.mdl" ).center.y == 0.5f );
	EXPECT_TRUE( back.nav.mesh == "AAEC" && back.nav.build == 0.5f && back.nav.seeds.size() == 1 && back.nav.places.size() == 1 && back.nav.places[0].rects[0].z == 8.0f );
	EXPECT_TRUE( back.town.houses.size() == 1 && back.town.houses[0].name == "House 1" && back.town.houses[0].furniture.count( "bed" ) && back.town.sky == "skybox/town" );
	EXPECT_EQ( back.cache, uf::stl::string( "seed 1" ) );
	for ( const char* key : { "surfaces", "sounds", "cubemaps", "fog", "lightmaps", "regions", "chunks", "town", "sky", "valve", "nav", "gi" } ) EXPECT_FALSE( read.graph.metadata.contains( key ) );
	EXPECT_TRUE( read.graph.settings.renderer.cull == uf::renderer::Cull::NONE );
})
#endif
// whose variants an export has (`exporter.target`): both, the PC's (no Dreamcast images), the Dreamcast's (an image only as the Dreamcast's, where it has one)
// (`test GraphExport`)
#if !UF_ENV_DREAMCAST
TEST(GraphExport_ItsTargetSaysWhoseVariantsItHas, {
	for ( const char* target : { "both", "pc", "dreamcast" } ) {
		const uf::stl::string base = uf::stl::string( "user://cache/tests/graph-target/" ) + target;
		uf::io::mkdir( base );
		GraphHolder written;
		written.graph.name = base + "/model.gltf";
		written.graph.exporter.encoding = "json"; written.graph.exporter.compression = "none"; written.graph.exporter.target = target;
		uf::stl::vector<uint8_t> pixels( 8 * 8 * 4, 200 );
		written.graph.images = { "checker" };
		written.storage.images["checker"].data.loadFromBuffer( pixels, { 8, 8 }, 8, 4 );
		const auto path = uf::graph::save( written.graph, written.graph.name );
		uf::Serializer exported;
		exported.readFromFile( path );
		EXPECT_EQ( exported["images"].size(), size_t(1) );
		if ( exported["images"].size() != 1 ) continue;
		const auto& image = exported["images"][0];
		const bool own = image.contains( "filename" ), dreamcast = image.contains( "dtex" );
		if ( uf::stl::string( target ) == "pc" ) EXPECT_TRUE( own && !dreamcast );
	#if UF_USE_DC_TEXCONV
		if ( uf::stl::string( target ) == "both" ) EXPECT_TRUE( own && dreamcast );
		if ( uf::stl::string( target ) == "dreamcast" ) EXPECT_TRUE( !own && dreamcast );
	#endif
	}
})
#endif
// a collision model is read back with its draws: its views are made of them once they are read, not of the zeros there before (a body's BVH is built
// from its views; one of none asserted)
#if !UF_ENV_DREAMCAST
TEST(GraphCache_ACollisionModelIsReadBackWithItsDraws, {
	const uf::stl::string base = "user://cache/tests/graph-colliders";
	uf::io::mkdir( base );
	GraphHolder written;
	written.graph.name = base + "/model.gltf";
	auto& exporter = written.graph.metadata["exporter"];
	exporter["pretty"] = false; exporter["encoding"] = "json"; exporter["compression"] = "none"; exporter["quantize"] = false; exporter["precision"] = 4;
	exporter["combined"] = false; exporter["encode buffers"] = true; exporter["unwrap"] = false; exporter["conversion"] = "";
	const auto name = uf::graph::colliderNameOf( "crate" );
	auto& collider = written.storage.meshes[name];
	collider.bindIndirect<pod::DrawCommand>();
	collider.bind<pod::Vertex_3F, uint32_t>();
	collider.insertVertices<pod::Vertex_3F>( { { pod::Vector3f{ 0, 0, 0 } }, { pod::Vector3f{ 1, 0, 0 } }, { pod::Vector3f{ 1, 0, 1 } }, { pod::Vector3f{ 0, 0, 1 } } } );
	collider.insertIndices<uint32_t>( { 0, 1, 2, 2, 3, 0 } );
	pod::DrawCommand command = {};
	command.indices = 6; command.instances = 1; command.vertices = 4;
	collider.insertIndirect( command );
	collider.updateDescriptor();
	written.graph.colliders = { name };
	written.graph.exporter = uf::graph::exporterOf( written.graph.metadata ); // (as an import reads it as it starts)
	const auto path = uf::graph::save( written.graph, written.graph.name );

	GraphHolder read;
	uf::Serializer metadata;
	metadata["storage"]["own"] = true;
	uf::graph::load( read.graph, path, metadata );
	EXPECT_EQ( read.graph.colliders.size(), size_t(1) );
	if ( read.graph.colliders.size() == 1 ) {
		const auto& mesh = read.storage.meshes.map.at( read.graph.colliders[0] );
		EXPECT_EQ( mesh.buffer_views.size(), size_t(1) );
		if ( mesh.buffer_views.size() == 1 ) {
			EXPECT_EQ( mesh.buffer_views[0].index.count, size_t(6) );
			EXPECT_EQ( mesh.buffer_views[0].vertex.count, size_t(4) );
		}
	}
})
#endif
// a graph written with not everything packed (exporter.everything off) refers to each by its path, where it is a pack of its own, and is read
// back from there: the material under its path, its albedo as an image of the graph under `<path>#albedo` (`test GraphCache`)
#if !UF_ENV_DREAMCAST
TEST(GraphCache_MaterialsWrittenApartAreReadFromWhereTheyAre, {
	const uf::stl::string base = "user://cache/tests/graph-materials";
	uf::io::mkdir( base );
	GraphHolder written;
	written.graph.name = base + "/model.gltf";
	auto& exporter = written.graph.metadata["exporter"];
	exporter["pretty"] = false; exporter["encoding"] = "json"; exporter["compression"] = "none"; exporter["quantize"] = false; exporter["precision"] = 4;
	exporter["combined"] = false; exporter["encode buffers"] = true; exporter["unwrap"] = false; exporter["conversion"] = "";
	exporter["everything"] = false; exporter["shared"] = base;

	uf::stl::vector<uint8_t> pixels( 4 * 4 * 4, 200 );
	written.graph.images = { "checker" };
	written.storage.images["checker"].data.loadFromBuffer( pixels, { 4, 4 }, 8, 4 );
	written.graph.textures = { "checker" };
	written.storage.textures["checker"].index = 0;
	written.graph.materials = { "painted", "plain" };
	auto& painted = written.storage.materials["painted"];
	painted.colorBase = { 1, 0.5f, 0.25f, 1 }; painted.factorRoughness = 0.3f; painted.indexAlbedo = 0;
	auto& plain = written.storage.materials["plain"];
	plain.colorBase = { 0, 1, 0, 1 };
	written.graph.exporter = uf::graph::exporterOf( written.graph.metadata ); // (as an import reads it as it starts)
	const auto path = uf::graph::save( written.graph, written.graph.name );

	const uf::stl::string paintedPath = base + "/materials/model/painted.pack";
	EXPECT_TRUE( uf::io::exists( paintedPath + "/material.bin" ) );
	EXPECT_TRUE( uf::io::exists( paintedPath + "/albedo.png" ) );
	EXPECT_FALSE( uf::io::exists( base + "/materials/model/plain.pack/albedo.png" ) );
	EXPECT_FALSE( uf::io::exists( base + "/model/image.0.png" ) ); // (the image is the material's only: the graph's entry for it is where it is)

	GraphHolder read;
	uf::Serializer metadata;
	metadata["storage"]["own"] = true;
	uf::graph::load( read.graph, path, metadata );
	EXPECT_EQ( read.graph.materials.size(), size_t(2) );
	if ( read.graph.materials.size() == 2 ) {
		EXPECT_TRUE( read.graph.materials[0] == paintedPath );
		const auto& material = read.storage.materials.map.at( read.graph.materials[0] );
		EXPECT_NEAR( material.factorRoughness, 0.3f, 1.0e-6f );
		EXPECT_TRUE( 0 <= material.indexAlbedo && material.indexAlbedo < (int32_t) read.graph.textures.size() );
		if ( 0 <= material.indexAlbedo && material.indexAlbedo < (int32_t) read.graph.textures.size() ) {
			EXPECT_TRUE( read.graph.textures[material.indexAlbedo] == paintedPath + "#albedo" );
			const auto& texture = read.storage.textures.map.at( read.graph.textures[material.indexAlbedo] );
			EXPECT_TRUE( 0 <= texture.index && texture.index < (int32_t) read.graph.images.size() && read.graph.images[texture.index] == paintedPath + "#albedo" );
		}
		const auto& other = read.storage.materials.map.at( read.graph.materials[1] );
		EXPECT_TRUE( other.indexAlbedo == -1 && other.colorBase.y == 1.0f );
		EXPECT_EQ( read.storage.materials.map.count( "painted" ), size_t(0) ); // (the copy the graph had is not kept beside it)
		EXPECT_EQ( (size_t) std::count( read.graph.images.begin(), read.graph.images.end(), paintedPath + "#albedo" ), size_t(1) ); // (read once)
		EXPECT_EQ( read.graph.images.size(), size_t(1) );
	}
})
#endif
// a skin that more than one node has is written once per node by the cache's writer so its name repeats
// it is read once, and what is queued to read into its matrices is read into the ones it has (`test GraphCache`)
TEST(GraphCache_ASkinWhoseNameRepeatsIsReadOnceAndWhatIsQueuedForItsMatricesIsReadIntoTheOnesItHas, {
	pod::Graph graph;
	graph.name = "scene://cache/graph.json";
	graph.storage = new pod::Graph::Storage();
	ext::json::Value skins;
	const char* names[] = { "corpse", "shotgun", "corpse", "corpse", "shotgun" };
	for ( size_t i = 0; i < 5; ++i ) {
		auto& entry = skins[i];
		entry["name"] = names[i];
		entry["joints"][0] = int( i ); entry["joints"][1] = int( i ) + 1;
		entry["inverseBindMatrices"]["buffer"] = "skins.bin";
		entry["inverseBindMatrices"]["count"] = 2;
		entry["inverseBindMatrices"]["offset"] = int( i * 128 );
		entry["inverseBindMatrices"]["length"] = 128;
	}
	graphdetail::decodeSkins( skins, graph, "k:" );

	auto& storage = uf::graph::getStorage( graph );
	EXPECT_EQ( graph.skins.size(), size_t(5) );
	EXPECT_EQ( storage.skins.live(), size_t(2) );
	for ( size_t i = 0; i < graph.skins.size(); ++i ) EXPECT_EQ( graph.skins[i], uf::stl::string( "k:" ) + names[i] );
	// what is queued is for the matrices that the skins have: nothing is read into what was freed
	size_t queued = 0, aimed = 0;
	for ( auto& pair : graph.streams.queue ) for ( auto& read : pair.second ) {
		++queued;
		for ( auto& name : { "k:corpse", "k:shotgun" } ) if ( read.dest == (uint8_t*) storage.skins.map.at( name ).inverseBindMatrices.data() ) ++aimed;
	}
	EXPECT_EQ( queued, size_t(2) );
	EXPECT_EQ( aimed, queued );
	EXPECT_EQ( storage.skins.map.at( "k:corpse" ).inverseBindMatrices.size(), size_t(2) );
	delete graph.storage; graph.storage = NULL;
})

// places in a storage are what shaders are told, giving one back leaves a hole
namespace {
	size_t addObject( pod::Graph::Storage& storage ) {
		const size_t id = graphdetail::allocateObjectID( storage );
		const auto key = graphdetail::keyedID( id );
		storage.entities.place( id, key ) = nullptr;
		storage.objects.place( id, key ).color = { float(id), 0, 0, 0 };
		return id;
	}
	void releaseObject( pod::Graph::Storage& storage, size_t id ) {
		storage.entities.erase( graphdetail::keyedID( id ) );
		storage.objects.erase( graphdetail::keyedID( id ) );
	}
}

TEST(GraphSlots_AnObjectIsPutWhereTheOneThatWasReleasedWas, {
	pod::Graph::Storage storage;
	for ( size_t i = 0; i < 4; ++i ) EXPECT_EQ( addObject( storage ), i );
	releaseObject( storage, 1 );
	EXPECT_EQ( storage.objects.keys.size(), size_t(4) );
	EXPECT_EQ( storage.objects.indices[graphdetail::keyedID( 2 )], size_t(2) );
	EXPECT_EQ( storage.objects.map[graphdetail::keyedID( 2 )].color.x, 2.0f );
	EXPECT_EQ( storage.entities.keys.size(), storage.objects.keys.size() );
	// the next is the number that was given back, and the one after that is the end
	EXPECT_EQ( addObject( storage ), size_t(1) );
	EXPECT_EQ( storage.objects.keys[1], graphdetail::keyedID( 1 ) );
	EXPECT_FALSE( storage.objects.isHole( 1 ) );
	EXPECT_EQ( storage.objects.map[graphdetail::keyedID( 1 )].color.x, 1.0f );
	EXPECT_EQ( addObject( storage ), size_t(4) );
	EXPECT_EQ( storage.objects.live(), size_t(5) );
})

TEST(GraphSlots_TheObjectsOfAHoleAreAnEmptyOneNothingDrawsFrom, {
	pod::Graph::Storage storage;
	for ( size_t i = 0; i < 3; ++i ) addObject( storage );
	releaseObject( storage, 1 );
	size_t entities = 0, objects = 0;
	for ( auto& key : storage.objects.keys ) {
		++objects;
		if ( storage.entities.map[key] ) ++entities;
	}
	EXPECT_EQ( objects, size_t(3) );
	EXPECT_EQ( entities, size_t(0) );
	EXPECT_EQ( storage.objects.flatten().size(), size_t(3) );
})

TEST(GraphSlots_TheJointsAfterAReleasedSkinStayWhereTheyWere, {
	pod::Graph::Storage storage;
	storage.joints["0"] = uf::stl::vector<pod::Matrix4f>( 3, uf::matrix::identity() );
	storage.joints["1"] = uf::stl::vector<pod::Matrix4f>( 2, uf::matrix::identity() );
	storage.joints["2"] = uf::stl::vector<pod::Matrix4f>( 4, uf::matrix::identity() );
	EXPECT_EQ( graphdetail::allocateJointID( storage, "2" ), size_t(5) );
	storage.joints.erase( "1", uf::stl::vector<pod::Matrix4f>( 2, uf::matrix::identity() ) );
	EXPECT_EQ( graphdetail::allocateJointID( storage, "2" ), size_t(5) );
	EXPECT_EQ( graphdetail::allocateJointID( storage, "3" ), size_t(9) );
	storage.joints["3"] = uf::stl::vector<pod::Matrix4f>( 1, uf::matrix::identity() );
	EXPECT_EQ( storage.joints.indices["3"], size_t(3) );
	EXPECT_TRUE( storage.joints.isHole( 1 ) );
})

TEST(GraphSlots_AMaterialIsPutInTheRoomOfOneThatWasErased, {
	pod::Graph::Storage storage;
	storage.materials["a"].factorMetallic = 0.1f;
	storage.materials["b"].factorMetallic = 0.2f;
	storage.materials["c"].factorMetallic = 0.3f;
	storage.materials.erase( "b" );
	EXPECT_EQ( storage.materials.indices["c"], size_t(2) );
	EXPECT_EQ( storage.materials.map[storage.materials.keys[2]].factorMetallic, 0.3f );
	EXPECT_EQ( storage.materials.id( "d" ), size_t(1) );
	EXPECT_EQ( storage.materials.keys.size(), size_t(3) );
})

// A graph given back to its storage (`test GraphRelease`)
namespace {
	struct Fixture {
		pod::Graph::Storage storage;
		// an object is not made with new, a deque keeps them in place
		std::deque<uf::Object> entities;
		~Fixture() { graphdetail::forgetPending( storage ); }
	};
	// what a loader leaves of a graph (names, in a storage of its own, put into the scene's) and what process makes of it: objects and their instances in the draw of its mesh
	void make( Fixture& f, pod::Graph& graph, const uf::stl::string& model, size_t objects, size_t joints = 0 ) {
		pod::Graph::Storage loaded;
		loaded.meshes[model];
		loaded.primitives[model].resize( 2 );
		loaded.materials[model + ".mat"].factorMetallic = 0.5f;
		loaded.images[model + ".png"];
		uf::graph::import( f.storage, loaded );
		graph.name = model;
		graph.meshes = { model }; graph.primitives = { model }; graph.materials = { model + ".mat" }; graph.images = { model + ".png" };
		graph.home = &f.storage;
		graph.homeAlive = f.storage.mutex;
		auto& rows = f.storage.instances[model];
		for ( size_t i = 0; i < objects; ++i ) {
			auto& node = graph.nodes.emplace_back();
			node.mesh = 0;
			f.entities.emplace_back();
			node.entity = &f.entities.back();
			node.object = (int32_t) graphdetail::allocateObjectID( f.storage );
			const auto key = graphdetail::keyedID( node.object );
			f.storage.entities.place( node.object, key ) = node.entity;
			f.storage.objects.place( node.object, key );
			if ( joints > 0 ) f.storage.joints[key] = uf::stl::vector<pod::Matrix4f>( joints, uf::matrix::identity() );
			for ( size_t draw = 0; draw < 2; ++draw ) { pod::Instance row; row.objectID = node.object; rows.emplace_back( row ); }
		}
	}
}

// queued work for a node runs after its entity is gone (asan: segfault in reload)
TEST(GraphReload_ANodeWhoseEntityIsGoneOrWhoseObjectWasGivenBackIsLeftAlone, {
	Fixture f; pod::Graph graph;
	make( f, graph, "crate", 2 );
	graph.storage = &f.storage;
	uf::Entity* entity = graph.nodes[0].entity;
	graph.nodes[0].entity = NULL; // despawned
	uf::graph::reload( graph, graph.nodes[0] );
	EXPECT_TRUE( graph.nodes[0].entity == NULL );
	graph.nodes[1].object = uf::graph::OBJECT_GIVEN_BACK; // released, and its entity not freed yet
	uf::graph::reload( graph, graph.nodes[1] );
	EXPECT_TRUE( graph.nodes[1].entity != NULL );
	graph.nodes[0].entity = entity;
})

// a material asset says how big its textures are in the world, metres a repeat (pack.json's `size`), 1 where it says none (`test GraphMaterial`)
TEST(GraphMaterial_AMaterialSaysHowBigItIsInTheWorld, {
	const uf::stl::string folder = "user://tmp/material_size/";
	uf::io::mkdir( folder );
	pod::Material material;
	EXPECT_TRUE( uf::graph::writeMaterial( folder + "square.pack", material, {}, { 2, 2 } ) );
	EXPECT_TRUE( uf::graph::writeMaterial( folder + "wide.pack", material, {}, { 4, 0.5f } ) );
	EXPECT_TRUE( uf::graph::writeMaterial( folder + "plain.pack", material, {} ) );
	const auto square = uf::graph::materialSize( folder + "square.pack" ), wide = uf::graph::materialSize( folder + "wide.pack" ), plain = uf::graph::materialSize( folder + "plain.pack" );
	EXPECT_EQ( square.x, 2.0f ); EXPECT_EQ( square.y, 2.0f );
	EXPECT_EQ( wide.x, 4.0f ); EXPECT_EQ( wide.y, 0.5f );
	EXPECT_EQ( plain.x, 1.0f ); EXPECT_EQ( plain.y, 1.0f );
	EXPECT_EQ( uf::graph::materialSize( folder + "an image.png" ).x, 1.0f );
	EXPECT_EQ( uf::graph::materialSize( "" ).y, 1.0f );
})

// a mesh's BVH looked at by a reload is the storage's by its key, so it is given back with its mesh: one read again under the same name (a mapped room cut
// into two draws by a material) is not given the last one's BVH, whose triangles are not its (`test GraphRelease`)
TEST(GraphRelease_AMeshsBvhIsGivenBackWithIt, {
	Fixture f; pod::Graph graph;
	make( f, graph, "slab", 1 );
	graph.storage = &f.storage;
	// (drawn already: nothing of it is queued for a later frame, when the graph is gone)
	auto& drawable = graph.nodes[0].entity->getComponent<pod::Drawable>();
	drawable.id = 1;
	uf::graph::reload( graph );
	drawable.id = 0;
	EXPECT_EQ( f.storage.bvhs.map.count( "slab" ), (size_t) 1 );
	EXPECT_EQ( f.storage.bvhs.indices.count( "slab" ), (size_t) 1 );
	EXPECT_TRUE( uf::graph::release( graph ) );
	EXPECT_EQ( f.storage.bvhs.map.count( "slab" ), (size_t) 0 );
})

TEST(GraphMaterial_AnIdThatIsNotOneIsTheDefaultMaterialAndMakesNoEntryInTheMap, {
	Fixture f; pod::Graph graph;
	make( f, graph, "crate", 1 );
	graph.storage = &f.storage;
	const size_t places = f.storage.materials.keys.size(), entries = f.storage.materials.map.size();
	EXPECT_TRUE( places > 0 );
	f.storage.materials.map["crate.mat"].factorMetallic = 0.5f;
	EXPECT_NEAR( uf::graph::getMaterial( graph, 0 ).factorMetallic, 0.5f, 1.0e-6f );
	// one that is past the places, and the name of it that is none
	auto bad = uf::graph::getMaterial( graph, places + 40 );
	EXPECT_NEAR( bad.factorMetallic, pod::Material{}.factorMetallic, 1.0e-6f );
	EXPECT_EQ( f.storage.materials.map.size(), entries );
	EXPECT_EQ( f.storage.materials.keys.size(), places );
	EXPECT_TRUE( f.storage.materials.map.count( "" ) == 0 );
})

TEST(GraphRelease_AGraphGivesBackItsObjectsItsInstancesAndWhatItNamed, {
	Fixture f; pod::Graph graph;
	make( f, graph, "crate", 2 );
	EXPECT_EQ( f.storage.objects.live(), size_t(2) );
	EXPECT_EQ( f.storage.instances.map["crate"].size(), size_t(4) );
	EXPECT_TRUE( uf::graph::release( graph ) );
	EXPECT_TRUE( graph.released );
	EXPECT_EQ( f.storage.objects.live(), size_t(0) );
	EXPECT_EQ( f.storage.entities.live(), size_t(0) );
	EXPECT_EQ( f.storage.instances.map.count( "crate" ), size_t(0) );
	EXPECT_EQ( f.storage.meshes.map.count( "crate" ), size_t(0) );
	EXPECT_EQ( f.storage.primitives.map.count( "crate" ), size_t(0) );
	EXPECT_EQ( f.storage.materials.map.count( "crate.mat" ), size_t(0) );
	EXPECT_EQ( f.storage.images.map.count( "crate.png" ), size_t(0) );
	EXPECT_EQ( f.storage.materials.keys.size(), size_t(1) );
	EXPECT_EQ( f.storage.images.keys.size(), size_t(1) );
	EXPECT_TRUE( f.storage.stale );
	// once is enough
	EXPECT_FALSE( uf::graph::release( graph ) );
})

TEST(GraphRelease_WhatTwoGraphsNameGoesWithTheLastOfThem, {
	Fixture f; pod::Graph a, b;
	make( f, a, "crate", 2 );
	make( f, b, "crate", 1 );
	EXPECT_EQ( f.storage.instances.map["crate"].size(), size_t(6) );
	EXPECT_TRUE( uf::graph::release( a ) );
	// the first's objects and instances are gone, and the model is still there for the second
	EXPECT_EQ( f.storage.instances.map["crate"].size(), size_t(2) );
	EXPECT_EQ( f.storage.instances.map["crate"].front().objectID, 2u );
	EXPECT_EQ( graphdetail::pendingHandOvers( f.storage ), size_t(1) );
	EXPECT_EQ( f.storage.materials.map.count( "crate.mat" ), size_t(1) );
	EXPECT_EQ( f.storage.meshes.map.count( "crate" ), size_t(1) );
	EXPECT_EQ( f.storage.images.map.count( "crate.png" ), size_t(1) );
	EXPECT_EQ( f.storage.objects.live(), size_t(1) );
	EXPECT_TRUE( uf::graph::release( b ) );
	EXPECT_EQ( f.storage.materials.map.count( "crate.mat" ), size_t(0) );
	EXPECT_EQ( f.storage.meshes.map.count( "crate" ), size_t(0) );
	EXPECT_EQ( f.storage.instances.map.count( "crate" ), size_t(0) );
})

TEST(GraphRelease_WhatIsAfterAGraphStaysWhereItWasAndANewOneTakesItsPlaces, {
	Fixture f; pod::Graph a, b, c;
	make( f, a, "crate", 2 );
	make( f, b, "barrel", 2 );
	const size_t barrelMaterial = f.storage.materials.indices["barrel.mat"];
	EXPECT_TRUE( uf::graph::release( a ) );
	// the objects of the second are the numbers they were told, in the instances and in the buffers
	EXPECT_EQ( f.storage.objects.indices[graphdetail::keyedID( 2 )], size_t(2) );
	EXPECT_EQ( f.storage.instances.map["barrel"].front().objectID, 2u );
	EXPECT_EQ( f.storage.materials.indices["barrel.mat"], barrelMaterial );
	make( f, c, "chair", 2 );
	EXPECT_EQ( c.nodes[0].object, 1 );
	EXPECT_EQ( c.nodes[1].object, 0 );
	EXPECT_EQ( f.storage.objects.keys.size(), size_t(4) );
	EXPECT_EQ( f.storage.materials.indices["chair.mat"], size_t(0) );
	EXPECT_EQ( f.storage.materials.keys.size(), size_t(2) );
})

TEST(GraphRelease_TheJointsOfSkinsAfterAReleasedOneAreStillWhereTheirInstancesSayAndItsRoomIsKept, {
	Fixture f; pod::Graph a, b;
	make( f, a, "citizen", 1, 5 );
	make( f, b, "dog", 1, 3 );
	EXPECT_EQ( graphdetail::allocateJointID( f.storage, graphdetail::keyedID( b.nodes[0].object ) ), size_t(5) );
	EXPECT_TRUE( uf::graph::release( a ) );
	EXPECT_EQ( graphdetail::allocateJointID( f.storage, graphdetail::keyedID( b.nodes[0].object ) ), size_t(5) );
	EXPECT_EQ( f.storage.joints.keys.size(), size_t(2) );
	EXPECT_TRUE( f.storage.joints.isHole( 0 ) );
	EXPECT_EQ( f.storage.joints.map[f.storage.joints.keys[0]].size(), size_t(5) );
})

TEST(GraphRelease_AStorageThatIsGoneOrAGraphThatWasNeverMadeGivesBackNothing, {
	pod::Graph never;
	EXPECT_FALSE( uf::graph::release( never ) );
	pod::Graph graph;
	{
		Fixture f;
		make( f, graph, "crate", 1 );
	}
	EXPECT_FALSE( uf::graph::release( graph ) );
	EXPECT_FALSE( graph.released );
})

TEST(GraphRelease_AnObjectThatAnotherGraphHasTheNumberOfNowIsNotGivenBack, {
	Fixture f; pod::Graph a;
	make( f, a, "crate", 1 );
	f.storage.entities.erase( graphdetail::keyedID( 0 ) );
	f.storage.objects.erase( graphdetail::keyedID( 0 ) );
	uf::Object other;
	f.storage.entities.place( 0, graphdetail::keyedID( 0 ) ) = &other;
	f.storage.objects.place( 0, graphdetail::keyedID( 0 ) ).color = { 7, 0, 0, 0 };
	EXPECT_TRUE( uf::graph::release( a ) );
	EXPECT_EQ( f.storage.objects.live(), size_t(1) );
	EXPECT_EQ( f.storage.objects.map[graphdetail::keyedID( 0 )].color.x, 7.0f );
})

TEST(GraphRelease_ANodeGivesBackItsObjectAndInstancesAndLeavesWhatTheGraphNamedToTheGraph, {
	Fixture f; pod::Graph a;
	make( f, a, "crate", 2 );
	EXPECT_TRUE( uf::graph::release( a, a.nodes[0] ) );
	EXPECT_FALSE( a.released );
	EXPECT_EQ( f.storage.objects.live(), size_t(1) );
	EXPECT_TRUE( f.storage.objects.isHole( 0 ) );
	EXPECT_EQ( f.storage.instances.map["crate"].size(), size_t(2) ); // the other node's
	EXPECT_EQ( f.storage.instances.map["crate"].front().objectID, 1u );
	EXPECT_EQ( f.storage.materials.map.count( "crate.mat" ), size_t(1) );
	EXPECT_EQ( f.storage.meshes.map.count( "crate" ), size_t(1) );
	// the first object was the one whose entity drew for both: the other's is to
	EXPECT_EQ( graphdetail::pendingHandOvers( f.storage ), size_t(1) );
	// once is enough, and what is left goes with the graph
	EXPECT_FALSE( uf::graph::release( a, a.nodes[0] ) );
	EXPECT_TRUE( uf::graph::release( a ) );
	EXPECT_EQ( f.storage.objects.live(), size_t(0) );
	EXPECT_EQ( f.storage.materials.map.count( "crate.mat" ), size_t(0) );
})

TEST(GraphRelease_ANodeThatDoesNotDrawForTheOthersLeavesNothingToHandOver, {
	Fixture f; pod::Graph a;
	make( f, a, "crate", 2 );
	EXPECT_TRUE( uf::graph::release( a, a.nodes[1] ) );
	EXPECT_EQ( graphdetail::pendingHandOvers( f.storage ), size_t(0) );
	EXPECT_EQ( f.storage.instances.map["crate"].front().objectID, 0u );
	EXPECT_EQ( f.storage.objects.live(), size_t(1) );
})

TEST(GraphRelease_TheTokenOfAGraphIsNotZeroNotAnothersAndTheSameEachTime, {
	pod::Graph a, b;
	EXPECT_EQ( a.token, 0u );
	const uint32_t ta = uf::graph::tokenOf( a ), tb = uf::graph::tokenOf( b );
	EXPECT_TRUE( ta != 0 );
	EXPECT_TRUE( tb != 0 );
	EXPECT_TRUE( ta != tb );
	EXPECT_EQ( uf::graph::tokenOf( a ), ta );
})

TEST(GraphRelease_AGraphGivesBackTheAmbientProbesItMadeAndNotTheOthers, {
	Fixture f; pod::Graph a, b;
	make( f, a, "crate", 1 ); make( f, b, "barrel", 1 );
	pod::Vector3f cube[6];
	for ( auto& c : cube ) c = { 1, 1, 1 };
	auto& probes = f.storage.ambientProbes;
	probes.add( { 100, 0, 0 }, cube, uf::graph::tokenOf( a ) );
	probes.add( { 2, 0, 0 }, cube, uf::graph::tokenOf( b ) );
	probes.add( { 103, 0, 0 }, cube, uf::graph::tokenOf( a ) );
	probes.add( { 40, 0, 0 }, cube ); // nobody's
	EXPECT_TRUE( uf::graph::release( a ) );
	EXPECT_EQ( probes.probes.size(), size_t(2) );
	EXPECT_FALSE( probes.sample( { 100, 0, 0 }, cube ) );
	EXPECT_TRUE( probes.sample( { 2, 0, 0 }, cube ) );
	EXPECT_TRUE( probes.sample( { 40, 0, 0 }, cube ) );
	EXPECT_TRUE( uf::graph::release( b ) );
	EXPECT_EQ( probes.probes.size(), size_t(1) );
})

namespace {
	// a lightmap atlas with a tile that has a layer for each of `ids`
	uf::stl::vector<pod::LightmapTile> layered( std::initializer_list<int32_t> ids ) {
		pod::LightmapTile tile;
		for ( int32_t id : ids ) tile.layers.emplace_back().id = id;
		return { tile };
	}
}

TEST(GraphRelease_TheLevelsOfTheLightsOfAGraphsLightmapsGoWithItWhenNoOtherGraphHasLayersOfThem, {
	Fixture f; pod::Graph a, b;
	make( f, a, "map1", 1 ); make( f, b, "map2", 1 );
	auto& lights = f.storage.lightLayers;
	lights.atlases["map1.png"] = layered( { 3, 4 } );
	lights.atlases["map2.png"] = layered( { 4, 5 } );
	lights.levels[3] = 0.0f; lights.levels[4] = 0.5f; lights.levels[5] = 2.0f;
	lights.levels[99] = 0.1f; // a light that no layer has
	lights.changed.insert( 3 ); lights.changed.insert( 5 );
	lights.presetStyles = true;

	EXPECT_TRUE( uf::graph::release( a ) );
	EXPECT_EQ( lights.atlases.size(), size_t(1) );
	EXPECT_EQ( lights.levels.size(), size_t(2) );
	EXPECT_EQ( lights.levels.count( 4 ), size_t(1) );
	EXPECT_EQ( lights.levels.count( 5 ), size_t(1) );
	EXPECT_FLOAT_EQ( lights.levels[4], 0.5f ); // as it was left
	EXPECT_EQ( lights.changed.size(), size_t(1) );
	EXPECT_TRUE( lights.presetStyles );

	// the last of them: nothing is lit by layers, and what the next map has comes with it
	EXPECT_TRUE( uf::graph::release( b ) );
	EXPECT_TRUE( lights.atlases.empty() );
	EXPECT_TRUE( lights.levels.empty() );
	EXPECT_TRUE( lights.changed.empty() );
	EXPECT_FALSE( lights.presetStyles );
})

TEST(GraphRelease_AGraphThatHadNoLightmapLayersLeavesTheLevelsAsTheyAre, {
	Fixture f; pod::Graph a;
	make( f, a, "crate", 1 );
	f.storage.lightLayers.levels[7] = 0.25f;
	EXPECT_TRUE( uf::graph::release( a ) );
	EXPECT_EQ( f.storage.lightLayers.levels.count( 7 ), size_t(1) );
})

#if !UF_ENV_DREAMCAST
TEST_WHEN(GraphRelease_AGraphGivesBackTheSlicesOfTheStaticGridThatAreItsOwnAndANodeThoseOfItsOwn, uf::renderer::caps().gi, {
	Fixture f; pod::Graph a, b;
	make( f, a, "world1", 1 ); make( f, b, "world2", 1 );
	a.nodes[0].index = 0;
	f.storage.giWorld = std::make_shared<uf::gi::StaticWorld>();
	auto& slices = f.storage.giWorld->slices;
	const auto name = []( uint32_t token, int node, int slice ) { return uf::stl::string( ( std::to_string( token ) + ":" + std::to_string( node ) + ":" + std::to_string( slice ) ).c_str() ); };
	const uint32_t ta = uf::graph::tokenOf( a ), tb = uf::graph::tokenOf( b );
	slices[name( ta, 0, 0 )]; slices[name( ta, 0, 1 )]; slices[name( ta, 2, 0 )];
	slices[name( tb, 0, 0 )];
	EXPECT_EQ( uf::gi::dropSlices( f.storage, ta, 7 ), size_t(0) ); // a node that has none
	EXPECT_FALSE( f.storage.giStaticDirty );

	EXPECT_TRUE( uf::graph::release( a, a.nodes[0] ) );
	EXPECT_EQ( slices.size(), size_t(2) );
	EXPECT_EQ( slices.count( name( ta, 2, 0 ) ), size_t(1) );
	EXPECT_TRUE( f.storage.giStaticDirty );

	f.storage.giStaticDirty = false;
	EXPECT_TRUE( uf::graph::release( a ) );
	EXPECT_EQ( slices.size(), size_t(1) );
	EXPECT_EQ( slices.count( name( tb, 0, 0 ) ), size_t(1) );
	EXPECT_TRUE( f.storage.giStaticDirty );
})
#endif

// What a texture's index is: its place among the images of its own kind (`test GraphPlace`)
TEST(GraphPlace_AnImageIsPlacedAmongTheImagesOfItsOwnKindThatAreBeforeIt, {
	pod::Graph::Storage storage;
	const auto flat = uf::renderer::TextureKind::FLAT, cube = uf::renderer::TextureKind::CUBE;
	storage.images["a"].kind = flat;
	storage.images["b"].kind = cube;
	storage.images["c"].kind = flat;
	storage.images["d"].kind = cube;
	storage.images["e"].kind = flat;
	EXPECT_EQ( graphdetail::placeAmongKind( storage, "a" ), 0 );
	EXPECT_EQ( graphdetail::placeAmongKind( storage, "c" ), 1 );
	EXPECT_EQ( graphdetail::placeAmongKind( storage, "e" ), 2 ); // not 4, its place among all of them
	EXPECT_EQ( graphdetail::placeAmongKind( storage, "b" ), 0 );
	EXPECT_EQ( graphdetail::placeAmongKind( storage, "d" ), 1 );
	EXPECT_EQ( graphdetail::placeAmongKind( storage, "nothing" ), -1 );
	// an image that was given back is the empty texture of its kind, and keeps its place in it
	pod::ImageTexture hole;
	hole.kind = flat;
	storage.images.erase( "c", hole );
	EXPECT_EQ( graphdetail::placeAmongKind( storage, "e" ), 2 );
	EXPECT_EQ( graphdetail::placeAmongKind( storage, "d" ), 1 );
})

TEST(GraphPlace_ANewImageTakesAPlaceThatWasGivenBackWhenItIsOfItsKindAndTheSlotsOfAKindAreCounted, {
	pod::Graph::Storage storage;
	const auto flat = uf::renderer::TextureKind::FLAT, cube = uf::renderer::TextureKind::CUBE;
	storage.images["a"].kind = flat;
	storage.images["b"].kind = cube;
	storage.images["c"].kind = flat;
	pod::ImageTexture hole;
	hole.kind = flat;
	storage.images.erase( "a", hole );
	EXPECT_EQ( graphdetail::imageSlots( storage, flat ), size_t(2) );
	EXPECT_EQ( graphdetail::imageSlots( storage, cube ), size_t(1) );
	// a flat image goes where the flat one was, and what is after keeps its place among its kind
	EXPECT_TRUE( graphdetail::putImage( storage, "d", flat ).kind == flat );
	EXPECT_EQ( storage.images.indices["d"], size_t(0) );
	EXPECT_EQ( graphdetail::placeAmongKind( storage, "d" ), 0 );
	EXPECT_EQ( graphdetail::placeAmongKind( storage, "c" ), 1 );
	EXPECT_EQ( storage.images.keys.size(), size_t(3) );
	// a cube map is not put in the place of a flat one: after the last
	storage.images.erase( "d", hole );
	EXPECT_TRUE( graphdetail::putImage( storage, "e", cube ).kind == cube );
	EXPECT_EQ( storage.images.indices["e"], size_t(3) );
	EXPECT_TRUE( storage.images.isHole( 0 ) );
	EXPECT_EQ( graphdetail::imageSlots( storage, flat ), size_t(2) );
	EXPECT_EQ( graphdetail::imageSlots( storage, cube ), size_t(2) );
})

namespace {
	// draws of a key that `objects` objects draw with, `tag` tells one fill from another
	void fill( pod::Graph::Storage& storage, const uf::stl::string& key, size_t draws, size_t objects, uint32_t tag = 0 ) {
		auto& primitives = storage.primitives[key];
		primitives.resize( draws );
		for ( size_t d = 0; d < draws; ++d ) { primitives[d].drawCommand.indices = uint32_t( 3 * ( d + 1 ) ); primitives[d].drawCommand.indexID = uint32_t( 100 * d ); primitives[d].addresses.drawID = uint32_t( d ); }
		auto& rows = storage.instances[key];
		rows.clear();
		for ( size_t o = 0; o < objects; ++o ) for ( size_t d = 0; d < draws; ++d ) { pod::Instance row; row.objectID = uint32_t( o ); row.primitiveID = uint32_t( d ); row.auxID = tag; rows.emplace_back( row ); }
	}
	void gone( pod::Graph::Storage& storage, const uf::stl::string& key ) {
		storage.primitives.erase( key );
		storage.instances.erase( key );
	}
	graphdetail::Layout& refreshed( pod::Graph::Storage& storage ) {
		auto& layout = graphdetail::layoutOf( storage );
		graphdetail::refreshLayout( storage, layout );
		return layout;
	}
	void forget( graphdetail::Layout& layout ) { // what was said to have changed was sent
		layout.instanceSpans.clear(); layout.addressSpans.clear(); layout.commandSpans.clear(); layout.lodSpans.clear(); layout.sendIndirect.clear();
	}
	// What is not as the storage says it is, in the arrays of the layout: "" when all is
	uf::stl::string problem( pod::Graph::Storage& storage, graphdetail::Layout& layout ) {
		const auto same = []( const auto& a, const auto& b ) { return std::memcmp( &a, &b, sizeof(a) ) == 0; };
		if ( layout.groups.size() != storage.primitives.keys.size() ) return "groups";
		uint32_t draw0 = 0, row0 = 0;
		for ( size_t place = 0; place < layout.groups.size(); ++place ) {
			const auto& group = layout.groups[place];
			const auto& key = storage.primitives.keys[place];
			static const uf::stl::vector<pod::Primitive> noPrimitives;
			static const uf::stl::vector<pod::Instance> noRows;
			const auto primitivesIt = storage.primitives.map.find( key );
			const auto rowsIt = storage.instances.map.find( key );
			const auto& primitives = primitivesIt != storage.primitives.map.end() ? primitivesIt->second : noPrimitives;
			const auto& rows = rowsIt != storage.instances.map.end() ? rowsIt->second : noRows;
			const uint32_t draws = primitives.size(), count = draws ? rows.size() / draws : 0;
			if ( group.key != key ) return uf::stl::string( "key at " ) + std::to_string( place );
			if ( group.draws != draws || group.count != count ) return uf::stl::string( "shape at " ) + std::to_string( place );
			if ( group.draw0 != draw0 || group.row0 != row0 ) return uf::stl::string( "room at " ) + std::to_string( place );
			if ( draws > group.drawCap || draws * count > group.rowCap ) return uf::stl::string( "too small at " ) + std::to_string( place );
			for ( uint32_t d = 0; d < draws; ++d ) {
				const auto& command = layout.drawCommands[group.draw0 + d];
				if ( command.instanceID != group.row0 + d * count || command.instances != count || command.total != count ) return uf::stl::string( "command of " ) + key;
				if ( primitives[d].drawCommand.instanceID != command.instanceID || command.indices != 3 * ( d + 1 ) ) return uf::stl::string( "primitive of " ) + key;
				for ( uint32_t i = 0; i < count; ++i ) {
					const size_t row = group.row0 + d * count + i;
					if ( !same( layout.instances[row], rows[i * draws + d] ) || !same( layout.addresses[row], primitives[d].addresses ) ) return uf::stl::string( "row of " ) + key;
					if ( !same( storage.flattenedPrimitives[row].instance, rows[i * draws + d] ) || layout.emitterTriangles[row] != command.indices / 3 ) return uf::stl::string( "flat row of " ) + key;
				}
			}
			for ( uint32_t d = draws; d < group.drawCap; ++d ) if ( !same( layout.drawCommands[group.draw0 + d], pod::DrawCommand{} ) ) return uf::stl::string( "dead draw of " ) + key;
			for ( uint32_t at = draws * count; at < group.rowCap; ++at ) if ( !same( layout.instances[group.row0 + at], pod::Instance{} ) || layout.emitterTriangles[group.row0 + at] != 0 ) return uf::stl::string( "dead row of " ) + key;
			draw0 += group.drawCap; row0 += group.rowCap;
		}
		if ( layout.instances.size() != row0 || layout.drawCommands.size() != draw0 || storage.flattenedPrimitives.size() != row0 ) return "sizes";
		return "";
	}
	// Whether every byte that changed is in the room of the place (its draws and its rows)
	bool changedOnlyIn( const graphdetail::Layout& layout, size_t place ) {
		const auto& group = layout.groups[place];
		const auto inside = []( const graphdetail::Spans& spans, size_t first, size_t count, size_t size ) {
			for ( auto& [ offset, length ] : spans.list ) if ( offset < first * size || offset + length > ( first + count ) * size ) return false;
			return true;
		};
		return inside( layout.instanceSpans, group.row0, group.rowCap, sizeof(pod::Instance) ) && inside( layout.addressSpans, group.row0, group.rowCap, sizeof(pod::Instance::Addresses) )
			&& inside( layout.commandSpans, group.draw0, group.drawCap, sizeof(pod::DrawCommand) ) && inside( layout.lodSpans, group.draw0, group.drawCap, sizeof(pod::LODMetadata) );
	}
}

TEST(GraphLayout_EveryKeyHasARoomOneAfterAnotherAndItsInstancesAreWhereItsDrawsSay, {
	pod::Graph::Storage storage;
	fill( storage, "a", 2, 3 ); fill( storage, "b", 1, 1 ); fill( storage, "c", 3, 2 );
	auto& layout = refreshed( storage );
	EXPECT_EQ( problem( storage, layout ), uf::stl::string( "" ) );
	EXPECT_EQ( layout.groups[0].row0, 0u );
	EXPECT_EQ( layout.groups[1].row0, 6u );
	EXPECT_EQ( layout.groups[2].row0, 7u );
	EXPECT_EQ( layout.groups[2].draw0, 3u );
	EXPECT_EQ( layout.instances.size(), size_t(13) );
	EXPECT_EQ( layout.drawCommands.size(), size_t(6) );
	EXPECT_EQ( layout.drawCommands[1].instanceID, 3u );
	EXPECT_EQ( layout.instances[4].primitiveID, 1u );
	EXPECT_EQ( layout.instances[4].objectID, 1u );
	// all of it is new to the buffers
	EXPECT_FALSE( layout.instanceSpans.empty() );
	EXPECT_EQ( layout.sendIndirect.size(), size_t(0) );
})

TEST(GraphLayout_WhatChangesInsideTheRoomOfAKeyMovesNothingAfterIt, {
	pod::Graph::Storage storage;
	fill( storage, "a", 2, 3 ); fill( storage, "b", 1, 2 );
	auto& layout = refreshed( storage );
	const auto roomOfB = layout.groups[1].row0;
	forget( layout );
	// an object less
	fill( storage, "a", 2, 2, 1 );
	refreshed( storage );
	EXPECT_EQ( problem( storage, layout ), uf::stl::string( "" ) );
	EXPECT_EQ( layout.groups[1].row0, roomOfB );
	EXPECT_EQ( layout.groups[0].rowCap, 6u ); // it keeps the room it had
	EXPECT_EQ( layout.groups[0].count, 2u );
	EXPECT_TRUE( changedOnlyIn( layout, 0 ) );
	EXPECT_FALSE( layout.instanceSpans.empty() );
	// and one more again, which is as many as it had room for
	forget( layout );
	fill( storage, "a", 2, 3, 2 );
	refreshed( storage );
	EXPECT_EQ( problem( storage, layout ), uf::stl::string( "" ) );
	EXPECT_EQ( layout.groups[1].row0, roomOfB );
	EXPECT_TRUE( changedOnlyIn( layout, 0 ) );
})

TEST(GraphLayout_AKeyThatIsGivenBackLeavesItsRoomAndANewOneTakesItWithoutMovingAnything, {
	pod::Graph::Storage storage;
	fill( storage, "a", 2, 3 ); fill( storage, "b", 1, 2 ); fill( storage, "c", 1, 1 );
	auto& layout = refreshed( storage );
	const auto roomOfB = layout.groups[1].row0, roomOfC = layout.groups[2].row0;
	forget( layout );
	gone( storage, "a" );
	refreshed( storage );
	EXPECT_EQ( problem( storage, layout ), uf::stl::string( "" ) );
	EXPECT_EQ( layout.groups[0].draws, 0u );
	EXPECT_EQ( layout.groups[0].rowCap, 6u );
	EXPECT_EQ( layout.groups[1].row0, roomOfB );
	EXPECT_EQ( layout.groups[2].row0, roomOfC );
	EXPECT_TRUE( changedOnlyIn( layout, 0 ) );
	// another that is no larger is put in that place: its room is the one that was given back
	forget( layout );
	fill( storage, "d", 2, 2 );
	refreshed( storage );
	EXPECT_EQ( problem( storage, layout ), uf::stl::string( "" ) );
	EXPECT_EQ( storage.primitives.indices["d"], size_t(0) );
	EXPECT_EQ( layout.groups[0].draws, 2u );
	EXPECT_EQ( layout.groups[0].row0, 0u );
	EXPECT_EQ( layout.groups[1].row0, roomOfB );
	EXPECT_EQ( layout.groups[2].row0, roomOfC );
	EXPECT_TRUE( changedOnlyIn( layout, 0 ) );
	EXPECT_EQ( layout.instances.size(), size_t(9) );
})

TEST(GraphLayout_AKeyThatGrowsPastItsRoomHasMoreAndMovesTheOnesAfterItWhichAreLaidOutAgain, {
	pod::Graph::Storage storage;
	fill( storage, "a", 2, 3 ); fill( storage, "b", 1, 2 );
	auto& layout = refreshed( storage );
	EXPECT_EQ( layout.groups[1].row0, 6u );
	forget( layout );
	fill( storage, "a", 2, 8, 1 );
	refreshed( storage );
	EXPECT_EQ( problem( storage, layout ), uf::stl::string( "" ) );
	EXPECT_GE( layout.groups[0].rowCap, 16u );
	EXPECT_EQ( layout.groups[1].row0, layout.groups[0].rowCap );
	EXPECT_EQ( storage.primitives.map["b"][0].drawCommand.instanceID, layout.groups[1].row0 );
	forget( layout );
	fill( storage, "a", 2, 9, 2 );
	refreshed( storage );
	EXPECT_EQ( problem( storage, layout ), uf::stl::string( "" ) );
	EXPECT_EQ( layout.groups[0].rowCap, 24u );
	const auto after = layout.groups[1].row0;
	for ( uint32_t objects = 10; objects <= 12; ++objects ) {
		forget( layout );
		fill( storage, "a", 2, objects, objects );
		refreshed( storage );
		EXPECT_EQ( problem( storage, layout ), uf::stl::string( "" ) );
		EXPECT_EQ( layout.groups[1].row0, after );
		EXPECT_TRUE( changedOnlyIn( layout, 0 ) );
	}
})

TEST(GraphLayout_OnlyWhatIsTouchedIsLaidOutAgainWhenItsShapeIsTheSame, {
	pod::Graph::Storage storage;
	fill( storage, "a", 2, 2 ); fill( storage, "b", 1, 1 );
	auto& layout = refreshed( storage );
	forget( layout );
	// what the draws were bound to changed, and nothing said so
	storage.primitives.map["a"][1].addresses.vertex = 77;
	refreshed( storage );
	EXPECT_TRUE( layout.addresses[3].vertex != 77u );
	EXPECT_TRUE( layout.addressSpans.empty() );
	EXPECT_EQ( layout.sendIndirect.size(), size_t(0) );
	uf::graph::touch( storage, "a" );
	EXPECT_TRUE( storage.stale );
	refreshed( storage );
	EXPECT_EQ( layout.addresses[3].vertex, uint64_t(77) );
	EXPECT_EQ( layout.addresses[2].vertex, uint64_t(77) ); // the second draw's two instances
	EXPECT_EQ( layout.addresses[1].vertex, uint64_t(0) );
	EXPECT_FALSE( layout.addressSpans.empty() );
	EXPECT_TRUE( changedOnlyIn( layout, 0 ) );
	forget( layout );
	refreshed( storage );
	EXPECT_TRUE( layout.addressSpans.empty() );
	// everything
	forget( layout );
	storage.primitives.map["b"][0].addresses.vertex = 5;
	uf::graph::touch( storage );
	refreshed( storage );
	EXPECT_EQ( layout.addresses[layout.groups[1].row0].vertex, 5u );
})

TEST(GraphLayout_WhatIsLaidOutIsWhatTheStorageHasWhateverCameAndWent, {
	pod::Graph::Storage storage;
	const char* names[] = { "k0", "k1", "k2", "k3", "k4", "k5" };
	uint32_t seed = 20261207;
	const auto next = [&]() { seed = seed * 1664525u + 1013904223u; return seed >> 8; };
	auto& layout = graphdetail::layoutOf( storage );
	uf::stl::unordered_map<uf::stl::string, uint32_t> tags;
	for ( int step = 0; step < 300; ++step ) {
		const uf::stl::string name = names[next() % 6];
		const size_t draws = 1 + ( name.back() - '0' ) % 3;
		const bool there = storage.primitives.map.count( name ) > 0;
		switch ( next() % 4 ) {
			case 0: fill( storage, name, draws, next() % 6, tags[name] ); break;
			case 1: tags[name] = step; fill( storage, name, draws, next() % 6, step ); uf::graph::touch( storage, name ); break;
			case 2: if ( there ) gone( storage, name ); break;
			case 3: uf::graph::touch( storage, name ); break;
		}
		graphdetail::refreshLayout( storage, layout );
		EXPECT_EQ( problem( storage, layout ), uf::stl::string( "" ) );
		forget( layout );
	}
})

TEST(GraphLayout_ACopyOfAStorageStartsWithoutTheLayoutOfTheOneItWasMadeFrom, {
	pod::Graph::Storage::DrawLayout a;
	a.layout = std::make_shared<graphdetail::Layout>();
	pod::Graph::Storage::DrawLayout b = a;
	EXPECT_TRUE( a.layout != nullptr );
	EXPECT_TRUE( b.layout == nullptr );
})

TEST(GraphSpans_ThoseThatTouchAreOneAndThoseThatAreNearAreJoined, {
	graphdetail::Spans spans;
	spans.add( 0, 16 ); spans.add( 16, 16 ); spans.add( 100, 8 ); spans.add( 1000, 8 ); spans.add( 120, 8 );
	EXPECT_EQ( spans.list.size(), size_t(4) );
	EXPECT_EQ( spans.list[0].second, size_t(32) );
	spans.join( 32 );
	EXPECT_EQ( spans.list.size(), size_t(3) );
	EXPECT_EQ( spans.list[1].first, size_t(100) );
	EXPECT_EQ( spans.list[1].second, size_t(28) );
	spans.join( 100 );
	EXPECT_EQ( spans.list.size(), size_t(2) );
	EXPECT_EQ( spans.list[0].second, size_t(128) );
	spans.add( 5000, 0 );
	EXPECT_EQ( spans.list.size(), size_t(2) );
	spans.clear();
	EXPECT_TRUE( spans.empty() );
})

// the shaders read 32 bit indices, shorter meshes are widened on attach
namespace {
	template<typename Index>
	uf::Mesh quadOf() {
		uf::Mesh mesh;
		mesh.bindIndirect<pod::DrawCommand>();
		mesh.bind<uf::graph::mesh::Base, Index>();
		mesh.insertVertices<uf::graph::mesh::Base>({
			{ pod::Vector3f{ -1, 0, -1 }, {0.0f, 0.0f}, { 255, 255, 255, 255 }, {0.0f, 0.0f}, {0.0f, 1.0f, 0.0f} },
			{ pod::Vector3f{ -1, 0,  1 }, {0.0f, 1.0f}, { 255, 255, 255, 255 }, {0.0f, 1.0f}, {0.0f, 1.0f, 0.0f} },
			{ pod::Vector3f{  1, 0,  1 }, {1.0f, 1.0f}, { 255, 255, 255, 255 }, {1.0f, 1.0f}, {0.0f, 1.0f, 0.0f} },
			{ pod::Vector3f{  1, 0, -1 }, {1.0f, 0.0f}, { 255, 255, 255, 255 }, {1.0f, 0.0f}, {0.0f, 1.0f, 0.0f} },
		});
		mesh.insertIndices<Index>({ 0, 1, 2, 2, 3, 0 });
		return mesh;
	}
	uf::stl::vector<uint32_t> indicesOf( const uf::Mesh& mesh ) {
		const auto& attribute = mesh.index.attributes.front();
		const auto* data = reinterpret_cast<const uint32_t*>( mesh.buffers[attribute.buffer].data() );
		return uf::stl::vector<uint32_t>( data, data + mesh.buffers[attribute.buffer].size() / sizeof(uint32_t) );
	}
}

TEST(GraphIndices_AMeshWith16BitIndicesIsGivenThe32BitOnesTheShadersRead, {
	auto mesh = quadOf<uint16_t>();
	EXPECT_EQ( mesh.index.size, size_t(2) );
	graphdetail::widenIndices( mesh );
	EXPECT_EQ( mesh.index.size, size_t(4) );
	EXPECT_EQ( mesh.index.count, size_t(6) );
	EXPECT_EQ( mesh.index.attributes.front().descriptor.size, size_t(4) );
	EXPECT_EQ( mesh.index.attributes.front().stride, size_t(4) );
	EXPECT_EQ( mesh.buffers[mesh.index.attributes.front().buffer].size(), size_t(24) );
	const auto indices = indicesOf( mesh );
	const uint32_t expected[] = { 0, 1, 2, 2, 3, 0 };
	EXPECT_EQ( indices.size(), size_t(6) );
	for ( size_t i = 0; i < indices.size() && i < 6; ++i ) EXPECT_EQ( indices[i], expected[i] );
	EXPECT_TRUE( mesh.index.attributes.front().pointer == mesh.buffers[mesh.index.attributes.front().buffer].data() );
	EXPECT_EQ( mesh.vertex.count, size_t(4) );
})

TEST(GraphIndices_AMeshWith8BitIndicesIsWidenedToo, {
	auto mesh = quadOf<uint8_t>();
	graphdetail::widenIndices( mesh );
	EXPECT_EQ( mesh.index.size, size_t(4) );
	const auto indices = indicesOf( mesh );
	EXPECT_EQ( indices.size(), size_t(6) );
	EXPECT_EQ( indices[4], 3u );
})

TEST(GraphIndices_AMeshWith32BitIndicesIsLeftAlone, {
	auto mesh = quadOf<uint32_t>();
	const auto* before = mesh.buffers[mesh.index.attributes.front().buffer].data();
	graphdetail::widenIndices( mesh );
	EXPECT_EQ( mesh.index.size, size_t(4) );
	EXPECT_TRUE( mesh.buffers[mesh.index.attributes.front().buffer].data() == before );
	uf::Mesh none;
	graphdetail::widenIndices( none );
	EXPECT_TRUE( none.index.attributes.empty() );
})

namespace {
	// `objects` nodes each with the object of its number, drawing key "a" `draws` times
	void apart( pod::Graph::Storage& storage, const uf::stl::string& key, uint32_t first = 10 ) { for ( auto& row : storage.instances[key] ) row.objectID += first; }
	void nodesOf( pod::Graph& graph, pod::Graph::Storage& storage, size_t objects ) {
		graph.storage = &storage;
		graph.primitives = { "a", "b" };
		graph.nodes.resize( objects );
		for ( size_t i = 0; i < objects; ++i ) { graph.nodes[i].mesh = 0; graph.nodes[i].object = (int32_t) i; }
	}
}

TEST(GraphHidden_WhatANodeDrawsIsLeftOutOfItsDrawsAndPutBackWhereItWasWithNothingAfterItMoved, {
	pod::Graph::Storage storage; pod::Graph graph;
	fill( storage, "a", 2, 3 ); fill( storage, "b", 1, 2 ); apart( storage, "b" );
	nodesOf( graph, storage, 3 );
	auto& layout = refreshed( storage );
	const auto roomOfB = layout.groups[1].row0;
	const auto commandOfB = layout.drawCommands[layout.groups[1].draw0];
	EXPECT_EQ( problem( storage, layout ), uf::stl::string( "" ) );
	forget( layout );

	EXPECT_TRUE( uf::graph::setHidden( graph, graph.nodes[1] ) );
	EXPECT_FALSE( uf::graph::setHidden( graph, graph.nodes[1] ) ); // it is
	EXPECT_TRUE( uf::graph::isHidden( graph, graph.nodes[1] ) );
	EXPECT_FALSE( uf::graph::isHidden( graph, graph.nodes[0] ) );
	EXPECT_EQ( uf::graph::hiddenCount( storage ), size_t(1) );
	refreshed( storage );
	const auto& group = layout.groups[0];
	EXPECT_EQ( group.count, 2u ); // objects 0 and 2 draw it
	for ( uint32_t d = 0; d < 2; ++d ) {
		const auto& command = layout.drawCommands[group.draw0 + d];
		EXPECT_EQ( command.instances, 2u ); EXPECT_EQ( command.total, 2u ); EXPECT_EQ( command.instanceID, group.row0 + d * 2 );
		EXPECT_EQ( layout.instances[group.row0 + d * 2].objectID, 0u ); EXPECT_EQ( layout.instances[group.row0 + d * 2 + 1].objectID, 2u );
		EXPECT_EQ( layout.instances[group.row0 + d * 2].primitiveID, d ); // of its own draw
	}
	// what is of the room that is not filled any more is dead, and the room is what it was
	EXPECT_EQ( group.rowCap, 6u );
	EXPECT_EQ( layout.emitterTriangles[group.row0 + 4], 0u ); EXPECT_EQ( layout.emitterTriangles[group.row0 + 5], 0u );
	// the storage still has all of it, and what is after does not move or change
	EXPECT_EQ( storage.instances.map["a"].size(), size_t(6) );
	EXPECT_EQ( layout.groups[1].row0, roomOfB );
	EXPECT_EQ( std::memcmp( &layout.drawCommands[layout.groups[1].draw0], &commandOfB, sizeof(commandOfB) ), 0 );
	EXPECT_TRUE( changedOnlyIn( layout, 0 ) );

	// shown again, it is all as it was
	forget( layout );
	EXPECT_TRUE( uf::graph::setHidden( graph, graph.nodes[1], false ) );
	EXPECT_EQ( uf::graph::hiddenCount( storage ), size_t(0) );
	refreshed( storage );
	EXPECT_EQ( problem( storage, layout ), uf::stl::string( "" ) );
	EXPECT_EQ( layout.groups[1].row0, roomOfB );
	EXPECT_TRUE( changedOnlyIn( layout, 0 ) );
})

TEST(GraphHidden_ADrawThatEveryObjectIsHiddenInHasNothingAndIsDrawnAgainWhenOneIsShown, {
	pod::Graph::Storage storage; pod::Graph graph;
	fill( storage, "a", 2, 2 ); fill( storage, "b", 1, 1 ); apart( storage, "b" );
	nodesOf( graph, storage, 2 );
	auto& layout = refreshed( storage );
	uf::graph::setHidden( graph, graph.nodes[0] ); uf::graph::setHidden( graph, graph.nodes[1] );
	refreshed( storage );
	EXPECT_EQ( layout.groups[0].count, 0u );
	for ( uint32_t d = 0; d < 2; ++d ) { EXPECT_EQ( layout.drawCommands[layout.groups[0].draw0 + d].instances, 0u ); EXPECT_EQ( layout.drawCommands[layout.groups[0].draw0 + d].total, 0u ); }
	for ( uint32_t at = 0; at < layout.groups[0].rowCap; ++at ) EXPECT_EQ( layout.emitterTriangles[layout.groups[0].row0 + at], 0u );
	EXPECT_EQ( layout.groups[1].count, 1u );
	uf::graph::setHidden( graph, graph.nodes[1], false );
	refreshed( storage );
	EXPECT_EQ( layout.groups[0].count, 1u );
	EXPECT_EQ( layout.instances[layout.groups[0].row0].objectID, 1u );
	EXPECT_EQ( layout.drawCommands[layout.groups[0].draw0].instances, 1u );
})

TEST(GraphHidden_ANodeWithNoObjectOrNoDrawsIsNotHiddenAndAnObjectThatIsGivenBackIsNotHiddenAfter, {
	pod::Graph::Storage storage; pod::Graph graph;
	fill( storage, "a", 1, 2 );
	nodesOf( graph, storage, 2 );
	pod::Node none;
	EXPECT_FALSE( uf::graph::setHidden( graph, none ) ); // no object, no mesh
	graph.nodes[0].object = -1;
	EXPECT_FALSE( uf::graph::setHidden( graph, graph.nodes[0] ) );
	graph.nodes[0].object = 0; graph.nodes[0].mesh = 7;
	EXPECT_FALSE( uf::graph::setHidden( graph, graph.nodes[0] ) ); // a mesh the graph does not have
	EXPECT_EQ( uf::graph::hiddenCount( storage ), size_t(0) );

	Fixture f; pod::Graph a;
	make( f, a, "crate", 2 );
	a.storage = &f.storage;
	EXPECT_TRUE( uf::graph::setHidden( a, a.nodes[0] ) );
	EXPECT_EQ( uf::graph::hiddenCount( f.storage ), size_t(1) );
	EXPECT_TRUE( uf::graph::release( a, a.nodes[0] ) );
	EXPECT_EQ( uf::graph::hiddenCount( f.storage ), size_t(0) );
	EXPECT_FALSE( uf::graph::setHidden( a, a.nodes[0] ) ); // its object was given back
})

// The data of a mesh given up and asked for again (`test GraphResidency`)
namespace {
	void evictable( Fixture& f, pod::Graph& graph, size_t objects, bool sourced = true ) {
		make( f, graph, "crate", objects );
		graph.storage = &f.storage;
		f.storage.meshes["crate"] = quadOf<uint32_t>();
		auto& mesh = f.storage.meshes["crate"];
		if ( sourced ) for ( size_t b = 0; b < mesh.buffers.size(); ++b ) graph.streams.meshes["crate"].buffers.push_back( pod::StreamRegion{ "crate.bin", b * 1000, mesh.buffers[b].size() } );
	}
	void hideAll( pod::Graph& graph ) { for ( auto& node : graph.nodes ) uf::graph::setHidden( graph, node ); }
	size_t dataBytes( uf::Mesh& mesh ) {
		uf::stl::unordered_set<int32_t> seen;
		size_t total = 0;
		for ( auto& a : mesh.vertex.attributes ) if ( seen.insert( a.buffer ).second ) total += mesh.buffers[a.buffer].size();
		for ( auto& a : mesh.index.attributes ) if ( seen.insert( a.buffer ).second ) total += mesh.buffers[a.buffer].size();
		return total;
	}
}

TEST(GraphResidency_AMeshWithAPlaceToLoadItFromIsGivenUpWhenEveryInstanceOfItIsHiddenAndNotBefore, {
	Fixture f; pod::Graph graph;
	evictable( f, graph, 2 );
	auto& mesh = f.storage.meshes["crate"];
	const size_t indirect = mesh.buffers[mesh.indirect.attributes.front().buffer].size();
	EXPECT_GT( dataBytes( mesh ), size_t(0) );
	uf::stl::string why;
	EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "shown" ) );
	uf::graph::setHidden( graph, graph.nodes[0] );
	EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "shown" ) ); // the other object is shown still
	EXPECT_FALSE( uf::graph::evictMesh( graph, 0 ) );
	EXPECT_EQ( dataBytes( mesh ), size_t(24 + 4 * sizeof(uf::graph::mesh::Base)) ); // nothing was taken

	uf::graph::setHidden( graph, graph.nodes[1] );
	EXPECT_TRUE( uf::graph::canEvictMesh( graph, 0 ) );
	EXPECT_TRUE( uf::graph::evictMesh( graph, 0 ) );
	EXPECT_EQ( dataBytes( mesh ), size_t(0) );
	EXPECT_EQ( mesh.buffers[mesh.indirect.attributes.front().buffer].size(), indirect ); // what describes its draws stays
	EXPECT_TRUE( uf::graph::meshState( graph, 0 ) == uf::graph::MESH_EVICTED );
	EXPECT_EQ( uf::graph::evictedMeshes( f.storage ), size_t(1) );
	EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "not resident" ) );
	EXPECT_FALSE( uf::graph::evictMesh( graph, 0 ) );
})

TEST(GraphResidency_AMeshThatHasNoPlaceToLoadItFromOrThatTheWorldOrAMeshBodyIsMadeOfIsNotEvicted, {
	uf::stl::string why;
	{
		Fixture f; pod::Graph graph;
		evictable( f, graph, 1, false );
		hideAll( graph );
		EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "no source" ) );
	}
	{
		Fixture f; pod::Graph graph;
		evictable( f, graph, 1 );
		f.entities.back().setName( "worldspawn" );
		hideAll( graph );
		EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "world" ) );
	}
	{
		Fixture f; pod::Graph graph;
		evictable( f, graph, 1 );
		ext::json::Value said; ext::json::decode( said, uf::stl::string( R"({ "physics": { "type": "hull" } })" ) );
		uf::description::describe( f.entities.back(), said );
		hideAll( graph );
		EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "mesh body" ) );
	}
	{
		Fixture f; pod::Graph graph;
		evictable( f, graph, 1 );
		f.entities.back().getComponent<pod::Drawable>().said.still = true; // (its node said `gi.static` as its entity was made)
		hideAll( graph );
		EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "static" ) );
	}
	{
		Fixture f; pod::Graph graph;
		evictable( f, graph, 1 );
		graph.nodes[0].metadata["gi"]["static"] = true;
		hideAll( graph );
		EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "static" ) );
		graph.nodes[0].metadata["gi"]["static"] = false; graph.nodes[0].name = "worldspawn";
		EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "world" ) );
	}
	{
		Fixture f; pod::Graph graph;
		evictable( f, graph, 1 );
		hideAll( graph );
		EXPECT_TRUE( uf::graph::canEvictMesh( graph, 0, &why ) );
		// (its node's body is of its mesh, as its entity was made or made again: a mesh's or a hull's)
		graph.nodes[0].meshBody = true;
		EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "mesh body" ) );
		graph.nodes[0].meshBody = false;
		EXPECT_TRUE( uf::graph::canEvictMesh( graph, 0, &why ) );
		// a mesh with a collision model: what its body is made of is that, the mesh goes
		graph.colliders.emplace_back( uf::graph::colliderNameOf( graph.meshes[0] ) );
		EXPECT_EQ( uf::graph::colliderOf( graph, graph.meshes[0] ), uf::graph::colliderNameOf( graph.meshes[0] ) );
		graph.nodes[0].meshBody = true;
		EXPECT_TRUE( uf::graph::canEvictMesh( graph, 0, &why ) );
		EXPECT_TRUE( uf::graph::colliderOf( graph, "another" ).empty() );
	}
	{
		Fixture f; pod::Graph graph;
		evictable( f, graph, 1 );
		hideAll( graph );
		graph.nodes[0].skin = 0;
		EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "skinned" ) );
	}
	// an instance of the mesh in another graph that is shown keeps it too (the key is the storage's)
	{
		Fixture f; pod::Graph graph, other;
		make( f, other, "crate", 1 );
		evictable( f, graph, 1 );
		hideAll( graph );
		EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "shown" ) );
	}
})

// a mesh used as a body's collider is kept whatever made the body
TEST(GraphResidency_AMeshThatABodyOfThePhysicsWorldHasForItsColliderIsNotEvictedWhateverMadeTheBody, {
	Fixture f; pod::Graph graph;
	evictable( f, graph, 1 );
	hideAll( graph );
	pod::World world;
	uf::stl::string why;
	EXPECT_TRUE( uf::graph::canEvictMesh( graph, 0, &why, &world ) ); // a world with nothing of it

	auto& mesh = f.storage.meshes["crate"];
	mesh.updateDescriptor();
	for ( bool convex : { false, true } ) {
		f.entities.emplace_back();
		auto& other = f.entities.back();
		auto& body = uf::physics::create( world, other, 0.0f );
		uf::physics::initialize( body, mesh, convex );
		EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0, &why, &world ) ); EXPECT_EQ( why, uf::stl::string( "mesh body" ) );
		pod::World elsewhere;
		EXPECT_TRUE( uf::graph::canEvictMesh( graph, 0, &why, &elsewhere ) );
		// and with the body gone, nothing reads it
		uf::physics::destroy( other );
		EXPECT_TRUE( uf::graph::canEvictMesh( graph, 0, &why, &world ) );
	}
})

// draws of the world mesh follow what is near (`test GraphWorldDraws`)
TEST(GraphWorldDraws_ThereAreDrawsToSayALevelOfWhenTheWorldIsAMeshThatHasAPlaceToBeReadFrom, {
	Fixture f; pod::Graph graph;
	evictable( f, graph, 1, false );
	graph.settings.stream.world = 0;
	EXPECT_EQ( uf::graph::worldDrawCount( graph ), size_t(0) );
	EXPECT_FALSE( uf::graph::setWorldDraws( graph, { 0, 0 } ) );
	EXPECT_TRUE( graph.settings.stream.draws.empty() );
	uf::stl::vector<pod::Vector3f> lo, hi;
	EXPECT_FALSE( uf::graph::worldDrawBoxes( graph, lo, hi ) );

	Fixture g; pod::Graph cached;
	evictable( g, cached, 1 ); // from a cache
	EXPECT_EQ( uf::graph::worldDrawCount( cached ), size_t(0) );
	cached.settings.stream.world = 0;
	EXPECT_EQ( uf::graph::worldDrawCount( cached ), size_t(2) );
})

TEST(GraphWorldDraws_TheBoxOfADrawIsWhereTheWorldNodeMakesIt, {
	Fixture f; pod::Graph graph;
	evictable( f, graph, 1 );
	graph.settings.stream.world = 0;
	auto& primitives = f.storage.primitives["crate"];
	primitives[0].instance.bounds.min = { -1, 0, -1 }; primitives[0].instance.bounds.max = { 1, 2, 1 };
	primitives[1].instance.bounds.min = { 5, 5, 5 }; primitives[1].instance.bounds.max = { 4, 4, 4 };
	primitives[1].instance.bounds.center = { 7, 8, 9 };
	graph.nodes[0].transform.position = { 10, 0, 0 };
	uf::stl::vector<pod::Vector3f> lo, hi;
	EXPECT_TRUE( uf::graph::worldDrawBoxes( graph, lo, hi ) );
	EXPECT_EQ( lo.size(), size_t(2) ); EXPECT_EQ( hi.size(), size_t(2) );
	if ( lo.size() != 2 ) return;
	EXPECT_NEAR( lo[0].x, 9.0f, 1.0e-5f ); EXPECT_NEAR( hi[0].x, 11.0f, 1.0e-5f ); EXPECT_NEAR( hi[0].y, 2.0f, 1.0e-5f );
	EXPECT_NEAR( lo[1].x, 17.0f, 1.0e-5f ); EXPECT_NEAR( hi[1].x, 17.0f, 1.0e-5f ); EXPECT_NEAR( lo[1].z, 9.0f, 1.0e-5f );
})

TEST(GraphWorldDraws_ALevelThatADrawHasNotIsTheLastItHasAndWhatWasSaidIsAppliedWhenTheHashOfItIsWhatWasLoaded, {
	Fixture f; pod::Graph graph;
	evictable( f, graph, 1 );
	graph.settings.stream.world = 0;
	auto& primitives = f.storage.primitives["crate"];
	primitives[0].lod.levels[1].indices = 3; primitives[0].lod.levels[2].indices = 0;
	EXPECT_TRUE( uf::graph::worldDrawsApplied( graph ) ); // nothing was said

	EXPECT_TRUE( uf::graph::setWorldDraws( graph, { 3, 2 } ) );
	EXPECT_EQ( graph.settings.stream.draws.size(), size_t(2) );
	EXPECT_EQ( int( graph.settings.stream.draws[0] ), 1 ); EXPECT_EQ( int( graph.settings.stream.draws[1] ), 0 );
	EXPECT_FALSE( uf::graph::setWorldDraws( graph, { 1, 0 } ) ); // the same, said another way: not a change
	EXPECT_FALSE( uf::graph::worldDrawsApplied( graph ) );
	graph.settings.stream.hash = uf::algo::fnv1a( graph.settings.stream.draws );
	EXPECT_TRUE( uf::graph::worldDrawsApplied( graph ) );

	EXPECT_TRUE( uf::graph::setWorldDraws( graph, { -1, 0, 3 } ) );
	EXPECT_EQ( graph.settings.stream.draws.size(), size_t(2) );
	EXPECT_EQ( int( graph.settings.stream.draws[0] ), -1 );
	EXPECT_FALSE( uf::graph::worldDrawsApplied( graph ) );
})

TEST(GraphWorldDraws_TheDrawsThatAreInMemoryAreThoseWhoseCommandIsNotEmpty, {
	Fixture f; pod::Graph graph;
	evictable( f, graph, 1 );
	graph.settings.stream.world = 0;
	auto& primitives = f.storage.primitives["crate"];
	EXPECT_EQ( uf::graph::worldDrawsResident( graph ), size_t(0) );
	primitives[0].drawCommand.indices = 6; primitives[0].drawCommand.vertices = 4;
	EXPECT_EQ( uf::graph::worldDrawsResident( graph ), size_t(1) );
	primitives[1].drawCommand.indices = 3;
	EXPECT_EQ( uf::graph::worldDrawsResident( graph ), size_t(2) );
})

TEST(GraphResidency_ShowingTheDrawsOfAnEvictedMeshAsksForItAndTheyAreShownWhenItHasCome, {
	Fixture f; pod::Graph graph;
	evictable( f, graph, 2 );
	hideAll( graph );
	EXPECT_TRUE( uf::graph::evictMesh( graph, 0 ) );
	auto& layout = graphdetail::layoutOf( f.storage );

	// asked to be shown, it is not: the mesh is asked for, and what asked is remembered
	EXPECT_FALSE( uf::graph::setHidden( graph, graph.nodes[0], false ) );
	EXPECT_TRUE( uf::graph::isHidden( graph, graph.nodes[0] ) );
	EXPECT_TRUE( uf::graph::meshState( graph, 0 ) == uf::graph::MESH_LOADING );
	EXPECT_EQ( uf::graph::loadingMeshes( f.storage ), size_t(1) );
	EXPECT_EQ( layout.wanted.size(), size_t(1) );
	// and what is asked to be hidden is not wanted any more
	uf::graph::setHidden( graph, graph.nodes[1], false ); EXPECT_EQ( layout.wanted.size(), size_t(2) );
	uf::graph::setHidden( graph, graph.nodes[1], true ); EXPECT_EQ( layout.wanted.size(), size_t(1) );
	// requesting what is evicted or loading is true, what is here is false
	EXPECT_TRUE( uf::graph::requestMesh( graph, 0 ) );

	f.storage.meshes["crate"] = quadOf<uint32_t>();
	graphdetail::meshArrived( graph, 0 );
	EXPECT_TRUE( uf::graph::meshState( graph, 0 ) == uf::graph::MESH_RESIDENT );
	EXPECT_EQ( uf::graph::evictedMeshes( f.storage ), size_t(0) );
	EXPECT_FALSE( uf::graph::isHidden( graph, graph.nodes[0] ) );
	EXPECT_TRUE( uf::graph::isHidden( graph, graph.nodes[1] ) );
	EXPECT_TRUE( layout.wanted.empty() );
	EXPECT_FALSE( uf::graph::requestMesh( graph, 0 ) ); // it is here
	// shown, it is not given up
	EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0 ) );
})

TEST(GraphResidency_AGivenUpMeshLetsGoOfItsDrawables, {
	Fixture f; pod::Graph graph;
	evictable( f, graph, 2 );
	auto& owner = f.entities.front();
	owner.getComponent<pod::Drawable>() = { 0x7FFFFFFFu, 0 }; // (none the renderer has: it keeps a given up one until the frames that may draw it are done)
	hideAll( graph );
	EXPECT_TRUE( uf::graph::evictMesh( graph, 0 ) );
	EXPECT_TRUE( owner.getComponent<pod::Drawable>().id == 0 );
})

// a material's sound for an event: its surface's (what its importer said), else the default's, else the engine's own (sounds/surfaces.json); a wave
// not twice in a row; none for an event no one says
TEST(GraphSounds_AMaterialSoundsAsItsSurfaceThenTheDefaults, {
	GraphHolder held;
	held.storage.materials["floor"] = pod::Material{};
	held.storage.materials["unsaid"] = pod::Material{};
	held.storage.surfaces["floor"] = "metal";
	auto& step = held.storage.sounds["metal"]["stepleft"];
	step.waves = { "a.wav", "b.wav" };
	step.volume = { 0.5f, 0.5f };
	EXPECT_TRUE( uf::graph::surfaceOf( held.graph, 0 ) == "metal" );
	EXPECT_TRUE( uf::graph::surfaceOf( held.graph, 1 ) == "default" );
	const auto first = uf::graph::soundOf( held.graph, 0, "stepleft" ), second = uf::graph::soundOf( held.graph, 0, "stepleft" );
	EXPECT_TRUE( ( first.filename == "a.wav" || first.filename == "b.wav" ) && second.filename != first.filename );
	EXPECT_NEAR( first.volume, 0.5f, 1.0e-6f );
	EXPECT_NEAR( first.pitch, 1.0f, 1.0e-6f );
	EXPECT_TRUE( uf::graph::soundOf( held.graph, 1, "stepleft" ).filename.starts_with( "snd://footstep/" ) ); // (the engine's own default)
	EXPECT_TRUE( uf::graph::soundOf( held.graph, 0, "strain" ).filename.empty() );
})

// a node's description is the same whichever form its graph is read from: as its importer made it, its export (a folder) and its export as one file (a pack);
// what its graph reads of a node itself is kept in its metadata (`test Graph`)
#if !UF_ENV_DREAMCAST
TEST(Graph_ANodeIsTheSameFromImportExportAndPack, {
	const uf::stl::string base = "user://cache/tests/graph-descriptions";
	uf::io::mkdir( base );
	uf::Serializer given;
	given["storage"]["own"] = true;
	given["root"] = base + "/";
	GraphHolder imported;
	imported.graph.name = base + "/model.gltf";
	imported.graph.metadata = given;
	auto& exporter = imported.graph.metadata["exporter"];
	exporter["pretty"] = false; exporter["encoding"] = "json"; exporter["compression"] = "none"; exporter["quantize"] = false; exporter["precision"] = 4;
	exporter["combined"] = false; exporter["encode buffers"] = true; exporter["unwrap"] = false; exporter["conversion"] = "";
	const char* const nodes[] = {
		R"({ "behaviors": [ "MoverBehavior" ], "mover": { "speed": 2, "distance": 1.5 }, "io": { "name": "door", "id": 7, "links": [ { "relation": "OnOpen", "target": "lamp", "data": { "input": "TurnOn" } } ] },
			"physics": { "type": "obb", "mass": 5, "gravity": [ null, -4, null ] } })",
		R"({ "light": { "power": 3, "color": [ 1, 0.5, 0.25 ] }, "region": { "id": 3 }, "sky": true, "debug": { "parent node transforms": false } })",
		R"({ "assets": [ "./script.lua" ], "zz said to its script": { "value": 1 }, "io": { "name": "scripted" } })",
	};
	for ( const char* metadata : nodes ) {
		auto& node = imported.graph.nodes.emplace_back();
		node.index = (int32_t) imported.graph.nodes.size() - 1;
		node.name = FMT_FORMAT( "node{}", node.index );
		node.metadata.deserialize( uf::stl::string( metadata ) );
		imported.graph.root.children.emplace_back( node.index );
	}
	uf::graph::loadSettings( imported.graph );
	imported.graph.exporter = uf::graph::exporterOf( imported.graph.metadata );
	const auto folder = uf::graph::save( imported.graph, imported.graph.name );
	imported.graph.exporter.pack = true;
	const auto packed = uf::graph::save( imported.graph, imported.graph.name );
	uf::graph::describe( imported.graph );
	EXPECT_TRUE( !imported.graph.nodes[1].metadata.contains( "light" ) && imported.graph.nodes[1].metadata.contains( "sky" ) ); // (its entity's in its description, its graph's kept)

	for ( const auto& path : { folder, packed } ) {
		GraphHolder read;
		uf::graph::load( read.graph, path, given );
		uf::graph::describe( read.graph );
		EXPECT_EQ( read.graph.nodes.size(), imported.graph.nodes.size() );
		for ( size_t i = 0; i < read.graph.nodes.size() && i < imported.graph.nodes.size(); ++i ) {
			const auto& a = imported.graph.nodes[i].description, & b = read.graph.nodes[i].description;
			UF_EXPECT_( a && b && uf::description::toStream( *a ) == uf::description::toStream( *b ), "EXPECT", "node {} of {} is another: {} vs {}", i, path,
				a ? ext::json::encode( uf::description::toJson( *a ) ) : "", b ? ext::json::encode( uf::description::toJson( *b ) ) : "" );
			EXPECT_TRUE( read.graph.nodes[i].metadata == imported.graph.nodes[i].metadata );
		}
	}
	const auto& door = *imported.graph.nodes[0].description;
	EXPECT_EQ( door.id.text(), uf::stl::string( "7" ) );
	EXPECT_EQ( uf::description::json( door.values, "io.name" ).as<uf::stl::string>( "" ), uf::stl::string( "door" ) );
	EXPECT_FALSE( imported.graph.nodes[2].description->pending.empty() ); // (what its script may declare)
})
#endif

// a saved graph's description as its bytes (a pack's graph.json) reads back as what it was: every one under data/ (what its tables say, its nodes and
// what its importer made the same), its bytes made again from what was read the same bytes (`test GraphNative`)
#if !UF_ENV_DREAMCAST
TEST(GraphNative_ASavedGraphsDescriptionReadsBackFromItsBytes, {
	const uf::stl::string base = uf::vfs::resolveBase( "data://" );
	size_t files = 0;
	for ( const char* folder : { "scenes", "models" } ) {
		for ( const auto& entry : std::filesystem::recursive_directory_iterator( ( base + folder ).c_str() ) ) {
			if ( !entry.is_regular_file() || entry.path().filename() != "graph.json" ) continue;
			const uf::stl::string relative = std::filesystem::relative( entry.path(), base.c_str() ).generic_string().c_str();
			if ( relative.find( "/zz_" ) != uf::stl::string::npos ) continue;
			const auto uri = "data://" + relative;
			ext::json::Value json;
			if ( !uf::graph::readDescription( uri, json ) ) continue;
			++files;
			uf::stl::vector<uint8_t> bytes, again;
			uf::stl::vector<uf::stl::string> unsaid;
			if ( !uf::graph::toNative( json, bytes, &unsaid ) ) continue; // (an older export's, with what no reader reads now: exported again, it has its bytes)
			ext::json::Value read;
			UF_EXPECT_( uf::graph::fromNative( bytes, read ), "EXPECT", "{}: its bytes do not read", uri );
			for ( const char* table : { "meshes", "images", "nodes", "primitives", "bvhs", "skins", "colliders" } ) {
				const size_t said = ext::json::isArray( json[table] ) ? json[table].size() : 0, got = ext::json::isArray( read[table] ) ? read[table].size() : 0;
				UF_EXPECT_( said == got, "EXPECT", "{}: {} {} read back as {}", uri, said, table, got );
			}
			pod::Graph::Made was, now;
			uf::graph::loadMade( was, json["metadata"] );
			uf::graph::loadMade( now, read["metadata"] );
			UF_EXPECT_( was.regions.size() == now.regions.size() && was.chunks.size() == now.chunks.size() && was.lightmaps.size() == now.lightmaps.size() && was.surfaces.size() == now.surfaces.size(), "EXPECT", "{}: what its importer made read back as another", uri );
			UF_EXPECT_( uf::graph::toNative( read, again ) && again == bytes, "EXPECT", "{}: its bytes made again from what was read are other bytes", uri );
		}
	}
	EXPECT_GE( files, (size_t) 1 );
})
#endif
