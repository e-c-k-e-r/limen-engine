// renderer glue, limen::graph::Drawn: a mesh per key, an object per drawn entity, and the draws, materials, textures and images sent to it
#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/animated.h>
#include <limen/engine/graph/visibility.h>
#include <limen/engine/graph/residency.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/debug/profile.h>

#include <algorithm>
#include <mutex>

#include "graph_internal.h"
#include "../baking/behavior.h"

using namespace graphdetail;

namespace {
	std::mutex touchedMutex; // touched off the tick's thread too

	// each draw's box from its vertices: an importer's is its grid cell, which a triangle binned by its middle can stick out of and be culled
	bool vertexBounds( const limen::Mesh& mesh, size_t draws, limen::stl::vector<pod::Instance::Bounds>& out ) {
		if ( mesh.buffer_views.size() < draws ) return false;
		out.assign( draws, pod::Instance::Bounds{} );
		bool any = false;
		for ( size_t drawID = 0; drawID < draws; ++drawID ) {
			const auto& view = mesh.buffer_views[drawID];
			if ( !view.has( "position" ) || !view["position"].valid() || view.vertex.count == 0 ) { out[drawID].padding1 = -1.0f; continue; }
			pod::Vector3f lo = { std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max() }, hi = -lo;
			for ( size_t v = 0; v < view.vertex.count; ++v ) {
				const pod::Vector3f p = limen::mesh::fetchVertex( view, view["position"], v );
				lo = limen::vector::min( lo, p ); hi = limen::vector::max( hi, p );
			}
			if ( !( lo.x <= hi.x && lo.y <= hi.y && lo.z <= hi.z ) ) { out[drawID].padding1 = -1.0f; continue; }
			auto& bounds = out[drawID];
			bounds.min = lo; bounds.max = hi;
			bounds.center = ( lo + hi ) * 0.5f; bounds.extent = limen::vector::abs( hi - lo ) * 0.5f;
			bounds.padding1 = 1.0f;
			any = true;
		}
		return any;
	}

	// its draw state from its instance's draw defaults, its model's winding, its baker and its overrides
	limen::renderer::DrawState stateOf( limen::Object& root, limen::Object& entity, const limen::stl::vector<pod::Primitive>& primitives ) {
		const auto& materials = limen::graph::ofHolder<limen::graph::Resources>( root ).materials;
		const auto& defaults = limen::graph::drawDefaultsOf( root );
		const auto& name = entity.name();
		const auto& overrides = entity.getComponent<pod::Drawable>().overrides;

		limen::renderer::DrawState state;
		state.clockwise = limen::graph::modelOf( root ).clockwise;
		state.cull = defaults.cull;
		state.sky = name == "skybox" || overrides.sky;
		if ( !state.sky && defaults.view > 0.0f ) state.view = defaults.view * ( 3.14159265358979f / 180.0f );
		const uint8_t face = overrides.face != 0xFF ? overrides.face : defaults.frontFace;
		if ( face == limen::graph::DrawDefaults::CW ) state.clockwise = true;
		else if ( face == limen::graph::DrawDefaults::CCW ) state.clockwise = false;
		if ( overrides.cull != 0xFF ) state.cull = (limen::renderer::Cull) overrides.cull;
		// two-sided or blended materials; all of what it draws added (none solid, none blended over: a tool's, unseen, aside): no depth written
		bool added = false, other = false;
		if ( name != "worldspawn" ) for ( auto& primitive : primitives ) {
			const auto materialID = primitive.instance.materialID;
			if ( materialID >= materials.keys.size() ) continue;
			auto found = materials.map.find( materials.keys[materialID] );
			if ( found == materials.map.end() ) continue;
			const auto& material = found->second;
			if ( material.modeCull == pod::Material::CullMode::NONE ) state.cull = limen::renderer::Cull::NONE;
			// forward tests the world's depth; sky is seen through the sky camera
			if ( ( material.modeAlpha == pod::Material::AlphaMode::BLEND || material.modeAlpha == pod::Material::AlphaMode::ADDITIVE ) && !state.sky && !( state.view > 0.0f ) ) state.forward = true;
			if ( material.modeAlpha == pod::Material::AlphaMode::ADDITIVE ) added = true;
			else if ( !( material.colorBase[3] == 0.0f && material.indexAlbedo < 0 ) ) other = true;
		}
		state.depthWrite = !( state.forward && added && !other );
		state.skinned = defaults.skinned;
		state.instanced = !defaults.separate;
		state.baking = root.hasComponent<limen::BakingBehavior::State>() && root.getComponent<limen::BakingBehavior::State>().active;

		// shaders
		const auto& shaders = defaults.shaders;
		const limen::stl::string folder = limen::io::directory( limen::graph::fileOf( root ) ); // its own file's folder
		limen::stl::string vertex = shaders.vertex;
		if ( state.skinned ) vertex = limen::string::replace( vertex, "vert", "skinned.vert" );
		if ( state.instanced ) vertex = limen::string::replace( vertex, "vert", "instanced.vert" );
		state.vertex = entity.resolveURI( vertex, folder );
		if ( shaders.geometry != "" ) state.geometry = entity.resolveURI( shaders.geometry, folder );
		const limen::stl::string dir = state.forward ? "/base/graph/" : "/graph/base/";
		const limen::stl::string fragment = shaders.fragment.empty() ? FMT_FORMAT( "{}/{}", dir, "frag.spv" ) : shaders.fragment;
	#if !LIMEN_ENV_DREAMCAST
		state.fragment = entity.resolveURI( overrides.fragment.empty() ? fragment : overrides.fragment, folder );
	#else
		state.fragment = entity.resolveURI( fragment, folder );
	#endif
		state.depth = entity.resolveURI( shaders.depth, folder );
		if ( !shaders.culling.empty() ) state.culling = entity.resolveURI( shaders.culling, folder ); // none: the backend's
		state.skinning = entity.resolveURI( shaders.skinning, folder );
		return state;
	}

}


