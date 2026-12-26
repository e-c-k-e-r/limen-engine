#include <limen/engine/description/description.h>
#include <limen/engine/graph/graph.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/thread/thread.h>
#include <limen/utils/string/base64.h>

#include "graph_internal.h"
#include <limen/engine/object/behavior.h>

#if LIMEN_USE_MESHOPT
	#include <limen/ext/meshopt/meshopt.h>
#endif
#if LIMEN_USE_XATLAS
	#include <limen/ext/xatlas/xatlas.h>
#endif

namespace {
	// an entity and its descendants as nodes of `model`, each bound to its entity; those with a mesh go in `drawers`, drawn once described
	size_t process( limen::Object& object, limen::Object& root, limen::graph::ImportContext& import, limen::graph::Model& model, int32_t parent, limen::stl::vector<int32_t>& drawers ) {
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );

		size_t nodeID = model.nodes.size();
		size_t meshID = model.meshes.size();

		limen::stl::string keyName = FMT_FORMAT("{}[{}:{}]", model.uri, limen::graph::tokenOf( import ), nodeID);

		auto& node = model.nodes.emplace_back();
		const auto& transform = object.getComponent<pod::Transform<>>();
		limen::graph::builderOf( import, node ).name( object.name() ).position( transform.position ).orientation( transform.orientation ).scale( transform.scale );
		node.parent = parent;
		limen::graph::setEntity( root, (int32_t) nodeID, &object );
		node.mesh = -1;
		node.skin = -1;

