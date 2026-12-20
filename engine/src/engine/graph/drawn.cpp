// a storage's draws as the renderer has them: a mesh per key, an object per drawn entity
#include <uf/engine/graph/graph.h>
#include <uf/engine/graph/visibility.h>
#include <uf/engine/graph/residency.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/debug/profile.h>

#include <mutex>

#include "graph_internal.h"

using namespace graphdetail;

namespace {
	std::mutex touchedMutex; // (touched from other threads than the tick's)

	// each draw's box from its vertices: an importer's is its cell's, and a triangle in it by its middle can stick out (culling would drop it)
	bool vertexBounds( const uf::Mesh& mesh, size_t draws, uf::stl::vector<pod::Instance::Bounds>& out ) {
		if ( mesh.buffer_views.size() < draws ) return false;
		out.assign( draws, pod::Instance::Bounds{} );
		bool any = false;
		for ( size_t drawID = 0; drawID < draws; ++drawID ) {
			const auto& view = mesh.buffer_views[drawID];
			if ( !view.has( "position" ) || !view["position"].valid() || view.vertex.count == 0 ) { out[drawID].padding1 = -1.0f; continue; }
			pod::Vector3f lo = { std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max() }, hi = -lo;
			for ( size_t v = 0; v < view.vertex.count; ++v ) {
				const pod::Vector3f p = uf::mesh::fetchVertex( view, view["position"], v );
				lo = uf::vector::min( lo, p ); hi = uf::vector::max( hi, p );
			}
			if ( !( lo.x <= hi.x && lo.y <= hi.y && lo.z <= hi.z ) ) { out[drawID].padding1 = -1.0f; continue; }
			auto& bounds = out[drawID];
			bounds.min = lo; bounds.max = hi;
			bounds.center = ( lo + hi ) * 0.5f; bounds.extent = uf::vector::abs( hi - lo ) * 0.5f;
			bounds.padding1 = 1.0f;
			any = true;
		}
		return any;
	}

	// what it is drawn with, as its graph's settings and its overrides say
	uf::renderer::DrawState stateOf( pod::Graph& graph, uf::Object& entity, const uf::stl::vector<pod::Primitive>& primitives ) {
		auto& storage = uf::graph::getStorage( graph );
		const auto& settings = graph.settings;
		const auto& name = entity.getName();
		const auto& overrides = entity.getComponent<pod::Drawable>().overrides;

		uf::renderer::DrawState state;
		state.clockwise = settings.renderer.invert;
		state.cull = settings.renderer.cull;
		state.sky = name == "skybox" || overrides.sky;
		state.giStatic = name == "worldspawn" || overrides.still;
		const uint8_t face = overrides.face != 0xFF ? overrides.face : settings.renderer.frontFace;
		if ( face == pod::Graph::Settings::CW ) state.clockwise = true;
		else if ( face == pod::Graph::Settings::CCW ) state.clockwise = false;
		if ( overrides.cull != 0xFF ) state.cull = (uf::renderer::Cull) overrides.cull;
		// two-sided or blended materials
		if ( name != "worldspawn" ) for ( auto& primitive : primitives ) {
			const auto materialID = primitive.instance.materialID;
			if ( materialID >= storage.materials.keys.size() ) continue;
			auto found = storage.materials.map.find( storage.materials.keys[materialID] );
			if ( found == storage.materials.map.end() ) continue;
			const auto& material = found->second;
			if ( material.modeCull == pod::Material::CullMode::NONE ) state.cull = uf::renderer::Cull::NONE;
			// forward tests the world's depth; sky is seen through the sky camera
			if ( ( material.modeAlpha == pod::Material::AlphaMode::BLEND || material.modeAlpha == pod::Material::AlphaMode::ADDITIVE ) && !state.sky ) state.forward = true;
		}
		state.skinned = settings.renderer.skinned;
		state.instanced = !settings.renderer.separate;
		state.baking = settings.baking.active;

		// shaders
		const uf::stl::string root = uf::io::directory( graph.name );
		uf::stl::string vertex = settings.shaders.vertex;
		if ( state.skinned ) vertex = uf::string::replace( vertex, "vert", "skinned.vert" );
		if ( state.instanced ) vertex = uf::string::replace( vertex, "vert", "instanced.vert" );
		state.vertex = entity.resolveURI( vertex, root );
		if ( settings.shaders.geometry != "" ) state.geometry = entity.resolveURI( settings.shaders.geometry, root );
		const uf::stl::string dir = state.forward ? "/base/graph/" : "/graph/base/";
		const uf::stl::string fragment = settings.shaders.fragment.empty() ? FMT_FORMAT( "{}/{}", dir, "frag.spv" ) : settings.shaders.fragment;
	#if !UF_ENV_DREAMCAST
		state.fragment = entity.resolveURI( overrides.fragment.empty() ? fragment : overrides.fragment, root );
	#else
		state.fragment = entity.resolveURI( fragment, root );
	#endif
		state.depth = entity.resolveURI( settings.shaders.depth, root );
		if ( !settings.shaders.culling.empty() ) state.culling = entity.resolveURI( settings.shaders.culling, root ); // (none: the backend's)
		state.skinning = entity.resolveURI( settings.shaders.skinning, root );
		return state;
	}

}

