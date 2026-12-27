#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/animated.h>
#include <limen/engine/graph/spawn.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/gi/static.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/hash.h>
#include <limen/utils/debug/profile.h>
#include <limen/utils/thread/thread.h>
#include <limen/utils/string/base64.h>
#include <limen/utils/memory/map.h>
#include <limen/utils/memory/unordered_set.h>
#include <limen/utils/memory/memcpy.h>
#include <limen/ext/xatlas/xatlas.h>
#include <limen/utils/math/physics/broadphase/bvh.h>

#include <limen/engine/ext.h>

#if LIMEN_ENV_DREAMCAST
	#define LIMEN_DEBUG_TIMER_MULTITRACE_START(...) LIMEN_TIMER_MULTITRACE_START(__VA_ARGS__)
	#define LIMEN_DEBUG_TIMER_MULTITRACE(...) LIMEN_TIMER_MULTITRACE(__VA_ARGS__)
	#define LIMEN_DEBUG_TIMER_MULTITRACE_END(...) LIMEN_TIMER_MULTITRACE_END(__VA_ARGS__)
#else
	#define LIMEN_DEBUG_TIMER_MULTITRACE_START(...)
	#define LIMEN_DEBUG_TIMER_MULTITRACE(...)
	#define LIMEN_DEBUG_TIMER_MULTITRACE_END(...)
#endif


// to-do: fix LOD1+ breaking

#include <limen/engine/graph/residency.h>

#include "graph_internal.h"

using namespace graphdetail;

namespace {
	// image halved `times`, no fewer than 8 texels on the shorter side
	int detailFor( const pod::Image& image, int wanted ) {
		int level = std::max( wanted, 0 );
		while ( level > 0 && ( std::min( image.size.x, image.size.y ) >> level ) < 8 ) --level;
		return level;
	}
}

