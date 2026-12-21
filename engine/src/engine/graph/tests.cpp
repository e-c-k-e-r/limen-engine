#include <uf/engine/description/description.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/io/io.h>
#include <uf/utils/renderer/backend.h>
#include <uf/engine/gi/static.h>
#include <uf/engine/nav/nav.h>
#include <uf/engine/animation/animator.h>
#include <uf/engine/graph/visibility.h>
#include <uf/engine/graph/residency.h>
#include <uf/utils/math/physics/impl.h>
#include <uf/utils/time/time.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/tests/tests.h>
#include <uf/utils/io/vfs.h>
#include <uf/engine/asset/pack.h>
#include <filesystem>

#include "graph_internal.h"
#include "../ext/baking/behavior.h"

namespace {
	// what a description says of a graph (its `graph` block), as one of its layers
	std::shared_ptr<const uf::description::Description> graphSaid( const ext::json::Value& graph ) { ext::json::Value said; said["graph"] = graph; return uf::description::fromKeys( said ); }
	std::shared_ptr<const uf::description::Description> graphSaid( const char* text ) { ext::json::Value graph; ext::json::decode( graph, uf::stl::string( text ) ); return graphSaid( graph ); }
	// how these tests' exports are written (what entities/model.json gives every model)
	void plainly( uf::graph::ImportContext& import ) { auto& e = import.exporter; e.pretty = false; e.encoding = "json"; e.compression = "none"; e.quantize = false; e.precision = 4; e.combined = false; }
	// written where its model is named, as its exporter says
	uf::stl::string saved( uf::graph::ImportContext& import ) { return uf::graph::save( import, import.exporter, import.model->uri ); }
	// what its importer said of a node: its description's keys
	ext::json::Value keysOf( const pod::Node& node ) { auto file = node.description ? uf::description::toJson( *node.description ) : ext::json::Value(); return ext::json::isObject( file ) && file.contains( "metadata" ) ? file["metadata"] : ext::json::object(); }
	// what an entity's description says, as these layers (farthest first): what an instance's root reads its tables from
	void describedAs( uf::Object& root, const uf::stl::vector<std::shared_ptr<const uf::description::Description>>& layers ) {
		auto& origin = root.getComponent<uf::description::Origin>();
		origin = {};
		for ( const auto& layer : layers ) if ( layer ) { origin.over.emplace_back( layer.get() ); origin.own.emplace_back( layer ); }
	}
	// what an instance put in its storage given back (its root's instance's)
	bool releaseInstance( uf::Object& root ) { auto* instance = uf::graph::instanceOf( root ); return instance && uf::graph::release( *instance ); }
}

#include <deque>
#include <cstring>

