#include <uf/engine/description/description.h>
#include <uf/engine/graph/graph.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/string/base64.h>

#include "graph_internal.h"
#include <uf/engine/object/behavior.h>

#if UF_USE_MESHOPT
	#include <uf/ext/meshopt/meshopt.h>
#endif
#if UF_USE_XATLAS
	#include <uf/ext/xatlas/xatlas.h>
#endif

namespace {
	uf::stl::string keyID( size_t id ) {
		return FMT_FORMAT("{}", id);
	}
}

namespace {
	size_t process( uf::Object& object, pod::Graph& graph, pod::Node& parent ) {
		auto& storage = uf::graph::getStorage( graph );

		size_t nodeID = graph.nodes.size();
		size_t meshID = graph.meshes.size();
		size_t objectID = storage.entities.claim();

		uf::stl::string keyName = FMT_FORMAT("{}[{}]", graph.name, objectID);

		auto& node = graph.nodes.emplace_back();
		node.name = object.getName();
		node.index = nodeID;
		node.parent = parent.index;
		node.entity = &object;
		node.transform.reference = &object.getComponent<pod::Transform<>>();
		node.mesh = -1;
		node.skin = -1;
		node.object = objectID;

		storage.entities.place( objectID, ::keyID(objectID) ) = &object;

		pod::Instance::Object instanceObject;
		instanceObject.model = uf::transform::model( object.getComponent<pod::Transform<>>() );
		instanceObject.previous = instanceObject.model;
		storage.objects.place( objectID, ::keyID(objectID) ) = instanceObject;

		// an entity's mesh, and its image if it has one (a region chunk's) as the albedo of a material of its own
		if ( object.hasComponent<uf::Mesh>() ) {
			size_t materialID = graph.materials.size();
			if ( object.hasComponent<uf::Image>() ) {
				size_t textureID = graph.textures.size();
				size_t texture2DID = graph.images.size();

				uf::stl::string subName = FMT_FORMAT("{}[0]", keyName);
				auto& material = storage.materials[graph.materials.emplace_back(subName)];
				auto& texture = storage.textures[graph.textures.emplace_back(subName)];
				graphdetail::putImage( storage, graph.images.emplace_back(subName), uf::renderer::TextureKind::FLAT ).data = object.getComponent<uf::Image>();

				material.indexAlbedo = textureID;
				material.colorBase = {1, 1, 1, 1};
				texture.index = texture2DID;
			}

			{
				node.mesh = meshID;
				auto& primitives = storage.primitives[graph.primitives.emplace_back(keyName)];
				auto& mesh = (storage.meshes[graph.meshes.emplace_back(keyName)] = object.getComponent<uf::Mesh>());
				graphdetail::widenIndices( mesh );
				if ( mesh.indirect.count == 0 ) mesh.generateIndirect();

				pod::Vector3f boundsMin = {  std::numeric_limits<float>::max(),  std::numeric_limits<float>::max(),  std::numeric_limits<float>::max() };
				pod::Vector3f boundsMax = { -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max() };

				for ( auto& attribute : mesh.vertex.attributes ) {
					if ( attribute.descriptor.name != "position" ) continue;
					if ( mesh.vertex.count > 0 && attribute.pointer ) {
						for ( size_t i = 0; i < mesh.vertex.count; ++i ) {
							auto& position = *(const pod::Vector3f*) ( attribute.pointer + attribute.stride * (mesh.vertex.first + i));
							boundsMin = uf::vector::min( boundsMin, position );
							boundsMax = uf::vector::max( boundsMax, position );
						}
					}
				}

				size_t drawCommandCount = mesh.indirect.count > 0 ? mesh.indirect.count : 1;
				pod::DrawCommand* sourceDrawCommands = nullptr;

				if ( mesh.indirect.count > 0 ) {
					auto& attribute = mesh.indirect.attributes.front();
					auto& buffer = mesh.buffers[attribute.buffer];
					if ( !buffer.empty() ) {
						sourceDrawCommands = (pod::DrawCommand*) buffer.data();
					}
				}

				for ( size_t drawCommandID = 0; drawCommandID < drawCommandCount; ++drawCommandID ) {
					size_t primitiveID = primitives.size();
					size_t instanceID = primitiveID;

					auto& primitive = primitives.emplace_back();
					auto& drawCommand = primitive.drawCommand;
					auto& instance = primitive.instance;

					instance.materialID = materialID;
					instance.primitiveID = primitiveID;
					instance.meshID = meshID;
					instance.objectID = objectID;
					instance.jointID = -1;
					instance.bounds.min = boundsMin;
					instance.bounds.max = boundsMax;
					instance.bounds.center = (boundsMax + boundsMin) * 0.5f;
					instance.bounds.extent = uf::vector::abs(boundsMax - boundsMin) * 0.5f;

					if ( sourceDrawCommands ) {
						drawCommand = sourceDrawCommands[drawCommandID];
					} else {
						drawCommand.indices = mesh.index.count;
						drawCommand.instances = 1;
						drawCommand.indexID = mesh.index.first;
						drawCommand.vertexID = mesh.vertex.first;
						drawCommand.instanceID = instanceID;
						drawCommand.vertices = mesh.vertex.count;
					}

					drawCommand.instanceID = instanceID;

					primitive.lod.levels[0].indices = drawCommand.indices;
					primitive.lod.levels[0].indexID = drawCommand.indexID;
					primitive.lod.levels[0].vertexID = drawCommand.vertexID;
					primitive.lod.levels[0].vertices = drawCommand.vertices;
				}

				uf::graph::initializeGraphics( graph, object, mesh, primitives, keyName );
			}
		}

		for ( auto* child : object.getChildren() ) {
			node.children.emplace_back( process( child->as<uf::Object>(), graph, node ) );
		}

		return nodeID;
	}
}

