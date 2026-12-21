// the renderer's glue (uf::graph::Drawn): a mesh per key, an object per drawn entity, the draws, materials, textures and images it is given
#include <uf/engine/graph/graph.h>
#include <uf/engine/graph/visibility.h>
#include <uf/engine/graph/residency.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/debug/profile.h>

#include <mutex>

#include "graph_internal.h"
#include "../ext/baking/behavior.h"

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

	// what it is drawn with, as its instance's draw defaults, its model's faces, its baker and its overrides say
	uf::renderer::DrawState stateOf( uf::Object& root, uf::Object& entity, const uf::stl::vector<pod::Primitive>& primitives ) {
		const auto& materials = uf::graph::ofHolder<uf::graph::Resources>( root ).materials;
		// (the renderer keeps a draw state per mesh: instances under one storage key share the one drawn last)
		const auto& defaults = uf::graph::drawDefaultsOf( root );
		const auto& name = entity.getName();
		const auto& overrides = entity.getComponent<pod::Drawable>().overrides;

		uf::renderer::DrawState state;
		state.clockwise = uf::graph::modelOf( root ).clockwise;
		state.cull = defaults.cull;
		state.sky = name == "skybox" || overrides.sky;
		state.giStatic = name == "worldspawn" || overrides.still;
		const uint8_t face = overrides.face != 0xFF ? overrides.face : defaults.frontFace;
		if ( face == uf::graph::DrawDefaults::CW ) state.clockwise = true;
		else if ( face == uf::graph::DrawDefaults::CCW ) state.clockwise = false;
		if ( overrides.cull != 0xFF ) state.cull = (uf::renderer::Cull) overrides.cull;
		// two-sided or blended materials
		if ( name != "worldspawn" ) for ( auto& primitive : primitives ) {
			const auto materialID = primitive.instance.materialID;
			if ( materialID >= materials.keys.size() ) continue;
			auto found = materials.map.find( materials.keys[materialID] );
			if ( found == materials.map.end() ) continue;
			const auto& material = found->second;
			if ( material.modeCull == pod::Material::CullMode::NONE ) state.cull = uf::renderer::Cull::NONE;
			// forward tests the world's depth; sky is seen through the sky camera
			if ( ( material.modeAlpha == pod::Material::AlphaMode::BLEND || material.modeAlpha == pod::Material::AlphaMode::ADDITIVE ) && !state.sky ) state.forward = true;
		}
		state.skinned = defaults.skinned;
		state.instanced = !defaults.separate;
		state.baking = root.hasComponent<ext::BakingBehavior::Metadata>() && root.getComponent<ext::BakingBehavior::Metadata>().active;

		// shaders
		const auto& shaders = defaults.shaders;
		const uf::stl::string folder = uf::io::directory( uf::graph::modelOf( root ).uri );
		uf::stl::string vertex = shaders.vertex;
		if ( state.skinned ) vertex = uf::string::replace( vertex, "vert", "skinned.vert" );
		if ( state.instanced ) vertex = uf::string::replace( vertex, "vert", "instanced.vert" );
		state.vertex = entity.resolveURI( vertex, folder );
		if ( shaders.geometry != "" ) state.geometry = entity.resolveURI( shaders.geometry, folder );
		const uf::stl::string dir = state.forward ? "/base/graph/" : "/graph/base/";
		const uf::stl::string fragment = shaders.fragment.empty() ? FMT_FORMAT( "{}/{}", dir, "frag.spv" ) : shaders.fragment;
	#if !UF_ENV_DREAMCAST
		state.fragment = entity.resolveURI( overrides.fragment.empty() ? fragment : overrides.fragment, folder );
	#else
		state.fragment = entity.resolveURI( fragment, folder );
	#endif
		state.depth = entity.resolveURI( shaders.depth, folder );
		if ( !shaders.culling.empty() ) state.culling = entity.resolveURI( shaders.culling, folder ); // (none: the backend's)
		state.skinning = entity.resolveURI( shaders.skinning, folder );
		return state;
	}

}