// a graph's tables are read from its description, each where what reads it is (its importer's, its instance's on its root: draws, lights, rig), all of each:
// what it does not say is the table's default, an older key read by its new name, a name in any case (`test GraphTables`)
TEST(GraphTables_AreReadFromItsDescriptionAndWhatItDoesNotSayIsTheirDefault, {
	uf::Object root;
	auto& importer = root.getComponent<uf::graph::Importer>();
	EXPECT_FALSE( uf::graph::skinned( root ) );
	EXPECT_FALSE( uf::graph::drawDefaultsOf( root ).drawArmature );
	EXPECT_TRUE( uf::graph::drawDefaultsOf( root ).render );
	EXPECT_TRUE( importer.lightmap == uf::property::Toggle::AUTO );
	::describedAs( root, { ::graphSaid( R"({ "renderer": { "skinned": true, "cull mode": "FRONT", "front face": "ccw" }, "debug": { "draw": { "armature": true }, "static": true },
		"shaders": { "depth": { "fragmment": "/old/depth.spv" } }, "lights": { "lightmap": false, "scale": 2 }, "stream": { "enabled": true, "radius": 0 }, "animations": { "animation": "walk" } })" ) } );
	graphdetail::readDefaults( root );
	uf::description::load( uf::graph::layersOf( root ), uf::graph::importerTable(), &importer );
	const auto& draws = uf::graph::drawDefaultsOf( root );
	EXPECT_TRUE( uf::graph::skinned( root ) );
	EXPECT_TRUE( draws.drawArmature );
	EXPECT_TRUE( draws.cull == uf::renderer::Cull::FRONT );
	EXPECT_EQ( draws.frontFace, (uint8_t) uf::graph::DrawDefaults::CCW );
	EXPECT_EQ( draws.shaders.depth, uf::stl::string( "/old/depth.spv" ) );
	const auto& lights = root.getComponent<uf::graph::LightDefaults>();
	EXPECT_NEAR( lights.scale, 2.0f, 1.0e-6f );
	EXPECT_TRUE( lights.still );
	EXPECT_TRUE( importer.lightmap == uf::property::Toggle::OFF );
	EXPECT_TRUE( importer.stream.enabled == uf::property::Toggle::ON );
	EXPECT_EQ( uf::animator::build( root )->rigging.animations.animation, uf::stl::string( "walk" ) );
	// read again: what it does not say now is its default again
	::describedAs( root, { ::graphSaid( R"({ "renderer": { "separate": true } })" ) } );
	graphdetail::readDefaults( root );
	EXPECT_FALSE( uf::graph::skinned( root ) );
	EXPECT_TRUE( draws.separate );
	EXPECT_EQ( draws.shaders.depth, uf::stl::string( "/graph/depth/frag.spv" ) );
	EXPECT_NEAR( lights.scale, 1.0f, 1.0e-6f );
	EXPECT_TRUE( uf::animator::build( root )->rigging.animations.animation.empty() );
})

// what its importer says of its lightmaps (shapes that have none, a town, geometry held by the mapper: off) is what a model's are, the template its
// entity imports (entities/model.json) saying nothing of them over it: else a graph beside another's bake takes that bake as its own (`test GraphTables`)
TEST(GraphTables_AnImportersLightmapsOffIsNotUndoneByTheModelTemplate, {
	uf::graph::ImportContext import;
	uf::description::Builder said;
	said.set( "graph.lights.lightmap", uf::property::Toggle::OFF );
	uf::graph::ownModel( import ).imported = std::make_shared<const uf::description::Description>( said.build() );
	// (an entity as dctest's props.json is: the template, and its own)
	ext::json::Value file;
	ext::json::decode( file, uf::stl::string( R"({ "import": "/model.json", "metadata": { "graph": { "baking": { "enabled": false } } } })" ) );
	const auto entity = std::make_shared<const uf::description::Description>( uf::description::fromJson( file, "scene://dctest/props.json" ) );
	auto chain = entity->chain();
	std::reverse( chain.begin(), chain.end() );
	for ( const auto* layer : chain ) import.layers.emplace_back( layer == entity.get() ? entity : std::shared_ptr<const uf::description::Description>( std::shared_ptr<const uf::description::Description>(), layer ) );
	EXPECT_EQ( uf::description::jsonOf( chain, "graph.renderer.cull mode" ).as<uf::stl::string>( "" ), uf::stl::string( "back" ) ); // (the template is read)
	uf::description::load( uf::graph::layersOf( import ), uf::graph::importerTable(), &import.importer );
	EXPECT_TRUE( import.importer.lightmap == uf::property::Toggle::OFF );
})

// what an entity made of a file would say of its graph is that file's chain: what a model is exported with where none of it is spawned (a delayed asset,
// one away with its region), not the template's defaults (dctest's CesiumMan, its x turned over by `renderer.invert`'s) (`test GraphTables`)
TEST(GraphTables_AFileThatLoadsAModelSaysWhatItIsReadWith, {
	const uf::stl::string folder = "user://tmp/graph-tables/";
	uf::vfs::mkdir( folder );
	const uf::stl::string text = R"({ "import": "/model.json", "metadata": { "graph": { "renderer": { "invert": false } } } })";
	uf::vfs::write( folder + "animated.json", text.data(), text.size() );
	uf::description::forget( folder + "animated.json" ); // (another's of the name, read within the same second)
	uf::graph::ImportContext import;
	import.layers = uf::graph::descriptionOf( folder + "animated.json" );
	EXPECT_EQ( import.layers.size(), (size_t) 2 ); // (the template, then it)
	uf::description::load( uf::graph::layersOf( import ), uf::graph::importerTable(), &import.importer );
	EXPECT_FALSE( import.importer.invert );
	EXPECT_EQ( uf::description::jsonOf( uf::graph::layersOf( import ), "graph.renderer.cull mode" ).as<uf::stl::string>( "" ), uf::stl::string( "back" ) ); // (the template's)
})

// an older key is found by its new name's property, and written as its new name (the old one taken out) (`test GraphTables`)
TEST(GraphTables_AnOlderKeyIsTheSamePropertyAndIsWrittenByItsNewName, {
	const auto& table = uf::graph::DrawDefaults::properties();
	const auto* property = table.find( "graph.shaders.depth.fragmment" );
	EXPECT_TRUE( property && property == table.find( "graph.shaders.depth.fragment" ) );
	uf::graph::DrawDefaults draws;
	EXPECT_EQ( uf::property::set( table, &draws, "graph.shaders.depth.fragmment", ext::json::Value( "/a.spv" ) ), uf::stl::string( "" ) );
	EXPECT_EQ( draws.shaders.depth, uf::stl::string( "/a.spv" ) );
	ext::json::Value said;
	said["graph"]["shaders"]["depth"]["fragmment"] = "/b.spv";
	uf::property::save( table, &draws, said );
	EXPECT_EQ( said["graph"]["shaders"]["depth"]["fragment"].as<uf::stl::string>( "" ), uf::stl::string( "/a.spv" ) );
	EXPECT_FALSE( said["graph"]["shaders"]["depth"].contains( "fragmment" ) );
	// a toggle: true, false, or "auto", written as it was said
	const auto& importer = uf::graph::importerTable();
	uf::graph::Importer read;
	EXPECT_EQ( uf::property::set( importer, &read, "graph.lights.lightmap", ext::json::Value( true ) ), uf::stl::string( "" ) );
	EXPECT_TRUE( uf::property::get( importer, &read, "graph.lights.lightmap" ).as<bool>( false ) );
	EXPECT_EQ( uf::property::set( importer, &read, "graph.stream.enabled", ext::json::Value( "auto" ) ), uf::stl::string( "" ) );
	EXPECT_EQ( uf::property::get( importer, &read, "graph.stream.enabled" ).as<uf::stl::string>( "" ), uf::stl::string( "auto" ) );
	EXPECT_FALSE( uf::property::set( importer, &read, "graph.stream.enabled", ext::json::Value( "sometimes" ) ).empty() );
})

// an entity's graph's tables are its properties at their paths (`graph.renderer.skinned`), set where they are (its instance's tables on it, its root: its
// importer, draws, lights, baker and rig), each change making again what it makes; what an export reads it again with is what its entity says with what
// was changed of them over it, not what its importer made (`test GraphTables`)
TEST(GraphTables_AnEntitysGraphIsSetByItsPropertysNameAndExportedWithTheChange, {
	uf::Object o;
	{ ext::json::Value said; ext::json::decode( said, uf::stl::string( R"({ "graph": { "renderer": { "cull mode": "front" } } })" ) ); uf::description::describe( o, said ); }
	// (its instance's root: its tables on it)
	o.getComponent<uf::graph::Instance>();
	uf::graph::ownModel( o ).imported = ::graphSaid( R"({ "renderer": { "cull mode": "front" }, "ik": [ { "name": "arm", "joints": [ "a", "b" ] } ] })" ); // (its importer's ik)
	auto& importer = o.getComponent<uf::graph::Importer>();
	o.getComponent<uf::graph::Exporter>();
	graphdetail::readDefaults( o );
	auto& baker = o.getComponent<ext::BakingBehavior::Metadata>();
	baker.active = true;
	auto& animator = *uf::animator::build( o );
	EXPECT_EQ( animator.rigging.ik.size(), (size_t) 1 ); // (its importer's)
	animator.rig.stale = false;
	EXPECT_EQ( uf::property::set( o, "graph.debug.draw.armature", ext::json::Value( true ) ), uf::stl::string( "" ) );
	EXPECT_TRUE( uf::graph::drawDefaultsOf( o ).drawArmature );
	EXPECT_EQ( uf::property::get( o, "graph.renderer.cull mode" ).as<uf::stl::string>( "" ), uf::stl::string( "front" ) );
	EXPECT_EQ( uf::property::set( o, "graph.animations.speed", ext::json::Value( 2.0 ) ), uf::stl::string( "" ) );
	EXPECT_NEAR( animator.rigging.animations.speed, 2.0f, 1.0e-6f );
	EXPECT_FALSE( animator.rig.stale ); // (what it plays, not its rig)
	EXPECT_EQ( uf::property::set( o, "graph.ik", ext::json::Value() ), uf::stl::string( "" ) ); // (its default: none)
	EXPECT_TRUE( animator.rig.stale );
	EXPECT_FALSE( uf::property::set( o, "graph.renderer.cull mode", ext::json::Value( "sideways" ) ).empty() );
	EXPECT_EQ( uf::property::set( o, "graph.lights.scale", ext::json::Value( 3.0 ) ), uf::stl::string( "" ) );
	EXPECT_EQ( uf::property::set( o, "graph.baking.enabled", ext::json::Value( false ) ), uf::stl::string( "" ) );
	EXPECT_FALSE( baker.active ); // (baked as it says now)
	ext::json::Value grid; for ( const uint32_t cells : { 2u, 1u, 2u } ) grid.emplace_back( cells );
	EXPECT_EQ( uf::property::set( o, "graph.grid.size", grid ), uf::stl::string( "" ) );
	EXPECT_EQ( importer.grid.size.x, 2u );
	EXPECT_TRUE( ext::json::isNull( uf::property::get( o, "graph.player" ) ) ); // (read off its layers as it is put in the scene: no table of it is its)
	baker.root = "user://elsewhere"; // (made of its graph's folder as it is made)

	uf::stl::vector<const uf::description::Description*> layers;
	const auto described = uf::graph::descriptionOf( o );
	for ( const auto& layer : described ) layers.emplace_back( layer.get() );
	EXPECT_TRUE( uf::description::jsonOf( layers, "graph.debug.draw.armature" ).as<bool>( false ) );
	EXPECT_NEAR( uf::description::jsonOf( layers, "graph.animations.speed" ).as<float>( 0.0f ), 2.0f, 1.0e-6f );
	EXPECT_EQ( uf::description::jsonOf( layers, "graph.renderer.cull mode" ).as<uf::stl::string>( "" ), uf::stl::string( "front" ) );
	const auto ik = uf::description::jsonOf( layers, "graph.ik" );
	EXPECT_TRUE( ext::json::isArray( ik ) && ik.empty() ); // (taken off: none, said)
	EXPECT_NEAR( uf::description::jsonOf( layers, "graph.lights.scale" ).as<float>( 0.0f ), 3.0f, 1.0e-6f );
	EXPECT_FALSE( uf::description::jsonOf( layers, "graph.baking.enabled" ).as<bool>( true ) );
	auto cells = uf::description::jsonOf( layers, "graph.grid.size" );
	EXPECT_TRUE( ext::json::isArray( cells ) && cells.size() == 3 && cells[0].as<uint32_t>( 0 ) == 2u );
	EXPECT_TRUE( ext::json::isNull( uf::description::jsonOf( layers, "graph.baking.root" ) ) ); // (its graph's folder: made of it, not said)
})

// a name two of an entity's tables have is set in one: on a node that loads a model of its own, `graph.renderer.front face`, `cull mode` and
// `graph.shaders.fragment` are that model's draw defaults (its own overrides of them are its graph's, unset), on another node its overrides';
// `graph.baking.resolution` is a graph's importer's alone (its baker bakes at the page its model was laid out at) (`test GraphTables`)
TEST(GraphTables_ANameTwoOfAnEntitysTablesHaveIsSetInOne, {
	uf::Object node;
	{ ext::json::Value said; ext::json::decode( said, uf::stl::string( R"({ "system": { "assets": [ "test://tables/model.glb" ] } })" ) ); uf::description::describe( node, said ); }
	EXPECT_TRUE( pod::Drawable::Overrides::loadsModel( node ) );
	auto& overrides = node.getComponent<pod::Drawable>().overrides;
	// (the root of the model it loads: its instance's tables on it)
	node.getComponent<uf::graph::Instance>();
	auto& importer = node.getComponent<uf::graph::Importer>();
	graphdetail::readDefaults( node );
	node.getComponent<ext::BakingBehavior::Metadata>();
	EXPECT_EQ( uf::property::set( node, "graph.renderer.cull mode", ext::json::Value( "none" ) ), uf::stl::string( "" ) );
	EXPECT_TRUE( uf::graph::drawDefaultsOf( node ).cull == uf::renderer::Cull::NONE );
	EXPECT_EQ( (int) overrides.cull, 0xFF );
	EXPECT_TRUE( uf::property::find( node, "graph.renderer.front face" ).binding->table == &uf::graph::DrawDefaults::properties() );
	ext::json::Value red; for ( const float c : { 1.0f, 0.0f, 0.0f, 1.0f } ) red.emplace_back( c );
	EXPECT_EQ( uf::property::set( node, "color", red ), uf::stl::string( "" ) ); // (its overrides' own names: its)
	EXPECT_NEAR( overrides.color.y, 0.0f, 0.0f );
	ext::json::Value page; for ( const uint32_t texels : { 512u, 512u } ) page.emplace_back( texels );
	EXPECT_EQ( uf::property::set( node, "graph.baking.resolution", page ), uf::stl::string( "" ) );
	EXPECT_EQ( importer.page.x, 512u );
	EXPECT_TRUE( uf::property::find( node, "graph.baking.resolution" ).binding->table == &uf::graph::importerTable() );

	uf::Object plain; // (a node that loads none: its own)
	auto& own = plain.getComponent<pod::Drawable>().overrides;
	EXPECT_FALSE( pod::Drawable::Overrides::loadsModel( plain ) );
	EXPECT_EQ( uf::property::set( plain, "graph.renderer.cull mode", ext::json::Value( "front" ) ), uf::stl::string( "" ) );
	EXPECT_EQ( (int) own.cull, (int) uf::renderer::Cull::FRONT );
	EXPECT_TRUE( uf::property::find( plain, "graph.renderer.cull mode" ).binding->table == &pod::Drawable::Overrides::ofDefaults() );
})

namespace {
	// an import with a store of its own (what ofHolder finds it in), held while it is (another may be given it too)
	struct GraphHolder {
		uf::graph::ImportContext import;
		std::shared_ptr<uf::Component> store;
		GraphHolder() { uf::graph::storeOf( import ); store = import.store; }
		uf::graph::Resources& resources() { return store->getComponent<uf::graph::Resources>(); }
		// an instance of what it read on `root`, held in its store (what process makes of it, its nodes' entities left to the test)
		uf::graph::Instance& on( uf::Object& root ) {
			auto& instance = root.getComponent<uf::graph::Instance>();
			instance.model = import.model;
			instance.hold.home = store.get();
			instance.hold.alive = resources().mutex;
			return instance;
		}
	};
}

namespace {
	void settle( uf::Object& o ) { o.getComponent<uf::ObjectBehavior::Metadata>(); o.getComponent<pod::Transform<>>(); }

	// a holder's renderer scene, let go with it
	struct RendererScene {
		uf::Component& holder;
		RendererScene( uf::Component& h ) : holder( h ) { uf::graph::initialize( holder.getComponent<uf::graph::Drawn>() ); }
		~RendererScene() { uf::graph::destroy( holder ); }
	};
	// an object with `joints` joints, of a mesh of its own
	uf::renderer::ObjectId skinnedObject( uf::Component& holder, uint32_t joints ) {
		auto& resources = holder.getComponent<uf::graph::Resources>();
		auto& drawn = holder.getComponent<uf::graph::Drawn>();
		resources.meshes["body"];
		return uf::renderer::addObject( drawn.scene, graphdetail::meshIdOf( drawn, resources, "body" ), joints );
	}
	// the joints as laid out
	uf::stl::vector<pod::Matrix4f> jointsOf( uf::Component& holder ) {
		const auto scene = holder.getComponent<uf::graph::Drawn>().scene;
		uf::renderer::updateScene( scene );
		return uf::renderer::sceneArrays( scene ).joints;
	}
}

TEST(GraphIdle_AGraphThatIsNeitherAnimatedNorStreamedSleeps, {
	uf::Object o;
	GraphHolder holder;
	holder.on( o );
	settle( o );
	uf::ObjectBehavior::tick( o );
	EXPECT_TRUE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
})

TEST(GraphIdle_ASkinnedOrStreamedGraphKeepsTicking, {
	{
		uf::Object o;
		GraphHolder holder;
		o.getComponent<uf::graph::DrawDefaults>().skinned = true;
		holder.on( o );
		settle( o );
		uf::ObjectBehavior::tick( o );
		EXPECT_FALSE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
	}
	{
		uf::Object o;
		GraphHolder holder;
		o.getComponent<uf::graph::Streaming>().enabled = true;
		holder.on( o );
		settle( o );
		uf::ObjectBehavior::tick( o );
		EXPECT_FALSE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
	}
})

TEST(GraphIdle_ReallocatedBuffersKeepAGraphAwakeUntilTheyAreBound, {
	uf::Object o;
	GraphHolder holder;
	holder.on( o );
	settle( o );
	uf::graph::ofHolder<uf::graph::Drawn>( o ).shouldRebind = true;
	uf::ObjectBehavior::tick( o );
	EXPECT_FALSE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
	uf::graph::ofHolder<uf::graph::Drawn>( o ).shouldRebind = false;
	uf::ObjectBehavior::tick( o );
	EXPECT_TRUE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
})

// posed skins and animations beside the queue (`test GraphPose`, `GraphPlayers`)
namespace {
	struct Creature {
		GraphHolder holder;
		RendererScene scene{ *holder.store };
		pod::Skin* skin = NULL;
		Creature() {
			auto& model = uf::graph::ownModel( holder.import );
			model.nodes.resize( 3 );
			model.nodes[0].skin = 0;
			model.nodes[1].parent = 0; model.nodes[2].parent = 1;
			uf::graph::builderOf( holder.import, 2 ).position( { 0, 1, 0 } );
			model.skins.emplace_back( "skin" );
			skin = &holder.resources().skins["skin"];
			skin->joints = { 1, 2 };
			pod::Transform<> rest;
			skin->inverseBindMatrices = { uf::matrix::identity(), {} };
			rest.position = { 0, 1, 0 };
			skin->inverseBindMatrices[1] = uf::matrix::inverse( uf::transform::model( rest ) );
			uf::graph::describe( holder.import ); // (its builders its nodes' descriptions: where its Animator puts its joints)
			holder.on( root );
			root.getComponent<uf::graph::DrawDefaults>().skinned = true;
			uf::graph::setEntity( root, 0, &body ); body.getComponent<pod::Drawable>().object = ::skinnedObject( *holder.store, 2 );
		}
		uf::Object body; // (its skinned node's entity: its drawable's object is where its joints go)
		// where a point goes through the joint
		pod::Vector3f through( size_t joint, const pod::Vector3f& point ) {
			const auto joints = ::jointsOf( *holder.store );
			return joint < joints.size() ? uf::matrix::multiply<float>( joints[joint], point, 1.0f ) : pod::Vector3f{ 1.0e9f, 1.0e9f, 1.0e9f };
		}
		// its instance's root, its skeleton as process gives it (the root's Animator): what plays clips
		uf::Object root;
		uf::Animator& animator() { return *uf::animator::build( root ); }
	};
}

TEST(GraphPose_ASkinThatIsNotPosedIsInItsBindPose, {
	Creature c;
	auto& animator = c.animator();
	uf::animator::pose( &animator, 2 ).orientation = { 0, 0, std::sqrt( 0.5f ), std::sqrt( 0.5f ) };
	uf::graph::updateAnimation( c.root, 0.0f );
	auto point = c.through( 1, { 0, 2, 0 } );
	EXPECT_NEAR( point.x, 0.0f, 1.0e-4f ); EXPECT_NEAR( point.y, 2.0f, 1.0e-4f );
})

TEST(GraphPose_APosedSkinMakesItsJointsOnceAndAgainWhenToldItMoved, {
	Creature c;
	c.skin->posed = true;
	auto& animator = c.animator();
	uf::animator::pose( &animator, 2 ).orientation = { 0, 0, std::sqrt( 0.5f ), std::sqrt( 0.5f ) }; // a quarter turn about z
	uf::graph::updateAnimation( c.root, 0.0f );
	auto point = c.through( 1, { 0, 2, 0 } );
	EXPECT_NEAR( point.x, -1.0f, 1.0e-4f ); EXPECT_NEAR( point.y, 1.0f, 1.0e-4f );
	EXPECT_TRUE( c.skin->settled );

	// a pose does not move: the joints are not made again for a node that was turned back
	uf::animator::pose( &animator, 2 ).orientation = { 0, 0, 0, 1 };
	uf::graph::updateAnimation( c.root, 0.0f );
	point = c.through( 1, { 0, 2, 0 } );
	EXPECT_NEAR( point.x, -1.0f, 1.0e-4f );

	// until it is told
	c.skin->settled = false;
	uf::graph::updateAnimation( c.root, 0.0f );
	point = c.through( 1, { 0, 2, 0 } );
	EXPECT_NEAR( point.x, 0.0f, 1.0e-4f ); EXPECT_NEAR( point.y, 2.0f, 1.0e-4f );
})

TEST(GraphAnimation_GraphsThatPlayTheSameAnimationEachGoThroughItAtItsOwnTimeAndNotAsManyTimesAsFast, {
	Creature a, b;
	a.holder.resources().skins = b.holder.resources().skins;
	b.root.getComponent<uf::graph::Instance>().hold.home = a.holder.store.get(); // (both in a's)
	b.root.getComponent<uf::graph::Instance>().hold.alive = a.holder.resources().mutex;
	auto& animation = a.holder.resources().animations["clip"];
	animation.name = "clip"; animation.end = 1.0f;
	auto& sampler = animation.samplers.emplace_back();
	sampler.interpolator = "LINEAR"; sampler.inputs = { 0.0f, 1.0f };
	sampler.outputs = { pod::Vector4f{ 0, 0, 0, 1 }, pod::Vector4f{ 0, 0, std::sqrt( 0.5f ), std::sqrt( 0.5f ) } };
	auto& channel = animation.channels.emplace_back();
	channel.path = "rotation"; channel.node = 2; channel.sampler = 0;
	for ( auto* creature : { &a, &b } ) { uf::graph::ownModel( creature->root ).animations.emplace_back( "clip" ); creature->animator().sequence.emplace( "clip" ); }
	for ( int i = 0; i < 15; ++i ) { uf::graph::updateAnimation( a.root, 1.0f / 60.0f ); uf::graph::updateAnimation( b.root, 1.0f / 60.0f ); }
	EXPECT_NEAR( uf::animator::of( a.root )->time, 0.25f, 1.0e-4f );
	EXPECT_NEAR( uf::animator::of( b.root )->time, 0.25f, 1.0e-4f );
})

TEST(GraphPlayers_AnAnimationPlaysOnTheNodesOfItsSkinAndLoops, {
	Creature c;
	c.skin->posed = true;
	auto& animation = c.holder.resources().animations["clip"];
	animation.name = "clip";
	animation.end = 1.0f;
	auto& sampler = animation.samplers.emplace_back();
	sampler.interpolator = "LINEAR";
	sampler.inputs = { 0.0f, 1.0f };
	sampler.outputs = { pod::Vector4f{ 0, 0, 0, 1 }, pod::Vector4f{ 0, 0, std::sqrt( 0.5f ), std::sqrt( 0.5f ) } }; // a quarter turn about z in a second
	auto& channel = animation.channels.emplace_back();
	channel.path = "rotation"; channel.node = 2; channel.sampler = 0;
	auto& model = uf::graph::ownModel( c.root );
	model.animations.emplace_back( "clip" );
	auto& said = model.players.emplace_back();
	said.name = "clip"; said.skin = 0; said.loop = true;
	auto& animator = c.animator();
	const auto turned = [&]() { return uf::animator::pose( &animator, 2 ).orientation.z; };

	// half way: an eighth of a turn, and the joints follow it
	uf::graph::updateAnimation( c.root, 0.5f );
	EXPECT_NEAR( turned(), std::sin( 0.125f * 3.14159265f ), 1.0e-3f ); // a turn of 45 degrees: sin of half of it
	auto point = c.through( 1, { 0, 2, 0 } );
	EXPECT_NEAR( point.x, -std::sqrt( 0.5f ), 1.0e-3f ); EXPECT_NEAR( point.y, 1.0f + std::sqrt( 0.5f ), 1.0e-3f );

	// a second and a quarter in: it has started again, a quarter of the way along
	uf::graph::updateAnimation( c.root, 0.75f );
	EXPECT_NEAR( turned(), std::sin( 0.0625f * 3.14159265f ), 1.0e-3f );

	// one that does not loop stays at its end
	animator.players[0].loop = false;
	uf::graph::updateAnimation( c.root, 5.0f );
	EXPECT_NEAR( turned(), std::sqrt( 0.5f ), 1.0e-3f );
})

TEST(GraphPose_AJointOfADeepChainIsWhereItsParentsPutIt, {
	GraphHolder holder;
	RendererScene scene( *holder.store );
	auto& import = holder.import;
	const int32_t count = 41;
	auto& model = uf::graph::ownModel( import );
	model.nodes.resize( count );
	for ( int32_t i = 0; i < count; ++i ) {
		model.nodes[i].parent = i - 1;
		if ( i > 0 ) uf::graph::builderOf( import, i ).position( { 0, 0.1f, 0.01f * i } );
	}
	model.nodes[0].skin = 0;
	model.skins.emplace_back( "skin" );
	auto& skin = holder.resources().skins["skin"];
	for ( int32_t i = 1; i < count; ++i ) {
		skin.joints.emplace_back( i );
		skin.inverseBindMatrices.emplace_back( uf::matrix::inverse( uf::graph::placeOf( import, i ) ) );
	}
	uf::graph::builderOf( import, 0 ).position( { 1, 2, 3 } );
	for ( int32_t i = 1; i < count; ++i ) uf::graph::builderOf( import, i ).orientation( uf::quaternion::axisAngle( pod::Vector3f{ std::sin( (float) i ), std::cos( (float) i ), 0.5f }, 0.04f * i ) );
	uf::graph::describe( import ); // (its builders its nodes' descriptions: where its Animator puts its joints)
	uf::Object body, root;
	holder.on( root );
	root.getComponent<uf::graph::DrawDefaults>().skinned = true;
	uf::graph::setEntity( root, 0, &body ); body.getComponent<pod::Drawable>().object = ::skinnedObject( *holder.store, count - 1 );
	uf::animator::build( root )->sequence.emplace( "none" ); // (a clip playing: posed)
	holder.resources().animations["none"].end = 1.0f;
	uf::graph::updateAnimation( root, 0.0f );
	const pod::Matrix4f inverseModel = uf::matrix::inverse( uf::graph::placeOf( model, 0 ) );
	const auto joints = ::jointsOf( *holder.store );
	EXPECT_EQ( joints.size(), size_t( count - 1 ) );
	if ( joints.size() != size_t( count - 1 ) ) return;
	float worst = 0.0f;
	for ( int32_t i = 1; i < count; ++i ) {
		const pod::Matrix4f expected = inverseModel * uf::graph::placeOf( model, i ) * skin.inverseBindMatrices[i - 1];
		const pod::Vector3f point = { 0.3f, -0.2f, 0.7f };
		const auto a = uf::matrix::multiply<float>( joints[i - 1], point, 1.0f ), b = uf::matrix::multiply<float>( expected, point, 1.0f );
		worst = std::max( worst, uf::vector::norm( a - b ) );
	}
	EXPECT_LT( worst, 1.0e-3f );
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
	uf::graph::ownModel( written.import ).uri = base + "/model.gltf";
	::plainly( written.import );
	uf::graph::ownModel( written.import ).samplers = { "pixels", "tiles" };
	auto& pixels = written.resources().samplers[ "pixels" ];
	pixels.min = pixels.mag = pod::TextureSampler::Filter::NEAREST;
	pixels.u = pixels.v = pixels.w = pod::TextureSampler::Address::CLAMP_TO_EDGE;
	auto& tiles = written.resources().samplers[ "tiles" ];
	tiles.u = pod::TextureSampler::Address::MIRRORED_REPEAT;
	tiles.v = pod::TextureSampler::Address::CLAMP_TO_EDGE;
	const auto path = ::saved( written.import );

	GraphHolder read;
	read.import.layers = { ::graphSaid( R"({ "storage": { "own": true } })" ) }; // kept in the holder's store, not handed to the scene's
	uf::graph::load( read.import, path );
	EXPECT_EQ( read.import.model->samplers.size(), size_t(2) );
	for ( size_t i = 0; i < read.import.model->samplers.size() && i < 2; ++i ) {
		const auto& from = written.resources().samplers.map.at( written.import.model->samplers[i] );
		const auto& to = read.resources().samplers.map.at( read.import.model->samplers[i] );
		EXPECT_TRUE( to.min == from.min && to.mag == from.mag );
		EXPECT_TRUE( to.u == from.u && to.v == from.v && to.w == from.w );
	}
})

// an export says what its reading made of its tables (not what it was given: what loads it says that), and read again with what it was given its importer's
// and its draw defaults are what they were (`test GraphTables`)
TEST(GraphTables_AnExportSaysWhatItsReadingMadeAndIsReadBackTheSame, {
	const uf::stl::string base = "user://cache/tests/graph-settings";
	uf::io::mkdir( base );
	const auto given = ::graphSaid( R"({ "key": "Model", "storage": { "own": true }, "renderer": { "skinned": true, "cull mode": "front" }, "animations": { "animation": "walk", "speed": 2 },
		"shaders": { "depth": { "fragmment": "/old/depth.spv" } }, "stream": { "enabled": false } })" ); // (an entity's: what loads it)
	GraphHolder written;
	uf::graph::ownModel( written.import ).uri = base + "/model.gltf";
	written.import.layers = { given };
	// what its importer made of it, under what it was given
	uf::graph::ownModel( written.import ).imported = ::graphSaid( R"({ "ik": [ { "name": "arm", "joints": [ "shoulder", "elbow" ] } ], "renderer": { "cull mode": "none" }, "lights": { "lightmap": false }, "baking": { "enabled": false } })" );
	uf::description::load( uf::graph::layersOf( written.import ), uf::graph::importerTable(), &written.import.importer );
	uf::graph::ownModel( written.import ).key = written.import.importer.key;
	::plainly( written.import );
	const auto path = ::saved( written.import );

	uf::Serializer exported;
	exported.readFromFile( path );
	auto& said = exported["imported"]["metadata"]["graph"];
	EXPECT_TRUE( ext::json::isArray( said["ik"] ) && said["ik"].size() == 1 );
	EXPECT_EQ( said["renderer"]["cull mode"].as<uf::stl::string>( "" ), uf::stl::string( "none" ) );
	EXPECT_FALSE( said["lights"]["lightmap"].as<bool>( true ) );
	EXPECT_FALSE( said["renderer"].contains( "skinned" ) ); // (what loads it says it)
	EXPECT_FALSE( said.contains( "animations" ) );

	GraphHolder read;
	read.import.layers = { given };
	uf::graph::load( read.import, path );
	// (each table as its graph's instance reads it, off its layers)
	const auto same = [&]( const uf::property::Table& table, const void* written, const void* read ) {
		for ( const auto& property : table.properties ) {
			const bool same = property.codec->equal( property.in( written ), property.in( read ) );
			if ( !same ) UF_MSG_ERROR( "{}: {} written, {} read", property.name, ext::json::encode( uf::property::get( table, written, property.name ) ), ext::json::encode( uf::property::get( table, read, property.name ) ) );
			EXPECT_TRUE( same );
		}
	};
	same( uf::graph::importerTable(), &written.import.importer, &read.import.importer );
	uf::graph::DrawDefaults was, is;
	uf::description::load( uf::graph::layersOf( written.import ), uf::graph::DrawDefaults::properties(), &was );
	uf::description::load( uf::graph::layersOf( read.import ), uf::graph::DrawDefaults::properties(), &is );
	same( uf::graph::DrawDefaults::properties(), &was, &is );
	EXPECT_EQ( is.shaders.depth, uf::stl::string( "/old/depth.spv" ) );
	EXPECT_TRUE( is.cull == uf::renderer::Cull::FRONT ); // (what loads it, over what its importer made)
	EXPECT_EQ( read.import.model->key, uf::stl::string( "Model" ) );
	EXPECT_TRUE( read.import.importer.lightmap == uf::property::Toggle::OFF ); // (its importer's, in its export)
})
#endif
// a node is made with what its description says of it by its ID (`nodes.<id>`: n<index> where its importer gave none) over what its importer made: its keys
// property by property, its transform, or not at all (`ignore`) (`test GraphDeltas`)
TEST(GraphDeltas_ANodeIsMadeWithItsDeltaByItsId, {
	GraphHolder held;
	auto& import = held.import;
	uf::graph::ownModel( import ).uri = "deltas";
	for ( const char* name : { "crate", "crate", "wall", "gone" } ) uf::graph::builderOf( import, uf::graph::ownModel( import ).nodes.emplace_back() ).name( name );
	uf::graph::builderOf( import, import.model->nodes[0] ).set( "physics.type", uf::stl::string( "obb" ) ).set( "physics.mass", 10.0f ); // (its importer's)
	uf::graph::describe( import );
	// (its instance's root: what is said of it, its deltas)
	uf::Object parent;
	held.on( parent );
	::describedAs( parent, { ::graphSaid( R"({ "nodes": { "n0": { "metadata": { "physics": { "mass": 5 } }, "transform": { "position": [ 1, 2, 3 ] } }, "n3": { "ignore": true } } })" ) } );
	for ( int32_t i = 0; i < (int32_t) import.model->nodes.size(); ++i ) uf::graph::process( parent, i, parent );
	const auto entity = [&]( int32_t i ) { return uf::graph::entityOf( parent, i ); };
	const auto said = [&]( int32_t i, const char* name ) -> ext::json::Value { return entity( i ) ? uf::description::jsonOf( *entity( i ), name ) : ext::json::Value(); };
	EXPECT_TRUE( entity( 0 ) && entity( 1 ) && entity( 2 ) );
	EXPECT_TRUE( entity( 3 ) == NULL ); // (taken out)
	if ( entity( 0 ) && entity( 1 ) && entity( 2 ) ) {
		EXPECT_EQ( said( 0, "physics.type" ).as<uf::stl::string>( "" ), uf::stl::string( "obb" ) );
		EXPECT_NEAR( said( 0, "physics.mass" ).as<float>( 0 ), 5.0f, 1.0e-6f ); // (its delta's, over its importer's)
		EXPECT_NEAR( entity( 0 )->getComponent<pod::Transform<>>().position.y, 2.0f, 1.0e-6f );
		EXPECT_TRUE( ext::json::isNull( said( 1, "physics.mass" ) ) ); // (none said of it)
	}
	for ( auto* child : uf::Entity::container_t( parent.getChildren() ) ) { parent.removeChild( *child ); delete (uf::Object*) child; }
})

TEST(GraphDeltas_AMaterialIsAsItsDeltaSaysOverWhatItIs, {
	uf::graph::Resources resources;
	resources.textures["tex"].index = 3;
	pod::Material material;
	material.factorRoughness = 0.5f;
	material.colorBase = { 1, 1, 1, 1 };
	// (as a description says it: `graph.materials.0`)
	const auto said = []( const char* text ) {
		ext::json::Value graph;
		ext::json::decode( graph["materials"]["0"], uf::stl::string( text ) );
		const auto layer = ::graphSaid( graph );
		uf::graph::Importer importer;
		uf::description::load( { layer.get() }, uf::graph::importerTable(), &importer );
		return importer.parts.materials["0"];
	};
	uf::graph::applyMaterial( material, said( R"({ "emissive": [ 2, 3, 4, 1 ], "fMetallic": 0.25, "modeAlpha": "blend", "iAlbedo": "tex", "iNormal": 5, "unknown": 1 })" ), resources );
	EXPECT_NEAR( material.colorEmissive.y, 3.0f, 1.0e-6f );
	EXPECT_NEAR( material.factorMetallic, 0.25f, 1.0e-6f );
	EXPECT_NEAR( material.factorRoughness, 0.5f, 1.0e-6f ); // (not said: as it was)
	EXPECT_NEAR( material.colorBase.x, 1.0f, 1.0e-6f );
	EXPECT_TRUE( material.modeAlpha == pod::Material::AlphaMode::BLEND );
	EXPECT_TRUE( material.indexAlbedo == 3 && material.indexNormal == 5 );
	uf::graph::applyMaterial( material, said( R"({ "modeAlpha": 2 })" ), resources );
	EXPECT_TRUE( material.modeAlpha == pod::Material::AlphaMode::MASK );
	uf::graph::applyMaterial( material, uf::graph::Importer::Material{}, resources ); // (none: as it is)
	EXPECT_TRUE( material.modeAlpha == pod::Material::AlphaMode::MASK );
	// (its mask texture and transmission's by key as the others, where its effects are by name or number)
	uf::graph::applyMaterial( material, said( R"({ "iMask": "tex", "iTransmission": "tex", "iBlendAlbedo": "tex", "mTint": "mask.g", "mReflection": "albedo.a", "mGlow": 4, "mBlend": "mask.b" })" ), resources );
	EXPECT_TRUE( material.indexMask == 3 && material.indexTransmission == 3 && material.indexBlendAlbedo == 3 && material.maskBlend == pod::Material::Mask::B );
	EXPECT_TRUE( material.maskTint == pod::Material::Mask::G && material.maskReflection == pod::Material::Mask::ALBEDO_A && material.maskGlow == pod::Material::Mask::A );
	uf::graph::applyMaterial( material, said( R"({ "mTint": "elsewhere" })" ), resources );
	EXPECT_TRUE( material.maskTint == pod::Material::Mask::G ); // (a name of none: as it was)
	EXPECT_TRUE( uf::graph::maskFrom( uf::graph::maskName( pod::Material::Mask::NORMAL_A ) ) == pod::Material::Mask::NORMAL_A );
})

// what places a graph says of its parts by ID (`nodes`, `materials`) is not in its export (what loads it says them), and read again with it they are as
// said; its importer's (a node's extras) are in it (`test GraphDeltas`)
#if !UF_ENV_DREAMCAST
TEST(GraphDeltas_AnExportLeavesWhatIsSaidByIDToWhatLoadsItAndIsReadBackTheSame, {
	const uf::stl::string base = "user://cache/tests/graph-deltas";
	uf::io::mkdir( base );
	ext::json::Value given; // (an entity's: what loads it)
	ext::json::decode( given, uf::stl::string( R"({ "storage": { "own": true }, "nodes": { "n1": { "metadata": { "physics": { "type": "sphere", "radius": 0.5 } }, "transform": { "position": [ 0, 1, 0 ] } } },
		"materials": { "0": { "emissive": [ 1, 2, 3, 1 ] } } })" ) );
	GraphHolder written;
	uf::graph::ownModel( written.import ).uri = base + "/model.gltf";
	written.import.layers = { ::graphSaid( given ) };
	for ( const char* name : { "box", "ball" } ) uf::graph::builderOf( written.import, uf::graph::ownModel( written.import ).nodes.emplace_back() ).name( name );
	uf::graph::builderOf( written.import, written.import.model->nodes[0] ).set( "physics.type", uf::stl::string( "obb" ) ); // (its importer's: its extras)
	uf::graph::describe( written.import );
	uf::description::load( uf::graph::layersOf( written.import ), uf::graph::importerTable(), &written.import.importer );
	::plainly( written.import );
	const auto path = ::saved( written.import );

	uf::Serializer exported;
	exported.readFromFile( path );
	EXPECT_FALSE( exported.contains( "imported" ) ); // (its importer said nothing of it)
	EXPECT_FALSE( exported["nodes"][1]["description"]["transform"]["position"][1].as<float>( 0 ) == 1.0f ); // (its place is its importer's, not its delta's)

	GraphHolder read;
	read.import.layers = { ::graphSaid( given ) };
	uf::graph::load( read.import, path );
	EXPECT_EQ( read.import.model->nodes.size(), size_t(2) );
	if ( read.import.model->nodes.size() != 2 ) return;
	EXPECT_EQ( ::keysOf( read.import.model->nodes[0] )["physics"]["type"].as<uf::stl::string>( "" ), uf::stl::string( "obb" ) );
	// (its instance's root, said to be what loads it: what its nodes are made with)
	uf::Object root;
	read.on( root );
	::describedAs( root, read.import.layers );
	const auto ball = uf::graph::deltasOf( root, 1 );
	EXPECT_TRUE( ball.size() == 1 && ( ball[0]->transformSet & uf::description::Description::POSITION ) && ball[0]->transform.position.y == 1.0f );
	const auto* material = uf::graph::materialDeltaOf( read.import, 0 );
	EXPECT_TRUE( material && material->emissive.y == 2.0f );
	EXPECT_TRUE( uf::graph::deltasOf( root, 0 ).empty() );
})
#endif

// how a source is read is what its description says, read once as its import starts: `exporter.unwrap` true, false or "meshes" (an older "tagged", or
// none, the same), `exporter.optimize` true, how, or not ("tagged"), a baker's resolution of two numbers its page's, a Source model's sequences all, one
// or a list (`test GraphImport`)
TEST(GraphImport_HowASourceIsReadIsWhatItsDescriptionSaysInItsOlderFormsToo, {
	const auto of = []( const char* text ) { const auto layer = ::graphSaid( text ); uf::graph::Importer importer; uf::description::load( { layer.get() }, uf::graph::importerTable(), &importer ); return importer; };
	using Importer = uf::graph::Importer;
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
	EXPECT_EQ( of( R"({ "baking": { "resolution": 512 } })" ).page.x, 512u );
	EXPECT_EQ( of( R"({ "baking": { "resolution": [ 1024, 256 ] } })" ).page.x, 1024u );
	EXPECT_EQ( of( R"({})" ).page.x, 0u );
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
	EXPECT_TRUE( uf::property::isUnset( of( R"({})" ).valve.scale ) ); // (the game's)
	EXPECT_TRUE( of( R"({ "valve": { "animations": true } })" ).valve.animations );
	EXPECT_TRUE( of( R"({ "valve": { "animations": "idle" } })" ).valve.sequences == uf::stl::vector<uf::stl::string>{ "idle" } );
	const auto listed = of( R"({ "valve": { "animations": [ "walk", "run" ] } })" ).valve;
	EXPECT_TRUE( !listed.animations && listed.sequences.size() == 2 && listed.sequences[1] == "run" );
})

// how a graph is written is what its description's `exporter` says (a compression of true or false the engine's or none); a scene's is the same table,
// what it says other than its defaults put over a graph's (`test GraphExport`)
TEST(GraphExport_HowItIsWrittenIsWhatItsDescriptionSaysAndAScenesIsTheSameTable, {
	const auto exporterOf = []( const char* text ) { const auto layer = ::graphSaid( text ); uf::graph::Exporter exporter; uf::description::load( { layer.get() }, uf::graph::exporterTable(), &exporter ); return exporter; };
	const auto exporter = exporterOf( R"({ "exporter": { "enabled": true, "path": "out/model", "pack": true, "everything": false, "shared": "tex://shared",
		"compression": false, "precision": 4, "strips": false, "target": "pc", "encode buffers": true, "conversion": "", "quit": true } })" );
	EXPECT_TRUE( exporter.enabled && exporter.pack && !exporter.strips );
	EXPECT_EQ( exporter.path, uf::stl::string( "out/model" ) );
	EXPECT_FALSE( exporter.everything );
	EXPECT_EQ( exporter.shared, uf::stl::string( "tex://shared" ) );
	EXPECT_EQ( exporter.compression, uf::stl::string( "none" ) );
	EXPECT_EQ( exporter.target, uf::stl::string( "pc" ) );
	EXPECT_EQ( exporter.precision, (uint8_t) 4 );
	EXPECT_EQ( exporterOf( R"({ "exporter": { "compression": true } })" ).compression, uf::stl::string( "auto" ) );
	const auto none = exporterOf( R"({})" );
	EXPECT_TRUE( !none.enabled && !none.pack && none.strips && none.everything && none.shared == "data://" && none.target == "both" );
	// (what a scene says of it, written as a delta: what an export is given over a graph's)
	uf::graph::Exporter scene;
	EXPECT_EQ( uf::property::set( uf::graph::Exporter::properties(), &scene, "exporter.everything", ext::json::Value( false ) ), uf::stl::string( "" ) );
	EXPECT_FALSE( uf::property::set( uf::graph::Exporter::properties(), &scene, "exporter.target", ext::json::Value( "nowhere" ) ).empty() );
	ext::json::Value said;
	uf::property::save( uf::graph::Exporter::properties(), &scene, said );
	EXPECT_TRUE( said["exporter"].size() == 1 && said["exporter"]["everything"].is<bool>() && !said["exporter"]["everything"].as<bool>() );
})

// module keys an importer sets (surface sounds, regions, chunks, nav, houses, GI cache, model mass) survive export and read back in their modules;
// the exporter's settings are not in it (`test GraphExport`)
#if !UF_ENV_DREAMCAST
TEST(GraphExport_WhatItsImporterSaysIsInItsExportAndIsReadBackTheSame, {
	const uf::stl::string base = "user://cache/tests/graph-made";
	uf::io::mkdir( base );
	GraphHolder written;
	uf::graph::ownModel( written.import ).uri = base + "/model.gltf";
	written.import.exporter.encoding = "json"; written.import.exporter.compression = "none";
	ext::json::Value keys;
	ext::json::decode( keys, uf::stl::string( R"({
		"graph": { "renderer": { "cull mode": "none" } },
		"sound": { "surfaces": { "metal": { "stepleft": { "waves": [ "snd://footstep/1.ogg" ], "volume": [ 0.5, 0.75 ], "pitch": [ 0.9, 1.1 ] } } } },
		"regions": {
			"list": [ { "id": 4, "bounded": true, "min": [ 0, 0, 0 ], "max": [ 1, 2, 3 ], "visible": [ [ 0, 2 ], [ 4, 4 ] ] }, { "id": 5, "anchored": true, "anchor": [ 7, 8, 9 ] } ],
			"chunks": [ [ 4 ], [ 5, 6 ] ]
		},
		"nav": { "mesh": "AAEC", "build": 0.5, "seeds": [ [ 1, 2, 3 ] ], "places": [ { "name": "Plaza", "rects": [ [ 0, 0, 8, 8 ] ] } ] },
		"town": { "houses": [ { "name": "House 1", "yaw": 0.5, "furniture": { "bed": [ 1.5, 0, 0.5 ] } } ] },
		"gi": { "cache": "seed 1" },
		"physics": { "mass": 25 }
	})" ) );
	uf::graph::ownModel( written.import ).imported = uf::description::fromKeys( keys ); // (the import's description)
	uf::description::load( uf::graph::layersOf( written.import ), uf::graph::importerTable(), &written.import.importer );
	const auto path = ::saved( written.import );

	uf::Serializer exported;
	exported.readFromFile( path );
	EXPECT_FALSE( exported.contains( "made" ) );
	EXPECT_TRUE( ext::json::isObject( exported["imported"] ) );
	EXPECT_FALSE( exported["imported"].contains( "exporter" ) );

	GraphHolder read;
	read.import.layers = { ::graphSaid( R"({ "storage": { "own": true } })" ) };
	uf::graph::load( read.import, path );
	const auto layers = uf::graph::layersOf( read.import );
	uf::sound::GraphSounds sounds;
	uf::description::load( layers, uf::sound::GraphSounds::properties(), &sounds );
	EXPECT_TRUE( sounds.surfaces.count( "metal" ) && sounds.surfaces.at( "metal" ).count( "stepleft" ) );
	if ( sounds.surfaces.count( "metal" ) && sounds.surfaces.at( "metal" ).count( "stepleft" ) ) {
		const auto& sound = sounds.surfaces.at( "metal" ).at( "stepleft" );
		EXPECT_TRUE( sound.waves == uf::stl::vector<uf::stl::string>{ "snd://footstep/1.ogg" } );
		EXPECT_NEAR( sound.volume.y, 0.75f, 1.0e-6f );
		EXPECT_NEAR( sound.pitch.x, 0.9f, 1.0e-6f );
	}
	uf::region::Layout layout;
	uf::description::load( layers, uf::region::Layout::properties(), &layout );
	EXPECT_EQ( layout.regions.size(), size_t(2) );
	if ( layout.regions.size() == 2 ) {
		const auto& regions = layout.regions;
		EXPECT_TRUE( regions[0].id == 4 && regions[0].bounded && !regions[0].anchored && regions[0].max.z == 3.0f );
		EXPECT_TRUE( regions[0].visible.size() == 2 && regions[0].visible[0].second == 2 && regions[0].visible[1].first == 4 );
		EXPECT_TRUE( regions[1].id == 5 && !regions[1].bounded && regions[1].anchored && regions[1].anchor.x == 7.0f );
	}
	EXPECT_TRUE( layout.chunks == ( uf::stl::vector<uf::stl::vector<int64_t>>{ { 4 }, { 5, 6 } } ) );
	uf::nav::World world;
	uf::description::load( layers, uf::nav::World::properties(), &world );
	EXPECT_TRUE( world.mesh == "AAEC" && world.build == 0.5f && world.seeds.size() == 1 && world.places.size() == 1 && world.places[0].rects[0].z == 8.0f );
	EXPECT_TRUE( world.houses.size() == 1 && world.houses[0].name == "House 1" && world.houses[0].furniture.count( "bed" ) );
	uf::gi::Cache cache;
	uf::description::load( layers, uf::gi::Cache::properties(), &cache );
	EXPECT_EQ( cache.name, uf::stl::string( "seed 1" ) );
	EXPECT_NEAR( uf::description::jsonOf( { read.import.model->imported.get() }, "physics.mass" ).as<float>( 0.0f ), 25.0f, 0.0f );
	uf::graph::DrawDefaults draws;
	uf::description::load( layers, uf::graph::DrawDefaults::properties(), &draws );
	EXPECT_TRUE( draws.cull == uf::renderer::Cull::NONE );
})
#endif
// per-part importer data (a material's surface, cube map and lightmap images) and scene keys (sky, fog) survive export (`test GraphExport`)
#if !UF_ENV_DREAMCAST
TEST(GraphExport_WhatItsPartsAreIsKeptBesideThem, {
	const uf::stl::string base = "user://cache/tests/graph-parts";
	uf::io::mkdir( base );
	GraphHolder written;
	uf::graph::ownModel( written.import ).uri = base + "/model.gltf";
	::plainly( written.import );
	uf::stl::vector<uint8_t> pixels( 4 * 24 * 4, 200 );
	uf::graph::ownModel( written.import ).images = { "skybox/day", "lightmap.node_0", "checker" };
	for ( const auto& key : written.import.model->images ) written.resources().images[key].data.loadFromBuffer( pixels, { 4, key == "skybox/day" ? 24u : 4u }, 8, 4 );
	written.resources().images["skybox/day"].kind = uf::renderer::TextureKind::CUBE;
	written.resources().images["lightmap.node_0"].lightmap = true;
	uf::graph::ownModel( written.import ).materials = { "floor", "wall" };
	written.resources().materials["floor"]; written.resources().materials["wall"];
	written.store->getComponent<uf::sound::Surfaces>().byMaterial["floor"] = "metal";
	ext::json::Value keys;
	ext::json::decode( keys, uf::stl::string( R"({ "sky": { "image": "skybox/day" }, "light": { "fog": { "distance": { "to": 40, "most": 0.5 } } } })" ) );
	uf::graph::ownModel( written.import ).imported = uf::description::fromKeys( keys );
	const auto path = ::saved( written.import );

	GraphHolder read;
	read.import.layers = { ::graphSaid( R"({ "storage": { "own": true } })" ) };
	uf::graph::load( read.import, path );
	const auto& images = read.resources().images.map;
	EXPECT_TRUE( images.count( "skybox/day" ) && images.at( "skybox/day" ).kind == uf::renderer::TextureKind::CUBE && !images.at( "skybox/day" ).lightmap );
	EXPECT_TRUE( images.count( "lightmap.node_0" ) && images.at( "lightmap.node_0" ).lightmap && images.at( "lightmap.node_0" ).kind == uf::renderer::TextureKind::FLAT );
	EXPECT_TRUE( images.count( "checker" ) && !images.at( "checker" ).lightmap );
	const auto& surfaces = read.store->getComponent<uf::sound::Surfaces>().byMaterial;
	EXPECT_EQ( surfaces.size(), size_t(1) );
	EXPECT_EQ( surfaces.count( "floor" ) ? surfaces.at( "floor" ) : uf::stl::string(), uf::stl::string( "metal" ) );
	uf::graph::Scenery scenery;
	uf::description::load( uf::graph::layersOf( read.import ), uf::graph::Scenery::properties(), &scenery );
	EXPECT_EQ( scenery.sky, uf::stl::string( "skybox/day" ) );
	EXPECT_TRUE( scenery.fog.distance.y == 40.0f && scenery.fog.distance.z == 0.5f );
})
#endif
// a skin that is a pose and the clips its model plays on one skin each (Dark's creatures) are in its export, read back the same from its JSON and its
// bytes (`test GraphExport`)
#if !UF_ENV_DREAMCAST
TEST(GraphExport_APosedSkinAndTheClipsItsModelPlaysAreReadBackTheSame, {
	const uf::stl::string base = "user://cache/tests/graph-players";
	uf::io::mkdir( base );
	GraphHolder written;
	uf::graph::ownModel( written.import ).uri = base + "/model.gltf";
	::plainly( written.import );
	auto& model = uf::graph::ownModel( written.import );
	model.skins = { "creature" };
	auto& skin = written.resources().skins["creature"];
	skin.name = "creature"; skin.joints = { 0 }; skin.inverseBindMatrices = { uf::matrix::identity() }; skin.posed = true;
	model.animations = { "idle", "wave" };
	for ( const auto& name : model.animations ) { auto& animation = written.resources().animations[name]; animation.name = name; animation.end = 1.0f; }
	auto& idle = model.players.emplace_back();
	idle.name = "idle"; idle.skin = 0; idle.speed = 0.5f; idle.loop = true;
	auto& wave = model.players.emplace_back();
	wave.name = "wave"; wave.skin = 0; wave.loop = false;
	const auto path = ::saved( written.import );

	GraphHolder read;
	read.import.layers = { ::graphSaid( R"({ "storage": { "own": true } })" ) };
	uf::graph::load( read.import, path );
	const auto& skins = read.resources().skins.map;
	EXPECT_TRUE( skins.count( "creature" ) && skins.at( "creature" ).posed );
	const auto& players = read.import.model->players;
	EXPECT_EQ( players.size(), size_t(2) );
	if ( players.size() == 2 ) {
		EXPECT_TRUE( players[0].name == "idle" && players[0].skin == 0 && players[0].speed == 0.5f && players[0].loop );
		EXPECT_TRUE( players[1].name == "wave" && players[1].skin == 0 && players[1].speed == 1.0f && !players[1].loop );
	}
	// (its bytes, a pack's entry)
	uf::graph::Manifest manifest, fromBytes;
	EXPECT_TRUE( uf::graph::readManifest( path, manifest ) && fromBytes.fromBytes( manifest.toBytes() ) );
	EXPECT_TRUE( fromBytes.skins.size() == 1 && fromBytes.skins[0].posed );
	EXPECT_TRUE( fromBytes.players.size() == 2 && !fromBytes.players[0].once && fromBytes.players[1].once && fromBytes.players[0].speed == 0.5f );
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
		uf::graph::ownModel( written.import ).uri = base + "/model.gltf";
		written.import.exporter.encoding = "json"; written.import.exporter.compression = "none"; written.import.exporter.target = target;
		uf::stl::vector<uint8_t> pixels( 8 * 8 * 4, 200 );
		uf::graph::ownModel( written.import ).images = { "checker" };
		written.resources().images["checker"].data.loadFromBuffer( pixels, { 8, 8 }, 8, 4 );
		const auto path = ::saved( written.import );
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
	uf::graph::ownModel( written.import ).uri = base + "/model.gltf";
	::plainly( written.import );
	const auto name = uf::graph::colliderNameOf( "crate" );
	auto& collider = written.resources().meshes[name];
	collider.bindIndirect<pod::DrawCommand>();
	collider.bind<pod::Vertex_3F, uint32_t>();
	collider.insertVertices<pod::Vertex_3F>( { { pod::Vector3f{ 0, 0, 0 } }, { pod::Vector3f{ 1, 0, 0 } }, { pod::Vector3f{ 1, 0, 1 } }, { pod::Vector3f{ 0, 0, 1 } } } );
	collider.insertIndices<uint32_t>( { 0, 1, 2, 2, 3, 0 } );
	pod::DrawCommand command = {};
	command.indices = 6; command.instances = 1; command.vertices = 4;
	collider.insertIndirect( command );
	collider.updateDescriptor();
	uf::graph::ownModel( written.import ).colliders = { name };
	const auto path = ::saved( written.import );

	GraphHolder read;
	read.import.layers = { ::graphSaid( R"({ "storage": { "own": true } })" ) };
	uf::graph::load( read.import, path );
	EXPECT_EQ( read.import.model->colliders.size(), size_t(1) );
	if ( read.import.model->colliders.size() == 1 ) {
		const auto& mesh = read.resources().meshes.map.at( read.import.model->colliders[0] );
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
	uf::graph::ownModel( written.import ).uri = base + "/model.gltf";
	::plainly( written.import );
	written.import.exporter.everything = false; written.import.exporter.shared = base;

	uf::stl::vector<uint8_t> pixels( 4 * 4 * 4, 200 );
	uf::graph::ownModel( written.import ).images = { "checker" };
	written.resources().images["checker"].data.loadFromBuffer( pixels, { 4, 4 }, 8, 4 );
	uf::graph::ownModel( written.import ).textures = { "checker" };
	written.resources().textures["checker"].index = 0;
	uf::graph::ownModel( written.import ).materials = { "painted", "plain" };
	auto& painted = written.resources().materials["painted"];
	painted.colorBase = { 1, 0.5f, 0.25f, 1 }; painted.factorRoughness = 0.3f; painted.indexAlbedo = 0;
	auto& plain = written.resources().materials["plain"];
	plain.colorBase = { 0, 1, 0, 1 };
	const auto path = ::saved( written.import );

	const uf::stl::string paintedPath = base + "/materials/model/painted.pack";
	EXPECT_TRUE( uf::io::exists( paintedPath + "/material.bin" ) );
	EXPECT_TRUE( uf::io::exists( paintedPath + "/albedo.png" ) );
	EXPECT_FALSE( uf::io::exists( base + "/materials/model/plain.pack/albedo.png" ) );
	EXPECT_FALSE( uf::io::exists( base + "/model/image.0.png" ) ); // (the image is the material's only: the graph's entry for it is where it is)

	GraphHolder read;
	read.import.layers = { ::graphSaid( R"({ "storage": { "own": true } })" ) };
	uf::graph::load( read.import, path );
	EXPECT_EQ( read.import.model->materials.size(), size_t(2) );
	if ( read.import.model->materials.size() == 2 ) {
		EXPECT_TRUE( read.import.model->materials[0] == paintedPath );
		const auto& material = read.resources().materials.map.at( read.import.model->materials[0] );
		EXPECT_NEAR( material.factorRoughness, 0.3f, 1.0e-6f );
		EXPECT_TRUE( 0 <= material.indexAlbedo && material.indexAlbedo < (int32_t) read.import.model->textures.size() );
		if ( 0 <= material.indexAlbedo && material.indexAlbedo < (int32_t) read.import.model->textures.size() ) {
			EXPECT_TRUE( read.import.model->textures[material.indexAlbedo] == paintedPath + "#albedo" );
			const auto& texture = read.resources().textures.map.at( read.import.model->textures[material.indexAlbedo] );
			EXPECT_TRUE( 0 <= texture.index && texture.index < (int32_t) read.import.model->images.size() && read.import.model->images[texture.index] == paintedPath + "#albedo" );
		}
		const auto& other = read.resources().materials.map.at( read.import.model->materials[1] );
		EXPECT_TRUE( other.indexAlbedo == -1 && other.colorBase.y == 1.0f );
		EXPECT_EQ( read.resources().materials.map.count( "painted" ), size_t(0) ); // (the copy the graph had is not kept beside it)
		EXPECT_EQ( (size_t) std::count( read.import.model->images.begin(), read.import.model->images.end(), paintedPath + "#albedo" ), size_t(1) ); // (read once)
		EXPECT_EQ( read.import.model->images.size(), size_t(1) );
	}
})
#endif
// a skin that more than one node has is written once per node by the cache's writer so its name repeats
// it is read once, and what is queued to read into its matrices is read into the ones it has (`test GraphCache`)
TEST(GraphCache_ASkinWhoseNameRepeatsIsReadOnceAndWhatIsQueuedForItsMatricesIsReadIntoTheOnesItHas, {
	uf::graph::ImportContext import;
	uf::graph::ownModel( import ).uri = "scene://cache/graph.json";
	auto& resources = uf::graph::storeOf( import ).getComponent<uf::graph::Resources>();
	uf::stl::vector<uf::graph::Manifest::Skin> skins;
	const char* names[] = { "corpse", "shotgun", "corpse", "corpse", "shotgun" };
	for ( size_t i = 0; i < 5; ++i ) {
		auto& entry = skins.emplace_back();
		entry.name = names[i];
		entry.joints = { int32_t( i ), int32_t( i ) + 1 };
		entry.inverseBindMatrices = { "skins.bin", 2, i * 128, 128 };
	}
	graphdetail::decodeSkins( skins, import, uf::graph::ownModel( import ), "k:" );

	EXPECT_EQ( import.model->skins.size(), size_t(5) );
	EXPECT_EQ( resources.skins.live(), size_t(2) );
	for ( size_t i = 0; i < import.model->skins.size(); ++i ) EXPECT_EQ( import.model->skins[i], uf::stl::string( "k:" ) + names[i] );
	// what is queued is for the matrices that the skins have: nothing is read into what was freed
	size_t queued = 0, aimed = 0;
	for ( auto& pair : import.reads ) for ( auto& read : pair.second ) {
		++queued;
		for ( auto& name : { "k:corpse", "k:shotgun" } ) if ( read.dest == (uint8_t*) resources.skins.map.at( name ).inverseBindMatrices.data() ) ++aimed;
	}
	EXPECT_EQ( queued, size_t(2) );
	EXPECT_EQ( aimed, queued );
	EXPECT_EQ( resources.skins.map.at( "k:corpse" ).inverseBindMatrices.size(), size_t(2) );
})

TEST(GraphSlots_AMaterialIsPutInTheRoomOfOneThatWasErased, {
	uf::graph::Resources resources;
	resources.materials["a"].factorMetallic = 0.1f;
	resources.materials["b"].factorMetallic = 0.2f;
	resources.materials["c"].factorMetallic = 0.3f;
	resources.materials.erase( "b" );
	EXPECT_EQ( resources.materials.indices["c"], size_t(2) );
	EXPECT_EQ( resources.materials.map[resources.materials.keys[2]].factorMetallic, 0.3f );
	EXPECT_EQ( resources.materials.id( "d" ), size_t(1) );
	EXPECT_EQ( resources.materials.keys.size(), size_t(3) );
})

// A graph given back to what holds it (`test GraphRelease`)
namespace {
	struct Fixture {
		// what its instances are put in (each its hold's home: what ofHolder finds), with a renderer scene of its own
		std::shared_ptr<uf::Component> store = std::make_shared<uf::Component>();
		// an object is not made with new, a deque keeps them in place
		std::deque<uf::Object> entities;
		std::deque<uf::Object> roots; // each instance's root
		uf::stl::unordered_map<const uf::Entity*, float> reds; // each entity's object's colour
		Fixture() { uf::graph::initialize( drawn() ); }
		~Fixture() { uf::graph::destroy( *store ); }
		uf::graph::Resources& resources() { return store->getComponent<uf::graph::Resources>(); }
		uf::graph::Drawn& drawn() { return store->getComponent<uf::graph::Drawn>(); }
		uf::graph::Residency& residency() { return store->getComponent<uf::graph::Residency>(); }
	};
	// a model's draws are told apart by their commands' indexID: its mark * 100 + the draw
	uint32_t markOf( const uf::stl::string& model ) { uint32_t h = 7; for ( char c : model ) h = h * 31 + (uint8_t) c; return 1 + h % 9973; }
	// an object is found by its colour's red
	float nextRed() { static float red = 100.0f; return red += 1.0f; }
	// what a loader leaves of a model (names, in a store of its own, put into the fixture's) and what process makes of it: an instance on a root of the
	// fixture's, held in its store, an object a node, of its mesh; its root
	uf::Object& make( Fixture& f, const uf::stl::string& model, size_t objects, size_t joints = 0 ) {
		uf::Component loaded;
		auto& read = loaded.getComponent<uf::graph::Resources>();
		read.meshes[model];
		auto& primitives = read.primitives[model];
		primitives.resize( 2 );
		for ( uint32_t d = 0; d < 2; ++d ) {
			primitives[d].drawCommand.indices = 3 * ( d + 1 );
			primitives[d].drawCommand.indexID = markOf( model ) * 100 + d;
			primitives[d].instance.primitiveID = d;
		}
		read.materials[model + ".mat"].factorMetallic = 0.5f;
		read.images[model + ".png"];
		if ( joints > 0 ) read.skins[model + ".skin"].joints.resize( joints );
		uf::graph::import( *f.store, loaded );
		auto& root = f.roots.emplace_back();
		auto& instance = root.getComponent<uf::graph::Instance>();
		instance.hold.home = f.store.get();
		instance.hold.alive = f.resources().mutex;
		auto& graphModel = uf::graph::ownModel( root );
		graphModel.uri = model;
		graphModel.meshes = { model }; graphModel.primitives = { model }; graphModel.materials = { model + ".mat" }; graphModel.images = { model + ".png" };
		if ( joints > 0 ) graphModel.skins = { model + ".skin" };
		for ( size_t i = 0; i < objects; ++i ) {
			auto& node = graphModel.nodes.emplace_back();
			node.mesh = 0;
			if ( joints > 0 ) node.skin = 0;
			auto& entity = f.entities.emplace_back();
			uf::graph::setEntity( root, (int32_t) graphModel.nodes.size() - 1, &entity );
			pod::Instance::Object value;
			value.color = { nextRed(), 0, 0, 1 };
			f.reds[&entity] = value.color.x;
			std::lock_guard<std::mutex> lock( *f.resources().mutex );
			graphdetail::addObject( root, node, entity, value, false );
		}
		return root;
	}
	// what the renderer laid out of the fixture's (its draws given first, as a tick does)
	struct Laid {
		uf::renderer::SceneArrays arrays;
		// a model's draws in the flat commands, -1 none
		int32_t drawOf( const uf::stl::string& model, uint32_t draw ) const {
			for ( size_t i = 0; i < arrays.drawCommands.size(); ++i ) if ( arrays.drawCommands[i].indexID == markOf( model ) * 100 + draw && arrays.drawCommands[i].indices == 3 * ( draw + 1 ) ) return (int32_t) i;
			return -1;
		}
		const pod::DrawCommand* commandOf( const uf::stl::string& model, uint32_t draw ) const { const int32_t at = drawOf( model, draw ); return at < 0 ? NULL : &arrays.drawCommands[at]; }
		// the rows a model's draw draws
		uf::stl::vector<pod::Instance> rowsOf( const uf::stl::string& model, uint32_t draw ) const {
			uf::stl::vector<pod::Instance> rows;
			if ( const auto* command = commandOf( model, draw ) ) for ( uint32_t i = 0; i < command->instances && command->instanceID + i < arrays.instances.size(); ++i ) rows.emplace_back( arrays.instances[command->instanceID + i] );
			return rows;
		}
		size_t rowsOf( const uf::stl::string& model ) const { return rowsOf( model, 0 ).size() + rowsOf( model, 1 ).size(); }
		// an object's slot in OBJECTS, by the red it was given; -1 none
		int32_t slotOf( float red ) const { for ( size_t i = 0; i < arrays.objects.size(); ++i ) if ( arrays.objects[i].color.x == red ) return (int32_t) i; return -1; }
	};
	Laid lay( Fixture& f ) {
		auto& drawn = f.drawn();
		{
			std::lock_guard<std::mutex> lock( *f.resources().mutex );
			uf::graph::sendDraws( drawn, f.resources() );
			drawn.stale = false;
		}
		uf::renderer::updateScene( drawn.scene );
		Laid laid;
		laid.arrays = uf::renderer::sceneArrays( drawn.scene );
		return laid;
	}
	// a node's object's slot, -1 none
	int32_t slotOf( Fixture& f, const Laid& laid, const uf::Object& root, int32_t node ) { auto* entity = uf::graph::entityOf( root, node ); return entity && f.reds.count( entity ) ? laid.slotOf( f.reds[entity] ) : -1; }
	// its objects the tick puts where their entities are
	size_t liveObjects( Fixture& f ) { size_t n = 0; for ( auto& item : uf::drawable::drawables().items ) n += item.entity && item.object && item.scene == f.drawn().scene; return n; }
}

// queued work for a node runs after its entity is gone (asan: segfault in reload)
TEST(GraphReload_ANodeWhoseEntityIsGoneOrWhoseObjectWasGivenBackIsLeftAlone, {
	Fixture f;
	auto& root = make( f, "crate", 2 );
	const auto& model = uf::graph::modelOf( root );
	auto* entity = uf::graph::entityOf( root, 0 );
	uf::graph::setEntity( root, 0, NULL ); // despawned
	uf::graph::reload( root, model.nodes[0] );
	EXPECT_TRUE( uf::graph::entityOf( root, 0 ) == NULL );
	uf::graph::entityOf( root, 1 )->getComponent<pod::Drawable>().object = 0; // released, and its entity not freed yet
	uf::graph::reload( root, model.nodes[1] );
	EXPECT_TRUE( uf::graph::entityOf( root, 1 ) != NULL );
	uf::graph::setEntity( root, 0, entity );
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

// a mesh's BVH looked at by a reload is the registry's by its key, so it is given back with its mesh: one read again under the same name (a mapped room cut
// into two draws by a material) is not given the last one's BVH, whose triangles are not its (`test GraphRelease`)
TEST(GraphRelease_AMeshsBvhIsGivenBackWithIt, {
	Fixture f;
	auto& root = make( f, "slab", 1 );
	// (drawn already: nothing of it is queued for a later frame, when the graph is gone)
	auto& drawable = uf::graph::entityOf( root, 0 )->getComponent<pod::Drawable>();
	drawable.drawn = true;
	uf::graph::reload( root );
	drawable.drawn = false;
	EXPECT_EQ( f.resources().bvhs.map.count( "slab" ), (size_t) 1 );
	EXPECT_EQ( f.resources().bvhs.indices.count( "slab" ), (size_t) 1 );
	EXPECT_TRUE( ::releaseInstance( root ) );
	EXPECT_EQ( f.resources().bvhs.map.count( "slab" ), (size_t) 0 );
})

// (the current scene's registry: what the start-up tests' put theirs in, a material of this test's taken out after)
TEST(GraphMaterial_AnIdThatIsNotOneIsTheDefaultMaterialAndMakesNoEntryInTheMap, {
	auto& resources = uf::graph::ofCurrentScene<uf::graph::Resources>();
	const uf::stl::string key = "tests: an id that is not one";
	resources.materials[key].factorMetallic = 0.5f;
	const size_t at = resources.materials.indices[key];
	const size_t places = resources.materials.keys.size(), entries = resources.materials.map.size();
	EXPECT_TRUE( places > 0 );
	EXPECT_NEAR( uf::graph::getMaterial( at ).factorMetallic, 0.5f, 1.0e-6f );
	// one that is past the places, and the name of it that is none
	auto bad = uf::graph::getMaterial( places + 40 );
	EXPECT_NEAR( bad.factorMetallic, pod::Material{}.factorMetallic, 1.0e-6f );
	EXPECT_EQ( resources.materials.map.size(), entries );
	EXPECT_EQ( resources.materials.keys.size(), places );
	EXPECT_TRUE( resources.materials.map.count( "" ) == 0 );
	resources.materials.erase( key );
})

TEST(GraphRelease_AGraphGivesBackItsObjectsTheirRowsAndWhatItNamed, {
	Fixture f;
	auto& root = make( f, "crate", 2 );
	EXPECT_EQ( liveObjects( f ), size_t(2) );
	EXPECT_EQ( lay( f ).rowsOf( "crate" ), size_t(4) );
	EXPECT_TRUE( ::releaseInstance( root ) );
	EXPECT_TRUE( uf::graph::instanceOf( root )->hold.released );
	EXPECT_TRUE( f.drawn().stale );
	EXPECT_EQ( liveObjects( f ), size_t(0) );
	for ( int32_t node = 0; node < (int32_t) uf::graph::modelOf( root ).nodes.size(); ++node ) EXPECT_FALSE( uf::graph::hasObject( root, node ) );
	EXPECT_EQ( lay( f ).rowsOf( "crate" ), size_t(0) );
	EXPECT_EQ( f.drawn().meshIds.count( "crate" ), size_t(0) );
	EXPECT_EQ( f.resources().meshes.map.count( "crate" ), size_t(0) );
	EXPECT_EQ( f.resources().primitives.map.count( "crate" ), size_t(0) );
	EXPECT_EQ( f.resources().materials.map.count( "crate.mat" ), size_t(0) );
	EXPECT_EQ( f.resources().images.map.count( "crate.png" ), size_t(0) );
	EXPECT_EQ( f.resources().materials.keys.size(), size_t(1) );
	EXPECT_EQ( f.resources().images.keys.size(), size_t(1) );
	// once is enough
	EXPECT_FALSE( ::releaseInstance( root ) );
})

TEST(GraphRelease_WhatTwoGraphsNameGoesWithTheLastOfThem, {
	Fixture f;
	auto& a = make( f, "crate", 2 );
	auto& b = make( f, "crate", 1 );
	EXPECT_EQ( lay( f ).rowsOf( "crate" ), size_t(6) );
	EXPECT_TRUE( ::releaseInstance( a ) );
	// the first's objects and rows are gone, and the model is still there for the second
	auto laid = lay( f );
	EXPECT_EQ( laid.rowsOf( "crate" ), size_t(2) );
	const auto rows = laid.rowsOf( "crate", 0 );
	EXPECT_TRUE( !rows.empty() && (int32_t) rows.front().objectID == slotOf( f, laid, b, 0 ) );
	EXPECT_EQ( f.resources().materials.map.count( "crate.mat" ), size_t(1) );
	EXPECT_EQ( f.resources().meshes.map.count( "crate" ), size_t(1) );
	EXPECT_EQ( f.resources().images.map.count( "crate.png" ), size_t(1) );
	EXPECT_EQ( liveObjects( f ), size_t(1) );
	EXPECT_TRUE( ::releaseInstance( b ) );
	EXPECT_EQ( f.resources().materials.map.count( "crate.mat" ), size_t(0) );
	EXPECT_EQ( f.resources().meshes.map.count( "crate" ), size_t(0) );
	EXPECT_EQ( lay( f ).rowsOf( "crate" ), size_t(0) );
})

TEST(GraphRelease_WhatIsAfterAGraphStaysWhereItWasAndANewOneTakesItsPlaces, {
	Fixture f;
	auto& a = make( f, "crate", 2 );
	auto& b = make( f, "barrel", 2 );
	const size_t barrelMaterial = f.resources().materials.indices["barrel.mat"];
	auto laid = lay( f );
	const int32_t barrel0 = slotOf( f, laid, b, 0 ), barrel1 = slotOf( f, laid, b, 1 );
	const int32_t crate0 = slotOf( f, laid, a, 0 ), crate1 = slotOf( f, laid, a, 1 );
	EXPECT_EQ( barrel0, 2 ); EXPECT_EQ( barrel1, 3 );
	const auto barrelRow0 = laid.commandOf( "barrel", 0 ) ? laid.commandOf( "barrel", 0 )->instanceID : ~0u;
	EXPECT_TRUE( ::releaseInstance( a ) );
	// the second's objects keep their slots, its rows their room, its material its place
	laid = lay( f );
	EXPECT_EQ( slotOf( f, laid, b, 0 ), barrel0 );
	EXPECT_EQ( slotOf( f, laid, b, 1 ), barrel1 );
	const auto rows = laid.rowsOf( "barrel", 0 );
	EXPECT_TRUE( !rows.empty() && (int32_t) rows.front().objectID == barrel0 );
	EXPECT_TRUE( laid.commandOf( "barrel", 0 ) && laid.commandOf( "barrel", 0 )->instanceID == barrelRow0 );
	EXPECT_EQ( f.resources().materials.indices["barrel.mat"], barrelMaterial );
	// a new one takes the slots given back, the last given back first
	auto& c = make( f, "chair", 2 );
	laid = lay( f );
	EXPECT_EQ( slotOf( f, laid, c, 0 ), crate1 );
	EXPECT_EQ( slotOf( f, laid, c, 1 ), crate0 );
	EXPECT_EQ( laid.arrays.objects.size(), size_t(4) );
	EXPECT_EQ( f.resources().materials.indices["chair.mat"], size_t(0) );
	EXPECT_EQ( f.resources().materials.keys.size(), size_t(2) );
})

TEST(GraphRelease_TheJointsOfSkinsAfterAReleasedOneAreStillWhereTheirRowsSayAndItsRoomIsKept, {
	Fixture f;
	auto& a = make( f, "citizen", 1, 5 );
	make( f, "dog", 1, 3 );
	auto laid = lay( f );
	auto rows = laid.rowsOf( "dog", 0 );
	EXPECT_TRUE( !rows.empty() && rows.front().jointID == 5 );
	EXPECT_EQ( laid.arrays.joints.size(), size_t(8) );
	EXPECT_TRUE( ::releaseInstance( a ) );
	laid = lay( f );
	rows = laid.rowsOf( "dog", 0 );
	EXPECT_TRUE( !rows.empty() && rows.front().jointID == 5 );
	EXPECT_EQ( laid.arrays.joints.size(), size_t(8) ); // (its room is kept)
	// one as big takes it
	make( f, "citizen", 1, 5 );
	laid = lay( f );
	rows = laid.rowsOf( "citizen", 0 );
	EXPECT_TRUE( !rows.empty() && rows.front().jointID == 0 );
	EXPECT_EQ( laid.arrays.joints.size(), size_t(8) );
})

TEST(GraphRelease_WhatHeldAGraphThatIsGoneOrAGraphThatWasNeverMadeGivesBackNothing, {
	uf::graph::Instance never;
	EXPECT_FALSE( uf::graph::release( never ) );
	uf::graph::Instance kept;
	{
		Fixture f;
		kept = *uf::graph::instanceOf( make( f, "crate", 1 ) ); // (what it was put in is not its own: it goes with the fixture, as a scene's go with it)
	}
	EXPECT_FALSE( uf::graph::release( kept ) );
	EXPECT_FALSE( kept.hold.released );
})

// an id names one object: one given back another way, its slot taken by another, gives back nothing with its graph
TEST(GraphRelease_AnObjectThatTookTheSlotOfOneGivenBackIsNotGivenBackWithItsGraph, {
	Fixture f;
	auto& a = make( f, "crate", 1 );
	const auto slot = slotOf( f, lay( f ), a, 0 );
	uf::renderer::removeObject( uf::graph::objectOf( a, 0 ) ); // (its entity went)
	const auto other = uf::renderer::addObject( f.drawn().scene, f.drawn().meshIds["crate"] );
	pod::Instance::Object value;
	value.color = { 7, 0, 0, 1 };
	uf::renderer::setObject( other, value );
	EXPECT_EQ( lay( f ).slotOf( 7 ), slot );
	EXPECT_TRUE( ::releaseInstance( a ) );
	EXPECT_EQ( lay( f ).slotOf( 7 ), slot );
	uf::renderer::removeObject( other );
})

TEST(GraphRelease_ANodeGivesBackItsObjectAndRowsAndLeavesWhatTheGraphNamedToTheGraph, {
	Fixture f;
	auto& a = make( f, "crate", 2 );
	const auto& model = uf::graph::modelOf( a );
	const auto red0 = f.reds[uf::graph::entityOf( a, 0 )];
	EXPECT_TRUE( uf::graph::release( a, model.nodes[0] ) );
	EXPECT_FALSE( uf::graph::instanceOf( a )->hold.released );
	EXPECT_FALSE( uf::graph::hasObject( a, 0 ) );
	EXPECT_EQ( liveObjects( f ), size_t(1) );
	auto laid = lay( f );
	EXPECT_EQ( laid.slotOf( red0 ), -1 ); // (its slot is empty)
	EXPECT_EQ( laid.rowsOf( "crate" ), size_t(2) ); // the other node's
	const auto rows = laid.rowsOf( "crate", 0 );
	EXPECT_TRUE( !rows.empty() && (int32_t) rows.front().objectID == slotOf( f, laid, a, 1 ) );
	EXPECT_EQ( f.resources().materials.map.count( "crate.mat" ), size_t(1) );
	EXPECT_EQ( f.resources().meshes.map.count( "crate" ), size_t(1) );
	// once is enough, and what is left goes with the graph
	EXPECT_FALSE( uf::graph::release( a, model.nodes[0] ) );
	EXPECT_TRUE( ::releaseInstance( a ) );
	EXPECT_EQ( liveObjects( f ), size_t(0) );
	EXPECT_EQ( f.resources().materials.map.count( "crate.mat" ), size_t(0) );
})

TEST(GraphRelease_TheTokenOfAGraphIsNotZeroNotAnothersAndTheSameEachTime, {
	uf::Object a, b;
	EXPECT_EQ( a.getComponent<uf::graph::Instance>().hold.token, 0u );
	const uint32_t ta = uf::graph::tokenOf( a ), tb = uf::graph::tokenOf( b );
	EXPECT_TRUE( ta != 0 );
	EXPECT_TRUE( tb != 0 );
	EXPECT_TRUE( ta != tb );
	EXPECT_EQ( uf::graph::tokenOf( a ), ta );
	// (an import's, which its instance is made with)
	uf::graph::ImportContext read;
	EXPECT_EQ( read.token, 0u );
	const uint32_t tr = uf::graph::tokenOf( read );
	EXPECT_TRUE( tr != 0 && tr != ta && tr != tb );
	EXPECT_EQ( uf::graph::tokenOf( read ), tr );
})

TEST(GraphRelease_AGraphGivesBackTheAmbientProbesItMadeAndNotTheOthers, {
	Fixture f;
	auto& a = make( f, "crate", 1 ); auto& b = make( f, "barrel", 1 );
	pod::Vector3f cube[6];
	for ( auto& c : cube ) c = { 1, 1, 1 };
	auto& probes = f.store->getComponent<pod::AmbientProbes>();
	probes.add( { 100, 0, 0 }, cube, uf::graph::tokenOf( a ) );
	probes.add( { 2, 0, 0 }, cube, uf::graph::tokenOf( b ) );
	probes.add( { 103, 0, 0 }, cube, uf::graph::tokenOf( a ) );
	probes.add( { 40, 0, 0 }, cube ); // nobody's
	EXPECT_TRUE( ::releaseInstance( a ) );
	EXPECT_EQ( probes.probes.size(), size_t(2) );
	EXPECT_FALSE( probes.sample( { 100, 0, 0 }, cube ) );
	EXPECT_TRUE( probes.sample( { 2, 0, 0 }, cube ) );
	EXPECT_TRUE( probes.sample( { 40, 0, 0 }, cube ) );
	EXPECT_TRUE( ::releaseInstance( b ) );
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
	Fixture f;
	auto& a = make( f, "map1", 1 ); auto& b = make( f, "map2", 1 );
	auto& lights = f.store->getComponent<pod::LightLayers>();
	lights.atlases["map1.png"] = layered( { 3, 4 } );
	lights.atlases["map2.png"] = layered( { 4, 5 } );
	lights.levels[3] = 0.0f; lights.levels[4] = 0.5f; lights.levels[5] = 2.0f;
	lights.levels[99] = 0.1f; // a light that no layer has
	lights.changed.insert( 3 ); lights.changed.insert( 5 );
	lights.presetStyles = true;

	EXPECT_TRUE( ::releaseInstance( a ) );
	EXPECT_EQ( lights.atlases.size(), size_t(1) );
	EXPECT_EQ( lights.levels.size(), size_t(2) );
	EXPECT_EQ( lights.levels.count( 4 ), size_t(1) );
	EXPECT_EQ( lights.levels.count( 5 ), size_t(1) );
	EXPECT_FLOAT_EQ( lights.levels[4], 0.5f ); // as it was left
	EXPECT_EQ( lights.changed.size(), size_t(1) );
	EXPECT_TRUE( lights.presetStyles );

	// the last of them: nothing is lit by layers, and what the next map has comes with it
	EXPECT_TRUE( ::releaseInstance( b ) );
	EXPECT_TRUE( lights.atlases.empty() );
	EXPECT_TRUE( lights.levels.empty() );
	EXPECT_TRUE( lights.changed.empty() );
	EXPECT_FALSE( lights.presetStyles );
})

TEST(GraphRelease_AGraphThatHadNoLightmapLayersLeavesTheLevelsAsTheyAre, {
	Fixture f;
	auto& a = make( f, "crate", 1 );
	f.store->getComponent<pod::LightLayers>().levels[7] = 0.25f;
	EXPECT_TRUE( ::releaseInstance( a ) );
	EXPECT_EQ( f.store->getComponent<pod::LightLayers>().levels.count( 7 ), size_t(1) );
})

// a material's surface goes with its material's last holder; the surface sounds and the fog a graph set go with it (by its token), another's stay
TEST(GraphRelease_AMaterialsSurfaceGoesWithItsLastHolderAndTheSoundsAndFogAGraphSetGoWithIt, {
	Fixture f;
	auto& a = make( f, "crate", 1 ); auto& b = make( f, "crate", 1 ); auto& c = make( f, "barrel", 1 ); // (a and b hold crate.mat)
	auto& surfaces = f.store->getComponent<uf::sound::Surfaces>();
	auto& scenery = f.store->getComponent<uf::graph::Scenery>();
	surfaces.byMaterial["crate.mat"] = "wood";
	surfaces.byMaterial["barrel.mat"] = "metal";
	surfaces.sounds["wood"]["stepleft"].waves = { "a.wav" };
	surfaces.soundsOf["wood/stepleft"] = uf::graph::tokenOf( a );
	surfaces.sounds["metal"]["impacthard"].waves = { "c.wav" };
	surfaces.soundsOf["metal/impacthard"] = uf::graph::tokenOf( c );
	scenery.fog.distance = { 1, 40, 0.5f };
	scenery.fogOf = uf::graph::tokenOf( a );

	// the first holder of crate.mat: its surface stays (b holds it), its sounds and its fog go
	EXPECT_TRUE( ::releaseInstance( a ) );
	EXPECT_EQ( surfaces.byMaterial.count( "crate.mat" ), size_t(1) );
	EXPECT_EQ( surfaces.sounds.count( "wood" ), size_t(0) );
	EXPECT_EQ( surfaces.soundsOf.count( "wood/stepleft" ), size_t(0) );
	EXPECT_TRUE( surfaces.sounds.count( "metal" ) && surfaces.sounds.at( "metal" ).count( "impacthard" ) ); // (another's)
	EXPECT_EQ( scenery.fogOf, uint32_t(0) );
	EXPECT_FLOAT_EQ( scenery.fog.distance.z, 0.0f );

	// its last holder: the surface goes with it
	scenery.fog.distance = { 2, 20, 0.25f };
	scenery.fogOf = uf::graph::tokenOf( c );
	EXPECT_TRUE( ::releaseInstance( b ) );
	EXPECT_EQ( surfaces.byMaterial.count( "crate.mat" ), size_t(0) );
	EXPECT_EQ( surfaces.byMaterial.count( "barrel.mat" ), size_t(1) );
	EXPECT_EQ( scenery.fogOf, uf::graph::tokenOf( c ) ); // (another's fog stays)
	EXPECT_FLOAT_EQ( scenery.fog.distance.z, 0.25f );

	EXPECT_TRUE( ::releaseInstance( c ) );
	EXPECT_TRUE( surfaces.byMaterial.empty() );
	EXPECT_TRUE( surfaces.sounds.empty() && surfaces.soundsOf.empty() );
	EXPECT_EQ( scenery.fogOf, uint32_t(0) );
})

// where a graph's bake writes its lightmaps and where it reads them from: its baker's `baking.output`, else its own name's, so two graphs in a folder do
// not take each other's (`test GraphLightmaps`)
TEST(GraphLightmaps_AGraphsLightmapsAreWhereItsBakerSaysElseUnderItsOwnName, {
	uf::graph::ImportContext world, props, said;
	uf::graph::ownModel( world ).uri = "/scenes/x/world.shapes";
	uf::graph::ownModel( props ).uri = "/scenes/x/props.shapes";
	uf::graph::ownModel( said ).uri = "/scenes/x/said.shapes";
	said.layers = { ::graphSaid( R"({ "baking": { "output": "./lightmap.%i.png" } })" ) };
	EXPECT_EQ( uf::graph::lightmapsOf( world ), uf::stl::string( "./lightmap.world.%i.png" ) );
	EXPECT_EQ( uf::graph::lightmapsOf( props ), uf::stl::string( "./lightmap.props.%i.png" ) );
	EXPECT_TRUE( uf::graph::lightmapsOf( world ) != uf::graph::lightmapsOf( props ) );
	EXPECT_EQ( uf::graph::lightmapsOf( said ), uf::stl::string( "./lightmap.%i.png" ) ); // (as said: dctest's world)
	// (an instance's: as its root says now, of its model's name)
	uf::Object root;
	root.getComponent<uf::graph::Instance>().model = world.model;
	EXPECT_EQ( uf::graph::lightmapsOf( root ), uf::stl::string( "./lightmap.world.%i.png" ) );
	::describedAs( root, said.layers );
	EXPECT_EQ( uf::graph::lightmapsOf( root ), uf::stl::string( "./lightmap.%i.png" ) );
})

#if !UF_ENV_DREAMCAST
TEST_WHEN(GraphRelease_AGraphGivesBackTheSlicesOfTheStaticGridThatAreItsOwnAndANodeThoseOfItsOwn, uf::renderer::caps().gi, {
	Fixture f;
	auto& a = make( f, "world1", 1 ); auto& b = make( f, "world2", 1 );
	auto& grid = f.store->getComponent<uf::gi::SceneGrid>();
	grid.world = std::make_shared<uf::gi::StaticWorld>();
	auto& slices = grid.world->slices;
	const auto name = []( uint32_t token, int node, int slice ) { return uf::stl::string( ( std::to_string( token ) + ":" + std::to_string( node ) + ":" + std::to_string( slice ) ).c_str() ); };
	const uint32_t ta = uf::graph::tokenOf( a ), tb = uf::graph::tokenOf( b );
	slices[name( ta, 0, 0 )]; slices[name( ta, 0, 1 )]; slices[name( ta, 2, 0 )];
	slices[name( tb, 0, 0 )];
	EXPECT_EQ( uf::gi::dropSlices( grid, ta, 7 ), size_t(0) ); // a node that has none
	EXPECT_FALSE( grid.dirty );

	EXPECT_TRUE( uf::graph::release( a, uf::graph::modelOf( a ).nodes[0] ) );
	EXPECT_EQ( slices.size(), size_t(2) );
	EXPECT_EQ( slices.count( name( ta, 2, 0 ) ), size_t(1) );
	EXPECT_TRUE( grid.dirty );

	grid.dirty = false;
	EXPECT_TRUE( ::releaseInstance( a ) );
	EXPECT_EQ( slices.size(), size_t(1) );
	EXPECT_EQ( slices.count( name( tb, 0, 0 ) ), size_t(1) );
	EXPECT_TRUE( grid.dirty );
})
#endif

// What a texture's index is: its place among the images of its own kind (`test GraphPlace`)
TEST(GraphPlace_AnImageIsPlacedAmongTheImagesOfItsOwnKindThatAreBeforeIt, {
	uf::graph::Resources resources;
	const auto flat = uf::renderer::TextureKind::FLAT, cube = uf::renderer::TextureKind::CUBE;
	resources.images["a"].kind = flat;
	resources.images["b"].kind = cube;
	resources.images["c"].kind = flat;
	resources.images["d"].kind = cube;
	resources.images["e"].kind = flat;
	EXPECT_EQ( graphdetail::placeAmongKind( resources, "a" ), 0 );
	EXPECT_EQ( graphdetail::placeAmongKind( resources, "c" ), 1 );
	EXPECT_EQ( graphdetail::placeAmongKind( resources, "e" ), 2 ); // not 4, its place among all of them
	EXPECT_EQ( graphdetail::placeAmongKind( resources, "b" ), 0 );
	EXPECT_EQ( graphdetail::placeAmongKind( resources, "d" ), 1 );
	EXPECT_EQ( graphdetail::placeAmongKind( resources, "nothing" ), -1 );
	// an image that was given back is the empty texture of its kind, and keeps its place in it
	pod::ImageTexture hole;
	hole.kind = flat;
	resources.images.erase( "c", hole );
	EXPECT_EQ( graphdetail::placeAmongKind( resources, "e" ), 2 );
	EXPECT_EQ( graphdetail::placeAmongKind( resources, "d" ), 1 );
})

TEST(GraphPlace_ANewImageTakesAPlaceThatWasGivenBackWhenItIsOfItsKindAndTheSlotsOfAKindAreCounted, {
	uf::graph::Resources resources;
	const auto flat = uf::renderer::TextureKind::FLAT, cube = uf::renderer::TextureKind::CUBE;
	resources.images["a"].kind = flat;
	resources.images["b"].kind = cube;
	resources.images["c"].kind = flat;
	pod::ImageTexture hole;
	hole.kind = flat;
	resources.images.erase( "a", hole );
	EXPECT_EQ( graphdetail::imageSlots( resources, flat ), size_t(2) );
	EXPECT_EQ( graphdetail::imageSlots( resources, cube ), size_t(1) );
	// a flat image goes where the flat one was, and what is after keeps its place among its kind
	EXPECT_TRUE( graphdetail::putImage( resources, "d", flat ).kind == flat );
	EXPECT_EQ( resources.images.indices["d"], size_t(0) );
	EXPECT_EQ( graphdetail::placeAmongKind( resources, "d" ), 0 );
	EXPECT_EQ( graphdetail::placeAmongKind( resources, "c" ), 1 );
	EXPECT_EQ( resources.images.keys.size(), size_t(3) );
	// a cube map is not put in the place of a flat one: after the last
	resources.images.erase( "d", hole );
	EXPECT_TRUE( graphdetail::putImage( resources, "e", cube ).kind == cube );
	EXPECT_EQ( resources.images.indices["e"], size_t(3) );
	EXPECT_TRUE( resources.images.isHole( 0 ) );
	EXPECT_EQ( graphdetail::imageSlots( resources, flat ), size_t(2) );
	EXPECT_EQ( graphdetail::imageSlots( resources, cube ), size_t(2) );
})


// what the renderer and streaming have of the scene's graphs is not copied with their components (one is made by copying a default)
TEST(GraphDrawn_ACopyOfTheRenderersOrStreamingsComponentStartsWithoutWhatTheOneItWasMadeFromHad, {
	uf::graph::Drawn a;
	a.meshIds["crate"] = 7;
	a.touched.insert( "crate" );
	a.touchedAll = true;
	a.bounds["crate"].emplace_back();
	uf::graph::Drawn b = a;
	EXPECT_EQ( a.meshIds.size(), size_t(1) );
	EXPECT_TRUE( b.meshIds.empty() );
	EXPECT_TRUE( b.touched.empty() );
	EXPECT_FALSE( b.touchedAll );
	EXPECT_TRUE( b.bounds.empty() );
	uf::graph::Residency c;
	c.meshes["crate"] = uf::graph::MESH_EVICTED;
	c.wanted.insert( 3 );
	uf::graph::Residency d = c;
	EXPECT_EQ( c.meshes.size(), size_t(1) );
	EXPECT_TRUE( d.meshes.empty() );
	EXPECT_TRUE( d.wanted.empty() );
	// (and one assigned is emptied: what is let go with the renderer's)
	b = {};
	a = b;
	EXPECT_TRUE( a.meshIds.empty() && a.touched.empty() && !a.touchedAll && a.bounds.empty() );
	c = {};
	EXPECT_TRUE( c.meshes.empty() && c.wanted.empty() );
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

TEST(GraphHidden_WhatANodeDrawsIsLeftOutOfItsDrawsAndPutBackWhereItWasWithNothingAfterItMoved, {
	Fixture f;
	auto& root = make( f, "a", 3 ); make( f, "b", 2 );
	const auto& nodes = uf::graph::modelOf( root ).nodes;
	auto laid = lay( f );
	const auto* b = laid.commandOf( "b", 0 );
	EXPECT_TRUE( b != NULL );
	if ( !b ) return;
	const auto commandOfB = *b;
	const auto* a = laid.commandOf( "a", 0 );
	const uint32_t row0 = a ? a->instanceID : 0;

	EXPECT_TRUE( uf::graph::setHidden( root, nodes[1] ) );
	EXPECT_FALSE( uf::graph::setHidden( root, nodes[1] ) ); // it is
	EXPECT_TRUE( uf::graph::isHidden( root, nodes[1] ) );
	EXPECT_FALSE( uf::graph::isHidden( root, nodes[0] ) );
	EXPECT_EQ( uf::graph::hiddenCount( f.drawn() ), size_t(1) );
	laid = lay( f );
	for ( uint32_t d = 0; d < 2; ++d ) {
		const auto* command = laid.commandOf( "a", d );
		EXPECT_TRUE( command != NULL );
		if ( !command ) continue;
		EXPECT_EQ( command->instances, 2u ); EXPECT_EQ( command->total, 2u ); EXPECT_EQ( command->instanceID, row0 + d * 2 ); // nodes 0 and 2 draw it
		const auto rows = laid.rowsOf( "a", d );
		EXPECT_EQ( rows.size(), size_t(2) );
		if ( rows.size() != 2 ) continue;
		EXPECT_EQ( (int32_t) rows[0].objectID, slotOf( f, laid, root, 0 ) ); EXPECT_EQ( (int32_t) rows[1].objectID, slotOf( f, laid, root, 2 ) );
		EXPECT_EQ( rows[0].primitiveID, d ); // of its own draw
	}
	// what is of the room that is not filled any more is dead, and the room is what it was
	static const pod::Instance dead = {};
	if ( row0 + 5 < laid.arrays.instances.size() ) {
		EXPECT_EQ( std::memcmp( &laid.arrays.instances[row0 + 4], &dead, sizeof(dead) ), 0 );
		EXPECT_EQ( std::memcmp( &laid.arrays.instances[row0 + 5], &dead, sizeof(dead) ), 0 );
	}
	// what is after does not move or change
	b = laid.commandOf( "b", 0 );
	EXPECT_TRUE( b && std::memcmp( b, &commandOfB, sizeof(commandOfB) ) == 0 );

	// shown again, it is all as it was
	EXPECT_TRUE( uf::graph::setHidden( root, nodes[1], false ) );
	EXPECT_EQ( uf::graph::hiddenCount( f.drawn() ), size_t(0) );
	laid = lay( f );
	EXPECT_EQ( laid.rowsOf( "a" ), size_t(6) );
	b = laid.commandOf( "b", 0 );
	EXPECT_TRUE( b && std::memcmp( b, &commandOfB, sizeof(commandOfB) ) == 0 );
})

TEST(GraphHidden_ADrawThatEveryObjectIsHiddenInHasNothingAndIsDrawnAgainWhenOneIsShown, {
	Fixture f;
	auto& root = make( f, "a", 2 ); make( f, "b", 1 );
	const auto& nodes = uf::graph::modelOf( root ).nodes;
	uf::graph::setHidden( root, nodes[0] ); uf::graph::setHidden( root, nodes[1] );
	auto laid = lay( f );
	for ( uint32_t d = 0; d < 2; ++d ) {
		const auto* command = laid.commandOf( "a", d );
		EXPECT_TRUE( command && command->instances == 0 && command->total == 0 );
	}
	EXPECT_EQ( laid.rowsOf( "b" ), size_t(2) );
	uf::graph::setHidden( root, nodes[1], false );
	laid = lay( f );
	const auto rows = laid.rowsOf( "a", 0 );
	EXPECT_EQ( rows.size(), size_t(1) );
	EXPECT_TRUE( !rows.empty() && (int32_t) rows.front().objectID == slotOf( f, laid, root, 1 ) );
})

TEST(GraphHidden_ANodeWithNoObjectOrNoDrawsIsNotHiddenAndAnObjectThatIsGivenBackIsNotHiddenAfter, {
	uf::Object root, holder;
	auto& model = uf::graph::ownModel( root );
	model.meshes = { "a" }; model.primitives = { "a" };
	model.nodes.resize( 1 );
	pod::Node none;
	EXPECT_FALSE( uf::graph::setHidden( root, none ) ); // no object, no mesh
	EXPECT_FALSE( uf::graph::setHidden( root, model.nodes[0] ) ); // no object
	uf::graph::setEntity( root, 0, &holder );
	EXPECT_FALSE( uf::graph::setHidden( root, model.nodes[0] ) ); // an entity that draws nothing
	holder.getComponent<pod::Drawable>().object = 12345; model.nodes[0].mesh = 7;
	EXPECT_FALSE( uf::graph::setHidden( root, model.nodes[0] ) ); // a mesh the graph does not have

	Fixture f;
	auto& a = make( f, "crate", 2 );
	const auto& nodes = uf::graph::modelOf( a ).nodes;
	EXPECT_TRUE( uf::graph::setHidden( a, nodes[0] ) );
	EXPECT_EQ( uf::graph::hiddenCount( f.drawn() ), size_t(1) );
	EXPECT_TRUE( uf::graph::release( a, nodes[0] ) );
	EXPECT_EQ( uf::graph::hiddenCount( f.drawn() ), size_t(0) );
	EXPECT_FALSE( uf::graph::setHidden( a, nodes[0] ) ); // its object was given back
})

// The data of a mesh given up and asked for again (`test GraphResidency`)
namespace {
	uf::Object& evictable( Fixture& f, size_t objects, bool sourced = true ) {
		auto& root = make( f, "crate", objects );
		f.resources().meshes["crate"] = quadOf<uint32_t>();
		auto& mesh = f.resources().meshes["crate"];
		if ( sourced ) for ( size_t b = 0; b < mesh.buffers.size(); ++b ) uf::graph::ownModel( root ).streams.meshes["crate"].buffers.push_back( pod::StreamRegion{ "crate.bin", b * 1000, mesh.buffers[b].size() } );
		return root;
	}
	void hideAll( uf::Object& root ) { for ( const auto& node : uf::graph::modelOf( root ).nodes ) uf::graph::setHidden( root, node ); }
	size_t dataBytes( uf::Mesh& mesh ) {
		uf::stl::unordered_set<int32_t> seen;
		size_t total = 0;
		for ( auto& a : mesh.vertex.attributes ) if ( seen.insert( a.buffer ).second ) total += mesh.buffers[a.buffer].size();
		for ( auto& a : mesh.index.attributes ) if ( seen.insert( a.buffer ).second ) total += mesh.buffers[a.buffer].size();
		return total;
	}
}

TEST(GraphResidency_AMeshWithAPlaceToLoadItFromIsGivenUpWhenEveryInstanceOfItIsHiddenAndNotBefore, {
	Fixture f;
	auto& root = evictable( f, 2 );
	auto& mesh = f.resources().meshes["crate"];
	const size_t indirect = mesh.buffers[mesh.indirect.attributes.front().buffer].size();
	EXPECT_GT( dataBytes( mesh ), size_t(0) );
	uf::stl::string why;
	EXPECT_FALSE( uf::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "shown" ) );
	uf::graph::setHidden( root, uf::graph::modelOf( root ).nodes[0] );
	EXPECT_FALSE( uf::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "shown" ) ); // the other object is shown still
	EXPECT_FALSE( uf::graph::evictMesh( root, 0 ) );
	EXPECT_EQ( dataBytes( mesh ), size_t(24 + 4 * sizeof(uf::graph::mesh::Base)) ); // nothing was taken

	uf::graph::setHidden( root, uf::graph::modelOf( root ).nodes[1] );
	EXPECT_TRUE( uf::graph::canEvictMesh( root, 0 ) );
	EXPECT_TRUE( uf::graph::evictMesh( root, 0 ) );
	EXPECT_EQ( dataBytes( mesh ), size_t(0) );
	EXPECT_EQ( mesh.buffers[mesh.indirect.attributes.front().buffer].size(), indirect ); // what describes its draws stays
	EXPECT_TRUE( uf::graph::meshState( root, 0 ) == uf::graph::MESH_EVICTED );
	EXPECT_EQ( uf::graph::evictedMeshes( root ), size_t(1) );
	EXPECT_FALSE( uf::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "not resident" ) );
	EXPECT_FALSE( uf::graph::evictMesh( root, 0 ) );
})

TEST(GraphResidency_AMeshThatHasNoPlaceToLoadItFromOrThatTheWorldOrAMeshBodyIsMadeOfIsNotEvicted, {
	uf::stl::string why;
	{
		Fixture f;
		auto& root = evictable( f, 1, false );
		hideAll( root );
		EXPECT_FALSE( uf::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "no source" ) );
	}
	{
		Fixture f;
		auto& root = evictable( f, 1 );
		f.entities.back().setName( "worldspawn" );
		hideAll( root );
		EXPECT_FALSE( uf::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "world" ) );
	}
	{
		Fixture f;
		auto& root = evictable( f, 1 );
		ext::json::Value said; ext::json::decode( said, uf::stl::string( R"({ "physics": { "type": "hull" } })" ) );
		uf::description::describe( f.entities.back(), said );
		hideAll( root );
		EXPECT_FALSE( uf::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "mesh body" ) );
	}
	{
		Fixture f;
		auto& root = evictable( f, 1 );
		f.entities.back().getComponent<pod::Drawable>().overrides.still = true; // (its node said `gi.static` as its entity was made)
		hideAll( root );
		EXPECT_FALSE( uf::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "static" ) );
	}
	{
		Fixture f;
		auto& root = evictable( f, 1 );
		{ ext::json::Value said; said["gi"]["static"] = true; uf::graph::ownModel( root ).nodes[0].description = uf::description::fromKeys( said ); }
		hideAll( root );
		uf::graph::setEntity( root, 0, NULL ); // (not spawned: read from its description)
		EXPECT_FALSE( uf::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "static" ) );
		{ uf::description::Builder named; named.name( "worldspawn" ); uf::graph::ownModel( root ).nodes[0].description = std::make_shared<const uf::description::Description>( named.build() ); }
		EXPECT_FALSE( uf::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "world" ) );
	}
	{
		Fixture f;
		auto& root = evictable( f, 1 );
		hideAll( root );
		EXPECT_TRUE( uf::graph::canEvictMesh( root, 0, &why ) );
		// (its node's entity's body is of its mesh: a mesh's or a hull's)
		auto& body = uf::graph::entityOf( root, 0 )->getComponent<uf::ObjectBehavior::Metadata>().physics;
		body.type = uf::ObjectBehavior::MESH;
		EXPECT_FALSE( uf::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "mesh body" ) );
		body.type = uf::ObjectBehavior::NONE;
		EXPECT_TRUE( uf::graph::canEvictMesh( root, 0, &why ) );
		// a mesh with a collision model: what its body is made of is that, the mesh goes
		const auto& model = uf::graph::modelOf( root );
		uf::graph::ownModel( root ).colliders.emplace_back( uf::graph::colliderNameOf( model.meshes[0] ) );
		EXPECT_EQ( uf::graph::colliderOf( model, model.meshes[0] ), uf::graph::colliderNameOf( model.meshes[0] ) );
		body.type = uf::ObjectBehavior::HULL;
		EXPECT_TRUE( uf::graph::canEvictMesh( root, 0, &why ) );
		EXPECT_TRUE( uf::graph::colliderOf( model, "another" ).empty() );
	}
	{
		Fixture f;
		auto& root = evictable( f, 1 );
		hideAll( root );
		uf::graph::ownModel( root ).nodes[0].skin = 0;
		EXPECT_FALSE( uf::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "skinned" ) );
	}
	// an instance of the mesh in another graph that is shown keeps it too (the key is the registry's)
	{
		Fixture f;
		make( f, "crate", 1 );
		auto& root = evictable( f, 1 );
		hideAll( root );
		EXPECT_FALSE( uf::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "shown" ) );
	}
})