// an attached entity is registered in one piece under the storage's lock, so the tick and a delete's release see all or none
// one marked for deletion before the lock is left alone when `unlessDeleted`
void graphdetail::widenIndices( uf::Mesh& mesh ) {
	auto& input = mesh.index;
	if ( input.attributes.empty() ) return;
	auto& attribute = input.attributes.front();
	const size_t size = attribute.descriptor.size;
	if ( size != sizeof(uint8_t) && size != sizeof(uint16_t) ) return;
	if ( attribute.buffer < 0 || attribute.buffer >= (int32_t) mesh.buffers.size() ) return;
	auto& buffer = mesh.buffers[attribute.buffer];
	const size_t count = buffer.size() / size;
	uf::stl::vector<uint8_t> widened( count * sizeof(uint32_t) );
	for ( size_t i = 0; i < count; ++i ) reinterpret_cast<uint32_t*>( widened.data() )[i] = uint32_t( uf::mesh::fetchIndex( buffer.data(), size, i ) );
	buffer = std::move( widened );
	attribute.descriptor.size = sizeof(uint32_t);
	attribute.descriptor.type = uf::renderer::typeToEnum<uint32_t>();
	attribute.stride = sizeof(uint32_t);
	attribute.offset = attribute.offset / size * sizeof(uint32_t);
	input.offset = input.offset / size * sizeof(uint32_t);
	mesh.updateIndexDescriptor();
	mesh.updateDescriptor();
}

static pod::Graph* convertWith( uf::Object& object, bool process, const uf::Serializer& options, bool unlessDeleted = false ) {
	auto& graph = object.getComponent<pod::Graph>();
	auto& storage = uf::graph::getStorage( graph );
	std::lock_guard<std::mutex> lock( *storage.mutex );
	if ( unlessDeleted && object.hasComponent<uf::ObjectBehavior::Metadata>() && object.getComponent<uf::ObjectBehavior::Metadata>().system.markedForDeletion ) return NULL;
	graph.home = &storage;
	graph.homeAlive = storage.mutex;
	graph.released = false;

	graph.name = object.getName();
	const auto* made = uf::description::madeOf( object );
	graph.metadata = made ? uf::description::under( made->layers(), "graph" ) : ext::json::Value(); // (what its entity's description says of its graph)
	if ( !options.isNull() ) graph.metadata.import( options );
	uf::graph::loadSettings( graph );
	object.wake();
	graph.root.entity = &object;
	graph.root.index = 0;
	graph.root.parent = -1;

	::process( object, graph, graph.root );

	if ( process ) {
		for ( auto index : graph.root.children ) {
			uf::graph::process( graph, index, *graph.root.entity );
		}
	}

	for ( auto& name : graph.textures ) {
		auto& texture = storage.textures[name];
		auto& indices = storage.images.indices;

		if ( !(0 <= texture.index && texture.index < graph.images.size()) ) continue;

		auto& needle = graph.images[texture.index];
		texture.index = graphdetail::placeAmongKind( storage, needle );
	}

	for ( auto& name : graph.materials ) {
		auto& material = storage.materials[name];
		auto& indices = storage.textures.indices;

		for ( const auto& field : uf::graph::materialTextures() ) {
			auto& ID = material.*field.index;
			if ( !(0 <= ID && ID < graph.textures.size()) ) continue;
			auto& needle = graph.textures[ID];
			ID = indices[needle];
		}
	}

	for ( auto& name : graph.primitives ) {
		auto& primitives = storage.primitives[name];
		for ( auto& primitive : primitives ) {
			auto& instance = primitive.instance;

			if ( 0 <= instance.materialID && instance.materialID < graph.materials.size() ) {
				auto& indices = storage.materials.indices;
				auto& needle = graph.materials[instance.materialID];
				instance.materialID = indices[needle];
			}

			if ( 0 <= instance.lightmapID && instance.lightmapID < graph.textures.size() ) {
				auto& indices = storage.textures.indices;
				auto& needle = graph.textures[instance.lightmapID];
				instance.lightmapID = indices[needle];
			}

			if ( 0 <= instance.jointID && instance.jointID < graph.skins.size() ) {
				auto& skinName = graph.skins[instance.jointID];
				instance.jointID = 0;
				for ( auto key : storage.joints.keys ) {
					if ( key == skinName ) break;
					auto& joints = storage.joints[key];
					instance.jointID += joints.size();
				}
			}
		}
	}

	// instances for each draw of each mesh of the object, as process makes them
	for ( auto& name : graph.primitives ) {
		auto& grouped = storage.instances[name];
		for ( auto& primitive : storage.primitives[name] ) grouped.emplace_back( primitive.instance );
	}

	uf::graph::touch( graph );
	uf::graph::reload();

	return &graph;
}