void graphdetail::removeObject( uf::graph::Residency& residency, uf::renderer::ObjectId object ) {
	uf::drawable::remove( object );
	residency.wanted.erase( object );
}

uf::renderer::MeshId graphdetail::meshIdOf( uf::graph::Drawn& drawn, const uf::graph::Resources& resources, const uf::stl::string& key ) {
	auto& id = drawn.meshIds[key];
	if ( !id ) {
		auto found = resources.meshes.map.find( key );
		if ( found != resources.meshes.map.end() ) id = uf::renderer::registerMesh( found->second );
	}
	return id;
}

uf::renderer::ObjectId graphdetail::addObject( uf::Object& root, const pod::Node& node, uf::Object& entity, const pod::Instance::Object& value, bool follows ) {
	const auto& model = uf::graph::modelOf( root );
	if ( node.mesh < 0 || node.mesh >= (int32_t) model.primitives.size() ) return 0;
	auto& holder = uf::graph::holderOf( root );
	auto& resources = holder.getComponent<uf::graph::Resources>();
	auto& drawn = holder.getComponent<uf::graph::Drawn>();
	auto& drawable = entity.getComponent<pod::Drawable>();
	if ( drawable.object ) graphdetail::removeObject( holder.getComponent<uf::graph::Residency>(), drawable.object );

	drawable.key = model.primitives[node.mesh];
	drawable.joints = 0 <= node.skin && node.skin < (int32_t) model.skins.size() ? (uint32_t) resources.skins[model.skins[node.skin]].joints.size() : 0;
	const auto& name = uf::graph::nameOf( model, (int32_t) ( &node - model.nodes.data() ) );
	drawable.still = name == "worldspawn" || name == "skybox" || drawable.overrides.still;
	const auto object = uf::drawable::add( entity, drawn.scene, graphdetail::meshIdOf( drawn, resources, drawable.key ), value, follows );
	if ( object ) uf::graph::touch( drawn, drawable.key );
	return object;
}
uf::renderer::ObjectId uf::graph::objectOf( const uf::Object* entity ) {
	const auto* drawable = entity ? entity->getComponentPointer<pod::Drawable>() : NULL;
	return drawable ? drawable->object : 0;
}

void graphdetail::drawMesh( uf::Object& root, uf::Object& entity ) {
	auto& drawable = entity.getComponent<pod::Drawable>();
	if ( !drawable.object || !drawable.mesh ) return;
	const auto& primitives = uf::graph::ofHolder<uf::graph::Resources>( root ).primitives;
	auto found = primitives.map.find( drawable.key );
	static const uf::stl::vector<pod::Primitive> none;
	drawable.state = ::stateOf( root, entity, found == primitives.map.end() ? none : found->second );
	drawable.drawn = true;
	uf::renderer::drawMesh( uf::graph::ofHolder<uf::graph::Drawn>( root ).scene, drawable.mesh, drawable.state );
}
size_t uf::graph::redraw( uf::Object& root ) {
	uf::stl::vector<uf::Object*> drawers;
	const size_t count = uf::graph::modelOf( root ).nodes.size();
	for ( size_t index = 0; index < count; ++index ) {
		auto* entity = uf::graph::entityOf( root, (int32_t) index );
		if ( !entity || !entity->hasComponent<pod::Drawable>() ) continue;
		const auto& drawable = entity->getComponent<pod::Drawable>();
		if ( drawable.object && drawable.drawn ) drawers.emplace_back( entity );
	}
	for ( auto* entity : drawers ) uf::renderer::undrawMesh( entity->getComponent<pod::Drawable>().mesh ); // (made again with the state as it is now)
	for ( auto* entity : drawers ) graphdetail::drawMesh( root, *entity );
	return drawers.size();
}