// a mesh used as a body's collider is kept whatever made the body
TEST(GraphResidency_AMeshThatABodyOfThePhysicsWorldHasForItsColliderIsNotEvictedWhateverMadeTheBody, {
	Fixture f;
	auto& root = evictable( f, 1 );
	hideAll( root );
	pod::World world;
	uf::stl::string why;
	EXPECT_TRUE( uf::graph::canEvictMesh( root, 0, &why, &world ) ); // a world with nothing of it

	auto& mesh = f.resources().meshes["crate"];
	mesh.updateDescriptor();
	for ( bool convex : { false, true } ) {
		f.entities.emplace_back();
		auto& other = f.entities.back();
		auto& body = uf::physics::create( world, other, 0.0f );
		uf::physics::initialize( body, mesh, convex );
		EXPECT_FALSE( uf::graph::canEvictMesh( root, 0, &why, &world ) ); EXPECT_EQ( why, uf::stl::string( "mesh body" ) );
		pod::World elsewhere;
		EXPECT_TRUE( uf::graph::canEvictMesh( root, 0, &why, &elsewhere ) );
		// and with the body gone, nothing reads it
		uf::physics::destroy( other );
		EXPECT_TRUE( uf::graph::canEvictMesh( root, 0, &why, &world ) );
	}
})

