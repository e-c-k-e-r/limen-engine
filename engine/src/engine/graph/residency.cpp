// The data of a mesh given up and loaded again (see uf/engine/graph/residency.h)

#include <uf/engine/description/description.h>
#include <uf/engine/graph/residency.h>
#include <uf/engine/graph/spawn.h>
#include <uf/engine/object/behavior.h>
#include <uf/engine/graph/visibility.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/math/physics/impl.h>
#include <uf/utils/time/time.h>
#include <uf/utils/math/hash.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/userdata/userdata.h>

#include <mutex>

#include "graph_internal.h"

using namespace graphdetail;

namespace {
	template<typename F>
	void dataBuffers( uf::Mesh& mesh, F&& each ) {
		uf::stl::unordered_set<int32_t> seen;
		for ( auto& attribute : mesh.index.attributes ) if ( attribute.buffer >= 0 && seen.insert( attribute.buffer ).second ) each( (size_t) attribute.buffer );
		for ( auto& attribute : mesh.vertex.attributes ) if ( attribute.buffer >= 0 && seen.insert( attribute.buffer ).second ) each( (size_t) attribute.buffer );
	}

	bool say( uf::stl::string* why, const char* text ) {
		if ( why ) *why = text;
		return false;
	}

}

bool uf::graph::isStaticWorld( const pod::Graph& graph, const pod::Node& node ) {
	const int32_t index = (int32_t) ( &node - graph.model->nodes.data() );
	if ( uf::graph::nameOf( graph, index ) == "worldspawn" ) return true;
	if ( const auto* entity = uf::graph::entityOf( graph, index ); entity && entity->hasComponent<pod::Drawable>() ) return entity->getComponent<pod::Drawable>().overrides.still;
	// not spawned: from its description and deltas
	uf::stl::vector<const uf::description::Description*> layers;
	if ( node.description ) { layers = node.description->chain(); std::reverse( layers.begin(), layers.end() ); }
	for ( const auto& delta : uf::graph::deltasOf( graph, index ) ) layers.emplace_back( delta.get() );
	pod::Drawable::Overrides overrides;
	uf::description::load( layers, pod::Drawable::Overrides::properties(), &overrides );
	return overrides.still;
}

uf::graph::MeshState uf::graph::meshState( pod::Graph& graph, int32_t meshID ) {
	const auto& meshes = graph.model->meshes;
	if ( meshID < 0 || meshID >= (int32_t) meshes.size() ) return MESH_RESIDENT;
	auto& storage = uf::graph::getStorage( graph );
	std::lock_guard<std::mutex> lock( *storage.mutex );
	auto found = storage.drawn.residency.find( meshes[meshID] );
	return found == storage.drawn.residency.end() ? MESH_RESIDENT : MeshState( found->second );
}

