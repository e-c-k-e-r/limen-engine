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
	// an entity and those under it made nodes of the model its root's instance has (`model`, its import's too: what describes them), each of its own entity;
	// those with a mesh in `drawers` (drawn once they are described: what is still is so by its name)
	size_t process( uf::Object& object, uf::Object& root, uf::graph::ImportContext& import, uf::graph::Model& model, int32_t parent, uf::stl::vector<int32_t>& drawers ) {
		auto& resources = uf::graph::ofHolder<uf::graph::Resources>( root );

		size_t nodeID = model.nodes.size();
		size_t meshID = model.meshes.size();

		uf::stl::string keyName = FMT_FORMAT("{}[{}:{}]", model.uri, uf::graph::tokenOf( import ), nodeID);

		auto& node = model.nodes.emplace_back();
		const auto& transform = object.getComponent<pod::Transform<>>();
		uf::graph::builderOf( import, node ).name( object.getName() ).position( transform.position ).orientation( transform.orientation ).scale( transform.scale );
		node.parent = parent;
		uf::graph::setEntity( root, (int32_t) nodeID, &object );
		node.mesh = -1;
		node.skin = -1;

		// an entity's mesh, and its image if it has one (a region chunk's) as the albedo of a material of its own
		if ( object.hasComponent<uf::Mesh>() ) {
			size_t materialID = model.materials.size();
			if ( object.hasComponent<uf::Image>() ) {
				size_t textureID = model.textures.size();
				size_t texture2DID = model.images.size();

				uf::stl::string subName = FMT_FORMAT("{}[0]", keyName);
				auto& material = resources.materials[model.materials.emplace_back(subName)];
				auto& texture = resources.textures[model.textures.emplace_back(subName)];
				graphdetail::putImage( resources, model.images.emplace_back(subName), uf::renderer::TextureKind::FLAT ).data = object.getComponent<uf::Image>();

				material.indexAlbedo = textureID;
				material.colorBase = {1, 1, 1, 1};
				texture.index = texture2DID;
			}

			{
				node.mesh = meshID;
				auto& primitives = resources.primitives[model.primitives.emplace_back(keyName)];
				auto& mesh = (resources.meshes[model.meshes.emplace_back(keyName)] = object.getComponent<uf::Mesh>());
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

				drawers.emplace_back( (int32_t) nodeID );
			}
		}

		for ( auto* child : object.getChildren() ) {
			const auto made = process( child->as<uf::Object>(), root, import, model, (int32_t) nodeID, drawers );
			model.nodes[nodeID].children.emplace_back( made ); // (after: what it made moved the nodes)
		}

		return nodeID;
	}
}

// an attached entity is registered in one piece under the registry's lock, so the tick and a delete's release see all or none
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

