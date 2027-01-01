#include <limen/engine/description/description.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/animated.h>
#include <limen/engine/io/io.h>
#include <limen/utils/renderer/backend.h>
#include <limen/engine/gi/static.h>
#include <limen/engine/nav/nav.h>
#include <limen/engine/animation/animator.h>
#include <limen/engine/npc/behavior.h>
#include <limen/utils/math/quaternion.h>
#include <limen/engine/graph/visibility.h>
#include <limen/engine/graph/residency.h>
#include <limen/engine/graph/spawn.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/utils/math/physics/impl.h>
#include <limen/utils/time/time.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/tests/tests.h>
#include <limen/utils/io/vfs.h>
#include <limen/engine/asset/pack.h>
#include <limen/engine/record/entity.h>
#include <filesystem>

#include "graph_internal.h"
#include "../baking/behavior.h"

namespace {
	// a description layer holding only a `graph` block
	std::shared_ptr<const limen::description::Description> graphLayer( const ext::json::Value& graph ) { ext::json::Value keys; keys["graph"] = graph; return limen::description::fromKeys( keys ); }
	std::shared_ptr<const limen::description::Description> graphLayer( const char* text ) { ext::json::Value graph; ext::json::decode( graph, limen::stl::string( text ) ); return graphLayer( graph ); }
	// export settings entities/model.json gives every model
	void plainly( limen::graph::ImportContext& import ) { import.exporter.compression = "none"; }
	// saved at its model's uri with its exporter
	limen::stl::string saved( limen::graph::ImportContext& import ) { return limen::graph::save( import, import.exporter, import.model->uri ); }
	// a node description's keys
	ext::json::Value keysOf( const pod::Node& node ) { auto file = node.description ? limen::description::toJson( *node.description ) : ext::json::Value(); return ext::json::isObject( file ) && file.contains( "metadata" ) ? file["metadata"] : ext::json::object(); }
	// sets an entity's description layers, farthest first; an instance's root reads its tables from them
	void describedAs( limen::Object& root, const limen::stl::vector<std::shared_ptr<const limen::description::Description>>& layers ) {
		auto& origin = root.getComponent<limen::description::Origin>();
		origin = {};
		for ( const auto& layer : layers ) if ( layer ) { origin.over.emplace_back( layer.get() ); origin.own.emplace_back( layer ); }
	}
	// releases the root's instance from its resources
	bool releaseInstance( limen::Object& root ) { auto* instance = limen::graph::instanceOf( root ); return instance && limen::graph::release( *instance ); }
}

#include <deque>
#include <cstring>