void graphdetail::removeObject( pod::Graph::Storage& storage, uf::renderer::ObjectId object ) {
	uf::drawable::remove( object );
	storage.drawn.wanted.erase( object );
}

uf::renderer::MeshId graphdetail::meshIdOf( pod::Graph::Storage& storage, const uf::stl::string& key ) {
	auto& id = storage.drawn.meshIds[key];
	if ( !id ) {
		auto found = storage.meshes.map.find( key );
		if ( found != storage.meshes.map.end() ) id = uf::renderer::registerMesh( found->second );
	}
	return id;
}

uf::renderer::ObjectId graphdetail::addObject( pod::Graph& graph, const pod::Node& node, uf::Object& entity, const pod::Instance::Object& value, bool follows ) {
	const auto& model = *graph.model;
	if ( node.mesh < 0 || node.mesh >= (int32_t) model.primitives.size() ) return 0;
	auto& storage = uf::graph::getStorage( graph );
	auto& drawable = entity.getComponent<pod::Drawable>();
	if ( drawable.object ) graphdetail::removeObject( storage, drawable.object );

	drawable.key = model.primitives[node.mesh];
	drawable.joints = 0 <= node.skin && node.skin < (int32_t) model.skins.size() ? (uint32_t) storage.skins[model.skins[node.skin]].joints.size() : 0;
	const auto& name = uf::graph::nameOf( graph, (int32_t) ( &node - model.nodes.data() ) );
	drawable.still = name == "worldspawn" || name == "skybox" || drawable.overrides.still;
	const auto object = uf::drawable::add( entity, storage.scene, graphdetail::meshIdOf( storage, drawable.key ), value, follows );
	if ( object ) uf::graph::touch( storage, drawable.key );
	return object;
}
uf::renderer::ObjectId uf::graph::objectOf( const uf::Object* entity ) {
	const auto* drawable = entity ? entity->getComponentPointer<pod::Drawable>() : NULL;
	return drawable ? drawable->object : 0;
}

void graphdetail::drawMesh( pod::Graph& graph, uf::Object& entity ) {
	auto& drawable = entity.getComponent<pod::Drawable>();
	if ( !drawable.object || !drawable.mesh ) return;
	auto& storage = uf::graph::getStorage( graph );
	auto found = storage.primitives.map.find( drawable.key );
	static const uf::stl::vector<pod::Primitive> none;
	drawable.state = ::stateOf( graph, entity, found == storage.primitives.map.end() ? none : found->second );
	drawable.drawn = true;
	uf::renderer::drawMesh( storage.scene, drawable.mesh, drawable.state );
}
size_t uf::graph::redraw( pod::Graph& graph ) {
	uf::stl::vector<uf::Object*> drawers;
	const size_t count = graph.model->nodes.size();
	for ( size_t index = 0; index < count; ++index ) {
		auto* entity = uf::graph::entityOf( graph, (int32_t) index );
		if ( !entity || !entity->hasComponent<pod::Drawable>() ) continue;
		const auto& drawable = entity->getComponent<pod::Drawable>();
		if ( drawable.object && drawable.drawn ) drawers.emplace_back( entity );
	}
	for ( auto* entity : drawers ) uf::renderer::undrawMesh( entity->getComponent<pod::Drawable>().mesh ); // (made again with the state as it is now)
	for ( auto* entity : drawers ) graphdetail::drawMesh( graph, *entity );
	return drawers.size();
}