static uf::graph::Instance* convertWith( uf::Object& object, bool process, bool unlessDeleted = false ) {
	auto& holder = uf::graph::currentHolder();
	auto& resources = holder.getComponent<uf::graph::Resources>();
	std::lock_guard<std::mutex> lock( *resources.mutex );
	if ( unlessDeleted && object.hasComponent<uf::ObjectBehavior::Metadata>() && object.getComponent<uf::ObjectBehavior::Metadata>().system.markedForDeletion ) return NULL;
	// it is the root of its instance: its hold, its tables (as one loaded has them)
	auto& instance = object.getComponent<uf::graph::Instance>();
	instance.hold.home = &holder;
	instance.hold.alive = resources.mutex;
	instance.hold.released = false;
	object.getComponent<uf::graph::Importer>();
	object.getComponent<uf::graph::Exporter>();
	object.getComponent<uf::graph::Streaming>();

	object.wake();
	auto& built = uf::graph::ownModel( object );
	built.uri = object.getName();
	graphdetail::readDefaults( object );
	built.root.parent = -1;
	instance.entities.clear(); // (an instance made again: its nodes', as they are now)

	// its nodes, it and what is under it, described as they are (its builders let go: one attached keeps no import of its own)
	uf::graph::ImportContext import;
	import.model = instance.model;
	import.token = instance.hold.token;
	uf::stl::vector<int32_t> drawers;
	::process( object, object, import, built, -1, drawers );
	instance.model = nullptr; // (its import's while it is described: its own, not a copy)
	uf::graph::describe( import );
	instance.model = import.model;
	instance.hold.token = import.token;
	// what draws given its object and drawn, in the order it was made
	for ( auto index : drawers ) {
		auto& entity = *instance.entityOf( index );
		pod::Instance::Object value;
		value.model = uf::transform::model( entity.getComponent<pod::Transform<>>() );
		value.previous = value.model;
		graphdetail::addObject( object, instance.model->nodes[index], entity, value, false );
		graphdetail::drawMesh( object, entity );
	}

	if ( process ) {
		for ( auto index : instance.model->root.children ) {
			uf::graph::process( object, index, object );
		}
	}

	const auto& model = *instance.model;
	for ( const auto& name : model.textures ) {
		auto& texture = resources.textures[name];

		if ( !(0 <= texture.index && texture.index < model.images.size()) ) continue;

		auto& needle = model.images[texture.index];
		texture.index = graphdetail::placeAmongKind( resources, needle );
	}

	for ( const auto& name : model.materials ) {
		auto& material = resources.materials[name];
		auto& indices = resources.textures.indices;

		for ( const auto& field : uf::graph::materialTextures() ) {
			auto& ID = material.*field.index;
			if ( !(0 <= ID && ID < model.textures.size()) ) continue;
			auto& needle = model.textures[ID];
			ID = indices[needle];
		}
	}

	for ( const auto& name : model.primitives ) {
		auto& primitives = resources.primitives[name];
		for ( auto& primitive : primitives ) {
			auto& instance = primitive.instance;

			if ( 0 <= instance.materialID && instance.materialID < model.materials.size() ) {
				auto& indices = resources.materials.indices;
				auto& needle = model.materials[instance.materialID];
				instance.materialID = indices[needle];
			}

			if ( 0 <= instance.lightmapID && instance.lightmapID < model.textures.size() ) {
				auto& indices = resources.textures.indices;
				auto& needle = model.textures[instance.lightmapID];
				instance.lightmapID = indices[needle];
			}
		}
	}

	uf::graph::touch( object );
	uf::graph::reload();

	return &object.getComponent<uf::graph::Instance>();
}

uf::graph::Instance& uf::graph::convert( uf::Object& object, bool process ) {
	return *convertWith( object, process );
}

bool uf::graph::attach( uf::Object& object ) {
	// queued for deletion: gave back what it had, one registered now would stay in the storage
	if ( object.hasComponent<uf::ObjectBehavior::Metadata>() && object.getComponent<uf::ObjectBehavior::Metadata>().system.markedForDeletion ) return false;
	if ( auto* instance = uf::graph::instanceOf( object ) ) {
		uf::graph::release( *instance );
		*instance = {};
	}
	return convertWith( object, false, true ) != NULL;
}

// a graph read from its source is not streamed (a saved one is, as readCache resolves its `stream.*`): from its import's start, so what its reader reads
// as a saved graph's parts are read (a material asset's images, uf::graph::linkMaterial) is read now
void graphdetail::unstreamed( uf::graph::Streaming& streams ) {
	streams.enabled = false;
	streams.textures = false;
	streams.animations = false;
	streams.every = 0;
}
void uf::graph::preprocess( uf::graph::ImportContext& graph, const uf::stl::string& filename ) {
	// (what it says of its nodes made again, reading into the store it has, else one of its own)
	graph.graph = {};
	graph.nodes.clear();
	graph.absolute.clear();
	graph.regions.clear();
	graph.in.clear();
	graph.described = false;
	graph.atlases.clear();
	if ( !graph.store ) graph.store = std::make_shared<uf::Component>();
	if ( !filename.empty() ) uf::graph::ownModel( graph ).uri = filename;
	uf::graph::ownModel( graph ).imported = nullptr;
	graphdetail::unstreamed( graph.streams );
	// how its source is read and written as its import ends, read once here from its description (its importer may say otherwise); its key on its model
	const auto layers = uf::graph::layersOf( graph );
	graph.importer = {};
	uf::description::load( layers, uf::graph::importerTable(), &graph.importer );
	graph.exporter = {};
	uf::description::load( layers, uf::graph::exporterTable(), &graph.exporter );
	uf::graph::ownModel( graph ).key = graph.importer.key;
}