// a graph's tables read from its description where their reader is: unset keys default, older keys by new name, names in any case
TEST(GraphTables_AreReadFromItsDescriptionAndWhatItDoesNotSayIsTheirDefault, {
	limen::Object root;
	auto& importer = root.getComponent<limen::graph::Importer>();
	EXPECT_FALSE( limen::graph::skinned( root ) );
	EXPECT_FALSE( limen::graph::drawDefaultsOf( root ).drawArmature );
	EXPECT_TRUE( limen::graph::drawDefaultsOf( root ).render );
	EXPECT_TRUE( importer.lightmap == limen::property::Toggle::AUTO );
	::describedAs( root, { ::graphLayer( R"({ "renderer": { "skinned": true, "cull mode": "FRONT", "front face": "ccw" }, "debug": { "draw": { "armature": true }, "static": true },
		"shaders": { "depth": { "fragment": "/old/depth.spv" } }, "lights": { "lightmap": false, "scale": 2 }, "stream": { "enabled": true, "radius": 0 }, "animations": { "animation": "walk" } })" ) } );
	graphdetail::readDefaults( root );
	limen::description::load( limen::graph::layersOf( root ), limen::graph::importerTable(), &importer );
	const auto& draws = limen::graph::drawDefaultsOf( root );
	EXPECT_TRUE( limen::graph::skinned( root ) );
	EXPECT_TRUE( draws.drawArmature );
	EXPECT_TRUE( draws.cull == limen::renderer::Cull::FRONT );
	EXPECT_EQ( draws.frontFace, (uint8_t) limen::graph::DrawDefaults::CCW );
	EXPECT_EQ( draws.shaders.depth, limen::stl::string( "/old/depth.spv" ) );
	const auto& lights = root.getComponent<limen::graph::LightDefaults>();
	EXPECT_NEAR( lights.scale, 2.0f, 1.0e-6f );
	EXPECT_TRUE( lights.still );
	EXPECT_TRUE( importer.lightmap == limen::property::Toggle::OFF );
	EXPECT_TRUE( importer.stream.enabled == limen::property::Toggle::ON );
	EXPECT_EQ( limen::animator::build( root )->rigging.animations.animation, limen::stl::string( "walk" ) );
	// read again: keys now unset are back to default
	::describedAs( root, { ::graphLayer( R"({ "renderer": { "separate": true } })" ) } );
	graphdetail::readDefaults( root );
	EXPECT_FALSE( limen::graph::skinned( root ) );
	EXPECT_TRUE( draws.separate );
	EXPECT_EQ( draws.shaders.depth, limen::stl::string( "/graph/depth/frag.spv" ) );
	EXPECT_NEAR( lights.scale, 1.0f, 1.0e-6f );
	EXPECT_TRUE( limen::animator::build( root )->rigging.animations.animation.empty() );
})

// an importer's lightmaps off survives the model template; else a graph beside another's bake takes that bake as its own
TEST(GraphTables_AnImportersLightmapsOffIsNotUndoneByTheModelTemplate, {
	limen::graph::ImportContext import;
	limen::description::Builder builder;
	builder.set( "graph.lights.lightmap", limen::property::Toggle::OFF );
	limen::graph::ownModel( import ).imported = std::make_shared<const limen::description::Description>( builder.build() );
	// an entity like dctest's props.json: the template, then its own
	ext::json::Value file;
	ext::json::decode( file, limen::stl::string( R"({ "import": "/model.json", "metadata": { "graph": { "baking": { "enabled": false } } } })" ) );
	const auto entity = std::make_shared<const limen::description::Description>( limen::description::fromJson( file, "scene://dctest/props.json" ) );
	auto chain = entity->chain();
	std::reverse( chain.begin(), chain.end() );
	for ( const auto* layer : chain ) import.layers.emplace_back( layer == entity.get() ? entity : std::shared_ptr<const limen::description::Description>( std::shared_ptr<const limen::description::Description>(), layer ) );
	EXPECT_EQ( limen::description::jsonOf( chain, "graph.baking.shadows" ).as<int>( 0 ), 8192 ); // the template is read
	limen::description::load( limen::graph::layersOf( import ), limen::graph::importerTable(), &import.importer );
	EXPECT_TRUE( import.importer.lightmap == limen::property::Toggle::OFF );
})

// an unspawned model's description is its file's chain, not the template's defaults; dctest's CesiumMan relies on renderer.invert
TEST_WHEN(GraphTables_AFileThatLoadsAModelSetsWhatItIsReadWith, limen::unit_test::writable(), {
	const limen::stl::string folder = "user://tmp/graph-tables/";
	limen::vfs::mkdir( folder );
	const limen::stl::string text = R"({ "import": "/model.json", "metadata": { "graph": { "renderer": { "invert": false } } } })";
	limen::vfs::write( folder + "animated.json", text.data(), text.size() );
	limen::description::forget( folder + "animated.json" ); // a same-named file read within the same second is cached
	limen::graph::ImportContext import;
	import.layers = limen::graph::descriptionOf( folder + "animated.json" );
	EXPECT_EQ( import.layers.size(), (size_t) 2 ); // the template, then the file
	limen::description::load( limen::graph::layersOf( import ), limen::graph::importerTable(), &import.importer );
	EXPECT_FALSE( import.importer.invert );
	EXPECT_EQ( limen::description::jsonOf( limen::graph::layersOf( import ), "graph.baking.shadows" ).as<int>( 0 ), 8192 ); // the template's
})

// an instance's light defaults are read as its light nodes are made: not set by name afterwards (editor, console, Lua), nor part of its record
TEST(GraphTables_LightDefaultsAreReadAsItsLightsAreMadeAndAreNeitherSetNorRecordedAfter, {
	limen::Object root;
	root.getComponent<limen::graph::Instance>();
	::describedAs( root, { ::graphLayer( R"({ "lights": { "scale": 2 } })" ) } );
	graphdetail::readDefaults( root );
	auto& lights = root.getComponent<limen::graph::LightDefaults>();
	EXPECT_NEAR( lights.scale, 2.0f, 1.0e-6f );
	EXPECT_FALSE( limen::property::set( root, "graph.lights.scale", ext::json::Value( 3.0f ) ).empty() );
	EXPECT_NEAR( lights.scale, 2.0f, 1.0e-6f );
	lights.scale = 3.0f; // as a change after load would leave it
	EXPECT_TRUE( limen::record::captureRoot( root ).kind == limen::record::Kind::PRISTINE );
})

// a toggle: true, false, or "auto", written back as given
TEST(GraphTables_AToggleIsWrittenBackAsGiven, {
	const auto& importer = limen::graph::importerTable();
	limen::graph::Importer read;
	EXPECT_EQ( limen::property::set( importer, &read, "graph.lights.lightmap", ext::json::Value( true ) ), limen::stl::string( "" ) );
	EXPECT_TRUE( limen::property::get( importer, &read, "graph.lights.lightmap" ).as<bool>( false ) );
	EXPECT_EQ( limen::property::set( importer, &read, "graph.stream.enabled", ext::json::Value( "auto" ) ), limen::stl::string( "" ) );
	EXPECT_EQ( limen::property::get( importer, &read, "graph.stream.enabled" ).as<limen::stl::string>( "" ), limen::stl::string( "auto" ) );
	EXPECT_FALSE( limen::property::set( importer, &read, "graph.stream.enabled", ext::json::Value( "sometimes" ) ).empty() );
})

// an entity's graph tables are properties at their paths, set on its instance root, each change rebuilding what depends on it; an export reads the
// entity's description with the changes over it, not the import's
TEST_WHEN(GraphTables_AnEntitysGraphIsSetByItsPropertysNameAndExportedWithTheChange, limen::unit_test::writable(), {
	limen::Object o;
	{ ext::json::Value keys; ext::json::decode( keys, limen::stl::string( R"({ "graph": { "renderer": { "cull mode": "front" } } })" ) ); limen::description::describe( o, keys ); }
	// an instance root, its tables on it
	o.getComponent<limen::graph::Instance>();
	limen::graph::ownModel( o ).imported = ::graphLayer( R"({ "renderer": { "cull mode": "front" }, "ik": [ { "name": "arm", "joints": [ "a", "b" ] } ] })" ); // the importer's ik
	auto& importer = o.getComponent<limen::graph::Importer>();
	graphdetail::readDefaults( o );
	auto& baker = o.getComponent<limen::BakingBehavior::State>();
	baker.active = true;
	auto& animator = *limen::animator::build( o );
	EXPECT_EQ( animator.rigging.ik.size(), (size_t) 1 ); // the importer's
	animator.rig.stale = false;
	EXPECT_EQ( limen::property::set( o, "graph.debug.draw.armature", ext::json::Value( true ) ), limen::stl::string( "" ) );
	EXPECT_TRUE( limen::graph::drawDefaultsOf( o ).drawArmature );
	EXPECT_EQ( limen::property::get( o, "graph.renderer.cull mode" ).as<limen::stl::string>( "" ), limen::stl::string( "front" ) );
	EXPECT_EQ( limen::property::set( o, "graph.animations.speed", ext::json::Value( 2.0 ) ), limen::stl::string( "" ) );
	EXPECT_NEAR( animator.rigging.animations.speed, 2.0f, 1.0e-6f );
	EXPECT_FALSE( animator.rig.stale ); // playback, not the rig
	EXPECT_EQ( limen::property::set( o, "graph.ik", ext::json::Value() ), limen::stl::string( "" ) ); // default: none
	EXPECT_TRUE( animator.rig.stale );
	EXPECT_FALSE( limen::property::set( o, "graph.renderer.cull mode", ext::json::Value( "sideways" ) ).empty() );
	EXPECT_FALSE( limen::property::set( o, "graph.lights.scale", ext::json::Value( 3.0 ) ).empty() ); // read as its lights are made: load-only
	EXPECT_EQ( limen::property::set( o, "graph.baking.enabled", ext::json::Value( false ) ), limen::stl::string( "" ) );
	EXPECT_FALSE( baker.active ); // follows the new setting
	ext::json::Value grid; for ( const uint32_t cells : { 2u, 1u, 2u } ) grid.emplace_back( cells );
	EXPECT_EQ( limen::property::set( o, "graph.grid.size", grid ), limen::stl::string( "" ) );
	EXPECT_EQ( importer.grid.size.x, 2u );
	EXPECT_TRUE( ext::json::isNull( limen::property::get( o, "graph.player" ) ) ); // read off its layers on enter: no table of the root's
	baker.root = "user://elsewhere"; // derived from the graph's folder, never written

	limen::stl::vector<const limen::description::Description*> layers;
	const auto described = limen::graph::descriptionOf( o );
	for ( const auto& layer : described ) layers.emplace_back( layer.get() );
	EXPECT_TRUE( limen::description::jsonOf( layers, "graph.debug.draw.armature" ).as<bool>( false ) );
	EXPECT_NEAR( limen::description::jsonOf( layers, "graph.animations.speed" ).as<float>( 0.0f ), 2.0f, 1.0e-6f );
	EXPECT_EQ( limen::description::jsonOf( layers, "graph.renderer.cull mode" ).as<limen::stl::string>( "" ), limen::stl::string( "front" ) );
	const auto ik = limen::description::jsonOf( layers, "graph.ik" );
	EXPECT_TRUE( ext::json::isArray( ik ) && ik.empty() ); // cleared, written as empty
	EXPECT_TRUE( ext::json::isNull( limen::description::jsonOf( layers, "graph.lights.scale" ) ) );
	EXPECT_FALSE( limen::description::jsonOf( layers, "graph.baking.enabled" ).as<bool>( true ) );
	auto cells = limen::description::jsonOf( layers, "graph.grid.size" );
	EXPECT_TRUE( ext::json::isArray( cells ) && cells.size() == 3 && cells[0].as<uint32_t>( 0 ) == 2u );
	EXPECT_TRUE( ext::json::isNull( limen::description::jsonOf( layers, "graph.baking.root" ) ) ); // derived, not written
})

// a name in two tables is set in one: on a model-loading entity, front face, cull mode and fragment shader are its model's draw defaults, elsewhere the
// overrides; baking.resolution is the importer's alone, the page its model was laid out at
TEST_WHEN(GraphTables_ANameTwoOfAnEntitysTablesHaveIsSetInOne, limen::asset::loaderOf( "a.glb" ) != NULL, { // (a glTF model: not the Dreamcast's)
	limen::Object entity;
	{ ext::json::Value keys; ext::json::decode( keys, limen::stl::string( R"({ "system": { "assets": [ "test://tables/model.glb" ] } })" ) ); limen::description::describe( entity, keys ); }
	EXPECT_TRUE( limen::drawable::loadsModel( entity ) );
	auto& overrides = entity.getComponent<pod::Drawable>().overrides;
	// the root of the model it loads, the instance's tables on it
	entity.getComponent<limen::graph::Instance>();
	auto& importer = entity.getComponent<limen::graph::Importer>();
	graphdetail::readDefaults( entity );
	entity.getComponent<limen::BakingBehavior::State>();
	EXPECT_EQ( limen::property::set( entity, "graph.renderer.cull mode", ext::json::Value( "none" ) ), limen::stl::string( "" ) );
	EXPECT_TRUE( limen::graph::drawDefaultsOf( entity ).cull == limen::renderer::Cull::NONE );
	EXPECT_EQ( (int) overrides.cull, 0xFF );
	EXPECT_TRUE( limen::property::find( entity, "graph.renderer.front face" ).binding->table == &limen::graph::DrawDefaults::properties() );
	ext::json::Value red; for ( const float c : { 1.0f, 0.0f, 0.0f, 1.0f } ) red.emplace_back( c );
	EXPECT_EQ( limen::property::set( entity, "color", red ), limen::stl::string( "" ) ); // a name only the overrides have
	EXPECT_NEAR( overrides.color.y, 0.0f, 0.0f );
	ext::json::Value page; for ( const uint32_t texels : { 512u, 512u } ) page.emplace_back( texels );
	EXPECT_EQ( limen::property::set( entity, "graph.baking.resolution", page ), limen::stl::string( "" ) );
	EXPECT_EQ( importer.page.x, 512u );
	EXPECT_TRUE( limen::property::find( entity, "graph.baking.resolution" ).binding->table == &limen::graph::importerTable() );

	limen::Object plain; // loads no model: its own overrides
	auto& own = plain.getComponent<pod::Drawable>().overrides;
	EXPECT_FALSE( limen::drawable::loadsModel( plain ) );
	EXPECT_EQ( limen::property::set( plain, "graph.renderer.cull mode", ext::json::Value( "front" ) ), limen::stl::string( "" ) );
	EXPECT_EQ( (int) own.cull, (int) limen::renderer::Cull::FRONT );
	EXPECT_TRUE( limen::property::find( plain, "graph.renderer.cull mode" ).binding->table == &pod::Drawable::Overrides::ofDefaults() );
})

namespace {
	// an import with its own store, which ofHolder finds; the store may be shared with another import
	struct GraphHolder {
		limen::graph::ImportContext import;
		std::shared_ptr<limen::Component> store;
		GraphHolder() { limen::graph::storeOf( import ); store = import.store; }
		limen::graph::Resources& resources() { return store->getComponent<limen::graph::Resources>(); }
		// an instance of its model on root, held in its store; node entities are left to the test
		limen::graph::Instance& on( limen::Object& root ) {
			auto& instance = root.getComponent<limen::graph::Instance>();
			instance.model = import.model;
			instance.hold.home = store.get();
			instance.hold.alive = resources().mutex;
			return instance;
		}
	};
}

namespace {
	void settle( limen::Object& o ) { o.getComponent<limen::ObjectBehavior::State>(); o.getComponent<pod::Transform<>>(); }

	// a holder's renderer scene, destroyed with it
	struct RendererScene {
		limen::Component& holder;
		RendererScene( limen::Component& h ) : holder( h ) { limen::graph::initialize( holder.getComponent<limen::graph::Drawn>() ); }
		~RendererScene() { limen::graph::destroy( holder ); }
	};
	// a renderer object with that many joints, on its own mesh
	limen::renderer::ObjectId skinnedObject( limen::Component& holder, uint32_t joints ) {
		auto& resources = holder.getComponent<limen::graph::Resources>();
		auto& drawn = holder.getComponent<limen::graph::Drawn>();
		resources.meshes["body"];
		return limen::renderer::addObject( drawn.scene, graphdetail::meshIdOf( drawn, resources, "body" ), joints );
	}
	// the joints as laid out
	limen::stl::vector<pod::Matrix4f> jointsOf( limen::Component& holder ) {
		const auto scene = holder.getComponent<limen::graph::Drawn>().scene;
		limen::renderer::updateScene( scene );
		return limen::renderer::sceneArrays( scene ).joints;
	}
}

TEST(GraphIdle_AGraphThatIsNeitherAnimatedNorStreamedSleeps, {
	limen::Object o;
	GraphHolder holder;
	holder.on( o );
	settle( o );
	limen::ObjectBehavior::tick( o );
	EXPECT_TRUE( o.sleeping( limen::scene::SLEEP_OBJECT ) );
})

// a skinned root sleeps: the scene animates it in limen::animator::tick
TEST(GraphIdle_AStreamedGraphKeepsTickingASkinnedOneNeedNot, {
	{
		limen::Object o;
		GraphHolder holder;
		o.getComponent<limen::graph::DrawDefaults>().skinned = true;
		holder.on( o );
		settle( o );
		limen::ObjectBehavior::tick( o );
		EXPECT_TRUE( o.sleeping( limen::scene::SLEEP_OBJECT ) );
	}
	{
		limen::Object o;
		GraphHolder holder;
		o.getComponent<limen::graph::Streaming>().enabled = true;
		holder.on( o );
		settle( o );
		limen::ObjectBehavior::tick( o );
		EXPECT_FALSE( o.sleeping( limen::scene::SLEEP_OBJECT ) );
	}
})

// posed skins and players beside the queue
namespace {
	struct Creature {
		GraphHolder holder;
		RendererScene scene{ *holder.store };
		pod::Skin* skin = NULL;
		Creature() {
			auto& model = limen::graph::ownModel( holder.import );
			model.nodes.resize( 3 );
			model.nodes[0].skin = 0;
			model.nodes[1].parent = 0; model.nodes[2].parent = 1;
			limen::graph::builderOf( holder.import, 2 ).position( { 0, 1, 0 } ).name( "zz_joint2" );
			model.skins.emplace_back( "skin" );
			skin = &holder.resources().skins["skin"];
			skin->joints = { 1, 2 };
			pod::Transform<> rest;
			skin->inverseBindMatrices = { limen::matrix::identity(), {} };
			rest.position = { 0, 1, 0 };
			skin->inverseBindMatrices[1] = limen::matrix::inverse( limen::transform::model( rest ) );
			limen::graph::describe( holder.import ); // builders to node descriptions, where the Animator places joints
			holder.on( root );
			root.getComponent<limen::graph::DrawDefaults>().skinned = true;
			limen::graph::setEntity( root, 0, &body ); body.getComponent<pod::Drawable>().object = ::skinnedObject( *holder.store, 2 );
		}
		limen::Object body; // the skinned node's entity; its drawable's object receives the joints
		// where a point goes through the joint
		pod::Vector3f through( size_t joint, const pod::Vector3f& point ) {
			const auto joints = ::jointsOf( *holder.store );
			return joint < joints.size() ? limen::matrix::multiply<float>( joints[joint], point, 1.0f ) : pod::Vector3f{ 1.0e9f, 1.0e9f, 1.0e9f };
		}
		// the instance root; its Animator plays clips
		limen::Object root;
		limen::Animator& animator() { return *limen::animator::build( root ); }
	};
}

TEST(GraphPose_ASkinThatIsNotPosedIsInItsBindPose, {
	Creature c;
	auto& animator = c.animator();
	limen::animator::pose( &animator, 2 ).orientation = { 0, 0, std::sqrt( 0.5f ), std::sqrt( 0.5f ) };
	limen::animator::update( c.root, 0.0f );
	auto point = c.through( 1, { 0, 2, 0 } );
	EXPECT_NEAR( point.x, 0.0f, 1.0e-4f ); EXPECT_NEAR( point.y, 2.0f, 1.0e-4f );
})

TEST(GraphPose_APosedSkinMakesItsJointsOnceAndAgainWhenToldItMoved, {
	Creature c;
	c.skin->posed = true;
	auto& animator = c.animator();
	limen::animator::pose( &animator, 2 ).orientation = { 0, 0, std::sqrt( 0.5f ), std::sqrt( 0.5f ) }; // a quarter turn about z
	limen::animator::update( c.root, 0.0f );
	auto point = c.through( 1, { 0, 2, 0 } );
	EXPECT_NEAR( point.x, -1.0f, 1.0e-4f ); EXPECT_NEAR( point.y, 1.0f, 1.0e-4f );
	EXPECT_TRUE( animator.skinned[0].sent != 0 );

	// sent: the joints are not recomputed for a node turned back
	limen::animator::pose( &animator, 2 ).orientation = { 0, 0, 0, 1 };
	limen::animator::update( c.root, 0.0f );
	point = c.through( 1, { 0, 2, 0 } );
	EXPECT_NEAR( point.x, -1.0f, 1.0e-4f );

	// until it is told
	animator.skinned[0].sent = 0;
	limen::animator::update( c.root, 0.0f );
	point = c.through( 1, { 0, 2, 0 } );
	EXPECT_NEAR( point.x, 0.0f, 1.0e-4f ); EXPECT_NEAR( point.y, 2.0f, 1.0e-4f );
})

// a posed skin's joints are given to each instance's object: a second instance of the model, its skin the same, is posed too
TEST(GraphPose_EachInstanceOfAPosedSkinIsGivenItsJoints, {
	Creature a, b;
	b.root.getComponent<limen::graph::Instance>().hold.home = a.holder.store.get(); // both in a's store: one skin
	b.root.getComponent<limen::graph::Instance>().hold.alive = a.holder.resources().mutex;
	a.skin->posed = true;
	for ( auto* c : { &a, &b } ) {
		auto& animator = c->animator();
		limen::animator::pose( &animator, 2 ).orientation = { 0, 0, std::sqrt( 0.5f ), std::sqrt( 0.5f ) }; // a quarter turn about z
		limen::animator::update( c->root, 0.0f );
		const auto point = c->through( 1, { 0, 2, 0 } );
		EXPECT_NEAR( point.x, -1.0f, 1.0e-4f ); EXPECT_NEAR( point.y, 1.0f, 1.0e-4f );
	}
})

TEST(GraphAnimation_GraphsThatPlayTheSameAnimationEachGoThroughItAtItsOwnTimeAndNotAsManyTimesAsFast, {
	Creature a, b;
	a.holder.resources().skins = b.holder.resources().skins;
	b.root.getComponent<limen::graph::Instance>().hold.home = a.holder.store.get(); // both in a's store
	b.root.getComponent<limen::graph::Instance>().hold.alive = a.holder.resources().mutex;
	auto& animation = a.holder.resources().animations["clip"];
	animation.name = "clip"; animation.end = 1.0f;
	auto& sampler = animation.samplers.emplace_back();
	sampler.interpolator = "LINEAR"; sampler.inputs = { 0.0f, 1.0f };
	sampler.outputs = { pod::Vector4f{ 0, 0, 0, 1 }, pod::Vector4f{ 0, 0, std::sqrt( 0.5f ), std::sqrt( 0.5f ) } };
	auto& channel = animation.channels.emplace_back();
	channel.path = "rotation"; channel.node = 2; channel.sampler = 0;
	for ( auto* creature : { &a, &b } ) { limen::graph::ownModel( creature->root ).animations.emplace_back( "clip" ); creature->animator().sequence.emplace( "clip" ); }
	for ( int i = 0; i < 15; ++i ) { limen::animator::update( a.root, 1.0f / 60.0f ); limen::animator::update( b.root, 1.0f / 60.0f ); }
	EXPECT_NEAR( limen::animator::of( a.root )->time, 0.25f, 1.0e-4f );
	EXPECT_NEAR( limen::animator::of( b.root )->time, 0.25f, 1.0e-4f );
})

// a clip that moves what plays it (pod::Animation::motion): where it has gone at a time; an NPC that plays it once taken along as it faces
TEST(GraphPlayers_AClipThatMovesWhatPlaysItTakesItsNpcAlong, {
	Creature c;
	auto& animation = c.holder.resources().animations["walk"];
	animation.name = "walk"; animation.start = 0.0f; animation.end = 2.0f;
	animation.motion = { { 0, 0, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 4, 0 } }; // a metre along its +z in its first second, three in its next
	auto& model = limen::graph::ownModel( c.root );
	model.animations.emplace_back( "walk" );
	pod::Vector4f at = {};
	EXPECT_TRUE( limen::animator::motionOf( c.root, "walk", 0.5f, at ) ); EXPECT_NEAR( at.z, 0.5f, 1.0e-5f );
	EXPECT_TRUE( limen::animator::motionOf( c.root, "walk", 1.5f, at ) ); EXPECT_NEAR( at.z, 2.5f, 1.0e-5f );
	EXPECT_TRUE( limen::animator::motionOf( c.root, "walk", 9.0f, at ) ); EXPECT_NEAR( at.z, 4.0f, 1.0e-5f );
	EXPECT_FALSE( limen::animator::motionOf( c.root, "zz_none", 0.5f, at ) );
	// its NPC (the skinned node's entity) turned a quarter about up: the clip's +z is its +x
	c.animator();
	auto& m = c.body.getComponent<limen::NpcBehavior::State>();
	m.move.motor = "none";
	auto& transform = c.body.getComponent<pod::Transform<>>();
	transform.orientation = limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, 1.5707963f );
	const double was = limen::time::simulation::current;
	limen::time::simulation::current = 500.0;
	EXPECT_TRUE( limen::npc::play( c.body, "walk" ) );
	limen::time::simulation::current = 501.0; limen::NpcBehavior::locomote( c.body, 1.0f );
	EXPECT_NEAR( transform.position.x, 1.0f, 1.0e-4f ); EXPECT_NEAR( transform.position.z, 0.0f, 1.0e-4f );
	limen::time::simulation::current = 503.0; limen::NpcBehavior::locomote( c.body, 2.0f );
	EXPECT_NEAR( transform.position.x, 4.0f, 1.0e-4f );
	EXPECT_TRUE( m.run.carried.clip.empty() ); // (done)
	limen::time::simulation::current = was;
})

// an NPC's head look (its look's node) turns that node toward what it looks at, over its aim, and back once the look is over
TEST(GraphPlayers_AnNpcsHeadTurnsToWhatItLooksAt, {
	Creature c;
	c.skin->posed = true;
	auto& animator = c.animator();
	auto& m = c.body.getComponent<limen::NpcBehavior::State>();
	m.move.motor = "none"; m.sight.cones.clear(); m.look.node = "zz_joint2"; m.look.speed = 10000.0f;
	limen::Object target;
	target.setUid();
	target.getComponent<pod::Transform<>>().position = { 10, 0, 0 };
	const double was = limen::time::simulation::current;
	limen::time::simulation::current = 600.0;
	limen::npc::look( c.body, target.uid(), 2.0f );
	limen::time::simulation::current = 600.1; limen::NpcBehavior::tick( c.body );
	limen::time::simulation::current = 600.2; limen::NpcBehavior::tick( c.body ); // (a step's time)
	EXPECT_TRUE( animator.turns.count( 2 ) == 1 );
	if ( animator.turns.count( 2 ) ) EXPECT_GT( std::fabs( animator.turns[2].y ), 0.1f ); // (turned about its up, toward +x)
	limen::time::simulation::current = 603.0; limen::NpcBehavior::tick( c.body );
	limen::time::simulation::current = 603.1; limen::NpcBehavior::tick( c.body );
	if ( animator.turns.count( 2 ) ) EXPECT_NEAR( animator.turns[2].w, 1.0f, 1.0e-4f ); // (back: the look is over)
	limen::time::simulation::current = was;
})

// a gesture: a clip laid over what plays, once at its own time, faded in and out, then gone
TEST(GraphPlayers_AGestureIsLaidOverWhatPlaysOnceAndGoes, {
	Creature c;
	c.skin->posed = true;
	auto& animation = c.holder.resources().animations["wave"];
	animation.name = "wave"; animation.start = 0.0f; animation.end = 1.0f;
	auto& sampler = animation.samplers.emplace_back();
	sampler.interpolator = "LINEAR";
	sampler.inputs = { 0.0f, 1.0f };
	sampler.outputs = { pod::Vector4f{ 0, 0, std::sqrt( 0.5f ), std::sqrt( 0.5f ) }, pod::Vector4f{ 0, 0, std::sqrt( 0.5f ), std::sqrt( 0.5f ) } }; // a quarter turn about z throughout
	auto& channel = animation.channels.emplace_back();
	channel.path = "rotation"; channel.node = 2; channel.sampler = 0;
	limen::graph::ownModel( c.root ).animations.emplace_back( "wave" );
	auto& animator = c.animator();
	EXPECT_FALSE( limen::animator::overlay( c.root, "zz_none" ) );
	EXPECT_TRUE( limen::animator::overlay( c.root, "wave" ) );
	const auto turned = [&]() { return limen::animator::pose( &animator, 2 ).orientation.z; };
	limen::animator::update( c.root, 0.5f );
	EXPECT_NEAR( turned(), std::sqrt( 0.5f ), 2.0e-2f ); // (half way: all of it)
	EXPECT_EQ( animator.overlays.size(), (size_t) 1 );
	limen::animator::update( c.root, 0.6f );
	EXPECT_TRUE( animator.overlays.empty() ); // (done)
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
	auto& model = limen::graph::ownModel( c.root );
	model.animations.emplace_back( "clip" );
	auto& player = model.players.emplace_back();
	player.name = "clip"; player.skin = 0; player.loop = true;
	auto& animator = c.animator();
	const auto turned = [&]() { return limen::animator::pose( &animator, 2 ).orientation.z; };

	// half way: an eighth of a turn, and the joints follow it
	limen::animator::update( c.root, 0.5f );
	EXPECT_NEAR( turned(), std::sin( 0.125f * 3.14159265f ), 1.0e-3f ); // a turn of 45 degrees: sin of half of it
	auto point = c.through( 1, { 0, 2, 0 } );
	EXPECT_NEAR( point.x, -std::sqrt( 0.5f ), 1.0e-3f ); EXPECT_NEAR( point.y, 1.0f + std::sqrt( 0.5f ), 1.0e-3f );

	// 1.25 s in: looped, a quarter of the way along
	limen::animator::update( c.root, 0.75f );
	EXPECT_NEAR( turned(), std::sin( 0.0625f * 3.14159265f ), 1.0e-3f );

	// one that does not loop stays at its end
	animator.players[0].loop = false;
	limen::animator::update( c.root, 5.0f );
	EXPECT_NEAR( turned(), std::sqrt( 0.5f ), 1.0e-3f );

	// another clip on the skin in its place, once from its start: a death, back the other way and held there
	auto& back = c.holder.resources().animations["back"];
	back.name = "back"; back.end = 1.0f;
	back.samplers.emplace_back( animation.samplers[0] );
	std::swap( back.samplers[0].outputs[0], back.samplers[0].outputs[1] );
	back.channels.emplace_back( animation.channels[0] );
	model.animations.emplace_back( "back" );
	EXPECT_FALSE( limen::animator::playOn( c.root, 0, "none" ) );
	EXPECT_TRUE( limen::animator::playOn( c.root, 0, "back" ) );
	EXPECT_EQ( animator.players.size(), (size_t) 1 );
	limen::animator::update( c.root, 0.5f );
	EXPECT_NEAR( turned(), std::sin( 0.125f * 3.14159265f ), 1.0e-3f );
	limen::animator::update( c.root, 5.0f );
	EXPECT_NEAR( turned(), 0.0f, 1.0e-3f );
	// at its end at once: a record's death
	limen::animator::playOn( c.root, 0, "clip", false, std::numeric_limits<float>::max() );
	limen::animator::update( c.root, 0.0f );
	EXPECT_NEAR( turned(), std::sqrt( 0.5f ), 1.0e-3f );
	// once, then back to what it loops (an NPC's swing, then its stance)
	EXPECT_TRUE( limen::animator::playOn( c.root, 0, "back", false, 0.0f, "clip" ) );
	limen::animator::update( c.root, 1.25f );
	EXPECT_EQ( animator.players.size(), (size_t) 1 );
	if ( !animator.players.empty() ) { EXPECT_TRUE( animator.players[0].loop ); EXPECT_EQ( animator.players[0].name, limen::stl::string( "clip" ) ); }
	limen::animator::update( c.root, 0.5f );
	EXPECT_NEAR( turned(), std::sin( 0.125f * 3.14159265f ), 1.0e-3f );
	// a loop told while a one-off plays waits for it (an NPC's walk after its swing); none playing once: nothing to follow
	EXPECT_FALSE( limen::animator::followOn( c.root, 0, "back" ) );
	EXPECT_TRUE( limen::animator::playOn( c.root, 0, "back", false, 0.0f, "clip" ) );
	EXPECT_TRUE( limen::animator::followOn( c.root, 0, "back" ) );
	limen::animator::update( c.root, 0.5f );
	if ( !animator.players.empty() ) { EXPECT_FALSE( animator.players[0].loop ); EXPECT_EQ( animator.players[0].name, limen::stl::string( "back" ) ); }
	limen::animator::update( c.root, 0.75f );
	if ( !animator.players.empty() ) { EXPECT_TRUE( animator.players[0].loop ); EXPECT_EQ( animator.players[0].name, limen::stl::string( "back" ) ); }
})

TEST(GraphPose_AJointOfADeepChainIsWhereItsParentsPutIt, {
	GraphHolder holder;
	RendererScene scene( *holder.store );
	auto& import = holder.import;
	const int32_t count = 41;
	auto& model = limen::graph::ownModel( import );
	model.nodes.resize( count );
	for ( int32_t i = 0; i < count; ++i ) {
		model.nodes[i].parent = i - 1;
		if ( i > 0 ) limen::graph::builderOf( import, i ).position( { 0, 0.1f, 0.01f * i } );
	}
	model.nodes[0].skin = 0;
	model.skins.emplace_back( "skin" );
	auto& skin = holder.resources().skins["skin"];
	for ( int32_t i = 1; i < count; ++i ) {
		skin.joints.emplace_back( i );
		skin.inverseBindMatrices.emplace_back( limen::matrix::inverse( limen::graph::placeOf( import, i ) ) );
	}
	limen::graph::builderOf( import, 0 ).position( { 1, 2, 3 } );
	for ( int32_t i = 1; i < count; ++i ) limen::graph::builderOf( import, i ).orientation( limen::quaternion::axisAngle( pod::Vector3f{ std::sin( (float) i ), std::cos( (float) i ), 0.5f }, 0.04f * i ) );
	limen::graph::describe( import ); // builders to node descriptions, where the Animator places joints
	limen::Object body, root;
	holder.on( root );
	root.getComponent<limen::graph::DrawDefaults>().skinned = true;
	limen::graph::setEntity( root, 0, &body ); body.getComponent<pod::Drawable>().object = ::skinnedObject( *holder.store, count - 1 );
	limen::animator::build( root )->sequence.emplace( "none" ); // a playing clip poses it
	holder.resources().animations["none"].end = 1.0f;
	limen::animator::update( root, 0.0f );
	const pod::Matrix4f inverseModel = limen::matrix::inverse( limen::graph::placeOf( model, 0 ) );
	const auto joints = ::jointsOf( *holder.store );
	EXPECT_EQ( joints.size(), size_t( count - 1 ) );
	if ( joints.size() != size_t( count - 1 ) ) return;
	float worst = 0.0f;
	for ( int32_t i = 1; i < count; ++i ) {
		const pod::Matrix4f expected = inverseModel * limen::graph::placeOf( model, i ) * skin.inverseBindMatrices[i - 1];
		const pod::Vector3f point = { 0.3f, -0.2f, 0.7f };
		const auto a = limen::matrix::multiply<float>( joints[i - 1], point, 1.0f ), b = limen::matrix::multiply<float>( expected, point, 1.0f );
		worst = std::max( worst, limen::vector::norm( a - b ) );
	}
	EXPECT_LT( worst, 1.0e-3f );
})

TEST(GraphCache_AMaterialOfACacheFromBeforeTheTransmissionIsReadAsFarAsItWentAndTheRestAreTheDefaults, {
	// 80 bytes a material, caches from before transmission, ior and thickness
	constexpr size_t legacy = 80;
	pod::Material a, b;
	a.colorBase = { 0.5f, 0.25f, 0.125f, 1.0f }; a.factorMetallic = 0.3f; a.factorRoughness = 0.6f; a.indexAlbedo = 7; a.modeAlpha = 2; a.factorAlphaCutoff = 0.4f;
	b.colorEmissive = { 4.0f, 3.0f, 2.0f, 0.0f }; b.indexMetallicRoughness = 11; b.modeCull = 0; b.modeAlpha = 3;
	limen::stl::vector<uint8_t> bytes( 2 * legacy );
	std::memcpy( bytes.data(), &a, legacy );
	std::memcpy( bytes.data() + legacy, &b, legacy );
	auto materials = limen::graph::unpackMaterials( bytes.data(), bytes.size(), 2 );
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
	limen::stl::vector<uint8_t> whole( sizeof(pod::Material) );
	std::memcpy( whole.data(), &a, sizeof(pod::Material) );
	materials = limen::graph::unpackMaterials( whole.data(), whole.size(), 1 );
	EXPECT_TRUE( materials.size() == 1 && materials[0].indexTransmission == 5 );
	if ( materials.size() == 1 ) EXPECT_NEAR( materials[0].factorIor, 1.33f, 1.0e-6f );
	EXPECT_TRUE( limen::graph::unpackMaterials( bytes.data(), legacy - 1, 1 ).empty() );
	EXPECT_TRUE( limen::graph::unpackMaterials( bytes.data(), 0, 0 ).empty() );
	// 112 bytes a material, caches from before masks: no masks, no mask texture
	constexpr size_t masked = 112;
	static_assert( offsetof( pod::Material, indexMask ) == masked, "a material's masks are after what a cache before them has" );
	a.indexMask = 4; a.maskTint = pod::Material::Mask::G;
	materials = limen::graph::unpackMaterials( whole.data(), masked, 1 );
	EXPECT_TRUE( materials.size() == 1 && materials[0].indexTransmission == 5 && materials[0].indexMask == -1 && materials[0].maskTint == pod::Material::Mask::NONE && materials[0].maskGlow == pod::Material::Mask::NONE );
	// 128 bytes, caches from before blend: none
	constexpr size_t blended = 128;
	static_assert( offsetof( pod::Material, indexBlendAlbedo ) == blended, "a material's blend is after what a cache before it has" );
	a.indexBlendAlbedo = 9;
	std::memcpy( whole.data(), &a, sizeof(pod::Material) );
	materials = limen::graph::unpackMaterials( whole.data(), blended, 1 );
	EXPECT_TRUE( materials.size() == 1 && materials[0].indexMask == 4 && materials[0].maskTint == pod::Material::Mask::G && materials[0].indexBlendAlbedo == -1 && materials[0].maskBlend == pod::Material::Mask::NONE );
	// 144 bytes, caches from before detail: none, at its defaults
	constexpr size_t detailed = 144;
	static_assert( offsetof( pod::Material, indexDetail ) == detailed, "a material's detail is after what a cache before it has" );
	a.indexDetail = 6; a.factorDetailScale = 2.0f; a.factorDetail = 0.5f;
	std::memcpy( whole.data(), &a, sizeof(pod::Material) );
	materials = limen::graph::unpackMaterials( whole.data(), detailed, 1 );
	EXPECT_TRUE( materials.size() == 1 && materials[0].indexBlendAlbedo == 9 && materials[0].indexDetail == -1 && materials[0].modeDetail == pod::Material::DetailMode::MOD2X );
	if ( materials.size() == 1 ) EXPECT_NEAR( materials[0].factorDetailScale, 4.0f, 1.0e-6f );
	materials = limen::graph::unpackMaterials( whole.data(), whole.size(), 1 );
	EXPECT_TRUE( materials.size() == 1 && materials[0].indexDetail == 6 );
	if ( materials.size() == 1 ) EXPECT_NEAR( materials[0].factorDetail, 0.5f, 1.0e-6f );
	// 176 bytes, caches from before a material's own light: none
	constexpr size_t lit = 176;
	static_assert( offsetof( pod::Material, colorLight ) == lit, "a material's light is after what a cache before it has" );
	a.colorLight = { 3, 4, 5, 0 };
	std::memcpy( whole.data(), &a, sizeof(pod::Material) );
	materials = limen::graph::unpackMaterials( whole.data(), lit, 1 );
	EXPECT_TRUE( materials.size() == 1 && materials[0].indexDetail == 6 && materials[0].colorLight[0] == 0.0f && materials[0].colorLight[2] == 0.0f );
	materials = limen::graph::unpackMaterials( whole.data(), whole.size(), 1 );
	if ( materials.size() == 1 ) EXPECT_NEAR( materials[0].colorLight[1], 4.0f, 1.0e-6f );
})

// a keyed model's parts are read back from its export under the names its source has, once keyed, and an image's wrap with them, as JSON and bytes;
// a part its source left without the key (a game's material path, shared by what uses it) is read as it is, under any reader's key
#if !LIMEN_ENV_DREAMCAST
TEST_WHEN(GraphExport_AKeyedModelsPartsAreReadBackUnderTheirOwnNames, limen::unit_test::writable(), {
	const limen::stl::string base = "user://cache/tests/graph-keyed"; // overwritten each run
	limen::io::mkdir( base );
	GraphHolder written;
	auto& model = limen::graph::ownModel( written.import );
	model.uri = base + "/model.gltf";
	model.key = "Man";
	::plainly( written.import );
	limen::stl::vector<uint8_t> pixels( 4 * 4 * 4, 200 );
	model.images = { "Man:skin", "Man:tiles", "models/shared/coat" };
	for ( const auto& key : model.images ) limen::image::load( written.resources().images[key].data, pixels, { 4, 4 }, 8, 4 );
	written.resources().images["Man:tiles"].desc.address = limen::renderer::TextureAddress::CLAMP_TO_EDGE;
	written.resources().images["Man:tiles"].filter = (uint8_t) limen::renderer::TextureFilter::NEAREST; // a sampler's
	model.textures = { "Man:skin", "models/shared/coat" };
	written.resources().textures["Man:skin"].index = 0;
	written.resources().textures["models/shared/coat"].index = 2;
	model.materials = { "Man:body", "models/shared/coat" };
	written.resources().materials["Man:body"];
	written.resources().materials["models/shared/coat"].indexAlbedo = 1;
	for ( const bool packed : { false, true } ) {
		written.import.exporter.pack = packed;
		const auto path = ::saved( written.import );
		GraphHolder read;
		read.import.layers = { ::graphLayer( R"({ "key": "Man", "storage": { "own": true } })" ) }; // kept in the holder's store, not handed to the scene's
		limen::graph::load( read.import, path );
		EXPECT_TRUE( read.import.model->images == model.images );
		EXPECT_TRUE( read.import.model->textures == model.textures );
		EXPECT_TRUE( read.import.model->materials == model.materials );
		const auto& images = read.resources().images.map;
		EXPECT_TRUE( images.count( "Man:tiles" ) && images.at( "Man:tiles" ).desc.address == limen::renderer::TextureAddress::CLAMP_TO_EDGE );
		EXPECT_TRUE( images.count( "Man:skin" ) && images.at( "Man:skin" ).desc.address == limen::renderer::TextureAddress::REPEAT );
		EXPECT_TRUE( images.count( "Man:tiles" ) && images.at( "Man:tiles" ).filter == (uint8_t) limen::renderer::TextureFilter::NEAREST );
		EXPECT_TRUE( images.count( "Man:skin" ) && images.at( "Man:skin" ).filter == 0xFF );
		// another reader's key: its own parts under it, the shared one as it is
		GraphHolder other;
		other.import.layers = { ::graphLayer( R"({ "key": "Woman", "storage": { "own": true } })" ) };
		limen::graph::load( other.import, path );
		EXPECT_TRUE( other.import.model->materials == ( limen::stl::vector<limen::stl::string>{ "Woman:body", "models/shared/coat" } ) );
		EXPECT_TRUE( other.import.model->textures == ( limen::stl::vector<limen::stl::string>{ "Woman:skin", "models/shared/coat" } ) );
		EXPECT_TRUE( other.import.model->images == ( limen::stl::vector<limen::stl::string>{ "Woman:skin", "Woman:tiles", "models/shared/coat" } ) );
	}
})

// an export keeps its import description, not its loader's, and read back with the loader's its importer and draw defaults are the same
TEST_WHEN(GraphTables_AnExportKeepsItsImportDescriptionAndIsReadBackTheSame, limen::unit_test::writable(), {
	const limen::stl::string base = "user://cache/tests/graph-settings";
	limen::io::mkdir( base );
	const auto given = ::graphLayer( R"({ "key": "Model", "storage": { "own": true }, "renderer": { "skinned": true, "cull mode": "front" }, "animations": { "animation": "walk", "speed": 2 },
		"shaders": { "depth": { "fragment": "/old/depth.spv" } }, "stream": { "enabled": false } })" ); // the loading entity's
	GraphHolder written;
	limen::graph::ownModel( written.import ).uri = base + "/model.gltf";
	written.import.layers = { given };
	// the import description, under the loader's
	limen::graph::ownModel( written.import ).imported = ::graphLayer( R"({ "ik": [ { "name": "arm", "joints": [ "shoulder", "elbow" ] } ], "renderer": { "cull mode": "none" }, "lights": { "lightmap": false }, "baking": { "enabled": false } })" );
	limen::description::load( limen::graph::layersOf( written.import ), limen::graph::importerTable(), &written.import.importer );
	limen::graph::ownModel( written.import ).key = written.import.importer.key;
	::plainly( written.import );
	const auto path = ::saved( written.import );

	ext::json::Value exported;
	ext::json::read( path, exported );
	auto& imported = exported["imported"]["metadata"]["graph"];
	EXPECT_TRUE( ext::json::isArray( imported["ik"] ) && imported["ik"].size() == 1 );
	EXPECT_EQ( imported["renderer"]["cull mode"].as<limen::stl::string>( "" ), limen::stl::string( "none" ) );
	EXPECT_FALSE( imported["lights"]["lightmap"].as<bool>( true ) );
	EXPECT_FALSE( imported["renderer"].contains( "skinned" ) ); // the loader's
	EXPECT_FALSE( imported.contains( "animations" ) );

	GraphHolder read;
	read.import.layers = { given };
	limen::graph::load( read.import, path );
	// each table as the instance reads it off its layers
	const auto same = [&]( const limen::property::Table& table, const void* written, const void* read ) {
		for ( const auto& property : table.properties ) {
			const bool same = property.codec->equal( property.in( written ), property.in( read ) );
			if ( !same ) LIMEN_MSG_ERROR( "{}: {} written, {} read", property.name, ext::json::encode( limen::property::get( table, written, property.name ) ), ext::json::encode( limen::property::get( table, read, property.name ) ) );
			EXPECT_TRUE( same );
		}
	};
	same( limen::graph::importerTable(), &written.import.importer, &read.import.importer );
	limen::graph::DrawDefaults was, is;
	limen::description::load( limen::graph::layersOf( written.import ), limen::graph::DrawDefaults::properties(), &was );
	limen::description::load( limen::graph::layersOf( read.import ), limen::graph::DrawDefaults::properties(), &is );
	same( limen::graph::DrawDefaults::properties(), &was, &is );
	EXPECT_EQ( is.shaders.depth, limen::stl::string( "/old/depth.spv" ) );
	EXPECT_TRUE( is.cull == limen::renderer::Cull::FRONT ); // the loader's, over the import's
	EXPECT_EQ( read.import.model->key, limen::stl::string( "Model" ) );
	EXPECT_TRUE( read.import.importer.lightmap == limen::property::Toggle::OFF ); // the import's, from the export
})
#endif
// a node's delta by ID, `nodes.<id>` or n<index>, applies over the import: keys by property, its transform, or ignore skips it
TEST(GraphDeltas_ANodeIsBuiltWithItsDeltaByItsId, {
	GraphHolder held;
	auto& import = held.import;
	limen::graph::ownModel( import ).uri = "deltas";
	for ( const char* name : { "crate", "crate", "wall", "gone" } ) limen::graph::builderOf( import, limen::graph::ownModel( import ).nodes.emplace_back() ).name( name );
	limen::graph::builderOf( import, import.model->nodes[0] ).set( "physics.type", limen::stl::string( "obb" ) ).set( "physics.mass", 10.0f ); // the importer's
	limen::graph::describe( import );
	// the instance root, whose description holds the deltas
	limen::Object parent;
	held.on( parent );
	::describedAs( parent, { ::graphLayer( R"({ "nodes": { "n0": { "metadata": { "physics": { "mass": 5 } }, "transform": { "position": [ 1, 2, 3 ] } }, "n3": { "ignore": true } } })" ) } );
	for ( int32_t i = 0; i < (int32_t) import.model->nodes.size(); ++i ) limen::graph::makeSubtree( parent, i, parent );
	const auto entity = [&]( int32_t i ) { return limen::graph::entityOf( parent, i ); };
	const auto valueOf = [&]( int32_t i, const char* name ) -> ext::json::Value { return entity( i ) ? limen::description::jsonOf( *entity( i ), name ) : ext::json::Value(); };
	EXPECT_TRUE( entity( 0 ) && entity( 1 ) && entity( 2 ) );
	EXPECT_TRUE( entity( 3 ) == NULL ); // ignored
	if ( entity( 0 ) && entity( 1 ) && entity( 2 ) ) {
		EXPECT_EQ( valueOf( 0, "physics.type" ).as<limen::stl::string>( "" ), limen::stl::string( "obb" ) );
		EXPECT_NEAR( valueOf( 0, "physics.mass" ).as<float>( 0 ), 5.0f, 1.0e-6f ); // the delta's, over the importer's
		EXPECT_NEAR( entity( 0 )->getComponent<pod::Transform<>>().position.y, 2.0f, 1.0e-6f );
		EXPECT_TRUE( ext::json::isNull( valueOf( 1, "physics.mass" ) ) ); // unset
	}
	for ( auto* child : limen::Entity::container_t( parent.getChildren() ) ) { parent.removeChild( *child ); delete (limen::Object*) child; }
})

TEST(GraphDeltas_AMaterialDeltaAppliesOverTheMaterial, {
	limen::graph::Resources resources;
	resources.textures["tex"].index = 3;
	pod::Material material;
	material.factorRoughness = 0.5f;
	material.colorBase = { 1, 1, 1, 1 };
	// read as a description's graph.materials.0
	const auto delta = []( const char* text ) {
		ext::json::Value graph;
		ext::json::decode( graph["materials"]["0"], limen::stl::string( text ) );
		const auto layer = ::graphLayer( graph );
		limen::graph::Importer importer;
		limen::description::load( { layer.get() }, limen::graph::importerTable(), &importer );
		return importer.parts.materials["0"];
	};
	limen::graph::applyMaterial( material, delta( R"({ "emissive": [ 2, 3, 4, 1 ], "fMetallic": 0.25, "modeAlpha": "blend", "iAlbedo": "tex", "iNormal": 5, "unknown": 1 })" ), resources );
	EXPECT_NEAR( material.colorEmissive.y, 3.0f, 1.0e-6f );
	EXPECT_NEAR( material.factorMetallic, 0.25f, 1.0e-6f );
	EXPECT_NEAR( material.factorRoughness, 0.5f, 1.0e-6f ); // unset: unchanged
	EXPECT_NEAR( material.colorBase.x, 1.0f, 1.0e-6f );
	EXPECT_TRUE( material.modeAlpha == pod::Material::AlphaMode::BLEND );
	EXPECT_TRUE( material.indexAlbedo == 3 && material.indexNormal == 5 );
	limen::graph::applyMaterial( material, delta( R"({ "modeAlpha": 2 })" ), resources );
	EXPECT_TRUE( material.modeAlpha == pod::Material::AlphaMode::MASK );
	limen::graph::applyMaterial( material, limen::graph::Importer::Material{}, resources ); // empty: unchanged
	EXPECT_TRUE( material.modeAlpha == pod::Material::AlphaMode::MASK );
	// mask and transmission textures by key like the others; mask channels by name or number
	limen::graph::applyMaterial( material, delta( R"({ "iMask": "tex", "iTransmission": "tex", "iBlendAlbedo": "tex", "mTint": "mask.g", "mReflection": "albedo.a", "mGlow": 4, "mBlend": "mask.b" })" ), resources );
	EXPECT_TRUE( material.indexMask == 3 && material.indexTransmission == 3 && material.indexBlendAlbedo == 3 && material.maskBlend == pod::Material::Mask::B );
	EXPECT_TRUE( material.maskTint == pod::Material::Mask::G && material.maskReflection == pod::Material::Mask::ALBEDO_A && material.maskGlow == pod::Material::Mask::A );
	limen::graph::applyMaterial( material, delta( R"({ "mTint": "elsewhere" })" ), resources );
	EXPECT_TRUE( material.maskTint == pod::Material::Mask::G ); // unknown name: unchanged
	EXPECT_TRUE( limen::graph::maskFrom( limen::graph::maskName( pod::Material::Mask::NORMAL_A ) ) == pod::Material::Mask::NORMAL_A );
})

// deltas by ID, nodes and materials, stay with the loader, not the export, and apply again on read; the importer's node extras are exported
#if !LIMEN_ENV_DREAMCAST
TEST_WHEN(GraphDeltas_AnExportLeavesDeltasByIDToItsLoaderAndIsReadBackTheSame, limen::unit_test::writable(), {
	const limen::stl::string base = "user://cache/tests/graph-deltas";
	limen::io::mkdir( base );
	ext::json::Value given; // the loading entity's
	ext::json::decode( given, limen::stl::string( R"({ "storage": { "own": true }, "nodes": { "n1": { "metadata": { "physics": { "type": "sphere", "radius": 0.5 } }, "transform": { "position": [ 0, 1, 0 ] } } },
		"materials": { "0": { "emissive": [ 1, 2, 3, 1 ] } } })" ) );
	GraphHolder written;
	limen::graph::ownModel( written.import ).uri = base + "/model.gltf";
	written.import.layers = { ::graphLayer( given ) };
	for ( const char* name : { "box", "ball" } ) limen::graph::builderOf( written.import, limen::graph::ownModel( written.import ).nodes.emplace_back() ).name( name );
	limen::graph::builderOf( written.import, written.import.model->nodes[0] ).set( "physics.type", limen::stl::string( "obb" ) ); // the importer's extras
	limen::graph::describe( written.import );
	limen::description::load( limen::graph::layersOf( written.import ), limen::graph::importerTable(), &written.import.importer );
	::plainly( written.import );
	const auto path = ::saved( written.import );

	ext::json::Value exported;
	ext::json::read( path, exported );
	EXPECT_FALSE( exported.contains( "imported" ) ); // no import description
	EXPECT_FALSE( exported["nodes"][1]["description"]["transform"]["position"][1].as<float>( 0 ) == 1.0f ); // the importer's position, not the delta's

	GraphHolder read;
	read.import.layers = { ::graphLayer( given ) };
	limen::graph::load( read.import, path );
	EXPECT_EQ( read.import.model->nodes.size(), size_t(2) );
	if ( read.import.model->nodes.size() != 2 ) return;
	EXPECT_EQ( ::keysOf( read.import.model->nodes[0] )["physics"]["type"].as<limen::stl::string>( "" ), limen::stl::string( "obb" ) );
	// the instance root carries the loader's description, which its nodes are built with
	limen::Object root;
	read.on( root );
	::describedAs( root, read.import.layers );
	const auto ball = limen::graph::deltasOf( root, 1 );
	EXPECT_TRUE( ball.size() == 1 && ( ball[0]->transformSet & limen::description::Description::POSITION ) && ball[0]->transform.position.y == 1.0f );
	const auto* material = limen::graph::materialDeltaOf( read.import, 0 );
	EXPECT_TRUE( material && material->emissive.y == 2.0f );
	EXPECT_TRUE( limen::graph::deltasOf( root, 0 ).empty() );
})
#endif

// the importer is read from the description once per import: unwrap true, false or "meshes", older "tagged" or unset the same; optimize true, an object,
// or not; a two-number baking resolution is the page; a Source model's sequences all, one or a list
TEST(GraphImport_TheImporterIsReadFromItsDescriptionInItsOlderFormsToo, {
	const auto of = []( const char* text ) { const auto layer = ::graphLayer( text ); limen::graph::Importer importer; limen::description::load( { layer.get() }, limen::graph::importerTable(), &importer ); return importer; };
	using Importer = limen::graph::Importer;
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
	EXPECT_EQ( read.unwrapper, limen::stl::string( "xatlas" ) );
	EXPECT_EQ( read.unwrapping.padding, 2u );
	EXPECT_NEAR( read.unwrapping.angle, 30.0f, 1.0e-6f );
	EXPECT_EQ( read.xatlas.maxIterations, 4u );
	EXPECT_FALSE( read.xatlas.bilinear );
	EXPECT_TRUE( read.xatlas.rotateCharts ); // unset: xatlas's default
	EXPECT_TRUE( !read.sanitizer.windingOrder && read.sanitizer.normals && !read.sanitizer.tangents );
	EXPECT_TRUE( !read.grid.clip && read.grid.cleanup );
	EXPECT_NEAR( read.grid.epsilon, 0.001f, 1.0e-9f );
	EXPECT_TRUE( read.print.meshes && !read.print.images );
	EXPECT_FALSE( read.parented );
})

// the exporter is read from the description's exporter block, compression true or false meaning auto or none; a scene's is the same table, its
// non-default values written over a graph's
TEST(GraphExport_TheExporterIsReadFromItsDescriptionAndAScenesIsTheSameTable, {
	const auto exporterOf = []( const char* text ) { const auto layer = ::graphLayer( text ); limen::graph::Exporter exporter; limen::description::load( { layer.get() }, limen::graph::exporterTable(), &exporter ); return exporter; };
	const auto exporter = exporterOf( R"({ "exporter": { "enabled": true, "path": "out/model", "pack": true, "everything": false, "shared": "tex://shared",
		"compression": false, "strips": false, "target": "pc" } })" );
	EXPECT_TRUE( exporter.enabled && exporter.pack && !exporter.strips );
	EXPECT_EQ( exporter.path, limen::stl::string( "out/model" ) );
	EXPECT_FALSE( exporter.everything );
	EXPECT_EQ( exporter.shared, limen::stl::string( "tex://shared" ) );
	EXPECT_EQ( exporter.compression, limen::stl::string( "none" ) );
	EXPECT_EQ( exporter.target, limen::stl::string( "pc" ) );
	EXPECT_EQ( exporterOf( R"({ "exporter": { "compression": true } })" ).compression, limen::stl::string( "auto" ) );
	const auto none = exporterOf( R"({})" );
	EXPECT_TRUE( !none.enabled && !none.pack && none.strips && none.everything && none.shared == "data://" && none.target == "both" );
	// a scene's settings, saved as a delta over a graph's
	limen::graph::Exporter scene;
	EXPECT_EQ( limen::property::set( limen::graph::Exporter::properties(), &scene, "exporter.everything", ext::json::Value( false ) ), limen::stl::string( "" ) );
	EXPECT_FALSE( limen::property::set( limen::graph::Exporter::properties(), &scene, "exporter.target", ext::json::Value( "nowhere" ) ).empty() );
	ext::json::Value out;
	limen::property::save( limen::graph::Exporter::properties(), &scene, out );
	EXPECT_TRUE( out["exporter"].size() == 1 && out["exporter"]["everything"].is<bool>() && !out["exporter"]["everything"].as<bool>() );
})