pod::Graph& uf::graph::convert( uf::Object& object, bool process ) {
	return *convertWith( object, process, ext::json::null() );
}

bool uf::graph::attach( uf::Object& object, const uf::Serializer& options ) {
	// queued for deletion: gave back what it had, one registered now would stay in the storage
	if ( object.hasComponent<uf::ObjectBehavior::Metadata>() && object.getComponent<uf::ObjectBehavior::Metadata>().system.markedForDeletion ) return false;
	if ( object.hasComponent<pod::Graph>() ) {
		auto& graph = object.getComponent<pod::Graph>();
		uf::graph::release( graph );
		graph = pod::Graph{};
	}
	return convertWith( object, false, options, true ) != NULL;
}

namespace {
	// a graph read from its source is not streamed (a saved one is, as readCache resolves its `stream.*`): from its import's start, so what its reader reads
	// as a saved graph's parts are read (a material asset's images, uf::graph::linkMaterial) is read now
	void unstreamed( pod::Graph& graph ) {
		graph.settings.stream.enabled = false;
		graph.settings.stream.textures = false;
		graph.settings.stream.animations = false;
		graph.settings.stream.radius = 0;
		graph.settings.stream.every = 0;
	}
}
void uf::graph::preprocess( pod::Graph& graph, const uf::Serializer& metadata, const uf::stl::string& filename ) {
	if ( !graph.storage ) graph.storage = new pod::Graph::Storage();
	if ( !filename.empty() ) graph.name = filename;
	if ( !metadata.isNull() ) graph.metadata = metadata;
	uf::graph::loadSettings( graph );
	::unstreamed( graph );
	// how its source is read and how it is written as its import ends: what its description says, read once here (its importer may say otherwise of them)
	graph.importer = uf::graph::importerOf( graph.metadata );
	graph.exporter = uf::graph::exporterOf( graph.metadata );
	if ( graph.metadata.contains( "exporter" ) && ext::json::isObject( graph.metadata["exporter"] ) ) graph.metadata["exporter"].erase( "given" ); // (its exporter's now)
	uf::graph::loadMade( graph ); // (what is said of what an import makes: what it makes is put over it)
	graph.root.name = "%ROOT%";
	graph.root.index = -1;
}

