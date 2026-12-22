// mesh data evicted and loaded again, see limen/engine/graph/residency.h

#include <limen/engine/description/description.h>
#include <limen/engine/graph/residency.h>
#include <limen/engine/graph/spawn.h>
#include <limen/engine/object/behavior.h>
#include <limen/engine/graph/visibility.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/math/physics/impl.h>
#include <limen/utils/time/time.h>
#include <limen/utils/math/hash.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/userdata/userdata.h>

#include <mutex>

#include "graph_internal.h"

using namespace graphdetail;

namespace {
	template<typename F>
	void dataBuffers( limen::Mesh& mesh, F&& each ) {
		limen::stl::unordered_set<int32_t> seen;
		for ( auto& attribute : mesh.index.attributes ) if ( attribute.buffer >= 0 && seen.insert( attribute.buffer ).second ) each( (size_t) attribute.buffer );
		for ( auto& attribute : mesh.vertex.attributes ) if ( attribute.buffer >= 0 && seen.insert( attribute.buffer ).second ) each( (size_t) attribute.buffer );
	}

	bool refuse( limen::stl::string* why, const char* text ) {
		if ( why ) *why = text;
		return false;
	}

}

bool limen::graph::isStaticWorld( const limen::Object& root, const pod::Node& node ) {
	const auto& model = limen::graph::modelOf( root );
	const int32_t index = (int32_t) ( &node - model.nodes.data() );
	if ( limen::graph::nameOf( model, index ) == "worldspawn" ) return true;
	if ( const auto* entity = limen::graph::entityOf( root, index ); entity && entity->hasComponent<pod::Drawable>() ) return entity->getComponent<pod::Drawable>().overrides.still;
	// not spawned: from its description and deltas
	limen::stl::vector<const limen::description::Description*> layers;
	if ( node.description ) { layers = node.description->chain(); std::reverse( layers.begin(), layers.end() ); }
	for ( const auto& delta : limen::graph::deltasOf( root, index ) ) layers.emplace_back( delta.get() );
	pod::Drawable::Overrides overrides;
	limen::description::load( layers, pod::Drawable::Overrides::properties(), &overrides );
	return overrides.still;
}

limen::graph::MeshState limen::graph::meshState( limen::Object& root, int32_t meshID ) {
	const auto& meshes = limen::graph::modelOf( root ).meshes;
	if ( meshID < 0 || meshID >= (int32_t) meshes.size() ) return MESH_RESIDENT;
	auto& holder = limen::graph::holderOf( root );
	const auto& residency = holder.getComponent<limen::graph::Residency>();
	std::lock_guard<std::mutex> lock( *holder.getComponent<limen::graph::Resources>().mutex );
	auto found = residency.meshes.find( meshes[meshID] );
	return found == residency.meshes.end() ? MESH_RESIDENT : MeshState( found->second );
}

