
#include <uf/engine/graph/graph.h>
#include <uf/engine/scene/settings.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/gi/static.h>
#include <uf/utils/debug/profile.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/memory/map.h>
#include <uf/utils/memory/unordered_set.h>
#include <uf/utils/memory/memcpy.h>

#include <uf/engine/ext.h>

#include "graph_internal.h"

using namespace graphdetail;

bool uf::graph::changedWithin( pod::Graph::Storage& storage, const pod::Vector4f& sphere ) {
	std::lock_guard<std::mutex> lock( *storage.mutex );
	if ( storage.changed.all ) return true;
	for ( const auto& s : storage.changed.spheres ) {
		const float dx = s.x - sphere.x, dy = s.y - sphere.y, dz = s.z - sphere.z, reach = s.w + sphere.w;
		if ( dx * dx + dy * dy + dz * dz <= reach * reach ) return true;
	}
	return false;
}

#if !UF_ENV_DREAMCAST
// draws that glow for the paths to pick from (`ptEmitterSample`): count and total weight first,
// then instance, triangles and cumulative weight each, at most `EMITTERS`
static constexpr size_t EMITTERS = 4096;
static uf::stl::vector<uint8_t> emittersOf( const uf::stl::vector<pod::Instance>& instances, const uf::stl::vector<uint32_t>& triangles, const uf::stl::vector<pod::Material>& materials, const uf::stl::vector<pod::Instance::Object>& objects ) {
	struct Emitter { uint32_t instance, triangles; float cumulative, weight; };
	uf::stl::vector<Emitter> list( 1, Emitter{ 0, 0, 0.0f, 0.0f } );
	float total = 0.0f;
	for ( size_t i = 0; i < instances.size() && i < triangles.size() && list.size() <= EMITTERS; ++i ) {
		const auto& instance = instances[i];
		if ( triangles[i] == 0 || instance.jointID >= 0 || instance.materialID >= materials.size() ) continue;
		if ( instance.objectID < objects.size() && objects[instance.objectID].sky != 0 ) continue;
		const auto& e = materials[instance.materialID].colorEmissive;
		const float weight = 0.2126f * e.x + 0.7152f * e.y + 0.0722f * e.z;
		if ( !( weight > 0.0f ) || !std::isfinite( weight ) ) continue;
		total += weight * float( triangles[i] );
		list.push_back( Emitter{ uint32_t( i ), triangles[i], total, weight } );
	}
	if ( !uf::scene::settings.rt.emitters ) { list.resize( 1 ); total = 0.0f; }
	list[0] = Emitter{ uint32_t( list.size() - 1 ), 0, total, 0.0f };
	uf::stl::vector<uint8_t> bytes( list.size() * sizeof(Emitter) );
	std::memcpy( bytes.data(), list.data(), bytes.size() );
	return bytes;
}
static bool updateEmitters( pod::Graph::Storage& storage, graphdetail::Layout& layout, const uf::stl::vector<pod::Material>& materials, const uf::stl::vector<pod::Instance::Object>& objects ) {
	return graphdetail::sendDifferences( storage, uf::renderer::SceneArray::PT_EMITTERS, layout.emitters, emittersOf( layout.instances, layout.emitterTriangles, materials, objects ), layout.uploaded );
}
static bool updateEmitters( pod::Graph::Storage& storage, const uf::stl::vector<pod::Instance>& instances, const uf::stl::vector<uint32_t>& triangles, const uf::stl::vector<pod::Material>& materials, const uf::stl::vector<pod::Instance::Object>& objects ) {
	const auto bytes = emittersOf( instances, triangles, materials, objects );
	return uf::renderer::uploadArray( storage.scene, uf::renderer::SceneArray::PT_EMITTERS, (const void*) bytes.data(), bytes.size() );
}
#endif

