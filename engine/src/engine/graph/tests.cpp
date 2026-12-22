#include <uf/engine/description/description.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/io/io.h>
#include <uf/utils/renderer/backend.h>
#include <uf/engine/gi/static.h>
#include <uf/engine/nav/nav.h>
#include <uf/engine/animation/animator.h>
#include <uf/engine/graph/visibility.h>
#include <uf/engine/graph/residency.h>
#include <uf/engine/graph/spawn.h>
#include <uf/engine/instantiator/instantiator.h>
#include <uf/utils/math/physics/impl.h>
#include <uf/utils/time/time.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/tests/tests.h>
#include <uf/utils/io/vfs.h>
#include <uf/engine/asset/pack.h>
#include <uf/engine/record/entity.h>
#include <filesystem>

#include "graph_internal.h"
#include "../ext/baking/behavior.h"

namespace {
	// a description layer holding only a `graph` block
	std::shared_ptr<const uf::description::Description> graphLayer( const ext::json::Value& graph ) { ext::json::Value keys; keys["graph"] = graph; return uf::description::fromKeys( keys ); }
	std::shared_ptr<const uf::description::Description> graphLayer( const char* text ) { ext::json::Value graph; ext::json::decode( graph, uf::stl::string( text ) ); return graphLayer( graph ); }
	// export settings entities/model.json gives every model
	void plainly( uf::graph::ImportContext& import ) { import.exporter.compression = "none"; }
	// saved at its model's uri with its exporter
	uf::stl::string saved( uf::graph::ImportContext& import ) { return uf::graph::save( import, import.exporter, import.model->uri ); }
	// a node description's keys
	ext::json::Value keysOf( const pod::Node& node ) { auto file = node.description ? uf::description::toJson( *node.description ) : ext::json::Value(); return ext::json::isObject( file ) && file.contains( "metadata" ) ? file["metadata"] : ext::json::object(); }
	// sets an entity's description layers, farthest first; an instance's root reads its tables from them
	void describedAs( uf::Object& root, const uf::stl::vector<std::shared_ptr<const uf::description::Description>>& layers ) {
		auto& origin = root.getComponent<uf::description::Origin>();
		origin = {};
		for ( const auto& layer : layers ) if ( layer ) { origin.over.emplace_back( layer.get() ); origin.own.emplace_back( layer ); }
	}
	// releases the root's instance from its resources
	bool releaseInstance( uf::Object& root ) { auto* instance = uf::graph::instanceOf( root ); return instance && uf::graph::release( *instance ); }
}

#include <deque>
#include <cstring>