bool limen::graph::canEvictMesh( limen::Object& root, int32_t meshID, limen::stl::string* why, const limen::physics::World* world ) {
	const auto& model = limen::graph::modelOf( root );
	if ( meshID < 0 || meshID >= (int32_t) model.meshes.size() ) return refuse( why, "no such mesh" );
	auto& holder = limen::graph::holderOf( root );
	auto& resources = holder.getComponent<limen::graph::Resources>();
	std::lock_guard<std::mutex> lock( *resources.mutex );
	const auto& key = model.meshes[meshID];
	if ( holder.getComponent<limen::graph::Residency>().meshes.count( key ) > 0 ) return refuse( why, "not resident" );

	auto meshIt = resources.meshes.map.find( key );
	if ( meshIt == resources.meshes.map.end() ) return refuse( why, "no mesh" );
	auto& mesh = meshIt->second;
	auto streamIt = model.streams.meshes.find( key );
	if ( streamIt == model.streams.meshes.end() || streamIt->second.buffers.empty() ) return refuse( why, "no source" );
	bool any = false, sourced = true;
	dataBuffers( mesh, [&]( size_t buffer ) {
		if ( buffer >= mesh.buffers.size() ) { sourced = false; return; }
		if ( buffer >= streamIt->second.buffers.size() || streamIt->second.buffers[buffer].length == 0 ) sourced = false;
		if ( !mesh.buffers[buffer].empty() ) any = true;
	});
	if ( !sourced ) return refuse( why, "no source for a buffer" );
	if ( !any ) return refuse( why, "no data" );

	if ( 0 <= model.world && model.world < (int32_t) model.nodes.size() && model.nodes[model.world].mesh == meshID ) return refuse( why, "world" );
	// this graph's nodes using it: what reads its data while nothing draws it
	for ( size_t index = 0; index < model.nodes.size(); ++index ) {
		const auto& node = model.nodes[index];
		if ( node.mesh != meshID || limen::graph::despawned( root, (int32_t) index ) || limen::graph::gone( root, (int32_t) index ) ) continue; // one taken out needs none
		if ( limen::graph::isStaticWorld( root, node ) ) return refuse( why, limen::graph::nameOf( model, (int32_t) index ) == "worldspawn" ? "world" : "static" );
		if ( 0 <= node.skin ) return refuse( why, "skinned" );
		// a body built from its mesh; one with a collision model uses that
		const auto* entity = limen::graph::entityOf( root, (int32_t) index );
		const bool meshBody = entity && entity->hasComponent<limen::ObjectBehavior::State>() && limen::ObjectBehavior::ofItsMesh( entity->getComponent<limen::ObjectBehavior::State>().physics );
		if ( meshBody && limen::graph::colliderOf( model, key ).empty() ) return refuse( why, "mesh body" );
	}
	// every object of it hidden, in any graph, none of the world or of what the grid and physics read
	auto& drawables = limen::drawable::current();
	std::lock_guard<std::mutex> drawn( *drawables.mutex );
	for ( auto& item : drawables.items ) {
		if ( !item.entity || !item.object ) continue;
		auto& entity = *item.entity;
		if ( entity.getComponent<pod::Drawable>().key != model.meshes[meshID] ) continue;
		if ( !limen::renderer::isHidden( item.object ) ) return refuse( why, "shown" );
		if ( entity.getComponent<pod::Drawable>().still ) return refuse( why, "static" ); // the world's, the sky's, an overrides.still
		if ( limen::ObjectBehavior::ofItsMesh( limen::ObjectBehavior::physicsOf( entity.as<limen::Object>() ) ) && limen::graph::colliderOf( model, key ).empty() ) return refuse( why, "mesh body" );
	}
	// a body using it as a collider, however created: the step reads its triangles
	const limen::physics::World* asked = world;
	if ( !asked && !limen::scene::scenes.empty() && limen::scene::current().hasComponent<limen::physics::World>() ) asked = &limen::scene::current().getComponent<limen::physics::World>();
	bool unknown = false;
	if ( asked && limen::physics::references( *asked, mesh, &unknown ) ) return refuse( why, unknown ? "physics busy" : "mesh body" );
	return true;
}

bool limen::graph::evictMesh( limen::Object& root, int32_t meshID ) {
	if ( !limen::graph::canEvictMesh( root, meshID ) ) return false;
	const auto& model = limen::graph::modelOf( root );
	auto& holder = limen::graph::holderOf( root );
	auto& resources = holder.getComponent<limen::graph::Resources>();
	auto& drawn = holder.getComponent<limen::graph::Drawn>();
	std::lock_guard<std::mutex> lock( *resources.mutex );
	const auto& key = model.meshes[meshID];
	auto& mesh = resources.meshes.map[key];

	// not drawn until requested, its graphics freed once frames using them are done; its objects keep their rows
	if ( auto id = drawn.meshIds.find( key ); id != drawn.meshIds.end() ) limen::renderer::undrawMesh( id->second );
	{
		auto& drawables = limen::drawable::current();
		std::lock_guard<std::mutex> drawn( *drawables.mutex );
		for ( auto& item : drawables.items ) if ( item.entity && item.entity->getComponent<pod::Drawable>().key == model.meshes[meshID] ) item.entity->getComponent<pod::Drawable>().drawn = false;
	}
	dataBuffers( mesh, [&]( size_t buffer ) { mesh.buffers[buffer].clear(); mesh.buffers[buffer].shrink_to_fit(); } );
	mesh.updateDescriptor();

	holder.getComponent<limen::graph::Residency>().meshes[key] = MESH_EVICTED;
	limen::graph::touch( drawn, model.meshes[meshID] );
	limen::renderer::states::rebuild = true;
	return true;
}

