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

	size_t deduceFormat( const uf::stl::string& format ) {
		if ( format == "ARGB4444" ) return uf::renderer::enums::Format::R4G4B4A4_UNORM_PACK16;
		if ( format == "RGB565" ) return uf::renderer::enums::Format::R5G6B5_UNORM_PACK16;
		return 0;
	}

	// where a saved graph's image is: a region of a file (the Dreamcast's dtex one when it has it and the renderer draws those)
	struct ImageSource {
		uf::stl::string filename = "", extension = "";
		size_t offset = 0, length = 0, format = 0, layers = 1;
	};
	ImageSource sourceOf( const Manifest::Image& said, bool dtex = uf::renderer::caps().dtex ) {
		ImageSource source;
		source.layers = said.layers;
		source.format = (size_t) said.format;
		if ( dtex && said.dtex ) {
			source.filename = said.dtex->filename;
			source.extension = "dtex";
			source.offset = said.dtex->offset;
			source.length = said.dtex->length;
			source.format = deduceFormat( said.dtex->format );
			return source;
		}
		if ( !said.filename.empty() ) {
			source.filename = said.filename;
			source.extension = uf::io::extension( source.filename );
			source.offset = said.offset;
			source.length = said.length;
		}
		return source;
	}

	pod::ImageTexture decodeImage( const Manifest::Image& said, uf::graph::ImportContext& graph, uf::graph::Model& model, const uf::stl::string& key ) {
		pod::ImageTexture entry;
		auto& image = entry.data;
		const ImageSource source = sourceOf( said );
		if ( source.filename.empty() ) return entry; // (no file of it for this renderer: the Dreamcast's alone)
		const uf::stl::string& filename = source.filename;
		const uf::stl::string extension = source.extension;
		const size_t offset = source.offset, length = source.length, format = source.format, layers = source.layers;

		const auto pathOf = [&]( const uf::stl::string& filename ) { return filename.find( "://" ) != uf::stl::string::npos ? filename : uf::io::directory( graph.model->uri ) + "/" + filename; }; // (a material's of its own: where it is)
		uf::stl::string fullPath = pathOf( filename );
	#if !UF_ENV_DREAMCAST // (the Dreamcast's renderers all draw them)
		if ( extension == "dtex" ) { // (the image itself, for what does not draw the Dreamcast's)
			const ImageSource full = sourceOf( said, false );
			if ( !full.filename.empty() ) { entry.full = { pathOf( full.filename ), full.offset, full.length }; entry.fullFormat = full.format; }
		}
	#endif
		model.streams.images[key] = { fullPath, offset, length };

		bool deferred = DEFERRED(graph.streams.textures);
		if ( !deferred ) {
			size_t readLen = length > 0 ? length : uf::io::size( fullPath );
			if ( readLen > 0 ) {
				uf::asset::read( graph.reads, fullPath, offset, readLen, [&graph, key, extension, layers]( uf::stl::vector<uint8_t>&& buffer ) {
					auto& image = uf::graph::ofHolder<uf::graph::Resources>( graph ).images[key].data;
				
					uf::image::open( image, buffer, extension, false );
					uf::image::layers( image, layers );
				} );
			}
		}

		image.setFilename( fullPath );
		image.setFormat( format );

		return entry;
	}

	pod::Animation decodeAnimation( const Manifest::Animation& said, uf::graph::ImportContext& graph, uf::graph::Model& model, const uf::stl::string& animName ) {
		pod::Animation animation = {};
		animation.name = said.name;
		animation.start = said.start;
		animation.end = said.end;

		uf::stl::string binPath = "";
		if ( !said.buffer.empty() ) {
			binPath = uf::io::directory(graph.model->uri) + "/" + said.buffer;
		}

		auto& animStream = model.streams.animations[animName];

		bool deferred = DEFERRED(graph.streams.animations);
		for ( const auto& value : said.samplers ) {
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
					uf::asset::read( graph.reads, binPath, inputsOffset, inputsLen, (uint8_t*)(sampler.inputs.data()) );
				}
				if ( outputsLen > 0 ) {
					sampler.outputs.resize(outputsCount);
					uf::asset::read( graph.reads, binPath, outputsOffset, outputsLen, (uint8_t*)(sampler.outputs.data()) );
				}
			}
		}

		for ( const auto& value : said.channels ) {
			auto& channel = animation.channels.emplace_back();
			channel.path = value.path;
			channel.node = value.node;
			channel.sampler = value.sampler;
		}

		return animation;
	}

	pod::Skin decodeSkin( const Manifest::Skin& said, uf::graph::ImportContext& graph, uf::graph::Model& model, const uf::stl::string& skinName ) {
		pod::Skin skin;

		skin.name = said.name;
		skin.joints.assign( said.joints.begin(), said.joints.end() );
		skin.posed = said.posed;

		if ( !said.inverseBindMatrices.buffer.empty() ) {
			const auto& matrices = said.inverseBindMatrices;
			size_t count = matrices.count;
			size_t offset = matrices.offset;
			size_t length = matrices.length;
			uf::stl::string binPath = uf::io::directory(graph.model->uri) + "/" + matrices.buffer;

			auto& skinStream = model.streams.skins[skinName];
			skinStream.inverseBindMatrices = { binPath, offset, length };

			// read even when streamed: nothing streams them in later, and the first pose needs them
			if ( length > 0 ) {
				skin.inverseBindMatrices.resize(count);
				uf::asset::read( graph.reads, binPath, offset, length, (uint8_t*)(skin.inverseBindMatrices.data()) );
			}
		}

		return skin;
	}

	// (`whole`: read now whatever the graph streams: what a body is made of)
	void decodeMesh( const Manifest::Strip& said, uf::graph::ImportContext& graph, uf::graph::Model& model, const uf::stl::string& meshName, uf::Mesh& mesh, bool whole = false ) {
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
		input( said.inputs.vertex, mesh.vertex );
		input( said.inputs.index, mesh.index );
		input( said.inputs.instance, mesh.instance );
		input( said.inputs.indirect, mesh.indirect );
		mesh.topology = said.topology == "strip" ? uf::mesh::Topology::STRIP : uf::mesh::Topology::TRIANGLES;

		auto& meshStream = model.streams.meshes[meshName];

		mesh.buffers.reserve( said.buffers.size() );
		bool deferred = !whole && DEFERRED(graph.streams.enabled);

		for ( const auto& value : said.buffers ) {
			uf::stl::string fullPath = uf::io::directory( graph.model->uri ) + "/" + value.filename;

			mesh.buffers.emplace_back();
			meshStream.buffers.emplace_back(pod::StreamRegion{ fullPath, value.offset, value.length });
		}

		auto queue = [&]( auto& attributes ) {
			for ( auto& attr : attributes ) {
				if ( !mesh.buffers[attr.buffer].empty() ) continue;

				auto region = meshStream.buffers[attr.buffer];
				if ( region.length == 0 ) continue;

				mesh.buffers[attr.buffer].resize(region.length);
				uf::asset::read( graph.reads, region.filename, region.offset, region.length, mesh.buffers[attr.buffer].data() );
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

	void decodeBvh( const Manifest::Range& said, uf::graph::ImportContext& graph, uf::graph::Model& model, const uf::stl::string& key, pod::BVH& bvh ) {
		auto& bvhStream = model.streams.bvhs[key];

		const uf::stl::string& filename = said.filename;
		size_t offset = said.offset;
		size_t length = said.length;

		uf::stl::string fullPath = uf::io::directory( graph.model->uri ) + "/" + filename;
		bvhStream.buffer = pod::StreamRegion{ fullPath, offset, length };

		bool deferred = DEFERRED(graph.streams.enabled);
		if ( !deferred ) {
			size_t readLen = length > 0 ? length : uf::io::size( fullPath );
			if ( readLen > 0 ) {
				uf::asset::read( graph.reads, fullPath, offset, readLen, [&graph, key]( uf::stl::vector<uint8_t>&& buffer ) {
					auto& bvh = uf::graph::ofHolder<uf::graph::Resources>( graph ).bvhs[key];
					auto res = uf::bvh::deserialize( bvh, buffer );
				} );
			}
		}
	}

	pod::Node decodeNode( const Manifest::Node& said ) {
		pod::Node node = pod::Node{
			.parent = said.parent,
			.mesh = said.mesh,
			.skin = said.skin,
		};
		node.description = said.description;
		node.children.assign( said.children.begin(), said.children.end() );
		return node;
	}
}

void graphdetail::decodeSkins( const uf::stl::vector<uf::graph::Manifest::Skin>& skins, uf::graph::ImportContext& graph, uf::graph::Model& model, const uf::stl::string& key ) {
	auto& resources = uf::graph::ofHolder<uf::graph::Resources>( graph );
	model.skins.reserve( skins.size() );
	resources.skins.reserve( skins.size() );

	for ( const auto& value : skins ) {
		auto name = key + value.name;
		if ( resources.skins.map.count( name ) == 0 ) resources.skins[name] = decodeSkin( value, graph, model, name );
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

// the graph readers: by a file's name, else its extension (anything else is read as the engine's own)
namespace {
	uf::stl::unordered_map<uf::stl::string, uf::graph::reader_t>& readers() {
		static uf::stl::unordered_map<uf::stl::string, uf::graph::reader_t> map;
		return map;
	}
	void readCache( uf::graph::ImportContext& graph, const uf::stl::string& filename );

	// how a saved graph's parts are read, as its importer says: what streams ("auto": where the renderer streams, none with no radius)
	void readAsSaved( uf::graph::ImportContext& graph ) {
		auto& stream = graph.streams;
		const auto& said = graph.importer.stream;
		stream.enabled = said.enabled == uf::property::Toggle::AUTO ? uf::renderer::caps().streams : said.enabled == uf::property::Toggle::ON;
		if ( stream.enabled && said.radius <= 0.0f ) stream.enabled = false;

		stream.textures = stream.enabled && said.textures;
		stream.texturesPerReload = said.texturesPerReload;
		stream.detail = stream.textures && said.detail;
		stream.detailPerReload = said.detailPerReload;
		stream.animations = stream.enabled && said.animations;
		stream.every = said.every;
	}

	// what holds the registry a graph's parts are put in as it is read, when another graph's may be there: the scene, or the store of its own it was given
	// (none: a store its import made as it is read, or one handed to the scene's)
	uf::Component* sharedIn( uf::graph::ImportContext& graph, const uf::graph::Importer& said ) {
		if ( said.ownStorage ) return graph.store.get();
		return graph.store ? NULL : &uf::graph::holderOf( graph );
	}
	// what a model read from a file is shared as among the graphs of a registry: the file and its mtime, its entity file's folder, its importer and exporter
	// tables (its key among them), the renderer's caps that choose the form its parts are read in, whether the scene draws lightmaps
	uf::stl::string sharedAs( const uf::graph::ImportContext& graph, const uf::graph::Importer& importer, const uf::stl::string& filename ) {
		uf::graph::Exporter exporter;
		uf::description::load( uf::graph::layersOf( graph ), uf::graph::exporterTable(), &exporter );
		bool sceneLightmaps = true;
		uf::property::get( uf::scene::getCurrentScene(), "light.lightmaps", sceneLightmaps );
		const auto& caps = uf::renderer::caps();
		uf::stl::vector<uint8_t> bytes;
		uf::stl::writer out( bytes );
		out.string( filename );
		out.varint( uf::io::mtime( filename ) );
		out.string( graph.root );
		uf::property::packAll( uf::graph::Importer::properties(), &importer, out );
		uf::property::packAll( uf::graph::Exporter::ofGraph(), &exporter, out );
		for ( const bool bit : { caps.strips, caps.minified, caps.dtex, caps.streams, sceneLightmaps } ) out.u8( bit );
		return uf::stl::string( bytes.begin(), bytes.end() );
	}
	// a model its registry has built under what it is shared as, taken as it is: a share of each name it lists its own, its importer read as its builder's
	// was (over what its import made, what its graph is said to be), its parts read as they are needed where its builder's were
	bool take( uf::graph::ImportContext& graph, uf::graph::Resources& resources, const uf::stl::string& as, const uf::stl::string& filename ) {
		std::shared_ptr<const uf::graph::Model> model;
		{
			std::lock_guard<std::mutex> lock( *resources.mutex );
			const auto found = resources.shared.models.find( as );
			if ( found == resources.shared.models.end() ) return false;
			model = found->second.lock();
			// (one still being built, one whose builder's token has what it made, one a name of which went with the graphs that had it: built again)
			if ( !model || !model->built || model->tagged || !graphdetail::share( resources, *model ) ) return false;
		}
		graph.model = std::move( model ); // (named as its builder named it: its file, or its export once written)
		const auto layers = uf::graph::layersOf( graph );
		graph.importer = {};
		uf::description::load( layers, uf::graph::importerTable(), &graph.importer );
		if ( graph.model->saved ) ::readAsSaved( graph );
		else {
			graph.exporter = {};
			uf::description::load( layers, uf::graph::exporterTable(), &graph.exporter );
			graphdetail::unstreamed( graph.streams );
		}
		UF_MSG_DEBUG_IN( Graph, "{}: its model taken as built ({} nodes)", filename, graph.model->nodes.size() );
		return true;
	}
}
bool uf::graph::registerReader( const uf::stl::vector<uf::stl::string>& keys, const uf::graph::reader_t& read ) {
	for ( auto& key : keys ) ::readers()[uf::string::lowercase( key )] = read;
	// (the loader's: read, then an instance of it made on a root of its own, out of the scene, which its entity takes as it enters it: uf::graph::enter)
	return uf::asset::registerLoader<uf::graph::Staged>( uf::asset::Type::GRAPH, keys, []( uf::graph::Staged& staged, uf::asset::Payload& payload ) {
		uf::graph::ImportContext import;
		import.layers = payload.layers;
		import.root = payload.root;
		import.uri = payload.parentUri;
		uf::graph::load( import, payload.filename );
		// (its layers on its root's origin, as its entity's were as the load was asked: what its tables are read from until it enters)
		auto* root = new uf::Object;
		root->getComponent<uf::ObjectBehavior::Metadata>().system.root = import.root;
		auto& origin = root->getComponent<uf::description::Origin>();
		for ( const auto& layer : import.layers ) if ( layer ) { origin.over.emplace_back( layer.get() ); origin.own.emplace_back( layer ); }
		uf::graph::process( import, *root );
	#if !UF_ENV_DREAMCAST
		if ( import.importer.print.stats ) UF_MSG_INFO("{}", uf::graph::stats( import ));
		if ( import.importer.print.tree ) UF_MSG_INFO("{}", uf::graph::print( import ));
	#endif
		staged.roots.emplace_back( root );
		return true;
	} );
}
namespace {
	uf::stl::unordered_set<uf::stl::string>& kept() { static uf::stl::unordered_set<uf::stl::string> set; return set; }
}
void uf::graph::keepSource( const uf::stl::vector<uf::stl::string>& extensions ) { for ( const auto& e : extensions ) ::kept().insert( uf::string::lowercase( e ) ); }
bool uf::graph::keptSource( const uf::stl::string& filename ) { return ::kept().count( uf::string::lowercase( uf::io::extension( filename, -1 ) ) ) > 0; }
void uf::graph::load( uf::graph::ImportContext& graph, const uf::stl::string& filename ) {
	// how it is read and built, as what it is said to be says (as its reader reads it)
	uf::graph::Importer said;
	uf::description::load( uf::graph::layersOf( graph ), uf::graph::importerTable(), &said );
	auto* holder = ::sharedIn( graph, said );
	auto* resources = holder ? &holder->getComponent<uf::graph::Resources>() : NULL;
	const auto as = resources ? ::sharedAs( graph, said, filename ) : uf::stl::string();
	if ( resources && ::take( graph, *resources, as, filename ) ) return;

	const uf::stl::string basename = uf::string::lowercase( uf::io::uncompressed( uf::io::filename( filename ) ) );
	auto reader = ::readers().find( basename );
	if ( reader == ::readers().end() ) reader = ::readers().find( uf::string::lowercase( uf::io::extension( filename ) ) );
	if ( reader != ::readers().end() ) reader->second( graph, filename );
	else ::readCache( graph, filename );

	// shared once it is built (uf::graph::process); nothing read: not (read again, said again)
	if ( !resources || graph.model->nodes.empty() ) return;
	std::lock_guard<std::mutex> lock( *resources->mutex );
	auto& models = resources->shared.models;
	std::erase_if( models, []( const auto& pair ) { return pair.second.expired(); } );
	models[as] = graph.model;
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
		uf::graph::Manifest manifest;
		uf::graph::readManifest( payload.filename, manifest );
		const auto said = std::find_if( manifest.images.begin(), manifest.images.end(), [&]( const Manifest::Image& image ) { return image.name == name; } );
		if ( said == manifest.images.end() ) return false;
		const auto source = ::sourceOf( *said );
		if ( source.filename.empty() ) return false;
		uf::stl::vector<uint8_t> buffer;
		const uf::stl::string path = source.filename.find( "://" ) != uf::stl::string::npos ? source.filename : uf::io::directory( payload.filename ) + "/" + source.filename;
		const size_t length = source.length > 0 ? source.length : uf::io::size( path );
		if ( length == 0 || !uf::io::readAsBuffer( buffer, path, source.offset, length ) ) return false;
		uf::image::open( image, buffer, source.extension, false );
		uf::image::layers( image, source.layers );
		image.setFilename( path );
		image.setFormat( source.format );
		return !image.getPixels().empty();
	} );
} );
// a swap: the meshes read minified for the last renderer read whole for one that does not draw them so; one in memory now, one streamed out when it comes in again (its regions are the whole one's)
size_t uf::graph::readMeshesAgain( uf::Object& root ) {
	if ( !uf::graph::modelOf( root ).minified || uf::renderer::caps().minified ) return 0;
	const auto folder = root.getComponent<uf::ObjectBehavior::Metadata>().system.root;
	uf::graph::Manifest manifest;
	uf::graph::readManifest( uf::graph::modelOf( root ).uri, manifest, folder );
	uf::stl::string key = uf::graph::modelOf( root ).key;
	if ( key != "" ) key += ":";
	auto& resources = uf::graph::ofHolder<uf::graph::Resources>( root );
	const auto& residency = uf::graph::ofHolder<uf::graph::Residency>( root );
	auto& model = uf::graph::ownModel( root );
	// (read as its import read them: from where it was read, as its streams say)
	uf::graph::ImportContext again;
	again.model = uf::graph::instanceOf( root )->model;
	again.root = folder;
	const bool streamed = uf::graph::streamsOf( root ).enabled;
	size_t read = 0;
	for ( const auto& said : manifest.meshes ) {
		const auto name = key + said.name;
		auto found = resources.meshes.map.find( name );
		if ( found == resources.meshes.map.end() ) continue;
		found->second.destroy();
		found->second = uf::Mesh{};
		model.streams.meshes[name] = {};
		again.streams.enabled = streamed && residency.meshes.count( name ) > 0; // (not resident: left to be streamed in)
		decodeMesh( said, again, model, name, found->second );
		++read;
	}
	uf::asset::processIO( again.reads, false, true );
	model.minified = false;
	UF_MSG_DEBUG_IN( Graph, "{}: {} meshes read whole again (they were minified)", model.uri, read );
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
	if ( read ) UF_MSG_DEBUG_IN( Graph, "{}: {} images read as themselves again (they were the Dreamcast's)", model.uri, read );
	return read;
}
namespace {
void readCache( uf::graph::ImportContext& graph, const uf::stl::string& filename ) {
	const uf::stl::string directory = uf::io::directory( filename ) + "/";
	uf::graph::Manifest manifest;
	UF_DEBUG_TIMER_MULTITRACE_START("Reading {}", filename);
	bool refused = false;
	uf::graph::readManifest( filename, manifest, graph.root, &refused );
	uf::graph::ownModel( graph ).uri = filename;
	// one of an older form (said by readManifest): not read (half of what it is would be lost: what its importer said of it, that a map is not baked),
	// and nothing of it made, nor baked
	if ( refused ) {
		auto& model = uf::graph::ownModel( graph );
		model.lightmaps.bakeable = false;
		model.built = true;
		return;
	}
	// what it is read into, taken before its tasks start (each fills a list of it)
	auto& model = uf::graph::ownModel( graph );
	model.saved = true;
	// the import's description (all an export holds of it); its importer over it (its parts' deltas too); its key; its meshes minified where the renderer
	// draws them so (`renderer.minified` false: whole, normals too)
	model.imported = manifest.imported;
	graph.importer = {};
	uf::description::load( uf::graph::layersOf( graph ), uf::graph::importerTable(), &graph.importer );
	model.key = graph.importer.key;
	model.minified = uf::renderer::caps().minified && graph.importer.minified;

#if UF_GRAPH_LOAD_MULTITHREAD
	auto tasks = uf::thread::schedule(true);
#else
	auto tasks = uf::thread::schedule(false);
#endif

	// (read into a store of its own, merged into the scene's at the end; what the tasks write into made before them)
	auto& store = uf::graph::storeOf( graph );
	auto& resources = store.getComponent<uf::graph::Resources>();
	auto& probes = store.getComponent<pod::AmbientProbes>();
	auto& layers = store.getComponent<pod::LightLayers>();
	auto& surfaced = store.getComponent<uf::sound::Surfaces>().byMaterial; // (each material's surface)


	::readAsSaved( graph );
	uf::stl::string key = model.key;
	if ( key != "" ) key += ":";

	uf::stl::vector<uf::stl::string> meshesToMinify;
	// a renderer that draws strips reads a mesh's strips where it has them (their indices and draw commands, over the vertices of whichever mesh it reads), and
	// the BVH made of them (its triangles are where the strips have them)
	const bool preferStrips = uf::renderer::caps().strips && graph.importer.strips;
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
					auto name = key + names[i];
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
					auto name = key + names[i];
					resources.textures[name] = rawTextures[i];
					model.textures.emplace_back(name);
				}
			}
		}
		UF_DEBUG_TIMER_MULTITRACE("Read texture information");
	});

	tasks.queue([&]{
		UF_DEBUG_TIMER_MULTITRACE("Reading sampler information...");
		const auto& node = manifest.samplers;
		if ( !node.names.empty() ) {
			auto filter = []( const uf::stl::string& name ) { return name == "nearest" ? pod::TextureSampler::Filter::NEAREST : pod::TextureSampler::Filter::LINEAR; };
			auto address = []( const uf::stl::string& name ) {
				return name == "clamp" ? pod::TextureSampler::Address::CLAMP_TO_EDGE : name == "mirrored" ? pod::TextureSampler::Address::MIRRORED_REPEAT : pod::TextureSampler::Address::REPEAT;
			};
			const auto& names = node.names;
			// older caches wrote a backend's own structs to samplers.bin instead: those samplers keep the defaults
			const auto& descriptors = node.descriptors;
			bool described = descriptors.size() == names.size();

			model.samplers.reserve(names.size());
			resources.samplers.reserve(names.size());

			for (size_t i = 0; i < names.size(); ++i) {
				auto name = key + names[i];
				auto& sampler = resources.samplers[name];
				if ( described ) {
					const auto& d = descriptors[i];
					sampler.min = filter( d.min );
					sampler.mag = filter( d.mag );
					sampler.u = address( d.u );
					sampler.v = address( d.v );
					sampler.w = address( d.w );
				}
				model.samplers.emplace_back(name);
			}
		}
		UF_DEBUG_TIMER_MULTITRACE("Read sampler information");
	});

	tasks.queue([&]{
		const auto& node = manifest.ambientProbes;
		if ( !node.buffer.empty() ) {
			uf::stl::vector<uint8_t> blob;
			if ( uf::io::readAsBuffer( blob, directory + node.buffer ) ) {
				if ( !uf::graph::unpackAmbientProbes( blob, probes, uf::graph::tokenOf( graph ) ) ) UF_MSG_WARNING("The ambient probes of {} are not whole", directory);
			}
		}
	});
	tasks.queue([&]{
		const auto& node = manifest.lightLayers;
		if ( !node.buffer.empty() ) {
			uf::stl::vector<uint8_t> blob;
			if ( uf::io::readAsBuffer( blob, directory + node.buffer ) ) {
				if ( uf::lightmap::unpack( node, blob, key, layers ) ) {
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

		model.primitives.reserve( count );
		resources.primitives.reserve( count );

		for ( const auto& value : manifest.primitives ) {
			auto name = key + value.name;

			model.primitives.emplace_back(name);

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
			// (an image a material written apart has: under the key that material's reader gives it, shared with any graph that uses it)
			auto name = !value.key.empty() ? value.key : key + value.name;

			//UF_DEBUG_TIMER_MULTITRACE("Reading image={}", name);
			auto& entry = resources.images[name] = decodeImage( value, graph, model, name );
			if ( value.cube ) entry.kind = uf::renderer::TextureKind::CUBE;
			entry.lightmap = value.lightmap;
			model.images.emplace_back(name);
		}

		UF_DEBUG_TIMER_MULTITRACE("Read images");
	});

	tasks.queue([&]{
		UF_DEBUG_TIMER_MULTITRACE("Reading meshes...");
		model.meshes.reserve( manifest.meshes.size() );
		resources.meshes.reserve( manifest.meshes.size() );

		const bool preferMinified = model.minified;

		for ( const auto& value : manifest.meshes ) {
			auto name = key + value.name;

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
				decodeMesh( stripped, graph, model, name, resources.meshes[name] );
			} else decodeMesh( body, graph, model, name, resources.meshes[name] );
			model.meshes.emplace_back(name);

			if ( preferMinified && !hasMinifiedAsset && !graph.streams.enabled )
				meshesToMinify.emplace_back( name );
		}
		// the collision models, read whole (in this task: they are the registry's meshes too)
		for ( const auto& value : manifest.colliders ) {
			auto name = key + value.name;
			decodeMesh( value, graph, model, name, resources.meshes[name], true );
			model.colliders.emplace_back( name );
		}

		UF_DEBUG_TIMER_MULTITRACE("Read meshes");
	});

	tasks.queue([&]{
		UF_DEBUG_TIMER_MULTITRACE("Reading BVHs...");
		resources.bvhs.reserve( manifest.bvhs.size() );
		for ( const auto& value : manifest.bvhs ) {
			auto name = key + value.name;
			decodeBvh( preferStrips && value.strip ? *value.strip : (const Manifest::Range&) value, graph, model, name, resources.bvhs[name] );
		}

		UF_DEBUG_TIMER_MULTITRACE("Read BVHs");
	});

	tasks.queue([&]{
		UF_DEBUG_TIMER_MULTITRACE("Reading animation information...");
		const auto& animations = manifest.animations;
		// (one saved with the key it had then before its name: that key let go)
		uf::stl::string saved = manifest.key;
		if ( !saved.empty() ) saved += ":";
		const auto named = [&]( const uf::stl::string& name ) { return key + ( !saved.empty() && name.starts_with( saved ) ? name.substr( saved.size() ) : name ); };

		if ( !animations.empty() ) {
			resources.animations.reserve( animations.size() );
			for ( const auto& [ rawName, value ] : animations ) {
				auto name = named( rawName );
				resources.animations[name] = decodeAnimation( value, graph, model, name );
				model.animations.emplace_back(name);
			}
		}
		// players: their clips by those names
		model.players.reserve( manifest.players.size() );
		for ( const auto& said : manifest.players ) {
			auto& player = model.players.emplace_back();
			player.name = named( said.name );
			player.skin = said.skin; player.speed = said.speed; player.loop = !said.once;
		}
		UF_DEBUG_TIMER_MULTITRACE("Read animations");
	});

	tasks.queue([&]{
		UF_DEBUG_TIMER_MULTITRACE("Reading skinning information...");
		graphdetail::decodeSkins( manifest.skins, graph, model, key );
		UF_DEBUG_TIMER_MULTITRACE("Read skins");
	});

	tasks.queue([&]{
		UF_DEBUG_TIMER_MULTITRACE("Reading nodes...");
		model.nodes.reserve( manifest.nodes.size() );
		for ( const auto& value : manifest.nodes ) model.nodes.emplace_back( decodeNode( value ) );
		model.root = decodeNode( manifest.root );
		UF_DEBUG_TIMER_MULTITRACE("Read nodes");
	});

	UF_DEBUG_TIMER_MULTITRACE("Executing tasks");
	uf::thread::execute( tasks );

	// materials that are assets of their own (materials.paths): read from there under their paths, their images and textures the graph's under
	// `<path>#<slot>`; another graph that uses one has the same keys, so shares them; one that cannot be read keeps the copy the graph has
	{
		const auto& paths = manifest.materials.paths;
		for ( size_t i = 0; i < model.materials.size() && i < paths.size(); ++i ) {
			const auto& path = paths[i];
			if ( path.empty() ) continue;
			pod::Material material;
			if ( !uf::graph::linkMaterial( graph, path, material ) ) {
				UF_MSG_WARNING( "material {} is not read: {} cannot be (its copy in {} is used)", model.materials[i], path, filename );
				continue;
			}
			resources.materials.erase( model.materials[i] );
			model.materials[i] = path;
			resources.materials[path] = material;
		}
	}
	UF_DEBUG_TIMER_MULTITRACE("Processing IO");
	uf::asset::processIO( graph.reads, false, true );
	// (a mesh's views are of its draws, which were read only now: made again; a streamed one's again as its buffers come)
	for ( const auto* names : { &model.meshes, &model.colliders } ) for ( const auto& name : *names ) resources.meshes[name].updateDescriptor();

	// a mesh read as strips: its primitives' draws, and their first level of detail (what streaming reads its indices by), are where its strips are
	for ( size_t m = 0; m < model.meshes.size() && m < model.primitives.size(); ++m ) {
		auto& mesh = resources.meshes[model.meshes[m]];
		if ( mesh.topology != uf::mesh::Topology::STRIP || mesh.indirect.count == 0 || mesh.getBuffer( mesh.indirect ).empty() ) continue;
		const auto* commands = (const pod::DrawCommand*) mesh.getBuffer( mesh.indirect ).data();
		auto& primitives = resources.primitives[model.primitives[m]];
		for ( size_t i = 0; i < primitives.size() && i < mesh.indirect.count; ++i ) {
			primitives[i].drawCommand.indices = primitives[i].lod.levels[0].indices = commands[i].indices;
			primitives[i].drawCommand.indexID = primitives[i].lod.levels[0].indexID = commands[i].indexID;
		}
	}

	// process meshes that need to be minified because I can't easily tie it to the callback
	UF_DEBUG_TIMER_MULTITRACE("Processing meshes for minification");
	for ( auto& name : meshesToMinify ) {
		resources.meshes[name].minify( uf::graph::minifyOf( graph.importer ) );
	}


	uf::graph::readAmbient( graph ); // (a bake's probes beside it, when it holds none)

	// what it read merged into the scene's (unless it keeps a store of its own: its importer's `ownStorage`)
	UF_DEBUG_TIMER_MULTITRACE("Migrating storage");
	if ( !graph.importer.ownStorage ) uf::graph::import( graph );

	UF_DEBUG_TIMER_MULTITRACE_END("Loaded graph.");
}
}
bool uf::graph::linkMaterial( uf::graph::ImportContext& graph, const uf::stl::string& path, pod::Material& material ) {
	uf::stl::vector<uf::graph::MaterialSlot> slots;
	if ( !uf::graph::readMaterial( path, material, slots ) ) return false;
	auto& resources = uf::graph::ofHolder<uf::graph::Resources>( graph );
	auto& model = uf::graph::ownModel( graph );
	for ( auto& slot : slots ) {
		const auto key = path + "#" + slot.slot;
		auto image = std::find( model.images.begin(), model.images.end(), key );
		if ( image == model.images.end() ) {
			Manifest::Image said;
			said.name = key;
			said.filename = slot.filename;
			if ( !slot.dtex.empty() ) {
				auto& dtex = said.dtex.emplace();
				dtex.filename = slot.dtex;
				dtex.length = uf::io::size( slot.dtex );
				dtex.format = slot.dtexFormat;
			}
			resources.images[key] = ::decodeImage( said, graph, model, key );
			model.images.emplace_back( key );
			image = model.images.end() - 1;
		}
		auto texture = std::find( model.textures.begin(), model.textures.end(), key );
		if ( texture == model.textures.end() ) {
			pod::Texture made;
			made.index = (int32_t) ( image - model.images.begin() );
			resources.textures[key] = made;
			model.textures.emplace_back( key );
			texture = model.textures.end() - 1;
		}
		material.*slot.index = (int32_t) ( texture - model.textures.begin() );
	}
	return true;
}