// to-do: fix gltf importer again
void uf::graph::postprocess( pod::Graph& graph ) {
	auto& storage = uf::graph::getStorage( graph );
	uf::graph::loadSettings( graph ); // (what its importer made of it too: a model's ik, a creature's skins)
	// post-processing
	// generate STs (the engine's, or xatlas's where it is built and its importer's `unwrapper` says so): all of its meshes, or those its `meshes` says
	if ( graph.importer.unwrap != pod::Graph::Importer::NONE ) {
	#if UF_USE_XATLAS
		if ( graph.importer.unwrapper == "xatlas" ) ext::xatlas::unwrap( graph );
		else
	#endif
		uf::graph::unwrap( graph );
	}
#if UF_USE_MESHOPT
	// cleanup if blender's exporter is poopy
	// a mesh as its `meshes.<id>.optimize` says (false: not; true, or how), else as its importer's `optimize` says of all of them
	{
		const auto& all = graph.importer.optimize;
		for ( size_t index = 0; index < graph.meshes.size(); ++index ) {
			const auto& keyName = graph.meshes[index];
			const auto& delta = uf::graph::deltaOf( graph, "meshes", (int32_t) index );
			const bool own = ext::json::isObject( delta ) && delta.contains( "optimize" );
			ext::json::Value how = own ? delta["optimize"] : ext::json::Value(); // (a copy: what it does not say is read as null)
			if ( own ? !ext::json::isObject( how ) && !( how.is<bool>() && how.as<bool>() ) : !all.enabled ) continue;
			size_t level = own ? SIZE_MAX : all.level;
			float simplify = own ? 1.0f : all.simplify;
			bool print = own ? false : all.print;
			bool indicesOnly = own ? false : all.indicesOnly;
			bool lods = own ? false : all.lods;
			if ( ext::json::isObject( how ) ) {
				level = how["level"].as( level );
				simplify = how["simplify"].as( simplify );
				print = how["print"].as( print );
				indicesOnly = how["indicesOnly"].as( indicesOnly );
				lods = how["lods"].as( lods );
			}

			auto& mesh = storage.meshes[keyName];
			auto& primitives = storage.primitives[keyName];
			
			if ( level ) {
				//UF_MSG_DEBUG("Optimizing mesh at level {}: {}", level, keyName);
				if ( !ext::meshopt::optimize( mesh, simplify, level, print ) ) {
					UF_MSG_ERROR("Mesh optimization failed: {}", keyName );
				}
			}
			if ( lods ) {
				auto factors = ext::meshopt::computeLODs( mesh.index.count );
				auto lodMetadata = ext::meshopt::generateLODs( mesh, factors, indicesOnly );
				if ( lodMetadata.empty() ) {
					UF_MSG_ERROR("LOD generation failed: {}", keyName );
				} else {
					//UF_MSG_DEBUG("Generated {} LODs: {}", factors.size() - 1, keyName);
					UF_ASSERT( primitives.size() == lodMetadata.size() );
					for ( auto i = 0; i < primitives.size(); ++i ) {
						primitives[i].lod = lodMetadata[i];
					}
				}
			}
		}

		//UF_MSG_DEBUG( "Optimized mesh" );
	}
#endif
	{
		// update primitive info
		for ( auto& keyName : graph.meshes ) {
			auto& mesh = storage.meshes[keyName];
			auto& primitives = storage.primitives[keyName];
			
			UF_ASSERT( primitives.size() == mesh.indirect.count );
			auto& attribute = mesh.indirect.attributes.front();
			auto& buffer = mesh.buffers[attribute.buffer];
			pod::DrawCommand* drawCommands = (pod::DrawCommand*) buffer.data();
			for ( auto drawID = 0; drawID < primitives.size(); ++drawID ) {
				primitives[drawID].drawCommand = drawCommands[drawID];
			}
		}
	}

	uf::graph::readAmbient( graph ); // (its bake's probes: what reading it makes, so an export holds them)

	if ( graph.exporter.enabled ) {
	#if !UF_ENV_DREAMCAST
		// beside what it was read from, else at its `path` (a file's path from the working directory, as if it were the source: a game's archives are not written to)
		graph.name = uf::graph::save( graph, graph.exporter.path.empty() ? graph.name : graph.exporter.path );
	#endif
	}
	graph.exporter.given = ext::json::Value(); // (what its load was given: written by now)

	::unstreamed( graph );

	// migrate (unless it keeps a storage of its own: `storage.own`, an icon's)
	if ( graph.storage && !graph.metadata["storage"]["own"].as<bool>( false ) ) {
		auto* pointer = graph.storage;
		graph.storage = NULL;
		auto& storage = *pointer;
		auto& target = uf::graph::getStorage( graph );
		uf::graph::import( target, storage );
		delete pointer;
	}

	{
		auto& where = uf::graph::getStorage( graph );
		graph.home = &where;
		graph.homeAlive = where.mutex;
		graph.released = false;
	}
}