// draws of the world mesh follow what is near (`test GraphWorldDraws`)
TEST(GraphWorldDraws_ThereAreDrawsToSayALevelOfWhenTheWorldIsAMeshThatHasAPlaceToBeReadFrom, {
	Fixture f;
	auto& root = evictable( f, 1, false );
	uf::graph::ownModel( root ).world = 0;
	EXPECT_EQ( uf::graph::worldDrawCount( root ), size_t(0) );
	EXPECT_FALSE( uf::graph::setWorldDraws( root, { 0, 0 } ) );
	EXPECT_TRUE( root.getComponent<uf::graph::Streaming>().draws.empty() );
	uf::stl::vector<pod::Vector3f> lo, hi;
	EXPECT_FALSE( uf::graph::worldDrawBoxes( root, lo, hi ) );

	Fixture g;
	auto& cached = evictable( g, 1 ); // from a cache
	EXPECT_EQ( uf::graph::worldDrawCount( cached ), size_t(0) );
	uf::graph::ownModel( cached ).world = 0;
	EXPECT_EQ( uf::graph::worldDrawCount( cached ), size_t(2) );
})

TEST(GraphWorldDraws_TheBoxOfADrawIsWhereTheWorldNodeMakesIt, {
	Fixture f;
	auto& root = evictable( f, 1 );
	uf::graph::ownModel( root ).world = 0;
	auto& primitives = f.resources().primitives["crate"];
	primitives[0].instance.bounds.min = { -1, 0, -1 }; primitives[0].instance.bounds.max = { 1, 2, 1 };
	primitives[1].instance.bounds.min = { 5, 5, 5 }; primitives[1].instance.bounds.max = { 4, 4, 4 };
	primitives[1].instance.bounds.center = { 7, 8, 9 };
	{ uf::description::Builder placed; placed.position( { 10, 0, 0 } ); uf::graph::ownModel( root ).nodes[0].description = std::make_shared<const uf::description::Description>( placed.build() ); } // (where its importer put it)
	uf::stl::vector<pod::Vector3f> lo, hi;
	EXPECT_TRUE( uf::graph::worldDrawBoxes( root, lo, hi ) );
	EXPECT_EQ( lo.size(), size_t(2) ); EXPECT_EQ( hi.size(), size_t(2) );
	if ( lo.size() != 2 ) return;
	EXPECT_NEAR( lo[0].x, 9.0f, 1.0e-5f ); EXPECT_NEAR( hi[0].x, 11.0f, 1.0e-5f ); EXPECT_NEAR( hi[0].y, 2.0f, 1.0e-5f );
	EXPECT_NEAR( lo[1].x, 17.0f, 1.0e-5f ); EXPECT_NEAR( hi[1].x, 17.0f, 1.0e-5f ); EXPECT_NEAR( lo[1].z, 9.0f, 1.0e-5f );
})

