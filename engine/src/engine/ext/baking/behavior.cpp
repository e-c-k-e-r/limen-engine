#include <uf/config.h>
#include <uf/engine/description/description.h>
#include "behavior.h"

#include <uf/utils/window/window.h>
#include <uf/utils/thread/thread.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/instantiator/instantiator.h>
#include <uf/ext/texconv/texconv.h>

#include "../scene/behavior.h"
#include "../light/behavior.h"
#include <uf/utils/time/time.h>
#include <uf/utils/singletons/pre_main.h>
#include <uf/engine/property/entity.h>
#include <limits>


#define UF_BAKER_SAVE_MULTITHREAD 0 // really slow

// a graph's lightmaps baked: the renderer draws them (uf::renderer::bake), with the scene's shadows limited to what it is lit by meanwhile; when they are drawn (and the trigger says), they are written as images and the scene goes on (or quits)
UF_BEHAVIOR_REGISTER_CPP(ext::BakingBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::BakingBehavior, ticks = true, renders = false, thread = "")
#define this (&self)
void ext::BakingBehavior::initialize( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::BakingBehavior::Metadata>();
	if ( !uf::renderer::caps().bake ) {
		UF_MSG_WARNING( "lightmap baking: the renderer cannot bake" );
		return;
	}
	auto& scene = uf::scene::getCurrentScene();
	auto& sceneMetadata = scene.getComponent<ext::ExtSceneBehavior::Metadata>();

	metadata.previous.lights = sceneMetadata.light.max;
	metadata.previous.shadows = sceneMetadata.shadow.max;
	metadata.previous.update = sceneMetadata.shadow.update;

	sceneMetadata.light.max = metadata.max.shadows;
	sceneMetadata.shadow.max = metadata.max.shadows;
	sceneMetadata.shadow.update = metadata.max.shadows;
	sceneMetadata.shadow.world.covers = true; // (its box: the scene's models', as they come in, see the start)
	UF_MSG_DEBUG_IN(Scene, "Temporarily altering shadow limits...");

	// (read after the scene's limits are set: those are its defaults', not what its `shadows` says; its own `baking`, else its graph's)
	if ( !uf::description::load( self, metadata ) ) uf::description::load( self, Metadata::ofGraph(), &metadata );
	metadata.loaded();

	this->addHook( "entity:PostInitialization.%UID%", [&](){
		auto& scene = uf::scene::getCurrentScene();
		auto& sceneMetadata = scene.getComponent<ext::ExtSceneBehavior::Metadata>();
		metadata.output = this->resolveURI( metadata.file, metadata.root );

		uf::renderer::BakeDesc desc = metadata.desc;
		desc.size = metadata.size;
		desc.layers = metadata.max.layers;
		metadata.bake = uf::renderer::bake( uf::graph::ofCurrentScene<uf::graph::Drawn>().scene, desc );
		if ( !metadata.bake ) { UF_MSG_WARNING( "lightmap baking: the renderer did not start it" ); }
		else { UF_MSG_DEBUG_IN(Scene, "Baking {} lightmaps", metadata.max.layers); }
	});

	// a restart: a bake drawing went with the renderer, asked for again with the next
	this->addHook( "renderer:Lost", [&](){
		if ( !metadata.bake ) return;
		metadata.bake = 0;
		metadata.start.asked = false;
		metadata.start.at = uf::time::current + 2.0;
	});

	metadata.start.at = uf::time::current + 2.0;
}
void ext::BakingBehavior::tick( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::BakingBehavior::Metadata>();
	// not started: the static lights (the ones it bakes) are all there and their maps drawn, or it has waited long enough
	if ( !metadata.start.asked && metadata.start.at > 0 && uf::time::current >= metadata.start.at ) {
		size_t lights = 0;
		bool drawn = true;
		for ( auto* entity : uf::scene::getCurrentScene().getGraph() ) {
			if ( !entity->hasComponent<ext::LightBehavior::Metadata>() ) continue;
			auto& light = entity->getComponent<ext::LightBehavior::Metadata>();
			if ( light.dynamic || light.type <= 0 || light.power * light.level <= 0 ) continue; // (dynamic or dark: not baked)
			++lights;
			if ( light.cast && light.map.enabled && light.drawn.frame == 0 ) drawn = false; // (asked for at least once: drawn that frame or the next, before the bake's pass, which is made a frame before it draws)
		}
		if ( lights != metadata.start.lights ) { metadata.start.lights = lights; metadata.start.changed = uf::time::current; }
		// (the world's box, for a sun's map while it goes on: the scene's models' bounds as they are now; one that grew is settled again)
		{
			auto& world = uf::scene::getCurrentScene().getComponent<ext::ExtSceneBehavior::Metadata>().shadow.world;
			constexpr float big = std::numeric_limits<float>::max();
			pod::AABB box{ .min = { big, big, big }, .max = { -big, -big, -big } };
			uf::scene::getCurrentScene().process( [&]( uf::Entity* entity ) {
				if ( !entity->hasComponent<pod::Graph>() ) return;
				const auto bounds = uf::graph::bounds( entity->getComponent<pod::Graph>() );
				if ( bounds.min.x <= bounds.max.x ) { box.min = uf::vector::min( box.min, bounds.min ); box.max = uf::vector::max( box.max, bounds.max ); }
			});
			if ( box.min.x <= box.max.x && ( world.min.x > world.max.x || uf::vector::norm( box.min - world.min ) + uf::vector::norm( box.max - world.max ) > 0.01f ) ) { world.min = box.min; world.max = box.max; metadata.start.changed = uf::time::current; }
		}
		const bool settled = uf::time::current - metadata.start.changed >= metadata.start.settle;
		const bool late = uf::time::current - metadata.start.at >= metadata.start.wait;
		const bool ready = lights > 0 && settled && drawn; // (none yet: a scene's lights may come after it, as assets)
		if ( ready || late ) {
			if ( !ready ) UF_MSG_WARNING( "lightmap baking: starting after {} s without every light ready ({} static lights)", metadata.start.wait, lights );
			metadata.start.asked = true;
			this->callHook( "entity:PostInitialization.%UID%" );
		}
		return;
	}
	if ( !metadata.bake || metadata.initialized.map ) return;
	auto& scene = uf::scene::getCurrentScene();
	auto& sceneMetadata = scene.getComponent<ext::ExtSceneBehavior::Metadata>();

	if ( !uf::renderer::baked( metadata.bake ) ) return;
	if ( !metadata.accumulated ) {
		metadata.accumulated = true;
		UF_MSG_DEBUG_IN(Scene, "Finished the lightmaps");
	}
	bool save = false;
	TIMER(1.0, metadata.trigger.mode == "rendered" || (metadata.trigger.mode == "key" && uf::Window::isKeyPressed(metadata.trigger.value)) ) {
		save = true;
	}
	if ( !save ) return;

	UF_MSG_DEBUG_IN(Scene, "Baking...");
	uf::stl::vector<uf::Image> images;
	for ( size_t i = 0; i < metadata.max.layers; ++i ) images.emplace_back( uf::renderer::bakedLayer( metadata.bake, i ) );
	uf::renderer::destroyBake( metadata.bake );
	metadata.bake = 0;
	// (what is between charts and past their slanted edges, as the light beside it: `baking.dilate` texels out)
	for ( auto& image : images ) uf::lightmap::dilate( image, metadata.dilate );

	// the light about places, from what they say of the surfaces of the models they are of (beside them, `<model>.probes`, read with them), for what moves;
	// before they are written (the Dreamcast's copy is made in them)
	{
		const auto directory = uf::io::directory( metadata.output );
		uf::scene::getCurrentScene().process( [&]( uf::Entity* entity ) {
			if ( !entity->hasComponent<pod::Graph>() ) return;
			auto& graph = entity->getComponent<pod::Graph>();
			if ( uf::io::directory( graph.name ) == directory ) uf::graph::bakeAmbient( graph, images );
		});
	}

#if UF_BAKER_SAVE_MULTITHREAD
	auto tasks = uf::thread::schedule(true);
#else
	auto tasks = uf::thread::schedule(false);
#endif
	for ( size_t i = 0; i < images.size(); ++i ) {
		tasks.queue([&, i]{
			auto& image = images[i];
			uf::stl::string filename = uf::string::replace( metadata.output, "%i", TO_STRING(i) );
			bool status = image.save(filename);
			UF_MSG_DEBUG_IN(Scene, "Writing to {}: {}", filename, status);

		// export DC's .dtex (as the Dreamcast gets a lightmap: ext::texconv::dreamcast)
		#if UF_USE_DC_TEXCONV
			ext::texconv::save( ext::texconv::dreamcast( image, true ), filename, false ); // (lightmap.N.dtex: it takes the name's last extension for its own)
		#endif
		});
	}
	uf::thread::execute( tasks );

	UF_MSG_DEBUG_IN(Scene, "Baked.");
	metadata.initialized.map = true;

	sceneMetadata.light.max = metadata.previous.lights;
	sceneMetadata.shadow.max = metadata.previous.shadows;
	sceneMetadata.shadow.update = metadata.previous.update;
	sceneMetadata.shadow.world.covers = false;

	UF_MSG_DEBUG_IN(Scene, "Reverted shadow limits");

	// done: it takes itself off what it is on (a graph's root, or a baker made for it, which whoever made it takes out), once the tick it is in is over
	const size_t uid = this->getUid();
	uf::thread::queue( uf::thread::mainThreadName, [uid]{
		if ( auto* entity = uf::Entity::find( uid ) ) uf::instantiator::unbind( "BakingBehavior", *entity );
	});

	if ( metadata.trigger.quits ) {
		ext::json::Value payload;
		payload["message"] = "Termination after lightmap baking requested.";
		uf::scene::getCurrentScene().queueHook("system:Quit", payload);
	}
}
void ext::BakingBehavior::render( uf::Object& self ){}
void ext::BakingBehavior::destroy( uf::Object& self ){
	auto& metadata = this->getComponent<ext::BakingBehavior::Metadata>();
	if ( !metadata.initialized.map && uf::scene::getCurrentScene().hasComponent<ext::ExtSceneBehavior::Metadata>() ) uf::scene::getCurrentScene().getComponent<ext::ExtSceneBehavior::Metadata>().shadow.world.covers = false; // (given up before it was done)
	uf::renderer::destroyBake( metadata.bake );
	metadata.bake = 0;
}
#undef this
const uf::property::Table& ext::BakingBehavior::Metadata::properties() {
	using Self = ext::BakingBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "baking", {
		UF_PROPERTY( size, "baking.resolution", "lightmap size, texels" ),
		UF_PROPERTY( max.layers, "baking.layers", "lightmap count" ).min( 1 ),
		UF_PROPERTY( file, "baking.output", "output path (%i = layer)" ),
		UF_PROPERTY( root, "baking.root", "output base folder (the graph's)" ),
		UF_PROPERTY( desc.samples, "baking.samples", "paths per texel (ray tracing)" ),
		UF_PROPERTY( desc.bounces, "baking.bounces", "bounces; 0 = direct only" ),
		UF_PROPERTY( desc.frame, "baking.frame", "frame time budget, ms" ).min( 1 ),
		UF_PROPERTY( desc.rays, "baking.rays", "trace rays if supported (else shadow maps)" ),
		UF_PROPERTY( dilate, "baking.dilate", "dilation past charts, texels" ),
		UF_PROPERTY( max.shadows, "baking.shadows", "max shadows" ),
		UF_PROPERTY( trigger.mode, "baking.trigger.mode", "when to write: once rendered, or on a key" ).among( { "rendered", "key" } ),
		UF_PROPERTY( trigger.value, "baking.trigger.value", "trigger key" ),
		UF_PROPERTY( trigger.quits, "baking.trigger.quits", "quit after writing" ).was( "baking.trigger.quit" ),
		UF_PROPERTY( start.settle, "baking.settle", "seconds lights must settle before baking" ).min( 0 ),
		UF_PROPERTY( start.wait, "baking.wait", "max settle wait, seconds" ).min( 0 ),
		UF_PROPERTY( cull, "baking.cull", "skip unseen" ),
	} );
	return table;
}
namespace {
	// what an older file says, as the table reads it: a number for a square page (its own baker's, its graph's)
	void upgradeOf( ext::json::Value& baking ) {
		if ( !baking.is_object() || !baking.contains( "resolution" ) || !baking["resolution"].is_number() ) return;
		const auto r = baking["resolution"].as<uint32_t>();
		baking["resolution"] = ext::json::Value();
		baking["resolution"].emplace_back( r );
		baking["resolution"].emplace_back( r );
	}
	void upgrade( ext::json::Value& json ) {
		if ( !json.is_object() ) return;
		if ( json.contains( "baking" ) ) ::upgradeOf( json["baking"] );
		if ( json.contains( "graph" ) && json["graph"].is_object() && json["graph"].contains( "baking" ) ) ::upgradeOf( json["graph"]["baking"] );
	}
	// a graph's baker (on its graph's root entity) is its graph's description's: its entity's `graph.baking` (kept whether it bakes or not: uf::graph::process);
	// another's its own `baking`
	static uf::StaticInitialization bakingProperties( []{
		using Metadata = ext::BakingBehavior::Metadata;
		// (a baker's settings: not what a record keeps)
		uf::property::Binding own{ &Metadata::properties(), []( uf::Entity& e ) -> void* { return e.hasComponent<Metadata>() && !e.hasComponent<pod::Graph>() ? (void*) &e.getComponent<Metadata>() : nullptr; }, nullptr, ::upgrade };
		own.recorded = false;
		uf::property::bind( own );
		// (`enabled` changed: active as it says now, whatever its lightmaps made it; redrawn)
		uf::property::Binding graphs{ &Metadata::ofGraph(), []( uf::Entity& e ) -> void* {
			if ( !e.hasComponent<pod::Graph>() ) return nullptr;
			auto* root = e.getComponent<pod::Graph>().rootEntity;
			return root && root->hasComponent<Metadata>() ? (void*) &root->getComponent<Metadata>() : nullptr;
		}, []( uf::Entity& e, const uf::property::Property& property ) {
			if ( !( property.changes & Metadata::BAKE ) || !e.hasComponent<pod::Graph>() ) return;
			auto& graph = e.getComponent<pod::Graph>();
			auto& metadata = graph.rootEntity->getComponent<Metadata>();
			metadata.active = metadata.enabled;
			uf::graph::redraw( graph );
		} };
		graphs.recorded = false;
		uf::property::bind( graphs );
	} );
}

const uf::property::Table& ext::BakingBehavior::Metadata::ofGraph() {
	using Self = ext::BakingBehavior::Metadata;
	static const auto table = []{
		auto t = uf::property::prefixed( properties(), "graph", "graph.baking" );
		std::erase_if( t.properties, []( const uf::property::Property& property ) { return property.name == "graph.baking.resolution"; } );
		for ( auto& property : t.properties ) if ( property.name == "graph.baking.root" || property.name == "graph.baking.layers" ) property.derive();
		t.properties.emplace_back( UF_PROPERTY( enabled, "graph.baking.enabled", "bake it (unless lightmaps were loaded)" ).effects( BAKE ) );
		return t;
	}();
	return table;
}
// at least one layer
void ext::BakingBehavior::Metadata::loaded() {
	max.layers = std::max<size_t>( max.layers, 1 );
}
