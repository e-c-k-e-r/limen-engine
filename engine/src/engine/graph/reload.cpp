#include <uf/engine/graph/graph.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/gi/static.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/math/hash.h>
#include <uf/utils/debug/profile.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/string/base64.h>
#include <uf/utils/memory/map.h>
#include <uf/utils/memory/unordered_set.h>
#include <uf/utils/memory/memcpy.h>
#include <uf/ext/xatlas/xatlas.h>
#include <uf/utils/math/physics/broadphase/bvh.h>

#include <uf/engine/ext.h>

#if UF_ENV_DREAMCAST
	#define UF_DEBUG_TIMER_MULTITRACE_START(...) UF_TIMER_MULTITRACE_START(__VA_ARGS__)
	#define UF_DEBUG_TIMER_MULTITRACE(...) UF_TIMER_MULTITRACE(__VA_ARGS__)
	#define UF_DEBUG_TIMER_MULTITRACE_END(...) UF_TIMER_MULTITRACE_END(__VA_ARGS__)
#else
	#define UF_DEBUG_TIMER_MULTITRACE_START(...)
	#define UF_DEBUG_TIMER_MULTITRACE(...)
	#define UF_DEBUG_TIMER_MULTITRACE_END(...)
#endif


// to-do: fix LOD1+ breaking

#include <uf/engine/graph/residency.h>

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