namespace {
	// Puts every object where its entity is. True when the object buffer is to be uploaded
	bool tickObjects( pod::Graph::Storage& storage ) {
		UF_PROFILE_ZONE("graph tick: objects");
		auto& tickCache = storage.tickCache;
		std::mutex changedMutex;
		bool uploadObjects = false;
		// model of every object from its entity's transform; slots are found when the maps change, the transform when the components do
		// the matrix is only built when the flattened transform changed, an unmoved object isn't written or compared
		// big graphs go to the workers
		auto& cache = tickCache;
		bool resync = !cache.uploadedValid;
		if ( cache.entitiesRevision != storage.entities.revision || cache.objectsRevision != storage.objects.revision || cache.keys != storage.objects.keys.size() ) {
			cache.items.clear();
			cache.items.reserve( storage.objects.keys.size() );
			for ( auto& key : storage.objects.keys ) {
				auto& item = cache.items.emplace_back();
				item.entity = &storage.entities.map[key];
				item.object = &storage.objects.map[key];
				item.follows = storage.ambientFollowers.count( key ) > 0;
			}
			cache.entitiesRevision = storage.entities.revision; cache.objectsRevision = storage.objects.revision; cache.keys = storage.objects.keys.size();
			resync = true;
		}
		const size_t count = cache.items.size();
		if ( cache.objects.size() != count ) { cache.objects.resize( count ); resync = true; }
		if ( resync ) for ( size_t i = 0; i < count; ++i ) cache.objects[i] = *cache.items[i].object;
		auto& out = cache.objects;
		std::atomic<bool> anyMoved{ false };
		auto tick = [&]( size_t i ) {
			auto& item = cache.items[i];
			uf::Entity* entity = *item.entity;
			if ( !entity ) return;
			if ( item.revision != entity->componentRevision() ) {
				item.transform = const_cast<pod::Transform<>*>( static_cast<const uf::Component*>( entity )->getComponentPointer<pod::Transform<>>() );
				item.revision = entity->componentRevision();
			}
			if ( !item.transform ) return;
			auto flat = uf::transform::flatten( *item.transform );
			const bool moved = !item.flatValid || std::memcmp( &flat.position, &item.flat.position, sizeof(flat.position) ) != 0 || std::memcmp( &flat.orientation, &item.flat.orientation, sizeof(flat.orientation) ) != 0 || std::memcmp( &flat.scale, &item.flat.scale, sizeof(flat.scale) ) != 0;
			if ( !moved && !item.prevStale ) return;
			auto& object = *item.object;
			object.previous = object.model;
			if ( moved ) {
				object.model = uf::transform::model( *item.transform );
				item.flat = flat; item.flatValid = true;
				// where it was and where it is, a shadow map is wrong in both: one is where it was drawn, the other where it should be
				if ( i < cache.bounds.size() && cache.bounds[i].w >= 0.0f ) {
					const auto& local = cache.bounds[i];
					const pod::Vector3f centre = { local.x, local.y, local.z };
					const auto sphereOf = [&]( const pod::Matrix4f& model ) {
						const float scale = std::max( { uf::vector::magnitude( uf::matrix::multiply( model, pod::Vector3f{ 1, 0, 0 }, 0.0f ) ), uf::vector::magnitude( uf::matrix::multiply( model, pod::Vector3f{ 0, 1, 0 }, 0.0f ) ), uf::vector::magnitude( uf::matrix::multiply( model, pod::Vector3f{ 0, 0, 1 }, 0.0f ) ) } );
						const pod::Vector3f world = uf::matrix::multiply( model, centre, 1.0f );
						return pod::Vector4f{ world.x, world.y, world.z, local.w * scale };
					};
					std::lock_guard<std::mutex> guard( changedMutex );
					storage.changed.spheres.emplace_back( sphereOf( object.previous ) );
					storage.changed.spheres.emplace_back( sphereOf( object.model ) );
				} else {
					std::lock_guard<std::mutex> guard( changedMutex );
					storage.changed.all = true;
				}
				if ( item.follows ) uf::graph::followAmbient( storage.ambientProbes, flat.position, item.ambientAt, item.ambientValid, object );
			}
			item.prevStale = moved;
			out[i] = object;
			anyMoved.store( true, std::memory_order_relaxed );
		};
		constexpr size_t chunk = 128;
		if ( count >= chunk * 4 && uf::thread::workers > 0 ) {
			std::atomic<size_t> next{ 0 };
			auto work = [&]{ for ( size_t begin = next.fetch_add( chunk ); begin < count; begin = next.fetch_add( chunk ) ) for ( size_t i = begin; i < std::min( begin + chunk, count ); ++i ) tick( i ); };
			auto tasks = uf::thread::schedule( true, false );
			for ( size_t i = 0, workers = std::min<size_t>( uf::thread::workers, count / chunk ); i < workers; ++i ) tasks.queue( work );
			auto tracker = uf::thread::execute( tasks );
			work(); // this thread takes its share
			uf::thread::wait( tracker );
		} else for ( size_t i = 0; i < count; ++i ) tick( i );
		uploadObjects = resync || anyMoved.load( std::memory_order_relaxed );
		if ( resync ) storage.changed.all = true;
		return uploadObjects;
	}