// an image of a name the target has is replaced, the old one is kept nowhere else and stayed on the GPU for good when a model is in a scene twice
size_t uf::graph::releaseReplacedImages( pod::Graph::Storage& target, pod::Graph::Storage& storage, size_t* shared ) {
	size_t released = 0;
	if ( shared ) *shared = 0;
	for ( auto& key : storage.images.keys ) {
		auto found = target.images.map.find( key );
		if ( found == target.images.map.end() ) continue;
		auto& previous = found->second.texture;
		auto& incoming = storage.images.map.at( key );
		if ( !previous || previous == incoming.texture ) continue;
		// only the same pixels are shared, glTF image names are just their number
		const auto& was = found->second.data;
		const auto& is = incoming.data;
		if ( !incoming.texture && !is.getPixels().empty() && was.getDimensions() == is.getDimensions() && was.getChannels() == is.getChannels() && was.getBpp() == is.getBpp() && was.getPixels().size() == is.getPixels().size() && std::memcmp( was.getPixels().data(), is.getPixels().data(), is.getPixels().size() ) == 0 ) {
			incoming.texture = previous;
			incoming.kind = found->second.kind; incoming.desc = found->second.desc; // (how it was uploaded: the incoming one replaces it and is not processed, it has a texture)
			if ( shared ) ++*shared;
			continue;
		}
		uf::renderer::destroyTexture( previous );
		previous = 0;
		++released;
	}
	return released;
}

void uf::graph::import( pod::Graph::Storage& target, pod::Graph::Storage& storage, bool move ) {
	std::lock_guard<std::mutex> lock(*target.mutex);

	for ( auto& pair : storage.lightLayers.atlases ) {
		if ( move ) target.lightLayers.atlases[pair.first] = std::move( pair.second );
		else target.lightLayers.atlases[pair.first] = pair.second;
	}
	for ( auto& pair : storage.lightLayers.levels ) target.lightLayers.levels.emplace( pair.first, pair.second );
	for ( size_t i = 0; i < storage.ambientProbes.probes.size(); ++i ) target.ambientProbes.add( storage.ambientProbes.probes[i].position, storage.ambientProbes.probes[i].cube, storage.ambientProbes.ownerOf( i ) );
	for ( auto& key : storage.ambientFollowers ) target.ambientFollowers.insert( key );
	target.lightLayers.presetStyles = target.lightLayers.presetStyles || storage.lightLayers.presetStyles;

	size_t shared = 0;
	uf::graph::releaseReplacedImages( target, storage, &shared );
	if ( shared > 0 ) UF_MSG_DEBUG_IN( Graph, "{} images of the graph are ones the scene has already", shared );
	if ( !storage.sky.empty() ) target.sky = storage.sky;
	if ( storage.fog.distance.z > 0.0f ) target.fog = storage.fog;

	if ( move ) {
		target.primitives.merge(std::move(storage.primitives));
		target.instances.merge(std::move(storage.instances));
		target.meshes.merge(std::move(storage.meshes));
		target.bvhs.merge(std::move(storage.bvhs));
		target.images.merge(std::move(storage.images));
		target.materials.merge(std::move(storage.materials));
		target.textures.merge(std::move(storage.textures));
		target.samplers.merge(std::move(storage.samplers));
		target.skins.merge(std::move(storage.skins));
		target.animations.merge(std::move(storage.animations));
		target.atlases.merge(std::move(storage.atlases));
		target.objects.merge(std::move(storage.objects));
		target.joints.merge(std::move(storage.joints));
		target.entities.merge(std::move(storage.entities));
		
		target.lights.reserve(target.lights.size() + storage.lights.size());
		for ( auto& v : storage.lights ) target.lights.emplace_back(std::move(v));

		target.flattenedPrimitives.reserve(target.flattenedPrimitives.size() + storage.flattenedPrimitives.size());
		for ( auto& v : storage.flattenedPrimitives ) target.flattenedPrimitives.emplace_back(std::move(v));
	} else {
		target.primitives.import(storage.primitives);
		target.instances.import(storage.instances);
		target.meshes.import(storage.meshes);
		target.bvhs.import(storage.bvhs);
		target.images.import(storage.images);
		target.materials.import(storage.materials);
		target.textures.import(storage.textures);
		target.samplers.import(storage.samplers);
		target.skins.import(storage.skins);
		target.animations.import(storage.animations);
		target.atlases.import(storage.atlases);
		target.objects.import(storage.objects);
		target.joints.import(storage.joints);
		target.entities.import(storage.entities);
		
		target.lights.reserve(target.lights.size() + storage.lights.size());
		for ( auto& v :storage.lights ) target.lights.emplace_back(v);
		
		target.flattenedPrimitives.reserve(target.flattenedPrimitives.size() + storage.flattenedPrimitives.size());
		for ( auto& v :storage.flattenedPrimitives ) target.flattenedPrimitives.emplace_back(v);
	}
}