// a graph's tables read from its description where their reader is: unset keys default, older keys by new name, names in any case
TEST(GraphTables_AreReadFromItsDescriptionAndWhatItDoesNotSayIsTheirDefault, {
	uf::Object root;
	auto& importer = root.getComponent<uf::graph::Importer>();
	EXPECT_FALSE( uf::graph::skinned( root ) );
	EXPECT_FALSE( uf::graph::drawDefaultsOf( root ).drawArmature );
	EXPECT_TRUE( uf::graph::drawDefaultsOf( root ).render );
	EXPECT_TRUE( importer.lightmap == uf::property::Toggle::AUTO );
	::describedAs( root, { ::graphLayer( R"({ "renderer": { "skinned": true, "cull mode": "FRONT", "front face": "ccw" }, "debug": { "draw": { "armature": true }, "static": true },
		"shaders": { "depth": { "fragment": "/old/depth.spv" } }, "lights": { "lightmap": false, "scale": 2 }, "stream": { "enabled": true, "radius": 0 }, "animations": { "animation": "walk" } })" ) } );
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
	// read again: keys now unset are back to default
	::describedAs( root, { ::graphLayer( R"({ "renderer": { "separate": true } })" ) } );
	graphdetail::readDefaults( root );
	EXPECT_FALSE( uf::graph::skinned( root ) );
	EXPECT_TRUE( draws.separate );
	EXPECT_EQ( draws.shaders.depth, uf::stl::string( "/graph/depth/frag.spv" ) );
	EXPECT_NEAR( lights.scale, 1.0f, 1.0e-6f );
	EXPECT_TRUE( uf::animator::build( root )->rigging.animations.animation.empty() );
})

// an importer's lightmaps off survives the model template; else a graph beside another's bake takes that bake as its own
TEST(GraphTables_AnImportersLightmapsOffIsNotUndoneByTheModelTemplate, {
	uf::graph::ImportContext import;
	uf::description::Builder builder;
	builder.set( "graph.lights.lightmap", uf::property::Toggle::OFF );
	uf::graph::ownModel( import ).imported = std::make_shared<const uf::description::Description>( builder.build() );
	// an entity like dctest's props.json: the template, then its own
	ext::json::Value file;
	ext::json::decode( file, uf::stl::string( R"({ "import": "/model.json", "metadata": { "graph": { "baking": { "enabled": false } } } })" ) );
	const auto entity = std::make_shared<const uf::description::Description>( uf::description::fromJson( file, "scene://dctest/props.json" ) );
	auto chain = entity->chain();
	std::reverse( chain.begin(), chain.end() );
	for ( const auto* layer : chain ) import.layers.emplace_back( layer == entity.get() ? entity : std::shared_ptr<const uf::description::Description>( std::shared_ptr<const uf::description::Description>(), layer ) );
	EXPECT_EQ( uf::description::jsonOf( chain, "graph.baking.shadows" ).as<int>( 0 ), 8192 ); // the template is read
	uf::description::load( uf::graph::layersOf( import ), uf::graph::importerTable(), &import.importer );
	EXPECT_TRUE( import.importer.lightmap == uf::property::Toggle::OFF );
})

// an unspawned model's description is its file's chain, not the template's defaults; dctest's CesiumMan relies on renderer.invert
TEST(GraphTables_AFileThatLoadsAModelSetsWhatItIsReadWith, {
	const uf::stl::string folder = "user://tmp/graph-tables/";
	uf::vfs::mkdir( folder );
	const uf::stl::string text = R"({ "import": "/model.json", "metadata": { "graph": { "renderer": { "invert": false } } } })";
	uf::vfs::write( folder + "animated.json", text.data(), text.size() );
	uf::description::forget( folder + "animated.json" ); // a same-named file read within the same second is cached
	uf::graph::ImportContext import;
	import.layers = uf::graph::descriptionOf( folder + "animated.json" );
	EXPECT_EQ( import.layers.size(), (size_t) 2 ); // the template, then the file
	uf::description::load( uf::graph::layersOf( import ), uf::graph::importerTable(), &import.importer );
	EXPECT_FALSE( import.importer.invert );
	EXPECT_EQ( uf::description::jsonOf( uf::graph::layersOf( import ), "graph.baking.shadows" ).as<int>( 0 ), 8192 ); // the template's
})

// an instance's light defaults are read as its light nodes are made: not set by name afterwards (editor, console, Lua), nor part of its record
TEST(GraphTables_LightDefaultsAreReadAsItsLightsAreMadeAndAreNeitherSetNorRecordedAfter, {
	uf::Object root;
	root.getComponent<uf::graph::Instance>();
	::describedAs( root, { ::graphLayer( R"({ "lights": { "scale": 2 } })" ) } );
	graphdetail::readDefaults( root );
	auto& lights = root.getComponent<uf::graph::LightDefaults>();
	EXPECT_NEAR( lights.scale, 2.0f, 1.0e-6f );
	EXPECT_FALSE( uf::property::set( root, "graph.lights.scale", ext::json::Value( 3.0f ) ).empty() );
	EXPECT_NEAR( lights.scale, 2.0f, 1.0e-6f );
	lights.scale = 3.0f; // as a change after load would leave it
	EXPECT_TRUE( uf::record::captureRoot( root ).kind == uf::record::Kind::PRISTINE );
})

// a toggle: true, false, or "auto", written back as given
TEST(GraphTables_AToggleIsWrittenBackAsGiven, {
	const auto& importer = uf::graph::importerTable();
	uf::graph::Importer read;
	EXPECT_EQ( uf::property::set( importer, &read, "graph.lights.lightmap", ext::json::Value( true ) ), uf::stl::string( "" ) );
	EXPECT_TRUE( uf::property::get( importer, &read, "graph.lights.lightmap" ).as<bool>( false ) );
	EXPECT_EQ( uf::property::set( importer, &read, "graph.stream.enabled", ext::json::Value( "auto" ) ), uf::stl::string( "" ) );
	EXPECT_EQ( uf::property::get( importer, &read, "graph.stream.enabled" ).as<uf::stl::string>( "" ), uf::stl::string( "auto" ) );
	EXPECT_FALSE( uf::property::set( importer, &read, "graph.stream.enabled", ext::json::Value( "sometimes" ) ).empty() );
})

// an entity's graph tables are properties at their paths, set on its instance root, each change rebuilding what depends on it; an export reads the
// entity's description with the changes over it, not the import's
TEST(GraphTables_AnEntitysGraphIsSetByItsPropertysNameAndExportedWithTheChange, {
	uf::Object o;
	{ ext::json::Value keys; ext::json::decode( keys, uf::stl::string( R"({ "graph": { "renderer": { "cull mode": "front" } } })" ) ); uf::description::describe( o, keys ); }
	// an instance root, its tables on it
	o.getComponent<uf::graph::Instance>();
	uf::graph::ownModel( o ).imported = ::graphLayer( R"({ "renderer": { "cull mode": "front" }, "ik": [ { "name": "arm", "joints": [ "a", "b" ] } ] })" ); // the importer's ik
	auto& importer = o.getComponent<uf::graph::Importer>();
	graphdetail::readDefaults( o );
	auto& baker = o.getComponent<ext::BakingBehavior::Metadata>();
	baker.active = true;
	auto& animator = *uf::animator::build( o );
	EXPECT_EQ( animator.rigging.ik.size(), (size_t) 1 ); // the importer's
	animator.rig.stale = false;
	EXPECT_EQ( uf::property::set( o, "graph.debug.draw.armature", ext::json::Value( true ) ), uf::stl::string( "" ) );
	EXPECT_TRUE( uf::graph::drawDefaultsOf( o ).drawArmature );
	EXPECT_EQ( uf::property::get( o, "graph.renderer.cull mode" ).as<uf::stl::string>( "" ), uf::stl::string( "front" ) );
	EXPECT_EQ( uf::property::set( o, "graph.animations.speed", ext::json::Value( 2.0 ) ), uf::stl::string( "" ) );
	EXPECT_NEAR( animator.rigging.animations.speed, 2.0f, 1.0e-6f );
	EXPECT_FALSE( animator.rig.stale ); // playback, not the rig
	EXPECT_EQ( uf::property::set( o, "graph.ik", ext::json::Value() ), uf::stl::string( "" ) ); // default: none
	EXPECT_TRUE( animator.rig.stale );
	EXPECT_FALSE( uf::property::set( o, "graph.renderer.cull mode", ext::json::Value( "sideways" ) ).empty() );
	EXPECT_FALSE( uf::property::set( o, "graph.lights.scale", ext::json::Value( 3.0 ) ).empty() ); // read as its lights are made: load-only
	EXPECT_EQ( uf::property::set( o, "graph.baking.enabled", ext::json::Value( false ) ), uf::stl::string( "" ) );
	EXPECT_FALSE( baker.active ); // follows the new setting
	ext::json::Value grid; for ( const uint32_t cells : { 2u, 1u, 2u } ) grid.emplace_back( cells );
	EXPECT_EQ( uf::property::set( o, "graph.grid.size", grid ), uf::stl::string( "" ) );
	EXPECT_EQ( importer.grid.size.x, 2u );
	EXPECT_TRUE( ext::json::isNull( uf::property::get( o, "graph.player" ) ) ); // read off its layers on enter: no table of the root's
	baker.root = "user://elsewhere"; // derived from the graph's folder, never written

	uf::stl::vector<const uf::description::Description*> layers;
	const auto described = uf::graph::descriptionOf( o );
	for ( const auto& layer : described ) layers.emplace_back( layer.get() );
	EXPECT_TRUE( uf::description::jsonOf( layers, "graph.debug.draw.armature" ).as<bool>( false ) );
	EXPECT_NEAR( uf::description::jsonOf( layers, "graph.animations.speed" ).as<float>( 0.0f ), 2.0f, 1.0e-6f );
	EXPECT_EQ( uf::description::jsonOf( layers, "graph.renderer.cull mode" ).as<uf::stl::string>( "" ), uf::stl::string( "front" ) );
	const auto ik = uf::description::jsonOf( layers, "graph.ik" );
	EXPECT_TRUE( ext::json::isArray( ik ) && ik.empty() ); // cleared, written as empty
	EXPECT_TRUE( ext::json::isNull( uf::description::jsonOf( layers, "graph.lights.scale" ) ) );
	EXPECT_FALSE( uf::description::jsonOf( layers, "graph.baking.enabled" ).as<bool>( true ) );
	auto cells = uf::description::jsonOf( layers, "graph.grid.size" );
	EXPECT_TRUE( ext::json::isArray( cells ) && cells.size() == 3 && cells[0].as<uint32_t>( 0 ) == 2u );
	EXPECT_TRUE( ext::json::isNull( uf::description::jsonOf( layers, "graph.baking.root" ) ) ); // derived, not written
})

// a name in two tables is set in one: on a model-loading entity, front face, cull mode and fragment shader are its model's draw defaults, elsewhere the
// overrides; baking.resolution is the importer's alone, the page its model was laid out at
TEST(GraphTables_ANameTwoOfAnEntitysTablesHaveIsSetInOne, {
	uf::Object entity;
	{ ext::json::Value keys; ext::json::decode( keys, uf::stl::string( R"({ "system": { "assets": [ "test://tables/model.glb" ] } })" ) ); uf::description::describe( entity, keys ); }
	EXPECT_TRUE( uf::drawable::loadsModel( entity ) );
	auto& overrides = entity.getComponent<pod::Drawable>().overrides;
	// the root of the model it loads, the instance's tables on it
	entity.getComponent<uf::graph::Instance>();
	auto& importer = entity.getComponent<uf::graph::Importer>();
	graphdetail::readDefaults( entity );
	entity.getComponent<ext::BakingBehavior::Metadata>();
	EXPECT_EQ( uf::property::set( entity, "graph.renderer.cull mode", ext::json::Value( "none" ) ), uf::stl::string( "" ) );
	EXPECT_TRUE( uf::graph::drawDefaultsOf( entity ).cull == uf::renderer::Cull::NONE );
	EXPECT_EQ( (int) overrides.cull, 0xFF );
	EXPECT_TRUE( uf::property::find( entity, "graph.renderer.front face" ).binding->table == &uf::graph::DrawDefaults::properties() );
	ext::json::Value red; for ( const float c : { 1.0f, 0.0f, 0.0f, 1.0f } ) red.emplace_back( c );
	EXPECT_EQ( uf::property::set( entity, "color", red ), uf::stl::string( "" ) ); // a name only the overrides have
	EXPECT_NEAR( overrides.color.y, 0.0f, 0.0f );
	ext::json::Value page; for ( const uint32_t texels : { 512u, 512u } ) page.emplace_back( texels );
	EXPECT_EQ( uf::property::set( entity, "graph.baking.resolution", page ), uf::stl::string( "" ) );
	EXPECT_EQ( importer.page.x, 512u );
	EXPECT_TRUE( uf::property::find( entity, "graph.baking.resolution" ).binding->table == &uf::graph::importerTable() );

	uf::Object plain; // loads no model: its own overrides
	auto& own = plain.getComponent<pod::Drawable>().overrides;
	EXPECT_FALSE( uf::drawable::loadsModel( plain ) );
	EXPECT_EQ( uf::property::set( plain, "graph.renderer.cull mode", ext::json::Value( "front" ) ), uf::stl::string( "" ) );
	EXPECT_EQ( (int) own.cull, (int) uf::renderer::Cull::FRONT );
	EXPECT_TRUE( uf::property::find( plain, "graph.renderer.cull mode" ).binding->table == &pod::Drawable::Overrides::ofDefaults() );
})

namespace {
	// an import with its own store, which ofHolder finds; the store may be shared with another import
	struct GraphHolder {
		uf::graph::ImportContext import;
		std::shared_ptr<uf::Component> store;
		GraphHolder() { uf::graph::storeOf( import ); store = import.store; }
		uf::graph::Resources& resources() { return store->getComponent<uf::graph::Resources>(); }
		// an instance of its model on root, held in its store; node entities are left to the test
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

	// a holder's renderer scene, destroyed with it
	struct RendererScene {
		uf::Component& holder;
		RendererScene( uf::Component& h ) : holder( h ) { uf::graph::initialize( holder.getComponent<uf::graph::Drawn>() ); }
		~RendererScene() { uf::graph::destroy( holder ); }
	};
	// a renderer object with that many joints, on its own mesh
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

// a skinned root sleeps: the scene animates it in uf::animator::tick
TEST(GraphIdle_AStreamedGraphKeepsTickingASkinnedOneNeedNot, {
	{
		uf::Object o;
		GraphHolder holder;
		o.getComponent<uf::graph::DrawDefaults>().skinned = true;
		holder.on( o );
		settle( o );
		uf::ObjectBehavior::tick( o );
		EXPECT_TRUE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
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

// posed skins and players beside the queue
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
			uf::graph::describe( holder.import ); // builders to node descriptions, where the Animator places joints
			holder.on( root );
			root.getComponent<uf::graph::DrawDefaults>().skinned = true;
			uf::graph::setEntity( root, 0, &body ); body.getComponent<pod::Drawable>().object = ::skinnedObject( *holder.store, 2 );
		}
		uf::Object body; // the skinned node's entity; its drawable's object receives the joints
		// where a point goes through the joint
		pod::Vector3f through( size_t joint, const pod::Vector3f& point ) {
			const auto joints = ::jointsOf( *holder.store );
			return joint < joints.size() ? uf::matrix::multiply<float>( joints[joint], point, 1.0f ) : pod::Vector3f{ 1.0e9f, 1.0e9f, 1.0e9f };
		}
		// the instance root; its Animator plays clips
		uf::Object root;
		uf::Animator& animator() { return *uf::animator::build( root ); }
	};
}

TEST(GraphPose_ASkinThatIsNotPosedIsInItsBindPose, {
	Creature c;
	auto& animator = c.animator();
	uf::animator::pose( &animator, 2 ).orientation = { 0, 0, std::sqrt( 0.5f ), std::sqrt( 0.5f ) };
	uf::animator::update( c.root, 0.0f );
	auto point = c.through( 1, { 0, 2, 0 } );
	EXPECT_NEAR( point.x, 0.0f, 1.0e-4f ); EXPECT_NEAR( point.y, 2.0f, 1.0e-4f );
})

TEST(GraphPose_APosedSkinMakesItsJointsOnceAndAgainWhenToldItMoved, {
	Creature c;
	c.skin->posed = true;
	auto& animator = c.animator();
	uf::animator::pose( &animator, 2 ).orientation = { 0, 0, std::sqrt( 0.5f ), std::sqrt( 0.5f ) }; // a quarter turn about z
	uf::animator::update( c.root, 0.0f );
	auto point = c.through( 1, { 0, 2, 0 } );
	EXPECT_NEAR( point.x, -1.0f, 1.0e-4f ); EXPECT_NEAR( point.y, 1.0f, 1.0e-4f );
	EXPECT_TRUE( animator.skinned[0].sent != 0 );

	// sent: the joints are not recomputed for a node turned back
	uf::animator::pose( &animator, 2 ).orientation = { 0, 0, 0, 1 };
	uf::animator::update( c.root, 0.0f );
	point = c.through( 1, { 0, 2, 0 } );
	EXPECT_NEAR( point.x, -1.0f, 1.0e-4f );

	// until it is told
	animator.skinned[0].sent = 0;
	uf::animator::update( c.root, 0.0f );
	point = c.through( 1, { 0, 2, 0 } );
	EXPECT_NEAR( point.x, 0.0f, 1.0e-4f ); EXPECT_NEAR( point.y, 2.0f, 1.0e-4f );
})

// a posed skin's joints are given to each instance's object: a second instance of the model, its skin the same, is posed too
TEST(GraphPose_EachInstanceOfAPosedSkinIsGivenItsJoints, {
	Creature a, b;
	b.root.getComponent<uf::graph::Instance>().hold.home = a.holder.store.get(); // both in a's store: one skin
	b.root.getComponent<uf::graph::Instance>().hold.alive = a.holder.resources().mutex;
	a.skin->posed = true;
	for ( auto* c : { &a, &b } ) {
		auto& animator = c->animator();
		uf::animator::pose( &animator, 2 ).orientation = { 0, 0, std::sqrt( 0.5f ), std::sqrt( 0.5f ) }; // a quarter turn about z
		uf::animator::update( c->root, 0.0f );
		const auto point = c->through( 1, { 0, 2, 0 } );
		EXPECT_NEAR( point.x, -1.0f, 1.0e-4f ); EXPECT_NEAR( point.y, 1.0f, 1.0e-4f );
	}
})

TEST(GraphAnimation_GraphsThatPlayTheSameAnimationEachGoThroughItAtItsOwnTimeAndNotAsManyTimesAsFast, {
	Creature a, b;
	a.holder.resources().skins = b.holder.resources().skins;
	b.root.getComponent<uf::graph::Instance>().hold.home = a.holder.store.get(); // both in a's store
	b.root.getComponent<uf::graph::Instance>().hold.alive = a.holder.resources().mutex;
	auto& animation = a.holder.resources().animations["clip"];
	animation.name = "clip"; animation.end = 1.0f;
	auto& sampler = animation.samplers.emplace_back();
	sampler.interpolator = "LINEAR"; sampler.inputs = { 0.0f, 1.0f };
	sampler.outputs = { pod::Vector4f{ 0, 0, 0, 1 }, pod::Vector4f{ 0, 0, std::sqrt( 0.5f ), std::sqrt( 0.5f ) } };
	auto& channel = animation.channels.emplace_back();
	channel.path = "rotation"; channel.node = 2; channel.sampler = 0;
	for ( auto* creature : { &a, &b } ) { uf::graph::ownModel( creature->root ).animations.emplace_back( "clip" ); creature->animator().sequence.emplace( "clip" ); }
	for ( int i = 0; i < 15; ++i ) { uf::animator::update( a.root, 1.0f / 60.0f ); uf::animator::update( b.root, 1.0f / 60.0f ); }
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
	auto& player = model.players.emplace_back();
	player.name = "clip"; player.skin = 0; player.loop = true;
	auto& animator = c.animator();
	const auto turned = [&]() { return uf::animator::pose( &animator, 2 ).orientation.z; };

	// half way: an eighth of a turn, and the joints follow it
	uf::animator::update( c.root, 0.5f );
	EXPECT_NEAR( turned(), std::sin( 0.125f * 3.14159265f ), 1.0e-3f ); // a turn of 45 degrees: sin of half of it
	auto point = c.through( 1, { 0, 2, 0 } );
	EXPECT_NEAR( point.x, -std::sqrt( 0.5f ), 1.0e-3f ); EXPECT_NEAR( point.y, 1.0f + std::sqrt( 0.5f ), 1.0e-3f );

	// 1.25 s in: looped, a quarter of the way along
	uf::animator::update( c.root, 0.75f );
	EXPECT_NEAR( turned(), std::sin( 0.0625f * 3.14159265f ), 1.0e-3f );

	// one that does not loop stays at its end
	animator.players[0].loop = false;
	uf::animator::update( c.root, 5.0f );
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
	uf::graph::describe( import ); // builders to node descriptions, where the Animator places joints
	uf::Object body, root;
	holder.on( root );
	root.getComponent<uf::graph::DrawDefaults>().skinned = true;
	uf::graph::setEntity( root, 0, &body ); body.getComponent<pod::Drawable>().object = ::skinnedObject( *holder.store, count - 1 );
	uf::animator::build( root )->sequence.emplace( "none" ); // a playing clip poses it
	holder.resources().animations["none"].end = 1.0f;
	uf::animator::update( root, 0.0f );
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
	// 112 bytes a material, caches from before masks: no masks, no mask texture
	constexpr size_t masked = 112;
	static_assert( offsetof( pod::Material, indexMask ) == masked, "a material's masks are after what a cache before them has" );
	a.indexMask = 4; a.maskTint = pod::Material::Mask::G;
	materials = uf::graph::unpackMaterials( whole.data(), masked, 1 );
	EXPECT_TRUE( materials.size() == 1 && materials[0].indexTransmission == 5 && materials[0].indexMask == -1 && materials[0].maskTint == pod::Material::Mask::NONE && materials[0].maskGlow == pod::Material::Mask::NONE );
	// 128 bytes, caches from before blend: none
	constexpr size_t blended = 128;
	static_assert( offsetof( pod::Material, indexBlendAlbedo ) == blended, "a material's blend is after what a cache before it has" );
	a.indexBlendAlbedo = 9;
	std::memcpy( whole.data(), &a, sizeof(pod::Material) );
	materials = uf::graph::unpackMaterials( whole.data(), blended, 1 );
	EXPECT_TRUE( materials.size() == 1 && materials[0].indexMask == 4 && materials[0].maskTint == pod::Material::Mask::G && materials[0].indexBlendAlbedo == -1 && materials[0].maskBlend == pod::Material::Mask::NONE );
})

// a keyed model's parts are read back from its export under the names its source has, once keyed, and an image's wrap with them, as JSON and bytes;
// a part its source left without the key (a game's material path, shared by what uses it) is read as it is, under any reader's key
#if !UF_ENV_DREAMCAST
TEST(GraphExport_AKeyedModelsPartsAreReadBackUnderTheirOwnNames, {
	const uf::stl::string base = "user://cache/tests/graph-keyed"; // overwritten each run
	uf::io::mkdir( base );
	GraphHolder written;
	auto& model = uf::graph::ownModel( written.import );
	model.uri = base + "/model.gltf";
	model.key = "Man";
	::plainly( written.import );
	uf::stl::vector<uint8_t> pixels( 4 * 4 * 4, 200 );
	model.images = { "Man:skin", "Man:tiles", "models/shared/coat" };
	for ( const auto& key : model.images ) uf::image::load( written.resources().images[key].data, pixels, { 4, 4 }, 8, 4 );
	written.resources().images["Man:tiles"].desc.address = uf::renderer::TextureAddress::CLAMP_TO_EDGE;
	written.resources().images["Man:tiles"].filter = (uint8_t) uf::renderer::TextureFilter::NEAREST; // a sampler's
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
		uf::graph::load( read.import, path );
		EXPECT_TRUE( read.import.model->images == model.images );
		EXPECT_TRUE( read.import.model->textures == model.textures );
		EXPECT_TRUE( read.import.model->materials == model.materials );
		const auto& images = read.resources().images.map;
		EXPECT_TRUE( images.count( "Man:tiles" ) && images.at( "Man:tiles" ).desc.address == uf::renderer::TextureAddress::CLAMP_TO_EDGE );
		EXPECT_TRUE( images.count( "Man:skin" ) && images.at( "Man:skin" ).desc.address == uf::renderer::TextureAddress::REPEAT );
		EXPECT_TRUE( images.count( "Man:tiles" ) && images.at( "Man:tiles" ).filter == (uint8_t) uf::renderer::TextureFilter::NEAREST );
		EXPECT_TRUE( images.count( "Man:skin" ) && images.at( "Man:skin" ).filter == 0xFF );
		// another reader's key: its own parts under it, the shared one as it is
		GraphHolder other;
		other.import.layers = { ::graphLayer( R"({ "key": "Woman", "storage": { "own": true } })" ) };
		uf::graph::load( other.import, path );
		EXPECT_TRUE( other.import.model->materials == ( uf::stl::vector<uf::stl::string>{ "Woman:body", "models/shared/coat" } ) );
		EXPECT_TRUE( other.import.model->textures == ( uf::stl::vector<uf::stl::string>{ "Woman:skin", "models/shared/coat" } ) );
		EXPECT_TRUE( other.import.model->images == ( uf::stl::vector<uf::stl::string>{ "Woman:skin", "Woman:tiles", "models/shared/coat" } ) );
	}
})

// an export keeps its import description, not its loader's, and read back with the loader's its importer and draw defaults are the same
TEST(GraphTables_AnExportKeepsItsImportDescriptionAndIsReadBackTheSame, {
	const uf::stl::string base = "user://cache/tests/graph-settings";
	uf::io::mkdir( base );
	const auto given = ::graphLayer( R"({ "key": "Model", "storage": { "own": true }, "renderer": { "skinned": true, "cull mode": "front" }, "animations": { "animation": "walk", "speed": 2 },
		"shaders": { "depth": { "fragment": "/old/depth.spv" } }, "stream": { "enabled": false } })" ); // the loading entity's
	GraphHolder written;
	uf::graph::ownModel( written.import ).uri = base + "/model.gltf";
	written.import.layers = { given };
	// the import description, under the loader's
	uf::graph::ownModel( written.import ).imported = ::graphLayer( R"({ "ik": [ { "name": "arm", "joints": [ "shoulder", "elbow" ] } ], "renderer": { "cull mode": "none" }, "lights": { "lightmap": false }, "baking": { "enabled": false } })" );
	uf::description::load( uf::graph::layersOf( written.import ), uf::graph::importerTable(), &written.import.importer );
	uf::graph::ownModel( written.import ).key = written.import.importer.key;
	::plainly( written.import );
	const auto path = ::saved( written.import );

	uf::Serializer exported;
	exported.readFromFile( path );
	auto& imported = exported["imported"]["metadata"]["graph"];
	EXPECT_TRUE( ext::json::isArray( imported["ik"] ) && imported["ik"].size() == 1 );
	EXPECT_EQ( imported["renderer"]["cull mode"].as<uf::stl::string>( "" ), uf::stl::string( "none" ) );
	EXPECT_FALSE( imported["lights"]["lightmap"].as<bool>( true ) );
	EXPECT_FALSE( imported["renderer"].contains( "skinned" ) ); // the loader's
	EXPECT_FALSE( imported.contains( "animations" ) );

	GraphHolder read;
	read.import.layers = { given };
	uf::graph::load( read.import, path );
	// each table as the instance reads it off its layers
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
	EXPECT_TRUE( is.cull == uf::renderer::Cull::FRONT ); // the loader's, over the import's
	EXPECT_EQ( read.import.model->key, uf::stl::string( "Model" ) );
	EXPECT_TRUE( read.import.importer.lightmap == uf::property::Toggle::OFF ); // the import's, from the export
})
#endif
// a node's delta by ID, `nodes.<id>` or n<index>, applies over the import: keys by property, its transform, or ignore skips it
TEST(GraphDeltas_ANodeIsBuiltWithItsDeltaByItsId, {
	GraphHolder held;
	auto& import = held.import;
	uf::graph::ownModel( import ).uri = "deltas";
	for ( const char* name : { "crate", "crate", "wall", "gone" } ) uf::graph::builderOf( import, uf::graph::ownModel( import ).nodes.emplace_back() ).name( name );
	uf::graph::builderOf( import, import.model->nodes[0] ).set( "physics.type", uf::stl::string( "obb" ) ).set( "physics.mass", 10.0f ); // the importer's
	uf::graph::describe( import );
	// the instance root, whose description holds the deltas
	uf::Object parent;
	held.on( parent );
	::describedAs( parent, { ::graphLayer( R"({ "nodes": { "n0": { "metadata": { "physics": { "mass": 5 } }, "transform": { "position": [ 1, 2, 3 ] } }, "n3": { "ignore": true } } })" ) } );
	for ( int32_t i = 0; i < (int32_t) import.model->nodes.size(); ++i ) uf::graph::makeSubtree( parent, i, parent );
	const auto entity = [&]( int32_t i ) { return uf::graph::entityOf( parent, i ); };
	const auto valueOf = [&]( int32_t i, const char* name ) -> ext::json::Value { return entity( i ) ? uf::description::jsonOf( *entity( i ), name ) : ext::json::Value(); };
	EXPECT_TRUE( entity( 0 ) && entity( 1 ) && entity( 2 ) );
	EXPECT_TRUE( entity( 3 ) == NULL ); // ignored
	if ( entity( 0 ) && entity( 1 ) && entity( 2 ) ) {
		EXPECT_EQ( valueOf( 0, "physics.type" ).as<uf::stl::string>( "" ), uf::stl::string( "obb" ) );
		EXPECT_NEAR( valueOf( 0, "physics.mass" ).as<float>( 0 ), 5.0f, 1.0e-6f ); // the delta's, over the importer's
		EXPECT_NEAR( entity( 0 )->getComponent<pod::Transform<>>().position.y, 2.0f, 1.0e-6f );
		EXPECT_TRUE( ext::json::isNull( valueOf( 1, "physics.mass" ) ) ); // unset
	}
	for ( auto* child : uf::Entity::container_t( parent.getChildren() ) ) { parent.removeChild( *child ); delete (uf::Object*) child; }
})

TEST(GraphDeltas_AMaterialDeltaAppliesOverTheMaterial, {
	uf::graph::Resources resources;
	resources.textures["tex"].index = 3;
	pod::Material material;
	material.factorRoughness = 0.5f;
	material.colorBase = { 1, 1, 1, 1 };
	// read as a description's graph.materials.0
	const auto delta = []( const char* text ) {
		ext::json::Value graph;
		ext::json::decode( graph["materials"]["0"], uf::stl::string( text ) );
		const auto layer = ::graphLayer( graph );
		uf::graph::Importer importer;
		uf::description::load( { layer.get() }, uf::graph::importerTable(), &importer );
		return importer.parts.materials["0"];
	};
	uf::graph::applyMaterial( material, delta( R"({ "emissive": [ 2, 3, 4, 1 ], "fMetallic": 0.25, "modeAlpha": "blend", "iAlbedo": "tex", "iNormal": 5, "unknown": 1 })" ), resources );
	EXPECT_NEAR( material.colorEmissive.y, 3.0f, 1.0e-6f );
	EXPECT_NEAR( material.factorMetallic, 0.25f, 1.0e-6f );
	EXPECT_NEAR( material.factorRoughness, 0.5f, 1.0e-6f ); // unset: unchanged
	EXPECT_NEAR( material.colorBase.x, 1.0f, 1.0e-6f );
	EXPECT_TRUE( material.modeAlpha == pod::Material::AlphaMode::BLEND );
	EXPECT_TRUE( material.indexAlbedo == 3 && material.indexNormal == 5 );
	uf::graph::applyMaterial( material, delta( R"({ "modeAlpha": 2 })" ), resources );
	EXPECT_TRUE( material.modeAlpha == pod::Material::AlphaMode::MASK );
	uf::graph::applyMaterial( material, uf::graph::Importer::Material{}, resources ); // empty: unchanged
	EXPECT_TRUE( material.modeAlpha == pod::Material::AlphaMode::MASK );
	// mask and transmission textures by key like the others; mask channels by name or number
	uf::graph::applyMaterial( material, delta( R"({ "iMask": "tex", "iTransmission": "tex", "iBlendAlbedo": "tex", "mTint": "mask.g", "mReflection": "albedo.a", "mGlow": 4, "mBlend": "mask.b" })" ), resources );
	EXPECT_TRUE( material.indexMask == 3 && material.indexTransmission == 3 && material.indexBlendAlbedo == 3 && material.maskBlend == pod::Material::Mask::B );
	EXPECT_TRUE( material.maskTint == pod::Material::Mask::G && material.maskReflection == pod::Material::Mask::ALBEDO_A && material.maskGlow == pod::Material::Mask::A );
	uf::graph::applyMaterial( material, delta( R"({ "mTint": "elsewhere" })" ), resources );
	EXPECT_TRUE( material.maskTint == pod::Material::Mask::G ); // unknown name: unchanged
	EXPECT_TRUE( uf::graph::maskFrom( uf::graph::maskName( pod::Material::Mask::NORMAL_A ) ) == pod::Material::Mask::NORMAL_A );
})

// deltas by ID, nodes and materials, stay with the loader, not the export, and apply again on read; the importer's node extras are exported
#if !UF_ENV_DREAMCAST
TEST(GraphDeltas_AnExportLeavesDeltasByIDToItsLoaderAndIsReadBackTheSame, {
	const uf::stl::string base = "user://cache/tests/graph-deltas";
	uf::io::mkdir( base );
	ext::json::Value given; // the loading entity's
	ext::json::decode( given, uf::stl::string( R"({ "storage": { "own": true }, "nodes": { "n1": { "metadata": { "physics": { "type": "sphere", "radius": 0.5 } }, "transform": { "position": [ 0, 1, 0 ] } } },
		"materials": { "0": { "emissive": [ 1, 2, 3, 1 ] } } })" ) );
	GraphHolder written;
	uf::graph::ownModel( written.import ).uri = base + "/model.gltf";
	written.import.layers = { ::graphLayer( given ) };
	for ( const char* name : { "box", "ball" } ) uf::graph::builderOf( written.import, uf::graph::ownModel( written.import ).nodes.emplace_back() ).name( name );
	uf::graph::builderOf( written.import, written.import.model->nodes[0] ).set( "physics.type", uf::stl::string( "obb" ) ); // the importer's extras
	uf::graph::describe( written.import );
	uf::description::load( uf::graph::layersOf( written.import ), uf::graph::importerTable(), &written.import.importer );
	::plainly( written.import );
	const auto path = ::saved( written.import );

	uf::Serializer exported;
	exported.readFromFile( path );
	EXPECT_FALSE( exported.contains( "imported" ) ); // no import description
	EXPECT_FALSE( exported["nodes"][1]["description"]["transform"]["position"][1].as<float>( 0 ) == 1.0f ); // the importer's position, not the delta's

	GraphHolder read;
	read.import.layers = { ::graphLayer( given ) };
	uf::graph::load( read.import, path );
	EXPECT_EQ( read.import.model->nodes.size(), size_t(2) );
	if ( read.import.model->nodes.size() != 2 ) return;
	EXPECT_EQ( ::keysOf( read.import.model->nodes[0] )["physics"]["type"].as<uf::stl::string>( "" ), uf::stl::string( "obb" ) );
	// the instance root carries the loader's description, which its nodes are built with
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

// the importer is read from the description once per import: unwrap true, false or "meshes", older "tagged" or unset the same; optimize true, an object,
// or not; a two-number baking resolution is the page; a Source model's sequences all, one or a list
TEST(GraphImport_TheImporterIsReadFromItsDescriptionInItsOlderFormsToo, {
	const auto of = []( const char* text ) { const auto layer = ::graphLayer( text ); uf::graph::Importer importer; uf::description::load( { layer.get() }, uf::graph::importerTable(), &importer ); return importer; };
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
	EXPECT_TRUE( read.xatlas.rotateCharts ); // unset: xatlas's default
	EXPECT_TRUE( !read.sanitizer.windingOrder && read.sanitizer.normals && !read.sanitizer.tangents );
	EXPECT_TRUE( !read.grid.clip && read.grid.cleanup );
	EXPECT_NEAR( read.grid.epsilon, 0.001f, 1.0e-9f );
	EXPECT_TRUE( read.print.meshes && !read.print.images );
	EXPECT_FALSE( read.parented );
	EXPECT_TRUE( read.valve.lod == 2 && read.valve.body == 1 && read.valve.skin == 3 );
	EXPECT_NEAR( read.valve.scale, 0.5f, 1.0e-6f );
	EXPECT_TRUE( read.valve.chunkTriangles == 100u );
	EXPECT_FALSE( read.dark.idle );
	EXPECT_TRUE( uf::property::isUnset( of( R"({})" ).valve.scale ) ); // the game's
	EXPECT_TRUE( of( R"({ "valve": { "animations": true } })" ).valve.animations );
	EXPECT_TRUE( of( R"({ "valve": { "animations": "idle" } })" ).valve.sequences == uf::stl::vector<uf::stl::string>{ "idle" } );
	const auto listed = of( R"({ "valve": { "animations": [ "walk", "run" ] } })" ).valve;
	EXPECT_TRUE( !listed.animations && listed.sequences.size() == 2 && listed.sequences[1] == "run" );
})

// the exporter is read from the description's exporter block, compression true or false meaning auto or none; a scene's is the same table, its
// non-default values written over a graph's
TEST(GraphExport_TheExporterIsReadFromItsDescriptionAndAScenesIsTheSameTable, {
	const auto exporterOf = []( const char* text ) { const auto layer = ::graphLayer( text ); uf::graph::Exporter exporter; uf::description::load( { layer.get() }, uf::graph::exporterTable(), &exporter ); return exporter; };
	const auto exporter = exporterOf( R"({ "exporter": { "enabled": true, "path": "out/model", "pack": true, "everything": false, "shared": "tex://shared",
		"compression": false, "strips": false, "target": "pc" } })" );
	EXPECT_TRUE( exporter.enabled && exporter.pack && !exporter.strips );
	EXPECT_EQ( exporter.path, uf::stl::string( "out/model" ) );
	EXPECT_FALSE( exporter.everything );
	EXPECT_EQ( exporter.shared, uf::stl::string( "tex://shared" ) );
	EXPECT_EQ( exporter.compression, uf::stl::string( "none" ) );
	EXPECT_EQ( exporter.target, uf::stl::string( "pc" ) );
	EXPECT_EQ( exporterOf( R"({ "exporter": { "compression": true } })" ).compression, uf::stl::string( "auto" ) );
	const auto none = exporterOf( R"({})" );
	EXPECT_TRUE( !none.enabled && !none.pack && none.strips && none.everything && none.shared == "data://" && none.target == "both" );
	// a scene's settings, saved as a delta over a graph's
	uf::graph::Exporter scene;
	EXPECT_EQ( uf::property::set( uf::graph::Exporter::properties(), &scene, "exporter.everything", ext::json::Value( false ) ), uf::stl::string( "" ) );
	EXPECT_FALSE( uf::property::set( uf::graph::Exporter::properties(), &scene, "exporter.target", ext::json::Value( "nowhere" ) ).empty() );
	ext::json::Value out;
	uf::property::save( uf::graph::Exporter::properties(), &scene, out );
	EXPECT_TRUE( out["exporter"].size() == 1 && out["exporter"]["everything"].is<bool>() && !out["exporter"]["everything"].as<bool>() );
})

// module keys an importer sets, surface sounds, regions, chunks, nav, houses, GI cache, model mass, survive export and read back in their modules;
// the exporter's settings are not exported
#if !UF_ENV_DREAMCAST
TEST(GraphExport_ItsImportDescriptionIsInItsExportAndIsReadBackTheSame, {
	const uf::stl::string base = "user://cache/tests/graph-made";
	uf::io::mkdir( base );
	GraphHolder written;
	uf::graph::ownModel( written.import ).uri = base + "/model.gltf";
	written.import.exporter.compression = "none";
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
	uf::graph::ownModel( written.import ).imported = uf::description::fromKeys( keys );
	uf::description::load( uf::graph::layersOf( written.import ), uf::graph::importerTable(), &written.import.importer );
	const auto path = ::saved( written.import );

	uf::Serializer exported;
	exported.readFromFile( path );
	EXPECT_FALSE( exported.contains( "made" ) );
	EXPECT_TRUE( ext::json::isObject( exported["imported"] ) );
	EXPECT_FALSE( exported["imported"].contains( "exporter" ) );

	GraphHolder read;
	read.import.layers = { ::graphLayer( R"({ "storage": { "own": true } })" ) };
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
// per-part importer data, material surfaces and cube and lightmap images, and scene keys, sky and fog, survive export
#if !UF_ENV_DREAMCAST
TEST(GraphExport_WhatItsPartsAreIsKeptBesideThem, {
	const uf::stl::string base = "user://cache/tests/graph-parts";
	uf::io::mkdir( base );
	GraphHolder written;
	uf::graph::ownModel( written.import ).uri = base + "/model.gltf";
	::plainly( written.import );
	uf::stl::vector<uint8_t> pixels( 4 * 24 * 4, 200 );
	uf::graph::ownModel( written.import ).images = { "skybox/day", "lightmap.node_0", "checker" };
	for ( const auto& key : written.import.model->images ) uf::image::load( written.resources().images[key].data, pixels, { 4, key == "skybox/day" ? 24u : 4u }, 8, 4 );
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
	read.import.layers = { ::graphLayer( R"({ "storage": { "own": true } })" ) };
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
// a posed skin and per-skin players, Dark's creatures, are exported and read back the same from JSON and bytes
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
	read.import.layers = { ::graphLayer( R"({ "storage": { "own": true } })" ) };
	uf::graph::load( read.import, path );
	const auto& skins = read.resources().skins.map;
	EXPECT_TRUE( skins.count( "creature" ) && skins.at( "creature" ).posed );
	const auto& players = read.import.model->players;
	EXPECT_EQ( players.size(), size_t(2) );
	if ( players.size() == 2 ) {
		EXPECT_TRUE( players[0].name == "idle" && players[0].skin == 0 && players[0].speed == 0.5f && players[0].loop );
		EXPECT_TRUE( players[1].name == "wave" && players[1].skin == 0 && players[1].speed == 1.0f && !players[1].loop );
	}
	// as bytes, a pack entry
	uf::graph::Manifest manifest, fromBytes;
	EXPECT_TRUE( uf::graph::readManifest( path, manifest ) && fromBytes.fromBytes( manifest.toBytes() ) );
	EXPECT_TRUE( fromBytes.skins.size() == 1 && fromBytes.skins[0].posed );
	EXPECT_TRUE( fromBytes.players.size() == 2 && !fromBytes.players[0].once && fromBytes.players[1].once && fromBytes.players[0].speed == 0.5f );
})
#endif
// exporter.target picks the variants: both, pc without dtex, dreamcast with only dtex where an image has one
#if !UF_ENV_DREAMCAST
TEST(GraphExport_ItsTargetPicksWhichVariantsItHas, {
	for ( const char* target : { "both", "pc", "dreamcast" } ) {
		const uf::stl::string base = uf::stl::string( "user://cache/tests/graph-target/" ) + target;
		uf::io::mkdir( base );
		GraphHolder written;
		uf::graph::ownModel( written.import ).uri = base + "/model.gltf";
		written.import.exporter.compression = "none"; written.import.exporter.target = target;
		uf::stl::vector<uint8_t> pixels( 8 * 8 * 4, 200 );
		uf::graph::ownModel( written.import ).images = { "checker" };
		uf::image::load( written.resources().images["checker"].data, pixels, { 8, 8 }, 8, 4 );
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
// a collider is read back with its draws, its views rebuilt after the read rather than from zeros; a body's BVH asserted on empty views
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
	read.import.layers = { ::graphLayer( R"({ "storage": { "own": true } })" ) };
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
// read where meshes stream (the PVR's and the Dreamcast's), an export's skinned mesh and one a body is made of are read whole as their source's are, a
// ragdoll's limbs and what lands on the body reading them as they enter; another mesh is left to stream in
#if !UF_ENV_DREAMCAST
TEST(GraphCache_ASkinnedMeshAndABodysAreReadWholeWhereMeshesStream, {
	const uf::stl::string base = "user://cache/tests/graph-skinned-whole";
	uf::io::mkdir( base );
	GraphHolder written;
	auto& model = uf::graph::ownModel( written.import );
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
	skin.name = "skin"; skin.joints = { 2 }; skin.inverseBindMatrices = { uf::matrix::identity() };
	for ( int32_t i = 0; i < 4; ++i ) uf::graph::builderOf( written.import, model.nodes.emplace_back() ).name( i == 0 ? "body" : i == 1 ? "prop" : i == 2 ? "bone" : "floor" );
	uf::graph::builderOf( written.import, 3 ).set( "physics.type", uf::stl::string( "mesh" ) ).set( "physics.mass", 0.0f );
	model.nodes[0].mesh = 0; model.nodes[0].skin = 0;
	model.nodes[1].mesh = 1;
	model.nodes[3].mesh = 2;
	model.root.children = { 0, 1, 2, 3 };
	uf::graph::describe( written.import );
	const auto path = ::saved( written.import );

	GraphHolder read;
	read.import.layers = { ::graphLayer( R"({ "storage": { "own": true }, "stream": { "enabled": true, "radius": 32 } })" ) };
	uf::graph::load( read.import, path );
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
	uf::image::load( written.resources().images["checker"].data, pixels, { 4, 4 }, 8, 4 );
	uf::graph::ownModel( written.import ).textures = { "checker" };
	written.resources().textures["checker"].index = 0;
	uf::graph::ownModel( written.import ).materials = { "painted", "plain" };
	auto& painted = written.resources().materials["painted"];
	painted.colorBase = { 1, 0.5f, 0.25f, 1 }; painted.factorRoughness = 0.3f; painted.indexAlbedo = 0;
	auto& plain = written.resources().materials["plain"];
	plain.colorBase = { 0, 1, 0, 1 };
	const auto path = ::saved( written.import );

	const uf::stl::string paintedPath = base + "/materials/user/cache/tests/graph-materials/model/painted.pack"; // under the model's own path
	EXPECT_TRUE( uf::io::exists( paintedPath + "/material.bin" ) );
	EXPECT_TRUE( uf::io::exists( paintedPath + "/albedo.png" ) );
	EXPECT_FALSE( uf::io::exists( base + "/materials/user/cache/tests/graph-materials/model/plain.pack/albedo.png" ) );
	EXPECT_FALSE( uf::io::exists( base + "/model/image.0.png" ) ); // only beside the material

	GraphHolder read;
	read.import.layers = { ::graphLayer( R"({ "storage": { "own": true } })" ) };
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
		EXPECT_EQ( read.resources().materials.map.count( "painted" ), size_t(0) ); // the graph's copy is dropped
		EXPECT_EQ( (size_t) std::count( read.import.model->images.begin(), read.import.model->images.end(), paintedPath + "#albedo" ), size_t(1) ); // read once
		EXPECT_EQ( read.import.model->images.size(), size_t(1) );
	}
})
// two models of one name in two folders keep their materials apart in folders of their own paths, the same model's in the same one wherever it is
// exported to (`test GraphCache`)
TEST(GraphCache_TwoModelsOfOneNameKeepTheirMaterialsApart, {
	const uf::stl::string base = "user://cache/tests/graph-materials-two";
	uf::io::mkdir( base );
	const auto materialOf = [&]( const char* folder, const char* to, float roughness ) {
		GraphHolder written;
		uf::graph::ownModel( written.import ).uri = base + "/" + folder + "/world.gltf";
		::plainly( written.import );
		written.import.exporter.everything = false; written.import.exporter.shared = base;
		uf::graph::ownModel( written.import ).materials = { "painted" };
		written.resources().materials["painted"].factorRoughness = roughness;
		const auto path = uf::graph::save( written.import, written.import.exporter, base + "/" + to + "/world.gltf" );
		GraphHolder read;
		read.import.layers = { ::graphLayer( R"({ "storage": { "own": true } })" ) };
		uf::graph::load( read.import, path );
		const auto& materials = read.import.model->materials;
		EXPECT_EQ( materials.size(), size_t(1) );
		if ( materials.size() != 1 ) return std::make_pair( uf::stl::string(), 0.0f );
		return std::make_pair( materials[0], read.resources().materials.map.at( materials[0] ).factorRoughness );
	};
	const auto a = materialOf( "a", "out_a", 0.25f ), b = materialOf( "b", "out_b", 0.75f );
	EXPECT_TRUE( a.first != b.first );
	EXPECT_EQ( a.first, base + "/materials/user/cache/tests/graph-materials-two/a/world/painted.pack" );
	EXPECT_NEAR( a.second, 0.25f, 1.0e-6f ); // its own, not the other's written over it
	EXPECT_NEAR( b.second, 0.75f, 1.0e-6f );
	EXPECT_EQ( materialOf( "a", "out_c", 0.25f ).first, a.first ); // one model's, wherever its export goes
})
#endif
// a skin shared by several nodes is written once per node, so its name repeats; it is read once, and the queued matrix read targets the kept one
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
	graphdetail::decodeSkins( skins, import, uf::graph::ownModel( import ), []( const uf::stl::string& name ) { return "k:" + name; } );

	EXPECT_EQ( import.model->skins.size(), size_t(5) );
	EXPECT_EQ( resources.skins.live(), size_t(2) );
	for ( size_t i = 0; i < import.model->skins.size(); ++i ) EXPECT_EQ( import.model->skins[i], uf::stl::string( "k:" ) + names[i] );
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

// releasing a graph's instance from its holder
namespace {
	struct Fixture {
		// the instances' hold home, which ofHolder finds, with its own renderer scene
		std::shared_ptr<uf::Component> store = std::make_shared<uf::Component>();
		// not heap-allocated: a deque keeps them in place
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
	// a loaded model imported into the fixture's store and processed: an instance on a new root with one object per node on its mesh; returns the root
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
		graphModel.meshes = { model }; graphModel.materials = { model + ".mat" }; graphModel.images = { model + ".png" };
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
	// the renderer's layout of the fixture, draws sent first as a tick does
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
	// the fixture's objects the tick places at their entities
	size_t liveObjects( Fixture& f ) { size_t n = 0; for ( auto& item : uf::drawable::current().items ) n += item.entity && item.object && item.scene == f.drawn().scene; return n; }
}

// queued work for a node runs after its entity is gone; asan caught a segfault in reload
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

// a material asset's texture size in the world, metres a repeat from pack.json's size, 1 when unset
TEST(GraphMaterial_AMaterialHasItsSizeInTheWorld, {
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

// a reload's BVH is the registry's by key, so it is released with its mesh; a mesh read again under the same name does not get a stale BVH
TEST(GraphRelease_AMeshsBvhIsGivenBackWithIt, {
	Fixture f;
	auto& root = make( f, "slab", 1 );
	// already drawn, so nothing is queued for a frame after the graph is gone
	auto& drawable = uf::graph::entityOf( root, 0 )->getComponent<pod::Drawable>();
	drawable.drawn = true;
	uf::graph::reload( root );
	drawable.drawn = false;
	EXPECT_EQ( f.resources().bvhs.map.count( "slab" ), (size_t) 1 );
	EXPECT_EQ( f.resources().bvhs.indices.count( "slab" ), (size_t) 1 );
	EXPECT_TRUE( ::releaseInstance( root ) );
	EXPECT_EQ( f.resources().bvhs.map.count( "slab" ), (size_t) 0 );
})

// on the current scene's registry; the test's material is erased after
TEST(GraphMaterial_AnIdThatIsNotOneIsTheDefaultMaterialAndMakesNoEntryInTheMap, {
	auto& resources = uf::graph::ofCurrentScene<uf::graph::Resources>();
	const uf::stl::string key = "tests: an id that is not one";
	resources.materials[key].factorMetallic = 0.5f;
	const size_t at = resources.materials.indices[key];
	const size_t places = resources.materials.keys.size(), entries = resources.materials.map.size();
	EXPECT_TRUE( places > 0 );
	EXPECT_NEAR( uf::graph::getMaterial( at ).factorMetallic, 0.5f, 1.0e-6f );
	// an index past the slots creates no entry, not even ""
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
	uf::graph::Instance never;
	EXPECT_FALSE( uf::graph::release( never ) );
	uf::graph::Instance orphan;
	{
		Fixture f;
		orphan = *uf::graph::instanceOf( make( f, "crate", 1 ) ); // its store is the fixture's and dies with it, as a scene's does
	}
	EXPECT_FALSE( uf::graph::release( orphan ) );
	EXPECT_FALSE( orphan.hold.released );
})

// an id names one object: once released another way and its slot reused, the graph's release leaves the new one
TEST(GraphRelease_AnObjectThatTookTheSlotOfOneGivenBackIsNotGivenBackWithItsGraph, {
	Fixture f;
	auto& a = make( f, "crate", 1 );
	const auto slot = slotOf( f, lay( f ), a, 0 );
	uf::renderer::removeObject( uf::graph::objectOf( a, 0 ) ); // its entity was destroyed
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
	EXPECT_EQ( laid.slotOf( red0 ), -1 ); // its slot is empty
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
	// an import's, which its instance takes
	uf::graph::ImportContext read;
	EXPECT_EQ( read.token, 0u );
	const uint32_t tr = uf::graph::tokenOf( read );
	EXPECT_TRUE( tr != 0 && tr != ta && tr != tb );
	EXPECT_EQ( uf::graph::tokenOf( read ), tr );
})

TEST(GraphRelease_AGraphGivesBackTheAmbientProbesItAddedAndNotTheOthers, {
	Fixture f;
	auto& a = make( f, "crate", 1 ); auto& b = make( f, "barrel", 1 );
	pod::Vector3f cube[6];
	for ( auto& c : cube ) c = { 1, 1, 1 };
	auto& probes = f.store->getComponent<pod::AmbientProbes>();
	uf::graph::ambient::add( probes, { 100, 0, 0 }, cube, uf::graph::tokenOf( a ) );
	uf::graph::ambient::add( probes, { 2, 0, 0 }, cube, uf::graph::tokenOf( b ) );
	uf::graph::ambient::add( probes, { 103, 0, 0 }, cube, uf::graph::tokenOf( a ) );
	uf::graph::ambient::add( probes, { 40, 0, 0 }, cube ); // nobody's
	EXPECT_TRUE( ::releaseInstance( a ) );
	EXPECT_EQ( probes.probes.size(), size_t(2) );
	EXPECT_FALSE( uf::graph::ambient::sample( probes, { 100, 0, 0 }, cube ) );
	EXPECT_TRUE( uf::graph::ambient::sample( probes, { 2, 0, 0 }, cube ) );
	EXPECT_TRUE( uf::graph::ambient::sample( probes, { 40, 0, 0 }, cube ) );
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
	auto& surfaces = f.store->getComponent<uf::sound::Surfaces>();
	auto& scenery = f.store->getComponent<uf::graph::Scenery>();
	surfaces.byMaterial["crate.mat"] = "wood";
	surfaces.byMaterial["barrel.mat"] = "metal";
	surfaces.sounds["wood"]["stepleft"].waves = { "a.wav" };
	surfaces.soundsOf["wood/stepleft"] = { uf::graph::tokenOf( a ) };
	surfaces.sounds["wood"]["impactsoft"].waves = { "b.wav" };
	surfaces.soundsOf["wood/impactsoft"] = { uf::graph::tokenOf( a ), uf::graph::tokenOf( b ) }; // both declare it
	surfaces.sounds["metal"]["impacthard"].waves = { "c.wav" };
	surfaces.soundsOf["metal/impacthard"] = { uf::graph::tokenOf( c ) };
	scenery.fog.distance = { 1, 40, 0.5f };
	scenery.fogOf = uf::graph::tokenOf( a );

	// crate.mat's first holder: the surface stays with b, a's own sound and fog go, the sound b declares too stays
	EXPECT_TRUE( ::releaseInstance( a ) );
	EXPECT_EQ( surfaces.byMaterial.count( "crate.mat" ), size_t(1) );
	EXPECT_EQ( surfaces.sounds["wood"].count( "stepleft" ), size_t(0) );
	EXPECT_EQ( surfaces.soundsOf.count( "wood/stepleft" ), size_t(0) );
	EXPECT_EQ( surfaces.sounds["wood"].count( "impactsoft" ), size_t(1) );
	EXPECT_TRUE( surfaces.soundsOf["wood/impactsoft"] == uf::stl::unordered_set<uint32_t>( { uf::graph::tokenOf( b ) } ) );
	EXPECT_TRUE( surfaces.sounds.count( "metal" ) && surfaces.sounds.at( "metal" ).count( "impacthard" ) ); // another's
	EXPECT_EQ( scenery.fogOf, uint32_t(0) );
	EXPECT_FLOAT_EQ( scenery.fog.distance.z, 0.0f );

	// its last holder: the surface goes with it
	scenery.fog.distance = { 2, 20, 0.25f };
	scenery.fogOf = uf::graph::tokenOf( c );
	EXPECT_TRUE( ::releaseInstance( b ) );
	EXPECT_EQ( surfaces.byMaterial.count( "crate.mat" ), size_t(0) );
	EXPECT_EQ( surfaces.byMaterial.count( "barrel.mat" ), size_t(1) );
	EXPECT_EQ( surfaces.sounds.count( "wood" ), size_t(0) ); // its last
	EXPECT_EQ( surfaces.soundsOf.count( "wood/impactsoft" ), size_t(0) );
	EXPECT_EQ( scenery.fogOf, uf::graph::tokenOf( c ) ); // another's fog stays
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
	root.getComponent<uf::graph::DrawDefaults>();
	const auto following = [&]{
		size_t n = 0;
		auto& list = uf::drawable::current();
		std::lock_guard<std::mutex> lock( *list.mutex );
		for ( auto& item : list.items ) for ( int32_t i = 0; i < 2; ++i ) if ( item.object && item.object == uf::graph::objectOf( root, i ) ) n += item.follows;
		return n;
	};
	EXPECT_EQ( following(), size_t(0) );
	EXPECT_EQ( uf::property::set( root, "graph.ambient.follow", ext::json::Value( true ) ), uf::stl::string( "" ) );
	EXPECT_EQ( following(), size_t(2) );
	EXPECT_EQ( uf::property::set( root, "graph.ambient.follow", ext::json::Value( false ) ), uf::stl::string( "" ) );
	EXPECT_EQ( following(), size_t(0) );
})

// a bake's lightmap path is its baking.output, else under its own name, so two graphs in a folder do not share lightmaps; its export's (a scene pack holds
// its map's pages beside the graph) under its source's name
TEST(GraphLightmaps_AGraphsLightmapsAreAtItsBakingOutputElseUnderItsOwnName, {
	uf::graph::ImportContext world, props, configured, packed, unpacked;
	uf::graph::ownModel( world ).uri = "/scenes/x/world.shapes";
	uf::graph::ownModel( props ).uri = "/scenes/x/props.shapes";
	uf::graph::ownModel( configured ).uri = "/scenes/x/said.shapes";
	uf::graph::ownModel( packed ).uri = "/scenes/x/world.pack/graph.json";
	uf::graph::ownModel( unpacked ).uri = "/scenes/x/world/graph.json";
	configured.layers = { ::graphLayer( R"({ "baking": { "output": "./lightmap.%i.png" } })" ) };
	EXPECT_EQ( uf::graph::lightmapsOf( world ), uf::stl::string( "./lightmap.world.%i.png" ) );
	EXPECT_EQ( uf::graph::lightmapsOf( props ), uf::stl::string( "./lightmap.props.%i.png" ) );
	EXPECT_TRUE( uf::graph::lightmapsOf( world ) != uf::graph::lightmapsOf( props ) );
	EXPECT_EQ( uf::graph::lightmapsOf( packed ), uf::stl::string( "./lightmap.world.%i.png" ) );
	EXPECT_EQ( uf::graph::lightmapsOf( unpacked ), uf::stl::string( "./lightmap.world.%i.png" ) );
	EXPECT_EQ( uf::graph::lightmapsOf( configured ), uf::stl::string( "./lightmap.%i.png" ) ); // as set, like dctest's world
	// an instance: from its root's current description, under its model's name
	uf::Object root;
	root.getComponent<uf::graph::Instance>().model = world.model;
	EXPECT_EQ( uf::graph::lightmapsOf( root ), uf::stl::string( "./lightmap.world.%i.png" ) );
	::describedAs( root, configured.layers );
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

// a texture's index is its place among the images of its kind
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


// renderer and streaming state is not copied with their components, which are created by copying a default
TEST(GraphDrawn_ACopyOfTheRenderersOrStreamingsComponentStartsEmpty, {
	uf::graph::Drawn a;
	a.meshIds["crate"] = 7;
	a.states["crate"].sky = true;
	a.touched.insert( "crate" );
	a.touchedAll = true;
	a.bounds["crate"].emplace_back();
	uf::graph::Drawn b = a;
	EXPECT_EQ( a.meshIds.size(), size_t(1) );
	EXPECT_TRUE( b.meshIds.empty() );
	EXPECT_TRUE( b.states.empty() );
	EXPECT_TRUE( b.touched.empty() );
	EXPECT_FALSE( b.touchedAll );
	EXPECT_TRUE( b.bounds.empty() );
	uf::graph::Residency c;
	c.meshes["crate"] = uf::graph::MESH_EVICTED;
	uf::graph::Residency d = c;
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
	EXPECT_TRUE( uf::renderer::isHidden( uf::graph::objectOf( root, 1 ) ) );
	EXPECT_FALSE( uf::renderer::isHidden( uf::graph::objectOf( root, 0 ) ) );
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

namespace {
	// a behavior that sees, as it starts, whether a registry's lock is free
	struct LockProbe {};
	std::mutex* probedLock = NULL;
	int probedFree = -1; // -1: not started since asked
	void probeStart( uf::Object& ) { if ( !probedLock ) return; probedFree = probedLock->try_lock() ? 1 : 0; if ( probedFree == 1 ) probedLock->unlock(); }
	void probeNothing( uf::Object& ) {}
}
// a node's file child starts as its node is made again with its registry free: one whose start takes the registry would otherwise wait on itself
TEST(GraphSpawn_ANodesFileChildStartsWithItsRegistryFree, {
	pod::Behavior probe;
	probe.type = TYPE(LockProbe);
	probe.traits.ticks = false;
	probe.traits.renders = false;
	probe.initialize = &::probeStart; probe.tick = &::probeNothing; probe.render = &::probeNothing; probe.destroy = &::probeNothing;
	uf::instantiator::registerBehavior( "zzLockProbe", probe ); // (left registered: the child's description, cached, points at it)
	const uf::stl::string folder = "user://tmp/zz_graph_lock/", child = folder + "child.json";
	uf::vfs::mkdir( folder );
	const uf::stl::string text = "{\n\t\"name\": \"zz lock probe\",\n\t\"behaviors\": [ \"zzLockProbe\" ]\n}\n";
	uf::vfs::write( child, text.data(), text.size() );
	uf::description::forget( child );
	auto& scene = uf::scene::current();
	auto* root = new uf::Object;
	scene.addChild( *root );
	root->setName( "zz graph lock bench" );
	root->initialize();
	uf::graph::ImportContext import;
	auto& instance = root->getComponent<uf::graph::Instance>();
	auto& holder = uf::graph::holderOf( import );
	instance.hold.home = &holder;
	instance.hold.alive = holder.getComponent<uf::graph::Resources>().mutex;
	uf::graph::tokenOf( *root );
	{
		auto& model = uf::graph::ownModel( import );
		model.uri = "zz_graph_lock";
		model.root.children = { 0 };
		uf::graph::builderOf( import, model.nodes.emplace_back() ).name( "post" ).child( child );
	}
	uf::graph::describe( import );
	instance.model = import.model;
	uf::graph::makeSubtree( *root, 0, *root );
	if ( auto* post = uf::graph::entityOf( *root, 0 ) ) post->process( []( uf::Entity* e ) { if ( !e->isValid() ) e->initialize(); } );
	::probedLock = uf::graph::ofHolder<uf::graph::Resources>( *root ).mutex.get();
	EXPECT_TRUE( uf::graph::despawn( *root, 0 ) > 0 );
	::probedFree = -1;
	EXPECT_TRUE( uf::graph::spawn( *root, 0 ) > 0 );
	EXPECT_EQ( ::probedFree, 1 );
	::probedLock = NULL;
	root->queueDeletion();
	uf::vfs::remove( child );
})

TEST(GraphHidden_ANodeWithNoObjectOrNoDrawsIsNotHiddenAndAnObjectThatIsGivenBackIsNotHiddenAfter, {
	uf::Object root, holder;
	auto& model = uf::graph::ownModel( root );
	model.meshes = { "a" };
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

// evicting a mesh's data and asking for it again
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

TEST(GraphResidency_AMeshWithNoPlaceToLoadItFromOrThatIsTheWorldsOrAMeshBodysIsNotEvicted, {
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
		{ uf::description::Builder named; named.name( "worldspawn" ); auto d = std::make_shared<const uf::description::Description>( named.build() ); auto& model = uf::graph::ownModel( root ); model.descriptions.emplace_back( d ); model.nodes[0].description = d.get(); }
		hideAll( root );
		EXPECT_FALSE( uf::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "world" ) );
	}
	{
		Fixture f;
		auto& root = evictable( f, 1 );
		ext::json::Value keys; ext::json::decode( keys, uf::stl::string( R"({ "physics": { "type": "hull" } })" ) );
		uf::description::describe( f.entities.back(), keys );
		hideAll( root );
		EXPECT_FALSE( uf::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "mesh body" ) );
	}
	{
		Fixture f;
		auto& root = evictable( f, 1 );
		f.entities.back().getComponent<pod::Drawable>().overrides.still = true; // its node set gi.static when its entity was spawned
		hideAll( root );
		EXPECT_FALSE( uf::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "static" ) );
	}
	{
		Fixture f;
		auto& root = evictable( f, 1 );
		{ ext::json::Value keys; keys["gi"]["static"] = true; auto d = uf::description::fromKeys( keys ); auto& model = uf::graph::ownModel( root ); model.descriptions.emplace_back( d ); model.nodes[0].description = d.get(); }
		hideAll( root );
		uf::graph::setEntity( root, 0, NULL ); // unspawned: read from its description
		EXPECT_FALSE( uf::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "static" ) );
		{ uf::description::Builder named; named.name( "worldspawn" ); auto d = std::make_shared<const uf::description::Description>( named.build() ); auto& model = uf::graph::ownModel( root ); model.descriptions.emplace_back( d ); model.nodes[0].description = d.get(); }
		EXPECT_FALSE( uf::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "world" ) );
	}
	{
		Fixture f;
		auto& root = evictable( f, 1 );
		hideAll( root );
		EXPECT_TRUE( uf::graph::canEvictMesh( root, 0, &why ) );
		// the node entity's body uses its mesh, as a mesh or a hull
		auto& body = uf::graph::entityOf( root, 0 )->getComponent<uf::ObjectBehavior::Metadata>().physics;
		body.type = uf::ObjectBehavior::MESH;
		EXPECT_FALSE( uf::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "mesh body" ) );
		body.type = uf::ObjectBehavior::NONE;
		EXPECT_TRUE( uf::graph::canEvictMesh( root, 0, &why ) );
		// with a collider the body uses that, so the mesh can go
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
	// a shown instance in another graph keeps it too: the key is the registry's
	{
		Fixture f;
		make( f, "crate", 1 );
		auto& root = evictable( f, 1 );
		hideAll( root );
		EXPECT_FALSE( uf::graph::canEvictMesh( root, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "shown" ) );
	}
})

// a mesh used as a body's collider is kept whatever created the body
TEST(GraphResidency_AMeshThatABodyOfThePhysicsWorldHasForItsColliderIsNotEvictedWhateverCreatedTheBody, {
	Fixture f;
	auto& root = evictable( f, 1 );
	hideAll( root );
	uf::physics::World world;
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
		uf::physics::World elsewhere;
		EXPECT_TRUE( uf::graph::canEvictMesh( root, 0, &why, &elsewhere ) );
		// and with the body gone, nothing reads it
		uf::physics::destroy( other );
		EXPECT_TRUE( uf::graph::canEvictMesh( root, 0, &why, &world ) );
	}
})

// world mesh draw levels follow what is near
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
	{ uf::description::Builder placed; placed.position( { 10, 0, 0 } ); auto d = std::make_shared<const uf::description::Description>( placed.build() ); auto& model = uf::graph::ownModel( root ); model.descriptions.emplace_back( d ); model.nodes[0].description = d.get(); } // the importer's placement
	uf::stl::vector<pod::Vector3f> lo, hi;
	EXPECT_TRUE( uf::graph::worldDrawBoxes( root, lo, hi ) );
	EXPECT_EQ( lo.size(), size_t(2) ); EXPECT_EQ( hi.size(), size_t(2) );
	if ( lo.size() != 2 ) return;
	EXPECT_NEAR( lo[0].x, 9.0f, 1.0e-5f ); EXPECT_NEAR( hi[0].x, 11.0f, 1.0e-5f ); EXPECT_NEAR( hi[0].y, 2.0f, 1.0e-5f );
	EXPECT_NEAR( lo[1].x, 17.0f, 1.0e-5f ); EXPECT_NEAR( hi[1].x, 17.0f, 1.0e-5f ); EXPECT_NEAR( lo[1].z, 9.0f, 1.0e-5f );
})

TEST(GraphWorldDraws_ALevelThatADrawHasNotIsTheLastItHasAndTheRequestIsAppliedWhenItsHashIsWhatWasLoaded, {
	Fixture f;
	auto& root = evictable( f, 1 );
	uf::graph::ownModel( root ).world = 0;
	auto& primitives = f.resources().primitives["crate"];
	primitives[0].lod.levels[1].indices = 3; primitives[0].lod.levels[2].indices = 0;
	EXPECT_TRUE( uf::graph::worldDrawsApplied( root ) ); // nothing requested

	auto& streams = root.getComponent<uf::graph::Streaming>();
	EXPECT_TRUE( uf::graph::setWorldDraws( root, { 3, 2 } ) );
	EXPECT_EQ( streams.draws.size(), size_t(2) );
	EXPECT_EQ( int( streams.draws[0] ), 1 ); EXPECT_EQ( int( streams.draws[1] ), 0 );
	EXPECT_FALSE( uf::graph::setWorldDraws( root, { 1, 0 } ) ); // the same levels, clamped: not a change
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
	for ( auto& primitive : primitives ) primitive.drawCommand.indices = 0; // none in memory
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
	// remembered on the entity's drawable, which a renderer restart keeps
	const auto wanted = [&]{ size_t n = 0; for ( auto& entity : f.entities ) n += entity.getComponent<pod::Drawable>().wanted; return n; };

	// a show request loads the mesh and is remembered, but does not show yet
	EXPECT_FALSE( uf::graph::setHidden( root, uf::graph::modelOf( root ).nodes[0], false ) );
	EXPECT_TRUE( uf::renderer::isHidden( uf::graph::objectOf( root, 0 ) ) );
	EXPECT_TRUE( uf::graph::meshState( root, 0 ) == uf::graph::MESH_LOADING );
	EXPECT_EQ( uf::graph::loadingMeshes( root ), size_t(1) );
	EXPECT_EQ( wanted(), size_t(1) );
	// a hide request withdraws it
	uf::graph::setHidden( root, uf::graph::modelOf( root ).nodes[1], false ); EXPECT_EQ( wanted(), size_t(2) );
	uf::graph::setHidden( root, uf::graph::modelOf( root ).nodes[1], true ); EXPECT_EQ( wanted(), size_t(1) );
	// requesting what is evicted or loading is true, what is here is false
	EXPECT_TRUE( uf::graph::requestMesh( root, 0 ) );

	f.resources().meshes["crate"] = quadOf<uint32_t>();
	graphdetail::meshArrived( root, 0 );
	EXPECT_TRUE( uf::graph::meshState( root, 0 ) == uf::graph::MESH_RESIDENT );
	EXPECT_EQ( uf::graph::evictedMeshes( root ), size_t(0) );
	EXPECT_FALSE( uf::renderer::isHidden( uf::graph::objectOf( root, 0 ) ) );
	EXPECT_TRUE( uf::renderer::isHidden( uf::graph::objectOf( root, 1 ) ) );
	EXPECT_EQ( wanted(), size_t(0) );
	EXPECT_FALSE( uf::graph::requestMesh( root, 0 ) ); // it is here
	// shown, it is not given up
	EXPECT_FALSE( uf::graph::canEvictMesh( root, 0 ) );
})

// its graphic goes once in-flight frames are done; its objects keep their rows and draw again when it is back
TEST(GraphResidency_AGivenUpMeshIsNotDrawnUntilItIsBack, {
	Fixture f;
	auto& root = evictable( f, 2 );
	for ( auto& entity : f.entities ) entity.getComponent<pod::Drawable>().drawn = true; // as a reload leaves them
	hideAll( root );
	EXPECT_TRUE( uf::graph::evictMesh( root, 0 ) );
	for ( auto& entity : f.entities ) EXPECT_FALSE( entity.getComponent<pod::Drawable>().drawn );
	EXPECT_FALSE( uf::renderer::meshDrawn( f.drawn().scene, f.drawn().meshIds["crate"] ) );
	for ( int32_t node = 0; node < (int32_t) uf::graph::modelOf( root ).nodes.size(); ++node ) EXPECT_TRUE( uf::graph::hasObject( root, node ) );
})

// a material's sound for an event: its surface's, else the default surface's, else the engine's sounds/surfaces.json; no wave twice in a row; none
// for an unknown event; on the current scene's registry, the test's entries erased after
TEST(GraphSounds_AMaterialSoundsAsItsSurfaceThenTheDefaults, {
	auto& resources = uf::graph::ofCurrentScene<uf::graph::Resources>();
	auto& surfaces = uf::graph::ofCurrentScene<uf::sound::Surfaces>();
	const uf::stl::string floor = "tests: floor", unset = "tests: unsaid", metal = "tests: metal";
	resources.materials[floor] = pod::Material{};
	resources.materials[unset] = pod::Material{};
	const int32_t floorID = (int32_t) resources.materials.indices[floor], unsetID = (int32_t) resources.materials.indices[unset];
	surfaces.byMaterial[floor] = metal;
	auto& step = surfaces.sounds[metal]["stepleft"];
	step.waves = { "a.wav", "b.wav" };
	step.volume = { 0.5f, 0.5f };
	EXPECT_TRUE( uf::sound::surfaceOf( floorID ) == metal );
	EXPECT_TRUE( uf::sound::surfaceOf( unsetID ) == "default" );
	const auto first = uf::sound::waveOf( floorID, "stepleft" ), second = uf::sound::waveOf( floorID, "stepleft" );
	EXPECT_TRUE( ( first.filename == "a.wav" || first.filename == "b.wav" ) && second.filename != first.filename );
	EXPECT_NEAR( first.volume, 0.5f, 1.0e-6f );
	EXPECT_NEAR( first.pitch, 1.0f, 1.0e-6f );
	EXPECT_TRUE( uf::sound::waveOf( unsetID, "stepleft" ).filename.starts_with( "snd://footstep/" ) ); // the engine's default
	EXPECT_TRUE( uf::sound::waveOf( floorID, "strain" ).filename.empty() );
	surfaces.byMaterial.erase( floor );
	surfaces.sounds.erase( metal );
	resources.materials.erase( floor );
	resources.materials.erase( unset );
})

// a node's description is the same from the import, its folder export and its pack export; what the graph reads of a node, its region and an absolute
// transform, stays its own
#if !UF_ENV_DREAMCAST
TEST(Graph_ANodeIsTheSameFromImportExportAndPack, {
	const uf::stl::string base = "user://cache/tests/graph-descriptions";
	uf::io::mkdir( base );
	const auto given = ::graphLayer( R"({ "storage": { "own": true } })" );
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
	for ( const char* text : nodes ) {
		const int32_t index = (int32_t) imported.import.model->nodes.size();
		uf::graph::builderOf( imported.import, uf::graph::ownModel( imported.import ).nodes.emplace_back() ).name( FMT_FORMAT( "node{}", index ) );
		ext::json::Value keys;
		ext::json::decode( keys, uf::stl::string( text ) );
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
	EXPECT_FALSE( imported.import.model->nodes[2].description->pending.empty() ); // left for its script to declare
})
#endif

// every saved manifest under data/, folder or pack, round-trips: bytes to bytes, JSON to JSON, and its JSON reads and packs as the same bytes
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
		if ( !uf::graph::readManifest( uri, manifest ) ) continue; // an older export, refused until exported again
		++files;
		if ( uf::vfs::format( uri ) == "native" ) ++packed;
		const auto bytes = manifest.toBytes();
		const auto json = manifest.toJson();
		uf::graph::Manifest fromBytes, fromJson;
		UF_EXPECT_( fromBytes.fromBytes( bytes ) && fromBytes.toBytes() == bytes, "EXPECT", "{}: its bytes made again from what they read as are other bytes", uri );
		const bool readJson = fromJson.fromJson( json );
		const auto again = fromJson.toJson();
		uf::stl::string differs; // the first of its members whose JSON is not read back the same
		ext::json::forEach( json, [&]( const uf::stl::string& key, const ext::json::Value& member ) { if ( differs.empty() && ( !again.contains( key ) || (const ext::json::base_value&) again[key] != (const ext::json::base_value&) member ) ) differs = key; } );
		UF_EXPECT_( readJson && (const ext::json::base_value&) again == (const ext::json::base_value&) json, "EXPECT", "{}: its JSON made again from what it reads as is other JSON (`{}`)", uri, differs );
		UF_EXPECT_( fromJson.toBytes() == bytes, "EXPECT", "{}: its JSON reads as other bytes", uri );
		uf::stl::vector<uint8_t> converted;
		UF_EXPECT_( uf::pack::encodeJson( "graph.json", json, uri, converted ) && converted == bytes, "EXPECT", "{}: its JSON is not packed as its bytes", uri );
		const auto counts = []( const uf::graph::Manifest& m ) { return uf::stl::vector<size_t>{ m.meshes.size(), m.images.size(), m.nodes.size(), m.primitives.size(), m.bvhs.size(), m.skins.size(), m.colliders.size(), m.animations.size() }; };
		UF_EXPECT_( counts( fromBytes ) == counts( manifest ) && counts( fromJson ) == counts( manifest ), "EXPECT", "{}: its tables read back as others", uri );
	}
	EXPECT_GE( files, (size_t) 1 );
	EXPECT_GE( packed, (size_t) 1 );
})
#endif

// a model is built once and shared by every read of its file into a store with the same shaping settings, each read its own instance
#if !UF_ENV_DREAMCAST
namespace {
	// an export of two nodes and a textured material; probes adds an ambient probe of its own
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
		uf::image::load( written.resources().images["checker"].data, pixels, { 4, 4 }, 8, 4 );
		model.textures = { "checker" };
		written.resources().textures["checker"].index = 0;
		model.materials = { "painted" };
		written.resources().materials["painted"].indexAlbedo = 0;
		if ( probes ) { pod::Vector3f cube[6] = {}; uf::graph::ambient::add( written.store->getComponent<pod::AmbientProbes>(), { 0, 1, 0 }, cube, uf::graph::tokenOf( written.import ) ); }
		uf::graph::describe( written.import );
		uf::description::load( uf::graph::layersOf( written.import ), uf::graph::importerTable(), &written.import.importer );
		return ::saved( written.import );
	}
	// a file read into a shared store as an entity reads one: loaded, processed and placed on root, with text as its graph block
	struct SharedRead {
		uf::graph::ImportContext import;
		uf::Object root;
		SharedRead( const std::shared_ptr<uf::Component>& store, const uf::stl::string& path, const char* text, bool sceneLightmaps = true ) {
			ext::json::Value keys;
			ext::json::decode( keys, uf::stl::string( text ) );
			keys["storage"]["own"] = true;
			keys["stream"]["enabled"] = false;
			import.store = store;
			import.sceneLightmaps = sceneLightmaps;
			import.layers = { ::graphLayer( keys ) };
			::describedAs( root, import.layers );
			uf::graph::load( import, path );
			uf::graph::instantiate( import, root );
			uf::graph::place( import, root );
		}
		~SharedRead() {
			for ( auto* child : uf::Entity::container_t( root.getChildren() ) ) { root.removeChild( *child ); delete (uf::Object*) child; }
		}
		const std::shared_ptr<const uf::graph::Model>& model() const { return uf::graph::instanceOf( root )->model; }
		uint32_t token() const { return uf::graph::instanceOf( root )->hold.token; }
	};
	// how many of a model's material, texture and image names a registry holds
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
	// each its own instance and entities
	EXPECT_TRUE( uf::graph::entityOf( a.root, 1 ) && uf::graph::entityOf( b.root, 1 ) && uf::graph::entityOf( a.root, 1 ) != uf::graph::entityOf( b.root, 1 ) );
	EXPECT_EQ( store->getComponent<uf::graph::Resources>().materials.live(), size_t(1) );
})
// whether its scene draws lightmaps is what the load was asked with, not the live scene's: reads asked otherwise are models of their own
TEST(GraphShare_AReadAskedWithoutTheScenesLightmapsIsAModelOfItsOwn, {
	const auto path = ::shareable();
	const auto store = std::make_shared<uf::Component>();
	RendererScene drawn( *store );
	SharedRead lit( store, path, R"({ "key": "Lit" })" ), again( store, path, R"({ "key": "Lit" })" ), unlit( store, path, R"({ "key": "Lit" })", false );
	EXPECT_TRUE( lit.model() == again.model() );
	EXPECT_TRUE( lit.model() != unlit.model() );
})
// a graph's load is asked with what its scene says of lightmaps, read on the main thread as its payload is made (the loader reads no scene); a load
// made with no payload (an export, an icon) builds no model, so it has nothing to ask
TEST_WHEN(GraphShare_AGraphsPayloadCarriesWhatItsSceneSaysOfLightmaps, uf::property::get( uf::scene::current(), "light.lightmaps" ).is_boolean(), {
	const auto path = ::shareable();
	auto& scene = uf::scene::current();
	const auto was = uf::property::get( scene, "light.lightmaps" );
	for ( const bool lightmaps : { false, true } ) {
		EXPECT_EQ( uf::property::set( scene, "light.lightmaps", ext::json::Value( lightmaps ) ), uf::stl::string( "" ) );
		const auto payload = scene.resolveToPayload( path );
		EXPECT_TRUE( payload.type == uf::asset::Type::GRAPH );
		EXPECT_EQ( payload.sceneLightmaps, lightmaps );
	}
	uf::property::set( scene, "light.lightmaps", was );
})
// a page with no `baking.resolution` is the engine unwrapper's, for its baker as for its layout; one that is set is both's
TEST(GraphLightmaps_APageOfNoResolutionIsTheUnwrappersForItsBakerToo, {
	const auto path = ::shareable();
	const auto store = std::make_shared<uf::Component>();
	RendererScene drawn( *store );
	SharedRead unset( store, path, R"({ "key": "Unset" })" ), set( store, path, R"({ "key": "Set", "baking": { "resolution": 512 } })" );
	EXPECT_EQ( unset.model()->lightmaps.page.x, uf::graph::Importer::PAGE );
	EXPECT_EQ( unset.root.getComponent<ext::BakingBehavior::Metadata>().size.x, uf::graph::Importer::PAGE );
	EXPECT_EQ( set.model()->lightmaps.page.x, 512u );
	EXPECT_EQ( set.root.getComponent<ext::BakingBehavior::Metadata>().size.x, 512u );
})
// a shapes file lays its faces out on pages of its `lightmap.size`: its pages are baked at that size, unless the graph's `baking.resolution` says one
TEST(GraphLightmaps_AShapesFilesPageIsItsLightmapSizeForItsBakerToo, {
	const uf::stl::string folder = "user://tmp/zz_graph_shapes/", path = folder + "room.shapes";
	uf::vfs::mkdir( folder );
	const uf::stl::string text = R"({ "lightmap": { "size": 256 }, "nodes": [ { "name": "floor", "box": [ 4, 0.2, 4 ], "at": [ 0, 0, 0 ] } ] })";
	uf::vfs::write( path, text.data(), text.size() );
	{
		const auto store = std::make_shared<uf::Component>();
		RendererScene drawn( *store );
		SharedRead own( store, path, R"({ "key": "Own" })" ), set( store, path, R"({ "key": "Set", "baking": { "resolution": 512 } })" );
		EXPECT_EQ( own.model()->lightmaps.page.x, 256u );
		EXPECT_EQ( own.root.getComponent<ext::BakingBehavior::Metadata>().size.x, 256u );
		EXPECT_EQ( set.model()->lightmaps.page.x, 512u );
		EXPECT_EQ( set.root.getComponent<ext::BakingBehavior::Metadata>().size.x, 512u );
	}
	uf::vfs::remove( path );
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
	EXPECT_TRUE( faster.model() == a.model() ); // instance settings do not shape the model
	EXPECT_TRUE( culled.model() == a.model() );
	EXPECT_TRUE( uf::graph::drawDefaultsOf( culled.root ).cull == uf::renderer::Cull::NONE && uf::graph::drawDefaultsOf( a.root ).cull == uf::renderer::Cull::BACK ); // per instance
	EXPECT_EQ( a.model()->key, uf::stl::string( "Shared" ) );
	EXPECT_EQ( other.model()->key, uf::stl::string( "Other" ) );
})
// a material delta on one instance makes its material its own: another instance of the model, read before or after under the same key, draws with the
// import's (`test GraphShare`)
TEST(GraphShare_AnInstancesMaterialDeltaIsItsOwnMaterial, {
	const auto path = ::shareable();
	const auto store = std::make_shared<uf::Component>();
	const auto& resources = store->getComponent<uf::graph::Resources>();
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
	// its names were released, so the model is rebuilt rather than reused
	SharedRead c( store, path, R"({ "key": "Shared" })" );
	EXPECT_TRUE( c.model() != b.model() );
	EXPECT_EQ( ::heldOf( resources, *c.model() ), size_t(3) );
})
// the scene's player is spawned by the scene's own instance, its map: an instance entering under it, a prop or a map of another file, spawns none
TEST_WHEN(GraphEnter_AnInstanceUnderTheSceneSpawnsNoPlayer, !uf::scene::current().findByName( "Player" ), {
	auto& scene = uf::scene::current();
	auto* root = new uf::Object;
	scene.addChild( *root );
	root->setName( "zz graph spawn bench" );
	root->initialize();
	uf::graph::Staged staged;
	{
		auto& model = uf::graph::ownModel( staged.import );
		model.uri = "zz_graph_spawn";
		model.root.children = { 0 };
		uf::graph::builderOf( staged.import, model.nodes.emplace_back() ).name( "info_player_start" ).position( { 5, 0, 0 } );
	}
	uf::graph::describe( staged.import );
	staged.root = new uf::Object;
	uf::graph::instantiate( staged.import, *staged.root );
	EXPECT_TRUE( uf::graph::enter( *root, staged ) );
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
	auto& resources = uf::graph::ofCurrentScene<uf::graph::Resources>();
	const size_t materials = resources.materials.live();
	uf::graph::Staged staged;
	staged.import.layers = { ::graphLayer( R"({ "key": "Staged", "stream": { "enabled": false } })" ) };
	uf::graph::stage( staged, path );
	EXPECT_TRUE( staged.root && uf::graph::instanceOf( std::as_const( *staged.root ) ) && !staged.root->hasParent() );
	if ( !staged.root ) return;
	EXPECT_EQ( resources.materials.live(), materials );
	EXPECT_EQ( resources.shared.models.count( staged.import.sharedAs ), size_t(0) );
	EXPECT_TRUE( staged.import.store && staged.import.store->getComponent<uf::graph::Resources>().materials.live() == 1 );
	EXPECT_FALSE( staged.import.model->built || staged.import.model->published );
	EXPECT_TRUE( uf::graph::place( staged.import, *staged.root ) );
	EXPECT_EQ( resources.materials.live(), materials + 1 );
	EXPECT_TRUE( staged.import.model->built && staged.import.model->published && !staged.import.store );
	EXPECT_EQ( resources.shared.models.count( staged.import.sharedAs ), size_t(1) );
	EXPECT_TRUE( ::releaseInstance( *staged.root ) );
	EXPECT_EQ( resources.materials.live(), materials );
})
// a shared model is published, another thread's loader may take it, so it is never changed in place: an instance changes an unpublished copy, then in place
TEST(GraphShare_APublishedModelIsChangedOnlyInACopy, {
	const auto path = ::shareable();
	const auto store = std::make_shared<uf::Component>();
	RendererScene drawn( *store );
	SharedRead a( store, path, R"({ "key": "Shared" })" ), b( store, path, R"({ "key": "Shared" })" );
	const auto shared = a.model();
	EXPECT_TRUE( shared->published && b.model() == shared );
	auto& own = uf::graph::ownModel( b.root );
	own.lightmaps.pages = 7;
	EXPECT_TRUE( b.model() != shared && !b.model()->published );
	EXPECT_EQ( shared->lightmaps.pages, 0u );
	EXPECT_TRUE( &uf::graph::ownModel( b.root ) == &own ); // its own now: in place
	EXPECT_EQ( b.model()->nodes.size(), shared->nodes.size() );
})
// what the game removed of an instance stays removed as its asset is read again (reloadAsset: unload, then the new instance enters), never started
TEST(GraphShare_ANodeTheGameRemovedStaysRemovedAsItsAssetIsReadAgain, {
	const auto path = ::shareable();
	auto& scene = uf::scene::current();
	uf::Object* viewer = scene.findByName( "Player" ) ? NULL : new uf::Object; // or the instance spawns the scene's player
	if ( viewer ) { viewer->setName( "Player" ); scene.addChild( *viewer ); scene.invalidateGraph(); }
	auto* root = new uf::Object;
	scene.addChild( *root );
	root->setName( "zz graph removed bench" );
	root->initialize();
	const auto read = [&]{
		uf::graph::Staged staged;
		staged.import.layers = { ::graphLayer( R"({ "key": "Removed", "stream": { "enabled": false } })" ) };
		staged.import.uri = path;
		uf::graph::stage( staged, path );
		return uf::graph::enter( *root, staged );
	};
	EXPECT_TRUE( read() );
	auto* lamp = uf::graph::entityOf( *root, 1 );
	EXPECT_TRUE( lamp != NULL );
	if ( lamp ) lamp->queueDeletion(); // the game takes it out
	EXPECT_TRUE( uf::graph::gone( *root, 1 ) );
	uf::graph::unload( *root );
	EXPECT_TRUE( read() );
	EXPECT_TRUE( uf::graph::gone( *root, 1 ) );
	EXPECT_TRUE( uf::graph::entityOf( *root, 1 ) == NULL );
	EXPECT_TRUE( uf::graph::entityOf( *root, 0 ) != NULL );
	root->queueDeletion();
	if ( viewer ) { viewer->queueDeletion(); scene.invalidateGraph(); }
})
TEST(GraphShare_AModelWhoseBuildPutAmbientProbesUnderItsBuildersTokenIsNotShared, {
	const auto path = ::shareable( true );
	const auto store = std::make_shared<uf::Component>();
	const auto& probes = store->getComponent<pod::AmbientProbes>();
	RendererScene drawn( *store );
	SharedRead a( store, path, R"({ "key": "Lit" })" ), b( store, path, R"({ "key": "Lit" })" );
	EXPECT_TRUE( a.model()->tagged );
	EXPECT_TRUE( a.model() != b.model() );
	EXPECT_EQ( uf::graph::ambient::count( probes, a.token() ), size_t(1) );
	EXPECT_EQ( uf::graph::ambient::count( probes, b.token() ), size_t(1) );
	EXPECT_TRUE( ::releaseInstance( a.root ) );
	EXPECT_EQ( uf::graph::ambient::count( probes, b.token() ), size_t(1) );
})
#endif