	bool upload( pod::Graph::Storage& storage, const uf::stl::vector<pod::Matrix4f>& joints, bool uploadObjects, bool& jointsChanged ) {
		UF_PROFILE_ZONE("graph tick: upload");
		auto& tickCache = storage.tickCache;
		bool rebuild = false;
		if ( !joints.empty() ) {
			rebuild = graphdetail::upload( storage, uf::renderer::SceneArray::JOINTS, (const void*) joints.data(), joints.size() * sizeof(pod::Matrix4f) ) || rebuild;

			// previous ones are the tick before's, given when they differ and once more after they stop
			if ( uf::renderer::caps().motion ) {
				auto& last = tickCache.joints;
				const bool same = last.size() == joints.size() && std::memcmp( last.data(), joints.data(), joints.size() * sizeof(pod::Matrix4f) ) == 0;
				if ( !same ) {
					const auto& previous = last.size() == joints.size() ? last : joints;
					rebuild = graphdetail::upload( storage, uf::renderer::SceneArray::JOINTS_PREVIOUS, (const void*) previous.data(), previous.size() * sizeof(pod::Matrix4f) ) || rebuild;
					last = joints;
					tickCache.jointsSettled = false;
					jointsChanged = true;
				} else if ( !tickCache.jointsSettled ) {
					rebuild = graphdetail::upload( storage, uf::renderer::SceneArray::JOINTS_PREVIOUS, (const void*) joints.data(), joints.size() * sizeof(pod::Matrix4f) ) || rebuild;
					tickCache.jointsSettled = true;
					jointsChanged = true;
				}
			}
		}
		if ( jointsChanged ) for ( size_t i = 0; i < tickCache.skinned.size() && i < tickCache.bounds.size(); ++i ) {
			if ( !tickCache.skinned[i] ) continue;
			const auto& local = tickCache.bounds[i];
			if ( local.w < 0.0f ) { storage.changed.all = true; continue; }
			const pod::Vector3f world = uf::matrix::multiply( tickCache.objects[i].model, pod::Vector3f{ local.x, local.y, local.z }, 1.0f );
			storage.changed.spheres.emplace_back( pod::Vector4f{ world.x, world.y, world.z, local.w * 2.0f + 1.0f } );
		}
		if ( uploadObjects ) {
			rebuild = graphdetail::upload( storage, uf::renderer::SceneArray::OBJECTS, (const void*) tickCache.objects.data(), tickCache.objects.size() * sizeof(pod::Instance::Object) ) || rebuild;
			tickCache.uploadedValid = true;
		}
		return rebuild;
	}

	// The keys whose draws were given a box (their rows are not what they were laid out as)
	uf::stl::vector<uf::stl::string> boundDraws( pod::Graph::Storage& storage ) {
		uf::stl::vector<uf::stl::string> bound;
		// box of what each draw draws, from its vertices: importer boxes are of the cell and a triangle is of it by its middle, so some stick out
		// culling would leave out what is outside the box; done once per draw (a mark in the box's padding)
		for ( auto& key : storage.primitives.keys ) {
			auto& primitives = storage.primitives.map[key];
			auto& grouped = storage.instances.map[key];
			if ( primitives.empty() || grouped.size() < primitives.size() ) continue;
			auto& mesh = storage.meshes.map[key];
			if ( mesh.buffer_views.size() < primitives.size() ) continue;
			const size_t instancesOf = grouped.size() / primitives.size();
			for ( size_t drawID = 0; drawID < primitives.size(); ++drawID ) {
				if ( grouped[drawID].bounds.padding1 == 1.0f ) continue;
				const auto& view = mesh.buffer_views[drawID];
				if ( !view.has( "position" ) || !view["position"].valid() || view.vertex.count == 0 ) continue;
				pod::Vector3f lo = { std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max() }, hi = { -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max() };
				for ( size_t v = 0; v < view.vertex.count; ++v ) {
					const pod::Vector3f p = uf::mesh::fetchVertex( view, view["position"], v );
					lo = uf::vector::min( lo, p ); hi = uf::vector::max( hi, p );
				}
				if ( !( lo.x <= hi.x && lo.y <= hi.y && lo.z <= hi.z ) ) continue;
				for ( size_t i = 0; i < instancesOf; ++i ) {
					auto& bounds = grouped[i * primitives.size() + drawID].bounds;
					bounds.min = lo; bounds.max = hi;
					bounds.center = ( lo + hi ) * 0.5f; bounds.extent = uf::vector::abs( hi - lo ) * 0.5f;
					bounds.padding1 = 1.0f; // made from the vertices
				}
				if ( bound.empty() || bound.back() != key ) bound.emplace_back( key );
			}
		}
		return bound;
	}

