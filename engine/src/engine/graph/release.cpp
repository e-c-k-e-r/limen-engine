// an instance or node released to its holder; shared resources go with their last user, leaving holes

#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/spawn.h>
#include <limen/engine/animation/animator.h>
#include <limen/engine/gi/static.h>
#include <limen/engine/object/behavior.h>
#include <limen/utils/memory/unordered_set.h>

#include <atomic>
#include <mutex>

#include "graph_internal.h"

using namespace graphdetail;

namespace {
	template<typename Map, typename Before>
	void giveBack( Map& map, const limen::stl::vector<limen::stl::string>& names, Before&& before ) {
		for ( auto& name : names ) {
			if ( !map.unshare( name ) ) continue;
			auto found = map.map.find( name );
			if ( found == map.map.end() ) continue;
			map.erase( name, before( name, found->second ) );
		}
	}
	template<typename Map>
	void giveBack( Map& map, const limen::stl::vector<limen::stl::string>& names ) {
		using T = typename decltype( Map::map )::mapped_type;
		giveBack( map, names, []( const limen::stl::string&, T& ) { return T{}; } );
	}

	// an instance's objects, or one node's, removed from the renderer; resources locked
	size_t giveBackObjects( const limen::graph::Instance* instance, limen::Component& home, const pod::Node* only ) {
		if ( !instance ) return 0;
		const auto& nodes = instance->model->nodes;
		size_t given = 0;
		for ( size_t index = only ? (size_t) ( only - nodes.data() ) : 0; index < nodes.size(); ++index ) {
			if ( only && &nodes[index] != only ) break;
			auto* entity = instance->entityOf( (int32_t) index );
			if ( !limen::graph::objectOf( entity ) ) continue;
			auto& drawable = entity->getComponent<pod::Drawable>();
			limen::drawable::remove( drawable.object );
			drawable.object = 0; drawable.drawn = false; drawable.wanted = false;
			++given;
		}
		if ( given ) home.getComponent<limen::graph::Drawn>().stale = true;
		return given;
	}

	size_t forgetLightLevels( pod::LightLayers& lights ) {
		const size_t before = lights.levels.size();
		if ( lights.atlases.empty() ) {
			lights.levels.clear(); lights.changed.clear(); lights.presetStyles = false;
			return before;
		}
		limen::stl::unordered_set<int32_t> used;
		for ( auto& pair : lights.atlases ) for ( auto& tile : pair.second ) for ( auto& layer : tile.layers ) used.insert( layer.id );
		std::erase_if( lights.levels, [&]( const auto& pair ) { return used.count( pair.first ) == 0; } );
		std::erase_if( lights.changed, [&]( int32_t id ) { return used.count( id ) == 0; } );
		return before - lights.levels.size();
	}
}

namespace {
	std::atomic<uint32_t> lastToken{ 0 };
}
uint32_t limen::graph::tokenOf( limen::Object& root ) {
	auto& token = root.getComponent<limen::graph::Instance>().hold.token;
	if ( token == 0 ) token = ++::lastToken;
	return token;
}
uint32_t limen::graph::tokenOf( limen::graph::ImportContext& import ) {
	if ( import.token == 0 ) import.token = ++::lastToken;
	return import.token;
}

bool limen::graph::release( limen::graph::Instance& instance ) {
	auto& hold = instance.hold;
	if ( hold.released || !hold.home ) return false;
	auto alive = hold.alive.lock();
	if ( !alive ) return false;
	hold.released = true;
	instance.lifetime = std::make_shared<bool>( true ); // reads still to arrive are no one's

	auto& home = *hold.home; // alive while its resources' lock is
	auto& resources = home.getComponent<limen::graph::Resources>();
	auto& drawn = home.getComponent<limen::graph::Drawn>();
	auto& residency = home.getComponent<limen::graph::Residency>();
	auto& layers = home.getComponent<pod::LightLayers>();
	auto& surfaces = home.getComponent<limen::sound::Surfaces>();
	auto& scenery = home.getComponent<limen::graph::Scenery>();
	const auto& model = *instance.model;

	size_t given = 0, probes = 0, slices = 0, levels = 0, sounds = 0;
	{
		std::lock_guard<std::mutex> lock( *alive );
		given = giveBackObjects( &instance, home, NULL );

		// its named resources, a material's surface with it
		giveBack( resources.materials, model.materials, [&]( const limen::stl::string& name, pod::Material& ) { surfaces.byMaterial.erase( name ); return pod::Material{}; } );
		giveBack( resources.textures, model.textures );
		giveBack( resources.skins, model.skins );
		giveBack( resources.animations, model.animations );
		giveBack( resources.meshes, model.meshes, [&]( const limen::stl::string& name, limen::Mesh& mesh ) {
			auto& meshIds = drawn.meshIds;
			if ( auto id = meshIds.find( name ); id != meshIds.end() ) { limen::renderer::destroyMesh( id->second ); meshIds.erase( id ); }
			drawn.bounds.erase( name );
			drawn.states.erase( name );
			residency.meshes.erase( name );
			mesh.destroy(); resources.bvhs.erase( name ); return limen::Mesh{};
		} );
		giveBack( resources.meshes, model.colliders, [&]( const limen::stl::string& name, limen::Mesh& mesh ) { mesh.destroy(); resources.bvhs.erase( name ); return limen::Mesh{}; } );
		giveBack( resources.meshes, instance.hulls, [&]( const limen::stl::string&, limen::Mesh& mesh ) { mesh.destroy(); return limen::Mesh{}; } );
		giveBack( resources.primitives, model.meshes ); // each mesh's draws, under its name
		// a removed image leaves the empty texture of its kind, so later slots keep their place
		giveBack( resources.images, model.images, [&]( const limen::stl::string&, pod::ImageTexture& image ) {
			limen::renderer::destroyTexture( image.texture );
			limen::image::clear( image.data );
			pod::ImageTexture hole;
			hole.kind = image.kind;
			return hole;
		} );
		size_t layered = 0;
		for ( const auto& name : model.images ) {
			if ( resources.images.map.count( name ) > 0 ) continue;
			layered += layers.atlases.erase( name );
		}
		if ( !scenery.sky.empty() && resources.images.map.count( scenery.sky ) == 0 ) scenery.sky.clear();

		// its unnamed data, tagged with its token
		probes = limen::graph::ambient::remove( home.getComponent<pod::AmbientProbes>(), hold.token );
		limen::graph::reflection::remove( home.getComponent<pod::ReflectionProbes>(), hold.token );
		if ( layered > 0 ) levels = forgetLightLevels( layers );
		if ( hold.token != 0 ) {
			sounds = surfaces.giveBack( hold.token );
			if ( scenery.fogOf == hold.token ) { scenery.fog = {}; scenery.fogOf = 0; }
			if ( scenery.ambientOf == hold.token ) { scenery.ambient = { NAN, NAN, NAN }; scenery.ambientOf = 0; }
			if ( scenery.bouncedOf == hold.token ) { scenery.bounced = true; scenery.bouncedOf = 0; }
		}
	#if !LIMEN_ENV_DREAMCAST
		slices = limen::gi::dropSlices( home.getComponent<limen::gi::SceneGrid>(), hold.token );
		if ( probes > 0 ) limen::gi::fieldTouched();
	#endif

		drawn.stale = true;
	}
	limen::renderer::states::rebuild = true;
	LIMEN_MSG_DEBUG_IN( Graph, "Released {}: {} of {} nodes' objects, {} ambient probes, {} slices of the static grid, {} levels of lightmap lights, {} surface sounds", model.uri, given, model.nodes.size(), probes, slices, levels, sounds );
	return true;
}