TEST(GraphWorldDraws_ALevelThatADrawHasNotIsTheLastItHasAndWhatWasSaidIsAppliedWhenTheHashOfItIsWhatWasLoaded, {
	Fixture f;
	auto& root = evictable( f, 1 );
	uf::graph::ownModel( root ).world = 0;
	auto& primitives = f.resources().primitives["crate"];
	primitives[0].lod.levels[1].indices = 3; primitives[0].lod.levels[2].indices = 0;
	EXPECT_TRUE( uf::graph::worldDrawsApplied( root ) ); // nothing was said

	auto& streams = root.getComponent<uf::graph::Streaming>();
	EXPECT_TRUE( uf::graph::setWorldDraws( root, { 3, 2 } ) );
	EXPECT_EQ( streams.draws.size(), size_t(2) );
	EXPECT_EQ( int( streams.draws[0] ), 1 ); EXPECT_EQ( int( streams.draws[1] ), 0 );
	EXPECT_FALSE( uf::graph::setWorldDraws( root, { 1, 0 } ) ); // the same, said another way: not a change
	EXPECT_FALSE( uf::graph::worldDrawsApplied( root ) );
	streams.hash = uf::algo::fnv1a( streams.draws );
	EXPECT_TRUE( uf::graph::worldDrawsApplied( root ) );

	EXPECT_TRUE( uf::graph::setWorldDraws( root, { -1, 0, 3 } ) );
	EXPECT_EQ( streams.draws.size(), size_t(2) );
	EXPECT_EQ( int( streams.draws[0] ), -1 );
	EXPECT_FALSE( uf::graph::worldDrawsApplied( root ) );
})