	void boundObjects( pod::Graph::Storage& storage ) {
		auto& tickCache = storage.tickCache;
		tickCache.bounds.assign( storage.objects.keys.size(), pod::Vector4f{ 0, 0, 0, -1 } );
		tickCache.skinned.assign( storage.objects.keys.size(), 0 );
		{
			uf::stl::vector<pod::Vector3f> lo( storage.objects.keys.size(), pod::Vector3f{ 1.0e30f, 1.0e30f, 1.0e30f } ), hi( storage.objects.keys.size(), pod::Vector3f{ -1.0e30f, -1.0e30f, -1.0e30f } );
			uf::stl::vector<uint8_t> unknown( storage.objects.keys.size(), 0 );
			for ( auto& key : storage.primitives.keys ) for ( auto& instance : storage.instances.map[key] ) {
				if ( instance.objectID >= lo.size() ) continue;
				const auto& b = instance.bounds;
				const float span = b.max.x - b.min.x + b.max.y - b.min.y + b.max.z - b.min.z;
				if ( !( b.min.x <= b.max.x && b.min.y <= b.max.y && b.min.z <= b.max.z ) || !std::isfinite( span ) || span > 1.0e6f ) { unknown[instance.objectID] = 1; continue; }
				for ( int a = 0; a < 3; ++a ) { lo[instance.objectID][a] = std::min( lo[instance.objectID][a], b.min[a] ); hi[instance.objectID][a] = std::max( hi[instance.objectID][a], b.max[a] ); }
				if ( instance.jointID >= 0 ) tickCache.skinned[instance.objectID] = 1;
			}
			for ( size_t i = 0; i < lo.size(); ++i ) {
				if ( unknown[i] || lo[i].x > hi[i].x ) continue;
				const pod::Vector3f centre = { 0.5f * ( lo[i].x + hi[i].x ), 0.5f * ( lo[i].y + hi[i].y ), 0.5f * ( lo[i].z + hi[i].z ) };
				tickCache.bounds[i] = pod::Vector4f{ centre.x, centre.y, centre.z, 0.5f * uf::vector::magnitude( pod::Vector3f{ hi[i].x - lo[i].x, hi[i].y - lo[i].y, hi[i].z - lo[i].z } ) };
			}
		}
	}

	// lays out the draws that changed (layout.cpp) and sends them to the buffers the shaders read, true if a buffer was remade
	bool rebuildDraws( pod::Graph::Storage& storage, uf::stl::vector<pod::Material>& materials, uf::stl::vector<pod::Texture>& textures ) {
		UF_PROFILE_ZONE("graph tick: rebuild draws");
		auto& tickCache = storage.tickCache;
		auto& layout = layoutOf( storage );
		bool rebuild = false;
		storage.stale = false;

		{ UF_PROFILE_ZONE("graph tick: rebuild bounds");
		for ( auto& key : boundDraws( storage ) ) touchKey( layout, key );
		boundObjects( storage );
		}

		{ UF_PROFILE_ZONE("graph tick: rebuild layout");
		refreshLayout( storage, layout );
		}

		{ UF_PROFILE_ZONE("graph tick: rebuild buffers");
		rebuild = sendLayout( storage, layout ) || rebuild;
		for ( auto& key : storage.textures.keys ) textures.emplace_back( storage.textures.map[key] );
		for ( auto& key : storage.materials.keys ) materials.emplace_back( storage.materials.map[key] );
		rebuild = sendDifferences( storage, uf::renderer::SceneArray::TEXTURES, layout.textures, textures, layout.uploaded ) || rebuild;
		rebuild = sendDifferences( storage, uf::renderer::SceneArray::MATERIALS, layout.materials, materials, layout.uploaded ) || rebuild;
#if !UF_ENV_DREAMCAST
		if ( uf::renderer::caps().rt ) rebuild = updateEmitters( storage, layout, materials, tickCache.objects ) || rebuild;
#endif
		}

		{ UF_PROFILE_ZONE("graph tick: rebuild indirect");
		sendIndirect( storage, layout );
		}

#if !UF_ENV_DREAMCAST
		{ UF_PROFILE_ZONE("graph tick: rebuild gi");
		rebuild = uf::gi::upload( storage ) || rebuild;
		rebuild = uf::gi::dynamics( storage, layout.dynamicInstances, layout.dynamicTriangles ) || rebuild;
		}
#endif

		layout.uploaded = true;
		return rebuild;
	}