bool limen::graph::requestMesh( limen::Object& root, int32_t meshID ) {
	const auto& meshes = limen::graph::modelOf( root ).meshes;
	if ( meshID < 0 || meshID >= (int32_t) meshes.size() ) return false;
	auto& holder = limen::graph::holderOf( root );
	auto& residency = holder.getComponent<limen::graph::Residency>();
	std::lock_guard<std::mutex> lock( *holder.getComponent<limen::graph::Resources>().mutex );
	auto found = residency.meshes.find( meshes[meshID] );
	if ( found == residency.meshes.end() ) return false;
	if ( found->second == MESH_EVICTED ) found->second = MESH_LOADING;
	holder.getComponent<limen::graph::Drawn>().stale = true;
	return true;
}

size_t limen::graph::evictedBytes( limen::Object& root ) {
	auto& holder = limen::graph::holderOf( root );
	auto& resources = holder.getComponent<limen::graph::Resources>();
	const auto& residency = holder.getComponent<limen::graph::Residency>();
	std::lock_guard<std::mutex> lock( *resources.mutex );
	size_t bytes = 0;
	const auto& streams = limen::graph::modelOf( root ).streams.meshes;
	for ( auto& pair : residency.meshes ) {
		auto meshIt = resources.meshes.map.find( pair.first );
		auto streamIt = streams.find( pair.first );
		if ( meshIt == resources.meshes.map.end() || streamIt == streams.end() ) continue;
		dataBuffers( meshIt->second, [&]( size_t buffer ) { if ( buffer < streamIt->second.buffers.size() ) bytes += streamIt->second.buffers[buffer].length; } );
	}
	return bytes;
}

size_t limen::graph::evictedMeshes( limen::Object& root ) {
	auto& holder = limen::graph::holderOf( root );
	const auto& residency = holder.getComponent<limen::graph::Residency>();
	std::lock_guard<std::mutex> lock( *holder.getComponent<limen::graph::Resources>().mutex );
	return residency.meshes.size();
}
limen::graph::TextureSlots limen::graph::textureSlots( const limen::graph::Resources& resources ) {
	TextureSlots slots;
	for ( auto& key : resources.images.keys ) {
		auto found = resources.images.map.find( key );
		if ( found == resources.images.map.end() ) continue;
		const auto kind = found->second.kind;
		if ( kind == limen::renderer::TextureKind::CUBE ) slots.cube.emplace_back( key );
		else if ( kind == limen::renderer::TextureKind::FLAT ) slots.flat.emplace_back( key );
	}
	return slots;
}

limen::stl::string limen::graph::imageOf( const limen::graph::Resources& resources, const TextureSlots& slots, int32_t texture, bool cube ) {
	if ( texture < 0 || texture >= (int32_t) resources.textures.keys.size() ) return {};
	auto found = resources.textures.map.find( resources.textures.keys[texture] );
	if ( found == resources.textures.map.end() ) return {};
	const auto& list = cube ? slots.cube : slots.flat;
	const int32_t slot = found->second.index;
	if ( slot < 0 || slot >= (int32_t) list.size() ) return {};
	if ( !list[slot].empty() && list[slot][0] == '\x01' ) return {};
	return list[slot];
}

size_t limen::graph::loadingMeshes( limen::Object& root ) {
	auto& holder = limen::graph::holderOf( root );
	const auto& residency = holder.getComponent<limen::graph::Residency>();
	std::lock_guard<std::mutex> lock( *holder.getComponent<limen::graph::Resources>().mutex );
	size_t n = 0;
	for ( auto& pair : residency.meshes ) n += pair.second == MESH_LOADING;
	return n;
}

void graphdetail::meshArrived( limen::Object& root, int32_t meshID ) {
	const auto& model = limen::graph::modelOf( root );
	if ( meshID < 0 || meshID >= (int32_t) model.meshes.size() ) return;
	auto& holder = limen::graph::holderOf( root );
	auto& residency = holder.getComponent<limen::graph::Residency>();
	std::lock_guard<std::mutex> lock( *holder.getComponent<limen::graph::Resources>().mutex );
	residency.meshes.erase( model.meshes[meshID] );
	// show those asked to be shown while it was away
	{
		auto& drawables = limen::drawable::current();
		std::lock_guard<std::mutex> drawn( *drawables.mutex );
		for ( auto& item : drawables.items ) {
			if ( !item.entity || !item.object ) continue;
			auto& drawable = item.entity->getComponent<pod::Drawable>();
			if ( !drawable.wanted || drawable.key != model.meshes[meshID] ) continue;
			drawable.wanted = false;
			limen::renderer::setHidden( item.object, false );
		}
	}
	limen::graph::touch( holder.getComponent<limen::graph::Drawn>(), model.meshes[meshID] );
}

