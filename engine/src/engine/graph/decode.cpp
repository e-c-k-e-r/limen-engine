#include <uf/engine/graph/graph.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/string/base64.h>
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
	size_t deduceFormat( const uf::stl::string& format ) {
		if ( format == "ARGB4444" ) return uf::renderer::enums::Format::R4G4B4A4_UNORM_PACK16;
		if ( format == "RGB565" ) return uf::renderer::enums::Format::R5G6B5_UNORM_PACK16;
		return 0;
	}
	
	// where a saved graph's image is: a region of a file (the Dreamcast's dtex one when it has it and the renderer draws those), or its pixels inline
	struct ImageSource {
		uf::stl::string filename = "", extension = "";
		size_t offset = 0, length = 0, format = 0, layers = 1;
	};
	ImageSource sourceOf( ext::json::Value& json, bool dtex = uf::renderer::caps().dtex ) {
		ImageSource source;
		source.layers = json["layers"].as<size_t>(1);
		source.format = json["format"].is<uf::stl::string>() ? deduceFormat( json["format"].as<uf::stl::string>() ) : json["format"].as<size_t>();
		if ( dtex && json["dtex"].isObject() ) {
			source.filename = json["dtex"]["filename"].as<uf::stl::string>();
			source.extension = "dtex";
			source.offset = json["dtex"]["offset"].as<size_t>();
			source.length = json["dtex"]["length"].as<size_t>();
			source.format = json["dtex"]["format"].is<uf::stl::string>() ? deduceFormat( json["dtex"]["format"].as<uf::stl::string>() ) : json["dtex"]["format"].as<size_t>();
			return source;
		}
		if ( json["filename"].is<uf::stl::string>() ) {
			source.filename = json["filename"].as<uf::stl::string>();
			source.extension = uf::io::extension( source.filename );
			source.offset = json["offset"].as<size_t>(0);
			source.length = json["length"].as<size_t>(0);
		}
		return source;
	}
	// its pixels, when they are in the graph's file
	bool inlined( ext::json::Value& json, const ImageSource& source, uf::Image& image ) {
		if ( !source.filename.empty() ) return false;
		auto size = uf::vector::decode( json["size"], pod::Vector2ui{} );
		size_t bpp = json["bpp"].as<size_t>();
		size_t channels = json["channels"].as<size_t>();
		auto pixels = uf::base64::decode( json["data"].as<uf::stl::string>() );
		image.loadFromBuffer( &pixels[0], size, bpp, channels, true );
		image.setLayers( source.layers );
		image.setFormat( source.format );
		return true;
	}

	pod::ImageTexture decodeImage( ext::json::Value& json, pod::Graph& graph, const uf::stl::string& key ) {
		pod::ImageTexture entry;
		auto& image = entry.data;
		const ImageSource source = sourceOf( json );
		if ( ::inlined( json, source, image ) ) return entry;
		const uf::stl::string& filename = source.filename;
		const uf::stl::string extension = source.extension;
		const size_t offset = source.offset, length = source.length, format = source.format, layers = source.layers;

		const auto pathOf = [&]( const uf::stl::string& filename ) { return filename.find( "://" ) != uf::stl::string::npos ? filename : uf::io::directory( graph.name ) + "/" + filename; }; // (a material's of its own: where it is)
		uf::stl::string fullPath = pathOf( filename );
	#if !UF_ENV_DREAMCAST // (the Dreamcast's renderers all draw them)
		if ( extension == "dtex" ) { // (the image itself, for what does not draw the Dreamcast's)
			const ImageSource full = sourceOf( json, false );
			if ( !full.filename.empty() ) { entry.full = { pathOf( full.filename ), full.offset, full.length }; entry.fullFormat = full.format; }
		}
	#endif
		auto& storage = uf::graph::getStorage(graph);
		graph.streams.images[key] = { fullPath, offset, length };

		bool deferred = DEFERRED(graph.settings.stream.textures);
		if ( !deferred ) {
			size_t readLen = length > 0 ? length : uf::io::size( fullPath );
			if ( readLen > 0 ) {
				uf::asset::read( graph.streams.queue, fullPath, offset, readLen, [&graph, key, extension, layers]( uf::stl::vector<uint8_t>&& buffer ) {
					auto& storage = uf::graph::getStorage(graph);
					auto& image = storage.images[key].data;
				
					uf::image::open( image, buffer, extension, false );
					uf::image::layers( image, layers );
				} );
			}
		}

		image.setFilename( fullPath );
		image.setFormat( format );

		return entry;
	}

	pod::Animation decodeAnimation( ext::json::Value& json, pod::Graph& graph, const uf::stl::string& animName ) {
		pod::Animation animation = {};
		animation.name = json["name"].as(animation.name);
		animation.start = json["start"].as<float>(0.0f);
		animation.end = json["end"].as<float>(1.0f);

		uf::stl::string binPath = "";
		if (json["buffer"].is<uf::stl::string>()) {
			binPath = uf::io::directory(graph.name) + "/" + json["buffer"].as<uf::stl::string>();
		}

		auto& storage = uf::graph::getStorage(graph);
		auto& animStream = graph.streams.animations[animName];

		bool deferred = DEFERRED(graph.settings.stream.animations);
		ext::json::forEach( json["samplers"], [&]( ext::json::Value& value ){
			auto& sampler = animation.samplers.emplace_back();
			sampler.interpolator = value["interpolator"].as(sampler.interpolator);

			size_t inputsCount = value["inputs"]["count"].as<size_t>();
			size_t inputsOffset = value["inputs"]["offset"].as<size_t>();
			size_t inputsLen = value["inputs"]["length"].as<size_t>();

			size_t outputsCount = value["outputs"]["count"].as<size_t>();
			size_t outputsOffset = value["outputs"]["offset"].as<size_t>();
			size_t outputsLen = value["outputs"]["length"].as<size_t>();

			pod::AnimationStream::SamplerStream sStream;
			sStream.inputs = { binPath, inputsOffset, inputsLen };
			sStream.outputs = { binPath, outputsOffset, outputsLen };
			animStream.samplers.emplace_back(sStream);
			
			if ( !deferred ) {
				if ( inputsLen > 0 ) {
					sampler.inputs.resize(inputsCount);
					uf::asset::read( graph.streams.queue, binPath, inputsOffset, inputsLen, (uint8_t*)(sampler.inputs.data()) );
				}
				if ( outputsLen > 0 ) {
					sampler.outputs.resize(outputsCount);
					uf::asset::read( graph.streams.queue, binPath, outputsOffset, outputsLen, (uint8_t*)(sampler.outputs.data()) );
				}
			}
		});

		ext::json::forEach( json["channels"], [&]( ext::json::Value& value ){
			auto& channel = animation.channels.emplace_back();
			channel.path = value["path"].as(channel.path);
			channel.node = value["node"].as(channel.node);
			channel.sampler = value["sampler"].as(channel.sampler);
		});

		return animation;
	}

	pod::Skin decodeSkin( ext::json::Value& json, pod::Graph& graph, const uf::stl::string& skinName ) {
		pod::Skin skin;

		skin.name = json["name"].as(skin.name);

		skin.joints.reserve( json["joints"].size() );
		ext::json::forEach( json["joints"], [&]( ext::json::Value& value ){
			skin.joints.emplace_back( value.as<int32_t>() );
		});

		if ( json["inverseBindMatrices"].isObject() ) {
			auto& invJson = json["inverseBindMatrices"];
			size_t count = invJson["count"].as<size_t>();
			size_t offset = invJson["offset"].as<size_t>();
			size_t length = invJson["length"].as<size_t>();
			uf::stl::string binPath = uf::io::directory(graph.name) + "/" + invJson["buffer"].as<uf::stl::string>();

			auto& storage = uf::graph::getStorage(graph);
			auto& skinStream = graph.streams.skins[skinName];
			skinStream.inverseBindMatrices = { binPath, offset, length };

			// read even when streamed: nothing streams them in later, and the first pose needs them
			if ( length > 0 ) {
				skin.inverseBindMatrices.resize(count);
				uf::asset::read( graph.streams.queue, binPath, offset, length, (uint8_t*)(skin.inverseBindMatrices.data()) );
			}
		}

		return skin;
	}

	// (`whole`: read now whatever the graph streams: what a body is made of)
	void decodeMesh( ext::json::Value& json, pod::Graph& graph, const uf::stl::string& meshName, uf::Mesh& mesh, bool whole = false ) {
		#define DESERIALIZE_MESH(N) {\
			auto& input = json["inputs"][#N];\
			mesh.N.attributes.reserve( input["attributes"].size() );\
			mesh.N.count = input["count"].as( mesh.N.count );\
			mesh.N.first = input["first"].as( mesh.N.first );\
			mesh.N.size = input["size"].as( mesh.N.size );\
			mesh.N.offset = input["offset"].as( mesh.N.offset );\
			ext::json::forEach( input["attributes"], [&]( ext::json::Value& value ){\
				auto& attribute = mesh.N.attributes.emplace_back();\
				attribute.descriptor.offset = value["descriptor"]["offset"].as(attribute.descriptor.offset);\
				attribute.descriptor.size = value["descriptor"]["size"].as(attribute.descriptor.size);\
				attribute.descriptor.format = (uf::renderer::enums::Format::type_t) value["descriptor"]["format"].as<size_t>(attribute.descriptor.format);\
				attribute.descriptor.name = value["descriptor"]["name"].as(attribute.descriptor.name);\
				attribute.descriptor.type = (uf::renderer::enums::Type::type_t) value["descriptor"]["type"].as(attribute.descriptor.type);\
				attribute.descriptor.components = value["descriptor"]["components"].as(attribute.descriptor.components);\
				if ( value["descriptor"]["quantization"].isObject() ) {\
					uf::renderer::AttributeDescriptor::Quantization q;\
					q.scale = uf::vector::decode( value["descriptor"]["quantization"]["scale"], q.scale );\
					q.offset = uf::vector::decode( value["descriptor"]["quantization"]["offset"], q.offset );\
					attribute.descriptor.quantization = uf::renderer::AttributeDescriptor::intern( q );\
				}\
				if ( value["descriptor"]["encoding"].as<uf::stl::string>( "" ) == "octahedral" ) attribute.descriptor.encoding = uf::renderer::AttributeDescriptor::Encoding::OCTAHEDRAL;\
				attribute.buffer = value["buffer"].as(attribute.buffer);\
				attribute.offset = value["offset"].as(attribute.offset);\
				attribute.stride = value["stride"].as(attribute.stride);\
				attribute.length = value["length"].as(attribute.length);\
			});\
		}

		DESERIALIZE_MESH(vertex);
		DESERIALIZE_MESH(index);
		DESERIALIZE_MESH(instance);
		DESERIALIZE_MESH(indirect);
		#undef DESERIALIZE_MESH
		mesh.topology = json.contains( "topology" ) && json["topology"].as<uf::stl::string>( "" ) == "strip" ? uf::mesh::Topology::STRIP : uf::mesh::Topology::TRIANGLES;

		auto& storage = uf::graph::getStorage(graph);
		auto& meshStream = graph.streams.meshes[meshName];

		mesh.buffers.reserve( json["buffers"].size() );
		bool deferred = !whole && DEFERRED(graph.settings.stream.enabled);

		ext::json::forEach( json["buffers"], [&]( ext::json::Value& value ){
			uf::stl::string filename;
			size_t offset = 0, length = 0;

			if ( value.isObject() ) {
				filename = value["filename"].as<uf::stl::string>();
				offset = value["offset"].as<size_t>();
				length = value["length"].as<size_t>();
			} else {
				filename = value.as<uf::stl::string>();
			}
			
			uf::stl::string fullPath = uf::io::directory( graph.name ) + "/" + filename;

			mesh.buffers.emplace_back();
			meshStream.buffers.emplace_back(pod::StreamRegion{ fullPath, offset, length });
		});

		auto queue = [&]( auto& attributes ) {
			for ( auto& attr : attributes ) {
				if ( !mesh.buffers[attr.buffer].empty() ) continue;

				auto region = meshStream.buffers[attr.buffer];
				if ( region.length == 0 ) continue;

				mesh.buffers[attr.buffer].resize(region.length);
				uf::asset::read( graph.streams.queue, region.filename, region.offset, region.length, mesh.buffers[attr.buffer].data() );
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

	void decodeBvh( ext::json::Value& json, pod::Graph& graph, const uf::stl::string& key, pod::BVH& bvh ) {
		auto& storage = uf::graph::getStorage(graph);
		auto& bvhStream = graph.streams.bvhs[key];

		uf::stl::string filename = json["filename"].as<uf::stl::string>();
		size_t offset = json["offset"].as<size_t>();
		size_t length = json["length"].as<size_t>();

		uf::stl::string fullPath = uf::io::directory( graph.name ) + "/" + filename;
		bvhStream.buffer = pod::StreamRegion{ fullPath, offset, length };

		bool deferred = DEFERRED(graph.settings.stream.enabled);
		if ( !deferred ) {
			size_t readLen = length > 0 ? length : uf::io::size( fullPath );
			if ( readLen > 0 ) {
				uf::asset::read( graph.streams.queue, fullPath, offset, readLen, [&graph, key]( uf::stl::vector<uint8_t>&& buffer ) {
					auto& storage = uf::graph::getStorage(graph);
					auto& bvh = storage.bvhs[key];
					auto res = uf::bvh::deserialize( bvh, buffer );
				} );
			}
		}
	}

	pod::Node decodeNode( ext::json::Value& json, pod::Graph& graph ) {
		pod::Node node = pod::Node{
			.name = json["name"].as<uf::stl::string>(),
			.index = json["index"].as<int32_t>(),
			.parent = json["parent"].as<int32_t>(-1),
			.mesh = json["mesh"].as<int32_t>(-1),
			.skin = json["skin"].as<int32_t>(-1),
			.entity = NULL,
			.transform = uf::transform::decode( json["transform"], pod::Transform<>{} ),
			.metadata = json["metadata"],
		};

		node.children.reserve( json["children"].size() );
		ext::json::forEach( json["children"], [&]( ext::json::Value& value ){
			node.children.emplace_back( value.as<int32_t>() );
		});
		return node;
	}
}

void graphdetail::decodeSkins( ext::json::Value& skins, pod::Graph& graph, const uf::stl::string& key ) {
	auto& storage = uf::graph::getStorage( graph );
	graph.skins.reserve( skins.size() );
	storage.skins.reserve( skins.size() );

	ext::json::forEach( skins, [&]( ext::json::Value& value ){
		auto name = key + value["name"].as<uf::stl::string>();
		if ( storage.skins.map.count( name ) == 0 ) storage.skins[name] = decodeSkin( value, graph, name );
		graph.skins.emplace_back(name);
	});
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

// the graph readers: by a file's name, else its extension (anything else is read as the engine's own)
namespace {
	uf::stl::unordered_map<uf::stl::string, uf::graph::reader_t>& readers() {
		static uf::stl::unordered_map<uf::stl::string, uf::graph::reader_t> map;
		return map;
	}
	void readCache( pod::Graph& graph, const uf::stl::string& filename, const uf::Serializer& metadata );
}
bool uf::graph::registerReader( const uf::stl::vector<uf::stl::string>& keys, const uf::graph::reader_t& read ) {
	for ( auto& key : keys ) ::readers()[uf::string::lowercase( key )] = read;
	return uf::asset::registerLoader<pod::Graph>( uf::asset::Type::GRAPH, keys, []( pod::Graph& asset, uf::asset::Payload& payload ) {
		uf::graph::load( asset, payload.filename, payload.metadata );
		uf::graph::process( asset );
	#if !UF_ENV_DREAMCAST
		if ( asset.settings.debug.stats ) UF_MSG_INFO("{}", uf::graph::stats( asset ));
		if ( asset.settings.debug.tree ) UF_MSG_INFO("{}", uf::graph::print( asset ));
	#endif
		return true;
	} );
}
namespace {
	uf::stl::unordered_set<uf::stl::string>& kept() { static uf::stl::unordered_set<uf::stl::string> set; return set; }
}
void uf::graph::keepSource( const uf::stl::vector<uf::stl::string>& extensions ) { for ( const auto& e : extensions ) ::kept().insert( uf::string::lowercase( e ) ); }
bool uf::graph::keptSource( const uf::stl::string& filename ) { return ::kept().count( uf::string::lowercase( uf::io::extension( filename, -1 ) ) ) > 0; }
void uf::graph::load( pod::Graph& graph, const uf::stl::string& filename, const uf::Serializer& metadata ) {
#if !UF_ENV_DREAMCAST
	// to be exported: what it is given is kept, for the export to leave out (uf::graph::save writes what reading it made)
	if ( metadata.contains( "exporter" ) && metadata["exporter"].contains( "enabled" ) && metadata["exporter"]["enabled"].as<bool>( false ) && !metadata["exporter"].contains( "given" ) ) {
		uf::Serializer keeping = metadata;
		keeping["exporter"]["given"] = (const ext::json::Value&) metadata;
		uf::graph::load( graph, filename, keeping );
		if ( graph.metadata.contains( "exporter" ) && ext::json::isObject( graph.metadata["exporter"] ) ) graph.metadata["exporter"].erase( "given" ); // (written by now: a reader exports as it ends)
		return;
	}
#endif
	const uf::stl::string basename = uf::string::lowercase( uf::string::replace( uf::io::filename( filename ), "/.(?:gz|lz4?)$/", "" ) );
	if ( auto it = ::readers().find( basename ); it != ::readers().end() ) return it->second( graph, filename, metadata );
	if ( auto it = ::readers().find( uf::string::lowercase( uf::io::extension( filename ) ) ); it != ::readers().end() ) return it->second( graph, filename, metadata );
	return ::readCache( graph, filename, metadata );
}
// the engine's own (a graph saved by the exporter)
static uf::StaticInitialization graphCacheReader( []{
	uf::graph::registerReader( { "graph.json", "graph.bson", "graph.cbor", "graph.msgpack", "graph.ubjson", "graph.bjdata", "graph.toml" }, ::readCache );
} );
// a saved graph's image alone (uf::asset::load<uf::Image>): `graph.json#image/<name>`, read now from where the graph says it is (registered after the reader: a saved graph is a graph when not asked as an image)
static uf::StaticInitialization graphCacheImageLoader( []{
	uf::asset::registerLoader<uf::Image>( uf::asset::Type::IMAGE, { "graph.json", "graph.bson", "graph.cbor", "graph.msgpack", "graph.ubjson", "graph.bjdata", "graph.toml" }, []( uf::Image& image, uf::asset::Payload& payload ) {
		if ( !payload.selector.starts_with( "image/" ) ) return false;
		const uf::stl::string name = payload.selector.substr( 6 );
		uf::Serializer serializer;
		uf::graph::readDescription( payload.filename, serializer );
		bool found = false;
		ext::json::forEach( serializer["images"], [&]( ext::json::Value& value ){
			if ( found || value["name"].as<uf::stl::string>() != name ) return;
			found = true;
			const auto source = ::sourceOf( value );
			if ( ::inlined( value, source, image ) ) return;
			uf::stl::vector<uint8_t> buffer;
			const uf::stl::string path = source.filename.find( "://" ) != uf::stl::string::npos ? source.filename : uf::io::directory( payload.filename ) + "/" + source.filename;
			const size_t length = source.length > 0 ? source.length : uf::io::size( path );
			if ( length == 0 || !uf::io::readAsBuffer( buffer, path, source.offset, length ) ) { found = false; return; }
			uf::image::open( image, buffer, source.extension, false );
			uf::image::layers( image, source.layers );
			image.setFilename( path );
			image.setFormat( source.format );
		});
		return found && !image.getPixels().empty();
	} );
} );
// a swap: the meshes read minified for the last renderer read whole for one that does not draw them so; one in memory now, one streamed out when it comes in again (its regions are the whole one's)
size_t uf::graph::readMeshesAgain( pod::Graph& graph ) {
	if ( !graph.settings.minified || uf::renderer::caps().minified ) return 0;
	uf::Serializer serializer;
	uf::graph::readDescription( graph.name, serializer );
	uf::stl::string key = graph.settings.key;
	if ( key != "" ) key += ":";
	auto& storage = uf::graph::getStorage( graph );
	auto& layout = graphdetail::layoutOf( storage );
	const bool streamed = graph.settings.stream.enabled;
	size_t read = 0;
	graph.streams.queue.clear(); // (the load's reads, done long ago: what they wrote into is let go below)
	ext::json::forEach( serializer["meshes"], [&]( ext::json::Value& value ) {
		const auto name = key + value["name"].as<uf::stl::string>();
		auto found = storage.meshes.map.find( name );
		if ( found == storage.meshes.map.end() ) return;
		found->second.destroy();
		found->second = uf::Mesh{};
		graph.streams.meshes[name] = {};
		graph.settings.stream.enabled = streamed && layout.meshes.count( name ) > 0; // (not resident: left to be streamed in)
		decodeMesh( value, graph, name, found->second );
		++read;
	} );
	graph.settings.stream.enabled = streamed;
	uf::asset::processIO( graph.streams.queue, false, true );
	graph.streams.queue.clear();
	graph.settings.minified = false;
	UF_MSG_DEBUG_IN( Graph, "{}: {} meshes read whole again (they were minified)", graph.name, read );
	return read;
}
bool uf::graph::readFull( const pod::ImageTexture& entry, uf::Image& image ) {
	const auto& full = entry.full;
	if ( full.filename.empty() ) return false;
	uf::stl::vector<uint8_t> buffer;
	const size_t length = full.length > 0 ? full.length : uf::io::size( full.filename );
	if ( length == 0 || !uf::io::readAsBuffer( buffer, full.filename, full.offset, length ) ) { UF_MSG_ERROR( "{} cannot be read (the image {} is of)", full.filename, entry.data.getFilename() ); return false; }
	if ( !uf::image::open( image, buffer, uf::io::extension( full.filename ), false ) ) return false;
	uf::image::layers( image, std::max<size_t>( 1, entry.data.layers ) );
	image.setFilename( full.filename );
	image.setFormat( entry.fullFormat );
	return true;
}
// a swap: the images read as the Dreamcast's layouts for the last renderer read as themselves for one that does not draw those; one in memory now,
// one streamed out when it comes in again
size_t uf::graph::readImagesAgain( pod::Graph& graph ) {
	if ( uf::renderer::caps().dtex ) return 0;
	auto& storage = uf::graph::getStorage( graph );
	size_t read = 0;
	for ( const auto& key : graph.images ) {
		auto found = storage.images.map.find( key );
		if ( found == storage.images.map.end() || found->second.full.filename.empty() ) continue;
		auto& entry = found->second;
		if ( auto stream = graph.streams.images.find( key ); stream != graph.streams.images.end() ) stream->second.buffer = entry.full;
		if ( !entry.data.getPixels().empty() ) {
			uf::Image full;
			if ( uf::graph::readFull( entry, full ) ) { entry.data = std::move( full ); ++read; }
		} else {
			entry.data.setFilename( entry.full.filename );
			entry.data.setFormat( entry.fullFormat );
		}
		entry.full = {};
		entry.fullFormat = 0;
	}
	if ( read ) UF_MSG_DEBUG_IN( Graph, "{}: {} images read as themselves again (they were the Dreamcast's)", graph.name, read );
	return read;
}
namespace {
void readCache( pod::Graph& graph, const uf::stl::string& filename, const uf::Serializer& metadata ) {
	const uf::stl::string directory = uf::io::directory( filename ) + "/";
	uf::Serializer serializer;
	UF_DEBUG_TIMER_MULTITRACE_START("Reading {}", filename);
	uf::graph::readDescription( filename, serializer );
	graph.name = filename;
	// what reading its source made (an export holds only that: uf::graph::save), put over what loads it as that reading put it, so it is read as its
	// source is; but its key, which is what loads it's when it says one (the names in it are given up for it)
	graph.metadata = metadata;
	{
		std::function<void(ext::json::Value&, const ext::json::Value&)> over = [&]( ext::json::Value& at, const ext::json::Value& made ) {
			ext::json::forEach( made, [&]( const uf::stl::string& key, const ext::json::Value& value ) {
				if ( ext::json::isObject( value ) && at.contains( key ) && ext::json::isObject( at[key] ) ) over( at[key], value );
				else at[key] = value;
			});
		};
		ext::json::Value made = serializer["metadata"];
		if ( ext::json::isObject( made ) ) {
			if ( made.contains( "key" ) && graph.metadata.contains( "key" ) && !ext::json::isNull( graph.metadata["key"] ) ) made.erase( "key" );
			over( graph.metadata, made );
		}
	}
	uf::graph::loadSettings( graph );
	uf::graph::loadMade( graph ); // (what its importer made: its sky, its regions, its surfaces' sounds...)

#if UF_GRAPH_LOAD_MULTITHREAD
	auto tasks = uf::thread::schedule(true);
#else
	auto tasks = uf::thread::schedule(false);
#endif

	if ( !graph.storage ) graph.storage = new pod::Graph::Storage();
	auto& storage = uf::graph::getStorage( graph ); // will just fetch the above


	// how it streams, as said: "auto" where the renderer streams, none with no radius
	{
		auto& stream = graph.settings.stream;
		const auto& said = stream.said;
		stream.enabled = said.enabled == uf::property::Toggle::AUTO ? uf::renderer::caps().streams : said.enabled == uf::property::Toggle::ON;
		if ( stream.enabled && said.radius <= 0.0f ) stream.enabled = false;

		stream.textures = stream.enabled && said.textures;
		stream.texturesPerReload = said.texturesPerReload;
		stream.detail = stream.textures && said.detail;
		stream.detailPerReload = said.detailPerReload;
		stream.animations = stream.enabled && said.animations;

		stream.radius = stream.enabled ? said.radius : 0.0f;
		stream.every = said.every;
	}
	uf::stl::string key = graph.settings.key;
	if ( key != "" ) key += ":";
	
	uf::stl::vector<uf::stl::string> meshesToMinify;
	// a renderer that draws strips reads a mesh's strips where it has them (their indices and draw commands, over the vertices of whichever mesh it reads), and
	// the BVH made of them (its triangles are where the strips have them)
	const bool preferStrips = uf::renderer::caps().strips && graph.settings.renderer.strips;
	tasks.queue([&]{
		UF_DEBUG_TIMER_MULTITRACE("Reading material information...");
		auto& node = serializer["materials"];
		if (node.isObject() && node["buffer"].is<uf::stl::string>()) {
			uf::stl::string binName = node["buffer"].as<uf::stl::string>();
			uf::stl::vector<uint8_t> ioBuf;

			if (uf::io::readAsBuffer(ioBuf, directory + binName)) {
				auto names = node["names"].as<uf::stl::vector<uf::stl::string>>();

				graph.materials.reserve(names.size());
				storage.materials.reserve(names.size());

				const auto materials = uf::graph::unpackMaterials( ioBuf.data(), ioBuf.size(), names.size() );
				if ( materials.size() != names.size() ) UF_MSG_WARNING("The materials of {} are not whole", directory);
				for (size_t i = 0; i < materials.size(); ++i) {
					auto name = key + names[i];
					storage.materials[name] = materials[i];
					graph.materials.emplace_back(name);
				}
			}
		}
		UF_DEBUG_TIMER_MULTITRACE("Read material information");
	});

	tasks.queue([&]{
		UF_DEBUG_TIMER_MULTITRACE("Reading texture information...");
		auto& node = serializer["textures"];
		if (node.isObject() && node["buffer"].is<uf::stl::string>()) {
			uf::stl::string binName = node["buffer"].as<uf::stl::string>();
			uf::stl::vector<uint8_t> ioBuf;

			if (uf::io::readAsBuffer(ioBuf, directory + binName)) {
				pod::Texture* rawTextures = reinterpret_cast<pod::Texture*>(ioBuf.data());
				auto names = node["names"].as<uf::stl::vector<uf::stl::string>>();

				graph.textures.reserve(names.size());
				storage.textures.reserve(names.size());

				for (size_t i = 0; i < names.size(); ++i) {
					auto name = key + names[i];
					storage.textures[name] = rawTextures[i];
					graph.textures.emplace_back(name);
				}
			}
		}
		UF_DEBUG_TIMER_MULTITRACE("Read texture information");
	});

	tasks.queue([&]{
		UF_DEBUG_TIMER_MULTITRACE("Reading sampler information...");
		auto& node = serializer["samplers"];
		if ( node.isObject() ) {
			auto filter = []( ext::json::Value& v ) { return v.as<uf::stl::string>() == "nearest" ? pod::TextureSampler::Filter::NEAREST : pod::TextureSampler::Filter::LINEAR; };
			auto address = []( ext::json::Value& v ) {
				auto name = v.as<uf::stl::string>();
				return name == "clamp" ? pod::TextureSampler::Address::CLAMP_TO_EDGE : name == "mirrored" ? pod::TextureSampler::Address::MIRRORED_REPEAT : pod::TextureSampler::Address::REPEAT;
			};
			auto names = node["names"].as<uf::stl::vector<uf::stl::string>>();
			// older caches wrote a backend's own structs to samplers.bin instead: those samplers keep the defaults
			auto& descriptors = node["descriptors"];
			bool described = descriptors.isArray() && descriptors.size() == names.size();

			graph.samplers.reserve(names.size());
			storage.samplers.reserve(names.size());

			for (size_t i = 0; i < names.size(); ++i) {
				auto name = key + names[i];
				auto& sampler = storage.samplers[name];
				if ( described ) {
					auto& d = descriptors[i];
					sampler.min = filter( d["min"] );
					sampler.mag = filter( d["mag"] );
					sampler.u = address( d["u"] );
					sampler.v = address( d["v"] );
					sampler.w = address( d["w"] );
				}
				graph.samplers.emplace_back(name);
			}
		}
		UF_DEBUG_TIMER_MULTITRACE("Read sampler information");
	});

	tasks.queue([&]{
		UF_DEBUG_TIMER_MULTITRACE("Reading lighting information...");
		auto& node = serializer["lights"];
		if (node.isObject() && node["buffer"].is<uf::stl::string>()) {
			uf::stl::string binName = node["buffer"].as<uf::stl::string>();
			uf::stl::vector<uint8_t> ioBuf;

			if (uf::io::readAsBuffer(ioBuf, directory + binName)) {
				auto names = node["names"].as<uf::stl::vector<uf::stl::string>>();

				graph.lights.reserve(names.size());
				storage.lights.reserve(names.size());

				// light size in the file is as written: an older cache (176 bytes, no cone) is read as far as it goes
				const size_t stride = names.empty() ? sizeof(pod::Light) : ioBuf.size() / names.size();
				constexpr size_t LEGACY_LIGHT_SIZE = 176;
				if ( stride >= LEGACY_LIGHT_SIZE ) for (size_t i = 0; i < names.size(); ++i) {
					auto name = key + names[i];
					pod::Light light;
					memcpy( &light, ioBuf.data() + i * stride, std::min( stride, sizeof(pod::Light) ) );
					graph.lights[name] = light;
				}
			}
		}
		UF_DEBUG_TIMER_MULTITRACE("Read lighting information");
	});
	tasks.queue([&]{
		auto& node = serializer["ambientProbes"];
		if ( node.isObject() && node["buffer"].is<uf::stl::string>() ) {
			uf::stl::vector<uint8_t> blob;
			if ( uf::io::readAsBuffer( blob, directory + node["buffer"].as<uf::stl::string>() ) ) {
				if ( !uf::graph::unpackAmbientProbes( blob, storage.ambientProbes, uf::graph::tokenOf( graph ) ) ) UF_MSG_WARNING("The ambient probes of {} are not whole", directory);
			}
		}
	});
	tasks.queue([&]{
		auto& node = serializer["lightLayers"];
		if ( node.isObject() && node["buffer"].is<uf::stl::string>() ) {
			uf::stl::vector<uint8_t> blob;
			if ( uf::io::readAsBuffer( blob, directory + node["buffer"].as<uf::stl::string>() ) ) {
				if ( uf::lightmap::unpack( node, blob, key, storage.lightLayers ) ) {
					UF_MSG_INFO("Lightmaps with lights that change, from {}: {} atlases, {:.1f} KiB", directory, storage.lightLayers.atlases.size(), storage.lightLayers.bytes() / 1024.0);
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

		auto count = serializer["primitives"].size();
		if ( count && uf::io::readAsBuffer(ioBuf, directory + binName) ) {
			allPrimitives = reinterpret_cast<pod::Primitive*>(ioBuf.data());
		}

		graph.primitives.reserve( count );
		storage.primitives.reserve( count );

		ext::json::forEach( serializer["primitives"], [&]( ext::json::Value& value ){
			auto name = key + value["name"].as<uf::stl::string>();

			graph.primitives.emplace_back(name);

			bool hasOffset = !value["offset"].isNull();

			if ( allPrimitives && hasOffset ) {
				size_t count = value["count"].as<size_t>();
				size_t offsetBytes = value["offset"].as<size_t>();
				size_t startIndex = offsetBytes / sizeof(pod::Primitive);

				storage.primitives[name].assign(&allPrimitives[startIndex], &allPrimitives[startIndex + count]);
			} else {
				UF_MSG_WARNING("Primitive '{}' missing binary data. Buffer Loaded: {} | Offset in JSON: {}",
					name, (allPrimitives != nullptr), hasOffset);
			}
		});
		UF_DEBUG_TIMER_MULTITRACE("Read primitives.");
	});

	tasks.queue([&]{
		UF_DEBUG_TIMER_MULTITRACE("Reading images...");
		auto count = serializer["images"].size();
		graph.images.reserve( count );
		storage.images.reserve( count );

		ext::json::forEach( serializer["images"], [&]( ext::json::Value& value ){
			// (an image a material written apart has: under the key that material's reader gives it, shared with any graph that uses it)
			auto name = value["key"].is<uf::stl::string>() ? value["key"].as<uf::stl::string>() : key + value["name"].as<uf::stl::string>();

			//UF_DEBUG_TIMER_MULTITRACE("Reading image={}", name);
			storage.images[name] = decodeImage( value, graph, name );
			graph.images.emplace_back(name);
		});

		UF_DEBUG_TIMER_MULTITRACE("Read images");
	});

	tasks.queue([&]{
		UF_DEBUG_TIMER_MULTITRACE("Reading meshes...");
		graph.meshes.reserve( serializer["meshes"].size() );
		storage.meshes.reserve( serializer["meshes"].size() );

		bool preferMinified = uf::renderer::caps().minified && graph.settings.renderer.minified; // (a graph that wants all of its meshes, normals too: `renderer.minified` false)
		graph.settings.minified = preferMinified;

		ext::json::forEach( serializer["meshes"], [&]( ext::json::Value& value ){
			auto name = key + value["name"].as<uf::stl::string>();

			bool hasMinifiedAsset = value["min"].isObject();
			auto& json = ( preferMinified && hasMinifiedAsset ) ? value["min"] : value;

			if ( preferStrips && value["strip"].isObject() ) {
				ext::json::Value stripped = json;
				auto& strips = value["strip"];
				const int32_t base = (int32_t) stripped["buffers"].size();
				ext::json::forEach( strips["buffers"], [&]( const ext::json::Value& buffer ){ stripped["buffers"].emplace_back( buffer ); });
				for ( const char* input : { "index", "indirect" } ) {
					stripped["inputs"][input] = strips["inputs"][input];
					ext::json::forEach( stripped["inputs"][input]["attributes"], [&]( ext::json::Value& attribute ){ attribute["buffer"] = attribute["buffer"].as<int32_t>( 0 ) + base; });
				}
				stripped["topology"] = "strip";
				decodeMesh( stripped, graph, name, storage.meshes[name] );
			} else decodeMesh( json, graph, name, storage.meshes[name] );
			graph.meshes.emplace_back(name);

			if ( preferMinified && !hasMinifiedAsset && !graph.settings.stream.enabled )
				meshesToMinify.emplace_back( name );
		});
		// the collision models, read whole (in this task: they are the storage's meshes too)
		ext::json::forEach( serializer["colliders"], [&]( ext::json::Value& value ){
			auto name = key + value["name"].as<uf::stl::string>();
			decodeMesh( value, graph, name, storage.meshes[name], true );
			graph.colliders.emplace_back( name );
		});

		UF_DEBUG_TIMER_MULTITRACE("Read meshes");
	});

	tasks.queue([&]{
		UF_DEBUG_TIMER_MULTITRACE("Reading BVHs...");
		storage.bvhs.reserve( serializer["bvhs"].size() );
		ext::json::forEach( serializer["bvhs"], [&]( ext::json::Value& value ){
			auto name = key + value["name"].as<uf::stl::string>();
			decodeBvh( preferStrips && value["strip"].isObject() ? value["strip"] : value, graph, name, storage.bvhs[name] );
		});

		UF_DEBUG_TIMER_MULTITRACE("Read BVHs");
	});

	tasks.queue([&]{
		UF_DEBUG_TIMER_MULTITRACE("Reading animation information...");
		auto& animNode = serializer["animations"];

		if ( animNode.isObject() ) {
			storage.animations.reserve( animNode.size() );

			// (one saved with the key it had then before its name: that key let go)
			uf::stl::string saved = serializer["metadata"]["key"].as<uf::stl::string>( "" );
			if ( !saved.empty() ) saved += ":";
			ext::json::forEach( animNode, [&]( const uf::stl::string& rawName, ext::json::Value& value ){
				auto name = key + ( !saved.empty() && rawName.starts_with( saved ) ? rawName.substr( saved.size() ) : rawName );
				storage.animations[name] = decodeAnimation( value, graph, name );
				graph.animations.emplace_back(name);
			});
		}
		else if ( animNode.isArray() ) {
			storage.animations.reserve( animNode.size() );

			ext::json::forEach( animNode, [&]( ext::json::Value& value ){
				uf::stl::string path = directory + "/" + value.as<uf::stl::string>();
				uf::Serializer json;
				json.readFromFile( path );
				auto name = key + json["name"].as<uf::stl::string>();

				storage.animations[name] = decodeAnimation( json, graph, name );
				graph.animations.emplace_back(name);
			});
		}
		UF_DEBUG_TIMER_MULTITRACE("Read animations");
	});

	tasks.queue([&]{
		UF_DEBUG_TIMER_MULTITRACE("Reading skinning information...");
		graphdetail::decodeSkins( serializer["skins"], graph, key );
		UF_DEBUG_TIMER_MULTITRACE("Read skins");
	});

	tasks.queue([&]{
		UF_DEBUG_TIMER_MULTITRACE("Reading nodes...");
		graph.nodes.reserve( serializer["nodes"].size() );
		ext::json::forEach( serializer["nodes"], [&]( ext::json::Value& value ){
			graph.nodes.emplace_back(decodeNode( value, graph ));
		});
		auto entity = graph.root.entity;
		graph.root = decodeNode( serializer["root"], graph );
		graph.root.entity = entity;
		UF_DEBUG_TIMER_MULTITRACE("Read nodes");
	});

	UF_DEBUG_TIMER_MULTITRACE("Executing tasks");
	uf::thread::execute( tasks );

	// materials that are assets of their own (materials.paths): read from there under their paths, their images and textures the graph's under
	// `<path>#<slot>`; another graph that uses one has the same keys, so shares them; one that cannot be read keeps the copy the graph has
	if ( serializer["materials"]["paths"].isArray() ) {
		auto& paths = serializer["materials"]["paths"];
		for ( size_t i = 0; i < graph.materials.size() && i < paths.size(); ++i ) {
			const auto path = paths[i].as<uf::stl::string>( "" );
			if ( path.empty() ) continue;
			pod::Material material;
			if ( !uf::graph::linkMaterial( graph, path, material ) ) {
				UF_MSG_WARNING( "material {} is not read: {} cannot be (its copy in {} is used)", graph.materials[i], path, filename );
				continue;
			}
			storage.materials.erase( graph.materials[i] );
			graph.materials[i] = path;
			storage.materials[path] = material;
		}
	}
	UF_DEBUG_TIMER_MULTITRACE("Processing IO");
	uf::asset::processIO( graph.streams.queue, false, true );
	// (a mesh's views are of its draws, which were read only now: made again; a streamed one's again as its buffers come)
	for ( const auto* names : { &graph.meshes, &graph.colliders } ) for ( const auto& name : *names ) storage.meshes[name].updateDescriptor();

	// a mesh read as strips: its primitives' draws, and their first level of detail (what streaming reads its indices by), are where its strips are
	for ( size_t m = 0; m < graph.meshes.size() && m < graph.primitives.size(); ++m ) {
		auto& mesh = storage.meshes[graph.meshes[m]];
		if ( mesh.topology != uf::mesh::Topology::STRIP || mesh.indirect.count == 0 || mesh.getBuffer( mesh.indirect ).empty() ) continue;
		const auto* commands = (const pod::DrawCommand*) mesh.getBuffer( mesh.indirect ).data();
		auto& primitives = storage.primitives[graph.primitives[m]];
		for ( size_t i = 0; i < primitives.size() && i < mesh.indirect.count; ++i ) {
			primitives[i].drawCommand.indices = primitives[i].lod.levels[0].indices = commands[i].indices;
			primitives[i].drawCommand.indexID = primitives[i].lod.levels[0].indexID = commands[i].indexID;
		}
	}

	// process meshes that need to be minified because I can't easily tie it to the callback
	UF_DEBUG_TIMER_MULTITRACE("Processing meshes for minification");
	for ( auto& name : meshesToMinify ) {
		storage.meshes[name].minify( uf::graph::minifyOf( graph ) );
	}

	// re-reference all transform parents
	UF_DEBUG_TIMER_MULTITRACE("Re-referencing nodes");
	for ( auto& node : graph.nodes ) {
		if ( 0 <= node.parent && node.parent < graph.nodes.size() && node.index != node.parent ) {
			node.transform.reference = &graph.nodes[node.parent].transform;
		}
	}


	uf::graph::readAmbient( graph ); // (a bake's probes beside it, when it holds none)

	// migrate
	UF_DEBUG_TIMER_MULTITRACE("Migrating storage");
	if ( graph.storage && !graph.metadata["storage"]["own"].as<bool>( false ) ) {
		auto* pointer = graph.storage;
		graph.storage = NULL;
		auto& storage = *pointer;
		auto& target = uf::graph::getStorage( graph );
		uf::graph::import( target, storage, true );
		delete pointer;
	}

	UF_DEBUG_TIMER_MULTITRACE_END("Loaded graph.");
}
}
bool uf::graph::linkMaterial( pod::Graph& graph, const uf::stl::string& path, pod::Material& material ) {
	uf::stl::vector<uf::graph::MaterialSlot> slots;
	if ( !uf::graph::readMaterial( path, material, slots ) ) return false;
	auto& storage = uf::graph::getStorage( graph );
	for ( auto& slot : slots ) {
		const auto key = path + "#" + slot.slot;
		auto image = std::find( graph.images.begin(), graph.images.end(), key );
		if ( image == graph.images.end() ) {
			ext::json::Value json;
			json["name"] = key;
			json["filename"] = slot.filename;
			if ( !slot.dtex.empty() ) {
				json["dtex"]["filename"] = slot.dtex;
				json["dtex"]["offset"] = 0;
				json["dtex"]["length"] = uf::io::size( slot.dtex );
				json["dtex"]["format"] = slot.dtexFormat;
			}
			storage.images[key] = ::decodeImage( json, graph, key );
			graph.images.emplace_back( key );
			image = graph.images.end() - 1;
		}
		auto texture = std::find( graph.textures.begin(), graph.textures.end(), key );
		if ( texture == graph.textures.end() ) {
			pod::Texture made;
			made.index = (int32_t) ( image - graph.images.begin() );
			storage.textures[key] = made;
			graph.textures.emplace_back( key );
			texture = graph.textures.end() - 1;
		}
		material.*slot.index = (int32_t) ( texture - graph.textures.begin() );
	}
	return true;
}