bool uf::graph::canEvictMesh( pod::Graph& graph, int32_t meshID, uf::stl::string* why, const pod::World* world ) {
	const auto& model = *graph.model;
	if ( meshID < 0 || meshID >= (int32_t) model.meshes.size() || meshID >= (int32_t) model.primitives.size() ) return say( why, "no such mesh" );
	auto& storage = uf::graph::getStorage( graph );
	std::lock_guard<std::mutex> lock( *storage.mutex );
	const auto& key = model.meshes[meshID];
	if ( storage.drawn.residency.count( key ) > 0 ) return say( why, "not resident" );

	auto meshIt = storage.meshes.map.find( key );
	if ( meshIt == storage.meshes.map.end() ) return say( why, "no mesh" );
	auto& mesh = meshIt->second;
	auto streamIt = model.streams.meshes.find( key );
	if ( streamIt == model.streams.meshes.end() || streamIt->second.buffers.empty() ) return say( why, "no source" );
	bool any = false, sourced = true;
	dataBuffers( mesh, [&]( size_t buffer ) {
		if ( buffer >= mesh.buffers.size() ) { sourced = false; return; }
		if ( buffer >= streamIt->second.buffers.size() || streamIt->second.buffers[buffer].length == 0 ) sourced = false;
		if ( !mesh.buffers[buffer].empty() ) any = true;
	});
	if ( !sourced ) return say( why, "no source for a buffer" );
	if ( !any ) return say( why, "no data" );

	if ( 0 <= graph.settings.stream.world && graph.settings.stream.world < (int32_t) model.nodes.size() && model.nodes[graph.settings.stream.world].mesh == meshID ) return say( why, "world" );
	// what the nodes of this graph that have it are for: what reads its data while nothing draws it
	for ( size_t index = 0; index < model.nodes.size(); ++index ) {
		const auto& node = model.nodes[index];
		if ( node.mesh != meshID || uf::graph::despawned( graph, (int32_t) index ) || uf::graph::gone( graph, (int32_t) index ) ) continue; // (what is out needs it for nothing)
		if ( uf::graph::isStaticWorld( graph, node ) ) return say( why, uf::graph::nameOf( graph, (int32_t) index ) == "worldspawn" ? "world" : "static" );
		if ( 0 <= node.skin ) return say( why, "skinned" );
		// a body of its mesh (one with a collision model is made of that)
		const auto* entity = uf::graph::entityOf( graph, (int32_t) index );
		const bool meshBody = entity && entity->hasComponent<uf::ObjectBehavior::Metadata>() && entity->getComponent<uf::ObjectBehavior::Metadata>().physics.ofItsMesh();
		if ( meshBody && uf::graph::colliderOf( graph, key ).empty() ) return say( why, "mesh body" );
	}
	// every object of it hidden, in any graph, none of the world or of what the grid and physics read
	auto& drawables = uf::drawable::drawables();
	std::lock_guard<std::mutex> drawn( *drawables.mutex );
	for ( auto& item : drawables.items ) {
		if ( !item.entity || !item.object ) continue;
		auto& entity = *item.entity;
		if ( entity.getComponent<pod::Drawable>().key != model.primitives[meshID] ) continue;
		if ( !uf::renderer::isHidden( item.object ) ) return say( why, "shown" );
		if ( entity.getName() == "worldspawn" || entity.getName() == "skybox" ) return say( why, "world" );
		if ( entity.getComponent<pod::Drawable>().overrides.still ) return say( why, "static" );
		if ( uf::ObjectBehavior::physicsOf( entity.as<uf::Object>() ).ofItsMesh() && uf::graph::colliderOf( graph, key ).empty() ) return say( why, "mesh body" );
	}
	// a body that has it for a collider, whatever made it: what the step reads triangles from
	const pod::World* asked = world;
	if ( !asked && !uf::scene::scenes.empty() && uf::scene::getCurrentScene().hasComponent<pod::World>() ) asked = &uf::scene::getCurrentScene().getComponent<pod::World>();
	bool unknown = false;
	if ( asked && uf::physics::references( *asked, mesh, &unknown ) ) return say( why, unknown ? "physics busy" : "mesh body" );
	return true;
}

bool uf::graph::evictMesh( pod::Graph& graph, int32_t meshID ) {
	if ( !uf::graph::canEvictMesh( graph, meshID ) ) return false;
	const auto& model = *graph.model;
	auto& storage = uf::graph::getStorage( graph );
	std::lock_guard<std::mutex> lock( *storage.mutex );
	const auto& key = model.meshes[meshID];
	auto& mesh = storage.meshes.map[key];

	// not drawn until asked for (its graphics freed when the frames that may use them are done); its objects keep their rows
	if ( auto id = storage.drawn.meshIds.find( key ); id != storage.drawn.meshIds.end() ) uf::renderer::undrawMesh( id->second );
	{
		auto& drawables = uf::drawable::drawables();
		std::lock_guard<std::mutex> drawn( *drawables.mutex );
		for ( auto& item : drawables.items ) if ( item.entity && item.entity->getComponent<pod::Drawable>().key == model.primitives[meshID] ) item.entity->getComponent<pod::Drawable>().drawn = false;
	}
	dataBuffers( mesh, [&]( size_t buffer ) { mesh.buffers[buffer].clear(); mesh.buffers[buffer].shrink_to_fit(); } );
	mesh.updateDescriptor();

	storage.drawn.residency[key] = MESH_EVICTED;
	uf::graph::touch( storage, model.primitives[meshID] );
	uf::renderer::states::rebuild = true;
	return true;
}