namespace {
	struct WorldMesh {
		const pod::Node* node = NULL;
		limen::stl::vector<pod::Primitive>* primitives = NULL;
	};
	WorldMesh worldMeshOf( limen::Object& root, limen::graph::Resources& resources ) {
		WorldMesh world;
		const auto& model = limen::graph::modelOf( root );
		const int32_t index = model.world;
		if ( index < 0 || index >= (int32_t) model.nodes.size() ) return world;
		const auto& node = model.nodes[index];
		if ( node.mesh < 0 || node.mesh >= (int32_t) model.meshes.size() ) return world;
		auto stream = model.streams.meshes.find( model.meshes[node.mesh] );
		if ( stream == model.streams.meshes.end() || stream->second.buffers.empty() ) return world;
		auto primitives = resources.primitives.map.find( model.meshes[node.mesh] );
		if ( primitives == resources.primitives.map.end() || primitives->second.empty() ) return world;
		world.node = &node;
		world.primitives = &primitives->second;
		return world;
	}
}

size_t limen::graph::worldDrawCount( limen::Object& root ) {
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
	std::lock_guard<std::mutex> lock( *resources.mutex );
	auto world = worldMeshOf( root, resources );
	return world.primitives ? world.primitives->size() : 0;
}

bool limen::graph::worldDrawBoxes( limen::Object& root, limen::stl::vector<pod::Vector3f>& lo, limen::stl::vector<pod::Vector3f>& hi, limen::stl::vector<uint32_t>* chunks ) {
	lo.clear(); hi.clear();
	if ( chunks ) chunks->clear();
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
	std::lock_guard<std::mutex> lock( *resources.mutex );
	auto world = worldMeshOf( root, resources );
	if ( !world.primitives ) return false;
	const auto model = limen::graph::placeOf( limen::graph::modelOf( root ), limen::graph::modelOf( root ).world );
	for ( auto& primitive : *world.primitives ) {
		const auto& bounds = primitive.instance.bounds;
		const bool valid = bounds.min.x <= bounds.max.x && bounds.min.y <= bounds.max.y && bounds.min.z <= bounds.max.z;
		const pod::Vector3f a = valid ? bounds.min : bounds.center, b = valid ? bounds.max : bounds.center;
		pod::Vector3f least = { std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max() }, most = { -least.x, -least.y, -least.z };
		for ( int corner = 0; corner < 8; ++corner ) {
			const pod::Vector3f point = { corner & 1 ? b.x : a.x, corner & 2 ? b.y : a.y, corner & 4 ? b.z : a.z };
			const auto at = limen::matrix::multiply( model, point, 1.0f );
			least = limen::vector::min( least, at ); most = limen::vector::max( most, at );
		}
		lo.emplace_back( least ); hi.emplace_back( most );
		if ( chunks ) chunks->emplace_back( primitive.instance.auxID );
	}
	return true;
}

bool limen::graph::setWorldDraws( limen::Object& root, const limen::stl::vector<int8_t>& levels ) {
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
	std::lock_guard<std::mutex> lock( *resources.mutex );
	auto world = worldMeshOf( root, resources );
	if ( !world.primitives ) return false;
	limen::stl::vector<int8_t> clamped( world.primitives->size(), -1 );
	for ( size_t draw = 0; draw < clamped.size() && draw < levels.size(); ++draw ) {
		int level = std::min<int>( levels[draw], 3 );
		if ( level < 0 ) continue;
		const auto& lod = (*world.primitives)[draw].lod;
		while ( level > 0 && lod.levels[level].indices == 0 ) --level;
		clamped[draw] = (int8_t) level;
	}
	auto& streams = root.getComponent<limen::graph::Streaming>();
	if ( clamped == streams.draws ) return false;
	streams.draws = std::move( clamped );
	return true;
}

bool limen::graph::worldDrawsApplied( limen::Object& root ) {
	const auto& streams = root.getComponent<limen::graph::Streaming>();
	return streams.draws.empty() || limen::algo::fnv1a( streams.draws ) == streams.hash;
}

size_t limen::graph::worldDrawsResident( limen::Object& root ) {
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
	std::lock_guard<std::mutex> lock( *resources.mutex );
	auto world = worldMeshOf( root, resources );
	size_t resident = 0;
	if ( world.primitives ) for ( auto& primitive : *world.primitives ) resident += primitive.drawCommand.indices > 0;
	return resident;
}