	// renderer rebinds what it draws with (what is bound to the scene's arrays made again: the renderer's, see its views and drawables)
	void requestRebuild( pod::Graph::Storage& storage ) {
		UF_MSG_DEBUG_IN(Graph, "Graph buffers requesting renderer update");
		uf::renderer::states::rebuild = true;
	}
}

bool uf::graph::tick( pod::Graph::Storage& storage ) {
	::handOverPending( storage ); // before the lock: it makes graphics
	std::lock_guard<std::mutex> lock(*storage.mutex);
	bool rebuild = false;

	STATIC_THREAD_LOCAL(uf::stl::vector<pod::Matrix4f>, joints);
	STATIC_THREAD_LOCAL(uf::stl::vector<pod::Material>, materials);
	STATIC_THREAD_LOCAL(uf::stl::vector<pod::Texture>, textures);

	storage.changed.spheres.clear();
	storage.changed.all = false;

	{ UF_PROFILE_ZONE("graph tick: joints");
	for ( auto& key : storage.joints.keys ) {
		joints.insert( joints.end(), storage.joints.map[key].begin(), storage.joints.map[key].end() );
	}
	}

	// the lightmaps that change when their lights do
#if !UF_ENV_DREAMCAST
	if ( uf::graph::updateLightmaps( storage ) > 0 ) uf::gi::fieldTouched();
#else
	uf::graph::updateLightmaps( storage );
#endif

	bool jointsChanged = false;
	const bool wasStale = storage.stale;
	const bool uploadObjects = tickObjects( storage );
	rebuild = upload( storage, joints, uploadObjects, jointsChanged ) || rebuild;
	if ( storage.stale ) rebuild = rebuildDraws( storage, materials, textures ) || rebuild;

#if !UF_ENV_DREAMCAST
	if ( wasStale || rebuild ) storage.changed.all = true;
	if ( storage.changed.all || !storage.changed.spheres.empty() ) ++storage.changed.version;
	if ( uploadObjects || jointsChanged || wasStale || rebuild ) uf::gi::dynamicTouched();
#endif

#if !UF_ENV_DREAMCAST
	rebuild = uf::gi::growLightMasks( storage ) || rebuild;
#endif

#if !UF_ENV_DREAMCAST
	uf::gi::maskTick( storage );
#endif
	if ( rebuild ) requestRebuild( storage );

	return rebuild;
}

