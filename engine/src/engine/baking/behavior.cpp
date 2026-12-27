#include <algorithm>
#include <limen/config.h>
#include <limen/engine/description/description.h>
#include "behavior.h"

#include <limen/utils/window/window.h>
#include <limen/utils/thread/thread.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/ext/texconv/texconv.h>

#include "../scene/ext_behavior.h"
#include <limen/engine/light/behavior.h>
#include <limen/utils/time/time.h>
#include <limen/utils/init/init.h>
#include <limen/engine/property/entity.h>
#include <limen/engine/record/entity.h>
#include <limits>


#define LIMEN_BAKER_SAVE_MULTITHREAD 0 // really slow

// bakes a root's lightmaps with limen::renderer::bake, the scene's shadow limits raised meanwhile; once drawn and triggered, writes them as images, then continues or quits
LIMEN_BEHAVIOR_REGISTER_CPP(limen::BakingBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::BakingBehavior, ticks = true, renders = false, thread = "")
#define this (&self)
void limen::BakingBehavior::initialize( limen::Object& self ) {
	auto& metadata = this->getComponent<limen::BakingBehavior::State>();
	if ( !limen::renderer::caps().bake ) {
		LIMEN_MSG_WARNING( "lightmap baking: the renderer cannot bake" );
		return;
	}
	auto& scene = limen::scene::current();
	auto& sceneMetadata = scene.getComponent<limen::ExtSceneBehavior::State>();

	metadata.previous.lights = sceneMetadata.light.max;
	metadata.previous.shadows = sceneMetadata.shadow.max;
	metadata.previous.update = sceneMetadata.shadow.update;

	sceneMetadata.light.max = metadata.max.shadows;
	sceneMetadata.shadow.max = metadata.max.shadows;
	sceneMetadata.shadow.update = metadata.max.shadows;
	sceneMetadata.shadow.world.covers = true; // the box of the scene's models as they load, see tick
	LIMEN_MSG_DEBUG_IN(Scene, "Temporarily altering shadow limits...");

	// read after the scene's limits are set, so its `shadows` default is not theirs; its own `baking`, else its root's `graph.baking`
	// an instance root's was read when the instance was created, over its import's
	if ( !this->hasComponent<limen::graph::Instance>() && !limen::description::load( self, metadata ) ) limen::description::load( self, State::ofGraph(), &metadata );
	limen::BakingBehavior::loaded( metadata );

	this->addHook( "entity:PostInitialization.%UID%", [&](){
		auto& scene = limen::scene::current();
		auto& sceneMetadata = scene.getComponent<limen::ExtSceneBehavior::State>();
		metadata.output = this->resolveURI( metadata.file, metadata.root );

		limen::renderer::BakeDesc desc = metadata.desc;
		desc.size = metadata.size;
		desc.layers = metadata.max.layers;
		metadata.bake = limen::renderer::bake( limen::graph::ofCurrentScene<limen::graph::Drawn>().scene, desc );
		if ( !metadata.bake ) { LIMEN_MSG_WARNING( "lightmap baking: the renderer did not start it" ); }
		else { LIMEN_MSG_DEBUG_IN(Scene, "Baking {} lightmaps", metadata.max.layers); }
	});

	// a restart drops a running bake; it is requested again from the next renderer
	this->addHook( "renderer:Lost", [&](){
		if ( !metadata.bake ) return;
		metadata.bake = 0;
		metadata.start.asked = false;
		metadata.start.at = limen::time::current + 2.0;
	});

	metadata.start.at = limen::time::current + 2.0;
}
void limen::BakingBehavior::tick( limen::Object& self ) {
	auto& metadata = this->getComponent<limen::BakingBehavior::State>();
	// start once the static lights it bakes are all present with maps drawn, or after waiting long enough
	if ( !metadata.start.asked && metadata.start.at > 0 && limen::time::current >= metadata.start.at ) {
		size_t lights = 0;
		bool drawn = true;
		for ( auto* entity : limen::scene::current().getGraph() ) {
			if ( !entity->hasComponent<limen::LightBehavior::State>() ) continue;
			auto& light = entity->getComponent<limen::LightBehavior::State>();
			if ( light.dynamic || light.type <= limen::LightBehavior::NONE || light.power * light.level <= 0 ) continue; // dynamic or dark: not baked
			++lights;
			if ( light.cast && light.map.enabled && light.drawn.frame == 0 ) drawn = false; // once requested it is drawn that frame or the next, before the bake pass, which is built a frame before it draws
		}
		if ( lights != metadata.start.lights ) { metadata.start.lights = lights; metadata.start.changed = limen::time::current; }
		// the world box for a sun's map during the bake: the scene's model bounds now; a grown box restarts the settle
		{
			auto& world = limen::scene::current().getComponent<limen::ExtSceneBehavior::State>().shadow.world;
			constexpr float big = std::numeric_limits<float>::max();
			pod::AABB box{ .min = { big, big, big }, .max = { -big, -big, -big } };
			limen::scene::current().process( [&]( limen::Entity* entity ) {
				if ( !limen::graph::instanceOf( std::as_const( *entity ) ) ) return;
				const auto bounds = limen::graph::bounds( *entity );
				if ( bounds.min.x <= bounds.max.x ) { box.min = limen::vector::min( box.min, bounds.min ); box.max = limen::vector::max( box.max, bounds.max ); }
			});
			if ( box.min.x <= box.max.x && ( world.min.x > world.max.x || limen::vector::norm( box.min - world.min ) + limen::vector::norm( box.max - world.max ) > 0.01f ) ) { world.min = box.min; world.max = box.max; metadata.start.changed = limen::time::current; }
		}
		const bool settled = limen::time::current - metadata.start.changed >= metadata.start.settle;
		const bool late = limen::time::current - metadata.start.at >= metadata.start.wait;
		const bool ready = lights > 0 && settled && drawn; // zero is not ready: lights may load later as assets
		if ( ready || late ) {
			if ( !ready ) LIMEN_MSG_WARNING( "lightmap baking: starting after {} s without every light ready ({} static lights)", metadata.start.wait, lights );
			metadata.start.asked = true;
			this->callHook( "entity:PostInitialization.%UID%" );
		}
		return;
	}
	if ( !metadata.bake || metadata.initialized.map ) return;
	auto& scene = limen::scene::current();
	auto& sceneMetadata = scene.getComponent<limen::ExtSceneBehavior::State>();

	if ( !limen::renderer::baked( metadata.bake ) ) return;
	if ( !metadata.accumulated ) {
		metadata.accumulated = true;
		LIMEN_MSG_DEBUG_IN(Scene, "Finished the lightmaps");
	}
	bool save = false;
	TIMER(1.0, metadata.trigger.mode == "rendered" || (metadata.trigger.mode == "key" && limen::Window::isKeyPressed(metadata.trigger.value)) ) {
		save = true;
	}
	if ( !save ) return;

	LIMEN_MSG_DEBUG_IN(Scene, "Baking...");
	limen::stl::vector<pod::Image> images;
	for ( size_t i = 0; i < metadata.max.layers; ++i ) images.emplace_back( limen::renderer::bakedLayer( metadata.bake, i ) );
	limen::renderer::destroyBake( metadata.bake );
	metadata.bake = 0;
	// a page the renderer could not read back (no memory for its copy) is not written: nothing over a bake there was, nothing made of nothing
	const size_t read = (size_t) std::count_if( images.begin(), images.end(), []( const pod::Image& image ) { return !image.pixels.empty() && image.size.x > 0 && image.size.y > 0; } );
	if ( read < images.size() ) {
		LIMEN_MSG_ERROR( "lightmap baking: {} of {} pages of {} could not be read back; none is written", images.size() - read, images.size(), metadata.output );
		images.clear();
	}
	// fill texels between charts and past slanted edges from their neighbours, `baking.dilate` texels out
	for ( auto& image : images ) limen::lightmap::dilate( image, metadata.dilate );

	// ambient probes for moving things, sampled from the lightmaps of each model these pages are its own of into `<model>.probes` beside it
	// before the images are written: the Dreamcast conversion modifies them
	limen::scene::current().process( [&]( limen::Entity* entity ) {
		if ( !limen::graph::instanceOf( std::as_const( *entity ) ) ) return;
		if ( !images.empty() && limen::io::resolveURI( limen::graph::lightmapsOf( *entity ), limen::io::directory( limen::graph::fileOf( *entity ) ) ) == metadata.output ) limen::graph::bakeAmbient( *entity, images );
	});

#if LIMEN_BAKER_SAVE_MULTITHREAD
	auto tasks = limen::thread::schedule(true);
#else
	auto tasks = limen::thread::schedule(false);
#endif
	for ( size_t i = 0; i < images.size(); ++i ) {
		tasks.queue([&, i]{
			auto& image = images[i];
			limen::stl::string filename = limen::string::replace( metadata.output, "%i", TO_STRING(i) );
			bool status = limen::image::save( image, filename );
			LIMEN_MSG_DEBUG_IN(Scene, "Writing to {}: {}", filename, status);

		// export DC's .dtex, see ext::texconv::dreamcast
		#if LIMEN_USE_DC_TEXCONV
			ext::texconv::save( ext::texconv::dreamcast( image, true ), filename, false ); // lightmap.N.dtex: replaces the name's last extension
		#endif
		});
	}
	limen::thread::execute( tasks );

	LIMEN_MSG_DEBUG_IN(Scene, "Baked.");
	metadata.initialized.map = true;

	sceneMetadata.light.max = metadata.previous.lights;
	sceneMetadata.shadow.max = metadata.previous.shadows;
	sceneMetadata.shadow.update = metadata.previous.update;
	sceneMetadata.shadow.world.covers = false;

	LIMEN_MSG_DEBUG_IN(Scene, "Reverted shadow limits");

	// done: unbinds itself after this tick, from a root or a dedicated baker entity, which its creator removes
	const size_t uid = this->uid();
	limen::thread::queue( limen::thread::mainThreadName, [uid]{
		if ( auto* entity = limen::Entity::find( uid ) ) limen::instantiator::detach( "BakingBehavior", *entity );
	});

	if ( metadata.trigger.quits ) {
		LIMEN_MSG_DEBUG_IN(Engine, "Termination after lightmap baking requested.");
		limen::scene::current().queueHook("system:Quit");
	}
}
void limen::BakingBehavior::render( limen::Object& self ){}
void limen::BakingBehavior::destroy( limen::Object& self ){
	auto& metadata = this->getComponent<limen::BakingBehavior::State>();
	if ( !metadata.initialized.map && limen::scene::current().hasComponent<limen::ExtSceneBehavior::State>() ) limen::scene::current().getComponent<limen::ExtSceneBehavior::State>().shadow.world.covers = false; // abandoned before done
	limen::renderer::destroyBake( metadata.bake );
	metadata.bake = 0;
}
#undef this
const limen::property::Table& limen::BakingBehavior::State::properties() {
	using Self = limen::BakingBehavior::State;
	static const auto table = limen::property::table<Self>( "baking", {
		LIMEN_PROPERTY( size, "baking.resolution", "lightmap size, texels" ),
		LIMEN_PROPERTY( max.layers, "baking.layers", "lightmap count" ).min( 1 ),
		LIMEN_PROPERTY( file, "baking.output", "output path (%i = layer)" ).file(),
		LIMEN_PROPERTY( root, "baking.root", "output base folder (the graph's)" ),
		LIMEN_PROPERTY( desc.samples, "baking.samples", "paths per texel (ray tracing)" ),
		LIMEN_PROPERTY( desc.bounces, "baking.bounces", "bounces; 0 = direct only" ),
		LIMEN_PROPERTY( desc.frame, "baking.frame", "frame time budget, ms" ).min( 1 ),
		LIMEN_PROPERTY( desc.rays, "baking.rays", "trace rays if supported (else shadow maps)" ),
		LIMEN_PROPERTY( dilate, "baking.dilate", "dilation past charts, texels" ),
		LIMEN_PROPERTY( max.shadows, "baking.shadows", "max shadows" ),
		LIMEN_PROPERTY( trigger.mode, "baking.trigger.mode", "when to write: once rendered, or on a key" ).among( { "rendered", "key" } ),
		LIMEN_PROPERTY( trigger.value, "baking.trigger.value", "trigger key" ),
		LIMEN_PROPERTY( trigger.quits, "baking.trigger.quits", "quit after writing" ),
		LIMEN_PROPERTY( start.settle, "baking.settle", "seconds lights must settle before baking" ).min( 0 ),
		LIMEN_PROPERTY( start.wait, "baking.wait", "max settle wait, seconds" ).min( 0 ),
	} );
	return table;
}
namespace {
	// older files: a number resolution is a square page, in `baking` and `graph.baking`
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
	// a root's baker reads its `graph.baking`, present whether it bakes or not, see limen::graph::instantiate; any other baker its own `baking`
	static limen::init::Registration bakingProperties( []{
		using State = limen::BakingBehavior::State;
		// settings, not recorded
		limen::property::Binding own{ &State::properties(), []( limen::Entity& e ) -> void* { return e.hasComponent<State>() && !e.hasComponent<limen::graph::Instance>() ? (void*) &e.getComponent<State>() : nullptr; }, nullptr, ::upgrade };
		own.recorded = false;
		limen::property::bind( own );
		// `enabled` changed: active follows it, whatever the lightmaps set, and redraws
		limen::property::Binding graphs{ &State::ofGraph(), []( limen::Entity& e ) -> void* {
			return e.hasComponent<limen::graph::Instance>() && e.hasComponent<State>() ? (void*) &e.getComponent<State>() : nullptr;
		}, []( limen::Entity& e, const limen::property::Property& property ) {
			if ( !( property.changes & State::BAKE ) || !e.hasComponent<limen::graph::Instance>() || !e.hasComponent<State>() ) return;
			auto& metadata = e.getComponent<State>();
			metadata.active = metadata.enabled;
			limen::graph::redraw( e );
		} };
		graphs.recorded = false;
		limen::property::bind( graphs );
		// its output is written beside the model and read from there, and a recreated baker bakes again: records keep nothing of it,
		// and it does not make its entity unrecordable
		limen::record::allow( TYPE_HASH( State ) );
	} );
}

const limen::property::Table& limen::BakingBehavior::State::ofGraph() {
	using Self = limen::BakingBehavior::State;
	static const auto table = []{
		auto t = limen::property::prefixed( properties(), "graph", "graph.baking" );
		std::erase_if( t.properties, []( const limen::property::Property& property ) { return property.name == "graph.baking.resolution"; } );
		for ( auto& property : t.properties ) if ( property.name == "graph.baking.root" || property.name == "graph.baking.layers" ) property.derive();
		t.properties.emplace_back( LIMEN_PROPERTY( enabled, "graph.baking.enabled", "bake it (unless lightmaps were loaded)" ).effects( BAKE ) );
		return t;
	}();
	return table;
}
// at least one layer
void limen::BakingBehavior::loaded( State& m ) {
	m.max.layers = std::max<size_t>( m.max.layers, 1 );
}