TEST(GraphWorldDraws_TheDrawsThatAreInMemoryAreThoseWhoseCommandIsNotEmpty, {
	Fixture f;
	auto& root = evictable( f, 1 );
	uf::graph::ownModel( root ).world = 0;
	auto& primitives = f.resources().primitives["crate"];
	for ( auto& primitive : primitives ) primitive.drawCommand.indices = 0; // (none in memory)
	EXPECT_EQ( uf::graph::worldDrawsResident( root ), size_t(0) );
	primitives[0].drawCommand.indices = 6; primitives[0].drawCommand.vertices = 4;
	EXPECT_EQ( uf::graph::worldDrawsResident( root ), size_t(1) );
	primitives[1].drawCommand.indices = 3;
	EXPECT_EQ( uf::graph::worldDrawsResident( root ), size_t(2) );
})

TEST(GraphResidency_ShowingTheDrawsOfAnEvictedMeshAsksForItAndTheyAreShownWhenItHasCome, {
	Fixture f;
	auto& root = evictable( f, 2 );
	hideAll( root );
	EXPECT_TRUE( uf::graph::evictMesh( root, 0 ) );
	auto& wanted = f.residency().wanted;

	// asked to be shown, it is not: the mesh is asked for, and what asked is remembered
	EXPECT_FALSE( uf::graph::setHidden( root, uf::graph::modelOf( root ).nodes[0], false ) );
	EXPECT_TRUE( uf::graph::isHidden( root, uf::graph::modelOf( root ).nodes[0] ) );
	EXPECT_TRUE( uf::graph::meshState( root, 0 ) == uf::graph::MESH_LOADING );
	EXPECT_EQ( uf::graph::loadingMeshes( root ), size_t(1) );
	EXPECT_EQ( wanted.size(), size_t(1) );
	// and what is asked to be hidden is not wanted any more
	uf::graph::setHidden( root, uf::graph::modelOf( root ).nodes[1], false ); EXPECT_EQ( wanted.size(), size_t(2) );
	uf::graph::setHidden( root, uf::graph::modelOf( root ).nodes[1], true ); EXPECT_EQ( wanted.size(), size_t(1) );
	// requesting what is evicted or loading is true, what is here is false
	EXPECT_TRUE( uf::graph::requestMesh( root, 0 ) );

	f.resources().meshes["crate"] = quadOf<uint32_t>();
	graphdetail::meshArrived( root, 0 );
	EXPECT_TRUE( uf::graph::meshState( root, 0 ) == uf::graph::MESH_RESIDENT );
	EXPECT_EQ( uf::graph::evictedMeshes( root ), size_t(0) );
	EXPECT_FALSE( uf::graph::isHidden( root, uf::graph::modelOf( root ).nodes[0] ) );
	EXPECT_TRUE( uf::graph::isHidden( root, uf::graph::modelOf( root ).nodes[1] ) );
	EXPECT_TRUE( wanted.empty() );
	EXPECT_FALSE( uf::graph::requestMesh( root, 0 ) ); // it is here
	// shown, it is not given up
	EXPECT_FALSE( uf::graph::canEvictMesh( root, 0 ) );
})