		// an entity's mesh; an image, as a region chunk has, is the albedo of its own material
		if ( object.hasComponent<limen::Mesh>() ) {
			size_t materialID = model.materials.size();
			if ( object.hasComponent<pod::Image>() ) {
				size_t textureID = model.textures.size();
				size_t texture2DID = model.images.size();

				limen::stl::string subName = FMT_FORMAT("{}[0]", keyName);
				auto& material = resources.materials[model.materials.emplace_back(subName)];
				auto& texture = resources.textures[model.textures.emplace_back(subName)];
				graphdetail::putImage( resources, model.images.emplace_back(subName), limen::renderer::TextureKind::FLAT ).data = object.getComponent<pod::Image>();

				material.indexAlbedo = textureID;
				material.colorBase = {1, 1, 1, 1};
				texture.index = texture2DID;
			}

			{
				node.mesh = meshID;
				auto& primitives = resources.primitives[keyName];
				auto& mesh = (resources.meshes[model.meshes.emplace_back(keyName)] = object.getComponent<limen::Mesh>());
				graphdetail::widenIndices( mesh );
				if ( mesh.indirect.count == 0 ) mesh.generateIndirect();

				pod::Vector3f boundsMin = {  std::numeric_limits<float>::max(),  std::numeric_limits<float>::max(),  std::numeric_limits<float>::max() };
				pod::Vector3f boundsMax = { -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max() };

				for ( auto& attribute : mesh.vertex.attributes ) {
					if ( attribute.descriptor.name != "position" ) continue;
					if ( mesh.vertex.count > 0 && attribute.pointer ) {
						for ( size_t i = 0; i < mesh.vertex.count; ++i ) {
							auto& position = *(const pod::Vector3f*) ( attribute.pointer + attribute.stride * (mesh.vertex.first + i));
							boundsMin = limen::vector::min( boundsMin, position );
							boundsMax = limen::vector::max( boundsMax, position );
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
					instance.bounds.extent = limen::vector::abs(boundsMax - boundsMin) * 0.5f;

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
			const auto childID = process( child->as<limen::Object>(), root, import, model, (int32_t) nodeID, drawers );
			model.nodes[nodeID].children.emplace_back( childID ); // not `node`: the child's nodes may have moved the vector
		}

		return nodeID;
	}
}

// an attached entity is registered in one piece under the registry's lock, so the tick and a delete's release see all or none
// one marked for deletion before the lock is left alone when `unlessDeleted`
void graphdetail::widenIndices( limen::Mesh& mesh ) {
	auto& input = mesh.index;
	if ( input.attributes.empty() ) return;
	auto& attribute = input.attributes.front();
	const size_t size = attribute.descriptor.size;
	if ( size != sizeof(uint8_t) && size != sizeof(uint16_t) ) return;
	if ( attribute.buffer < 0 || attribute.buffer >= (int32_t) mesh.buffers.size() ) return;
	auto& buffer = mesh.buffers[attribute.buffer];
	const size_t count = buffer.size() / size;
	limen::stl::vector<uint8_t> widened( count * sizeof(uint32_t) );
	for ( size_t i = 0; i < count; ++i ) reinterpret_cast<uint32_t*>( widened.data() )[i] = uint32_t( limen::mesh::fetchIndex( buffer.data(), size, i ) );
	buffer = std::move( widened );
	attribute.descriptor.size = sizeof(uint32_t);
	attribute.descriptor.type = limen::renderer::typeToEnum<uint32_t>();
	attribute.stride = sizeof(uint32_t);
	attribute.offset = attribute.offset / size * sizeof(uint32_t);
	input.offset = input.offset / size * sizeof(uint32_t);
	mesh.updateIndexDescriptor();
	mesh.updateDescriptor();
}

static limen::graph::Instance* convertWith( limen::Object& object, bool unlessDeleted = false ) {
	auto& holder = limen::graph::currentHolder();
	auto& resources = holder.getComponent<limen::graph::Resources>();
	std::lock_guard<std::mutex> lock( *resources.mutex );
	if ( unlessDeleted && object.hasComponent<limen::ObjectBehavior::State>() && object.getComponent<limen::ObjectBehavior::State>().system.markedForDeletion ) return NULL;
	// the root of its instance: its hold and tables, as a loaded one has
	auto& instance = object.getComponent<limen::graph::Instance>();
	instance.hold.home = &holder;
	instance.hold.alive = resources.mutex;
	instance.hold.released = false;
	object.getComponent<limen::graph::Importer>();
	object.getComponent<limen::graph::Streaming>();

	object.wake();
	auto& built = limen::graph::ownModel( object );
	built.uri = object.name();
	graphdetail::readDefaults( object );
	built.root.parent = -1;
	instance.entities.clear(); // rebuilt from its nodes' current entities

	// its nodes, it and its descendants, described as they are; an attached one keeps no import
	limen::graph::ImportContext import;
	import.model = instance.model;
	import.token = instance.hold.token;
	limen::stl::vector<int32_t> drawers;
	::process( object, object, import, built, -1, drawers );
	instance.model = nullptr; // the import owns it while described, not a copy
	limen::graph::describe( import );
	instance.model = import.model;
	instance.hold.token = import.token;
	// drawers get their object and draw, in node order
	for ( auto index : drawers ) {
		auto& entity = *instance.entityOf( index );
		pod::Instance::Object value;
		value.model = limen::transform::model( entity.getComponent<pod::Transform<>>() );
		value.previous = value.model;
		graphdetail::addObject( object, instance.model->nodes[index], entity, value, false );
		graphdetail::drawMesh( object, entity );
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

		for ( const auto& field : limen::graph::materialTextures() ) {
			auto& ID = material.*field.index;
			if ( !(0 <= ID && ID < model.textures.size()) ) continue;
			auto& needle = model.textures[ID];
			ID = indices[needle];
		}
	}

	for ( const auto& name : model.meshes ) {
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

	limen::graph::touch( object );

	return &object.getComponent<limen::graph::Instance>();
}

limen::graph::Instance& limen::graph::convert( limen::Object& object ) {
	return *convertWith( object );
}

bool limen::graph::attach( limen::Object& object ) {
	// queued for deletion: already released, registering it now would leak into the resources
	if ( object.hasComponent<limen::ObjectBehavior::State>() && object.getComponent<limen::ObjectBehavior::State>().system.markedForDeletion ) return false;
	if ( auto* instance = limen::graph::instanceOf( object ) ) {
		limen::graph::release( *instance );
		*instance = {};
	}
	return convertWith( object, true ) != NULL;
}

// a graph imported from source is not streamed, only a saved one per readExport's `stream.*`; set from the import's start so a material asset's
// images, limen::graph::linkMaterial, load now
void graphdetail::unstreamed( limen::graph::Streaming& streams ) {
	streams.enabled = false;
	streams.textures = false;
	streams.animations = false;
	streams.every = 0;
}
void limen::graph::preprocess( limen::graph::ImportContext& import, const limen::stl::string& filename ) {
	// node descriptions start over; reads into the store it has, else a new one of its own
	import.imported = {};
	import.nodes.clear();
	import.absolute.clear();
	import.regions.clear();
	import.in.clear();
	import.atlases.clear();
	if ( !import.store ) import.store = std::make_shared<limen::Component>();
	if ( !filename.empty() ) limen::graph::ownModel( import ).uri = filename;
	limen::graph::ownModel( import ).imported = nullptr;
	graphdetail::unstreamed( import.streams );
	// importer and exporter settings, read once from its description; the importer may override them; its key goes on its model
	const auto layers = limen::graph::layersOf( import );
	import.importer = {};
	limen::description::load( layers, limen::graph::importerTable(), &import.importer );
	import.exporter = {};
	limen::description::load( layers, limen::graph::exporterTable(), &import.exporter );
	limen::graph::ownModel( import ).key = import.importer.key;
}

// to-do: fix gltf importer again
void limen::graph::postprocess( limen::graph::ImportContext& import ) {
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
	limen::graph::describe( import ); // the importer's descriptions, under its entity's
	limen::description::read( limen::graph::layersOf( import ), "graph.lights.lightmap", import.importer.lightmap ); // again: the importer may set it, a map with its own
	// post-processing
	// generate STs with the engine's unwrapper, or xatlas where built and `unwrapper` picks it; all meshes or those `meshes` marks
	if ( import.importer.unwrap != limen::graph::Importer::NONE ) {
	#if LIMEN_USE_XATLAS
		if ( import.importer.unwrapper == "xatlas" ) ext::xatlas::unwrap( import );
		else
	#endif
		limen::graph::unwrap( import );
	}
#if LIMEN_USE_MESHOPT
	// cleanup if blender's exporter is poopy
	// per mesh `meshes.<id>.optimize`, else the importer's `optimize`
	{
		const auto& all = import.importer.optimize;
		const auto& meshes = import.model->meshes;
		for ( size_t index = 0; index < meshes.size(); ++index ) {
			const auto& keyName = meshes[index];
			const auto* delta = limen::graph::meshDeltaOf( import, (int32_t) index );
			const bool own = delta && delta->optimize.enabled != limen::property::Toggle::AUTO;
			if ( own ? delta->optimize.enabled == limen::property::Toggle::OFF : !all.enabled ) continue;
			const size_t level = own ? delta->optimize.level : all.level;
			const float simplify = own ? delta->optimize.simplify : all.simplify;
			const bool print = own ? delta->optimize.print : all.print;
			const bool indicesOnly = own ? delta->optimize.indicesOnly : all.indicesOnly;
			const bool lods = own ? delta->optimize.lods : all.lods;

			auto& mesh = resources.meshes[keyName];
			auto& primitives = resources.primitives[keyName];

			if ( level ) {
				//LIMEN_MSG_DEBUG("Optimizing mesh at level {}: {}", level, keyName);
				if ( !ext::meshopt::optimize( mesh, simplify, level, print ) ) {
					LIMEN_MSG_ERROR("Mesh optimization failed: {}", keyName );
				}
			}
			if ( lods ) {
				auto factors = ext::meshopt::computeLODs( mesh.index.count );
				auto lodMetadata = ext::meshopt::generateLODs( mesh, factors, indicesOnly );
				if ( lodMetadata.empty() ) {
					LIMEN_MSG_ERROR("LOD generation failed: {}", keyName );
				} else {
					//LIMEN_MSG_DEBUG("Generated {} LODs: {}", factors.size() - 1, keyName);
					LIMEN_ASSERT( primitives.size() == lodMetadata.size() );
					for ( auto i = 0; i < primitives.size(); ++i ) {
						primitives[i].lod = lodMetadata[i];
					}
				}
			}
		}

		//LIMEN_MSG_DEBUG( "Optimized mesh" );
	}
#endif
	{
		// update primitive info
		for ( const auto& keyName : import.model->meshes ) {
			auto& mesh = resources.meshes[keyName];
			auto& primitives = resources.primitives[keyName];

			LIMEN_ASSERT( primitives.size() == mesh.indirect.count );
			auto& attribute = mesh.indirect.attributes.front();
			auto& buffer = mesh.buffers[attribute.buffer];
			pod::DrawCommand* drawCommands = (pod::DrawCommand*) buffer.data();
			for ( auto drawID = 0; drawID < primitives.size(); ++drawID ) {
				primitives[drawID].drawCommand = drawCommands[drawID];
			}
		}
	}

	limen::graph::readAmbient( import ); // its baked probes, so an export holds them

	if ( import.exporter.enabled ) {
	#if !LIMEN_ENV_DREAMCAST
		// beside its source, else at `path` from the working directory: a game's archives are never written to
		const auto path = import.exporter.path.empty() ? import.model->uri : import.exporter.path;
		import.exported = limen::graph::save( import, import.exporter, path ); // its model is still as read
	#endif
	}

	graphdetail::unstreamed( import.streams );
	// its store merges into the scene's as its instance enters, limen::graph::enter, unless `storage.own` keeps it apart, as an icon's
}

// an image of a name the target has is replaced, the old one is kept nowhere else and stayed on the GPU for good when a model is in a scene twice
size_t limen::graph::releaseReplacedImages( limen::graph::Resources& target, limen::graph::Resources& from, size_t* shared ) {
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
		if ( !incoming.texture && !is.pixels.empty() && was.size == is.size && was.channels == is.channels && was.bpp == is.bpp && was.pixels.size() == is.pixels.size() && std::memcmp( was.pixels.data(), is.pixels.data(), is.pixels.size() ) == 0 ) {
			incoming.texture = previous;
			incoming.kind = found->second.kind; incoming.desc = found->second.desc; // as uploaded: having a texture, the incoming one is not processed again
			if ( shared ) ++*shared;
			continue;
		}
		limen::renderer::destroyTexture( previous );
		previous = 0;
		++released;
	}
	return released;
}

void limen::graph::import( limen::graph::ImportContext& import ) {
	if ( !import.store ) return;
	auto store = std::move( import.store );
	limen::graph::import( limen::graph::currentHolder(), *store, &import.kept );
}
// each kind into its own: light layers, probes and surfaces along with the resources
void limen::graph::import( limen::Component& to, limen::Component& from, limen::stl::vector<limen::stl::string>* kept ) {
	auto& target = to.getComponent<limen::graph::Resources>();
	auto& source = from.getComponent<limen::graph::Resources>();
	std::lock_guard<std::mutex> lock( *target.mutex );

	auto& layers = to.getComponent<pod::LightLayers>();
	auto& readLayers = from.getComponent<pod::LightLayers>();
	for ( auto& pair : readLayers.atlases ) layers.atlases[pair.first] = std::move( pair.second );
	for ( auto& pair : readLayers.levels ) layers.levels.emplace( pair.first, pair.second );
	auto& probes = to.getComponent<pod::AmbientProbes>();
	const auto& readProbes = from.getComponent<pod::AmbientProbes>();
	for ( size_t i = 0; i < readProbes.probes.size(); ++i ) limen::graph::ambient::add( probes, readProbes.probes[i].position, readProbes.probes[i].cube, limen::graph::ambient::ownerOf( readProbes, i ) );
	layers.presetStyles = layers.presetStyles || readLayers.presetStyles;

	size_t shared = 0;
	limen::graph::releaseReplacedImages( target, source, &shared );
	if ( shared > 0 ) LIMEN_MSG_DEBUG_IN( Graph, "{} images of the graph are ones the scene has already", shared );
	auto& surfaces = to.getComponent<limen::sound::Surfaces>().byMaterial;
	for ( const auto& [ material, surface ] : from.getComponent<limen::sound::Surfaces>().byMaterial ) surfaces[material] = surface;

	// a mesh the scene has already (another graph's read of the same file: a mission's placed assault rifle and one spawned) is the scene's: its
	// parts may be in another order, and what is drawn of it was uploaded as the scene has it
	target.primitives.merge(std::move(source.primitives), true, kept);
	target.meshes.merge(std::move(source.meshes), true);
	target.bvhs.merge(std::move(source.bvhs), true);
	target.images.merge(std::move(source.images));
	target.materials.merge(std::move(source.materials));
	target.textures.merge(std::move(source.textures));
	target.skins.merge(std::move(source.skins));
	target.animations.merge(std::move(source.animations));
}