// to-do: fix gltf importer again
void uf::graph::postprocess( uf::graph::ImportContext& graph ) {
	auto& resources = uf::graph::ofHolder<uf::graph::Resources>( graph );
	uf::graph::describe( graph ); // (its importer's descriptions, under what its entity says)
	uf::description::read( uf::graph::layersOf( graph ), "graph.lights.lightmap", graph.importer.lightmap ); // (its importer may say: a map that keeps its own)
	// post-processing
	// generate STs (the engine's, or xatlas's where it is built and its importer's `unwrapper` says so): all of its meshes, or those its `meshes` says
	if ( graph.importer.unwrap != uf::graph::Importer::NONE ) {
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
		const auto& meshes = graph.model->meshes;
		for ( size_t index = 0; index < meshes.size(); ++index ) {
			const auto& keyName = meshes[index];
			const auto* delta = uf::graph::meshDeltaOf( graph, (int32_t) index );
			const bool own = delta && delta->optimize.enabled != uf::property::Toggle::AUTO;
			if ( own ? delta->optimize.enabled == uf::property::Toggle::OFF : !all.enabled ) continue;
			const size_t level = own ? delta->optimize.level : all.level;
			const float simplify = own ? delta->optimize.simplify : all.simplify;
			const bool print = own ? delta->optimize.print : all.print;
			const bool indicesOnly = own ? delta->optimize.indicesOnly : all.indicesOnly;
			const bool lods = own ? delta->optimize.lods : all.lods;

			auto& mesh = resources.meshes[keyName];
			auto& primitives = resources.primitives[keyName];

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
		for ( const auto& keyName : graph.model->meshes ) {
			auto& mesh = resources.meshes[keyName];
			auto& primitives = resources.primitives[keyName];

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
		const auto path = graph.exporter.path.empty() ? graph.model->uri : graph.exporter.path;
		uf::graph::ownModel( graph ).uri = uf::graph::save( graph, graph.exporter, path );
	#endif
	}

	graphdetail::unstreamed( graph.streams );

	// what it read merged into the scene's (unless it keeps a store of its own: `storage.own`, an icon's)
	if ( !graph.importer.ownStorage ) uf::graph::import( graph );
}

// an image of a name the target has is replaced, the old one is kept nowhere else and stayed on the GPU for good when a model is in a scene twice
size_t uf::graph::releaseReplacedImages( uf::graph::Resources& target, uf::graph::Resources& from, size_t* shared ) {
	size_t released = 0;
	if ( shared ) *shared = 0;
	for ( auto& key : from.images.keys ) {
		auto found = target.images.map.find( key );
		if ( found == target.images.map.end() ) continue;
		auto& previous = found->second.texture;
		auto& incoming = from.images.map.at( key );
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

void uf::graph::import( uf::graph::ImportContext& import ) {
	if ( !import.store ) return;
	auto store = std::move( import.store );
	uf::graph::import( uf::graph::currentHolder(), *store );
}
// (each kind into its own: its light layers, probes and surfaces with the registry's names)
void uf::graph::import( uf::Component& to, uf::Component& from ) {
	auto& target = to.getComponent<uf::graph::Resources>();
	auto& source = from.getComponent<uf::graph::Resources>();
	std::lock_guard<std::mutex> lock( *target.mutex );

	auto& layers = to.getComponent<pod::LightLayers>();
	auto& readLayers = from.getComponent<pod::LightLayers>();
	for ( auto& pair : readLayers.atlases ) layers.atlases[pair.first] = std::move( pair.second );
	for ( auto& pair : readLayers.levels ) layers.levels.emplace( pair.first, pair.second );
	auto& probes = to.getComponent<pod::AmbientProbes>();
	const auto& readProbes = from.getComponent<pod::AmbientProbes>();
	for ( size_t i = 0; i < readProbes.probes.size(); ++i ) probes.add( readProbes.probes[i].position, readProbes.probes[i].cube, readProbes.ownerOf( i ) );
	layers.presetStyles = layers.presetStyles || readLayers.presetStyles;

	size_t shared = 0;
	uf::graph::releaseReplacedImages( target, source, &shared );
	if ( shared > 0 ) UF_MSG_DEBUG_IN( Graph, "{} images of the graph are ones the scene has already", shared );
	auto& surfaces = to.getComponent<uf::sound::Surfaces>().byMaterial;
	for ( const auto& [ material, surface ] : from.getComponent<uf::sound::Surfaces>().byMaterial ) surfaces[material] = surface;

	target.primitives.merge(std::move(source.primitives));
	target.meshes.merge(std::move(source.meshes));
	target.bvhs.merge(std::move(source.bvhs));
	target.images.merge(std::move(source.images));
	target.materials.merge(std::move(source.materials));
	target.textures.merge(std::move(source.textures));
	target.samplers.merge(std::move(source.samplers));
	target.skins.merge(std::move(source.skins));
	target.animations.merge(std::move(source.animations));
}