// touched keys' draws given to the renderer (a copy, boxed by their vertices), and the materials and textures (storage locked)
void graphdetail::sendDraws( pod::Graph::Storage& storage ) {
	uf::stl::unordered_set<uf::stl::string> touched;
	bool all = false;
	{
		std::lock_guard<std::mutex> lock( ::touchedMutex );
		touched.swap( storage.drawn.touched );
		all = storage.drawn.touchedAll;
		storage.drawn.touchedAll = false;
	}
	int64_t sent = 0;
	for ( auto& [ key, meshId ] : storage.drawn.meshIds ) {
		if ( !meshId || ( !all && touched.count( key ) == 0 ) ) continue;
		auto primitives = storage.primitives.map.find( key );
		if ( primitives == storage.primitives.map.end() ) continue;
		auto draws = primitives->second;
		auto& bounds = storage.drawn.bounds[key];
		if ( bounds.size() != draws.size() ) {
			auto mesh = storage.meshes.map.find( key );
			if ( mesh == storage.meshes.map.end() || !::vertexBounds( mesh->second, draws.size(), bounds ) ) bounds.clear();
		}
		for ( size_t i = 0; i < bounds.size() && i < draws.size(); ++i ) if ( bounds[i].padding1 == 1.0f ) draws[i].instance.bounds = bounds[i];
		uf::renderer::setDraws( storage.scene, meshId, draws );
		++sent;
	}
	uf::profile::count( "graph draws given", sent );

	static thread_local uf::stl::vector<pod::Material> materials;
	static thread_local uf::stl::vector<pod::Texture> textures;
	materials.clear(); textures.clear();
	for ( auto& key : storage.materials.keys ) materials.emplace_back( storage.materials.map[key] );
	for ( auto& key : storage.textures.keys ) textures.emplace_back( storage.textures.map[key] );
	uf::renderer::setMaterials( storage.scene, materials );
	uf::renderer::setTextures( storage.scene, textures );
}

void uf::graph::touch( pod::Graph::Storage& storage, const uf::stl::string& key ) {
	{
		std::lock_guard<std::mutex> lock( ::touchedMutex );
		storage.drawn.touched.insert( key );
	}
	storage.stale = true;
}
void uf::graph::touch( pod::Graph::Storage& storage ) {
	{
		std::lock_guard<std::mutex> lock( ::touchedMutex );
		storage.drawn.touchedAll = true;
	}
	storage.stale = true;
}
void uf::graph::touch( pod::Graph& graph ) {
	auto& storage = uf::graph::getStorage( graph );
	{
		std::lock_guard<std::mutex> lock( ::touchedMutex );
		for ( const auto& name : graph.model->primitives ) storage.drawn.touched.insert( name );
	}
	storage.stale = true;
}

bool uf::graph::setHidden( pod::Graph& graph, const pod::Node& node, bool hidden ) {
	const auto& model = *graph.model;
	const auto object = uf::graph::objectOf( graph, (int32_t) ( &node - model.nodes.data() ) );
	if ( !object || node.mesh < 0 || node.mesh >= (int32_t) model.meshes.size() ) return false;
	auto& storage = uf::graph::getStorage( graph );
	std::lock_guard<std::mutex> lock( *storage.mutex );
	if ( !hidden ) {
		// shown once its mesh is back
		auto given = storage.drawn.residency.find( model.meshes[node.mesh] );
		if ( given != storage.drawn.residency.end() ) {
			storage.drawn.wanted.insert( object );
			if ( given->second == uf::graph::MESH_EVICTED ) given->second = uf::graph::MESH_LOADING;
			storage.stale = true;
			return false;
		}
	} else storage.drawn.wanted.erase( object );
	if ( uf::renderer::isHidden( object ) == hidden ) return false;
	uf::renderer::setHidden( object, hidden );
	return true;
}
bool uf::graph::isHidden( pod::Graph& graph, const pod::Node& node ) {
	const auto object = uf::graph::objectOf( graph, (int32_t) ( &node - graph.model->nodes.data() ) );
	return object && uf::renderer::isHidden( object );
}
size_t uf::graph::hiddenCount( pod::Graph::Storage& storage ) {
	return uf::renderer::hiddenObjects( storage.scene );
}
