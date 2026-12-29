#include <limen/engine/description/description.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/importer.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/thread/thread.h>
#include <limen/utils/init/init.h>
#include <limen/ext/xatlas/xatlas.h>
#include <limen/engine/procgen/town_graph.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/math/physics/broadphase/bvh.h>

#include "graph_internal.h"

#define LIMEN_GRAPH_LOAD_MULTITHREAD 0

#if LIMEN_ENV_DREAMCAST
	#define LIMEN_DEBUG_TIMER_MULTITRACE_START(...) LIMEN_TIMER_MULTITRACE_START(__VA_ARGS__)
	#define LIMEN_DEBUG_TIMER_MULTITRACE(...) LIMEN_TIMER_MULTITRACE(__VA_ARGS__);
	#define LIMEN_DEBUG_TIMER_MULTITRACE_END(...) LIMEN_TIMER_MULTITRACE_END(__VA_ARGS__)
#else
	#define LIMEN_DEBUG_TIMER_MULTITRACE_START(...)
	#define LIMEN_DEBUG_TIMER_MULTITRACE(...)
	#define LIMEN_DEBUG_TIMER_MULTITRACE_END(...)
#endif

// to force deferred loading
#define DEFERRED(...) __VA_ARGS__

namespace {
	using Manifest = limen::graph::Manifest;

	// a saved name under the reader's key, but one its source left without the key as it is
	graphdetail::Keyed keyedBy( const Manifest& manifest, const limen::stl::string& key ) {
		const auto prefix = key.empty() ? key : key + ":";
		return [prefix, shared = limen::stl::unordered_set<limen::stl::string>( manifest.shared.begin(), manifest.shared.end() )]( const limen::stl::string& name ) { return shared.count( name ) ? name : prefix + name; };
	}

	// a node whose body is made of its mesh, `physics.type` mesh or hull, as its description says
	bool madeOfItsMesh( const Manifest::Node& node ) {
		if ( !node.description ) return false;
		auto layers = node.description->chain();
		std::reverse( layers.begin(), layers.end() );
		const auto type = limen::description::jsonOf( layers, "physics.type" );
		const auto name = type.is_string() ? type.as<limen::stl::string>( "" ) : limen::stl::string();
		return name == "mesh" || name == "hull";
	}

	size_t deduceFormat( const limen::stl::string& format ) {
		if ( format == "ARGB4444" ) return limen::renderer::enums::Format::R4G4B4A4_UNORM_PACK16;
		if ( format == "RGB565" ) return limen::renderer::enums::Format::R5G6B5_UNORM_PACK16;
		return 0;
	}

	// a saved image's file region; the dtex one when it has one and the renderer draws dtex
	struct ImageSource {
		limen::stl::string filename = "", extension = "";
		size_t offset = 0, length = 0, format = 0, layers = 1;
	};
	ImageSource sourceOf( const Manifest::Image& stored, bool dtex = limen::renderer::caps().dtex ) {
		ImageSource source;
		source.layers = stored.layers;
		source.format = (size_t) stored.format;
		if ( dtex && stored.dtex ) {
			source.filename = stored.dtex->filename;
			source.extension = "dtex";
			source.offset = stored.dtex->offset;
			source.length = stored.dtex->length;
			source.format = deduceFormat( stored.dtex->format );
			return source;
		}
		if ( !stored.filename.empty() ) {
			source.filename = stored.filename;
			source.extension = limen::io::extension( source.filename );
			source.offset = stored.offset;
			source.length = stored.length;
		}
		return source;
	}

	pod::ImageTexture decodeImage( const Manifest::Image& stored, limen::graph::ImportContext& import, limen::graph::Model& model, const limen::stl::string& key ) {
		pod::ImageTexture entry;
		auto& image = entry.data;
		const ImageSource source = sourceOf( stored );
		if ( source.filename.empty() ) return entry; // dtex only, and this renderer does not draw it
		const limen::stl::string& filename = source.filename;
		const limen::stl::string extension = source.extension;
		const size_t offset = source.offset, length = source.length, format = source.format, layers = source.layers;

		const auto pathOf = [&]( const limen::stl::string& filename ) { return filename.find( "://" ) != limen::stl::string::npos ? filename : limen::io::directory( import.model->uri ) + "/" + filename; }; // a separate material's image is absolute
		limen::stl::string fullPath = pathOf( filename );
	#if !LIMEN_ENV_DREAMCAST // every dreamcast renderer draws dtex
		if ( extension == "dtex" ) { // the full image, for a renderer that does not draw dtex
			const ImageSource full = sourceOf( stored, false );
			if ( !full.filename.empty() ) { entry.full = { pathOf( full.filename ), full.offset, full.length }; entry.fullFormat = full.format; }
		}
	#endif
		model.streams.images[key] = { fullPath, offset, length };

		bool deferred = DEFERRED(import.streams.textures);
		if ( !deferred ) {
			size_t readLen = length > 0 ? length : limen::io::size( fullPath );
			if ( readLen > 0 ) {
				limen::asset::read( import.reads, fullPath, offset, readLen, [&import, key, extension, layers]( limen::stl::vector<uint8_t>&& buffer ) {
					auto& image = limen::graph::ofHolder<limen::graph::Resources>( import ).images[key].data;
				
					limen::image::open( image, buffer, extension, false );
					limen::image::layers( image, layers );
				} );
			}
		}

		image.filename = fullPath;
		image.format = format;

		return entry;
	}