// (what every scene's graphs asked, and the start-up tests' before there is a scene: a restart lets all of it arrive)
size_t uf::graph::reading() {
	size_t outstanding = 0;
	for ( auto* scene : uf::scene::scenes ) if ( scene && scene->hasComponent<uf::graph::Residency>() ) outstanding += scene->getComponent<uf::graph::Residency>().outstanding;
	if ( uf::Entity::null.hasComponent<uf::graph::Residency>() ) outstanding += uf::Entity::null.getComponent<uf::graph::Residency>().outstanding;
	return outstanding;
}
void graphdetail::drawNode( uf::Object& root, const pod::Node& node, uf::Object& entity ) {
	if ( !uf::graph::drawDefaultsOf( root ).render ) return;
	const auto& model = uf::graph::modelOf( root );
	auto& drawable = entity.getComponent<pod::Drawable>();
	// drawn already: its buffers again (bound again, its addresses again)
	if ( drawable.drawn ) uf::renderer::updateMesh( drawable.mesh, uf::graph::ofHolder<uf::graph::Resources>( root ).meshes.map[model.meshes[node.mesh]] );
	else graphdetail::drawMesh( root, entity );
	uf::graph::touch( uf::graph::ofHolder<uf::graph::Drawn>( root ), model.primitives[node.mesh] );
}
void uf::graph::reload( uf::Object& root, const pod::Node& node ) {
	const auto& model = uf::graph::modelOf( root );
	auto* drawn = uf::graph::entityOf( root, (int32_t) ( &node - model.nodes.data() ) );
	// one not set up yet: its body now, its draws as it is set up (uf::GraphNodeBehavior)
	const bool early = drawn && !drawn->isValid();
	if ( !early && !uf::graph::objectOf( drawn ) ) return;
	auto& resources = uf::graph::ofHolder<uf::graph::Resources>( root );
	auto& entity = *drawn;

	auto meshName = model.meshes[node.mesh];
	// (a mesh given up since it was asked for has no data)
	if ( uf::graph::ofHolder<uf::graph::Residency>( root ).meshes.count( meshName ) > 0 ) return;
	auto& mesh = resources.meshes.map[meshName];

	if ( !early ) graphdetail::drawNode( root, node, entity );
	else if ( entity.hasComponent<uf::graph::Part>() ) entity.getComponent<uf::graph::Part>().meshIn = true;

	// its body, of its mesh or of its collision model, as its entity says (uf::ObjectBehavior; a shape's is made by the entity)
	if ( const auto& physics = uf::ObjectBehavior::physicsOf( entity ); physics.ofItsMesh() ) {
		const auto collider = uf::graph::colliderOf( model, meshName );
		auto& bvh = resources.bvhs[collider.empty() ? meshName : collider];
		const uf::Mesh& shape = collider.empty() ? mesh : resources.meshes.map[collider];
		auto created = entity.hasComponent<pod::PhysicsBody>();
		auto& body = entity.getComponent<pod::PhysicsBody>();
		if ( !created ) uf::physics::create( entity, physics.mass, uf::vector::isValid( physics.center ) ? physics.center : pod::Vector3f{} );
		bool initialized = false;
		// to-do: find a better initialization marker
		switch ( body.collider.type ) {
			case pod::ShapeType::MESH:
			case pod::ShapeType::CONVEX_HULL:
				initialized = true;
			break;
		}
		if ( !initialized ) {
			uf::physics::initialize( body, shape, bvh, physics.type != uf::ObjectBehavior::MESH );
			uf::ObjectBehavior::configure( body, physics );
		} else {
			uf::physics::update( body );
		}
	}
}
void uf::graph::reload( uf::Object& root ) {
	auto& scene = uf::scene::getCurrentScene();
	auto& resources = uf::graph::ofHolder<uf::graph::Resources>( root );
	auto& residency = uf::graph::ofHolder<uf::graph::Residency>( root );
	// (what its reads find as they arrive, frames later: its instance and its streams, the same objects whether it is staged or entered, while it lives;
	// its root is what its entities name then, graphdetail::rootOf; its registry, while it lives)
	auto& instance = root.getComponent<uf::graph::Instance>();
	auto& streams = root.getComponent<uf::graph::Streaming>();
	const std::weak_ptr<bool> lives = instance.lifetime;
	const std::weak_ptr<std::mutex> registry = resources.mutex;

	uf::stl::unordered_map<uf::stl::string, TextureDescriptor> textureDescriptors;
	uf::stl::unordered_map<uf::stl::string, uf::stl::vector<int32_t>> textureDeps;

	// what a reload asked to be read (mesh draws, buffers, textures) is outstanding until it arrives, nothing of this instance is asked again meanwhile
	// a count, since both kinds of work are in it; a texture only reload used to set a flag that a mesh's came back to clear. The instance's own: one
	// reloaded once (not the world's, which is reloaded as it streams) was never made when another's reads held them all back
	auto& outstanding = streams.outstanding;
	if ( outstanding > 0 ) {
		if ( uf::time::current - streams.outstandingSince < 15.0 ) return;
		UF_MSG_WARNING( "Graph: what a reload of {} asked to be read has not arrived in 15 s: it is asked for again", instance.model->uri );
		residency.outstanding -= std::min( residency.outstanding, outstanding );
		outstanding = 0;
	}
	auto begin = [&]() { if ( outstanding++ == 0 ) streams.outstandingSince = uf::time::current; ++residency.outstanding; };
	auto arrived = [&streams, &residency, lives, registry]() {
		if ( !lives.expired() && streams.outstanding > 0 ) --streams.outstanding;
		if ( !registry.expired() && residency.outstanding > 0 ) --residency.outstanding;
	};

	struct PendingMeshWork {
		bool needsFullLoad = false;
		bool needsSparseUpdate = false;
		bool needsFallbackBinding = false;
		bool needsBvhLoad = false;
		uf::stl::vector<int8_t> queuedLODs;
		uf::stl::vector<int32_t> dependentNodes;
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
		uf::stl::vector<int32_t> deps;
		uf::stl::atomic<int> pendingReads{0};
		uf::stl::vector<uint8_t> bvhRawBuffer;
		uf::stl::unordered_map<size_t, uf::stl::vector<uint8_t>> completedBuffers;

		uint32_t vertexCount = 0;
		uint32_t indexCount = 0;
		uf::stl::vector<std::pair<size_t, pod::DrawCommand>> updatedCommands;
		uf::stl::unordered_map<size_t, size_t> bufferSizes;
	};

	uf::stl::unordered_map<int32_t, PendingMeshWork> pendingMeshes;
	uf::asset::Read::container_t readQueue;

	auto oldHash = streams.hash;
	auto newHash = oldHash;

	const auto slots = uf::graph::textureSlots( resources );
	int drawLevel = 0;
	auto registerTexture = [&](int32_t texturePlace, bool isSRGB, bool visible, int32_t nodeIndex, bool cube = false) {
		const auto imageKey = uf::graph::imageOf( resources, slots, texturePlace, cube );
		if ( imageKey.empty() ) return;
		auto found = resources.images.map.find( imageKey );
		if ( found == resources.images.map.end() ) return;
		auto& desc = textureDescriptors[imageKey];
		desc.srgb = isSRGB;
		desc.references += visible ? 1 : 0;
		if ( visible ) desc.level = (uint8_t) std::min<int>( desc.level, drawLevel );
		desc.layers = found->second.kind == uf::renderer::TextureKind::CUBE ? 6 : 1;
		desc.cube = desc.cube || cube;
		textureDeps[imageKey].emplace_back(nodeIndex);
	};
	auto registerDraw = [&](const pod::Primitive& primitive, bool visible, int32_t nodeIndex) {
		registerTexture(primitive.instance.lightmapID, false, visible, nodeIndex);
		registerTexture(primitive.instance.cubemapID, false, visible, nodeIndex, true);
		const auto place = primitive.instance.materialID;
		if ( place < 0 || place >= (int32_t) resources.materials.keys.size() ) return;
		auto material = resources.materials.map.find( resources.materials.keys[place] );
		if ( material == resources.materials.map.end() ) return;
		for ( const auto& field : uf::graph::materialTextures() ) registerTexture( material->second.*field.index, field.index == &pod::Material::indexAlbedo, visible, nodeIndex );
		registerTexture(material->second.indexCubemap, true, visible, nodeIndex, true);
	};

	const auto& model = *instance.model;
	for ( size_t place = 0; place < model.nodes.size(); ++place ) {
		const auto& node = model.nodes[place];
		const int32_t index = (int32_t) place;
		if ( !(0 <= node.mesh && node.mesh < model.meshes.size()) ) continue;
		auto* spawned = instance.entityOf( index );
		if ( !spawned ) continue;

		auto& entity = *spawned;

		auto meshName = model.meshes[node.mesh];
		auto& mesh = resources.meshes.map[meshName];
		const auto& meshStream = streamOf( model.streams.meshes, meshName );
		auto& primitives = resources.primitives.map[model.primitives[node.mesh]];

		const bool streamed = index == model.world && !meshStream.buffers.empty() && !primitives.empty() && streams.draws.size() == primitives.size();

		bool needsGraphicBinding = !entity.hasComponent<pod::Drawable>() || !entity.getComponent<pod::Drawable>().drawn;
		auto& work = pendingMeshes[node.mesh];
		work.dependentNodes.emplace_back( index );
		if ( work.queuedLODs.empty() && primitives.size() > 0 ) {
			work.queuedLODs.resize( primitives.size(), -1 );
		}

		// (by the registry's key, not into its map: a key put in through the map is not its, and a release that gives the mesh back does not find the BVH
		// to give back with it: the next mesh of that name would collide as that BVH's triangles)
		auto& bvh = resources.bvhs[meshName];
		const auto& bvhStream = streamOf( model.streams.bvhs, meshName );
		if ( bvh.indices.empty() && bvhStream.buffer.length > 0 ) {
			work.needsBvhLoad = true;
		}

		if ( streamed && mesh.indirect.count && mesh.indirect.count <= primitives.size() ) {
			work.queuedLODs = streams.draws;

			auto drawCommandHash = uf::algo::fnv1a(work.queuedLODs);
			streams.lastUpdate = uf::time::current;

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

			// a given up mesh has no graphic until asked for (see uf/engine/graph/residency.h)
			auto& meshes = residency.meshes;
			auto given = meshes.find( meshName );
			if ( !buffersEmpty && given != meshes.end() ) { meshes.erase( given ); given = meshes.end(); }
			if ( buffersEmpty && given != meshes.end() && given->second == uf::graph::MESH_EVICTED ) {}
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
		if ( instance.entityOf( (int32_t) place ) || node.mesh < 0 || node.mesh >= (int32_t) model.primitives.size() ) continue;
		auto found = resources.primitives.map.find( model.primitives[node.mesh] );
		if ( found == resources.primitives.map.end() ) continue;
		for ( auto& primitive : found->second ) registerDraw( primitive, false, (int32_t) place );
	}

	streams.hash = newHash;
	uf::graph::touch( root );

	struct LoadTextureContext {
		uf::stl::string key;
		uf::stl::string formatHint;
		uf::stl::vector<int32_t> deps;
		pod::Image image;
		uf::renderer::TextureDesc desc;
		int detail = 0;
	};


	const int32_t loadBudget = streams.texturesPerReload;
	int32_t startedLoads = 0, detailsMade = 0;
	for ( auto& [ key, descriptor ] : textureDescriptors ) {
		auto& entry = resources.images[key];
		auto& image = entry.data;
		bool visible = descriptor.references > 0;
		auto ctx = std::make_shared<LoadTextureContext>();
		int target = 0;
	#if !UF_ENV_DREAMCAST
		if ( streams.detail && !descriptor.cube && descriptor.layers <= 1 && descriptor.level != 255 ) target = std::min<int>( descriptor.level, 2 );
	#endif

		if ( visible && !entry.texture ) {
			if ( !image.getPixels().empty() ) continue;
			if ( loadBudget > 0 && startedLoads++ >= loadBudget ) continue; // the next reload asks for the rest

			const auto& imgStream = streamOf( model.streams.images, key );
			size_t readLen = imgStream.buffer.length > 0 ? imgStream.buffer.length : uf::io::size(imgStream.buffer.filename);
			if ( readLen <= 0 ) continue;

			ctx->desc = entry.desc; // (decided at process: a cube's srgb as process has it, where this pass had it linear)
			ctx->desc.kind = entry.kind;
			ctx->key = key;
			ctx->detail = target;
			ctx->formatHint = uf::io::extension(image.getFilename());
			ctx->deps = std::move( textureDeps[key] );
			if ( imgStream.buffer.filename.find(".dtex") != uf::stl::string::npos ) ctx->formatHint = "dtex";

			begin();
			uf::asset::read( readQueue, imgStream.buffer.filename, imgStream.buffer.offset, readLen, [ctx, &resources, registry, arrived](uf::stl::vector<uint8_t>&& buffer) mutable {
				auto key = ctx->key;

				uf::image::open( ctx->image, buffer, ctx->formatHint, false );

				uf::thread::queue( uf::thread::mainThreadName, [ctx, &resources, registry, arrived]() mutable {
					arrived();
					if ( registry.expired() ) return; // (its registry went with its scene)
					auto key = ctx->key;
					resources.images[key].data = std::move(ctx->image);

					auto& entry = resources.images[key];
					const int level = detailFor( entry.data, ctx->detail );
					const auto give = [&]( const uf::Image& made ) { if ( entry.texture ) uf::renderer::updateTexture( entry.texture, made ); else entry.texture = uf::renderer::createTexture( made, ctx->desc ); };
					uf::Image scratch;
					give( drawnImage( entry.data, ctx->desc, level, scratch ) );
					entry.detail = (uint8_t) level;
					// (what draws with it: Vulkan's table is the view's, made of the scene's images each frame; GL's drawables are bound to the scene's images again when they change)

				#if UF_ENV_DREAMCAST
					resources.images[key].data.clear();
				#endif
				});
			});
		} else if ( visible && entry.texture && target != entry.detail && !image.getPixels().empty() && detailsMade < streams.detailPerReload ) {
			const int level = detailFor( image, target );
			if ( level == entry.detail ) continue;
			++detailsMade;
			uf::Image scratch;
			uf::renderer::updateTexture( entry.texture, drawnImage( image, entry.desc, level, scratch ) ); // (made again as it was described)
			entry.detail = (uint8_t) level;
		} else if ( !visible && entry.texture && !descriptor.cube && descriptor.layers <= 1 ) {
			// plain 2D only (as it was when an evicted cube map took the 2D empty texture's place and shifted every slot after it: a cube keeps its kind now)
			image.clear();
			uf::renderer::destroyTexture( entry.texture );
			entry.texture = 0;
		}
	}

	for ( auto& [ meshID, work ] : pendingMeshes ) {
		auto& key = model.meshes[meshID];
		auto& mesh = resources.meshes.map[key];
		const auto& meshStream = streamOf( model.streams.meshes, key );
		const auto& bvhStream = streamOf( model.streams.bvhs, key );
		auto& primitives = resources.primitives.map[model.primitives[meshID]];

		auto ctx = std::make_shared<LoadMeshContext>();

		// lambda hell, would be nice to instead allow for a void* userdata argument, but for now this isn't every frame so the penalty is negligible
		auto finalizeStream = [ctx, instance = &instance, &resources, holder = &uf::graph::holderOf( root ), lives, registry, arrived]() {
			if ( lives.expired() || registry.expired() ) return arrived(); // (it went, or its registry did: what was read is no one's)
			auto* root = graphdetail::rootOf( *instance ); // (none: none of its entities is left to draw it)
			const auto meshKey = instance->model->meshes[ctx->meshID]; // (a copy: its model is made its own below, a shared one copied)
			auto& mesh = resources.meshes.map[meshKey];
			auto& primitives = resources.primitives.map[instance->model->primitives[ctx->meshID]];
			auto& bvh = resources.bvhs[meshKey];

			for ( auto& [b, buf] : ctx->completedBuffers ) {
				std::swap(mesh.buffers[b], buf);
			}

			mesh.vertex.count = ctx->vertexCount;
			mesh.index.count = ctx->indexCount;

			bool rebuildBvh = false;
			if ( !ctx->bvhRawBuffer.empty() ) {
				if ( !uf::bvh::deserialize( bvh, ctx->bvhRawBuffer ) && root ) {
					uf::graph::ownModel( *root ).streams.bvhs[meshKey].buffer.length = 0; // (not read again: made of its mesh)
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
			if ( bvhValid && !rebuildBvh ) uf::bvh::flagAsActive( bvh, ctx->updatedCommands );

			mesh.updateDescriptor();
		#if !UF_ENV_DREAMCAST
			if ( root ) uf::gi::meshChanged( *root, ctx->meshID );
		#endif
			if ( rebuildBvh ) {
				uf::bvh::build( bvh, mesh );
			}

			if ( root ) for ( auto nodeID : ctx->deps ) {
				uf::graph::reload( *root, instance->model->nodes[nodeID] );
			}

			if ( uf::renderer::caps().retained ) {
				// to-do: only rebuild rendermodes that are bound to this graphic?
				uf::renderer::states::rebuild = true;
				holder->getComponent<uf::graph::Drawn>().stale = true;
			}
			arrived();
		};

		auto finalizeFullLoad = [ctx, instance = &instance, &resources, lives, registry, arrived]() {
			if ( lives.expired() || registry.expired() ) return arrived(); // (it went, or its registry did: what was read is no one's)
			auto* root = graphdetail::rootOf( *instance ); // (none: none of its entities is left to draw it)
			auto& meshKey = instance->model->meshes[ctx->meshID];
			auto& mesh = resources.meshes.map[meshKey];
			auto& bvh = resources.bvhs[meshKey];

			for ( auto& [b, buf] : ctx->completedBuffers ) {
				std::swap(mesh.buffers[b], buf);
			}
			mesh.updateDescriptor();

			if ( !ctx->bvhRawBuffer.empty() ) {
				uf::bvh::deserialize( bvh, ctx->bvhRawBuffer );
				ctx->bvhRawBuffer.clear();
				ctx->bvhRawBuffer.shrink_to_fit();
			}

			if ( root ) {
			#if !UF_ENV_DREAMCAST
				uf::gi::meshChanged( *root, ctx->meshID );
			#endif
				graphdetail::meshArrived( *root, ctx->meshID );
				for ( auto nodeID : ctx->deps ) {
					uf::graph::reload( *root, instance->model->nodes[nodeID] );
				}
			}
			arrived();
		};

		auto callbackStream = [ctx, finalizeStream]() mutable {
			if ( ctx->pendingReads.fetch_sub(1) != 1 ) return;
			uf::thread::queue( uf::thread::mainThreadName, finalizeStream );
		};

		auto callbackLoad = [ctx, finalizeFullLoad]() mutable {
			if ( ctx->pendingReads.fetch_sub(1) != 1 ) return;
			uf::thread::queue( uf::thread::mainThreadName, finalizeFullLoad );
		};

		if ( work.needsSparseUpdate ) {
			begin();
			uf::stl::vector<ActiveDraw> activeDraws;
			activeDraws.reserve(work.queuedLODs.size());

			ctx->meshID = meshID;
			ctx->deps = std::move(work.dependentNodes);

			auto& attribute = mesh.indirect.attributes.front();
			pod::DrawCommand* drawCommands = (pod::DrawCommand*) mesh.buffers[attribute.buffer].data();

			uf::stl::unordered_map<size_t, size_t> uniqueVertexBuffers;
			for ( auto& attr : mesh.vertex.attributes ) {
				uniqueVertexBuffers[attr.buffer] = attr.stride > 0 ? attr.stride : attr.descriptor.size;
			}

			uf::stl::unordered_map<size_t, size_t> uniqueIndexBuffers;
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

			uf::stl::unordered_map<size_t, size_t> bufferWriteOffsets;
			if ( work.needsBvhLoad && totalReads > 0 ) {
				ctx->bvhRawBuffer.resize( bvhStream.buffer.length );
				uf::asset::read( readQueue, bvhStream.buffer.filename, bvhStream.buffer.offset, bvhStream.buffer.length, ctx->bvhRawBuffer.data(), callbackStream );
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
							uf::stl::memcpy(ctx->completedBuffers[bufID].data() + newOffset, mesh.buffers[bufID].data() + oldOffset, byteCount);
							bufferWriteOffsets[bufID] += byteCount;
						}
					}
					for ( auto& [bufID, stride] : uniqueIndexBuffers ) {
						size_t oldOffset = active.oldCmd.indexID * stride;
						size_t newOffset = bufferWriteOffsets[bufID];
						size_t byteCount = lod.indices * stride;
						if ( byteCount > 0 ) {
							uf::stl::memcpy(ctx->completedBuffers[bufID].data() + newOffset, mesh.buffers[bufID].data() + oldOffset, byteCount);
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

							uf::asset::read( readQueue, region.filename, region.offset + (id * stride), readBytes, destPtr, callbackStream );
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
				uf::thread::queue( uf::thread::mainThreadName, finalizeStream );
			}
		} else if ( work.needsFullLoad || work.needsBvhLoad ) {
			begin();
			ctx->meshID = meshID;
			ctx->deps = std::move(work.dependentNodes);

			uf::stl::vector<size_t> buffersToLoad;
			if ( work.needsFullLoad ) {
				uf::stl::unordered_set<size_t> processedBuffers;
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
					uf::asset::read( readQueue, region.filename, region.offset, region.length, ctx->completedBuffers[bufID].data(), callbackLoad );
				}

				if ( work.needsBvhLoad ) {
					uf::asset::read( readQueue, bvhStream.buffer.filename, bvhStream.buffer.offset, bvhStream.buffer.length, ctx->bvhRawBuffer.data(), callbackLoad );
				}

			} else {
				uf::thread::queue( uf::thread::mainThreadName, finalizeFullLoad );
			}
		} else if ( work.needsFallbackBinding ) {
			uf::thread::queue( uf::thread::mainThreadName, [instance = &instance, lives, registry, deps = std::move(work.dependentNodes)]() {
				if ( lives.expired() || registry.expired() ) return; // (it went before this came round)
				auto* root = graphdetail::rootOf( *instance ); // (staged or entered: what its entities name now)
				if ( root ) for ( auto nodeID : deps ) uf::graph::reload( *root, instance->model->nodes[nodeID] );
			});
		}
	}

	uf::asset::processIO( readQueue, true, false ); // async, wait
}

void uf::graph::reload() {
	uf::graph::ofCurrentScene<uf::graph::Drawn>().stale = true;
}