bool uf::graph::requestMesh( pod::Graph& graph, int32_t meshID ) {
	const auto& meshes = graph.model->meshes;
	if ( meshID < 0 || meshID >= (int32_t) meshes.size() ) return false;
	auto& storage = uf::graph::getStorage( graph );
	std::lock_guard<std::mutex> lock( *storage.mutex );
	auto found = storage.drawn.residency.find( meshes[meshID] );
	if ( found == storage.drawn.residency.end() ) return false;
	if ( found->second == MESH_EVICTED ) found->second = MESH_LOADING;
	storage.stale = true;
	return true;
}

size_t uf::graph::evictedBytes( pod::Graph& graph ) {
	auto& storage = uf::graph::getStorage( graph );
	std::lock_guard<std::mutex> lock( *storage.mutex );
	size_t bytes = 0;
	const auto& streams = graph.model->streams.meshes;
	for ( auto& pair : storage.drawn.residency ) {
		auto meshIt = storage.meshes.map.find( pair.first );
		auto streamIt = streams.find( pair.first );
		if ( meshIt == storage.meshes.map.end() || streamIt == streams.end() ) continue;
		dataBuffers( meshIt->second, [&]( size_t buffer ) { if ( buffer < streamIt->second.buffers.size() ) bytes += streamIt->second.buffers[buffer].length; } );
	}
	return bytes;
}

size_t uf::graph::evictedMeshes( pod::Graph::Storage& storage ) {
	std::lock_guard<std::mutex> lock( *storage.mutex );
	return storage.drawn.residency.size();
}
uf::graph::TextureSlots uf::graph::textureSlots( pod::Graph::Storage& storage ) {
	TextureSlots slots;
	for ( auto& key : storage.images.keys ) {
		auto found = storage.images.map.find( key );
		if ( found == storage.images.map.end() ) continue;
		const auto kind = found->second.kind;
		if ( kind == uf::renderer::TextureKind::CUBE ) slots.cube.emplace_back( key );
		else if ( kind == uf::renderer::TextureKind::FLAT ) slots.flat.emplace_back( key );
	}
	return slots;
}

uf::stl::string uf::graph::imageOf( pod::Graph::Storage& storage, const TextureSlots& slots, int32_t texture, bool cube ) {
	if ( texture < 0 || texture >= (int32_t) storage.textures.keys.size() ) return {};
	auto found = storage.textures.map.find( storage.textures.keys[texture] );
	if ( found == storage.textures.map.end() ) return {};
	const auto& list = cube ? slots.cube : slots.flat;
	const int32_t slot = found->second.index;
	if ( slot < 0 || slot >= (int32_t) list.size() ) return {};
	if ( !list[slot].empty() && list[slot][0] == '\x01' ) return {};
	return list[slot];
}

size_t uf::graph::loadingMeshes( pod::Graph::Storage& storage ) {
	std::lock_guard<std::mutex> lock( *storage.mutex );
	size_t n = 0;
	for ( auto& pair : storage.drawn.residency ) n += pair.second == MESH_LOADING;
	return n;
}

void graphdetail::meshArrived( pod::Graph& graph, int32_t meshID ) {
	const auto& model = *graph.model;
	if ( meshID < 0 || meshID >= (int32_t) model.meshes.size() || meshID >= (int32_t) model.primitives.size() ) return;
	auto& storage = uf::graph::getStorage( graph );
	std::lock_guard<std::mutex> lock( *storage.mutex );
	storage.drawn.residency.erase( model.meshes[meshID] );
	// shown, the ones asked to be while it was away
	if ( !storage.drawn.wanted.empty() ) {
		auto& drawables = uf::drawable::drawables();
		std::lock_guard<std::mutex> drawn( *drawables.mutex );
		for ( auto& item : drawables.items ) {
			if ( !item.entity || item.entity->getComponent<pod::Drawable>().key != model.primitives[meshID] ) continue;
			if ( storage.drawn.wanted.erase( item.object ) > 0 ) uf::renderer::setHidden( item.object, false );
		}
	}
	uf::graph::touch( storage, model.primitives[meshID] );
}