// its graphic goes (the renderer keeps it until the frames that may draw it are done), its objects keep their rows, drawn again when it is back
TEST(GraphResidency_AGivenUpMeshIsNotDrawnUntilItIsBack, {
	Fixture f;
	auto& root = evictable( f, 2 );
	for ( auto& entity : f.entities ) entity.getComponent<pod::Drawable>().drawn = true; // (as a reload leaves them)
	hideAll( root );
	EXPECT_TRUE( uf::graph::evictMesh( root, 0 ) );
	for ( auto& entity : f.entities ) EXPECT_FALSE( entity.getComponent<pod::Drawable>().drawn );
	EXPECT_FALSE( uf::renderer::meshDrawn( f.drawn().scene, f.drawn().meshIds["crate"] ) );
	for ( int32_t node = 0; node < (int32_t) uf::graph::modelOf( root ).nodes.size(); ++node ) EXPECT_TRUE( uf::graph::hasObject( root, node ) );
})

// a material's sound for an event: its surface's (what its importer said), else the default's, else the engine's own (sounds/surfaces.json); a wave
// not twice in a row; none for an event no one says (the current scene's: what the start-up tests' put theirs in, this test's taken out after)
TEST(GraphSounds_AMaterialSoundsAsItsSurfaceThenTheDefaults, {
	auto& resources = uf::graph::ofCurrentScene<uf::graph::Resources>();
	auto& surfaces = uf::graph::ofCurrentScene<uf::sound::Surfaces>();
	const uf::stl::string floor = "tests: floor", unsaid = "tests: unsaid", metal = "tests: metal";
	resources.materials[floor] = pod::Material{};
	resources.materials[unsaid] = pod::Material{};
	const int32_t floorID = (int32_t) resources.materials.indices[floor], unsaidID = (int32_t) resources.materials.indices[unsaid];
	surfaces.byMaterial[floor] = metal;
	auto& step = surfaces.sounds[metal]["stepleft"];
	step.waves = { "a.wav", "b.wav" };
	step.volume = { 0.5f, 0.5f };
	EXPECT_TRUE( uf::graph::surfaceOf( floorID ) == metal );
	EXPECT_TRUE( uf::graph::surfaceOf( unsaidID ) == "default" );
	const auto first = uf::graph::soundOf( floorID, "stepleft" ), second = uf::graph::soundOf( floorID, "stepleft" );
	EXPECT_TRUE( ( first.filename == "a.wav" || first.filename == "b.wav" ) && second.filename != first.filename );
	EXPECT_NEAR( first.volume, 0.5f, 1.0e-6f );
	EXPECT_NEAR( first.pitch, 1.0f, 1.0e-6f );
	EXPECT_TRUE( uf::graph::soundOf( unsaidID, "stepleft" ).filename.starts_with( "snd://footstep/" ) ); // (the engine's own default)
	EXPECT_TRUE( uf::graph::soundOf( floorID, "strain" ).filename.empty() );
	surfaces.byMaterial.erase( floor );
	surfaces.sounds.erase( metal );
	resources.materials.erase( floor );
	resources.materials.erase( unsaid );
})

