#include <uf/engine/description/description.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/thread/thread.h>
#include <uf/ext/xatlas/xatlas.h>
#include <uf/ext/valve/bsp.h>
#include <uf/ext/valve/mdl.h>
#include <uf/ext/lgs/mis.h>
#include <uf/engine/procgen/town_graph.h>
#include <uf/utils/io/fmt.h>
#include <uf/utils/math/physics/broadphase/bvh.h>

#include "graph_internal.h"

#define UF_GRAPH_LOAD_MULTITHREAD 0

#if UF_ENV_DREAMCAST
	#define UF_DEBUG_TIMER_MULTITRACE_START(...) UF_TIMER_MULTITRACE_START(__VA_ARGS__)
	#define UF_DEBUG_TIMER_MULTITRACE(...) UF_TIMER_MULTITRACE(__VA_ARGS__);
	#define UF_DEBUG_TIMER_MULTITRACE_END(...) UF_TIMER_MULTITRACE_END(__VA_ARGS__)
#else
	#define UF_DEBUG_TIMER_MULTITRACE_START(...)
	#define UF_DEBUG_TIMER_MULTITRACE(...)
	#define UF_DEBUG_TIMER_MULTITRACE_END(...)
#endif

// to force deferred loading
#define DEFERRED(...) __VA_ARGS__

namespace {
	using Manifest = uf::graph::Manifest;

	// a saved name under the reader's key, but one its source left without the key as it is
	graphdetail::Keyed keyedBy( const Manifest& manifest, const uf::stl::string& key ) {
		const auto prefix = key.empty() ? key : key + ":";
		return [prefix, shared = uf::stl::unordered_set<uf::stl::string>( manifest.shared.begin(), manifest.shared.end() )]( const uf::stl::string& name ) { return shared.count( name ) ? name : prefix + name; };
	}

	// a node whose body is made of its mesh, `physics.type` mesh or hull, as its description says
	bool madeOfItsMesh( const Manifest::Node& node ) {
		if ( !node.description ) return false;
		auto layers = node.description->chain();
		std::reverse( layers.begin(), layers.end() );
		const auto type = uf::description::jsonOf( layers, "physics.type" );
		const auto name = type.is_string() ? type.as<uf::stl::string>( "" ) : uf::stl::string();
		return name == "mesh" || name == "hull";
	}

	size_t deduceFormat( const uf::stl::string& format ) {
		if ( format == "ARGB4444" ) return uf::renderer::enums::Format::R4G4B4A4_UNORM_PACK16;
		if ( format == "RGB565" ) return uf::renderer::enums::Format::R5G6B5_UNORM_PACK16;
		return 0;
	}

