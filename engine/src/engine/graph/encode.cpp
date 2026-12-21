#include <uf/engine/description/description.h>
#include <uf/engine/graph/graph.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/string/base64.h>
#include <uf/ext/xatlas/xatlas.h>
#include <uf/ext/texconv/texconv.h>
#include <uf/utils/math/physics/broadphase/bvh.h>
#include <uf/engine/asset/pack.h>
#include <uf/engine/asset/asset.h>
#include <uf/ext/meshopt/meshopt.h>
#include <uf/utils/audio/audio.h>
#include <atomic>

#if !UF_ENV_DREAMCAST
namespace {
	struct EncodingSettings : public ext::json::EncodingSettings {
		bool combined = false;
		uf::stl::string filename = "";
	};


	using Manifest = uf::graph::Manifest;

	Manifest::Animation encode( const pod::Animation& animation, uf::stl::vector<uint8_t>& outBuffer, const uf::stl::string& binFilename ) {
		Manifest::Animation said;
		said.name = animation.name;
		said.start = animation.start;
		said.end = animation.end;
		said.buffer = binFilename;

		auto appendToBuffer = [&]( const void* data, size_t size, Manifest::Animation::Count& count ) {
			count.offset = outBuffer.size();
			count.length = size;
			if ( size > 0 ) {
				const uint8_t* bytes = static_cast<const uint8_t*>(data);
				outBuffer.insert(outBuffer.end(), bytes, bytes + size);
			}
		};
		said.samplers.reserve( animation.samplers.size() );
		for ( auto& sampler : animation.samplers ) {
			auto& s = said.samplers.emplace_back();
			s.interpolator = sampler.interpolator;
			s.inputs.count = sampler.inputs.size();
			appendToBuffer( sampler.inputs.data(), sampler.inputs.size() * sizeof(float), s.inputs );
			s.outputs.count = sampler.outputs.size();
			appendToBuffer( sampler.outputs.data(), sampler.outputs.size() * sizeof(pod::Vector4f), s.outputs );
		}
		said.channels.reserve( animation.channels.size() );
		for ( auto& channel : animation.channels ) said.channels.emplace_back( Manifest::Animation::Channel{ channel.path, channel.node, channel.sampler } );
		return said;
	}
	Manifest::Skin encode( const pod::Skin& skin, uf::stl::vector<uint8_t>& outBuffer, const uf::stl::string& binFilename ) {
		Manifest::Skin said;
		said.name = skin.name;
		said.joints.assign( skin.joints.begin(), skin.joints.end() );
		said.posed = skin.posed;

		size_t matricesSize = skin.inverseBindMatrices.size() * sizeof(pod::Matrix4f);
		said.inverseBindMatrices = { binFilename, skin.inverseBindMatrices.size(), outBuffer.size(), matricesSize };
		if ( matricesSize > 0 ) {
			const uint8_t* bytes = reinterpret_cast<const uint8_t*>(skin.inverseBindMatrices.data());
			outBuffer.insert(outBuffer.end(), bytes, bytes + matricesSize);
		}
		return said;
	}