limen::renderer::MeshId graphdetail::meshIdOf( limen::graph::Drawn& drawn, const limen::graph::Resources& resources, const limen::stl::string& key ) {
	auto& id = drawn.meshIds[key];
	if ( !id ) {
		auto found = resources.meshes.map.find( key );
		if ( found != resources.meshes.map.end() ) id = limen::renderer::registerMesh( found->second );
	}
	return id;
}

limen::renderer::ObjectId graphdetail::addObject( limen::Object& root, const pod::Node& node, limen::Object& entity, const pod::Instance::Object& value, bool follows ) {
	const auto& model = limen::graph::modelOf( root );
	if ( node.mesh < 0 || node.mesh >= (int32_t) model.meshes.size() ) return 0;
	auto& holder = limen::graph::holderOf( root );
	auto& resources = holder.getComponent<limen::graph::Resources>();
	auto& drawn = holder.getComponent<limen::graph::Drawn>();
	auto& drawable = entity.getComponent<pod::Drawable>();
	if ( drawable.object ) limen::drawable::remove( drawable.object );

	// its node's mesh, or the one of its model it is drawn with
	const bool with = !drawable.with.empty() && std::find( model.meshes.begin(), model.meshes.end(), drawable.with ) != model.meshes.end();
	drawable.key = with ? drawable.with : model.meshes[node.mesh];
	drawable.joints = 0 <= node.skin && node.skin < (int32_t) model.skins.size() ? (uint32_t) resources.skins[model.skins[node.skin]].joints.size() : 0;
	const auto& name = limen::graph::nameOf( model, (int32_t) ( &node - model.nodes.data() ) );
	drawable.still = name == "worldspawn" || name == "skybox" || drawable.overrides.still;
	const auto object = limen::drawable::add( entity, drawn.scene, graphdetail::meshIdOf( drawn, resources, drawable.key ), value, follows );
	if ( object ) limen::graph::touch( drawn, drawable.key );
	return object;
}
limen::renderer::ObjectId limen::graph::objectOf( const limen::Object* entity ) {
	const auto* drawable = entity ? entity->getComponentPointer<pod::Drawable>() : NULL;
	return drawable ? drawable->object : 0;
}