void uf::graph::aggregate() {
	return uf::graph::aggregate( uf::scene::getCurrentScene(), uf::graph::globalStorage );
}
void uf::graph::aggregate( uf::Object& object, pod::Graph::Storage& storage ) {
	STATIC_THREAD_LOCAL(uf::stl::vector<pod::Instance>, instances);
	STATIC_THREAD_LOCAL(uf::stl::vector<pod::Instance::Addresses>, addresses);
	STATIC_THREAD_LOCAL(uf::stl::vector<pod::LODMetadata>, lodMetadata);
	STATIC_THREAD_LOCAL(uf::stl::vector<pod::Matrix4f>, joints);
	STATIC_THREAD_LOCAL(uf::stl::vector<pod::Instance::Object>, objects);
	STATIC_THREAD_LOCAL(uf::stl::vector<pod::Material>, materials);
	STATIC_THREAD_LOCAL(uf::stl::vector<pod::Texture>, textures);
	STATIC_THREAD_LOCAL(uf::stl::vector<pod::DrawCommand>, drawCommands);
	STATIC_THREAD_LOCAL(uf::stl::vector<uint32_t>, emitterTriangles);

	auto entities = object.as<uf::Scene>().getGraph();
	for ( auto entity : entities ) {
		if ( !entity->hasComponent<pod::Graph>() || !entity->hasComponent<pod::Graph::Storage>() ) continue;

		auto& storage = entity->getComponent<pod::Graph::Storage>();

		uint32_t offsetInstances = instances.size();
		uint32_t offsetObjects   = objects.size();
		uint32_t offsetMaterials = materials.size();
		uint32_t offsetTextures  = textures.size();
		int32_t  offsetJoints	 = joints.size();

		for ( auto& key : storage.objects.keys ) {
			objects.emplace_back( storage.objects.map[key] );
		}

		for ( auto& key : storage.textures.keys ) {
			auto& tex = storage.textures.map[key];
			textures.emplace_back( tex );
		}

		for ( auto& key : storage.materials.keys ) {
			auto mat = storage.materials.map[key];
			for ( const auto& field : uf::graph::materialTextures() ) if ( mat.*field.index >= 0 ) mat.*field.index += offsetTextures;
			materials.emplace_back( mat );
		}

		for ( auto& key : storage.joints.keys ) {
			joints.insert( joints.end(), storage.joints.map[key].begin(), storage.joints.map[key].end() );
		}

		for ( auto& key : storage.primitives.keys ) {
			for ( auto primitive : storage.primitives.map[key] ) {
				primitive.instance.materialID += offsetMaterials;
				primitive.instance.objectID += offsetObjects;

				if ( primitive.instance.jointID >= 0 ) primitive.instance.jointID += offsetJoints;
				if ( primitive.instance.lightmapID >= 0 ) primitive.instance.lightmapID += offsetTextures;

				primitive.drawCommand.instanceID += offsetInstances;

				drawCommands.emplace_back( primitive.drawCommand );
				instances.emplace_back( primitive.instance );
				emitterTriangles.emplace_back( primitive.drawCommand.indices / 3 );
				lodMetadata.emplace_back( primitive.lod );
				addresses.emplace_back( primitive.addresses );
			}
		}
	}

	bool rebuild = false;
	rebuild = graphdetail::upload( storage, uf::renderer::SceneArray::INSTANCES, (const void*) instances.data(), instances.size() * sizeof(pod::Instance) ) || rebuild;
	rebuild = graphdetail::upload( storage, uf::renderer::SceneArray::ADDRESSES, (const void*) addresses.data(), addresses.size() * sizeof(pod::Instance::Addresses) ) || rebuild;
	rebuild = graphdetail::upload( storage, uf::renderer::SceneArray::DRAW_COMMANDS, (const void*) drawCommands.data(), drawCommands.size() * sizeof(pod::DrawCommand) ) || rebuild;
	rebuild = graphdetail::upload( storage, uf::renderer::SceneArray::LOD_METADATA, (const void*) lodMetadata.data(), lodMetadata.size() * sizeof(pod::LODMetadata) ) || rebuild;
	rebuild = graphdetail::upload( storage, uf::renderer::SceneArray::MATERIALS, (const void*) materials.data(), materials.size() * sizeof(pod::Material) ) || rebuild;
	rebuild = graphdetail::upload( storage, uf::renderer::SceneArray::TEXTURES, (const void*) textures.data(), textures.size() * sizeof(pod::Texture) ) || rebuild;
	rebuild = graphdetail::upload( storage, uf::renderer::SceneArray::OBJECTS, (const void*) objects.data(), objects.size() * sizeof(pod::Instance::Object) ) || rebuild;
#if !UF_ENV_DREAMCAST
	if ( uf::renderer::caps().rt ) rebuild = updateEmitters( storage, instances, emitterTriangles, materials, objects ) || rebuild;
#endif
	storage.tickCache.uploadedValid = false;
	storage.drawLayout.layout.reset();

	if ( !joints.empty() ) {
		rebuild = graphdetail::upload( storage, uf::renderer::SceneArray::JOINTS, (const void*) joints.data(), joints.size() * sizeof(pod::Matrix4f) ) || rebuild;
		if ( uf::renderer::caps().motion ) {
			rebuild = graphdetail::upload( storage, uf::renderer::SceneArray::JOINTS_PREVIOUS, (const void*) joints.data(), joints.size() * sizeof(pod::Matrix4f) ) || rebuild; // nothing moved yet
			storage.tickCache.joints = joints;
			storage.tickCache.jointsSettled = true;
		}
	}

	if ( rebuild ) {
		uf::renderer::states::rebuild = true;
	}
}