// reads outstanding across every scene, plus the start-up tests' before there is one; a restart waits for all of them
size_t limen::graph::reading() {
	size_t outstanding = 0;
	for ( auto* scene : limen::scene::scenes ) if ( scene && scene->hasComponent<limen::graph::Residency>() ) outstanding += scene->getComponent<limen::graph::Residency>().outstanding;
	if ( limen::Entity::null.hasComponent<limen::graph::Residency>() ) outstanding += limen::Entity::null.getComponent<limen::graph::Residency>().outstanding;
	return outstanding;
}
void graphdetail::drawNode( limen::Object& root, const pod::Node& node, limen::Object& entity ) {
	if ( !limen::graph::drawDefaultsOf( root ).render ) return;
	auto& drawable = entity.getComponent<pod::Drawable>();
	const auto key = drawable.key.empty() ? limen::graph::modelOf( root ).meshes[node.mesh] : drawable.key; // what it is drawn with, limen::graph::drawWith
	// drawn already: its buffers updated, rebound at new addresses
	if ( drawable.drawn ) limen::renderer::updateMesh( drawable.mesh, limen::graph::ofHolder<limen::graph::Resources>( root ).meshes.map[key] );
	else graphdetail::drawMesh( root, entity );
	limen::graph::touch( limen::graph::ofHolder<limen::graph::Drawn>( root ), key );
}
void limen::graph::reload( limen::Object& root, const pod::Node& node ) {
	const auto& model = limen::graph::modelOf( root );
	auto* drawn = limen::graph::entityOf( root, (int32_t) ( &node - model.nodes.data() ) );
	// none if gone, released or not set up yet: draws and bodies are set up as its instance enters, limen::graph::enter
	if ( !limen::graph::objectOf( drawn ) ) return;
	auto& entity = *drawn;

	auto meshName = model.meshes[node.mesh];
	// a mesh evicted since it was requested has no data
	if ( limen::graph::ofHolder<limen::graph::Residency>( root ).meshes.count( meshName ) > 0 ) return;

	graphdetail::drawNode( root, node, entity );

	// its body from its mesh or collision model, per its entity's physics, limen::ObjectBehavior; the entity builds shape bodies itself
	if ( limen::ObjectBehavior::ofItsMesh( limen::ObjectBehavior::physicsOf( entity ) ) ) limen::graph::meshBody( root, entity, meshName );
}
void limen::graph::meshBody( limen::Object& root, limen::Object& entity, const limen::stl::string& meshName ) {
	const auto& physics = limen::ObjectBehavior::physicsOf( entity );
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
	const auto collider = limen::graph::colliderOf( limen::graph::modelOf( root ), meshName );
	auto& bvh = resources.bvhs[collider.empty() ? meshName : collider];
	const limen::Mesh& shape = resources.meshes.map[collider.empty() ? meshName : collider];
	auto created = entity.hasComponent<pod::PhysicsBody>();
	auto& body = entity.getComponent<pod::PhysicsBody>();
	if ( !created ) limen::physics::create( entity, physics.mass, limen::vector::isValid( physics.center ) ? physics.center : pod::Vector3f{} );
	bool initialized = false;
	// to-do: find a better initialization marker
	switch ( body.collider.type ) {
		case pod::ShapeType::MESH:
		case pod::ShapeType::CONVEX_HULL:
			initialized = true;
		break;
	}
	if ( !initialized ) {
		limen::physics::initialize( body, shape, bvh, physics.type != limen::ObjectBehavior::MESH );
		limen::ObjectBehavior::configure( body, physics );
	} else {
		limen::physics::update( body );
	}
}
limen::stl::string limen::graph::bodyMeshOf( const limen::graph::Model& model ) {
	limen::stl::string first;
	for ( const auto& node : model.nodes ) {
		if ( node.mesh < 0 || node.mesh >= (int32_t) model.meshes.size() ) continue;
		const auto& name = model.meshes[node.mesh];
		if ( !limen::graph::colliderOf( model, name ).empty() ) return name;
		if ( first.empty() ) first = name;
	}
	return first;
}
void limen::graph::reload( limen::Object& root ) {
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
	auto& residency = limen::graph::ofHolder<limen::graph::Residency>( root );
	// reads arrive frames later: root, instance and streams are valid while `lives`, the resources while `registry`
	auto& instance = root.getComponent<limen::graph::Instance>();
	auto& streams = root.getComponent<limen::graph::Streaming>();
	const std::weak_ptr<bool> lives = instance.lifetime;
	const std::weak_ptr<std::mutex> registry = resources.mutex;

	limen::stl::unordered_map<limen::stl::string, TextureDescriptor> textureDescriptors;
	limen::stl::unordered_map<limen::stl::string, limen::stl::vector<int32_t>> textureDeps;

	// a reload's reads, mesh draws, buffers and textures, are outstanding until they arrive; nothing of this instance is requested again meanwhile
	// a count, not a flag: a texture-only reload's flag was cleared by a mesh's arrival; per instance, or one reloaded once could starve behind another's
	auto& outstanding = streams.outstanding;
	if ( outstanding > 0 ) {
		if ( limen::time::current - streams.outstandingSince < 15.0 ) return;
		LIMEN_MSG_WARNING( "Graph: what a reload of {} asked to be read has not arrived in 15 s: it is asked for again", instance.model->uri );
		residency.outstanding -= std::min( residency.outstanding, outstanding );
		outstanding = 0;
	}
	auto begin = [&]() { if ( outstanding++ == 0 ) streams.outstandingSince = limen::time::current; ++residency.outstanding; };
	auto arrived = [&streams, &residency, lives, registry]() {
		if ( !lives.expired() && streams.outstanding > 0 ) --streams.outstanding;
		if ( !registry.expired() && residency.outstanding > 0 ) --residency.outstanding;
	};

	struct PendingMeshWork {
		bool needsFullLoad = false;
		bool needsSparseUpdate = false;
		bool needsFallbackBinding = false;
		bool needsBvhLoad = false;
		limen::stl::vector<int8_t> queuedLODs;
		limen::stl::vector<int32_t> dependentNodes;
	};

	struct ActiveDraw {
		size_t drawID;
		int8_t lodLevel;
		uint32_t fileVertexID;
		bool canReuse;
		pod::DrawCommand oldCmd;
	};

	struct LoadMeshContext {
		int32_t meshID;
		limen::stl::vector<int32_t> deps;
		limen::stl::atomic<int> pendingReads{0};
		limen::stl::vector<uint8_t> bvhRawBuffer;
		limen::stl::unordered_map<size_t, limen::stl::vector<uint8_t>> completedBuffers;

		uint32_t vertexCount = 0;
		uint32_t indexCount = 0;
		limen::stl::vector<std::pair<size_t, pod::DrawCommand>> updatedCommands;
		limen::stl::unordered_map<size_t, size_t> bufferSizes;
	};

	limen::stl::unordered_map<int32_t, PendingMeshWork> pendingMeshes;
	limen::asset::Read::container_t readQueue;

	auto oldHash = streams.hash;
	auto newHash = oldHash;

	const auto slots = limen::graph::textureSlots( resources );
	int drawLevel = 0;
	const auto& animations = limen::graph::ofHolder<limen::graph::TextureAnimations>( root );
	auto registerImage = [&]( const limen::stl::string& imageKey, bool isSRGB, bool visible, int32_t nodeIndex, bool cube ) {
		if ( imageKey.empty() ) return;
		auto found = resources.images.map.find( imageKey );
		if ( found == resources.images.map.end() ) return;
		auto& desc = textureDescriptors[imageKey];
		desc.srgb = isSRGB;
		desc.references += visible ? 1 : 0;
		if ( visible ) desc.level = (uint8_t) std::min<int>( desc.level, drawLevel );
		desc.layers = found->second.kind == limen::renderer::TextureKind::CUBE ? 6 : 1;
		desc.cube = desc.cube || cube;
		textureDeps[imageKey].emplace_back(nodeIndex);
	};
	auto registerTexture = [&](int32_t texturePlace, bool isSRGB, bool visible, int32_t nodeIndex, bool cube = false) {
		registerImage( limen::graph::imageOf( resources, slots, texturePlace, cube ), isSRGB, visible, nodeIndex, cube );
		// an animated one's frames, each shown in turn
		if ( cube || texturePlace < 0 || texturePlace >= (int32_t) resources.textures.keys.size() ) return;
		if ( const auto* animation = limen::graph::animationOf( animations, resources.textures.keys[texturePlace] ) ) for ( const auto& frame : animation->frames ) registerImage( frame, isSRGB, visible, nodeIndex, false );
	};
	auto registerDraw = [&](const pod::Primitive& primitive, bool visible, int32_t nodeIndex) {
		registerTexture(primitive.instance.lightmapID, false, visible, nodeIndex);
		registerTexture(primitive.instance.cubemapID, false, visible, nodeIndex, true);
		const auto place = primitive.instance.materialID;
		if ( place < 0 || place >= (int32_t) resources.materials.keys.size() ) return;
		auto material = resources.materials.map.find( resources.materials.keys[place] );
		if ( material == resources.materials.map.end() ) return;
		for ( const auto& field : limen::graph::materialTextures() ) registerTexture( material->second.*field.index, field.index == &pod::Material::indexAlbedo, visible, nodeIndex );
		registerTexture(material->second.indexCubemap, true, visible, nodeIndex, true);
	};

	const auto& model = *instance.model;
	for ( size_t place = 0; place < model.nodes.size(); ++place ) {
		const auto& node = model.nodes[place];
		const int32_t index = (int32_t) place;
		if ( !(0 <= node.mesh && node.mesh < model.meshes.size()) ) continue;
		auto* spawned = instance.entityOf( index );
		if ( !spawned || limen::graph::despawned( root, index ) ) continue; // a detached one, its region away, needs none

		auto& entity = *spawned;

		auto meshName = model.meshes[node.mesh];
		auto& mesh = resources.meshes.map[meshName];
		const auto& meshStream = streamOf( model.streams.meshes, meshName );
		auto& primitives = resources.primitives.map[meshName];

		const bool streamed = index == model.world && !meshStream.buffers.empty() && !primitives.empty() && streams.draws.size() == primitives.size();

		bool needsGraphicBinding = !entity.hasComponent<pod::Drawable>() || !entity.getComponent<pod::Drawable>().drawn;
		auto& work = pendingMeshes[node.mesh];
		work.dependentNodes.emplace_back( index );
		if ( work.queuedLODs.empty() && primitives.size() > 0 ) {
			work.queuedLODs.resize( primitives.size(), -1 );
		}

		// by the resources' key, not the raw map: a key added through the map is untracked, so a release would miss this BVH and the next mesh
		// of that name would collide as its triangles
		auto& bvh = resources.bvhs[meshName];
		const auto& bvhStream = streamOf( model.streams.bvhs, meshName );
		if ( bvh.indices.empty() && bvhStream.buffer.length > 0 ) {
			work.needsBvhLoad = true;
		}

		if ( streamed && mesh.indirect.count && mesh.indirect.count <= primitives.size() ) {
			work.queuedLODs = streams.draws;

			auto drawCommandHash = limen::algo::fnv1a(work.queuedLODs);
			streams.lastUpdate = limen::time::current;

			if ( drawCommandHash != oldHash ) {
				work.needsSparseUpdate = true;
				newHash = drawCommandHash;
			} else if ( needsGraphicBinding ) {
				work.needsFallbackBinding = true;
			}

		} else {
			bool buffersEmpty = false;
			for ( auto& attribute : mesh.index.attributes ) {
				if ( mesh.buffers[attribute.buffer].empty() && !meshStream.buffers.empty() ) buffersEmpty = true;
			}
			for ( auto& attribute : mesh.vertex.attributes ) {
				if ( mesh.buffers[attribute.buffer].empty() && !meshStream.buffers.empty() ) buffersEmpty = true;
			}

			// an evicted mesh has no graphic until requested, see limen/engine/graph/residency.h
			auto& meshes = residency.meshes;
			auto given = meshes.find( meshName );
			if ( !buffersEmpty && given != meshes.end() ) { meshes.erase( given ); given = meshes.end(); }
			if ( buffersEmpty && given != meshes.end() && given->second == limen::graph::MESH_EVICTED ) {}
			else if ( buffersEmpty ) work.needsFullLoad = true;
			else if ( needsGraphicBinding ) work.needsFallbackBinding = true;
		}

		if ( streams.textures ) {
			for ( size_t drawID = 0; drawID < primitives.size(); ++drawID ) {
				auto& primitive = primitives[drawID];
				bool visible = primitive.drawCommand.instances > 0 && primitive.drawCommand.indices > 0;

				drawLevel = streamed && streams.detail && drawID < streams.draws.size() ? std::max<int>( streams.draws[drawID], 0 ) : 0;
				registerDraw( primitive, visible, index );
			}
		}
	}

	if ( streams.textures ) for ( size_t place = 0; place < model.nodes.size(); ++place ) {
		const auto& node = model.nodes[place];
		if ( ( instance.entityOf( (int32_t) place ) && !limen::graph::despawned( root, (int32_t) place ) ) || node.mesh < 0 || node.mesh >= (int32_t) model.meshes.size() ) continue;
		auto found = resources.primitives.map.find( model.meshes[node.mesh] );
		if ( found == resources.primitives.map.end() ) continue;
		for ( auto& primitive : found->second ) registerDraw( primitive, false, (int32_t) place );
	}
	// the map's sky, seen whatever is drawn (no draw's texture: the renderers take it from the scene's images)
	if ( streams.textures ) registerImage( limen::graph::ofHolder<limen::graph::Scenery>( root ).sky, true, true, -1, true );

	streams.hash = newHash;
	limen::graph::touch( root );

	struct LoadTextureContext {
		limen::stl::string key;
		limen::stl::string formatHint;
		limen::stl::vector<int32_t> deps;
		pod::Image image;
		limen::renderer::TextureDesc desc;
		int detail = 0;
	};


	const int32_t loadBudget = streams.texturesPerReload;
	int32_t startedLoads = 0, detailsUpdated = 0;
	for ( auto& [ key, descriptor ] : textureDescriptors ) {
		auto& entry = resources.images[key];
		auto& image = entry.data;
		bool visible = descriptor.references > 0;
		auto ctx = std::make_shared<LoadTextureContext>();
		int target = 0;
	#if !LIMEN_ENV_DREAMCAST
		if ( streams.detail && !descriptor.cube && descriptor.layers <= 1 && descriptor.level != 255 ) target = std::min<int>( descriptor.level, 2 );
	#endif

		if ( visible && !entry.texture ) {
			if ( !image.pixels.empty() ) continue;
			if ( loadBudget > 0 && startedLoads++ >= loadBudget ) continue; // the next reload asks for the rest

			const auto& imgStream = streamOf( model.streams.images, key );
			size_t readLen = imgStream.buffer.length > 0 ? imgStream.buffer.length : limen::io::size(imgStream.buffer.filename);
			if ( readLen <= 0 ) continue;

			ctx->desc = entry.desc; // as decided at process: a cube's srgb, which this pass had linear
			ctx->desc.kind = entry.kind;
			ctx->key = key;
			ctx->detail = target;
			ctx->formatHint = limen::io::extension(image.filename);
			ctx->deps = std::move( textureDeps[key] );
			if ( imgStream.buffer.filename.find(".dtex") != limen::stl::string::npos ) ctx->formatHint = "dtex";

			begin();
			limen::asset::read( readQueue, imgStream.buffer.filename, imgStream.buffer.offset, readLen, [ctx, &resources, registry, lives, arrived](limen::stl::vector<uint8_t>&& buffer) mutable {
				limen::image::open( ctx->image, buffer, ctx->formatHint, false );

				limen::thread::queue( limen::thread::mainThreadName, [ctx, &resources, registry, lives, arrived]() mutable {
					arrived();
					if ( lives.expired() || registry.expired() ) return; // it was released, or its resources destroyed with their scene
					auto found = resources.images.map.find( ctx->key );
					if ( found == resources.images.map.end() ) return; // its name given back
					auto& entry = found->second;
					entry.data = std::move(ctx->image);
					const int level = detailFor( entry.data, ctx->detail );
					const auto give = [&]( const pod::Image& scaled ) { if ( entry.texture ) limen::renderer::updateTexture( entry.texture, scaled ); else entry.texture = limen::renderer::createTexture( scaled, ctx->desc ); };
					pod::Image scratch;
					give( drawnImage( entry.data, ctx->desc, level, scratch ) );
					entry.detail = (uint8_t) level;
					// no rebind here: Vulkan's view table is rebuilt from the scene's images each frame, GL rebinds its drawables when they change

				#if LIMEN_ENV_DREAMCAST
					limen::image::clear( entry.data );
				#endif
				});
			});
		} else if ( visible && entry.texture && target != entry.detail && !image.pixels.empty() && detailsUpdated < streams.detailPerReload ) {
			const int level = detailFor( image, target );
			if ( level == entry.detail ) continue;
			++detailsUpdated;
			pod::Image scratch;
			limen::renderer::updateTexture( entry.texture, drawnImage( image, entry.desc, level, scratch ) ); // rebuilt per its descriptor
			entry.detail = (uint8_t) level;
		} else if ( !visible && entry.texture && !descriptor.cube && descriptor.layers <= 1 ) {
			// plain 2D only: an evicted cube map once took the 2D empty texture's place, shifting every later slot
			limen::image::clear( image );
			limen::renderer::destroyTexture( entry.texture );
			entry.texture = 0;
		}
	}

	for ( auto& [ meshID, work ] : pendingMeshes ) {
		auto& key = model.meshes[meshID];
		auto& mesh = resources.meshes.map[key];
		const auto& meshStream = streamOf( model.streams.meshes, key );
		const auto& bvhStream = streamOf( model.streams.bvhs, key );
		auto& primitives = resources.primitives.map[key];

		auto ctx = std::make_shared<LoadMeshContext>();

		// lambda hell, would be nice to instead allow for a void* userdata argument, but for now this isn't every frame so the penalty is negligible
		// its root, or none when no entity is left to draw it
		const auto drawer = [root = &root, instance = &instance]() -> limen::Object* { for ( auto* entity : instance->entities ) if ( entity ) return root; return NULL; };
		auto finalizeStream = [ctx, instance = &instance, &resources, holder = &limen::graph::holderOf( root ), lives, registry, arrived, drawer]() {
			if ( lives.expired() || registry.expired() ) return arrived(); // it or its resources are gone: the data read is no one's
			auto* root = drawer();
			const auto meshKey = instance->model->meshes[ctx->meshID]; // a copy: ownModel below may replace a shared model
			auto& mesh = resources.meshes.map[meshKey];
			auto& primitives = resources.primitives.map[meshKey];
			auto& bvh = resources.bvhs[meshKey];

			for ( auto& [b, buf] : ctx->completedBuffers ) {
				std::swap(mesh.buffers[b], buf);
			}

			mesh.vertex.count = ctx->vertexCount;
			mesh.index.count = ctx->indexCount;

			bool rebuildBvh = false;
			if ( !ctx->bvhRawBuffer.empty() ) {
				if ( !limen::bvh::deserialize( bvh, ctx->bvhRawBuffer ) && root ) {
					limen::graph::ownModel( *root ).streams.bvhs[meshKey].buffer.length = 0; // not read again: built from its mesh
				}
				ctx->bvhRawBuffer.clear();
				ctx->bvhRawBuffer.shrink_to_fit();
			}
			if ( streamOf( instance->model->streams.bvhs, meshKey ).buffer.length == 0 ) {
				rebuildBvh = true;
			}
			bool bvhValid = !bvh.indices.empty();

			auto& indirectAttr = mesh.indirect.attributes.front();
			pod::DrawCommand* drawCommands = (pod::DrawCommand*) mesh.buffers[indirectAttr.buffer].data();

			size_t cmdsUpdated = 0;
			for ( auto& [drawID, cmd] : ctx->updatedCommands ) {
				primitives[drawID].drawCommand = cmd;
				drawCommands[drawID] = cmd;
			}
			if ( bvhValid && !rebuildBvh ) limen::bvh::flagAsActive( bvh, ctx->updatedCommands );

			mesh.updateDescriptor();
		#if !LIMEN_ENV_DREAMCAST
			if ( root ) limen::gi::meshChanged( *root, ctx->meshID );
		#endif
			if ( rebuildBvh ) {
				limen::bvh::build( bvh, mesh );
			}

			if ( root ) for ( auto nodeID : ctx->deps ) {
				limen::graph::reload( *root, instance->model->nodes[nodeID] );
			}

			if ( limen::renderer::caps().retained ) {
				// to-do: only rebuild rendermodes that are bound to this graphic?
				limen::renderer::states::rebuild = true;
				holder->getComponent<limen::graph::Drawn>().stale = true;
			}
			arrived();
		};

		auto finalizeFullLoad = [ctx, instance = &instance, &resources, lives, registry, arrived, drawer]() {
			if ( lives.expired() || registry.expired() ) return arrived(); // it or its resources are gone: the data read is no one's
			auto* root = drawer();
			auto& meshKey = instance->model->meshes[ctx->meshID];
			auto& mesh = resources.meshes.map[meshKey];
			auto& bvh = resources.bvhs[meshKey];

			for ( auto& [b, buf] : ctx->completedBuffers ) {
				std::swap(mesh.buffers[b], buf);
			}
			mesh.updateDescriptor();

			if ( !ctx->bvhRawBuffer.empty() ) {
				limen::bvh::deserialize( bvh, ctx->bvhRawBuffer );
				ctx->bvhRawBuffer.clear();
				ctx->bvhRawBuffer.shrink_to_fit();
			}

			if ( root ) {
			#if !LIMEN_ENV_DREAMCAST
				limen::gi::meshChanged( *root, ctx->meshID );
			#endif
				graphdetail::meshArrived( *root, ctx->meshID );
				for ( auto nodeID : ctx->deps ) {
					limen::graph::reload( *root, instance->model->nodes[nodeID] );
				}
			}
			arrived();
		};

		auto callbackStream = [ctx, finalizeStream]() mutable {
			if ( ctx->pendingReads.fetch_sub(1) != 1 ) return;
			limen::thread::queue( limen::thread::mainThreadName, finalizeStream );
		};

		auto callbackLoad = [ctx, finalizeFullLoad]() mutable {
			if ( ctx->pendingReads.fetch_sub(1) != 1 ) return;
			limen::thread::queue( limen::thread::mainThreadName, finalizeFullLoad );
		};

		if ( work.needsSparseUpdate ) {
			begin();
			limen::stl::vector<ActiveDraw> activeDraws;
			activeDraws.reserve(work.queuedLODs.size());

			ctx->meshID = meshID;
			ctx->deps = std::move(work.dependentNodes);

			auto& attribute = mesh.indirect.attributes.front();
			pod::DrawCommand* drawCommands = (pod::DrawCommand*) mesh.buffers[attribute.buffer].data();

			limen::stl::unordered_map<size_t, size_t> uniqueVertexBuffers;
			for ( auto& attr : mesh.vertex.attributes ) {
				uniqueVertexBuffers[attr.buffer] = attr.stride > 0 ? attr.stride : attr.descriptor.size;
			}

			limen::stl::unordered_map<size_t, size_t> uniqueIndexBuffers;
			for ( auto& attr : mesh.index.attributes ) {
				uniqueIndexBuffers[attr.buffer] = attr.stride > 0 ? attr.stride : attr.descriptor.size;
			}

			for ( size_t drawID = 0; drawID < work.queuedLODs.size(); ++drawID ) {
				auto lodLevel = work.queuedLODs[drawID];
				if ( lodLevel >= 0 ) {
					auto& lod = primitives[drawID].lod.levels[lodLevel];
					bool canReuse = false;
					pod::DrawCommand oldCmd = {};

					if ( drawID < mesh.indirect.count ) {
						oldCmd = drawCommands[drawID];
						if ( oldCmd.vertices == lod.vertices && oldCmd.indices == lod.indices && oldCmd.vertices > 0 ) {
							bool buffersValid = true;

							for ( auto& [bufID, stride] : uniqueVertexBuffers ) {
								size_t oldOffset = oldCmd.vertexID * stride;
								size_t byteCount = lod.vertices * stride;
								if ( bufID >= mesh.buffers.size() || mesh.buffers[bufID].size() < oldOffset + byteCount ) {
									buffersValid = false;
									break;
								}
							}

							if ( buffersValid ) {
								for ( auto& [bufID, stride] : uniqueIndexBuffers ) {
									size_t oldOffset = oldCmd.indexID * stride;
									size_t byteCount = lod.indices * stride;
									if ( bufID >= mesh.buffers.size() || mesh.buffers[bufID].size() < oldOffset + byteCount ) {
										buffersValid = false;
										break;
									}
								}
							}

							canReuse = buffersValid;
						}
					}
					activeDraws.emplace_back(ActiveDraw{drawID, lodLevel, primitives[drawID].lod.levels[lodLevel].vertexID, canReuse, oldCmd});
				} else {
					pod::DrawCommand cmd = {};
					if ( drawID < mesh.indirect.count ) cmd = drawCommands[drawID];
					cmd.vertices = 0; cmd.indices = 0; cmd.vertexID = 0; cmd.indexID = 0;
					ctx->updatedCommands.emplace_back(std::make_pair(drawID, cmd));
				}
			}

			std::sort(activeDraws.begin(), activeDraws.end(), [](const ActiveDraw& a, const ActiveDraw& b) {
				return a.fileVertexID < b.fileVertexID;
			});

			for ( auto& active : activeDraws ) {
				auto& lod = primitives[active.drawID].lod.levels[active.lodLevel];
				if ( lod.indices > 0 ) {
					for ( auto& [bufID, stride] : uniqueIndexBuffers ) {
						ctx->bufferSizes[bufID] += lod.indices * stride;
					}
				}
				if ( lod.vertices > 0 ) {
					for ( auto& [bufID, stride] : uniqueVertexBuffers ) {
						ctx->bufferSizes[bufID] += lod.vertices * stride;
					}
				}
			}

			for ( auto& [bufID, size] : ctx->bufferSizes ) {
				if ( size > 0 ) {
					ctx->completedBuffers[bufID].resize(size);
				}
			}

			int totalReads = work.needsBvhLoad ? 1 : 0;
			for ( auto& active : activeDraws ) {
				if ( !active.canReuse ) {
					auto& lod = primitives[active.drawID].lod.levels[active.lodLevel];
					if ( lod.indices > 0 ) totalReads += uniqueIndexBuffers.size();
					if ( lod.vertices > 0 ) totalReads += uniqueVertexBuffers.size();
				}
			}

			ctx->pendingReads.store(totalReads);

			limen::stl::unordered_map<size_t, size_t> bufferWriteOffsets;
			if ( work.needsBvhLoad && totalReads > 0 ) {
				ctx->bvhRawBuffer.resize( bvhStream.buffer.length );
				limen::asset::read( readQueue, bvhStream.buffer.filename, bvhStream.buffer.offset, bvhStream.buffer.length, ctx->bvhRawBuffer.data(), callbackStream );
			}

			for ( auto& active : activeDraws ) {
				auto& lod = primitives[active.drawID].lod.levels[active.lodLevel];

				pod::DrawCommand cmd = {};
				if ( active.drawID < mesh.indirect.count ) {
					cmd = drawCommands[active.drawID];
				}
				cmd.vertices = lod.vertices;
				cmd.indices = lod.indices;
				cmd.vertexID = ctx->vertexCount;
				cmd.indexID = ctx->indexCount;
				ctx->updatedCommands.emplace_back(std::make_pair(active.drawID, cmd));

				if ( active.canReuse ) {
					for ( auto& [bufID, stride] : uniqueVertexBuffers ) {
						size_t oldOffset = active.oldCmd.vertexID * stride;
						size_t newOffset = bufferWriteOffsets[bufID];
						size_t byteCount = lod.vertices * stride;
						if ( byteCount > 0 ) {
							limen::stl::memcpy(ctx->completedBuffers[bufID].data() + newOffset, mesh.buffers[bufID].data() + oldOffset, byteCount);
							bufferWriteOffsets[bufID] += byteCount;
						}
					}
					for ( auto& [bufID, stride] : uniqueIndexBuffers ) {
						size_t oldOffset = active.oldCmd.indexID * stride;
						size_t newOffset = bufferWriteOffsets[bufID];
						size_t byteCount = lod.indices * stride;
						if ( byteCount > 0 ) {
							limen::stl::memcpy(ctx->completedBuffers[bufID].data() + newOffset, mesh.buffers[bufID].data() + oldOffset, byteCount);
							bufferWriteOffsets[bufID] += byteCount;
						}
					}
				} else {
					auto dispatchRead = [&](const auto& uniqueBuffers, uint32_t count, uint32_t id) {
						if ( count == 0 ) return;

						for ( auto& [bufID, stride] : uniqueBuffers ) {
							size_t readBytes = count * stride;
							size_t writeOffset = bufferWriteOffsets[bufID];

							uint8_t* destPtr = ctx->completedBuffers[bufID].data() + writeOffset;
							auto& region = meshStream.buffers[bufID];

							limen::asset::read( readQueue, region.filename, region.offset + (id * stride), readBytes, destPtr, callbackStream );
							bufferWriteOffsets[bufID] += readBytes;
						}
					};

					dispatchRead(uniqueIndexBuffers, lod.indices, lod.indexID);
					dispatchRead(uniqueVertexBuffers, lod.vertices, lod.vertexID);
				}

				ctx->vertexCount += lod.vertices;
				ctx->indexCount  += lod.indices;
			}

			if ( totalReads == 0 ) {
				limen::thread::queue( limen::thread::mainThreadName, finalizeStream );
			}
		} else if ( work.needsFullLoad || work.needsBvhLoad ) {
			begin();
			ctx->meshID = meshID;
			ctx->deps = std::move(work.dependentNodes);

			limen::stl::vector<size_t> buffersToLoad;
			if ( work.needsFullLoad ) {
				limen::stl::unordered_set<size_t> processedBuffers;
				auto collectAttributes = [&](const auto& attributes) {
					for ( auto& attr : attributes ) {
						if ( processedBuffers.count(attr.buffer) ) continue;
						if ( mesh.buffers[attr.buffer].empty() && !meshStream.buffers.empty() ) {
							buffersToLoad.emplace_back(attr.buffer);
							processedBuffers.insert(attr.buffer);
						}
					}
				};
				collectAttributes(mesh.index.attributes);
				collectAttributes(mesh.vertex.attributes);
			}

			int totalReads = buffersToLoad.size() + (work.needsBvhLoad ? 1 : 0);
			ctx->pendingReads.store(totalReads);

			if ( totalReads > 0 ) {
				for ( size_t bufID : buffersToLoad ) {
					ctx->completedBuffers[bufID].resize(meshStream.buffers[bufID].length);
				}
				if ( work.needsBvhLoad ) {
					ctx->bvhRawBuffer.resize(bvhStream.buffer.length);
				}

				for ( size_t bufID : buffersToLoad ) {
					auto& region = meshStream.buffers[bufID];
					limen::asset::read( readQueue, region.filename, region.offset, region.length, ctx->completedBuffers[bufID].data(), callbackLoad );
				}

				if ( work.needsBvhLoad ) {
					limen::asset::read( readQueue, bvhStream.buffer.filename, bvhStream.buffer.offset, bvhStream.buffer.length, ctx->bvhRawBuffer.data(), callbackLoad );
				}

			} else {
				limen::thread::queue( limen::thread::mainThreadName, finalizeFullLoad );
			}
		} else if ( work.needsFallbackBinding ) {
			// in memory: drawn and given its body now, on the main thread
			for ( auto nodeID : work.dependentNodes ) limen::graph::reload( root, model.nodes[nodeID] );
		}
	}

	limen::asset::processIO( readQueue, true, false ); // async, wait
}