void graphdetail::drawMesh( limen::Object& root, limen::Object& entity ) {
	auto& drawable = entity.getComponent<pod::Drawable>();
	if ( !drawable.object || !drawable.mesh ) return;
	auto& drawn = limen::graph::ofHolder<limen::graph::Drawn>( root );
	// the renderer draws a mesh one way: its key's first drawer's state, kept for the rest and a restart
	auto [ state, first ] = drawn.states.try_emplace( drawable.key );
	if ( first ) {
		const auto& primitives = limen::graph::ofHolder<limen::graph::Resources>( root ).primitives;
		auto found = primitives.map.find( drawable.key );
		static const limen::stl::vector<pod::Primitive> none;
		state->second = ::stateOf( root, entity, found == primitives.map.end() ? none : found->second );
	}
	drawable.drawn = true;
	limen::renderer::drawMesh( drawn.scene, drawable.mesh, state->second );
}
size_t limen::graph::redraw( limen::Object& root ) {
	limen::stl::vector<limen::Object*> drawers;
	const size_t count = limen::graph::modelOf( root ).nodes.size();
	for ( size_t index = 0; index < count; ++index ) {
		auto* entity = limen::graph::entityOf( root, (int32_t) index );
		if ( !entity || !entity->hasComponent<pod::Drawable>() ) continue;
		const auto& drawable = entity->getComponent<pod::Drawable>();
		if ( drawable.object && drawable.drawn ) drawers.emplace_back( entity );
	}
	// drawn again with the current state
	auto& states = limen::graph::ofHolder<limen::graph::Drawn>( root ).states;
	for ( auto* entity : drawers ) {
		const auto& drawable = entity->getComponent<pod::Drawable>();
		limen::renderer::undrawMesh( drawable.mesh );
		states.erase( drawable.key );
	}
	for ( auto* entity : drawers ) graphdetail::drawMesh( root, *entity );
	return drawers.size();
}

// touched keys' draws sent as copies boxed by their vertices, then the materials and textures; resources locked
void limen::graph::sendDraws( limen::graph::Drawn& drawn, limen::graph::Resources& resources ) {
	limen::stl::unordered_set<limen::stl::string> touched;
	bool all = false;
	{
		std::lock_guard<std::mutex> lock( ::touchedMutex );
		touched.swap( drawn.touched );
		all = drawn.touchedAll;
		drawn.touchedAll = false;
	}
	int64_t sent = 0;
	for ( auto& [ key, meshId ] : drawn.meshIds ) {
		if ( !meshId || ( !all && touched.count( key ) == 0 ) ) continue;
		auto primitives = resources.primitives.map.find( key );
		if ( primitives == resources.primitives.map.end() ) continue;
		auto draws = primitives->second;
		auto& bounds = drawn.bounds[key];
		if ( bounds.size() != draws.size() ) {
			auto mesh = resources.meshes.map.find( key );
			if ( mesh == resources.meshes.map.end() || !::vertexBounds( mesh->second, draws.size(), bounds ) ) bounds.clear();
		}
		for ( size_t i = 0; i < bounds.size() && i < draws.size(); ++i ) if ( bounds[i].padding1 == 1.0f ) draws[i].instance.bounds = bounds[i];
		limen::renderer::setDraws( drawn.scene, meshId, draws );
		++sent;
	}
	limen::profile::count( "graph draws given", sent );

	static thread_local limen::stl::vector<pod::Material> materials;
	static thread_local limen::stl::vector<pod::Texture> textures;
	materials.clear(); textures.clear();
	for ( auto& key : resources.materials.keys ) materials.emplace_back( resources.materials.map[key] );
	for ( auto& key : resources.textures.keys ) textures.emplace_back( resources.textures.map[key] );
	limen::renderer::setMaterials( drawn.scene, materials );
	limen::renderer::setTextures( drawn.scene, textures );
}
// each frame: images read unlocked, the sky's key under the lock
void limen::graph::sendImages( const limen::graph::Drawn& drawn, limen::graph::Resources& resources, const limen::graph::Scenery& scenery, const limen::graph::ImageFeeds* feeds ) {
	static thread_local limen::stl::vector<limen::renderer::TextureId> flat, cubes;
	flat.clear(); cubes.clear();
	limen::stl::string skyKey; { std::lock_guard<std::mutex> lock( *resources.mutex ); skyKey = scenery.sky; }
	int32_t sky = -1;
	for ( auto& key : resources.images.keys ) {
		auto& image = resources.images.map[key];
		if ( image.kind == limen::renderer::TextureKind::FLAT ) {
			// (one that shows a feed: what the feed drew, once it draws)
			limen::renderer::TextureId texture = image.texture;
			if ( feeds && !feeds->shows.empty() ) if ( const auto show = feeds->shows.find( key ); show != feeds->shows.end() ) {
				if ( const auto drawn = feeds->drawn.find( show->second ); drawn != feeds->drawn.end() && drawn->second ) texture = drawn->second;
			}
			flat.emplace_back( texture );
		}
		else if ( image.kind == limen::renderer::TextureKind::CUBE ) {
			if ( !skyKey.empty() && key == skyKey && image.texture ) sky = (int32_t) cubes.size();
			cubes.emplace_back( image.texture );
		}
	}
	limen::renderer::setImages( drawn.scene, flat, cubes, sky );
}