	pod::Animation decodeAnimation( const Manifest::Animation& stored, limen::graph::ImportContext& import, limen::graph::Model& model, const limen::stl::string& animName ) {
		pod::Animation animation = {};
		animation.name = stored.name;
		animation.start = stored.start;
		animation.end = stored.end;
		animation.grid = stored.grid; animation.additive = stored.additive; animation.local = stored.local; animation.weights = stored.weights; animation.layers = stored.layers;
		animation.motion = stored.motion;

		limen::stl::string binPath = "";
		if ( !stored.buffer.empty() ) {
			binPath = limen::io::directory(import.model->uri) + "/" + stored.buffer;
		}

		auto& animStream = model.streams.animations[animName];

		bool deferred = DEFERRED(import.streams.animations);
		for ( const auto& value : stored.samplers ) {
			auto& sampler = animation.samplers.emplace_back();
			sampler.interpolator = value.interpolator;

			size_t inputsCount = value.inputs.count;
			size_t inputsOffset = value.inputs.offset;
			size_t inputsLen = value.inputs.length;

			size_t outputsCount = value.outputs.count;
			size_t outputsOffset = value.outputs.offset;
			size_t outputsLen = value.outputs.length;

			pod::AnimationStream::SamplerStream sStream;
			sStream.inputs = { binPath, inputsOffset, inputsLen };
			sStream.outputs = { binPath, outputsOffset, outputsLen };
			animStream.samplers.emplace_back(sStream);
			
			if ( !deferred ) {
				if ( inputsLen > 0 ) {
					sampler.inputs.resize(inputsCount);
					limen::asset::read( import.reads, binPath, inputsOffset, inputsLen, (uint8_t*)(sampler.inputs.data()) );
				}
				if ( outputsLen > 0 ) {
					sampler.outputs.resize(outputsCount);
					limen::asset::read( import.reads, binPath, outputsOffset, outputsLen, (uint8_t*)(sampler.outputs.data()) );
				}
			}
		}

		for ( const auto& value : stored.channels ) {
			auto& channel = animation.channels.emplace_back();
			channel.path = value.path;
			channel.node = value.node;
			channel.sampler = value.sampler;
		}

		return animation;
	}

	pod::Skin decodeSkin( const Manifest::Skin& stored, limen::graph::ImportContext& import, limen::graph::Model& model, const limen::stl::string& skinName ) {
		pod::Skin skin;

		skin.name = stored.name;
		skin.joints.assign( stored.joints.begin(), stored.joints.end() );
		skin.posed = stored.posed;

		if ( !stored.inverseBindMatrices.buffer.empty() ) {
			const auto& matrices = stored.inverseBindMatrices;
			size_t count = matrices.count;
			size_t offset = matrices.offset;
			size_t length = matrices.length;
			limen::stl::string binPath = limen::io::directory(import.model->uri) + "/" + matrices.buffer;

			auto& skinStream = model.streams.skins[skinName];
			skinStream.inverseBindMatrices = { binPath, offset, length };

			// read even when streamed: nothing streams them in later, and the first pose needs them
			if ( length > 0 ) {
				skin.inverseBindMatrices.resize(count);
				limen::asset::read( import.reads, binPath, offset, length, (uint8_t*)(skin.inverseBindMatrices.data()) );
			}
		}

		return skin;
	}

	// whole: read now even when the graph streams, for a collider
	void decodeMesh( const Manifest::Strip& stored, limen::graph::ImportContext& import, limen::graph::Model& model, const limen::stl::string& meshName, limen::Mesh& mesh, bool whole = false ) {
		const auto input = [&]( const Manifest::Input& from, limen::Mesh::Input& into ) {
			into.attributes.reserve( from.attributes.size() );
			into.count = from.count;
			into.first = from.first;
			into.size = from.size;
			into.offset = from.offset;
			for ( const auto& value : from.attributes ) {
				auto& attribute = into.attributes.emplace_back();
				const auto& descriptor = value.descriptor;
				attribute.descriptor.offset = descriptor.offset;
				attribute.descriptor.size = descriptor.size;
				attribute.descriptor.format = (limen::renderer::enums::Format::type_t) descriptor.format;
				attribute.descriptor.name = descriptor.name;
				attribute.descriptor.type = (limen::renderer::enums::Type::type_t) descriptor.type;
				attribute.descriptor.components = descriptor.components;
				if ( descriptor.quantization ) {
					limen::renderer::AttributeDescriptor::Quantization q;
					for ( size_t i = 0; i < 4 && i < descriptor.quantization->scale.size(); ++i ) q.scale[i] = descriptor.quantization->scale[i];
					for ( size_t i = 0; i < 4 && i < descriptor.quantization->offset.size(); ++i ) q.offset[i] = descriptor.quantization->offset[i];
					attribute.descriptor.quantization = limen::renderer::AttributeDescriptor::intern( q );
				}
				if ( descriptor.encoding == "octahedral" ) attribute.descriptor.encoding = limen::renderer::AttributeDescriptor::Encoding::OCTAHEDRAL;
				attribute.buffer = value.buffer;
				attribute.offset = value.offset;
				attribute.stride = value.stride;
				attribute.length = value.length;
			}
		};
		input( stored.inputs.vertex, mesh.vertex );
		input( stored.inputs.index, mesh.index );
		input( stored.inputs.instance, mesh.instance );
		input( stored.inputs.indirect, mesh.indirect );
		mesh.topology = stored.topology == "strip" ? limen::mesh::Topology::STRIP : limen::mesh::Topology::TRIANGLES;

		auto& meshStream = model.streams.meshes[meshName];

		mesh.buffers.reserve( stored.buffers.size() );
		bool deferred = !whole && DEFERRED(import.streams.enabled);

		for ( const auto& value : stored.buffers ) {
			limen::stl::string fullPath = limen::io::directory( import.model->uri ) + "/" + value.filename;

			mesh.buffers.emplace_back();
			meshStream.buffers.emplace_back(pod::StreamRegion{ fullPath, value.offset, value.length });
		}

		// what a stored mesh says of its buffers is a file's: an attribute in no buffer of it, or past the end of its own, is none of it (no mesh)
		const auto fits = [&]( const limen::Mesh::Input& input ) {
			for ( const auto& attr : input.attributes ) {
				if ( attr.buffer < 0 || (size_t) attr.buffer >= meshStream.buffers.size() ) return false;
				const size_t length = meshStream.buffers[attr.buffer].length;
				const size_t last = input.first + input.count;
				if ( length && last && attr.offset + attr.stride * ( last - 1 ) + attr.descriptor.size > length ) return false;
			}
			return true;
		};
		if ( !fits( mesh.vertex ) || !fits( mesh.index ) || !fits( mesh.instance ) || !fits( mesh.indirect ) ) {
			LIMEN_MSG_ERROR( "Graph: {}: the mesh {} reads past its buffers: left empty", import.model->uri, meshName );
			mesh = limen::Mesh{};
			return;
		}

		auto queue = [&]( auto& attributes ) {
			for ( auto& attr : attributes ) {
				if ( !mesh.buffers[attr.buffer].empty() ) continue;

				auto region = meshStream.buffers[attr.buffer];
				if ( region.length == 0 ) continue;

				mesh.buffers[attr.buffer].resize(region.length);
				limen::asset::read( import.reads, region.filename, region.offset, region.length, mesh.buffers[attr.buffer].data() );
			}
		};

		queue( mesh.indirect.attributes );
		if ( !deferred ) {
			queue( mesh.instance.attributes );
			queue( mesh.vertex.attributes );
			queue( mesh.index.attributes );
		}

		mesh.updateDescriptor();
	}