// a node's description is the same whichever form its graph is read from: as its importer made it, its export (a folder) and its export as one file (a pack);
// what its graph reads of a node itself is its own (its region, that its transform is not under its parent's) (`test Graph`)
#if !UF_ENV_DREAMCAST
TEST(Graph_ANodeIsTheSameFromImportExportAndPack, {
	const uf::stl::string base = "user://cache/tests/graph-descriptions";
	uf::io::mkdir( base );
	const auto given = ::graphSaid( R"({ "storage": { "own": true } })" );
	GraphHolder imported;
	uf::graph::ownModel( imported.import ).uri = base + "/model.gltf";
	imported.import.layers = { given };
	imported.import.root = base + "/";
	::plainly( imported.import );
	const char* const nodes[] = {
		R"({ "behaviors": [ "MoverBehavior" ], "mover": { "speed": 2, "distance": 1.5 }, "io": { "name": "door", "id": 7, "links": [ { "relation": "OnOpen", "target": "lamp", "data": { "input": "TurnOn" } } ] },
			"physics": { "type": "obb", "mass": 5, "gravity": [ null, -4, null ] } })",
		R"({ "light": { "power": 3, "color": [ 1, 0.5, 0.25 ] }, "region": { "id": 3, "anchor": [ 0, 1, 0 ] }, "sky": true, "debug": { "parent node transforms": false } })",
		R"({ "assets": [ "./script.lua" ], "zz said to its script": { "value": 1 }, "io": { "name": "scripted" } })",
	};
	for ( const char* said : nodes ) {
		const int32_t index = (int32_t) imported.import.model->nodes.size();
		uf::graph::builderOf( imported.import, uf::graph::ownModel( imported.import ).nodes.emplace_back() ).name( FMT_FORMAT( "node{}", index ) );
		ext::json::Value keys;
		ext::json::decode( keys, uf::stl::string( said ) );
		uf::graph::describeKeys( imported.import, index, keys );
		uf::graph::ownModel( imported.import ).root.children.emplace_back( index );
	}
	uf::graph::describe( imported.import );
	uf::description::load( uf::graph::layersOf( imported.import ), uf::graph::importerTable(), &imported.import.importer );
	const auto absolute = []( const uf::graph::ImportContext& import, size_t i ) { const auto& d = import.model->nodes[i].description; return d && !( d->transformSet & uf::description::Description::REFERENCE ); };
	EXPECT_TRUE( absolute( imported.import, 1 ) );
	const auto regionsOf = []( const uf::graph::ImportContext& import ) { uf::region::Layout layout; uf::description::load( uf::graph::layersOf( import ), uf::region::Layout::properties(), &layout ); return layout.regions; };
	EXPECT_TRUE( regionsOf( imported.import ).size() == 1 && regionsOf( imported.import )[0].node == 1 && regionsOf( imported.import )[0].id == 3 );
	EXPECT_TRUE( ::keysOf( imported.import.model->nodes[1] ).contains( "light" ) && ::keysOf( imported.import.model->nodes[1] ).contains( "sky" ) && !::keysOf( imported.import.model->nodes[1] ).contains( "region" ) );
	const auto folder = ::saved( imported.import );
	imported.import.exporter.pack = true;
	const auto packed = ::saved( imported.import );

	for ( const auto& path : { folder, packed } ) {
		GraphHolder read;
		read.import.layers = { given };
		read.import.root = base + "/";
		uf::graph::load( read.import, path );
		EXPECT_EQ( read.import.model->nodes.size(), imported.import.model->nodes.size() );
		for ( size_t i = 0; i < read.import.model->nodes.size() && i < imported.import.model->nodes.size(); ++i ) {
			const auto& a = imported.import.model->nodes[i].description, & b = read.import.model->nodes[i].description;
			UF_EXPECT_( a && b && uf::description::toStream( *a ) == uf::description::toStream( *b ), "EXPECT", "node {} of {} is another: {} vs {}", i, path,
				a ? ext::json::encode( uf::description::toJson( *a ) ) : "", b ? ext::json::encode( uf::description::toJson( *b ) ) : "" );
			EXPECT_EQ( absolute( read.import, i ), absolute( imported.import, i ) );
		}
		EXPECT_TRUE( regionsOf( read.import ).size() == 1 && regionsOf( read.import )[0].node == 1 );
	}
	const auto& door = *imported.import.model->nodes[0].description;
	EXPECT_EQ( door.id.text(), uf::stl::string( "7" ) );
	EXPECT_EQ( uf::description::json( door.values, "io.name" ).as<uf::stl::string>( "" ), uf::stl::string( "door" ) );
	EXPECT_FALSE( imported.import.model->nodes[2].description->pending.empty() ); // (what its script may declare)
})
#endif

// a saved graph's manifest reads back as what it was from either form: every one under data/ (a folder's graph.json, a pack's), its bytes made again
// from what they read as the same bytes, its JSON the same, and its JSON read (and packed) as the same bytes (`test GraphManifest`)
#if !UF_ENV_DREAMCAST
TEST(GraphManifest_ASavedGraphsManifestReadsBackTheSameFromEitherForm, {
	const uf::stl::string base = uf::vfs::resolveBase( "data://" );
	uf::stl::vector<uf::stl::string> uris;
	for ( const char* folder : { "scenes", "models" } ) {
		for ( const auto& entry : std::filesystem::recursive_directory_iterator( ( base + folder ).c_str() ) ) {
			if ( !entry.is_regular_file() ) continue;
			const uf::stl::string relative = std::filesystem::relative( entry.path(), base.c_str() ).generic_string().c_str();
			if ( relative.find( "/zz_" ) != uf::stl::string::npos ) continue;
			if ( entry.path().filename() == "graph.json" ) uris.emplace_back( "data://" + relative );
			if ( entry.path().extension() != ".pack" ) continue;
			uf::pack::Reader reader;
			if ( reader.open( "data://" + relative ) ) for ( const auto& packed : reader.entries() ) {
				if ( packed.variant.empty() && ( packed.path == "graph.json" || packed.path.ends_with( "/graph.json" ) ) ) uris.emplace_back( "data://" + relative + "/" + packed.path );
			}
		}
	}
	size_t files = 0, packed = 0;
	for ( const auto& uri : uris ) {
		uf::graph::Manifest manifest;
		if ( !uf::graph::readManifest( uri, manifest ) ) continue; // (an older export's: refused, exported again it reads)
		++files;
		if ( uf::vfs::format( uri ) == "native" ) ++packed;
		const auto bytes = manifest.toBytes();
		const auto json = manifest.toJson();
		uf::graph::Manifest fromBytes, fromJson;
		UF_EXPECT_( fromBytes.fromBytes( bytes ) && fromBytes.toBytes() == bytes, "EXPECT", "{}: its bytes made again from what they read as are other bytes", uri );
		UF_EXPECT_( fromJson.fromJson( json ) && (const ext::json::base_value&) fromJson.toJson() == (const ext::json::base_value&) json, "EXPECT", "{}: its JSON made again from what it reads as is other JSON", uri );
		UF_EXPECT_( fromJson.toBytes() == bytes, "EXPECT", "{}: its JSON reads as other bytes", uri );
		uf::stl::vector<uint8_t> converted;
		UF_EXPECT_( uf::pack::packJson( "graph.json", json, uri, converted ) && converted == bytes, "EXPECT", "{}: its JSON is not packed as its bytes", uri );
		const auto counts = []( const uf::graph::Manifest& m ) { return uf::stl::vector<size_t>{ m.meshes.size(), m.images.size(), m.nodes.size(), m.primitives.size(), m.bvhs.size(), m.skins.size(), m.colliders.size(), m.animations.size() }; };
		UF_EXPECT_( counts( fromBytes ) == counts( manifest ) && counts( fromJson ) == counts( manifest ), "EXPECT", "{}: its tables read back as others", uri );
	}
	EXPECT_GE( files, (size_t) 1 );
	EXPECT_GE( packed, (size_t) 1 );
})
#endif

// a model is built once and shared by the graphs read of its file into its store as what shapes it says (its key, how it is read and built), each its
// own instance of it (`test GraphShare`)
#if !UF_ENV_DREAMCAST
namespace {
	// an export of two nodes and a material of a texture of an image; `probes`: an ambient probe of its own too
	uf::stl::string shareable( bool probes = false ) {
		const uf::stl::string base = probes ? "user://cache/tests/graph-share-probes" : "user://cache/tests/graph-share";
		uf::io::mkdir( base );
		GraphHolder written;
		uf::graph::ownModel( written.import ).uri = base + "/model.gltf";
		::plainly( written.import );
		auto& model = uf::graph::ownModel( written.import );
		for ( const char* name : { "base", "lamp" } ) uf::graph::builderOf( written.import, model.nodes.emplace_back() ).name( name );
		model.root.children = { 0, 1 };
		uf::stl::vector<uint8_t> pixels( 4 * 4 * 4, 200 );
		model.images = { "checker" };
		written.resources().images["checker"].data.loadFromBuffer( pixels, { 4, 4 }, 8, 4 );
		model.textures = { "checker" };
		written.resources().textures["checker"].index = 0;
		model.materials = { "painted" };
		written.resources().materials["painted"].indexAlbedo = 0;
		if ( probes ) { pod::Vector3f cube[6] = {}; written.store->getComponent<pod::AmbientProbes>().add( { 0, 1, 0 }, cube, uf::graph::tokenOf( written.import ) ); }
		uf::graph::describe( written.import );
		uf::description::load( uf::graph::layersOf( written.import ), uf::graph::importerTable(), &written.import.importer );
		return ::saved( written.import );
	}
	// a graph read of a file into a store (shared with the others read into it) as an entity reads one (read, its model built, an instance of it made on its
	// root, said to be what loads it), as `said` says (its `graph` block)
	struct SharedRead {
		uf::graph::ImportContext import;
		uf::Object root;
		SharedRead( const std::shared_ptr<uf::Component>& store, const uf::stl::string& path, const char* said ) {
			ext::json::Value keys;
			ext::json::decode( keys, uf::stl::string( said ) );
			keys["storage"]["own"] = true;
			keys["stream"]["enabled"] = false;
			import.store = store;
			import.layers = { ::graphSaid( keys ) };
			::describedAs( root, import.layers );
			uf::graph::load( import, path );
			uf::graph::process( import, root );
		}
		~SharedRead() {
			for ( auto* child : uf::Entity::container_t( root.getChildren() ) ) { root.removeChild( *child ); delete (uf::Object*) child; }
		}
		// what its instance is of
		const std::shared_ptr<const uf::graph::Model>& model() const { return uf::graph::instanceOf( root )->model; }
		uint32_t token() const { return uf::graph::instanceOf( root )->hold.token; }
	};
	// how many of what a model names a registry has
	size_t heldOf( const uf::graph::Resources& resources, const uf::graph::Model& model ) {
		size_t held = 0;
		for ( const auto& name : model.materials ) held += resources.materials.map.count( name );
		for ( const auto& name : model.textures ) held += resources.textures.map.count( name );
		for ( const auto& name : model.images ) held += resources.images.map.count( name );
		return held;
	}
}
TEST(GraphShare_TwoReadsOfAFileUnderTheSameKeyInAStoreHoldTheSameModel, {
	const auto path = ::shareable();
	const auto store = std::make_shared<uf::Component>();
	RendererScene drawn( *store );
	SharedRead a( store, path, R"({ "key": "Shared" })" ), b( store, path, R"({ "key": "Shared" })" );
	EXPECT_TRUE( a.model() == b.model() );
	EXPECT_TRUE( a.model()->built && !a.model()->tagged );
	EXPECT_EQ( b.model()->nodes.size(), size_t(2) );
	EXPECT_EQ( b.model()->uri, a.model()->uri );
	// (each its own instance: its own entities)
	EXPECT_TRUE( uf::graph::entityOf( a.root, 1 ) && uf::graph::entityOf( b.root, 1 ) && uf::graph::entityOf( a.root, 1 ) != uf::graph::entityOf( b.root, 1 ) );
	EXPECT_EQ( store->getComponent<uf::graph::Resources>().materials.live(), size_t(1) );
})
TEST(GraphShare_AReadUnderAnotherKeyOrWithASettingThatShapesTheBuildIsAModelOfItsOwn, {
	const auto path = ::shareable();
	const auto store = std::make_shared<uf::Component>();
	RendererScene drawn( *store );
	SharedRead a( store, path, R"({ "key": "Shared" })" ), other( store, path, R"({ "key": "Other" })" );
	SharedRead simple( store, path, R"({ "key": "Shared", "debug": { "simple": true } })" ), whole( store, path, R"({ "key": "Shared", "renderer": { "minified": false } })" );
	SharedRead faster( store, path, R"({ "key": "Shared", "animations": { "speed": 2 } })" ), culled( store, path, R"({ "key": "Shared", "renderer": { "cull mode": "none" } })" );
	EXPECT_TRUE( other.model() != a.model() );
	EXPECT_TRUE( simple.model() != a.model() );
	EXPECT_TRUE( whole.model() != a.model() && whole.model() != simple.model() );
	EXPECT_TRUE( faster.model() == a.model() ); // (what does not shape it: its own)
	EXPECT_TRUE( culled.model() == a.model() );
	EXPECT_TRUE( uf::graph::drawDefaultsOf( culled.root ).cull == uf::renderer::Cull::NONE && uf::graph::drawDefaultsOf( a.root ).cull == uf::renderer::Cull::BACK ); // (each instance's)
	EXPECT_EQ( a.model()->key, uf::stl::string( "Shared" ) );
	EXPECT_EQ( other.model()->key, uf::stl::string( "Other" ) );
})
TEST(GraphShare_ReleasingTheFirstGraphOfASharedModelKeepsTheSecondsAndReleasingBothGivesThemBack, {
	const auto path = ::shareable();
	const auto store = std::make_shared<uf::Component>();
	const auto& resources = store->getComponent<uf::graph::Resources>();
	RendererScene drawn( *store );
	SharedRead a( store, path, R"({ "key": "Shared" })" ), b( store, path, R"({ "key": "Shared" })" );
	const auto& model = *b.model();
	EXPECT_EQ( ::heldOf( resources, model ), size_t(3) );
	EXPECT_TRUE( ::releaseInstance( a.root ) );
	EXPECT_EQ( ::heldOf( resources, model ), size_t(3) );
	const auto image = resources.images.map.find( model.images[0] );
	EXPECT_TRUE( image != resources.images.map.end() && image->second.texture != 0 );
	EXPECT_TRUE( ::releaseInstance( b.root ) );
	EXPECT_EQ( ::heldOf( resources, model ), size_t(0) );
	// (its names gone with the graphs that had them, the model they hold is not taken: built again)
	SharedRead c( store, path, R"({ "key": "Shared" })" );
	EXPECT_TRUE( c.model() != b.model() );
	EXPECT_EQ( ::heldOf( resources, *c.model() ), size_t(3) );
})
TEST(GraphShare_AModelWhoseBuildPutAmbientProbesUnderItsBuildersTokenIsNotShared, {
	const auto path = ::shareable( true );
	const auto store = std::make_shared<uf::Component>();
	const auto& probes = store->getComponent<pod::AmbientProbes>();
	RendererScene drawn( *store );
	SharedRead a( store, path, R"({ "key": "Lit" })" ), b( store, path, R"({ "key": "Lit" })" );
	EXPECT_TRUE( a.model()->tagged );
	EXPECT_TRUE( a.model() != b.model() );
	EXPECT_EQ( probes.count( a.token() ), size_t(1) );
	EXPECT_EQ( probes.count( b.token() ), size_t(1) );
	EXPECT_TRUE( ::releaseInstance( a.root ) );
	EXPECT_EQ( probes.count( b.token() ), size_t(1) );
})
#endif