void limen::graph::touch( limen::graph::Drawn& drawn, const limen::stl::string& key ) {
	{
		std::lock_guard<std::mutex> lock( ::touchedMutex );
		drawn.touched.insert( key );
	}
	drawn.stale = true;
}
void limen::graph::touch( limen::graph::Drawn& drawn ) {
	{
		std::lock_guard<std::mutex> lock( ::touchedMutex );
		drawn.touchedAll = true;
	}
	drawn.stale = true;
}
void limen::graph::touch( limen::Object& root ) {
	auto& drawn = limen::graph::ofHolder<limen::graph::Drawn>( root );
	{
		std::lock_guard<std::mutex> lock( ::touchedMutex );
		for ( const auto& name : limen::graph::modelOf( root ).meshes ) drawn.touched.insert( name );
	}
	drawn.stale = true;
}

bool limen::graph::setHidden( limen::Object& root, const pod::Node& node, bool hidden ) {
	const auto& model = limen::graph::modelOf( root );
	auto* entity = limen::graph::entityOf( root, (int32_t) ( &node - model.nodes.data() ) );
	const auto object = limen::graph::objectOf( entity );
	if ( !object || node.mesh < 0 || node.mesh >= (int32_t) model.meshes.size() ) return false;
	auto& holder = limen::graph::holderOf( root );
	auto& residency = holder.getComponent<limen::graph::Residency>();
	auto& drawable = entity->getComponent<pod::Drawable>();
	std::lock_guard<std::mutex> lock( *holder.getComponent<limen::graph::Resources>().mutex );
	drawable.wanted = false;
	if ( !hidden ) {
		// shown once its mesh is back
		auto given = residency.meshes.find( model.meshes[node.mesh] );
		if ( given != residency.meshes.end() ) {
			drawable.wanted = true;
			if ( given->second == limen::graph::MESH_EVICTED ) given->second = limen::graph::MESH_LOADING;
			holder.getComponent<limen::graph::Drawn>().stale = true;
			return false;
		}
	}
	if ( limen::renderer::isHidden( object ) == hidden ) return false;
	limen::renderer::setHidden( object, hidden );
	return true;
}
size_t limen::graph::hiddenCount( const limen::graph::Drawn& drawn ) {
	return limen::renderer::hiddenObjects( drawn.scene );
}
bool limen::graph::drawWith( limen::Object& entity, const limen::stl::string& key ) {
	limen::Object* root = NULL;
	const auto* node = limen::graph::nodeOf( entity, &root );
	if ( !node || !root || !limen::graph::objectOf( &entity ) ) return false;
	const auto& model = limen::graph::modelOf( *root );
	if ( node->mesh < 0 || node->mesh >= (int32_t) model.meshes.size() || std::find( model.meshes.begin(), model.meshes.end(), key ) == model.meshes.end() ) return false;
	auto& drawable = entity.getComponent<pod::Drawable>();
	drawable.with = key == model.meshes[node->mesh] ? "" : key;
	if ( drawable.key == key ) return true;
	// a new object of the mesh where the last was, hidden as it was
	std::lock_guard<std::mutex> lock( *limen::graph::ofHolder<limen::graph::Resources>( *root ).mutex );
	const bool hidden = limen::renderer::isHidden( drawable.object );
	const bool drawn = drawable.drawn;
	if ( !graphdetail::addObject( *root, *node, entity ) ) return false;
	if ( drawn ) graphdetail::drawMesh( *root, entity );
	if ( hidden ) limen::renderer::setHidden( drawable.object, true );
	return true;
}