	// an input as said (its attributes' buffers by `buffer`: their places in the list written)
	Manifest::Input encode( const uf::Mesh::Input& in, const std::function<int32_t( int32_t )>& buffer, bool full = true ) {
		Manifest::Input said;
		said.count = in.count;
		said.first = in.first;
		said.size = in.size;
		said.offset = in.offset;
		said.attributes.reserve( in.attributes.size() );
		for ( auto& attribute : in.attributes ) {
			auto& a = said.attributes.emplace_back();
			auto& d = a.descriptor;
			d.offset = attribute.descriptor.offset;
			d.size = attribute.descriptor.size;
			d.format = (int32_t) attribute.descriptor.format;
			d.name = attribute.descriptor.name;
			d.type = (int32_t) attribute.descriptor.type;
			d.components = attribute.descriptor.components;
			if ( full && attribute.descriptor.quantized() ) {
				const auto& q = *attribute.descriptor.quantization;
				auto& quantized = d.quantization.emplace();
				for ( size_t i = 0; i < 4; ++i ) { quantized.scale.emplace_back( q.scale[i] ); quantized.offset.emplace_back( q.offset[i] ); }
			}
			if ( full && attribute.descriptor.encoding == uf::renderer::AttributeDescriptor::Encoding::OCTAHEDRAL ) d.encoding = "octahedral";
			a.buffer = buffer( attribute.buffer );
			a.offset = attribute.offset;
			a.stride = attribute.stride;
			a.length = attribute.length;
		}
		return said;
	}
	Manifest::Body encode( const uf::Mesh& mesh, uf::stl::vector<uint8_t>& outBuffer, const uf::stl::string& binFilename ) {
		Manifest::Body said;
		const auto same = []( int32_t buffer ) { return buffer; };
		said.inputs = { encode( mesh.vertex, same ), encode( mesh.index, same ), encode( mesh.instance, same ), encode( mesh.indirect, same ) };
		said.buffers.reserve( mesh.buffers.size() );
		for ( auto& buffer : mesh.buffers ) {
			said.buffers.emplace_back( Manifest::Range{ binFilename, outBuffer.size(), buffer.size() } );
			outBuffer.insert(outBuffer.end(), buffer.begin(), buffer.end());
		}
		return said;
	}
	// a mesh's strips (ext::meshopt::stripify): its index and draw-command inputs and their buffers alone, read in place of those of whichever of its meshes
	// is read (the whole one or the minified: the same vertices in the same order)
	Manifest::Strip encodeStrips( const uf::Mesh& mesh, uf::stl::vector<uint8_t>& outBuffer, const uf::stl::string& binFilename ) {
		Manifest::Strip said;
		said.topology = "strip";
		uf::stl::vector<int32_t> written; // the mesh's buffers it writes, in the order of its own list
		const auto place = [&]( int32_t buffer ) {
			auto at = std::find( written.begin(), written.end(), buffer );
			if ( at == written.end() ) at = written.insert( written.end(), buffer );
			return (int32_t) ( at - written.begin() );
		};
		said.inputs.index = encode( mesh.index, place, false );
		said.inputs.indirect = encode( mesh.indirect, place, false );
		for ( auto buffer : written ) {
			said.buffers.emplace_back( Manifest::Range{ binFilename, outBuffer.size(), mesh.buffers[buffer].size() } );
			outBuffer.insert( outBuffer.end(), mesh.buffers[buffer].begin(), mesh.buffers[buffer].end() );
		}
		return said;
	}
	Manifest::Node encode( const pod::Node& node, const uf::graph::ImportContext& graph ) {
		Manifest::Node said;
		const auto& nodes = graph.model->nodes;
		const bool among = &node >= nodes.data() && &node < nodes.data() + nodes.size(); // (else its root)
		said.index = among ? (int32_t) ( &node - nodes.data() ) : -1; // (its place; read by nothing)
		said.skin = node.skin < 0 ? -1 : node.skin;
		said.mesh = node.mesh < 0 ? -1 : node.mesh;
		said.parent = node.parent < 0 ? -1 : node.parent;
		said.children.assign( node.children.begin(), node.children.end() );
		said.description = node.description; // (what its entity is made from: its name and place too)
		return said;
	}
}
uf::stl::string uf::graph::save( const uf::graph::ImportContext& graph, const uf::graph::Exporter& exporter, const uf::stl::string& filename ) {
	uf::stl::string directory = uf::io::normalize( uf::io::directory( filename ) + "/" + uf::io::basename(filename) ) + "/";
	uf::stl::string target = uf::io::normalize( uf::io::directory( filename ) + "/" + uf::io::basename(filename) + ".graph" );

	const auto& model = *graph.model;
	// how it is written: as `exporter` says (an import's: its description's `exporter`, read as its import started)
	// pack: what would be written into that folder goes into <name>.pack beside it instead (its graph as msgpack, compressed by the pack)
	// into: a folder of a pack being made (uf::pack::collect), written into as packed
	const uf::stl::string into = exporter.into;
	const bool packed = into.empty() && exporter.pack;
	const bool collected = packed || !into.empty();
	if ( !into.empty() ) directory = into.ends_with( "/" ) ? into : into + "/";
	std::shared_ptr<uf::pack::Collector> collector;
	size_t collecting = 0;
	if ( packed ) {
		static std::atomic<size_t> exports = 0;
		const auto uri = FMT_FORMAT( "export{}://", exports++ ); // (a prefix of its own: two exports at once write into their own)
		collector = std::make_shared<uf::pack::Collector>();
		collecting = uf::vfs::mount( uf::pack::collect( uri, collector ) ).hash;
		directory = uri;
	}

	Manifest saved;

	::EncodingSettings settings;
	settings.encoding = exporter.encoding;
	settings.compression = exporter.compression;
	settings.pretty = exporter.pretty;
	settings.quantize = exporter.quantize;
	settings.precision = exporter.precision;
	settings.combined = exporter.combined;
	settings.filename = uf::io::normalize( directory + "/graph.json" );
	// whose variants it has: the Dreamcast's (images, sounds) unless only the PC's; an image's own unless only the Dreamcast's (where it has one)
	const bool dreamcastVariants = exporter.target != "pc";
	const bool ownImages = exporter.target != "dreamcast";
	
	if ( settings.encoding == "auto" ) settings.encoding = ext::json::PREFERRED_ENCODING;
	if ( settings.compression == "auto" ) settings.compression = ext::json::PREFERRED_COMPRESSION;
	if ( collected ) {
		settings.compression = "none"; // (the pack compresses what is not read by range)
		settings.combined = false;
	}

	const bool materialsApart = !exporter.everything;
	const uf::stl::string shared = exporter.shared.ends_with( "/" ) ? exporter.shared : exporter.shared + "/";
	const uf::stl::string materialsRoot = shared + "materials/";
	// where a material is written apart: its name as a path (a Source material's is one; a glTF model's under the model's name), a pack
	const uf::stl::string keyPrefix = !graph.model->key.empty() ? graph.model->key + ":" : uf::stl::string();
	auto materialPathOf = [&]( const uf::stl::string& name ) {
		uf::stl::string relative = !keyPrefix.empty() && name.starts_with( keyPrefix ) ? name.substr( keyPrefix.size() ) : name; // (a Source material's own path: shared with the others that use it)
		for ( auto& c : relative ) if ( c == ':' || c == '\\' ) c = '/'; else if ( !( std::isalnum( (unsigned char) c ) || c == '_' || c == '-' || c == '.' || c == '/' ) ) c = '_';
		if ( relative.find( '/' ) == uf::stl::string::npos ) relative = uf::io::basename( filename ) + "/" + relative;
		return uf::io::normalize( materialsRoot + ( materialsRoot.ends_with( "/" ) ? "" : "/" ) + relative + ".pack" );
	};

	if ( !settings.combined ) uf::io::mkdir(directory);

	// strips (on): a mesh's draws as strips too (what the PVR draws), with the BVH of them; not a mesh with levels of detail past its first (theirs
	// are of its list's indices; the first is its draw, which a reader of the strips makes theirs)
	const bool stripsWanted = exporter.strips;
	auto stripsOf = [&]( const uf::stl::string& name, const uf::Mesh& mesh, uf::Mesh& strips ) -> bool {
	#if UF_USE_MESHOPT
		if ( !stripsWanted || mesh.topology != uf::mesh::Topology::TRIANGLES ) return false;
		const auto& primitives = uf::graph::ofHolder<uf::graph::Resources>( graph ).primitives.map;
		if ( auto found = primitives.find( name ); found != primitives.end() ) {
			for ( const auto& primitive : found->second ) for ( size_t level = 1; level < 4; ++level ) if ( primitive.lod.levels[level].indices > 0 ) return false;
		}
		strips = mesh.copy();
		strips.narrowIndices(); // (as the minified mesh's)
		return ext::meshopt::stripify( strips );
	#else
		return false;
	#endif
	};
	// the import's description (not the loader's) and its key
	saved.imported = model.imported;
	saved.key = graph.model->key;
	// `sound.surfaces` waves from game archives: copied into the export (sounds/), or data/sounds/ when not everything is packed, with .adp where
	// possible; data/ ones stay as they are
	const auto* surfacesPath = model.imported ? uf::description::path( "sound.surfaces" ) : nullptr;
	uf::description::Value surfacesSaid;
	uf::sound::SurfaceSounds surfaceSounds;
	if ( surfacesPath && uf::description::find( model.imported->values, surfacesPath->hash, surfacesSaid ) && uf::description::apply( surfacesSaid, *surfacesPath, &surfaceSounds ) ) {
		uf::stl::unordered_map<uf::stl::string, uf::stl::string> copied; // where it was, where it is
		bool moved = false;
		for ( auto& events : surfaceSounds ) for ( auto& sound : events.second ) for ( auto& wave : sound.second.waves ) {
			const auto from = wave;
			if ( from.find( "://" ) == uf::stl::string::npos || !uf::vfs::layoutOf( from ).empty() ) continue;
			auto it = copied.find( from );
			if ( it == copied.end() ) {
				const auto layout = uf::asset::exportLayoutOf( from ); // (sounds/<its path>)
				const uf::stl::string to = exporter.everything ? layout : shared + layout;
				const uf::stl::string at = exporter.everything ? directory + "/" + to : to;
				uf::stl::vector<uint8_t> bytes;
				if ( !uf::vfs::read( from, bytes ) ) {
					UF_MSG_WARNING( "{}: {} is not there, its sound is not in the export", model.uri, from );
					it = copied.emplace( from, from ).first;
				} else {
					uf::io::write( at, bytes.data(), bytes.size() );
				#if UF_USE_ADP_ENCODER
					pod::PCM pcm;
					if ( dreamcastVariants && uf::audio::decode( from, pcm ) ) {
						const auto adp = uf::audio::encode( "adp", pcm );
						if ( !adp.empty() ) uf::io::write( uf::io::replace_extension( at, "adp" ), adp.data(), adp.size() );
					}
				#endif
					it = copied.emplace( from, to ).first;
				}
			}
			moved = moved || wave != it->second;
			wave = it->second;
		}
		// (the import's description with them where they are now)
		if ( moved ) {
			auto rewritten = std::make_shared<uf::description::Description>( *model.imported );
			uf::description::put( rewritten->values, *surfacesPath, &surfaceSounds );
			saved.imported = rewritten;
		}
	}

#if UF_GRAPH_LOAD_MULTITHREAD
	auto tasks = uf::thread::schedule(true);
#else
	auto tasks = uf::thread::schedule(false);
#endif
	// (looked up before the tasks that read them)
	const auto& resources = uf::graph::ofHolder<uf::graph::Resources>( graph );
	const auto& byMaterial = uf::graph::ofHolder<uf::sound::Surfaces>( graph ).byMaterial;
	const auto& probes = uf::graph::ofHolder<pod::AmbientProbes>( graph );
	const auto& layers = uf::graph::ofHolder<pod::LightLayers>( graph );

	// what of the graph's images a material written apart has: kept there only, the graph's entry for it is where it is (`<path>/<slot>.png`,
	// under the key the material's reader gives it, `<path>#<slot>`), so it is read once whichever reads it
	// the images themselves: one held as the Dreamcast's layout of it (read for a renderer that draws those) is written from its own file
	uf::stl::unordered_map<uf::stl::string, uf::Image> fullImages;
	for ( const auto& name : model.images ) {
		uf::Image full;
		if ( uf::graph::readFull( resources.images.map.at( name ), full ) ) fullImages[name] = std::move( full );
	}
	const auto wholeImage = [&]( const uf::stl::string& name ) -> const uf::Image& {
		auto it = fullImages.find( name );
		return it != fullImages.end() ? it->second : resources.images.map.at( name ).data;
	};

	struct ImageApart { uf::stl::string key, filename, dtex, dtexFormat; };
	uf::stl::unordered_map<size_t, ImageApart> imagesApart;
	if ( materialsApart ) {
		for ( const auto& name : model.materials ) {
			const auto path = materialPathOf( name );
			const auto& material = resources.materials.map.at( name );
			for ( const auto& field : uf::graph::materialTextures() ) {
				const char* slot = field.name;
				const int32_t index = material.*field.index;
				if ( index < 0 || index >= (int32_t) model.textures.size() ) continue;
				const auto& texture = resources.textures.map.at( model.textures[index] );
				if ( texture.index < 0 || texture.index >= (int32_t) model.images.size() || imagesApart.count( texture.index ) ) continue;
				const auto& image = wholeImage( model.images[texture.index] );
				imagesApart[texture.index] = ImageApart{ path + "#" + slot, path + "/" + slot + ".png", path + "/" + slot + ".dtex.png", uf::graph::dtexFormatOf( image, slot ) };
			}
		}
	}

	tasks.queue([&]{
		uf::stl::vector<pod::Material> flatMaterials;
		flatMaterials.reserve(model.materials.size());
		for ( auto& name : model.materials ) {
			flatMaterials.emplace_back(resources.materials.map.at(name));
		}

		if (!flatMaterials.empty()) {
			size_t length = flatMaterials.size() * sizeof(pod::Material);
			uf::stl::string binName = "materials.bin";
			uf::io::write(directory + "/" + binName, flatMaterials.data(), length);

			auto& said = saved.materials;
			said.names.assign( model.materials.begin(), model.materials.end() );
			said.buffer = binName;
			said.count = flatMaterials.size();
			said.length = length;
			// surfaces, by place ("" = none)
			uf::stl::vector<uf::stl::string> surfaces;
			bool surfaced = false;
			for ( const auto& name : model.materials ) {
				const auto found = byMaterial.find( name );
				surfaces.emplace_back( found != byMaterial.end() ? found->second : uf::stl::string() );
				surfaced = surfaced || found != byMaterial.end();
			}
			if ( surfaced ) said.surfaces = surfaces;
		}

		// not everything packed: each material an asset of its own under `shared`, referred to by its path (the graph keeps a copy, read when that is not there)
		if ( materialsApart ) {
			auto& paths = saved.materials.paths;
			for ( size_t i = 0; i < model.materials.size(); ++i ) {
				const auto path = materialPathOf( model.materials[i] );
				const auto& material = resources.materials.map.at( model.materials[i] );
				uf::stl::vector<std::pair<uf::stl::string, const uf::Image*>> images;
				for ( const auto& field : uf::graph::materialTextures() ) {
					const char* slot = field.name;
					const int32_t index = material.*field.index;
					if ( index < 0 || index >= (int32_t) model.textures.size() ) continue;
					const auto& texture = resources.textures.map.at( model.textures[index] );
					if ( texture.index < 0 || texture.index >= (int32_t) model.images.size() ) continue;
					images.emplace_back( slot, &wholeImage( model.images[texture.index] ) );
				}
				const bool written = uf::graph::writeMaterial( path, material, images );
				if ( !written ) UF_MSG_ERROR( "material {} could not be written to {}", model.materials[i], path );
				paths.emplace_back( written ? path : uf::stl::string() );
			}
		}
	});

	tasks.queue([&]{
		uf::stl::vector<pod::Texture> flatTextures;
		flatTextures.reserve(model.textures.size());
		for ( auto& name : model.textures ) {
			flatTextures.emplace_back(resources.textures.map.at(name));
		}

		if (!flatTextures.empty()) {
			size_t length = flatTextures.size() * sizeof(pod::Texture);
			uf::stl::string binName = "textures.bin";
			uf::io::write(directory + "/" + binName, flatTextures.data(), length);

			saved.textures.names.assign( model.textures.begin(), model.textures.end() );
			saved.textures.buffer = binName;
			saved.textures.count = flatTextures.size();
			saved.textures.length = length;
		}
	});

	tasks.queue([&]{
		if ( model.samplers.empty() ) return;
		static const char* filters[] = { "nearest", "linear" };
		static const char* addresses[] = { "repeat", "mirrored", "clamp" };
		auto& said = saved.samplers;
		said.names.assign( model.samplers.begin(), model.samplers.end() );
		said.descriptors.reserve( model.samplers.size() );
		for ( auto& name : model.samplers ) {
			auto& sampler = resources.samplers.map.at(name);
			said.descriptors.emplace_back( Manifest::Sampler{ filters[(size_t) sampler.min], filters[(size_t) sampler.mag], addresses[(size_t) sampler.u], addresses[(size_t) sampler.v], addresses[(size_t) sampler.w] } );
		}
	});

	// what is known of the light about places, for what moves
	tasks.queue([&]{
		uf::stl::vector<uint8_t> blob;
		if ( uf::graph::packAmbientProbes( probes, blob, graph.token ) ) {
			uf::stl::string binName = "ambientprobes.bin";
			uf::io::write(directory + "/" + binName, blob.data(), blob.size());
			saved.ambientProbes = { binName, blob.size() };
		}
	});

	// the lights that make the lightmaps change (Source styles, Dark animated lights), else a loaded graph has nothing to switch
	tasks.queue([&]{
		uf::stl::vector<uint8_t> blob;
		Manifest::LightLayers said;
		if ( uf::lightmap::pack( layers, model.images, said, blob ) ) {
			uf::stl::string binName = "lightlayers.bin";
			uf::io::write(directory + "/" + binName, blob.data(), blob.size());
			said.buffer = binName;
			said.length = blob.size();
			saved.lightLayers = std::move( said );
		}
	});

	tasks.queue([&]{
		uf::stl::vector<pod::Primitive> flatPrimitives;
		size_t totalPrimitives = 0;
		for ( auto& name : model.primitives ) {
			totalPrimitives += resources.primitives.map.at(name).size();
		}
		flatPrimitives.reserve(totalPrimitives);

		saved.primitives.reserve( model.primitives.size() );

		for ( size_t i = 0; i < model.primitives.size(); ++i ) {
			auto& name = model.primitives[i];
			auto& primArray = resources.primitives.map.at(name);

			size_t byteOffset = flatPrimitives.size() * sizeof(pod::Primitive);
			size_t byteLength = primArray.size() * sizeof(pod::Primitive);

			flatPrimitives.insert(flatPrimitives.end(), primArray.begin(), primArray.end());

			saved.primitives.emplace_back( Manifest::Primitive{ name, primArray.size(), byteOffset, byteLength } );
		}

		if ( !flatPrimitives.empty() ) {
			uf::stl::string binName = "primitives.bin";
			uf::io::write(directory + "/" + binName, flatPrimitives.data(), flatPrimitives.size() * sizeof(pod::Primitive));
		}
	});

	tasks.queue([&]{
		saved.meshes.reserve( model.meshes.size() );

		uf::stl::vector<uint8_t> meshesBuffer;
		uf::stl::vector<uint8_t> minBuffer;
		uf::stl::vector<uint8_t> stripBuffer;

		uf::stl::string binName = "meshes." + (settings.compression == "none" ? "bin" : settings.compression);
		uf::stl::string minBinName = "meshes.min." + (settings.compression == "none" ? "bin" : settings.compression);
		uf::stl::string stripBinName = "meshes.strip." + (settings.compression == "none" ? "bin" : settings.compression);

		for ( auto& name : model.meshes ) {
			auto& mesh = resources.meshes.map.at(name);

			auto& said = saved.meshes.emplace_back();
			static_cast<Manifest::Body&>( said ) = encode( mesh, meshesBuffer, binName );
			said.name = name;

			// to-do: properly flag this
			if ( true ) {
				uf::Mesh minMesh = mesh.copy();
				minMesh.minify( uf::graph::minifyOf( graph.importer ) );

				said.min = encode( minMesh, minBuffer, minBinName );
			}
			uf::Mesh strips;
			if ( stripsOf( name, mesh, strips ) ) said.strip = encodeStrips( strips, stripBuffer, stripBinName );
		}

		if ( !meshesBuffer.empty() ) {
			uf::io::write(directory + "/" + binName, meshesBuffer);
		}
		if ( !minBuffer.empty() ) {
			uf::io::write(directory + "/" + minBinName, minBuffer);
		}
		if ( !stripBuffer.empty() ) {
			uf::io::write(directory + "/" + stripBinName, stripBuffer);
		}

		// the collision models (uf::graph::colliderOf): meshes of their own, read whole (what a body is made of)
		uf::stl::vector<uint8_t> colliderBuffer;
		const uf::stl::string colliderBinName = "colliders." + (settings.compression == "none" ? "bin" : settings.compression);
		for ( auto& name : model.colliders ) {
			auto found = resources.meshes.map.find( name );
			if ( found == resources.meshes.map.end() ) continue;
			auto& said = saved.colliders.emplace_back();
			static_cast<Manifest::Body&>( said ) = encode( found->second, colliderBuffer, colliderBinName );
			said.name = name;
		}
		if ( !colliderBuffer.empty() ) {
			uf::io::write(directory + "/" + colliderBinName, colliderBuffer);
		}
	});

	tasks.queue([&]{
		saved.bvhs.reserve( model.meshes.size() );

		uf::stl::vector<uint8_t> buffer, stripBuffer;
		uf::stl::string binName = "bvhs." + (settings.compression == "none" ? "bin" : settings.compression);
		uf::stl::string stripBinName = "bvhs.strip." + (settings.compression == "none" ? "bin" : settings.compression);

		auto offset = 0;
		size_t stripOffset = 0;
		for ( auto& name : model.meshes ) {
			auto& mesh = resources.meshes.map.at(name);
			pod::BVH bvh;
			uf::bvh::build( bvh, mesh );

			auto length = uf::bvh::serialize( bvh, buffer, offset );

			auto& said = saved.bvhs.emplace_back();
			said.name = name;
			said.filename = binName;
			said.offset = offset;
			said.length = length;

			// (its strips' are made again as the meshes' are: the same strips)
			uf::Mesh strips;
			if ( stripsOf( name, mesh, strips ) ) {
				pod::BVH stripBvh;
				uf::bvh::build( stripBvh, strips );
				auto stripLength = uf::bvh::serialize( stripBvh, stripBuffer, stripOffset );
				said.strip = Manifest::Range{ stripBinName, stripOffset, (size_t) stripLength };
				stripOffset += stripLength;
			}

			offset += length;
		}

		if ( !buffer.empty() ) {
			uf::io::write(directory + "/" + binName, buffer);
		}
		if ( !stripBuffer.empty() ) {
			uf::io::write(directory + "/" + stripBinName, stripBuffer);
		}
	});

	tasks.queue([&]{
		uf::stl::vector<uint8_t> animsBuffer;
		uf::stl::string binName = "animations.bin";

		// (saved by their own names: what reads it puts its key before them, as uf::graph::animate looks for them)
		uf::stl::string prefix = graph.model->key;
		if ( !prefix.empty() ) prefix += ":";
		for ( auto& name : model.animations ) {
			auto& animation = resources.animations.map.at(name);
			saved.animations[!prefix.empty() && name.starts_with( prefix ) ? name.substr( prefix.size() ) : name] = encode( animation, animsBuffer, binName );
		}
		// players: their clips by the names above
		saved.players.reserve( model.players.size() );
		for ( const auto& player : model.players ) saved.players.emplace_back( Manifest::Player{ !prefix.empty() && player.name.starts_with( prefix ) ? player.name.substr( prefix.size() ) : player.name, player.skin, player.speed, !player.loop } );

		if ( !animsBuffer.empty() ) {
			uf::io::write(directory + "/" + binName, animsBuffer);
		}
	});

	tasks.queue([&]{
		saved.skins.reserve( model.skins.size() );

		uf::stl::vector<uint8_t> skinsBuffer;
		uf::stl::string binName = "skins.bin";

		for ( auto& name : model.skins ) {
			auto& skin = resources.skins.map.at(name);
			saved.skins.emplace_back( encode( skin, skinsBuffer, binName ) );
		}

		if ( !skinsBuffer.empty() ) {
			uf::io::write(directory + "/" + binName, skinsBuffer);
		}
	});

	tasks.queue([&]{
		saved.images.reserve( model.images.size() );

		uf::stl::vector<uint8_t> imagesBuffer;
		uf::stl::vector<uint8_t> dtexBuffer;
		uf::stl::string binName = "images.bin";
		uf::stl::string dtexBinName = "images.dtex.bin";

		for ( size_t i = 0; i < model.images.size(); ++i ) {
			auto& name = model.images[i];
			const auto& image = wholeImage( name );
			auto& said = saved.images.emplace_back();
			said.name = name;
			said.format = (int32_t) image.getFormat();
			said.layers = image.layers;
			// importer flags
			const auto& entry = resources.images.map.at( name );
			said.cube = entry.kind == uf::renderer::TextureKind::CUBE;
			said.lightmap = entry.lightmap;

			if ( auto apart = imagesApart.find( i ); apart != imagesApart.end() ) {
				said.key = apart->second.key;
				said.filename = apart->second.filename;
			#if UF_USE_DC_TEXCONV
				if ( dreamcastVariants ) {
					auto& dtex = said.dtex.emplace(); // (all of it)
					dtex.filename = apart->second.dtex;
					dtex.format = apart->second.dtexFormat;
				}
			#endif
				continue;
			}

			uf::stl::vector<uint8_t> dtexBytes;
			uf::stl::string dtexFormat;
		#if UF_USE_DC_TEXCONV
			if ( dreamcastVariants ) uf::graph::dtexOf( image, name, dtexBytes, dtexFormat );
		#endif
			if ( !ownImages && !dtexBytes.empty() ) {
				// (the Dreamcast's only)
			} else if ( !settings.combined ) {
				uf::stl::string f = FMT_FORMAT("image.{}.png", i );
				image.save(FMT_FORMAT("{}/{}", directory, f));
				said.filename = f;
			} else {
				uf::stl::vector<uint8_t> pngBytes;
				image.save( pngBytes );

				said.filename = binName;
				said.offset = imagesBuffer.size();
				said.length = pngBytes.size();
				imagesBuffer.insert(imagesBuffer.end(), pngBytes.begin(), pngBytes.end());
			}

			if ( dreamcastVariants && !dtexBytes.empty() ) {
				auto& dtex = said.dtex.emplace();
				dtex.filename = dtexBinName;
				dtex.offset = dtexBuffer.size();
				dtex.length = dtexBytes.size();
				dtex.format = dtexFormat;
				dtexBuffer.insert(dtexBuffer.end(), dtexBytes.begin(), dtexBytes.end());
			}
		}

		if ( settings.combined && !imagesBuffer.empty() ) {
			uf::io::write(directory + "/" + binName, imagesBuffer);
		}

	#if UF_USE_DC_TEXCONV
		if ( !dtexBuffer.empty() ) {
			uf::io::write(directory + "/" + dtexBinName, dtexBuffer);
		}
	#endif
	});

	tasks.queue([&]{
		saved.nodes.reserve( model.nodes.size() );
		for ( auto& node : model.nodes ) saved.nodes.emplace_back( encode( node, graph ) );
		saved.root = encode( model.root, graph );
	});

	uf::thread::execute( tasks );

	if ( !settings.combined ) target = uf::io::normalize( directory + "/graph.json" );
	if ( collected ) {
		// (in a pack: its bytes, graph.native as graph.json)
		const auto bytes = saved.toBytes();
		uf::io::write( uf::io::replace_extension( target, "native" ), bytes.data(), bytes.size() );
	} else uf::Serializer( saved.toJson() ).writeToFile( target );

	if ( packed ) {
		uf::pack::Manifest manifest;
		manifest.name = uf::io::basename( filename );
		manifest.kind = "model";
		manifest.root = "graph.json";
		const auto bytes = uf::pack::bytesOf( manifest );
		collector->writer.put( "pack.json", bytes.data(), bytes.size(), uf::pack::Format::NATIVE );
		uf::vfs::unmount( collecting );

		const auto file = uf::io::normalize( uf::io::directory( filename ) + "/" + uf::io::basename( filename ) + ".pack" );
		if ( !collector->writer.write( file ) ) UF_MSG_ERROR( "{} could not be written", file );
		target = file + "/graph.json";
	}
	UF_MSG_DEBUG_IN(Graph, "Saved graph to {}", target);


	return target;
}

uf::stl::string uf::graph::print( const uf::graph::ImportContext& graph ) {
	uf::stl::stringstream ss;
	const auto& model = *graph.model;
#if 1
	ss << "Graph Data:"
		"\n\tImages: " << model.images.size() << ""
		"\n\tTextures: " << model.textures.size() << ""
		"\n\tMaterials: " << model.materials.size() << ""
		"\n\tMeshes: " << model.meshes.size() << ""
		"\n\tAnimations: " << model.animations.size() << ""
		"\n\tNodes: " << model.nodes.size() << ""
		"\n";
	ss << "Graph Tree: \n";
	std::function<void(int32_t, size_t)> print = [&]( int32_t at, size_t indent ) {
		const auto& node = at < 0 ? model.root : model.nodes[at];
		for ( size_t i = 0; i < indent; ++i ) ss << "\t";
		ss << "Node[" << at << "] " << uf::graph::nameOf( graph, at ) << ":\n";
		for ( auto index : node.children ) print( index, indent + 1 );
	};
	print( -1, 1 );
#endif
	return ss.str();
}
uf::Serializer uf::graph::stats( const uf::graph::ImportContext& graph ) {
	ext::json::Value json;
	return json;
}
#endif