namespace {
	// the names release frees, each as many times
	template<typename R, typename F> void eachNamed( R& resources, const limen::graph::Model& model, F&& fn ) {
		fn( resources.materials, model.materials );
		fn( resources.textures, model.textures );
		fn( resources.skins, model.skins );
		fn( resources.animations, model.animations );
		fn( resources.meshes, model.meshes );
		fn( resources.meshes, model.colliders );
		fn( resources.primitives, model.meshes );
		fn( resources.images, model.images );
	}
}
bool graphdetail::holds( const limen::graph::Resources& resources, const limen::graph::Model& model ) {
	bool whole = true;
	::eachNamed( resources, model, [&]( const auto& map, const auto& names ) { for ( const auto& name : names ) whole = whole && map.map.count( name ) > 0; } );
	return whole;
}
bool graphdetail::share( limen::graph::Resources& resources, const limen::graph::Model& model ) {
	if ( !graphdetail::holds( resources, model ) ) return false;
	::eachNamed( resources, model, [&]( auto& map, const auto& names ) { for ( const auto& name : names ) map.share( name ); } );
	return true;
}

bool graphdetail::releaseNode( limen::graph::Instance& instance, const pod::Node& node, bool verbose ) {
	auto& hold = instance.hold;
	if ( hold.released || !hold.home ) return false;
	auto alive = hold.alive.lock();
	if ( !alive ) return false;
	const auto& model = *instance.model;
	size_t given = 0, slices = 0;
	{
		std::lock_guard<std::mutex> lock( *alive );
		given = giveBackObjects( &instance, *hold.home, &node );
	#if !LIMEN_ENV_DREAMCAST
		if ( given > 0 ) slices = limen::gi::dropSlices( hold.home->getComponent<limen::gi::SceneGrid>(), hold.token, (int32_t) ( &node - model.nodes.data() ) );
	#endif
	}
	if ( given == 0 ) return false;
	limen::renderer::states::rerecord = true; // (its objects' draws gone: nothing rebound)
	if ( verbose ) LIMEN_MSG_DEBUG_IN( Graph, "Released the object of {} of {}, {} slices of the static grid", limen::graph::nameOf( model, (int32_t) ( &node - model.nodes.data() ) ), model.uri, slices );
	return true;
}

bool limen::graph::release( limen::Object& root, const pod::Node& node ) {
	auto* instance = limen::graph::instanceOf( root );
	return instance && graphdetail::releaseNode( *instance, node, true );
}

bool limen::graph::release( limen::Object& entity ) {
	bool gone = false;
	if ( auto* instance = limen::graph::instanceOf( entity ) ) {
		limen::animator::unlist( entity ); // before its hold, which it was listed with, goes
		gone = limen::graph::release( *instance );
	}
	limen::Object* root = NULL;
	if ( auto* node = limen::graph::nodeOf( entity, &root ); node && root ) {
		gone = limen::graph::release( *root, *node ) || gone;
		// a despawn or update reading its node finds none, not one freed a frame later
		auto& instance = *limen::graph::instanceOf( *root );
		const auto& model = *instance.model;
		const int32_t index = (int32_t) ( node - model.nodes.data() );
		limen::graph::setEntity( *root, index, NULL );
		// the game took it out, not its region: it stays out
		if ( !instance.hold.released && !limen::graph::despawned( *root, index ) ) instance.gone.insert( limen::graph::keyOf( model, index ) );
	}
	// an instance's root: its node entities drop it, or a despawn survivor outliving it would read it freed
	if ( const auto* instance = std::as_const( entity ).getComponentPointer<limen::graph::Instance>() ) for ( auto* part : instance->entities ) {
		if ( part && part != &entity && part->hasComponent<limen::graph::Part>() ) part->getComponent<limen::graph::Part>().root = NULL;
	}
	return gone;
}