// module keys an importer sets, surface sounds, regions, chunks, nav, houses, GI cache, model mass, survive export and read back in their modules;
// the exporter's settings are not exported
#if !LIMEN_ENV_DREAMCAST
TEST_WHEN(GraphExport_ItsImportDescriptionIsInItsExportAndIsReadBackTheSame, limen::unit_test::writable(), {
	const limen::stl::string base = "user://cache/tests/graph-made";
	limen::io::mkdir( base );
	GraphHolder written;
	limen::graph::ownModel( written.import ).uri = base + "/model.gltf";
	written.import.exporter.compression = "none";
	ext::json::Value keys;
	ext::json::decode( keys, limen::stl::string( R"({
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
	limen::graph::ownModel( written.import ).imported = limen::description::fromKeys( keys );
	limen::description::load( limen::graph::layersOf( written.import ), limen::graph::importerTable(), &written.import.importer );
	const auto path = ::saved( written.import );

	ext::json::Value exported;
	ext::json::read( path, exported );
	EXPECT_FALSE( exported.contains( "made" ) );
	EXPECT_TRUE( ext::json::isObject( exported["imported"] ) );
	EXPECT_FALSE( exported["imported"].contains( "exporter" ) );

	GraphHolder read;
	read.import.layers = { ::graphLayer( R"({ "storage": { "own": true } })" ) };
	limen::graph::load( read.import, path );
	const auto layers = limen::graph::layersOf( read.import );
	limen::sound::GraphSounds sounds;
	limen::description::load( layers, limen::sound::GraphSounds::properties(), &sounds );
	EXPECT_TRUE( sounds.surfaces.count( "metal" ) && sounds.surfaces.at( "metal" ).count( "stepleft" ) );
	if ( sounds.surfaces.count( "metal" ) && sounds.surfaces.at( "metal" ).count( "stepleft" ) ) {
		const auto& sound = sounds.surfaces.at( "metal" ).at( "stepleft" );
		EXPECT_TRUE( sound.waves == limen::stl::vector<limen::stl::string>{ "snd://footstep/1.ogg" } );
		EXPECT_NEAR( sound.volume.y, 0.75f, 1.0e-6f );
		EXPECT_NEAR( sound.pitch.x, 0.9f, 1.0e-6f );
	}
	limen::region::Layout layout;
	limen::description::load( layers, limen::region::Layout::properties(), &layout );
	EXPECT_EQ( layout.regions.size(), size_t(2) );
	if ( layout.regions.size() == 2 ) {
		const auto& regions = layout.regions;
		EXPECT_TRUE( regions[0].id == 4 && regions[0].bounded && !regions[0].anchored && regions[0].max.z == 3.0f );
		EXPECT_TRUE( regions[0].visible.size() == 2 && regions[0].visible[0].second == 2 && regions[0].visible[1].first == 4 );
		EXPECT_TRUE( regions[1].id == 5 && !regions[1].bounded && regions[1].anchored && regions[1].anchor.x == 7.0f );
	}
	EXPECT_TRUE( layout.chunks == ( limen::stl::vector<limen::stl::vector<int64_t>>{ { 4 }, { 5, 6 } } ) );
	limen::nav::World world;
	limen::description::load( layers, limen::nav::World::properties(), &world );
	EXPECT_TRUE( world.mesh == "AAEC" && world.build == 0.5f && world.seeds.size() == 1 && world.places.size() == 1 && world.places[0].rects[0].z == 8.0f );
	EXPECT_TRUE( world.houses.size() == 1 && world.houses[0].name == "House 1" && world.houses[0].furniture.count( "bed" ) );
	limen::gi::Cache cache;
	limen::description::load( layers, limen::gi::Cache::properties(), &cache );
	EXPECT_EQ( cache.name, limen::stl::string( "seed 1" ) );
	EXPECT_NEAR( limen::description::jsonOf( { read.import.model->imported.get() }, "physics.mass" ).as<float>( 0.0f ), 25.0f, 0.0f );
	limen::graph::DrawDefaults draws;
	limen::description::load( layers, limen::graph::DrawDefaults::properties(), &draws );
	EXPECT_TRUE( draws.cull == limen::renderer::Cull::NONE );
})
#endif
// per-part importer data, material surfaces and cube and lightmap images, and scene keys, sky and fog, survive export
#if !LIMEN_ENV_DREAMCAST
TEST_WHEN(GraphExport_WhatItsPartsAreIsKeptBesideThem, limen::unit_test::writable(), {
	const limen::stl::string base = "user://cache/tests/graph-parts";
	limen::io::mkdir( base );
	GraphHolder written;
	limen::graph::ownModel( written.import ).uri = base + "/model.gltf";
	::plainly( written.import );
	limen::stl::vector<uint8_t> pixels( 4 * 24 * 4, 200 );
	limen::graph::ownModel( written.import ).images = { "skybox/day", "lightmap.node_0", "checker" };
	for ( const auto& key : written.import.model->images ) limen::image::load( written.resources().images[key].data, pixels, { 4, key == "skybox/day" ? 24u : 4u }, 8, 4 );
	written.resources().images["skybox/day"].kind = limen::renderer::TextureKind::CUBE;
	written.resources().images["lightmap.node_0"].lightmap = true;
	limen::graph::ownModel( written.import ).materials = { "floor", "wall" };
	written.resources().materials["floor"]; written.resources().materials["wall"];
	written.store->getComponent<limen::sound::Surfaces>().byMaterial["floor"] = "metal";
	ext::json::Value keys;
	ext::json::decode( keys, limen::stl::string( R"({ "sky": { "image": "skybox/day" }, "light": { "fog": { "distance": { "to": 40, "most": 0.5 } } } })" ) );
	limen::graph::ownModel( written.import ).imported = limen::description::fromKeys( keys );
	const auto path = ::saved( written.import );

	GraphHolder read;
	read.import.layers = { ::graphLayer( R"({ "storage": { "own": true } })" ) };
	limen::graph::load( read.import, path );
	const auto& images = read.resources().images.map;
	EXPECT_TRUE( images.count( "skybox/day" ) && images.at( "skybox/day" ).kind == limen::renderer::TextureKind::CUBE && !images.at( "skybox/day" ).lightmap );
	EXPECT_TRUE( images.count( "lightmap.node_0" ) && images.at( "lightmap.node_0" ).lightmap && images.at( "lightmap.node_0" ).kind == limen::renderer::TextureKind::FLAT );
	EXPECT_TRUE( images.count( "checker" ) && !images.at( "checker" ).lightmap );
	const auto& surfaces = read.store->getComponent<limen::sound::Surfaces>().byMaterial;
	EXPECT_EQ( surfaces.size(), size_t(1) );
	EXPECT_EQ( surfaces.count( "floor" ) ? surfaces.at( "floor" ) : limen::stl::string(), limen::stl::string( "metal" ) );
	limen::graph::Scenery scenery;
	limen::description::load( limen::graph::layersOf( read.import ), limen::graph::Scenery::properties(), &scenery );
	EXPECT_EQ( scenery.sky, limen::stl::string( "skybox/day" ) );
	EXPECT_TRUE( scenery.fog.distance.y == 40.0f && scenery.fog.distance.z == 0.5f );
})
#endif
// a posed skin and per-skin players, Dark's creatures, are exported and read back the same from JSON and bytes
#if !LIMEN_ENV_DREAMCAST
TEST_WHEN(GraphExport_APosedSkinAndTheClipsItsModelPlaysAreReadBackTheSame, limen::unit_test::writable(), {
	const limen::stl::string base = "user://cache/tests/graph-players";
	limen::io::mkdir( base );
	GraphHolder written;
	limen::graph::ownModel( written.import ).uri = base + "/model.gltf";
	::plainly( written.import );
	auto& model = limen::graph::ownModel( written.import );
	model.skins = { "creature" };
	auto& skin = written.resources().skins["creature"];
	skin.name = "creature"; skin.joints = { 0 }; skin.inverseBindMatrices = { limen::matrix::identity() }; skin.posed = true;
	model.animations = { "idle", "wave" };
	for ( const auto& name : model.animations ) { auto& animation = written.resources().animations[name]; animation.name = name; animation.end = 1.0f; }
	auto& idle = model.players.emplace_back();
	idle.name = "idle"; idle.skin = 0; idle.speed = 0.5f; idle.loop = true;
	auto& wave = model.players.emplace_back();
	wave.name = "wave"; wave.skin = 0; wave.loop = false;
	const auto path = ::saved( written.import );

	GraphHolder read;
	read.import.layers = { ::graphLayer( R"({ "storage": { "own": true } })" ) };
	limen::graph::load( read.import, path );
	const auto& skins = read.resources().skins.map;
	EXPECT_TRUE( skins.count( "creature" ) && skins.at( "creature" ).posed );
	const auto& players = read.import.model->players;
	EXPECT_EQ( players.size(), size_t(2) );
	if ( players.size() == 2 ) {
		EXPECT_TRUE( players[0].name == "idle" && players[0].skin == 0 && players[0].speed == 0.5f && players[0].loop );
		EXPECT_TRUE( players[1].name == "wave" && players[1].skin == 0 && players[1].speed == 1.0f && !players[1].loop );
	}
	// as bytes, a pack entry
	limen::graph::Manifest manifest, fromBytes;
	EXPECT_TRUE( limen::graph::readManifest( path, manifest ) && fromBytes.fromBytes( manifest.toBytes() ) );
	EXPECT_TRUE( fromBytes.skins.size() == 1 && fromBytes.skins[0].posed );
	EXPECT_TRUE( fromBytes.players.size() == 2 && !fromBytes.players[0].once && fromBytes.players[1].once && fromBytes.players[0].speed == 0.5f );
})
#endif
// exporter.target picks the variants: both, pc without dtex, dreamcast with only dtex where an image has one
#if !LIMEN_ENV_DREAMCAST
TEST_WHEN(GraphExport_ItsTargetPicksWhichVariantsItHas, limen::unit_test::writable(), {
	for ( const char* target : { "both", "pc", "dreamcast" } ) {
		const limen::stl::string base = limen::stl::string( "user://cache/tests/graph-target/" ) + target;
		limen::io::mkdir( base );
		GraphHolder written;
		limen::graph::ownModel( written.import ).uri = base + "/model.gltf";
		written.import.exporter.compression = "none"; written.import.exporter.target = target;
		limen::stl::vector<uint8_t> pixels( 8 * 8 * 4, 200 );
		limen::graph::ownModel( written.import ).images = { "checker" };
		limen::image::load( written.resources().images["checker"].data, pixels, { 8, 8 }, 8, 4 );
		const auto path = ::saved( written.import );
		ext::json::Value exported;
		ext::json::read( path, exported );
		EXPECT_EQ( exported["images"].size(), size_t(1) );
		if ( exported["images"].size() != 1 ) continue;
		const auto& image = exported["images"][0];
		const bool own = image.contains( "filename" ), dreamcast = image.contains( "dtex" );
		if ( limen::stl::string( target ) == "pc" ) EXPECT_TRUE( own && !dreamcast );
	#if LIMEN_USE_DC_TEXCONV
		if ( limen::stl::string( target ) == "both" ) EXPECT_TRUE( own && dreamcast );
		if ( limen::stl::string( target ) == "dreamcast" ) EXPECT_TRUE( !own && dreamcast );
	#endif
	}
})
#endif
// a holder's own body is of its model's first mesh with a collision model, else its first mesh; none without meshes (`test GraphBody`)
TEST(GraphBody_AHoldersOwnBodyIsOfItsFirstMeshWithACollider, {
	limen::graph::Model model;
	EXPECT_TRUE( limen::graph::bodyMeshOf( model ).empty() );
	model.meshes = { "drawn", "solid" };
	model.nodes.resize( 3 );
	model.nodes[1].mesh = 0; model.nodes[2].mesh = 1;
	EXPECT_EQ( limen::graph::bodyMeshOf( model ), limen::stl::string( "drawn" ) );
	model.colliders = { limen::graph::colliderNameOf( "solid" ) };
	EXPECT_EQ( limen::graph::bodyMeshOf( model ), limen::stl::string( "solid" ) );
})
// a collider is read back with its draws, its views rebuilt after the read rather than from zeros; a body's BVH asserted on empty views
#if !LIMEN_ENV_DREAMCAST
TEST_WHEN(GraphCache_ACollisionModelIsReadBackWithItsDraws, limen::unit_test::writable(), {
	const limen::stl::string base = "user://cache/tests/graph-colliders";
	limen::io::mkdir( base );
	GraphHolder written;
	limen::graph::ownModel( written.import ).uri = base + "/model.gltf";
	::plainly( written.import );
	const auto name = limen::graph::colliderNameOf( "crate" );
	auto& collider = written.resources().meshes[name];
	collider.bindIndirect<pod::DrawCommand>();
	collider.bind<pod::Vertex_3F, uint32_t>();
	collider.insertVertices<pod::Vertex_3F>( { { pod::Vector3f{ 0, 0, 0 } }, { pod::Vector3f{ 1, 0, 0 } }, { pod::Vector3f{ 1, 0, 1 } }, { pod::Vector3f{ 0, 0, 1 } } } );
	collider.insertIndices<uint32_t>( { 0, 1, 2, 2, 3, 0 } );
	pod::DrawCommand command = {};
	command.indices = 6; command.instances = 1; command.vertices = 4;
	collider.insertIndirect( command );
	collider.updateDescriptor();
	limen::graph::ownModel( written.import ).colliders = { name };
	const auto path = ::saved( written.import );

	GraphHolder read;
	read.import.layers = { ::graphLayer( R"({ "storage": { "own": true } })" ) };
	limen::graph::load( read.import, path );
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
// read where meshes stream (the PVR's and the Dreamcast's), an export's skinned mesh and one a body is made of are read whole as their source's are, a
// ragdoll's limbs and what lands on the body reading them as they enter; another mesh is left to stream in
#if !LIMEN_ENV_DREAMCAST
TEST_WHEN(GraphCache_ASkinnedMeshAndABodysAreReadWholeWhereMeshesStream, limen::unit_test::writable(), {
	const limen::stl::string base = "user://cache/tests/graph-skinned-whole";
	limen::io::mkdir( base );
	GraphHolder written;
	auto& model = limen::graph::ownModel( written.import );
	model.uri = base + "/model.gltf";
	::plainly( written.import );
	written.import.exporter.strips = false;
	for ( const char* name : { "body", "prop", "floor" } ) {
		auto& mesh = written.resources().meshes[name];
		mesh.bindIndirect<pod::DrawCommand>();
		mesh.bind<pod::Vertex_3F, uint32_t>();
		mesh.insertVertices<pod::Vertex_3F>( { { pod::Vector3f{ 0, 0, 0 } }, { pod::Vector3f{ 1, 0, 0 } }, { pod::Vector3f{ 1, 0, 1 } } } );
		mesh.insertIndices<uint32_t>( { 0, 1, 2 } );
		pod::DrawCommand command = {};
		command.indices = 3; command.instances = 1; command.vertices = 3;
		mesh.insertIndirect( command );
		mesh.updateDescriptor();
		model.meshes.emplace_back( name );
		written.resources().primitives[name].emplace_back();
	}
	model.skins = { "skin" };
	auto& skin = written.resources().skins["skin"];
	skin.name = "skin"; skin.joints = { 2 }; skin.inverseBindMatrices = { limen::matrix::identity() };
	for ( int32_t i = 0; i < 4; ++i ) limen::graph::builderOf( written.import, model.nodes.emplace_back() ).name( i == 0 ? "body" : i == 1 ? "prop" : i == 2 ? "bone" : "floor" );
	limen::graph::builderOf( written.import, 3 ).set( "physics.type", limen::stl::string( "mesh" ) ).set( "physics.mass", 0.0f );
	model.nodes[0].mesh = 0; model.nodes[0].skin = 0;
	model.nodes[1].mesh = 1;
	model.nodes[3].mesh = 2;
	model.root.children = { 0, 1, 2, 3 };
	limen::graph::describe( written.import );
	const auto path = ::saved( written.import );

	GraphHolder read;
	read.import.layers = { ::graphLayer( R"({ "storage": { "own": true }, "stream": { "enabled": true, "radius": 32 } })" ) };
	limen::graph::load( read.import, path );
	const auto& meshes = read.resources().meshes.map;
	const auto vertices = [&]( const char* name ) { const auto& mesh = meshes.at( name ); return mesh.vertex.attributes.empty() ? 0 : mesh.buffers[mesh.vertex.attributes[0].buffer].size(); };
	EXPECT_TRUE( meshes.count( "body" ) && meshes.count( "prop" ) && meshes.count( "floor" ) );
	if ( meshes.count( "body" ) && meshes.count( "prop" ) && meshes.count( "floor" ) ) {
		EXPECT_GT( vertices( "body" ), size_t(0) );
		EXPECT_GT( vertices( "floor" ), size_t(0) );
		EXPECT_EQ( vertices( "prop" ), size_t(0) );
	}
})
#endif
// with exporter.everything off each material is its own pack, referred to by path and read back from there, its albedo under `<path>#albedo`
#if !LIMEN_ENV_DREAMCAST
TEST_WHEN(GraphCache_MaterialsWrittenApartAreReadFromWhereTheyAre, limen::unit_test::writable(), {
	const limen::stl::string base = "user://cache/tests/graph-materials";
	limen::io::mkdir( base );
	GraphHolder written;
	limen::graph::ownModel( written.import ).uri = base + "/model.gltf";
	::plainly( written.import );
	written.import.exporter.everything = false; written.import.exporter.shared = base;

	limen::stl::vector<uint8_t> pixels( 4 * 4 * 4, 200 );
	limen::graph::ownModel( written.import ).images = { "checker" };
	limen::image::load( written.resources().images["checker"].data, pixels, { 4, 4 }, 8, 4 );
	limen::graph::ownModel( written.import ).textures = { "checker" };
	written.resources().textures["checker"].index = 0;
	limen::graph::ownModel( written.import ).materials = { "painted", "plain" };
	auto& painted = written.resources().materials["painted"];
	painted.colorBase = { 1, 0.5f, 0.25f, 1 }; painted.factorRoughness = 0.3f; painted.indexAlbedo = 0;
	auto& plain = written.resources().materials["plain"];
	plain.colorBase = { 0, 1, 0, 1 };
	const auto path = ::saved( written.import );

	const limen::stl::string paintedPath = base + "/materials/user/cache/tests/graph-materials/model/painted" LIMEN_PACK_SUFFIX; // under the model's own path
	EXPECT_TRUE( limen::io::exists( paintedPath + "/material.bin" ) );
	EXPECT_TRUE( limen::io::exists( paintedPath + "/albedo.png" ) );
	EXPECT_FALSE( limen::io::exists( base + "/materials/user/cache/tests/graph-materials/model/plain" LIMEN_PACK_SUFFIX "/albedo.png" ) );
	EXPECT_FALSE( limen::io::exists( base + "/model/image.0.png" ) ); // only beside the material

	GraphHolder read;
	read.import.layers = { ::graphLayer( R"({ "storage": { "own": true } })" ) };
	limen::graph::load( read.import, path );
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
		EXPECT_EQ( read.resources().materials.map.count( "painted" ), size_t(0) ); // the graph's copy is dropped
		EXPECT_EQ( (size_t) std::count( read.import.model->images.begin(), read.import.model->images.end(), paintedPath + "#albedo" ), size_t(1) ); // read once
		EXPECT_EQ( read.import.model->images.size(), size_t(1) );
	}
})
// two models of one name in two folders keep their materials apart in folders of their own paths, the same model's in the same one wherever it is
// exported to (`test GraphCache`)
TEST_WHEN(GraphCache_TwoModelsOfOneNameKeepTheirMaterialsApart, limen::unit_test::writable(), {
	const limen::stl::string base = "user://cache/tests/graph-materials-two";
	limen::io::mkdir( base );
	const auto materialOf = [&]( const char* folder, const char* to, float roughness ) {
		GraphHolder written;
		limen::graph::ownModel( written.import ).uri = base + "/" + folder + "/world.gltf";
		::plainly( written.import );
		written.import.exporter.everything = false; written.import.exporter.shared = base;
		limen::graph::ownModel( written.import ).materials = { "painted" };
		written.resources().materials["painted"].factorRoughness = roughness;
		const auto path = limen::graph::save( written.import, written.import.exporter, base + "/" + to + "/world.gltf" );
		GraphHolder read;
		read.import.layers = { ::graphLayer( R"({ "storage": { "own": true } })" ) };
		limen::graph::load( read.import, path );
		const auto& materials = read.import.model->materials;
		EXPECT_EQ( materials.size(), size_t(1) );
		if ( materials.size() != 1 ) return std::make_pair( limen::stl::string(), 0.0f );
		return std::make_pair( materials[0], read.resources().materials.map.at( materials[0] ).factorRoughness );
	};
	const auto a = materialOf( "a", "out_a", 0.25f ), b = materialOf( "b", "out_b", 0.75f );
	EXPECT_TRUE( a.first != b.first );
	EXPECT_EQ( a.first, base + "/materials/user/cache/tests/graph-materials-two/a/world/painted" LIMEN_PACK_SUFFIX );
	EXPECT_NEAR( a.second, 0.25f, 1.0e-6f ); // its own, not the other's written over it
	EXPECT_NEAR( b.second, 0.75f, 1.0e-6f );
	EXPECT_EQ( materialOf( "a", "out_c", 0.25f ).first, a.first ); // one model's, wherever its export goes
})
#endif
// an animated texture's frames and how it plays are exported and read back; its material stays the graph's, with the frames, when others are apart
#if !LIMEN_ENV_DREAMCAST
TEST_WHEN(GraphExport_AnAnimatedTexturesFramesAndPlayAreReadBack, limen::unit_test::writable(), {
	const limen::stl::string base = "user://cache/tests/graph-animated";
	limen::io::mkdir( base );
	GraphHolder written;
	limen::graph::ownModel( written.import ).uri = base + "/model.gltf";
	::plainly( written.import );
	written.import.exporter.everything = false; written.import.exporter.shared = base;
	limen::graph::ownModel( written.import ).images = { "screen", "screen_1", "screen_2", "wall" };
	for ( size_t i = 0; i < 4; ++i ) {
		limen::stl::vector<uint8_t> pixels( 4 * 4 * 4, (uint8_t) ( 50 * i ) );
		limen::image::load( written.resources().images[written.import.model->images[i]].data, pixels, { 4, 4 }, 8, 4 );
	}
	limen::graph::ownModel( written.import ).textures = { "screen", "wall" };
	written.resources().textures["screen"].index = 0;
	written.resources().textures["wall"].index = 3;
	limen::graph::ownModel( written.import ).materials = { "monitor", "plaster" };
	written.resources().materials["monitor"].indexAlbedo = 0;
	written.resources().materials["plaster"].indexAlbedo = 1;
	ext::json::Value keys;
	ext::json::decode( keys, limen::stl::string( R"({ "textures": { "animated": [ { "texture": "screen", "frames": [ "screen", "screen_1", "screen_2" ], "seconds": 0.5, "mode": "bounce" } ] } })" ) );
	limen::graph::ownModel( written.import ).imported = limen::description::fromKeys( keys );
	const auto path = ::saved( written.import );

	GraphHolder read;
	read.import.layers = { ::graphLayer( R"({ "storage": { "own": true } })" ) };
	limen::graph::load( read.import, path );
	const auto& model = *read.import.model;
	for ( const char* frame : { "screen", "screen_1", "screen_2" } ) EXPECT_TRUE( std::find( model.images.begin(), model.images.end(), frame ) != model.images.end() );
	EXPECT_TRUE( std::find( model.materials.begin(), model.materials.end(), "monitor" ) != model.materials.end() ); // not written apart
	EXPECT_TRUE( std::find( model.materials.begin(), model.materials.end(), "plaster" ) == model.materials.end() ); // apart, by its path
	limen::graph::TextureAnimations animations;
	limen::description::load( limen::graph::layersOf( read.import ), limen::graph::TextureAnimations::properties(), &animations );
	EXPECT_EQ( animations.list.size(), size_t(1) );
	if ( animations.list.size() == 1 ) {
		const auto& animation = animations.list[0];
		EXPECT_TRUE( animation.texture == "screen" && animation.frames.size() == 3 && animation.frames[2] == "screen_2" );
		EXPECT_NEAR( animation.seconds, 0.5f, 1.0e-6f );
		EXPECT_EQ( animation.mode, (uint8_t) limen::graph::TextureAnimation::BOUNCE );
	}
})
#endif
// a skin shared by several nodes is written once per node, so its name repeats; it is read once, and the queued matrix read targets the kept one
TEST(GraphCache_ASkinWhoseNameRepeatsIsReadOnceAndWhatIsQueuedForItsMatricesIsReadIntoTheOnesItHas, {
	limen::graph::ImportContext import;
	limen::graph::ownModel( import ).uri = "scene://cache/graph.json";
	auto& resources = limen::graph::storeOf( import ).getComponent<limen::graph::Resources>();
	limen::stl::vector<limen::graph::Manifest::Skin> skins;
	const char* names[] = { "corpse", "shotgun", "corpse", "corpse", "shotgun" };
	for ( size_t i = 0; i < 5; ++i ) {
		auto& entry = skins.emplace_back();
		entry.name = names[i];
		entry.joints = { int32_t( i ), int32_t( i ) + 1 };
		entry.inverseBindMatrices = { "skins.bin", 2, i * 128, 128 };
	}
	graphdetail::decodeSkins( skins, import, limen::graph::ownModel( import ), []( const limen::stl::string& name ) { return "k:" + name; } );

	EXPECT_EQ( import.model->skins.size(), size_t(5) );
	EXPECT_EQ( resources.skins.live(), size_t(2) );
	for ( size_t i = 0; i < import.model->skins.size(); ++i ) EXPECT_EQ( import.model->skins[i], limen::stl::string( "k:" ) + names[i] );
	// queued reads target the kept skins' matrices, never freed ones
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
	limen::graph::Resources resources;
	resources.materials["a"].factorMetallic = 0.1f;
	resources.materials["b"].factorMetallic = 0.2f;
	resources.materials["c"].factorMetallic = 0.3f;
	resources.materials.erase( "b" );
	EXPECT_EQ( resources.materials.indices["c"], size_t(2) );
	EXPECT_EQ( resources.materials.map[resources.materials.keys[2]].factorMetallic, 0.3f );
	EXPECT_EQ( resources.materials.id( "d" ), size_t(1) );
	EXPECT_EQ( resources.materials.keys.size(), size_t(3) );
})

// releasing a graph's instance from its holder
namespace {
	struct Fixture {
		// the instances' hold home, which ofHolder finds, with its own renderer scene
		std::shared_ptr<limen::Component> store = std::make_shared<limen::Component>();
		// not heap-allocated: a deque keeps them in place
		std::deque<limen::Object> entities;
		std::deque<limen::Object> roots; // each instance's root
		limen::stl::unordered_map<const limen::Entity*, float> reds; // each entity's object's colour
		Fixture() { limen::graph::initialize( drawn() ); }
		~Fixture() { limen::graph::destroy( *store ); }
		limen::graph::Resources& resources() { return store->getComponent<limen::graph::Resources>(); }
		limen::graph::Drawn& drawn() { return store->getComponent<limen::graph::Drawn>(); }
		limen::graph::Residency& residency() { return store->getComponent<limen::graph::Residency>(); }
	};
	// a model's draws are told apart by their commands' indexID: its mark * 100 + the draw
	uint32_t markOf( const limen::stl::string& model ) { uint32_t h = 7; for ( char c : model ) h = h * 31 + (uint8_t) c; return 1 + h % 9973; }
	// an object is found by its colour's red
	float nextRed() { static float red = 100.0f; return red += 1.0f; }
	// a loaded model imported into the fixture's store and processed: an instance on a new root with one object per node on its mesh; returns the root
	limen::Object& make( Fixture& f, const limen::stl::string& model, size_t objects, size_t joints = 0 ) {
		limen::Component loaded;
		auto& read = loaded.getComponent<limen::graph::Resources>();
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
		limen::graph::import( *f.store, loaded );
		auto& root = f.roots.emplace_back();
		auto& instance = root.getComponent<limen::graph::Instance>();
		instance.hold.home = f.store.get();
		instance.hold.alive = f.resources().mutex;
		auto& graphModel = limen::graph::ownModel( root );
		graphModel.uri = model;
		graphModel.meshes = { model }; graphModel.materials = { model + ".mat" }; graphModel.images = { model + ".png" };
		if ( joints > 0 ) graphModel.skins = { model + ".skin" };
		for ( size_t i = 0; i < objects; ++i ) {
			auto& node = graphModel.nodes.emplace_back();
			node.mesh = 0;
			if ( joints > 0 ) node.skin = 0;
			auto& entity = f.entities.emplace_back();
			limen::graph::setEntity( root, (int32_t) graphModel.nodes.size() - 1, &entity );
			pod::Instance::Object value;
			value.color = { nextRed(), 0, 0, 1 };
			f.reds[&entity] = value.color.x;
			std::lock_guard<std::mutex> lock( *f.resources().mutex );
			graphdetail::addObject( root, node, entity, value, false );
		}
		return root;
	}
	// the renderer's layout of the fixture, draws sent first as a tick does
	struct Laid {
		limen::renderer::SceneArrays arrays;
		// a model's draws in the flat commands, -1 none
		int32_t drawOf( const limen::stl::string& model, uint32_t draw ) const {
			for ( size_t i = 0; i < arrays.drawCommands.size(); ++i ) if ( arrays.drawCommands[i].indexID == markOf( model ) * 100 + draw && arrays.drawCommands[i].indices == 3 * ( draw + 1 ) ) return (int32_t) i;
			return -1;
		}
		const pod::DrawCommand* commandOf( const limen::stl::string& model, uint32_t draw ) const { const int32_t at = drawOf( model, draw ); return at < 0 ? NULL : &arrays.drawCommands[at]; }
		// the rows a model's draw draws
		limen::stl::vector<pod::Instance> rowsOf( const limen::stl::string& model, uint32_t draw ) const {
			limen::stl::vector<pod::Instance> rows;
			if ( const auto* command = commandOf( model, draw ) ) for ( uint32_t i = 0; i < command->instances && command->instanceID + i < arrays.instances.size(); ++i ) rows.emplace_back( arrays.instances[command->instanceID + i] );
			return rows;
		}
		size_t rowsOf( const limen::stl::string& model ) const { return rowsOf( model, 0 ).size() + rowsOf( model, 1 ).size(); }
		// an object's slot in OBJECTS, by the red it was given; -1 none
		int32_t slotOf( float red ) const { for ( size_t i = 0; i < arrays.objects.size(); ++i ) if ( arrays.objects[i].color.x == red ) return (int32_t) i; return -1; }
	};
	Laid lay( Fixture& f ) {
		auto& drawn = f.drawn();
		{
			std::lock_guard<std::mutex> lock( *f.resources().mutex );
			limen::graph::sendDraws( drawn, f.resources() );
			drawn.stale = false;
		}
		limen::renderer::updateScene( drawn.scene );
		Laid laid;
		laid.arrays = limen::renderer::sceneArrays( drawn.scene );
		return laid;
	}
	// a node's object's slot, -1 none
	int32_t slotOf( Fixture& f, const Laid& laid, const limen::Object& root, int32_t node ) { auto* entity = limen::graph::entityOf( root, node ); return entity && f.reds.count( entity ) ? laid.slotOf( f.reds[entity] ) : -1; }
	// the fixture's objects the tick places at their entities
	size_t liveObjects( Fixture& f ) { size_t n = 0; for ( auto& item : limen::drawable::current().items ) n += item.entity && item.object && item.scene == f.drawn().scene; return n; }
}

// queued work for a node runs after its entity is gone; asan caught a segfault in reload
TEST(GraphReload_ANodeWhoseEntityIsGoneOrWhoseObjectWasGivenBackIsLeftAlone, {
	Fixture f;
	auto& root = make( f, "crate", 2 );
	const auto& model = limen::graph::modelOf( root );
	auto* entity = limen::graph::entityOf( root, 0 );
	limen::graph::setEntity( root, 0, NULL ); // despawned
	limen::graph::reload( root, model.nodes[0] );
	EXPECT_TRUE( limen::graph::entityOf( root, 0 ) == NULL );
	limen::graph::entityOf( root, 1 )->getComponent<pod::Drawable>().object = 0; // released, and its entity not freed yet
	limen::graph::reload( root, model.nodes[1] );
	EXPECT_TRUE( limen::graph::entityOf( root, 1 ) != NULL );
	limen::graph::setEntity( root, 0, entity );
})

// a material asset's texture size in the world, metres a repeat from pack.json's size, 1 when unset
TEST_WHEN(GraphMaterial_AMaterialHasItsSizeInTheWorld, limen::unit_test::writable(), {
	const limen::stl::string folder = "user://tmp/material_size/";
	limen::io::mkdir( folder );
	pod::Material material;
	EXPECT_TRUE( limen::graph::writeMaterial( folder + "square" LIMEN_PACK_SUFFIX, material, {}, { 2, 2 } ) );
	EXPECT_TRUE( limen::graph::writeMaterial( folder + "wide" LIMEN_PACK_SUFFIX, material, {}, { 4, 0.5f } ) );
	EXPECT_TRUE( limen::graph::writeMaterial( folder + "plain" LIMEN_PACK_SUFFIX, material, {} ) );
	const auto square = limen::graph::materialSize( folder + "square" LIMEN_PACK_SUFFIX ), wide = limen::graph::materialSize( folder + "wide" LIMEN_PACK_SUFFIX ), plain = limen::graph::materialSize( folder + "plain" LIMEN_PACK_SUFFIX );
	EXPECT_EQ( square.x, 2.0f ); EXPECT_EQ( square.y, 2.0f );
	EXPECT_EQ( wide.x, 4.0f ); EXPECT_EQ( wide.y, 0.5f );
	EXPECT_EQ( plain.x, 1.0f ); EXPECT_EQ( plain.y, 1.0f );
	EXPECT_EQ( limen::graph::materialSize( folder + "an image.png" ).x, 1.0f );
	EXPECT_EQ( limen::graph::materialSize( "" ).y, 1.0f );
})

// a reload's BVH is the registry's by key, so it is released with its mesh; a mesh read again under the same name does not get a stale BVH
TEST(GraphRelease_AMeshsBvhIsGivenBackWithIt, {
	Fixture f;
	auto& root = make( f, "slab", 1 );
	// already drawn, so nothing is queued for a frame after the graph is gone
	auto& drawable = limen::graph::entityOf( root, 0 )->getComponent<pod::Drawable>();
	drawable.drawn = true;
	limen::graph::reload( root );
	drawable.drawn = false;
	EXPECT_EQ( f.resources().bvhs.map.count( "slab" ), (size_t) 1 );
	EXPECT_EQ( f.resources().bvhs.indices.count( "slab" ), (size_t) 1 );
	EXPECT_TRUE( ::releaseInstance( root ) );
	EXPECT_EQ( f.resources().bvhs.map.count( "slab" ), (size_t) 0 );
})

// on the current scene's registry; the test's material is erased after
TEST(GraphMaterial_AnIdThatIsNotOneIsTheDefaultMaterialAndMakesNoEntryInTheMap, {
	auto& resources = limen::graph::ofCurrentScene<limen::graph::Resources>();
	const limen::stl::string key = "tests: an id that is not one";
	resources.materials[key].factorMetallic = 0.5f;
	const size_t at = resources.materials.indices[key];
	const size_t places = resources.materials.keys.size(), entries = resources.materials.map.size();
	EXPECT_TRUE( places > 0 );
	EXPECT_NEAR( limen::graph::getMaterial( at ).factorMetallic, 0.5f, 1.0e-6f );
	// an index past the slots creates no entry, not even ""
	auto bad = limen::graph::getMaterial( places + 40 );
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
	EXPECT_TRUE( limen::graph::instanceOf( root )->hold.released );
	EXPECT_TRUE( f.drawn().stale );
	EXPECT_EQ( liveObjects( f ), size_t(0) );
	for ( int32_t node = 0; node < (int32_t) limen::graph::modelOf( root ).nodes.size(); ++node ) EXPECT_FALSE( limen::graph::hasObject( root, node ) );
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

TEST(GraphRelease_TheJointsOfSkinsAfterAReleasedOneStayAtTheirRowsAndItsRoomIsKept, {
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
	EXPECT_EQ( laid.arrays.joints.size(), size_t(8) ); // its room is kept
	// one as big takes it
	make( f, "citizen", 1, 5 );
	laid = lay( f );
	rows = laid.rowsOf( "citizen", 0 );
	EXPECT_TRUE( !rows.empty() && rows.front().jointID == 0 );
	EXPECT_EQ( laid.arrays.joints.size(), size_t(8) );
})

TEST(GraphRelease_WhatHeldAGraphThatIsGoneOrAGraphThatWasNeverBuiltGivesBackNothing, {
	limen::graph::Instance never;
	EXPECT_FALSE( limen::graph::release( never ) );
	limen::graph::Instance orphan;
	{
		Fixture f;
		orphan = *limen::graph::instanceOf( make( f, "crate", 1 ) ); // its store is the fixture's and dies with it, as a scene's does
	}
	EXPECT_FALSE( limen::graph::release( orphan ) );
	EXPECT_FALSE( orphan.hold.released );
})

// an id names one object: once released another way and its slot reused, the graph's release leaves the new one
TEST(GraphRelease_AnObjectThatTookTheSlotOfOneGivenBackIsNotGivenBackWithItsGraph, {
	Fixture f;
	auto& a = make( f, "crate", 1 );
	const auto slot = slotOf( f, lay( f ), a, 0 );
	limen::renderer::removeObject( limen::graph::objectOf( a, 0 ) ); // its entity was destroyed
	const auto other = limen::renderer::addObject( f.drawn().scene, f.drawn().meshIds["crate"] );
	pod::Instance::Object value;
	value.color = { 7, 0, 0, 1 };
	limen::renderer::setObject( other, value );
	EXPECT_EQ( lay( f ).slotOf( 7 ), slot );
	EXPECT_TRUE( ::releaseInstance( a ) );
	EXPECT_EQ( lay( f ).slotOf( 7 ), slot );
	limen::renderer::removeObject( other );
})

TEST(GraphRelease_ANodeGivesBackItsObjectAndRowsAndLeavesWhatTheGraphNamedToTheGraph, {
	Fixture f;
	auto& a = make( f, "crate", 2 );
	const auto& model = limen::graph::modelOf( a );
	const auto red0 = f.reds[limen::graph::entityOf( a, 0 )];
	EXPECT_TRUE( limen::graph::release( a, model.nodes[0] ) );
	EXPECT_FALSE( limen::graph::instanceOf( a )->hold.released );
	EXPECT_FALSE( limen::graph::hasObject( a, 0 ) );
	EXPECT_EQ( liveObjects( f ), size_t(1) );
	auto laid = lay( f );
	EXPECT_EQ( laid.slotOf( red0 ), -1 ); // its slot is empty
	EXPECT_EQ( laid.rowsOf( "crate" ), size_t(2) ); // the other node's
	const auto rows = laid.rowsOf( "crate", 0 );
	EXPECT_TRUE( !rows.empty() && (int32_t) rows.front().objectID == slotOf( f, laid, a, 1 ) );
	EXPECT_EQ( f.resources().materials.map.count( "crate.mat" ), size_t(1) );
	EXPECT_EQ( f.resources().meshes.map.count( "crate" ), size_t(1) );
	// once is enough, and what is left goes with the graph
	EXPECT_FALSE( limen::graph::release( a, model.nodes[0] ) );
	EXPECT_TRUE( ::releaseInstance( a ) );
	EXPECT_EQ( liveObjects( f ), size_t(0) );
	EXPECT_EQ( f.resources().materials.map.count( "crate.mat" ), size_t(0) );
})

TEST(GraphRelease_TheTokenOfAGraphIsNotZeroNotAnothersAndTheSameEachTime, {
	limen::Object a, b;
	EXPECT_EQ( a.getComponent<limen::graph::Instance>().hold.token, 0u );
	const uint32_t ta = limen::graph::tokenOf( a ), tb = limen::graph::tokenOf( b );
	EXPECT_TRUE( ta != 0 );
	EXPECT_TRUE( tb != 0 );
	EXPECT_TRUE( ta != tb );
	EXPECT_EQ( limen::graph::tokenOf( a ), ta );
	// an import's, which its instance takes
	limen::graph::ImportContext read;
	EXPECT_EQ( read.token, 0u );
	const uint32_t tr = limen::graph::tokenOf( read );
	EXPECT_TRUE( tr != 0 && tr != ta && tr != tb );
	EXPECT_EQ( limen::graph::tokenOf( read ), tr );
})

TEST(GraphRelease_AGraphGivesBackTheAmbientProbesItAddedAndNotTheOthers, {
	Fixture f;
	auto& a = make( f, "crate", 1 ); auto& b = make( f, "barrel", 1 );
	pod::Vector3f cube[6];
	for ( auto& c : cube ) c = { 1, 1, 1 };
	auto& probes = f.store->getComponent<pod::AmbientProbes>();
	limen::graph::ambient::add( probes, { 100, 0, 0 }, cube, limen::graph::tokenOf( a ) );
	limen::graph::ambient::add( probes, { 2, 0, 0 }, cube, limen::graph::tokenOf( b ) );
	limen::graph::ambient::add( probes, { 103, 0, 0 }, cube, limen::graph::tokenOf( a ) );
	limen::graph::ambient::add( probes, { 40, 0, 0 }, cube ); // nobody's
	EXPECT_TRUE( ::releaseInstance( a ) );
	EXPECT_EQ( probes.probes.size(), size_t(2) );
	EXPECT_FALSE( limen::graph::ambient::sample( probes, { 100, 0, 0 }, cube ) );
	EXPECT_TRUE( limen::graph::ambient::sample( probes, { 2, 0, 0 }, cube ) );
	EXPECT_TRUE( limen::graph::ambient::sample( probes, { 40, 0, 0 }, cube ) );
	EXPECT_TRUE( ::releaseInstance( b ) );
	EXPECT_EQ( probes.probes.size(), size_t(1) );
})

namespace {
	// a lightmap atlas with a tile that has a layer for each of `ids`
	limen::stl::vector<pod::LightmapTile> layered( std::initializer_list<int32_t> ids ) {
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

	// the last: nothing is lit by layers; the next map brings its own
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

// a material's surface goes with its last holder, so does a surface sound with the last graph that declares it; the fog a graph set goes with
// its token, another's stays
TEST(GraphRelease_AMaterialsSurfaceAndASurfaceSoundGoWithTheirLastHolderAndTheFogAGraphSetGoesWithIt, {
	Fixture f;
	auto& a = make( f, "crate", 1 ); auto& b = make( f, "crate", 1 ); auto& c = make( f, "barrel", 1 ); // a and b hold crate.mat
	auto& surfaces = f.store->getComponent<limen::sound::Surfaces>();
	auto& scenery = f.store->getComponent<limen::graph::Scenery>();
	surfaces.byMaterial["crate.mat"] = "wood";
	surfaces.byMaterial["barrel.mat"] = "metal";
	surfaces.sounds["wood"]["stepleft"].waves = { "a.wav" };
	surfaces.soundsOf["wood/stepleft"] = { limen::graph::tokenOf( a ) };
	surfaces.sounds["wood"]["impactsoft"].waves = { "b.wav" };
	surfaces.soundsOf["wood/impactsoft"] = { limen::graph::tokenOf( a ), limen::graph::tokenOf( b ) }; // both declare it
	surfaces.sounds["metal"]["impacthard"].waves = { "c.wav" };
	surfaces.soundsOf["metal/impacthard"] = { limen::graph::tokenOf( c ) };
	scenery.fog.distance = { 1, 40, 0.5f };
	scenery.fogOf = limen::graph::tokenOf( a );

	// crate.mat's first holder: the surface stays with b, a's own sound and fog go, the sound b declares too stays
	EXPECT_TRUE( ::releaseInstance( a ) );
	EXPECT_EQ( surfaces.byMaterial.count( "crate.mat" ), size_t(1) );
	EXPECT_EQ( surfaces.sounds["wood"].count( "stepleft" ), size_t(0) );
	EXPECT_EQ( surfaces.soundsOf.count( "wood/stepleft" ), size_t(0) );
	EXPECT_EQ( surfaces.sounds["wood"].count( "impactsoft" ), size_t(1) );
	EXPECT_TRUE( surfaces.soundsOf["wood/impactsoft"] == limen::stl::unordered_set<uint32_t>( { limen::graph::tokenOf( b ) } ) );
	EXPECT_TRUE( surfaces.sounds.count( "metal" ) && surfaces.sounds.at( "metal" ).count( "impacthard" ) ); // another's
	EXPECT_EQ( scenery.fogOf, uint32_t(0) );
	EXPECT_FLOAT_EQ( scenery.fog.distance.z, 0.0f );

	// its last holder: the surface goes with it
	scenery.fog.distance = { 2, 20, 0.25f };
	scenery.fogOf = limen::graph::tokenOf( c );
	EXPECT_TRUE( ::releaseInstance( b ) );
	EXPECT_EQ( surfaces.byMaterial.count( "crate.mat" ), size_t(0) );
	EXPECT_EQ( surfaces.byMaterial.count( "barrel.mat" ), size_t(1) );
	EXPECT_EQ( surfaces.sounds.count( "wood" ), size_t(0) ); // its last
	EXPECT_EQ( surfaces.soundsOf.count( "wood/impactsoft" ), size_t(0) );
	EXPECT_EQ( scenery.fogOf, limen::graph::tokenOf( c ) ); // another's fog stays
	EXPECT_FLOAT_EQ( scenery.fog.distance.z, 0.25f );

	EXPECT_TRUE( ::releaseInstance( c ) );
	EXPECT_TRUE( surfaces.byMaterial.empty() );
	EXPECT_TRUE( surfaces.sounds.empty() && surfaces.soundsOf.empty() );
	EXPECT_EQ( scenery.fogOf, uint32_t(0) );
})

// `graph.ambient.follow` set on a root: its objects follow the light of where they move, or not, at once
TEST(GraphDrawn_AnAmbientFollowSetOnARootIsItsObjectsAtOnce, {
	Fixture f;
	auto& root = make( f, "lamp", 2 );
	root.getComponent<limen::graph::DrawDefaults>();
	const auto following = [&]{
		size_t n = 0;
		auto& list = limen::drawable::current();
		std::lock_guard<std::mutex> lock( *list.mutex );
		for ( auto& item : list.items ) for ( int32_t i = 0; i < 2; ++i ) if ( item.object && item.object == limen::graph::objectOf( root, i ) ) n += item.follows;
		return n;
	};
	EXPECT_EQ( following(), size_t(0) );
	EXPECT_EQ( limen::property::set( root, "graph.ambient.follow", ext::json::Value( true ) ), limen::stl::string( "" ) );
	EXPECT_EQ( following(), size_t(2) );
	EXPECT_EQ( limen::property::set( root, "graph.ambient.follow", ext::json::Value( false ) ), limen::stl::string( "" ) );
	EXPECT_EQ( following(), size_t(0) );
})

// a mesh that says its ambient follows it (`ambient.follow` on its drawable: what a train carries, a Source model) follows, the rest as they were
TEST(GraphDrawn_AMeshThatSaysItsAmbientFollowsItFollowsAlone, {
	Fixture f;
	auto& root = make( f, "lamp", 2 );
	const auto followsOf = [&]( int32_t node ) {
		auto& list = limen::drawable::current();
		std::lock_guard<std::mutex> lock( *list.mutex );
		for ( auto& item : list.items ) if ( item.object && item.object == limen::graph::objectOf( root, node ) ) return item.follows;
		return false;
	};
	EXPECT_FALSE( followsOf( 0 ) ); EXPECT_FALSE( followsOf( 1 ) );
	auto* carried = limen::graph::entityOf( root, 1 );
	EXPECT_TRUE( carried != NULL );
	if ( carried ) carried->getComponent<pod::Drawable>().overrides.follows = true;
	limen::graph::updateFollowing( root );
	EXPECT_FALSE( followsOf( 0 ) ); EXPECT_TRUE( followsOf( 1 ) );
})

// a bake's lightmap path is its baking.output, else under its own name, so two graphs in a folder do not share lightmaps; its export's (a scene pack holds
// its map's pages beside the graph) under its source's name
TEST(GraphLightmaps_AGraphsLightmapsAreAtItsBakingOutputElseUnderItsOwnName, {
	limen::graph::ImportContext world, props, configured, packed, unpacked;
	limen::graph::ownModel( world ).uri = "/scenes/x/world.shapes";
	limen::graph::ownModel( props ).uri = "/scenes/x/props.shapes";
	limen::graph::ownModel( configured ).uri = "/scenes/x/said.shapes";
	limen::graph::ownModel( packed ).uri = "/scenes/x/world" LIMEN_PACK_SUFFIX "/graph.json";
	limen::graph::ownModel( unpacked ).uri = "/scenes/x/world/graph.json";
	configured.layers = { ::graphLayer( R"({ "baking": { "output": "./lightmap.%i.png" } })" ) };
	EXPECT_EQ( limen::graph::lightmapsOf( world ), limen::stl::string( "./lightmap.world.%i.png" ) );
	EXPECT_EQ( limen::graph::lightmapsOf( props ), limen::stl::string( "./lightmap.props.%i.png" ) );
	EXPECT_TRUE( limen::graph::lightmapsOf( world ) != limen::graph::lightmapsOf( props ) );
	EXPECT_EQ( limen::graph::lightmapsOf( packed ), limen::stl::string( "./lightmap.world.%i.png" ) );
	EXPECT_EQ( limen::graph::lightmapsOf( unpacked ), limen::stl::string( "./lightmap.world.%i.png" ) );
	EXPECT_EQ( limen::graph::lightmapsOf( configured ), limen::stl::string( "./lightmap.%i.png" ) ); // as set, like dctest's world
	// an instance: from its root's current description, under its model's name
	limen::Object root;
	root.getComponent<limen::graph::Instance>().model = world.model;
	EXPECT_EQ( limen::graph::lightmapsOf( root ), limen::stl::string( "./lightmap.world.%i.png" ) );
	::describedAs( root, configured.layers );
	EXPECT_EQ( limen::graph::lightmapsOf( root ), limen::stl::string( "./lightmap.%i.png" ) );
})

#if !LIMEN_ENV_DREAMCAST
TEST_WHEN(GraphRelease_AGraphGivesBackTheSlicesOfTheStaticGridThatAreItsOwnAndANodeThoseOfItsOwn, limen::renderer::caps().gi, {
	Fixture f;
	auto& a = make( f, "world1", 1 ); auto& b = make( f, "world2", 1 );
	auto& grid = f.store->getComponent<limen::gi::SceneGrid>();
	grid.world = std::make_shared<limen::gi::StaticWorld>();
	auto& slices = grid.world->slices;
	const auto name = []( uint32_t token, int node, int slice ) { return limen::stl::string( ( std::to_string( token ) + ":" + std::to_string( node ) + ":" + std::to_string( slice ) ).c_str() ); };
	const uint32_t ta = limen::graph::tokenOf( a ), tb = limen::graph::tokenOf( b );
	slices[name( ta, 0, 0 )]; slices[name( ta, 0, 1 )]; slices[name( ta, 2, 0 )];
	slices[name( tb, 0, 0 )];
	EXPECT_EQ( limen::gi::dropSlices( grid, ta, 7 ), size_t(0) ); // a node that has none
	EXPECT_FALSE( grid.dirty );

	EXPECT_TRUE( limen::graph::release( a, limen::graph::modelOf( a ).nodes[0] ) );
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

// a texture's index is its place among the images of its kind
TEST(GraphPlace_AnImageIsPlacedAmongTheImagesOfItsOwnKindThatAreBeforeIt, {
	limen::graph::Resources resources;
	const auto flat = limen::renderer::TextureKind::FLAT, cube = limen::renderer::TextureKind::CUBE;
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
	limen::graph::Resources resources;
	const auto flat = limen::renderer::TextureKind::FLAT, cube = limen::renderer::TextureKind::CUBE;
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


// renderer and streaming state is not copied with their components, which are created by copying a default
TEST(GraphDrawn_ACopyOfTheRenderersOrStreamingsComponentStartsEmpty, {
	limen::graph::Drawn a;
	a.meshIds["crate"] = 7;
	a.states["crate"].sky = true;
	a.touched.insert( "crate" );
	a.touchedAll = true;
	a.bounds["crate"].emplace_back();
	limen::graph::Drawn b = a;
	EXPECT_EQ( a.meshIds.size(), size_t(1) );
	EXPECT_TRUE( b.meshIds.empty() );
	EXPECT_TRUE( b.states.empty() );
	EXPECT_TRUE( b.touched.empty() );
	EXPECT_FALSE( b.touchedAll );
	EXPECT_TRUE( b.bounds.empty() );
	limen::graph::Residency c;
	c.meshes["crate"] = limen::graph::MESH_EVICTED;
	limen::graph::Residency d = c;
	EXPECT_EQ( c.meshes.size(), size_t(1) );
	EXPECT_TRUE( d.meshes.empty() );
	// assignment empties it too, as the renderer's release does
	b = {};
	a = b;
	EXPECT_TRUE( a.meshIds.empty() && a.states.empty() && a.touched.empty() && !a.touchedAll && a.bounds.empty() );
	c = {};
	EXPECT_TRUE( c.meshes.empty() );
})

// the shaders read 32 bit indices, shorter meshes are widened on attach
namespace {
	template<typename Index>
	limen::Mesh quadOf() {
		limen::Mesh mesh;
		mesh.bindIndirect<pod::DrawCommand>();
		mesh.bind<limen::graph::mesh::Base, Index>();
		mesh.insertVertices<limen::graph::mesh::Base>({
			{ pod::Vector3f{ -1, 0, -1 }, {0.0f, 0.0f}, { 255, 255, 255, 255 }, {0.0f, 0.0f}, {0.0f, 1.0f, 0.0f} },
			{ pod::Vector3f{ -1, 0,  1 }, {0.0f, 1.0f}, { 255, 255, 255, 255 }, {0.0f, 1.0f}, {0.0f, 1.0f, 0.0f} },
			{ pod::Vector3f{  1, 0,  1 }, {1.0f, 1.0f}, { 255, 255, 255, 255 }, {1.0f, 1.0f}, {0.0f, 1.0f, 0.0f} },
			{ pod::Vector3f{  1, 0, -1 }, {1.0f, 0.0f}, { 255, 255, 255, 255 }, {1.0f, 0.0f}, {0.0f, 1.0f, 0.0f} },
		});
		mesh.insertIndices<Index>({ 0, 1, 2, 2, 3, 0 });
		return mesh;
	}
	limen::stl::vector<uint32_t> indicesOf( const limen::Mesh& mesh ) {
		const auto& attribute = mesh.index.attributes.front();
		const auto* data = reinterpret_cast<const uint32_t*>( mesh.buffers[attribute.buffer].data() );
		return limen::stl::vector<uint32_t>( data, data + mesh.buffers[attribute.buffer].size() / sizeof(uint32_t) );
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
	limen::Mesh none;
	graphdetail::widenIndices( none );
	EXPECT_TRUE( none.index.attributes.empty() );
})

TEST(GraphHidden_WhatANodeDrawsIsLeftOutOfItsDrawsAndPutBackWhereItWasWithNothingAfterItMoved, {
	Fixture f;
	auto& root = make( f, "a", 3 ); make( f, "b", 2 );
	const auto& nodes = limen::graph::modelOf( root ).nodes;
	auto laid = lay( f );
	const auto* b = laid.commandOf( "b", 0 );
	EXPECT_TRUE( b != NULL );
	if ( !b ) return;
	const auto commandOfB = *b;
	const auto* a = laid.commandOf( "a", 0 );
	const uint32_t row0 = a ? a->instanceID : 0;

	EXPECT_TRUE( limen::graph::setHidden( root, nodes[1] ) );
	EXPECT_FALSE( limen::graph::setHidden( root, nodes[1] ) ); // it is
	EXPECT_TRUE( limen::renderer::isHidden( limen::graph::objectOf( root, 1 ) ) );
	EXPECT_FALSE( limen::renderer::isHidden( limen::graph::objectOf( root, 0 ) ) );
	EXPECT_EQ( limen::graph::hiddenCount( f.drawn() ), size_t(1) );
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
	// the freed rows are zeroed and the room keeps its size
	static const pod::Instance dead = {};
	if ( row0 + 5 < laid.arrays.instances.size() ) {
		EXPECT_EQ( std::memcmp( &laid.arrays.instances[row0 + 4], &dead, sizeof(dead) ), 0 );
		EXPECT_EQ( std::memcmp( &laid.arrays.instances[row0 + 5], &dead, sizeof(dead) ), 0 );
	}
	// what is after does not move or change
	b = laid.commandOf( "b", 0 );
	EXPECT_TRUE( b && std::memcmp( b, &commandOfB, sizeof(commandOfB) ) == 0 );

	// shown again, it is all as it was
	EXPECT_TRUE( limen::graph::setHidden( root, nodes[1], false ) );
	EXPECT_EQ( limen::graph::hiddenCount( f.drawn() ), size_t(0) );
	laid = lay( f );
	EXPECT_EQ( laid.rowsOf( "a" ), size_t(6) );
	b = laid.commandOf( "b", 0 );
	EXPECT_TRUE( b && std::memcmp( b, &commandOfB, sizeof(commandOfB) ) == 0 );
})

TEST(GraphHidden_ADrawThatEveryObjectIsHiddenInHasNothingAndIsDrawnAgainWhenOneIsShown, {
	Fixture f;
	auto& root = make( f, "a", 2 ); make( f, "b", 1 );
	const auto& nodes = limen::graph::modelOf( root ).nodes;
	limen::graph::setHidden( root, nodes[0] ); limen::graph::setHidden( root, nodes[1] );
	auto laid = lay( f );
	for ( uint32_t d = 0; d < 2; ++d ) {
		const auto* command = laid.commandOf( "a", d );
		EXPECT_TRUE( command && command->instances == 0 && command->total == 0 );
	}
	EXPECT_EQ( laid.rowsOf( "b" ), size_t(2) );
	limen::graph::setHidden( root, nodes[1], false );
	laid = lay( f );
	const auto rows = laid.rowsOf( "a", 0 );
	EXPECT_EQ( rows.size(), size_t(1) );
	EXPECT_TRUE( !rows.empty() && (int32_t) rows.front().objectID == slotOf( f, laid, root, 1 ) );
})

namespace {
	// a behavior that sees, as it starts, whether a registry's lock is free
	struct LockProbe {};
	std::mutex* probedLock = NULL;
	int probedFree = -1; // -1: not started since asked
	void probeStart( limen::Object& ) { if ( !probedLock ) return; probedFree = probedLock->try_lock() ? 1 : 0; if ( probedFree == 1 ) probedLock->unlock(); }
	void probeNothing( limen::Object& ) {}
}
// a node's file child starts as its node is made again with its registry free: one whose start takes the registry would otherwise wait on itself
TEST_WHEN(GraphSpawn_ANodesFileChildStartsWithItsRegistryFree, limen::unit_test::writable(), {
	pod::Behavior probe;
	probe.type = TYPE(LockProbe);
	probe.traits.ticks = false;
	probe.traits.renders = false;
	probe.initialize = &::probeStart; probe.tick = &::probeNothing; probe.render = &::probeNothing; probe.destroy = &::probeNothing;
	limen::instantiator::registerBehavior( "zzLockProbe", probe ); // (left registered: the child's description, cached, points at it)
	const limen::stl::string folder = "user://tmp/zz_graph_lock/", child = folder + "child.json";
	limen::vfs::mkdir( folder );
	const limen::stl::string text = "{\n\t\"name\": \"zz lock probe\",\n\t\"behaviors\": [ \"zzLockProbe\" ]\n}\n";
	limen::vfs::write( child, text.data(), text.size() );
	limen::description::forget( child );
	auto& scene = limen::scene::current();
	auto* root = new limen::Object;
	scene.addChild( *root );
	root->setName( "zz graph lock bench" );
	root->initialize();
	limen::graph::ImportContext import;
	auto& instance = root->getComponent<limen::graph::Instance>();
	auto& holder = limen::graph::holderOf( import );
	instance.hold.home = &holder;
	instance.hold.alive = holder.getComponent<limen::graph::Resources>().mutex;
	limen::graph::tokenOf( *root );
	{
		auto& model = limen::graph::ownModel( import );
		model.uri = "zz_graph_lock";
		model.root.children = { 0 };
		limen::graph::builderOf( import, model.nodes.emplace_back() ).name( "post" ).child( child );
	}
	limen::graph::describe( import );
	instance.model = import.model;
	limen::graph::makeSubtree( *root, 0, *root );
	if ( auto* post = limen::graph::entityOf( *root, 0 ) ) post->process( []( limen::Entity* e ) { if ( !e->isValid() ) e->initialize(); } );
	::probedLock = limen::graph::ofHolder<limen::graph::Resources>( *root ).mutex.get();
	EXPECT_TRUE( limen::graph::despawn( *root, 0 ) > 0 );
	::probedFree = -1;
	EXPECT_TRUE( limen::graph::spawn( *root, 0 ) > 0 );
	EXPECT_EQ( ::probedFree, 1 );
	::probedLock = NULL;
	root->queueDeletion();
	limen::vfs::remove( child );
})

TEST(GraphHidden_ANodeWithNoObjectOrNoDrawsIsNotHiddenAndAnObjectThatIsGivenBackIsNotHiddenAfter, {
	limen::Object root, holder;
	auto& model = limen::graph::ownModel( root );
	model.meshes = { "a" };
	model.nodes.resize( 1 );
	pod::Node none;
	EXPECT_FALSE( limen::graph::setHidden( root, none ) ); // no object, no mesh
	EXPECT_FALSE( limen::graph::setHidden( root, model.nodes[0] ) ); // no object
	limen::graph::setEntity( root, 0, &holder );
	EXPECT_FALSE( limen::graph::setHidden( root, model.nodes[0] ) ); // an entity that draws nothing
	holder.getComponent<pod::Drawable>().object = 12345; model.nodes[0].mesh = 7;
	EXPECT_FALSE( limen::graph::setHidden( root, model.nodes[0] ) ); // a mesh the graph does not have

	Fixture f;
	auto& a = make( f, "crate", 2 );
	const auto& nodes = limen::graph::modelOf( a ).nodes;
	EXPECT_TRUE( limen::graph::setHidden( a, nodes[0] ) );
	EXPECT_EQ( limen::graph::hiddenCount( f.drawn() ), size_t(1) );
	EXPECT_TRUE( limen::graph::release( a, nodes[0] ) );
	EXPECT_EQ( limen::graph::hiddenCount( f.drawn() ), size_t(0) );
	EXPECT_FALSE( limen::graph::setHidden( a, nodes[0] ) ); // its object was given back
})

// evicting a mesh's data and asking for it again
namespace {
	limen::Object& evictable( Fixture& f, size_t objects, bool sourced = true ) {
		auto& root = make( f, "crate", objects );
		f.resources().meshes["crate"] = quadOf<uint32_t>();
		auto& mesh = f.resources().meshes["crate"];
		if ( sourced ) for ( size_t b = 0; b < mesh.buffers.size(); ++b ) limen::graph::ownModel( root ).streams.meshes["crate"].buffers.push_back( pod::StreamRegion{ "crate.bin", b * 1000, mesh.buffers[b].size() } );
		return root;
	}
	void hideAll( limen::Object& root ) { for ( const auto& node : limen::graph::modelOf( root ).nodes ) limen::graph::setHidden( root, node ); }
	size_t dataBytes( limen::Mesh& mesh ) {
		limen::stl::unordered_set<int32_t> seen;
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
	limen::stl::string why;
	EXPECT_FALSE( limen::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, limen::stl::string( "shown" ) );
	limen::graph::setHidden( root, limen::graph::modelOf( root ).nodes[0] );
	EXPECT_FALSE( limen::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, limen::stl::string( "shown" ) ); // the other object is shown still
	EXPECT_FALSE( limen::graph::evictMesh( root, 0 ) );
	EXPECT_EQ( dataBytes( mesh ), size_t(24 + 4 * sizeof(limen::graph::mesh::Base)) ); // nothing was taken

	limen::graph::setHidden( root, limen::graph::modelOf( root ).nodes[1] );
	EXPECT_TRUE( limen::graph::canEvictMesh( root, 0 ) );
	EXPECT_TRUE( limen::graph::evictMesh( root, 0 ) );
	EXPECT_EQ( dataBytes( mesh ), size_t(0) );
	EXPECT_EQ( mesh.buffers[mesh.indirect.attributes.front().buffer].size(), indirect ); // what describes its draws stays
	EXPECT_TRUE( limen::graph::meshState( root, 0 ) == limen::graph::MESH_EVICTED );
	EXPECT_EQ( limen::graph::evictedMeshes( root ), size_t(1) );
	EXPECT_FALSE( limen::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, limen::stl::string( "not resident" ) );
	EXPECT_FALSE( limen::graph::evictMesh( root, 0 ) );
})

TEST(GraphResidency_AMeshWithNoPlaceToLoadItFromOrThatIsTheWorldsOrAMeshBodysIsNotEvicted, {
	limen::stl::string why;
	{
		Fixture f;
		auto& root = evictable( f, 1, false );
		hideAll( root );
		EXPECT_FALSE( limen::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, limen::stl::string( "no source" ) );
	}
	{
		Fixture f;
		auto& root = evictable( f, 1 );
		{ limen::description::Builder named; named.name( "worldspawn" ); auto d = std::make_shared<const limen::description::Description>( named.build() ); auto& model = limen::graph::ownModel( root ); model.descriptions.emplace_back( d ); model.nodes[0].description = d.get(); }
		hideAll( root );
		EXPECT_FALSE( limen::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, limen::stl::string( "world" ) );
	}
	{
		Fixture f;
		auto& root = evictable( f, 1 );
		ext::json::Value keys; ext::json::decode( keys, limen::stl::string( R"({ "physics": { "type": "hull" } })" ) );
		limen::description::describe( f.entities.back(), keys );
		hideAll( root );
		EXPECT_FALSE( limen::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, limen::stl::string( "mesh body" ) );
	}
	{
		Fixture f;
		auto& root = evictable( f, 1 );
		f.entities.back().getComponent<pod::Drawable>().overrides.still = true; // its node set gi.static when its entity was spawned
		hideAll( root );
		EXPECT_FALSE( limen::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, limen::stl::string( "static" ) );
	}
	{
		Fixture f;
		auto& root = evictable( f, 1 );
		{ ext::json::Value keys; keys["gi"]["static"] = true; auto d = limen::description::fromKeys( keys ); auto& model = limen::graph::ownModel( root ); model.descriptions.emplace_back( d ); model.nodes[0].description = d.get(); }
		hideAll( root );
		limen::graph::setEntity( root, 0, NULL ); // unspawned: read from its description
		EXPECT_FALSE( limen::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, limen::stl::string( "static" ) );
		{ limen::description::Builder named; named.name( "worldspawn" ); auto d = std::make_shared<const limen::description::Description>( named.build() ); auto& model = limen::graph::ownModel( root ); model.descriptions.emplace_back( d ); model.nodes[0].description = d.get(); }
		EXPECT_FALSE( limen::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, limen::stl::string( "world" ) );
	}
	{
		Fixture f;
		auto& root = evictable( f, 1 );
		hideAll( root );
		EXPECT_TRUE( limen::graph::canEvictMesh( root, 0, &why ) );
		// the node entity's body uses its mesh, as a mesh or a hull
		auto& body = limen::graph::entityOf( root, 0 )->getComponent<limen::ObjectBehavior::State>().physics;
		body.type = limen::ObjectBehavior::MESH;
		EXPECT_FALSE( limen::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, limen::stl::string( "mesh body" ) );
		body.type = limen::ObjectBehavior::NONE;
		EXPECT_TRUE( limen::graph::canEvictMesh( root, 0, &why ) );
		// with a collider the body uses that, so the mesh can go
		const auto& model = limen::graph::modelOf( root );
		limen::graph::ownModel( root ).colliders.emplace_back( limen::graph::colliderNameOf( model.meshes[0] ) );
		EXPECT_EQ( limen::graph::colliderOf( model, model.meshes[0] ), limen::graph::colliderNameOf( model.meshes[0] ) );
		body.type = limen::ObjectBehavior::HULL;
		EXPECT_TRUE( limen::graph::canEvictMesh( root, 0, &why ) );
		EXPECT_TRUE( limen::graph::colliderOf( model, "another" ).empty() );
	}
	{
		Fixture f;
		auto& root = evictable( f, 1 );
		hideAll( root );
		limen::graph::ownModel( root ).nodes[0].skin = 0;
		EXPECT_FALSE( limen::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, limen::stl::string( "skinned" ) );
	}
	// a shown instance in another graph keeps it too: the key is the registry's
	{
		Fixture f;
		make( f, "crate", 1 );
		auto& root = evictable( f, 1 );
		hideAll( root );
		EXPECT_FALSE( limen::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, limen::stl::string( "shown" ) );
	}
})

// a mesh used as a body's collider is kept whatever created the body
TEST(GraphResidency_AMeshThatABodyOfThePhysicsWorldHasForItsColliderIsNotEvictedWhateverCreatedTheBody, {
	Fixture f;
	auto& root = evictable( f, 1 );
	hideAll( root );
	limen::physics::World world;
	limen::stl::string why;
	EXPECT_TRUE( limen::graph::canEvictMesh( root, 0, &why, &world ) ); // a world with nothing of it

	auto& mesh = f.resources().meshes["crate"];
	mesh.updateDescriptor();
	for ( bool convex : { false, true } ) {
		f.entities.emplace_back();
		auto& other = f.entities.back();
		auto& body = limen::physics::create( world, other, 0.0f );
		limen::physics::initialize( body, mesh, convex );
		EXPECT_FALSE( limen::graph::canEvictMesh( root, 0, &why, &world ) ); EXPECT_EQ( why, limen::stl::string( "mesh body" ) );
		limen::physics::World elsewhere;
		EXPECT_TRUE( limen::graph::canEvictMesh( root, 0, &why, &elsewhere ) );
		// and with the body gone, nothing reads it
		limen::physics::destroy( other );
		EXPECT_TRUE( limen::graph::canEvictMesh( root, 0, &why, &world ) );
	}
})

// world mesh draw levels follow what is near
TEST(GraphWorldDraws_ThereAreDrawsToSayALevelOfWhenTheWorldIsAMeshThatHasAPlaceToBeReadFrom, {
	Fixture f;
	auto& root = evictable( f, 1, false );
	limen::graph::ownModel( root ).world = 0;
	EXPECT_EQ( limen::graph::worldDrawCount( root ), size_t(0) );
	EXPECT_FALSE( limen::graph::setWorldDraws( root, { 0, 0 } ) );
	EXPECT_TRUE( root.getComponent<limen::graph::Streaming>().draws.empty() );
	limen::stl::vector<pod::Vector3f> lo, hi;
	EXPECT_FALSE( limen::graph::worldDrawBoxes( root, lo, hi ) );

	Fixture g;
	auto& cached = evictable( g, 1 ); // from a cache
	EXPECT_EQ( limen::graph::worldDrawCount( cached ), size_t(0) );
	limen::graph::ownModel( cached ).world = 0;
	EXPECT_EQ( limen::graph::worldDrawCount( cached ), size_t(2) );
})

TEST(GraphWorldDraws_TheBoxOfADrawIsWhereTheWorldNodeMakesIt, {
	Fixture f;
	auto& root = evictable( f, 1 );
	limen::graph::ownModel( root ).world = 0;
	auto& primitives = f.resources().primitives["crate"];
	primitives[0].instance.bounds.min = { -1, 0, -1 }; primitives[0].instance.bounds.max = { 1, 2, 1 };
	primitives[1].instance.bounds.min = { 5, 5, 5 }; primitives[1].instance.bounds.max = { 4, 4, 4 };
	primitives[1].instance.bounds.center = { 7, 8, 9 };
	{ limen::description::Builder placed; placed.position( { 10, 0, 0 } ); auto d = std::make_shared<const limen::description::Description>( placed.build() ); auto& model = limen::graph::ownModel( root ); model.descriptions.emplace_back( d ); model.nodes[0].description = d.get(); } // the importer's placement
	limen::stl::vector<pod::Vector3f> lo, hi;
	EXPECT_TRUE( limen::graph::worldDrawBoxes( root, lo, hi ) );
	EXPECT_EQ( lo.size(), size_t(2) ); EXPECT_EQ( hi.size(), size_t(2) );
	if ( lo.size() != 2 ) return;
	EXPECT_NEAR( lo[0].x, 9.0f, 1.0e-5f ); EXPECT_NEAR( hi[0].x, 11.0f, 1.0e-5f ); EXPECT_NEAR( hi[0].y, 2.0f, 1.0e-5f );
	EXPECT_NEAR( lo[1].x, 17.0f, 1.0e-5f ); EXPECT_NEAR( hi[1].x, 17.0f, 1.0e-5f ); EXPECT_NEAR( lo[1].z, 9.0f, 1.0e-5f );
})

TEST(GraphWorldDraws_ALevelThatADrawHasNotIsTheLastItHasAndTheRequestIsAppliedWhenItsHashIsWhatWasLoaded, {
	Fixture f;
	auto& root = evictable( f, 1 );
	limen::graph::ownModel( root ).world = 0;
	auto& primitives = f.resources().primitives["crate"];
	primitives[0].lod.levels[1].indices = 3; primitives[0].lod.levels[2].indices = 0;
	EXPECT_TRUE( limen::graph::worldDrawsApplied( root ) ); // nothing requested

	auto& streams = root.getComponent<limen::graph::Streaming>();
	EXPECT_TRUE( limen::graph::setWorldDraws( root, { 3, 2 } ) );
	EXPECT_EQ( streams.draws.size(), size_t(2) );
	EXPECT_EQ( int( streams.draws[0] ), 1 ); EXPECT_EQ( int( streams.draws[1] ), 0 );
	EXPECT_FALSE( limen::graph::setWorldDraws( root, { 1, 0 } ) ); // the same levels, clamped: not a change
	EXPECT_FALSE( limen::graph::worldDrawsApplied( root ) );
	streams.hash = limen::algo::fnv1a( streams.draws );
	EXPECT_TRUE( limen::graph::worldDrawsApplied( root ) );

	EXPECT_TRUE( limen::graph::setWorldDraws( root, { -1, 0, 3 } ) );
	EXPECT_EQ( streams.draws.size(), size_t(2) );
	EXPECT_EQ( int( streams.draws[0] ), -1 );
	EXPECT_FALSE( limen::graph::worldDrawsApplied( root ) );
})

TEST(GraphWorldDraws_TheDrawsThatAreInMemoryAreThoseWhoseCommandIsNotEmpty, {
	Fixture f;
	auto& root = evictable( f, 1 );
	limen::graph::ownModel( root ).world = 0;
	auto& primitives = f.resources().primitives["crate"];
	for ( auto& primitive : primitives ) primitive.drawCommand.indices = 0; // none in memory
	EXPECT_EQ( limen::graph::worldDrawsResident( root ), size_t(0) );
	primitives[0].drawCommand.indices = 6; primitives[0].drawCommand.vertices = 4;
	EXPECT_EQ( limen::graph::worldDrawsResident( root ), size_t(1) );
	primitives[1].drawCommand.indices = 3;
	EXPECT_EQ( limen::graph::worldDrawsResident( root ), size_t(2) );
})

TEST(GraphResidency_ShowingTheDrawsOfAnEvictedMeshAsksForItAndTheyAreShownWhenItHasCome, {
	Fixture f;
	auto& root = evictable( f, 2 );
	hideAll( root );
	EXPECT_TRUE( limen::graph::evictMesh( root, 0 ) );
	// remembered on the entity's drawable, which a renderer restart keeps
	const auto wanted = [&]{ size_t n = 0; for ( auto& entity : f.entities ) n += entity.getComponent<pod::Drawable>().wanted; return n; };

	// a show request loads the mesh and is remembered, but does not show yet
	EXPECT_FALSE( limen::graph::setHidden( root, limen::graph::modelOf( root ).nodes[0], false ) );
	EXPECT_TRUE( limen::renderer::isHidden( limen::graph::objectOf( root, 0 ) ) );
	EXPECT_TRUE( limen::graph::meshState( root, 0 ) == limen::graph::MESH_LOADING );
	EXPECT_EQ( limen::graph::loadingMeshes( root ), size_t(1) );
	EXPECT_EQ( wanted(), size_t(1) );
	// a hide request withdraws it
	limen::graph::setHidden( root, limen::graph::modelOf( root ).nodes[1], false ); EXPECT_EQ( wanted(), size_t(2) );
	limen::graph::setHidden( root, limen::graph::modelOf( root ).nodes[1], true ); EXPECT_EQ( wanted(), size_t(1) );
	// requesting what is evicted or loading is true, what is here is false
	EXPECT_TRUE( limen::graph::requestMesh( root, 0 ) );

	f.resources().meshes["crate"] = quadOf<uint32_t>();
	graphdetail::meshArrived( root, 0 );
	EXPECT_TRUE( limen::graph::meshState( root, 0 ) == limen::graph::MESH_RESIDENT );
	EXPECT_EQ( limen::graph::evictedMeshes( root ), size_t(0) );
	EXPECT_FALSE( limen::renderer::isHidden( limen::graph::objectOf( root, 0 ) ) );
	EXPECT_TRUE( limen::renderer::isHidden( limen::graph::objectOf( root, 1 ) ) );
	EXPECT_EQ( wanted(), size_t(0) );
	EXPECT_FALSE( limen::graph::requestMesh( root, 0 ) ); // it is here
	// shown, it is not given up
	EXPECT_FALSE( limen::graph::canEvictMesh( root, 0 ) );
})

// its graphic goes once in-flight frames are done; its objects keep their rows and draw again when it is back
TEST(GraphResidency_AGivenUpMeshIsNotDrawnUntilItIsBack, {
	Fixture f;
	auto& root = evictable( f, 2 );
	for ( auto& entity : f.entities ) entity.getComponent<pod::Drawable>().drawn = true; // as a reload leaves them
	hideAll( root );
	EXPECT_TRUE( limen::graph::evictMesh( root, 0 ) );
	for ( auto& entity : f.entities ) EXPECT_FALSE( entity.getComponent<pod::Drawable>().drawn );
	EXPECT_FALSE( limen::renderer::meshDrawn( f.drawn().scene, f.drawn().meshIds["crate"] ) );
	for ( int32_t node = 0; node < (int32_t) limen::graph::modelOf( root ).nodes.size(); ++node ) EXPECT_TRUE( limen::graph::hasObject( root, node ) );
})

// a material's sound for an event: its surface's, else the default surface's, else the engine's sounds/surfaces.json; no wave twice in a row; none
// for an unknown event; on the current scene's registry, the test's entries erased after
TEST(GraphSounds_AMaterialSoundsAsItsSurfaceThenTheDefaults, {
	auto& resources = limen::graph::ofCurrentScene<limen::graph::Resources>();
	auto& surfaces = limen::graph::ofCurrentScene<limen::sound::Surfaces>();
	const limen::stl::string floor = "tests: floor", unset = "tests: unsaid", metal = "tests: metal";
	resources.materials[floor] = pod::Material{};
	resources.materials[unset] = pod::Material{};
	const int32_t floorID = (int32_t) resources.materials.indices[floor], unsetID = (int32_t) resources.materials.indices[unset];
	surfaces.byMaterial[floor] = metal;
	auto& step = surfaces.sounds[metal]["stepleft"];
	step.waves = { "a.wav", "b.wav" };
	step.volume = { 0.5f, 0.5f };
	EXPECT_TRUE( limen::sound::surfaceOf( floorID ) == metal );
	EXPECT_TRUE( limen::sound::surfaceOf( unsetID ) == "default" );
	const auto first = limen::sound::waveOf( floorID, "stepleft" ), second = limen::sound::waveOf( floorID, "stepleft" );
	EXPECT_TRUE( ( first.filename == "a.wav" || first.filename == "b.wav" ) && second.filename != first.filename );
	EXPECT_NEAR( first.volume, 0.5f, 1.0e-6f );
	EXPECT_NEAR( first.pitch, 1.0f, 1.0e-6f );
	EXPECT_TRUE( limen::sound::waveOf( unsetID, "stepleft" ).filename.starts_with( "snd://footstep/" ) ); // the engine's default
	EXPECT_TRUE( limen::sound::waveOf( floorID, "strain" ).filename.empty() );
	surfaces.byMaterial.erase( floor );
	surfaces.sounds.erase( metal );
	resources.materials.erase( floor );
	resources.materials.erase( unset );
})

// a node's description is the same from the import, its folder export and its pack export; what the graph reads of a node, its region and an absolute
// transform, stays its own
#if !LIMEN_ENV_DREAMCAST
TEST_WHEN(Graph_ANodeIsTheSameFromImportExportAndPack, limen::unit_test::writable(), {
	const limen::stl::string base = "user://cache/tests/graph-descriptions";
	limen::io::mkdir( base );
	const auto given = ::graphLayer( R"({ "storage": { "own": true } })" );
	GraphHolder imported;
	limen::graph::ownModel( imported.import ).uri = base + "/model.gltf";
	imported.import.layers = { given };
	imported.import.root = base + "/";
	::plainly( imported.import );
	const char* const nodes[] = {
		R"({ "behaviors": [ "MoverBehavior" ], "mover": { "speed": 2, "distance": 1.5 }, "io": { "name": "door", "id": 7, "links": [ { "relation": "OnOpen", "target": "lamp", "data": { "input": "TurnOn" } } ] },
			"physics": { "type": "obb", "mass": 5, "gravity": [ null, -4, null ] } })",
		R"({ "light": { "power": 3, "color": [ 1, 0.5, 0.25 ] }, "region": { "id": 3, "anchor": [ 0, 1, 0 ] }, "sky": true, "debug": { "parent node transforms": false } })",
		R"({ "assets": [ "./script.lua" ], "zz said to its script": { "value": 1 }, "io": { "name": "scripted" } })",
	};
	for ( const char* text : nodes ) {
		const int32_t index = (int32_t) imported.import.model->nodes.size();
		limen::graph::builderOf( imported.import, limen::graph::ownModel( imported.import ).nodes.emplace_back() ).name( FMT_FORMAT( "node{}", index ) );
		ext::json::Value keys;
		ext::json::decode( keys, limen::stl::string( text ) );
		limen::graph::describeKeys( imported.import, index, keys );
		limen::graph::ownModel( imported.import ).root.children.emplace_back( index );
	}
	limen::graph::describe( imported.import );
	limen::description::load( limen::graph::layersOf( imported.import ), limen::graph::importerTable(), &imported.import.importer );
	const auto absolute = []( const limen::graph::ImportContext& import, size_t i ) { const auto& d = import.model->nodes[i].description; return d && !( d->transformSet & limen::description::Description::REFERENCE ); };
	EXPECT_TRUE( absolute( imported.import, 1 ) );
	const auto regionsOf = []( const limen::graph::ImportContext& import ) { limen::region::Layout layout; limen::description::load( limen::graph::layersOf( import ), limen::region::Layout::properties(), &layout ); return layout.regions; };
	EXPECT_TRUE( regionsOf( imported.import ).size() == 1 && regionsOf( imported.import )[0].node == 1 && regionsOf( imported.import )[0].id == 3 );
	EXPECT_TRUE( ::keysOf( imported.import.model->nodes[1] ).contains( "light" ) && ::keysOf( imported.import.model->nodes[1] ).contains( "sky" ) && !::keysOf( imported.import.model->nodes[1] ).contains( "region" ) );
	const auto folder = ::saved( imported.import );
	imported.import.exporter.pack = true;
	const auto packed = ::saved( imported.import );

	for ( const auto& path : { folder, packed } ) {
		GraphHolder read;
		read.import.layers = { given };
		read.import.root = base + "/";
		limen::graph::load( read.import, path );
		EXPECT_EQ( read.import.model->nodes.size(), imported.import.model->nodes.size() );
		for ( size_t i = 0; i < read.import.model->nodes.size() && i < imported.import.model->nodes.size(); ++i ) {
			const auto& a = imported.import.model->nodes[i].description, & b = read.import.model->nodes[i].description;
			LIMEN_EXPECT_( a && b && limen::description::toStream( *a ) == limen::description::toStream( *b ), "EXPECT", "node {} of {} is another: {} vs {}", i, path,
				a ? ext::json::encode( limen::description::toJson( *a ) ) : "", b ? ext::json::encode( limen::description::toJson( *b ) ) : "" );
			EXPECT_EQ( absolute( read.import, i ), absolute( imported.import, i ) );
		}
		EXPECT_TRUE( regionsOf( read.import ).size() == 1 && regionsOf( read.import )[0].node == 1 );
	}
	const auto& door = *imported.import.model->nodes[0].description;
	EXPECT_EQ( door.id.text(), limen::stl::string( "7" ) );
	EXPECT_EQ( limen::description::json( door.values, "io.name" ).as<limen::stl::string>( "" ), limen::stl::string( "door" ) );
	EXPECT_FALSE( imported.import.model->nodes[2].description->pending.empty() ); // left for its script to declare
})
#endif

// every saved manifest under data/, folder or pack, round-trips: bytes to bytes, JSON to JSON, and its JSON reads and packs as the same bytes
#if !LIMEN_ENV_DREAMCAST
TEST_WHEN(GraphManifest_ASavedGraphsManifestReadsBackTheSameFromEitherForm, limen::unit_test::writable(), {
	const limen::stl::string base = limen::vfs::resolveBase( "data://" );
	limen::stl::vector<limen::stl::string> uris;
	for ( const char* folder : { "scenes", "models" } ) {
		for ( const auto& entry : std::filesystem::recursive_directory_iterator( ( base + folder ).c_str() ) ) {
			if ( !entry.is_regular_file() ) continue;
			const limen::stl::string relative = std::filesystem::relative( entry.path(), base.c_str() ).generic_string().c_str();
			if ( relative.find( "/zz_" ) != limen::stl::string::npos ) continue;
			if ( entry.path().filename() == "graph.json" ) uris.emplace_back( "data://" + relative );
			if ( entry.path().extension() != LIMEN_PACK_SUFFIX ) continue;
			limen::pack::Reader reader;
			if ( reader.open( "data://" + relative ) ) for ( const auto& packed : reader.entries() ) {
				if ( packed.variant.empty() && ( packed.path == "graph.json" || packed.path.ends_with( "/graph.json" ) ) ) uris.emplace_back( "data://" + relative + "/" + packed.path );
			}
		}
	}
	size_t files = 0, packed = 0;
	for ( const auto& uri : uris ) {
		limen::graph::Manifest manifest;
		if ( !limen::graph::readManifest( uri, manifest ) ) continue; // an older export, refused until exported again
		++files;
		if ( limen::vfs::format( uri ) == "native" ) ++packed;
		const auto bytes = manifest.toBytes();
		const auto json = manifest.toJson();
		limen::graph::Manifest fromBytes, fromJson;
		LIMEN_EXPECT_( fromBytes.fromBytes( bytes ) && fromBytes.toBytes() == bytes, "EXPECT", "{}: its bytes made again from what they read as are other bytes", uri );
		const bool readJson = fromJson.fromJson( json );
		const auto again = fromJson.toJson();
		limen::stl::string differs; // the first of its members whose JSON is not read back the same
		for ( const auto& [ key, member ] : json.items() ) if ( differs.empty() && ( !again.contains( key ) || again[key] != member ) ) differs = key;
		LIMEN_EXPECT_( readJson && again == json, "EXPECT", "{}: its JSON made again from what it reads as is other JSON (`{}`)", uri, differs );
		LIMEN_EXPECT_( fromJson.toBytes() == bytes, "EXPECT", "{}: its JSON reads as other bytes", uri );
		limen::stl::vector<uint8_t> converted;
		LIMEN_EXPECT_( limen::pack::encodeJson( "graph.json", json, uri, converted ) && converted == bytes, "EXPECT", "{}: its JSON is not packed as its bytes", uri );
		const auto counts = []( const limen::graph::Manifest& m ) { return limen::stl::vector<size_t>{ m.meshes.size(), m.images.size(), m.nodes.size(), m.primitives.size(), m.bvhs.size(), m.skins.size(), m.colliders.size(), m.animations.size() }; };
		LIMEN_EXPECT_( counts( fromBytes ) == counts( manifest ) && counts( fromJson ) == counts( manifest ), "EXPECT", "{}: its tables read back as others", uri );
	}
	EXPECT_GE( files, (size_t) 1 );
	EXPECT_GE( packed, (size_t) 1 );
})
#endif

// a model is built once and shared by every read of its file into a store with the same shaping settings, each read its own instance
#if !LIMEN_ENV_DREAMCAST
namespace {
	// an export of two nodes and a textured material; probes adds an ambient probe of its own
	limen::stl::string shareable( bool probes = false ) {
		const limen::stl::string base = probes ? "user://cache/tests/graph-share-probes" : "user://cache/tests/graph-share";
		limen::io::mkdir( base );
		GraphHolder written;
		limen::graph::ownModel( written.import ).uri = base + "/model.gltf";
		::plainly( written.import );
		auto& model = limen::graph::ownModel( written.import );
		for ( const char* name : { "base", "lamp" } ) limen::graph::builderOf( written.import, model.nodes.emplace_back() ).name( name );
		model.root.children = { 0, 1 };
		limen::stl::vector<uint8_t> pixels( 4 * 4 * 4, 200 );
		model.images = { "checker" };
		limen::image::load( written.resources().images["checker"].data, pixels, { 4, 4 }, 8, 4 );
		model.textures = { "checker" };
		written.resources().textures["checker"].index = 0;
		model.materials = { "painted" };
		written.resources().materials["painted"].indexAlbedo = 0;
		if ( probes ) { pod::Vector3f cube[6] = {}; limen::graph::ambient::add( written.store->getComponent<pod::AmbientProbes>(), { 0, 1, 0 }, cube, limen::graph::tokenOf( written.import ) ); }
		limen::graph::describe( written.import );
		limen::description::load( limen::graph::layersOf( written.import ), limen::graph::importerTable(), &written.import.importer );
		return ::saved( written.import );
	}
	// a file read into a shared store as an entity reads one: loaded, processed and placed on root, with text as its graph block
	struct SharedRead {
		limen::graph::ImportContext import;
		limen::Object root;
		SharedRead( const std::shared_ptr<limen::Component>& store, const limen::stl::string& path, const char* text, bool sceneLightmaps = true ) {
			ext::json::Value keys;
			ext::json::decode( keys, limen::stl::string( text ) );
			keys["storage"]["own"] = true;
			keys["stream"]["enabled"] = false;
			import.store = store;
			import.sceneLightmaps = sceneLightmaps;
			import.layers = { ::graphLayer( keys ) };
			::describedAs( root, import.layers );
			limen::graph::load( import, path );
			limen::graph::instantiate( import, root );
			limen::graph::place( import, root );
		}
		~SharedRead() {
			for ( auto* child : limen::Entity::container_t( root.getChildren() ) ) { root.removeChild( *child ); delete (limen::Object*) child; }
		}
		const std::shared_ptr<const limen::graph::Model>& model() const { return limen::graph::instanceOf( root )->model; }
		uint32_t token() const { return limen::graph::instanceOf( root )->hold.token; }
	};
	// how many of a model's material, texture and image names a registry holds
	size_t heldOf( const limen::graph::Resources& resources, const limen::graph::Model& model ) {
		size_t held = 0;
		for ( const auto& name : model.materials ) held += resources.materials.map.count( name );
		for ( const auto& name : model.textures ) held += resources.textures.map.count( name );
		for ( const auto& name : model.images ) held += resources.images.map.count( name );
		return held;
	}
}
TEST(GraphShare_TwoReadsOfAFileUnderTheSameKeyInAStoreHoldTheSameModel, {
	const auto path = ::shareable();
	const auto store = std::make_shared<limen::Component>();
	RendererScene drawn( *store );
	SharedRead a( store, path, R"({ "key": "Shared" })" ), b( store, path, R"({ "key": "Shared" })" );
	EXPECT_TRUE( a.model() == b.model() );
	EXPECT_TRUE( a.model()->built && !a.model()->tagged );
	EXPECT_EQ( b.model()->nodes.size(), size_t(2) );
	EXPECT_EQ( b.model()->uri, a.model()->uri );
	// each its own instance and entities
	EXPECT_TRUE( limen::graph::entityOf( a.root, 1 ) && limen::graph::entityOf( b.root, 1 ) && limen::graph::entityOf( a.root, 1 ) != limen::graph::entityOf( b.root, 1 ) );
	EXPECT_EQ( store->getComponent<limen::graph::Resources>().materials.live(), size_t(1) );
})
// whether its scene draws lightmaps is what the load was asked with, not the live scene's: reads asked otherwise are models of their own
TEST(GraphShare_AReadAskedWithoutTheScenesLightmapsIsAModelOfItsOwn, {
	const auto path = ::shareable();
	const auto store = std::make_shared<limen::Component>();
	RendererScene drawn( *store );
	SharedRead lit( store, path, R"({ "key": "Lit" })" ), again( store, path, R"({ "key": "Lit" })" ), unlit( store, path, R"({ "key": "Lit" })", false );
	EXPECT_TRUE( lit.model() == again.model() );
	EXPECT_TRUE( lit.model() != unlit.model() );
})
// a graph's load is asked with what its scene says of lightmaps, read on the main thread as its payload is made (the loader reads no scene); a load
// made with no payload (an export, an icon) builds no model, so it has nothing to ask
TEST_WHEN(GraphShare_AGraphsPayloadCarriesWhatItsSceneSaysOfLightmaps, limen::property::get( limen::scene::current(), "light.lightmaps" ).is_boolean(), {
	const auto path = ::shareable();
	auto& scene = limen::scene::current();
	const auto was = limen::property::get( scene, "light.lightmaps" );
	for ( const bool lightmaps : { false, true } ) {
		EXPECT_EQ( limen::property::set( scene, "light.lightmaps", ext::json::Value( lightmaps ) ), limen::stl::string( "" ) );
		const auto payload = scene.resolveToPayload( path );
		EXPECT_TRUE( payload.type == limen::asset::Type::GRAPH );
		EXPECT_EQ( payload.sceneLightmaps, lightmaps );
	}
	limen::property::set( scene, "light.lightmaps", was );
})
// a page with no `baking.resolution` is the engine unwrapper's, for its baker as for its layout; one that is set is both's
TEST(GraphLightmaps_APageOfNoResolutionIsTheUnwrappersForItsBakerToo, {
	const auto path = ::shareable();
	const auto store = std::make_shared<limen::Component>();
	RendererScene drawn( *store );
	SharedRead unset( store, path, R"({ "key": "Unset" })" ), set( store, path, R"({ "key": "Set", "baking": { "resolution": 512 } })" );
	EXPECT_EQ( unset.model()->lightmaps.page.x, limen::graph::Importer::PAGE );
	EXPECT_EQ( unset.root.getComponent<limen::BakingBehavior::State>().size.x, limen::graph::Importer::PAGE );
	EXPECT_EQ( set.model()->lightmaps.page.x, 512u );
	EXPECT_EQ( set.root.getComponent<limen::BakingBehavior::State>().size.x, 512u );
})
// a shapes file lays its faces out on pages of its `lightmap.size`: its pages are baked at that size, unless the graph's `baking.resolution` says one
TEST_WHEN(GraphLightmaps_AShapesFilesPageIsItsLightmapSizeForItsBakerToo, limen::unit_test::writable(), {
	const limen::stl::string folder = "user://tmp/zz_graph_shapes/", path = folder + "room.shapes";
	limen::vfs::mkdir( folder );
	const limen::stl::string text = R"({ "lightmap": { "size": 256 }, "nodes": [ { "name": "floor", "box": [ 4, 0.2, 4 ], "at": [ 0, 0, 0 ] } ] })";
	limen::vfs::write( path, text.data(), text.size() );
	{
		const auto store = std::make_shared<limen::Component>();
		RendererScene drawn( *store );
		SharedRead own( store, path, R"({ "key": "Own" })" ), set( store, path, R"({ "key": "Set", "baking": { "resolution": 512 } })" );
		EXPECT_EQ( own.model()->lightmaps.page.x, 256u );
		EXPECT_EQ( own.root.getComponent<limen::BakingBehavior::State>().size.x, 256u );
		EXPECT_EQ( set.model()->lightmaps.page.x, 512u );
		EXPECT_EQ( set.root.getComponent<limen::BakingBehavior::State>().size.x, 512u );
	}
	limen::vfs::remove( path );
})
TEST(GraphShare_AReadUnderAnotherKeyOrWithASettingThatShapesTheBuildIsAModelOfItsOwn, {
	const auto path = ::shareable();
	const auto store = std::make_shared<limen::Component>();
	RendererScene drawn( *store );
	SharedRead a( store, path, R"({ "key": "Shared" })" ), other( store, path, R"({ "key": "Other" })" );
	SharedRead simple( store, path, R"({ "key": "Shared", "debug": { "simple": true } })" ), whole( store, path, R"({ "key": "Shared", "renderer": { "minified": false } })" );
	SharedRead faster( store, path, R"({ "key": "Shared", "animations": { "speed": 2 } })" ), culled( store, path, R"({ "key": "Shared", "renderer": { "cull mode": "none" } })" );
	EXPECT_TRUE( other.model() != a.model() );
	EXPECT_TRUE( simple.model() != a.model() );
	EXPECT_TRUE( whole.model() != a.model() && whole.model() != simple.model() );
	EXPECT_TRUE( faster.model() == a.model() ); // instance settings do not shape the model
	EXPECT_TRUE( culled.model() == a.model() );
	EXPECT_TRUE( limen::graph::drawDefaultsOf( culled.root ).cull == limen::renderer::Cull::NONE && limen::graph::drawDefaultsOf( a.root ).cull == limen::renderer::Cull::BACK ); // per instance
	EXPECT_EQ( a.model()->key, limen::stl::string( "Shared" ) );
	EXPECT_EQ( other.model()->key, limen::stl::string( "Other" ) );
})
// a material delta on one instance makes its material its own: another instance of the model, read before or after under the same key, draws with the
// import's (`test GraphShare`)
TEST(GraphShare_AnInstancesMaterialDeltaIsItsOwnMaterial, {
	const auto path = ::shareable();
	const auto store = std::make_shared<limen::Component>();
	const auto& resources = store->getComponent<limen::graph::Resources>();
	RendererScene drawn( *store );
	SharedRead plain( store, path, R"({ "key": "Painted" })" ), painted( store, path, R"({ "key": "Painted", "materials": { "0": { "fRoughness": 0.25 } } })" ), after( store, path, R"({ "key": "Painted" })" );
	const auto& own = painted.model()->materials;
	const auto& shared = plain.model()->materials;
	EXPECT_TRUE( own.size() == 1 && shared.size() == 1 );
	if ( own.size() != 1 || shared.size() != 1 ) return;
	EXPECT_TRUE( own[0] != shared[0] );
	EXPECT_NEAR( resources.materials.map.at( own[0] ).factorRoughness, 0.25f, 1.0e-6f );
	EXPECT_TRUE( resources.materials.map.at( shared[0] ).factorRoughness != 0.25f );
	EXPECT_TRUE( after.model() == plain.model() );
})
TEST(GraphShare_ReleasingTheFirstGraphOfASharedModelKeepsTheSecondsAndReleasingBothGivesThemBack, {
	const auto path = ::shareable();
	const auto store = std::make_shared<limen::Component>();
	const auto& resources = store->getComponent<limen::graph::Resources>();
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
	// its names were released, so the model is rebuilt rather than reused
	SharedRead c( store, path, R"({ "key": "Shared" })" );
	EXPECT_TRUE( c.model() != b.model() );
	EXPECT_EQ( ::heldOf( resources, *c.model() ), size_t(3) );
})
// the scene's player is spawned by the scene's own instance, its map: an instance entering under it, a prop or a map of another file, spawns none
TEST_WHEN(GraphEnter_AnInstanceUnderTheSceneSpawnsNoPlayer, !limen::scene::current().findByName( "Player" ), {
	auto& scene = limen::scene::current();
	auto* root = new limen::Object;
	scene.addChild( *root );
	root->setName( "zz graph spawn bench" );
	root->initialize();
	limen::graph::Staged staged;
	{
		auto& model = limen::graph::ownModel( staged.import );
		model.uri = "zz_graph_spawn";
		model.root.children = { 0 };
		limen::graph::builderOf( staged.import, model.nodes.emplace_back() ).name( "info_player_start" ).position( { 5, 0, 0 } );
	}
	limen::graph::describe( staged.import );
	staged.root = new limen::Object;
	limen::graph::instantiate( staged.import, *staged.root );
	EXPECT_TRUE( limen::graph::enter( *root, staged ) );
	scene.invalidateGraph();
	auto* player = scene.findByName( "Player" );
	EXPECT_TRUE( player == NULL );
	if ( player ) player->queueDeletion();
	root->queueDeletion();
	scene.invalidateGraph();
})
// staging writes nothing of the scene's registry or shared models: the read stays in the import's store until placed, which builds and publishes the model
TEST(GraphShare_AStagedInstanceWritesNothingOfTheScenesUntilItIsPlaced, {
	const auto path = ::shareable();
	auto& resources = limen::graph::ofCurrentScene<limen::graph::Resources>();
	const size_t materials = resources.materials.live();
	limen::graph::Staged staged;
	staged.import.layers = { ::graphLayer( R"({ "key": "Staged", "stream": { "enabled": false } })" ) };
	limen::graph::stage( staged, path );
	EXPECT_TRUE( staged.root && limen::graph::instanceOf( std::as_const( *staged.root ) ) && !staged.root->hasParent() );
	if ( !staged.root ) return;
	EXPECT_EQ( resources.materials.live(), materials );
	EXPECT_EQ( resources.shared.models.count( staged.import.sharedAs ), size_t(0) );
	EXPECT_TRUE( staged.import.store && staged.import.store->getComponent<limen::graph::Resources>().materials.live() == 1 );
	EXPECT_FALSE( staged.import.model->built || staged.import.model->published );
	EXPECT_TRUE( limen::graph::place( staged.import, *staged.root ) );
	EXPECT_EQ( resources.materials.live(), materials + 1 );
	EXPECT_TRUE( staged.import.model->built && staged.import.model->published && !staged.import.store );
	EXPECT_EQ( resources.shared.models.count( staged.import.sharedAs ), size_t(1) );
	EXPECT_TRUE( ::releaseInstance( *staged.root ) );
	EXPECT_EQ( resources.materials.live(), materials );
})
// a shared model is published, another thread's loader may take it, so it is never changed in place: an instance changes an unpublished copy, then in place
TEST(GraphShare_APublishedModelIsChangedOnlyInACopy, {
	const auto path = ::shareable();
	const auto store = std::make_shared<limen::Component>();
	RendererScene drawn( *store );
	SharedRead a( store, path, R"({ "key": "Shared" })" ), b( store, path, R"({ "key": "Shared" })" );
	const auto shared = a.model();
	EXPECT_TRUE( shared->published && b.model() == shared );
	auto& own = limen::graph::ownModel( b.root );
	own.lightmaps.pages = 7;
	EXPECT_TRUE( b.model() != shared && !b.model()->published );
	EXPECT_EQ( shared->lightmaps.pages, 0u );
	EXPECT_TRUE( &limen::graph::ownModel( b.root ) == &own ); // its own now: in place
	EXPECT_EQ( b.model()->nodes.size(), shared->nodes.size() );
})
// what the game removed of an instance stays removed as its asset is read again (reloadAsset: unload, then the new instance enters), never started
TEST(GraphShare_ANodeTheGameRemovedStaysRemovedAsItsAssetIsReadAgain, {
	const auto path = ::shareable();
	auto& scene = limen::scene::current();
	limen::Object* viewer = scene.findByName( "Player" ) ? NULL : new limen::Object; // or the instance spawns the scene's player
	if ( viewer ) { viewer->setName( "Player" ); scene.addChild( *viewer ); scene.invalidateGraph(); }
	auto* root = new limen::Object;
	scene.addChild( *root );
	root->setName( "zz graph removed bench" );
	root->initialize();
	const auto read = [&]{
		limen::graph::Staged staged;
		staged.import.layers = { ::graphLayer( R"({ "key": "Removed", "stream": { "enabled": false } })" ) };
		staged.import.uri = path;
		limen::graph::stage( staged, path );
		return limen::graph::enter( *root, staged );
	};
	EXPECT_TRUE( read() );
	auto* lamp = limen::graph::entityOf( *root, 1 );
	EXPECT_TRUE( lamp != NULL );
	if ( lamp ) lamp->queueDeletion(); // the game takes it out
	EXPECT_TRUE( limen::graph::gone( *root, 1 ) );
	limen::graph::unload( *root );
	EXPECT_TRUE( read() );
	EXPECT_TRUE( limen::graph::gone( *root, 1 ) );
	EXPECT_TRUE( limen::graph::entityOf( *root, 1 ) == NULL );
	EXPECT_TRUE( limen::graph::entityOf( *root, 0 ) != NULL );
	root->queueDeletion();
	if ( viewer ) { viewer->queueDeletion(); scene.invalidateGraph(); }
})
TEST(GraphShare_AModelWhoseBuildPutAmbientProbesUnderItsBuildersTokenIsNotShared, {
	const auto path = ::shareable( true );
	const auto store = std::make_shared<limen::Component>();
	const auto& probes = store->getComponent<pod::AmbientProbes>();
	RendererScene drawn( *store );
	SharedRead a( store, path, R"({ "key": "Lit" })" ), b( store, path, R"({ "key": "Lit" })" );
	EXPECT_TRUE( a.model()->tagged );
	EXPECT_TRUE( a.model() != b.model() );
	EXPECT_EQ( limen::graph::ambient::count( probes, a.token() ), size_t(1) );
	EXPECT_EQ( limen::graph::ambient::count( probes, b.token() ), size_t(1) );
	EXPECT_TRUE( ::releaseInstance( a.root ) );
	EXPECT_EQ( limen::graph::ambient::count( probes, b.token() ), size_t(1) );
})
#endif