	// a saved image's file region; the dtex one when it has one and the renderer draws dtex
	struct ImageSource {
		uf::stl::string filename = "", extension = "";
		size_t offset = 0, length = 0, format = 0, layers = 1;
	};
	ImageSource sourceOf( const Manifest::Image& stored, bool dtex = uf::renderer::caps().dtex ) {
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
			source.extension = uf::io::extension( source.filename );
			source.offset = stored.offset;
			source.length = stored.length;
		}
		return source;
	}

	pod::ImageTexture decodeImage( const Manifest::Image& stored, uf::graph::ImportContext& import, uf::graph::Model& model, const uf::stl::string& key ) {
		pod::ImageTexture entry;
		auto& image = entry.data;
		const ImageSource source = sourceOf( stored );
		if ( source.filename.empty() ) return entry; // dtex only, and this renderer does not draw it
		const uf::stl::string& filename = source.filename;
		const uf::stl::string extension = source.extension;
		const size_t offset = source.offset, length = source.length, format = source.format, layers = source.layers;

		const auto pathOf = [&]( const uf::stl::string& filename ) { return filename.find( "://" ) != uf::stl::string::npos ? filename : uf::io::directory( import.model->uri ) + "/" + filename; }; // a separate material's image is absolute
		uf::stl::string fullPath = pathOf( filename );
	#if !UF_ENV_DREAMCAST // every dreamcast renderer draws dtex
		if ( extension == "dtex" ) { // the full image, for a renderer that does not draw dtex
			const ImageSource full = sourceOf( stored, false );
			if ( !full.filename.empty() ) { entry.full = { pathOf( full.filename ), full.offset, full.length }; entry.fullFormat = full.format; }
		}
	#endif
		model.streams.images[key] = { fullPath, offset, length };

		bool deferred = DEFERRED(import.streams.textures);
		if ( !deferred ) {
			size_t readLen = length > 0 ? length : uf::io::size( fullPath );
			if ( readLen > 0 ) {
				uf::asset::read( import.reads, fullPath, offset, readLen, [&import, key, extension, layers]( uf::stl::vector<uint8_t>&& buffer ) {
					auto& image = uf::graph::ofHolder<uf::graph::Resources>( import ).images[key].data;
				
					uf::image::open( image, buffer, extension, false );
					uf::image::layers( image, layers );
				} );
			}
		}

		image.filename = fullPath;
		image.format = format;

		return entry;
	}

	pod::Animation decodeAnimation( const Manifest::Animation& stored, uf::graph::ImportContext& import, uf::graph::Model& model, const uf::stl::string& animName ) {
		pod::Animation animation = {};
		animation.name = stored.name;
		animation.start = stored.start;
		animation.end = stored.end;

		uf::stl::string binPath = "";
		if ( !stored.buffer.empty() ) {
			binPath = uf::io::directory(import.model->uri) + "/" + stored.buffer;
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
					uf::asset::read( import.reads, binPath, inputsOffset, inputsLen, (uint8_t*)(sampler.inputs.data()) );
				}
				if ( outputsLen > 0 ) {
					sampler.outputs.resize(outputsCount);
					uf::asset::read( import.reads, binPath, outputsOffset, outputsLen, (uint8_t*)(sampler.outputs.data()) );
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

	pod::Skin decodeSkin( const Manifest::Skin& stored, uf::graph::ImportContext& import, uf::graph::Model& model, const uf::stl::string& skinName ) {
		pod::Skin skin;

		skin.name = stored.name;
		skin.joints.assign( stored.joints.begin(), stored.joints.end() );
		skin.posed = stored.posed;

		if ( !stored.inverseBindMatrices.buffer.empty() ) {
			const auto& matrices = stored.inverseBindMatrices;
			size_t count = matrices.count;
			size_t offset = matrices.offset;
			size_t length = matrices.length;
			uf::stl::string binPath = uf::io::directory(import.model->uri) + "/" + matrices.buffer;

			auto& skinStream = model.streams.skins[skinName];
			skinStream.inverseBindMatrices = { binPath, offset, length };

			// read even when streamed: nothing streams them in later, and the first pose needs them
			if ( length > 0 ) {
				skin.inverseBindMatrices.resize(count);
				uf::asset::read( import.reads, binPath, offset, length, (uint8_t*)(skin.inverseBindMatrices.data()) );
			}
		}

		return skin;
	}

	// whole: read now even when the graph streams, for a collider
	void decodeMesh( const Manifest::Strip& stored, uf::graph::ImportContext& import, uf::graph::Model& model, const uf::stl::string& meshName, uf::Mesh& mesh, bool whole = false ) {
		const auto input = [&]( const Manifest::Input& from, uf::Mesh::Input& into ) {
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
				attribute.descriptor.format = (uf::renderer::enums::Format::type_t) descriptor.format;
				attribute.descriptor.name = descriptor.name;
				attribute.descriptor.type = (uf::renderer::enums::Type::type_t) descriptor.type;
				attribute.descriptor.components = descriptor.components;
				if ( descriptor.quantization ) {
					uf::renderer::AttributeDescriptor::Quantization q;
					for ( size_t i = 0; i < 4 && i < descriptor.quantization->scale.size(); ++i ) q.scale[i] = descriptor.quantization->scale[i];
					for ( size_t i = 0; i < 4 && i < descriptor.quantization->offset.size(); ++i ) q.offset[i] = descriptor.quantization->offset[i];
					attribute.descriptor.quantization = uf::renderer::AttributeDescriptor::intern( q );
				}
				if ( descriptor.encoding == "octahedral" ) attribute.descriptor.encoding = uf::renderer::AttributeDescriptor::Encoding::OCTAHEDRAL;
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
		mesh.topology = stored.topology == "strip" ? uf::mesh::Topology::STRIP : uf::mesh::Topology::TRIANGLES;

		auto& meshStream = model.streams.meshes[meshName];

		mesh.buffers.reserve( stored.buffers.size() );
		bool deferred = !whole && DEFERRED(import.streams.enabled);

		for ( const auto& value : stored.buffers ) {
			uf::stl::string fullPath = uf::io::directory( import.model->uri ) + "/" + value.filename;

			mesh.buffers.emplace_back();
			meshStream.buffers.emplace_back(pod::StreamRegion{ fullPath, value.offset, value.length });
		}

		auto queue = [&]( auto& attributes ) {
			for ( auto& attr : attributes ) {
				if ( !mesh.buffers[attr.buffer].empty() ) continue;

				auto region = meshStream.buffers[attr.buffer];
				if ( region.length == 0 ) continue;

				mesh.buffers[attr.buffer].resize(region.length);
				uf::asset::read( import.reads, region.filename, region.offset, region.length, mesh.buffers[attr.buffer].data() );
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

	void decodeBvh( const Manifest::Range& stored, uf::graph::ImportContext& import, uf::graph::Model& model, const uf::stl::string& key, pod::BVH& bvh ) {
		auto& bvhStream = model.streams.bvhs[key];

		const uf::stl::string& filename = stored.filename;
		size_t offset = stored.offset;
		size_t length = stored.length;

		uf::stl::string fullPath = uf::io::directory( import.model->uri ) + "/" + filename;
		bvhStream.buffer = pod::StreamRegion{ fullPath, offset, length };

		bool deferred = DEFERRED(import.streams.enabled);
		if ( !deferred ) {
			size_t readLen = length > 0 ? length : uf::io::size( fullPath );
			if ( readLen > 0 ) {
				uf::asset::read( import.reads, fullPath, offset, readLen, [&import, key]( uf::stl::vector<uint8_t>&& buffer ) {
					auto& bvh = uf::graph::ofHolder<uf::graph::Resources>( import ).bvhs[key];
					auto res = uf::bvh::deserialize( bvh, buffer );
				} );
			}
		}
	}

	pod::Node decodeNode( const Manifest::Node& stored, uf::graph::Model& model ) {
		pod::Node node = pod::Node{
			.parent = stored.parent,
			.mesh = stored.mesh,
			.skin = stored.skin,
		};
		if ( stored.description ) {
			model.descriptions.emplace_back( stored.description );
			node.description = model.descriptions.back().get();
		}
		node.children.assign( stored.children.begin(), stored.children.end() );
		return node;
	}
}

void graphdetail::decodeSkins( const uf::stl::vector<uf::graph::Manifest::Skin>& skins, uf::graph::ImportContext& import, uf::graph::Model& model, const Keyed& keyed ) {
	auto& resources = uf::graph::ofHolder<uf::graph::Resources>( import );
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
uf::stl::vector<pod::Material> uf::graph::unpackMaterials( const uint8_t* data, size_t bytes, size_t count ) {
	uf::stl::vector<pod::Material> materials;
	if ( count == 0 || bytes / count < LEGACY_MATERIAL_SIZE ) return materials;
	const size_t stride = bytes / count;
	materials.resize( count );
	for ( size_t i = 0; i < count; ++i ) std::memcpy( &materials[i], data + i * stride, std::min( stride, sizeof(pod::Material) ) );
	return materials;
}

// graph readers by file name, else extension; anything else is read as a saved graph
namespace {
	uf::stl::unordered_map<uf::stl::string, uf::graph::reader_t>& readers() {
		static uf::stl::unordered_map<uf::stl::string, uf::graph::reader_t> map;
		return map;
	}
	void readExport( uf::graph::ImportContext& import, const uf::stl::string& filename );

	// what of a saved graph streams; auto: where the renderer streams, none with no radius
	void readAsSaved( uf::graph::ImportContext& import ) {
		auto& stream = import.streams;
		const auto& settings = import.importer.stream;
		stream.enabled = settings.enabled == uf::property::Toggle::AUTO ? uf::renderer::caps().streams : settings.enabled == uf::property::Toggle::ON;
		if ( stream.enabled && settings.radius <= 0.0f ) stream.enabled = false;

		stream.textures = stream.enabled && settings.textures;
		stream.texturesPerReload = settings.texturesPerReload;
		stream.detail = stream.textures && settings.detail;
		stream.detailPerReload = settings.detailPerReload;
		stream.animations = stream.enabled && settings.animations;
		stream.every = settings.every;
	}

	// the holder of the registry a load shares with other graphs: the scene, or the store it was given; null when it reads into a store of its own
	uf::Component* sharedIn( uf::graph::ImportContext& import, const uf::graph::Importer& importer ) {
		if ( importer.ownStore ) return import.store.get();
		return import.store ? NULL : &uf::graph::holderOf( import );
	}
	// a model's share key in a registry: file and mtime, root folder, importer and exporter tables, the renderer caps that pick its read form, scene lightmaps
	uf::stl::string sharedAs( const uf::graph::ImportContext& import, const uf::graph::Importer& importer, const uf::stl::string& filename ) {
		uf::graph::Exporter exporter;
		uf::description::load( uf::graph::layersOf( import ), uf::graph::exporterTable(), &exporter );
		const auto& caps = uf::renderer::caps();
		uf::stl::vector<uint8_t> bytes;
		uf::stl::writer out( bytes );
		out.string( filename );
		out.varint( uf::io::mtime( filename ) );
		out.string( import.root );
		uf::property::packAll( uf::graph::Importer::properties(), &importer, out );
		uf::property::packAll( uf::graph::Exporter::ofExport(), &exporter, out );
		for ( const bool bit : { caps.strips, caps.minified, caps.dtex, caps.streams, import.sceneLightmaps } ) out.u8( bit );
		return uf::stl::string( bytes.begin(), bytes.end() );
	}
	// reuses a model the registry already built under that key; its importer is read again, its parts stream as its builder's did
	bool take( uf::graph::ImportContext& import, uf::graph::Resources& resources, const uf::stl::string& as, const uf::stl::string& filename ) {
		std::shared_ptr<const uf::graph::Model> model;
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
		const auto layers = uf::graph::layersOf( import );
		import.importer = {};
		uf::description::load( layers, uf::graph::importerTable(), &import.importer );
		if ( import.model->saved ) ::readAsSaved( import );
		else {
			import.exporter = {};
			uf::description::load( layers, uf::graph::exporterTable(), &import.exporter );
			graphdetail::unstreamed( import.streams );
		}
		UF_MSG_DEBUG_IN( Graph, "{}: its model taken as built ({} nodes)", filename, import.model->nodes.size() );
		return true;
	}
}
bool uf::graph::registerReader( const uf::stl::vector<uf::stl::string>& keys, const uf::graph::reader_t& read ) {
	for ( auto& key : keys ) ::readers()[uf::string::lowercase( key )] = read;
	// the loader thread stages an instance off-scene; its entity takes it on the main thread in uf::graph::enter
	return uf::asset::registerLoader( keys, uf::asset::Loader{ uf::asset::Type::GRAPH, TYPE_HASH(uf::graph::Staged), []( uf::asset::Payload& payload ) {
		auto staged = std::make_shared<uf::graph::Staged>();
		staged->import.layers = payload.layers;
		staged->import.root = payload.root;
		staged->import.uri = payload.parentUri;
		staged->import.sceneLightmaps = payload.sceneLightmaps;
		uf::graph::stage( *staged, payload.filename );
		payload.product = std::move( staged );
		return true;
	} } );
}
void uf::graph::load( uf::graph::ImportContext& import, const uf::stl::string& filename ) {
	uf::graph::Importer importer;
	uf::description::load( uf::graph::layersOf( import ), uf::graph::importerTable(), &importer );
	auto* holder = ::sharedIn( import, importer );
	auto* resources = holder ? &holder->getComponent<uf::graph::Resources>() : NULL;
	import.sharedAs = resources ? ::sharedAs( import, importer, filename ) : uf::stl::string();
	import.taken = false;
	if ( resources && ::take( import, *resources, import.sharedAs, filename ) ) return;

	const uf::stl::string basename = uf::string::lowercase( uf::io::uncompressed( uf::io::filename( filename ) ) );
	auto reader = ::readers().find( basename );
	if ( reader == ::readers().end() ) reader = ::readers().find( uf::string::lowercase( uf::io::extension( filename ) ) );
	if ( reader != ::readers().end() ) reader->second( import, filename );
	else ::readExport( import, filename );
	// shared under sharedAs once built, in uf::graph::enter
}
// a graph saved by the exporter
static uf::StaticInitialization graphExportReader( []{
	uf::graph::registerReader( { "graph.json", "graph.bson", "graph.cbor", "graph.msgpack", "graph.ubjson", "graph.bjdata", "graph.toml" }, ::readExport );
} );
// one image of a saved graph, `graph.json#image/<name>`; registered after the graph reader so an unselected load stays a graph
static uf::StaticInitialization graphExportImageLoader( []{
	uf::asset::registerLoader<pod::Image>( uf::asset::Type::IMAGE, { "graph.json", "graph.bson", "graph.cbor", "graph.msgpack", "graph.ubjson", "graph.bjdata", "graph.toml" }, []( pod::Image& image, uf::asset::Payload& payload ) {
		if ( !payload.selector.starts_with( "image/" ) ) return false;
		const uf::stl::string name = payload.selector.substr( 6 );
		uf::graph::Manifest manifest;
		uf::graph::readManifest( payload.filename, manifest );
		const auto found = std::find_if( manifest.images.begin(), manifest.images.end(), [&]( const Manifest::Image& image ) { return image.name == name; } );
		if ( found == manifest.images.end() ) return false;
		const auto source = ::sourceOf( *found );
		if ( source.filename.empty() ) return false;
		uf::stl::vector<uint8_t> buffer;
		const uf::stl::string path = source.filename.find( "://" ) != uf::stl::string::npos ? source.filename : uf::io::directory( payload.filename ) + "/" + source.filename;
		const size_t length = source.length > 0 ? source.length : uf::io::size( path );
		if ( length == 0 || !uf::io::readAsBuffer( buffer, path, source.offset, length ) ) return false;
		uf::image::open( image, buffer, source.extension, false );
		uf::image::layers( image, source.layers );
		image.filename = path;
		image.format = source.format;
		return !image.pixels.empty();
	} );
} );
// renderer swap: minified meshes read whole again; a streamed-out one is left to stream in with the whole regions
size_t uf::graph::readMeshesAgain( uf::Object& root ) {
	if ( !uf::graph::modelOf( root ).minified || uf::renderer::caps().minified ) return 0;
	const auto folder = root.getComponent<uf::ObjectBehavior::Metadata>().system.root;
	uf::graph::Manifest manifest;
	uf::graph::readManifest( uf::graph::modelOf( root ).uri, manifest, folder );
	const auto keyed = ::keyedBy( manifest, uf::graph::modelOf( root ).key );
	auto& resources = uf::graph::ofHolder<uf::graph::Resources>( root );
	const auto& residency = uf::graph::ofHolder<uf::graph::Residency>( root );
	auto& model = uf::graph::ownModel( root );
	// read as the import did, from the same folder and streams
	uf::graph::ImportContext again;
	again.model = uf::graph::instanceOf( root )->model;
	again.root = folder;
	const bool streamed = uf::graph::streamsOf( root ).enabled;
	size_t read = 0;
	for ( const auto& value : manifest.meshes ) {
		const auto name = keyed( value.name );
		auto found = resources.meshes.map.find( name );
		if ( found == resources.meshes.map.end() ) continue;
		found->second.destroy();
		found->second = uf::Mesh{};
		model.streams.meshes[name] = {};
		again.streams.enabled = streamed && residency.meshes.count( name ) > 0; // not resident: left to stream in
		decodeMesh( value, again, model, name, found->second );
		++read;
	}
	uf::asset::processIO( again.reads, false, true );
	model.minified = false;
	UF_MSG_DEBUG_IN( Graph, "{}: {} meshes read whole again (they were minified)", model.uri, read );
	return read;
}
bool uf::graph::readFull( const pod::ImageTexture& entry, pod::Image& image ) {
	const auto& full = entry.full;
	if ( full.filename.empty() ) return false;
	uf::stl::vector<uint8_t> buffer;
	const size_t length = full.length > 0 ? full.length : uf::io::size( full.filename );
	if ( length == 0 || !uf::io::readAsBuffer( buffer, full.filename, full.offset, length ) ) { UF_MSG_ERROR( "{} cannot be read (the image {} is of)", full.filename, entry.data.filename ); return false; }
	if ( !uf::image::open( image, buffer, uf::io::extension( full.filename ), false ) ) return false;
	uf::image::layers( image, std::max<size_t>( 1, entry.data.layers ) );
	image.filename = full.filename;
	image.format = entry.fullFormat;
	return true;
}
// renderer swap: dtex images read as full images again; a streamed-out one when it streams in
size_t uf::graph::readImagesAgain( uf::Object& root ) {
	if ( uf::renderer::caps().dtex ) return 0;
	auto& resources = uf::graph::ofHolder<uf::graph::Resources>( root );
	auto& model = uf::graph::ownModel( root );
	size_t read = 0;
	for ( const auto& key : model.images ) {
		auto found = resources.images.map.find( key );
		if ( found == resources.images.map.end() || found->second.full.filename.empty() ) continue;
		auto& entry = found->second;
		if ( auto stream = model.streams.images.find( key ); stream != model.streams.images.end() ) stream->second.buffer = entry.full;
		if ( !entry.data.pixels.empty() ) {
			pod::Image full;
			if ( uf::graph::readFull( entry, full ) ) { entry.data = std::move( full ); ++read; }
		} else {
			entry.data.filename = entry.full.filename;
			entry.data.format = entry.fullFormat;
		}
		entry.full = {};
		entry.fullFormat = 0;
	}
	if ( read ) UF_MSG_DEBUG_IN( Graph, "{}: {} images read as themselves again (they were the Dreamcast's)", model.uri, read );
	return read;
}
namespace {
void readExport( uf::graph::ImportContext& import, const uf::stl::string& filename ) {
	const uf::stl::string directory = uf::io::directory( filename ) + "/";
	uf::graph::Manifest manifest;
	UF_DEBUG_TIMER_MULTITRACE_START("Reading {}", filename);
	bool refused = false;
	uf::graph::readManifest( filename, manifest, import.root, &refused );
	uf::graph::ownModel( import ).uri = filename;
	// an older form readManifest refused: reading it would lose its import description, so nothing is built or baked
	if ( refused ) {
		auto& model = uf::graph::ownModel( import );
		model.lightmaps.bakeable = false;
		model.built = true;
		return;
	}
	// taken before the tasks start: each fills one of its lists
	auto& model = uf::graph::ownModel( import );
	model.saved = true;
	model.imported = manifest.imported;
	import.importer = {};
	uf::description::load( uf::graph::layersOf( import ), uf::graph::importerTable(), &import.importer );
	model.key = import.importer.key;
	// its meshes' minified variant where the renderer reads them so and the export says it carries it (its import's `renderer.minified`, as
	// uf::pack::strip reads it): a loading entity's say cannot ask a pack for what stripping left out
	bool minified = true;
	if ( model.imported ) {
		auto layers = model.imported->chain();
		std::reverse( layers.begin(), layers.end() );
		uf::description::read( layers, "graph.renderer.minified", minified );
	}
	model.minified = uf::renderer::caps().minified && minified;

#if UF_GRAPH_LOAD_MULTITHREAD
	auto tasks = uf::thread::schedule(true);
#else
	auto tasks = uf::thread::schedule(false);
#endif

	// read into its own store, merged into the scene's on enter; components created before the tasks write into them
	auto& store = uf::graph::storeOf( import );
	auto& resources = store.getComponent<uf::graph::Resources>();
	auto& probes = store.getComponent<pod::AmbientProbes>();
	auto& layers = store.getComponent<pod::LightLayers>();
	auto& surfaced = store.getComponent<uf::sound::Surfaces>().byMaterial; // each material's surface


	::readAsSaved( import );
	const auto keyed = ::keyedBy( manifest, model.key );

	uf::stl::vector<uf::stl::string> meshesToMinify;
	// a strip renderer reads a mesh's strip indices and draw commands over its vertices, and the strips' BVH
	const bool preferStrips = uf::renderer::caps().strips && import.importer.strips;
	tasks.queue([&]{
		UF_DEBUG_TIMER_MULTITRACE("Reading material information...");
		const auto& node = manifest.materials;
		if ( !node.buffer.empty() ) {
			const uf::stl::string& binName = node.buffer;
			uf::stl::vector<uint8_t> ioBuf;

			if (uf::io::readAsBuffer(ioBuf, directory + binName)) {
				const auto& names = node.names;

				model.materials.reserve(names.size());
				resources.materials.reserve(names.size());

				const auto materials = uf::graph::unpackMaterials( ioBuf.data(), ioBuf.size(), names.size() );
				if ( materials.size() != names.size() ) UF_MSG_WARNING("The materials of {} are not whole", directory);
				const auto& surfaces = node.surfaces;
				for (size_t i = 0; i < materials.size(); ++i) {
					auto name = keyed( names[i] );
					resources.materials[name] = materials[i];
					if ( i < surfaces.size() && !surfaces[i].empty() ) surfaced[name] = surfaces[i];
					model.materials.emplace_back(name);
				}
			}
		}
		UF_DEBUG_TIMER_MULTITRACE("Read material information");
	});

	tasks.queue([&]{
		UF_DEBUG_TIMER_MULTITRACE("Reading texture information...");
		const auto& node = manifest.textures;
		if ( !node.buffer.empty() ) {
			const uf::stl::string& binName = node.buffer;
			uf::stl::vector<uint8_t> ioBuf;

			if (uf::io::readAsBuffer(ioBuf, directory + binName)) {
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
		UF_DEBUG_TIMER_MULTITRACE("Read texture information");
	});

	tasks.queue([&]{
		const auto& node = manifest.ambientProbes;
		if ( !node.buffer.empty() ) {
			uf::stl::vector<uint8_t> blob;
			if ( uf::io::readAsBuffer( blob, directory + node.buffer ) ) {
				if ( !uf::graph::unpackAmbientProbes( blob, probes, uf::graph::tokenOf( import ) ) ) UF_MSG_WARNING("The ambient probes of {} are not whole", directory);
			}
		}
	});
	tasks.queue([&]{
		const auto& node = manifest.lightLayers;
		if ( !node.buffer.empty() ) {
			uf::stl::vector<uint8_t> blob;
			if ( uf::io::readAsBuffer( blob, directory + node.buffer ) ) {
				if ( uf::lightmap::unpack( node, blob, keyed, layers ) ) {
					UF_MSG_INFO("Lightmaps with lights that change, from {}: {} atlases, {:.1f} KiB", directory, layers.atlases.size(), layers.bytes() / 1024.0);
				} else {
					UF_MSG_WARNING("The light layers of {} are not whole: the lightmaps stay as they were saved", directory);
				}
			}
		}
	});
	tasks.queue([&]{
		UF_DEBUG_TIMER_MULTITRACE("Reading primitives...");

		uf::stl::string binName = "primitives.bin";
		uf::stl::vector<uint8_t> ioBuf;
		pod::Primitive* allPrimitives = nullptr;

		auto count = manifest.primitives.size();
		if ( count && uf::io::readAsBuffer(ioBuf, directory + binName) ) {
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
				UF_MSG_WARNING("Primitive '{}' missing binary data: {} not read", name, binName);
			}
		}
		UF_DEBUG_TIMER_MULTITRACE("Read primitives.");
	});

	tasks.queue([&]{
		UF_DEBUG_TIMER_MULTITRACE("Reading images...");
		auto count = manifest.images.size();
		model.images.reserve( count );
		resources.images.reserve( count );

		for ( const auto& value : manifest.images ) {
			// a separate material's image: under its material reader's key, shared by every graph that uses it
			auto name = !value.key.empty() ? value.key : keyed( value.name );

			//UF_DEBUG_TIMER_MULTITRACE("Reading image={}", name);
			auto& entry = resources.images[name] = decodeImage( value, import, model, name );
			if ( value.cube ) entry.kind = uf::renderer::TextureKind::CUBE;
			entry.lightmap = value.lightmap;
			entry.desc.address = value.address;
			entry.filter = value.filter;
			model.images.emplace_back(name);
		}

		UF_DEBUG_TIMER_MULTITRACE("Read images");
	});

	tasks.queue([&]{
		UF_DEBUG_TIMER_MULTITRACE("Reading meshes...");
		model.meshes.reserve( manifest.meshes.size() );
		resources.meshes.reserve( manifest.meshes.size() );

		const bool preferMinified = model.minified;
		// read whole as its source's are where meshes stream, what reads them as they enter: a skinned mesh (a ragdoll's limbs are fitted to it) and
		// one a body is made of (what lands on it would fall through until it streamed in); never evicted either. Not the world's: its draws stream, what
		// is away from them frozen (ext::WorldRegionBehavior::freezes)
		uf::stl::unordered_set<int32_t> wholes;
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

		UF_DEBUG_TIMER_MULTITRACE("Read meshes");
	});

	tasks.queue([&]{
		UF_DEBUG_TIMER_MULTITRACE("Reading BVHs...");
		resources.bvhs.reserve( manifest.bvhs.size() );
		for ( const auto& value : manifest.bvhs ) {
			auto name = keyed( value.name );
			decodeBvh( preferStrips && value.strip ? *value.strip : (const Manifest::Range&) value, import, model, name, resources.bvhs[name] );
		}

		UF_DEBUG_TIMER_MULTITRACE("Read BVHs");
	});

	tasks.queue([&]{
		UF_DEBUG_TIMER_MULTITRACE("Reading animation information...");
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
		UF_DEBUG_TIMER_MULTITRACE("Read animations");
	});

	tasks.queue([&]{
		UF_DEBUG_TIMER_MULTITRACE("Reading skinning information...");
		graphdetail::decodeSkins( manifest.skins, import, model, keyed );
		UF_DEBUG_TIMER_MULTITRACE("Read skins");
	});

	tasks.queue([&]{
		UF_DEBUG_TIMER_MULTITRACE("Reading nodes...");
		model.nodes.reserve( manifest.nodes.size() );
		model.descriptions.reserve( manifest.nodes.size() + 1 );
		for ( const auto& value : manifest.nodes ) model.nodes.emplace_back( decodeNode( value, model ) );
		model.root = decodeNode( manifest.root, model );
		UF_DEBUG_TIMER_MULTITRACE("Read nodes");
	});

	UF_DEBUG_TIMER_MULTITRACE("Executing tasks");
	uf::thread::execute( tasks );

	// separate material assets: keyed by path, their images and textures by `<path>#<slot>` so graphs share them; an unreadable one keeps the graph's copy
	{
		const auto& paths = manifest.materials.paths;
		for ( size_t i = 0; i < model.materials.size() && i < paths.size(); ++i ) {
			const auto& path = paths[i];
			if ( path.empty() ) continue;
			pod::Material material;
			if ( !uf::graph::linkMaterial( import, path, material ) ) {
				UF_MSG_WARNING( "material {} is not read: {} cannot be (its copy in {} is used)", model.materials[i], path, filename );
				continue;
			}
			resources.materials.erase( model.materials[i] );
			model.materials[i] = path;
			resources.materials[path] = material;
		}
	}
	UF_DEBUG_TIMER_MULTITRACE("Processing IO");
	uf::asset::processIO( import.reads, false, true );
	// the views depend on draws only read now; a streamed mesh updates again as its buffers arrive
	for ( const auto* names : { &model.meshes, &model.colliders } ) for ( const auto& name : *names ) resources.meshes[name].updateDescriptor();

	// a strip mesh: its primitives' draws and lod 0, which streaming reads indices by, point at the strips
	for ( const auto& name : model.meshes ) {
		auto& mesh = resources.meshes[name];
		if ( mesh.topology != uf::mesh::Topology::STRIP || mesh.indirect.count == 0 || mesh.getBuffer( mesh.indirect ).empty() ) continue;
		const auto* commands = (const pod::DrawCommand*) mesh.getBuffer( mesh.indirect ).data();
		auto& primitives = resources.primitives[name];
		for ( size_t i = 0; i < primitives.size() && i < mesh.indirect.count; ++i ) {
			primitives[i].drawCommand.indices = primitives[i].lod.levels[0].indices = commands[i].indices;
			primitives[i].drawCommand.indexID = primitives[i].lod.levels[0].indexID = commands[i].indexID;
		}
	}

	// process meshes that need to be minified because I can't easily tie it to the callback
	UF_DEBUG_TIMER_MULTITRACE("Processing meshes for minification");
	for ( auto& name : meshesToMinify ) {
		resources.meshes[name].minify( uf::graph::minifyOf( import.importer ) );
	}


	uf::graph::readAmbient( import ); // a bake's probes beside it, when it holds none
	// merged into the scene's in uf::graph::enter

	UF_DEBUG_TIMER_MULTITRACE_END("Loaded graph.");
}
}
bool uf::graph::linkMaterial( uf::graph::ImportContext& import, const uf::stl::string& path, pod::Material& material ) {
	uf::stl::vector<uf::graph::MaterialSlot> slots;
	if ( !uf::graph::readMaterial( path, material, slots ) ) return false;
	auto& resources = uf::graph::ofHolder<uf::graph::Resources>( import );
	auto& model = uf::graph::ownModel( import );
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
				dtex.length = uf::io::size( slot.dtex );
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