	void decodeBvh( const Manifest::Range& stored, limen::graph::ImportContext& import, limen::graph::Model& model, const limen::stl::string& key, pod::BVH& bvh ) {
		auto& bvhStream = model.streams.bvhs[key];

		const limen::stl::string& filename = stored.filename;
		size_t offset = stored.offset;
		size_t length = stored.length;

		limen::stl::string fullPath = limen::io::directory( import.model->uri ) + "/" + filename;
		bvhStream.buffer = pod::StreamRegion{ fullPath, offset, length };

		bool deferred = DEFERRED(import.streams.enabled);
		if ( !deferred ) {
			size_t readLen = length > 0 ? length : limen::io::size( fullPath );
			if ( readLen > 0 ) {
				limen::asset::read( import.reads, fullPath, offset, readLen, [&import, key]( limen::stl::vector<uint8_t>&& buffer ) {
					auto& bvh = limen::graph::ofHolder<limen::graph::Resources>( import ).bvhs[key];
					auto res = limen::bvh::deserialize( bvh, buffer );
				} );
			}
		}
	}

	std::shared_ptr<const limen::description::Description> ownerOf( const Manifest& manifest, const limen::description::Description* description ) {
		if ( !description ) return nullptr;
		for ( const auto& owned : manifest.descriptions ) if ( owned.get() == description ) return owned;
		return std::make_shared<const limen::description::Description>( *description ); // (not one of the manifest's own)
	}
	pod::Node decodeNode( const Manifest& manifest, const Manifest::Node& stored, limen::graph::Model& model ) {
		pod::Node node = pod::Node{
			.parent = stored.parent,
			.mesh = stored.mesh,
			.skin = stored.skin,
		};
		if ( stored.description ) {
			model.descriptions.emplace_back( ownerOf( manifest, stored.description ) );
			node.description = model.descriptions.back().get();
		}
		node.children.assign( stored.children.begin(), stored.children.end() );
		return node;
	}
}

void graphdetail::decodeSkins( const limen::stl::vector<limen::graph::Manifest::Skin>& skins, limen::graph::ImportContext& import, limen::graph::Model& model, const Keyed& keyed ) {
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
	model.skins.reserve( skins.size() );
	resources.skins.reserve( skins.size() );

	for ( const auto& value : skins ) {
		auto name = keyed( value.name );
		if ( resources.skins.map.count( name ) == 0 ) resources.skins[name] = decodeSkin( value, import, model, name );
		model.skins.emplace_back(name);
	}
}

// material size in caches from before transmission, ior and thickness
static constexpr size_t LEGACY_MATERIAL_SIZE = 80;
static_assert( sizeof(pod::Material) >= LEGACY_MATERIAL_SIZE && offsetof(pod::Material, factorTransmission) == LEGACY_MATERIAL_SIZE, "what a material has after the fields of the cache before it is what the reader leaves as the defaults" );
limen::stl::vector<pod::Material> limen::graph::unpackMaterials( const uint8_t* data, size_t bytes, size_t count ) {
	limen::stl::vector<pod::Material> materials;
	if ( count == 0 || bytes / count < LEGACY_MATERIAL_SIZE ) return materials;
	const size_t stride = bytes / count;
	materials.resize( count );
	for ( size_t i = 0; i < count; ++i ) std::memcpy( &materials[i], data + i * stride, std::min( stride, sizeof(pod::Material) ) );
	return materials;
}

// graph readers by file name, else extension; anything else is read as a saved graph
namespace {
	// a key's readers in the order registered: the last reads (an addon's over the engine's), the one before it again once it goes
	struct Reader {
		uint64_t owner = 0; // the init service that registered it (0: the engine)
		limen::graph::reader_t read;
	};
	limen::stl::unordered_map<limen::stl::string, limen::stl::vector<Reader>>& readers() {
		static limen::stl::unordered_map<limen::stl::string, limen::stl::vector<Reader>> map;
		return map;
	}
	const limen::graph::reader_t* readerOf( const limen::stl::string& key ) {
		auto it = ::readers().find( key );
		return it != ::readers().end() && !it->second.empty() ? &it->second.back().read : NULL;
	}
	void readExport( limen::graph::ImportContext& import, const limen::stl::string& filename );