// touched keys' draws given to the renderer (a copy, boxed by their vertices), and the materials and textures (registry locked)
void uf::graph::sendDraws( uf::graph::Drawn& drawn, uf::graph::Resources& resources ) {
	uf::stl::unordered_set<uf::stl::string> touched;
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
		uf::renderer::setDraws( drawn.scene, meshId, draws );
		++sent;
	}
	uf::profile::count( "graph draws given", sent );

	static thread_local uf::stl::vector<pod::Material> materials;
	static thread_local uf::stl::vector<pod::Texture> textures;
	materials.clear(); textures.clear();
	for ( auto& key : resources.materials.keys ) materials.emplace_back( resources.materials.map[key] );
	for ( auto& key : resources.textures.keys ) textures.emplace_back( resources.textures.map[key] );
	uf::renderer::setMaterials( drawn.scene, materials );
	uf::renderer::setTextures( drawn.scene, textures );
}
// (each frame: the images are read unlocked, the sky's key under the lock)
void uf::graph::sendImages( const uf::graph::Drawn& drawn, uf::graph::Resources& resources, const uf::graph::Scenery& scenery ) {
	static thread_local uf::stl::vector<uf::renderer::TextureId> flat, cubes;
	flat.clear(); cubes.clear();
	uf::stl::string skyKey; { std::lock_guard<std::mutex> lock( *resources.mutex ); skyKey = scenery.sky; }
	int32_t sky = -1;
	for ( auto& key : resources.images.keys ) {
		auto& image = resources.images.map[key];
		if ( image.kind == uf::renderer::TextureKind::FLAT ) flat.emplace_back( image.texture );
		else if ( image.kind == uf::renderer::TextureKind::CUBE ) {
			if ( !skyKey.empty() && key == skyKey && image.texture ) sky = (int32_t) cubes.size();
			cubes.emplace_back( image.texture );
		}
	}
	uf::renderer::setImages( drawn.scene, flat, cubes, sky );
}

void uf::graph::touch( uf::graph::Drawn& drawn, const uf::stl::string& key ) {
	{
		std::lock_guard<std::mutex> lock( ::touchedMutex );
		drawn.touched.insert( key );
	}
	drawn.stale = true;
}
void uf::graph::touch( uf::graph::Drawn& drawn ) {
	{
		std::lock_guard<std::mutex> lock( ::touchedMutex );
		drawn.touchedAll = true;
	}
	drawn.stale = true;
}
void uf::graph::touch( uf::Object& root ) {
	auto& drawn = uf::graph::ofHolder<uf::graph::Drawn>( root );
	{
		std::lock_guard<std::mutex> lock( ::touchedMutex );
		for ( const auto& name : uf::graph::modelOf( root ).primitives ) drawn.touched.insert( name );
	}
	drawn.stale = true;
}

bool uf::graph::setHidden( uf::Object& root, const pod::Node& node, bool hidden ) {
	const auto& model = uf::graph::modelOf( root );
	const auto object = uf::graph::objectOf( root, (int32_t) ( &node - model.nodes.data() ) );
	if ( !object || node.mesh < 0 || node.mesh >= (int32_t) model.meshes.size() ) return false;
	auto& holder = uf::graph::holderOf( root );
	auto& residency = holder.getComponent<uf::graph::Residency>();
	std::lock_guard<std::mutex> lock( *holder.getComponent<uf::graph::Resources>().mutex );
	if ( !hidden ) {
		// shown once its mesh is back
		auto given = residency.meshes.find( model.meshes[node.mesh] );
		if ( given != residency.meshes.end() ) {
			residency.wanted.insert( object );
			if ( given->second == uf::graph::MESH_EVICTED ) given->second = uf::graph::MESH_LOADING;
			holder.getComponent<uf::graph::Drawn>().stale = true;
			return false;
		}
	} else residency.wanted.erase( object );
	if ( uf::renderer::isHidden( object ) == hidden ) return false;
	uf::renderer::setHidden( object, hidden );
	return true;
}
bool uf::graph::isHidden( uf::Object& root, const pod::Node& node ) {
	const auto object = uf::graph::objectOf( root, (int32_t) ( &node - uf::graph::modelOf( root ).nodes.data() ) );
	return object && uf::renderer::isHidden( object );
}
size_t uf::graph::hiddenCount( const uf::graph::Drawn& drawn ) {
	return uf::renderer::hiddenObjects( drawn.scene );
}