namespace {
	struct WorldMesh {
		const pod::Node* node = NULL;
		uf::stl::vector<pod::Primitive>* primitives = NULL;
	};
	WorldMesh worldMeshOf( pod::Graph& graph, pod::Graph::Storage& storage ) {
		WorldMesh world;
		const auto& model = *graph.model;
		const int32_t index = graph.settings.stream.world;
		if ( index < 0 || index >= (int32_t) model.nodes.size() ) return world;
		const auto& node = model.nodes[index];
		if ( node.mesh < 0 || node.mesh >= (int32_t) model.meshes.size() || node.mesh >= (int32_t) model.primitives.size() ) return world;
		auto stream = model.streams.meshes.find( model.meshes[node.mesh] );
		if ( stream == model.streams.meshes.end() || stream->second.buffers.empty() ) return world;
		auto primitives = storage.primitives.map.find( model.primitives[node.mesh] );
		if ( primitives == storage.primitives.map.end() || primitives->second.empty() ) return world;
		world.node = &node;
		world.primitives = &primitives->second;
		return world;
	}
}

size_t uf::graph::worldDrawCount( pod::Graph& graph ) {
	auto& storage = uf::graph::getStorage( graph );
	std::lock_guard<std::mutex> lock( *storage.mutex );
	auto world = worldMeshOf( graph, storage );
	return world.primitives ? world.primitives->size() : 0;
}

bool uf::graph::worldDrawBoxes( pod::Graph& graph, uf::stl::vector<pod::Vector3f>& lo, uf::stl::vector<pod::Vector3f>& hi, uf::stl::vector<uint32_t>* chunks ) {
	lo.clear(); hi.clear();
	if ( chunks ) chunks->clear();
	auto& storage = uf::graph::getStorage( graph );
	std::lock_guard<std::mutex> lock( *storage.mutex );
	auto world = worldMeshOf( graph, storage );
	if ( !world.primitives ) return false;
	const auto model = uf::graph::placeOf( graph, graph.settings.stream.world );
	for ( auto& primitive : *world.primitives ) {
		const auto& bounds = primitive.instance.bounds;
		const bool valid = bounds.min.x <= bounds.max.x && bounds.min.y <= bounds.max.y && bounds.min.z <= bounds.max.z;
		const pod::Vector3f a = valid ? bounds.min : bounds.center, b = valid ? bounds.max : bounds.center;
		pod::Vector3f least = { std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max() }, most = { -least.x, -least.y, -least.z };
		for ( int corner = 0; corner < 8; ++corner ) {
			const pod::Vector3f point = { corner & 1 ? b.x : a.x, corner & 2 ? b.y : a.y, corner & 4 ? b.z : a.z };
			const auto at = uf::matrix::multiply( model, point, 1.0f );
			least = uf::vector::min( least, at ); most = uf::vector::max( most, at );
		}
		lo.emplace_back( least ); hi.emplace_back( most );
		if ( chunks ) chunks->emplace_back( primitive.instance.auxID );
	}
	return true;
}

bool uf::graph::setWorldDraws( pod::Graph& graph, const uf::stl::vector<int8_t>& levels ) {
	auto& storage = uf::graph::getStorage( graph );
	std::lock_guard<std::mutex> lock( *storage.mutex );
	auto world = worldMeshOf( graph, storage );
	if ( !world.primitives ) return false;
	uf::stl::vector<int8_t> said( world.primitives->size(), -1 );
	for ( size_t draw = 0; draw < said.size() && draw < levels.size(); ++draw ) {
		int level = std::min<int>( levels[draw], 3 );
		if ( level < 0 ) continue;
		const auto& lod = (*world.primitives)[draw].lod;
		while ( level > 0 && lod.levels[level].indices == 0 ) --level;
		said[draw] = (int8_t) level;
	}
	if ( said == graph.settings.stream.draws ) return false;
	graph.settings.stream.draws = std::move( said );
	return true;
}

bool uf::graph::worldDrawsApplied( pod::Graph& graph ) {
	return graph.settings.stream.draws.empty() || uf::algo::fnv1a( graph.settings.stream.draws ) == graph.settings.stream.hash;
}

size_t uf::graph::worldDrawsResident( pod::Graph& graph ) {
	auto& storage = uf::graph::getStorage( graph );
	std::lock_guard<std::mutex> lock( *storage.mutex );
	auto world = worldMeshOf( graph, storage );
	size_t resident = 0;
	if ( world.primitives ) for ( auto& primitive : *world.primitives ) resident += primitive.drawCommand.indices > 0;
	return resident;
}