	// what of a saved graph streams; auto: where the renderer streams, none with no radius
	void readAsSaved( limen::graph::ImportContext& import ) {
		auto& stream = import.streams;
		const auto& settings = import.importer.stream;
		stream.enabled = settings.enabled == limen::property::Toggle::AUTO ? limen::renderer::caps().streams : settings.enabled == limen::property::Toggle::ON;
		if ( stream.enabled && settings.radius <= 0.0f ) stream.enabled = false;

		stream.textures = stream.enabled && settings.textures;
		stream.texturesPerReload = settings.texturesPerReload;
		stream.detail = stream.textures && settings.detail;
		stream.detailPerReload = settings.detailPerReload;
		stream.animations = stream.enabled && settings.animations;
		stream.every = settings.every;
	}

	// the holder of the registry a load shares with other graphs: the scene, or the store it was given; null when it reads into a store of its own
	limen::Component* sharedIn( limen::graph::ImportContext& import, const limen::graph::Importer& importer ) {
		if ( importer.ownStore ) return import.store.get();
		return import.store ? NULL : &limen::graph::holderOf( import );
	}
	// a model's share key in a registry: file and mtime, root folder, importer and exporter tables, the renderer caps that pick its read form, scene lightmaps
	limen::stl::string sharedAs( const limen::graph::ImportContext& import, const limen::graph::Importer& importer, const limen::stl::string& filename ) {
		limen::graph::Exporter exporter;
		limen::description::load( limen::graph::layersOf( import ), limen::graph::exporterTable(), &exporter );
		const auto& caps = limen::renderer::caps();
		limen::stl::vector<uint8_t> bytes;
		limen::stl::writer out( bytes );
		out.string( filename );
		out.varint( limen::io::mtime( filename ) );
		out.string( import.root );
		limen::property::packAll( limen::graph::Importer::properties(), &importer, out );
		for ( const auto& settings : limen::graph::registeredImporterSettings() ) settings.key( import, out ); // (the importers' own)
		limen::property::packAll( limen::graph::Exporter::ofExport(), &exporter, out );
		for ( const bool bit : { caps.strips, caps.minified, caps.dtex, caps.streams, import.sceneLightmaps } ) out.u8( bit );
		return limen::stl::string( bytes.begin(), bytes.end() );
	}
	// reuses a model the registry already built under that key; its importer is read again, its parts stream as its builder's did
	bool take( limen::graph::ImportContext& import, limen::graph::Resources& resources, const limen::stl::string& as, const limen::stl::string& filename ) {
		std::shared_ptr<const limen::graph::Model> model;
		{
			std::lock_guard<std::mutex> lock( *resources.mutex );
			const auto found = resources.shared.models.find( as );
			if ( found == resources.shared.models.end() ) return false;
			model = found->second.lock();
			// rebuilt when its builder's token tagged resources or one of its names was released
			if ( !model || !model->built || model->tagged || !graphdetail::holds( resources, *model ) ) return false;
		}
		import.model = std::move( model ); // published: never changed again
		import.taken = true;
		const auto layers = limen::graph::layersOf( import );
		import.importer = {};
		limen::description::load( layers, limen::graph::importerTable(), &import.importer );
		if ( import.model->saved ) ::readAsSaved( import );
		else {
			import.exporter = {};
			limen::description::load( layers, limen::graph::exporterTable(), &import.exporter );
			graphdetail::unstreamed( import.streams );
		}
		LIMEN_MSG_DEBUG_IN( Graph, "{}: its model taken as built ({} nodes)", filename, import.model->nodes.size() );
		return true;
	}
}
bool limen::graph::registerReader( const limen::stl::vector<limen::stl::string>& keys, const limen::graph::reader_t& read ) {
	const uint64_t owner = limen::init::current().id;
	for ( auto& key : keys ) {
		auto& list = ::readers()[limen::string::lowercase( key )];
		auto it = std::find_if( list.begin(), list.end(), [&]( const Reader& r ){ return r.owner == owner; } );
		if ( it != list.end() ) it->read = read;
		else list.emplace_back( Reader{ owner, read } );
	}
	// the loader thread stages an instance off-scene; its entity takes it on the main thread in limen::graph::enter
	return limen::asset::registerLoader( keys, limen::asset::Loader{ limen::asset::Type::GRAPH, TYPE_HASH(limen::graph::Staged), []( limen::asset::Payload& payload ) {
		auto staged = std::make_shared<limen::graph::Staged>();
		staged->import.layers = payload.layers;
		staged->import.root = payload.root;
		staged->import.uri = payload.parentUri;
		staged->import.sceneLightmaps = payload.sceneLightmaps;
		limen::graph::stage( *staged, payload.filename );
		payload.product = std::move( staged );
		return true;
	} } );
}
bool limen::graph::unregisterReader( const limen::stl::vector<limen::stl::string>& keys ) {
	const uint64_t owner = limen::init::current().id;
	bool removed = false;
	for ( auto& key : keys ) {
		auto& map = ::readers();
		auto it = map.find( limen::string::lowercase( key ) );
		if ( it == map.end() ) continue;
		auto& list = it->second;
		// the caller's own; else the last
		auto at = std::find_if( list.rbegin(), list.rend(), [&]( const Reader& r ){ return r.owner == owner; } );
		if ( at == list.rend() ) at = list.rbegin();
		if ( at != list.rend() ) { list.erase( std::next( at ).base() ); removed = true; }
		if ( list.empty() ) map.erase( it );
	}
	if ( removed ) limen::asset::unregisterLoader( keys, TYPE_HASH( limen::graph::Staged ) );
	return removed;
}
namespace {
	limen::stl::unordered_map<limen::stl::string, limen::graph::ragdoll_t>& ragdolls() {
		static limen::stl::unordered_map<limen::stl::string, limen::graph::ragdoll_t> map;
		return map;
	}
}
bool limen::graph::registerRagdoll( const limen::stl::vector<limen::stl::string>& extensions, const limen::graph::ragdoll_t& ragdoll ) {
	for ( auto& extension : extensions ) ::ragdolls()[limen::string::lowercase( extension )] = ragdoll;
	return true;
}
bool limen::graph::unregisterRagdoll( const limen::stl::vector<limen::stl::string>& extensions ) {
	bool removed = false;
	for ( auto& extension : extensions ) removed |= ::ragdolls().erase( limen::string::lowercase( extension ) ) > 0;
	return removed;
}
bool limen::graph::ragdoll( const limen::stl::string& model ) {
	const auto found = ::ragdolls().find( limen::string::lowercase( limen::io::extension( model ) ) );
	return found != ::ragdolls().end() && found->second( model );
}
void limen::graph::load( limen::graph::ImportContext& import, const limen::stl::string& filename ) {
	limen::graph::Importer importer;
	limen::description::load( limen::graph::layersOf( import ), limen::graph::importerTable(), &importer );
	auto* holder = ::sharedIn( import, importer );
	auto* resources = holder ? &holder->getComponent<limen::graph::Resources>() : NULL;
	import.sharedAs = resources ? ::sharedAs( import, importer, filename ) : limen::stl::string();
	import.taken = false;
	if ( resources && ::take( import, *resources, import.sharedAs, filename ) ) return;

	const limen::stl::string basename = limen::string::lowercase( limen::io::uncompressed( limen::io::filename( filename ) ) );
	const auto* read = ::readerOf( basename );
	if ( !read ) read = ::readerOf( limen::string::lowercase( limen::io::extension( filename ) ) );
	if ( read ) (*read)( import, filename );
	else ::readExport( import, filename );
	// shared under sharedAs once built, in limen::graph::enter
}
// a graph saved by the exporter
static limen::init::Registration graphExportReader( []{
	limen::graph::registerReader( { "graph.json", "graph.bson", "graph.cbor", "graph.msgpack", "graph.ubjson", "graph.bjdata", "graph.toml" }, ::readExport );
} );
// one image of a saved graph, `graph.json#image/<name>`; registered after the graph reader so an unselected load stays a graph
static limen::init::Registration graphExportImageLoader( []{
	limen::asset::registerLoader<pod::Image>( limen::asset::Type::IMAGE, { "graph.json", "graph.bson", "graph.cbor", "graph.msgpack", "graph.ubjson", "graph.bjdata", "graph.toml" }, []( pod::Image& image, limen::asset::Payload& payload ) {
		if ( !payload.selector.starts_with( "image/" ) ) return false;
		const limen::stl::string name = payload.selector.substr( 6 );
		limen::graph::Manifest manifest;
		limen::graph::readManifest( payload.filename, manifest );
		const auto found = std::find_if( manifest.images.begin(), manifest.images.end(), [&]( const Manifest::Image& image ) { return image.name == name; } );
		if ( found == manifest.images.end() ) return false;
		const auto source = ::sourceOf( *found );
		if ( source.filename.empty() ) return false;
		limen::stl::vector<uint8_t> buffer;
		const limen::stl::string path = source.filename.find( "://" ) != limen::stl::string::npos ? source.filename : limen::io::directory( payload.filename ) + "/" + source.filename;
		const size_t length = source.length > 0 ? source.length : limen::io::size( path );
		if ( length == 0 || !limen::io::readAsBuffer( buffer, path, source.offset, length ) ) return false;
		limen::image::open( image, buffer, source.extension, false );
		limen::image::layers( image, source.layers );
		image.filename = path;
		image.format = source.format;
		return !image.pixels.empty();
	} );
} );
// renderer swap: minified meshes read whole again; a streamed-out one is left to stream in with the whole regions
size_t limen::graph::readMeshesAgain( limen::Object& root ) {
	if ( !limen::graph::modelOf( root ).minified || limen::renderer::caps().minified ) return 0;
	const auto folder = root.getComponent<limen::ObjectBehavior::State>().system.root;
	limen::graph::Manifest manifest;
	limen::graph::readManifest( limen::graph::modelOf( root ).uri, manifest, folder );
	const auto keyed = ::keyedBy( manifest, limen::graph::modelOf( root ).key );
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
	const auto& residency = limen::graph::ofHolder<limen::graph::Residency>( root );
	auto& model = limen::graph::ownModel( root );
	// read as the import did, from the same folder and streams
	limen::graph::ImportContext again;
	again.model = limen::graph::instanceOf( root )->model;
	again.root = folder;
	const bool streamed = limen::graph::streamsOf( root ).enabled;
	size_t read = 0;
	for ( const auto& value : manifest.meshes ) {
		const auto name = keyed( value.name );
		auto found = resources.meshes.map.find( name );
		if ( found == resources.meshes.map.end() ) continue;
		found->second.destroy();
		found->second = limen::Mesh{};
		model.streams.meshes[name] = {};
		again.streams.enabled = streamed && residency.meshes.count( name ) > 0; // not resident: left to stream in
		decodeMesh( value, again, model, name, found->second );
		++read;
	}
	limen::asset::processIO( again.reads, false, true );
	model.minified = false;
	LIMEN_MSG_DEBUG_IN( Graph, "{}: {} meshes read whole again (they were minified)", model.uri, read );
	return read;
}
bool limen::graph::readFull( const pod::ImageTexture& entry, pod::Image& image ) {
	const auto& full = entry.full;
	if ( full.filename.empty() ) return false;
	limen::stl::vector<uint8_t> buffer;
	const size_t length = full.length > 0 ? full.length : limen::io::size( full.filename );
	if ( length == 0 || !limen::io::readAsBuffer( buffer, full.filename, full.offset, length ) ) { LIMEN_MSG_ERROR( "{} cannot be read (the image {} is of)", full.filename, entry.data.filename ); return false; }
	if ( !limen::image::open( image, buffer, limen::io::extension( full.filename ), false ) ) return false;
	limen::image::layers( image, std::max<size_t>( 1, entry.data.layers ) );
	image.filename = full.filename;
	image.format = entry.fullFormat;
	return true;
}
// renderer swap: dtex images read as full images again; a streamed-out one when it streams in
size_t limen::graph::readImagesAgain( limen::Object& root ) {
	if ( limen::renderer::caps().dtex ) return 0;
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
	auto& model = limen::graph::ownModel( root );
	size_t read = 0;
	for ( const auto& key : model.images ) {
		auto found = resources.images.map.find( key );
		if ( found == resources.images.map.end() || found->second.full.filename.empty() ) continue;
		auto& entry = found->second;
		if ( auto stream = model.streams.images.find( key ); stream != model.streams.images.end() ) stream->second.buffer = entry.full;
		if ( !entry.data.pixels.empty() ) {
			pod::Image full;
			if ( limen::graph::readFull( entry, full ) ) { entry.data = std::move( full ); ++read; }
		} else {
			entry.data.filename = entry.full.filename;
			entry.data.format = entry.fullFormat;
		}
		entry.full = {};
		entry.fullFormat = 0;
	}
	if ( read ) LIMEN_MSG_DEBUG_IN( Graph, "{}: {} images read as themselves again (they were the Dreamcast's)", model.uri, read );
	return read;
}
namespace {
void readExport( limen::graph::ImportContext& import, const limen::stl::string& filename ) {
	const limen::stl::string directory = limen::io::directory( filename ) + "/";
	limen::graph::Manifest manifest;
	LIMEN_DEBUG_TIMER_MULTITRACE_START("Reading {}", filename);
	bool refused = false;
	limen::graph::readManifest( filename, manifest, import.root, &refused );
	limen::graph::ownModel( import ).uri = filename;
	// an older form readManifest refused: reading it would lose its import description, so nothing is built or baked
	if ( refused ) {
		auto& model = limen::graph::ownModel( import );
		model.lightmaps.bakeable = false;
		model.built = true;
		return;
	}
	// taken before the tasks start: each fills one of its lists
	auto& model = limen::graph::ownModel( import );
	model.saved = true;
	model.imported = ownerOf( manifest, manifest.imported );
	import.importer = {};
	limen::description::load( limen::graph::layersOf( import ), limen::graph::importerTable(), &import.importer );
	model.key = import.importer.key;
	// its meshes' minified variant where the renderer reads them so and the export says it carries it (its import's `renderer.minified`, as
	// limen::pack::strip reads it): a loading entity's say cannot ask a pack for what stripping left out
	bool minified = true;
	if ( model.imported ) {
		auto layers = model.imported->chain();
		std::reverse( layers.begin(), layers.end() );
		limen::description::read( layers, "graph.renderer.minified", minified );
	}
	model.minified = limen::renderer::caps().minified && minified;

#if LIMEN_GRAPH_LOAD_MULTITHREAD
	auto tasks = limen::thread::schedule(true);
#else
	auto tasks = limen::thread::schedule(false);
#endif

	// read into its own store, merged into the scene's on enter; components created before the tasks write into them
	auto& store = limen::graph::storeOf( import );
	auto& resources = store.getComponent<limen::graph::Resources>();
	auto& probes = store.getComponent<pod::AmbientProbes>();
	auto& layers = store.getComponent<pod::LightLayers>();
	auto& surfaced = store.getComponent<limen::sound::Surfaces>().byMaterial; // each material's surface


	::readAsSaved( import );
	const auto keyed = ::keyedBy( manifest, model.key );

	limen::stl::vector<limen::stl::string> meshesToMinify;
	// a strip renderer reads a mesh's strip indices and draw commands over its vertices, and the strips' BVH
	const bool preferStrips = limen::renderer::caps().strips && import.importer.strips;
	tasks.queue([&]{
		LIMEN_DEBUG_TIMER_MULTITRACE("Reading material information...");
		const auto& node = manifest.materials;
		if ( !node.buffer.empty() ) {
			const limen::stl::string& binName = node.buffer;
			limen::stl::vector<uint8_t> ioBuf;

			if (limen::io::readAsBuffer(ioBuf, directory + binName)) {
				const auto& names = node.names;

				model.materials.reserve(names.size());
				resources.materials.reserve(names.size());

				const auto materials = limen::graph::unpackMaterials( ioBuf.data(), ioBuf.size(), names.size() );
				if ( materials.size() != names.size() ) LIMEN_MSG_WARNING("The materials of {} are not whole", directory);
				const auto& surfaces = node.surfaces;
				for (size_t i = 0; i < materials.size(); ++i) {
					auto name = keyed( names[i] );
					resources.materials[name] = materials[i];
					if ( i < surfaces.size() && !surfaces[i].empty() ) surfaced[name] = surfaces[i];
					model.materials.emplace_back(name);
				}
			}
		}
		LIMEN_DEBUG_TIMER_MULTITRACE("Read material information");
	});

	tasks.queue([&]{
		LIMEN_DEBUG_TIMER_MULTITRACE("Reading texture information...");
		const auto& node = manifest.textures;
		if ( !node.buffer.empty() ) {
			const limen::stl::string& binName = node.buffer;
			limen::stl::vector<uint8_t> ioBuf;

			if (limen::io::readAsBuffer(ioBuf, directory + binName)) {
				pod::Texture* rawTextures = reinterpret_cast<pod::Texture*>(ioBuf.data());
				const auto& names = node.names;

				model.textures.reserve(names.size());
				resources.textures.reserve(names.size());

				for (size_t i = 0; i < names.size(); ++i) {
					auto name = keyed( names[i] );
					resources.textures[name] = rawTextures[i];
					model.textures.emplace_back(name);
				}
			}
		}
		LIMEN_DEBUG_TIMER_MULTITRACE("Read texture information");
	});

	tasks.queue([&]{
		const auto& node = manifest.ambientProbes;
		if ( !node.buffer.empty() ) {
			limen::stl::vector<uint8_t> blob;
			if ( limen::io::readAsBuffer( blob, directory + node.buffer ) ) {
				if ( !limen::graph::unpackAmbientProbes( blob, probes, limen::graph::tokenOf( import ) ) ) LIMEN_MSG_WARNING("The ambient probes of {} are not whole", directory);
			}
		}
	});
	tasks.queue([&]{
		const auto& node = manifest.lightLayers;
		if ( !node.buffer.empty() ) {
			limen::stl::vector<uint8_t> blob;
			if ( limen::io::readAsBuffer( blob, directory + node.buffer ) ) {
				if ( limen::lightmap::unpack( node, blob, keyed, layers ) ) {
					LIMEN_MSG_INFO("Lightmaps with lights that change, from {}: {} atlases, {:.1f} KiB", directory, layers.atlases.size(), layers.bytes() / 1024.0);
				} else {
					LIMEN_MSG_WARNING("The light layers of {} are not whole: the lightmaps stay as they were saved", directory);
				}
			}
		}
	});
	tasks.queue([&]{
		LIMEN_DEBUG_TIMER_MULTITRACE("Reading primitives...");

		limen::stl::string binName = "primitives.bin";
		limen::stl::vector<uint8_t> ioBuf;
		pod::Primitive* allPrimitives = nullptr;

		auto count = manifest.primitives.size();
		if ( count && limen::io::readAsBuffer(ioBuf, directory + binName) ) {
			allPrimitives = reinterpret_cast<pod::Primitive*>(ioBuf.data());
		}

		resources.primitives.reserve( count );

		// each mesh's draws, under its name
		for ( const auto& value : manifest.primitives ) {
			auto name = keyed( value.name );

			if ( allPrimitives ) {
				size_t startIndex = value.offset / sizeof(pod::Primitive);
				resources.primitives[name].assign(&allPrimitives[startIndex], &allPrimitives[startIndex + value.count]);
			} else {
				LIMEN_MSG_WARNING("Primitive '{}' missing binary data: {} not read", name, binName);
			}
		}
		LIMEN_DEBUG_TIMER_MULTITRACE("Read primitives.");
	});

	tasks.queue([&]{
		LIMEN_DEBUG_TIMER_MULTITRACE("Reading images...");
		auto count = manifest.images.size();
		model.images.reserve( count );
		resources.images.reserve( count );

		for ( const auto& value : manifest.images ) {
			// a separate material's image: under its material reader's key, shared by every graph that uses it
			auto name = !value.key.empty() ? value.key : keyed( value.name );

			//LIMEN_DEBUG_TIMER_MULTITRACE("Reading image={}", name);
			auto& entry = resources.images[name] = decodeImage( value, import, model, name );
			if ( value.cube ) entry.kind = limen::renderer::TextureKind::CUBE;
			entry.lightmap = value.lightmap;
			entry.desc.address = value.address;
			entry.filter = value.filter;
			model.images.emplace_back(name);
		}

		LIMEN_DEBUG_TIMER_MULTITRACE("Read images");
	});

	tasks.queue([&]{
		LIMEN_DEBUG_TIMER_MULTITRACE("Reading meshes...");
		model.meshes.reserve( manifest.meshes.size() );
		resources.meshes.reserve( manifest.meshes.size() );

		const bool preferMinified = model.minified;
		// read whole as its source's are where meshes stream, what reads them as they enter: a skinned mesh (a ragdoll's limbs are fitted to it) and
		// one a body is made of (what lands on it would fall through until it streamed in); never evicted either. Not the world's: its draws stream, what
		// is away from them frozen (limen::WorldRegionBehavior::freezes)
		limen::stl::unordered_set<int32_t> wholes;
		for ( const auto& node : manifest.nodes ) {
			if ( node.mesh < 0 ) continue;
			if ( node.skin >= 0 || ( ::madeOfItsMesh( node ) && node.description->name != "worldspawn" ) ) wholes.insert( node.mesh );
		}

		for ( const auto& value : manifest.meshes ) {
			auto name = keyed( value.name );
			const bool whole = wholes.count( (int32_t) ( &value - manifest.meshes.data() ) ) > 0;

			bool hasMinifiedAsset = value.min.has_value();
			const Manifest::Body& body = ( preferMinified && hasMinifiedAsset ) ? *value.min : value;

			if ( preferStrips && value.strip ) {
				Manifest::Strip stripped = body;
				const auto& strips = *value.strip;
				const int32_t base = (int32_t) stripped.buffers.size();
				stripped.buffers.insert( stripped.buffers.end(), strips.buffers.begin(), strips.buffers.end() );
				stripped.inputs.index = strips.inputs.index;
				stripped.inputs.indirect = strips.inputs.indirect;
				for ( auto* input : { &stripped.inputs.index, &stripped.inputs.indirect } ) for ( auto& attribute : input->attributes ) attribute.buffer += base;
				stripped.topology = "strip";
				decodeMesh( stripped, import, model, name, resources.meshes[name], whole );
			} else decodeMesh( body, import, model, name, resources.meshes[name], whole );
			model.meshes.emplace_back(name);

			if ( preferMinified && !hasMinifiedAsset && !import.streams.enabled )
				meshesToMinify.emplace_back( name );
		}
		// colliders, read whole; in this task since they are registry meshes too
		for ( const auto& value : manifest.colliders ) {
			auto name = keyed( value.name );
			decodeMesh( value, import, model, name, resources.meshes[name], true );
			model.colliders.emplace_back( name );
		}

		LIMEN_DEBUG_TIMER_MULTITRACE("Read meshes");
	});

	tasks.queue([&]{
		LIMEN_DEBUG_TIMER_MULTITRACE("Reading BVHs...");
		resources.bvhs.reserve( manifest.bvhs.size() );
		for ( const auto& value : manifest.bvhs ) {
			auto name = keyed( value.name );
			decodeBvh( preferStrips && value.strip ? *value.strip : (const Manifest::Range&) value, import, model, name, resources.bvhs[name] );
		}

		LIMEN_DEBUG_TIMER_MULTITRACE("Read BVHs");
	});

	tasks.queue([&]{
		LIMEN_DEBUG_TIMER_MULTITRACE("Reading animation information...");
		const auto& animations = manifest.animations;
		if ( !animations.empty() ) {
			resources.animations.reserve( animations.size() );
			for ( const auto& [ saved, value ] : animations ) {
				auto name = keyed( saved );
				resources.animations[name] = decodeAnimation( value, import, model, name );
				model.animations.emplace_back(name);
			}
		}
		// players: their clips by those names
		model.players.reserve( manifest.players.size() );
		for ( const auto& value : manifest.players ) {
			auto& player = model.players.emplace_back();
			player.name = keyed( value.name );
			player.skin = value.skin; player.speed = value.speed; player.time = value.time; player.loop = !value.once;
		}
		LIMEN_DEBUG_TIMER_MULTITRACE("Read animations");
	});

	tasks.queue([&]{
		LIMEN_DEBUG_TIMER_MULTITRACE("Reading skinning information...");
		graphdetail::decodeSkins( manifest.skins, import, model, keyed );
		LIMEN_DEBUG_TIMER_MULTITRACE("Read skins");
	});

	tasks.queue([&]{
		LIMEN_DEBUG_TIMER_MULTITRACE("Reading nodes...");
		model.nodes.reserve( manifest.nodes.size() );
		model.descriptions.reserve( manifest.nodes.size() + 1 );
		for ( const auto& value : manifest.nodes ) model.nodes.emplace_back( decodeNode( manifest, value, model ) );
		model.root = decodeNode( manifest, manifest.root, model );
		LIMEN_DEBUG_TIMER_MULTITRACE("Read nodes");
	});

	LIMEN_DEBUG_TIMER_MULTITRACE("Executing tasks");
	limen::thread::execute( tasks );

	// separate material assets: keyed by path, their images and textures by `<path>#<slot>` so graphs share them; an unreadable one keeps the graph's copy
	{
		const auto& paths = manifest.materials.paths;
		for ( size_t i = 0; i < model.materials.size() && i < paths.size(); ++i ) {
			const auto& path = paths[i];
			if ( path.empty() ) continue;
			pod::Material material;
			if ( !limen::graph::linkMaterial( import, path, material ) ) {
				LIMEN_MSG_WARNING( "material {} is not read: {} cannot be (its copy in {} is used)", model.materials[i], path, filename );
				continue;
			}
			resources.materials.erase( model.materials[i] );
			model.materials[i] = path;
			resources.materials[path] = material;
		}
	}
	LIMEN_DEBUG_TIMER_MULTITRACE("Processing IO");
	limen::asset::processIO( import.reads, false, true );
	// the views depend on draws only read now; a streamed mesh updates again as its buffers arrive
	for ( const auto* names : { &model.meshes, &model.colliders } ) for ( const auto& name : *names ) resources.meshes[name].updateDescriptor();

	// a strip mesh: its primitives' draws and lod 0, which streaming reads indices by, point at the strips
	for ( const auto& name : model.meshes ) {
		auto& mesh = resources.meshes[name];
		if ( mesh.topology != limen::mesh::Topology::STRIP || mesh.indirect.count == 0 || mesh.getBuffer( mesh.indirect ).empty() ) continue;
		const auto* commands = (const pod::DrawCommand*) mesh.getBuffer( mesh.indirect ).data();
		auto& primitives = resources.primitives[name];
		for ( size_t i = 0; i < primitives.size() && i < mesh.indirect.count; ++i ) {
			primitives[i].drawCommand.indices = primitives[i].lod.levels[0].indices = commands[i].indices;
			primitives[i].drawCommand.indexID = primitives[i].lod.levels[0].indexID = commands[i].indexID;
		}
	}

	// process meshes that need to be minified because I can't easily tie it to the callback
	LIMEN_DEBUG_TIMER_MULTITRACE("Processing meshes for minification");
	for ( auto& name : meshesToMinify ) {
		resources.meshes[name].minify( limen::graph::minifyOf( import.importer ) );
	}


	limen::graph::readAmbient( import ); // a bake's probes beside it, when it holds none
	// merged into the scene's in limen::graph::enter

	LIMEN_DEBUG_TIMER_MULTITRACE_END("Loaded graph.");
}
}
bool limen::graph::linkMaterial( limen::graph::ImportContext& import, const limen::stl::string& path, pod::Material& material ) {
	limen::stl::vector<limen::graph::MaterialSlot> slots;
	if ( !limen::graph::readMaterial( path, material, slots ) ) return false;
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
	auto& model = limen::graph::ownModel( import );
	for ( auto& slot : slots ) {
		const auto key = path + "#" + slot.slot;
		auto image = std::find( model.images.begin(), model.images.end(), key );
		if ( image == model.images.end() ) {
			Manifest::Image stored;
			stored.name = key;
			stored.filename = slot.filename;
			if ( !slot.dtex.empty() ) {
				auto& dtex = stored.dtex.emplace();
				dtex.filename = slot.dtex;
				dtex.length = limen::io::size( slot.dtex );
				dtex.format = slot.dtexFormat;
			}
			resources.images[key] = ::decodeImage( stored, import, model, key );
			model.images.emplace_back( key );
			image = model.images.end() - 1;
		}
		auto texture = std::find( model.textures.begin(), model.textures.end(), key );
		if ( texture == model.textures.end() ) {
			pod::Texture created;
			created.index = (int32_t) ( image - model.images.begin() );
			resources.textures[key] = created;
			model.textures.emplace_back( key );
			texture = model.textures.end() - 1;
		}
		material.*slot.index = (int32_t) ( texture - model.textures.begin() );
	}
	return true;
}
