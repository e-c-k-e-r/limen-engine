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
		Manifest::Animation out;
		out.name = animation.name;
		out.start = animation.start;
		out.end = animation.end;
		out.buffer = binFilename;

		auto appendToBuffer = [&]( const void* data, size_t size, Manifest::Animation::Count& count ) {
			count.offset = outBuffer.size();
			count.length = size;
			if ( size > 0 ) {
				const uint8_t* bytes = static_cast<const uint8_t*>(data);
				outBuffer.insert(outBuffer.end(), bytes, bytes + size);
			}
		};
		out.samplers.reserve( animation.samplers.size() );
		for ( auto& sampler : animation.samplers ) {
			auto& s = out.samplers.emplace_back();
			s.interpolator = sampler.interpolator;
			s.inputs.count = sampler.inputs.size();
			appendToBuffer( sampler.inputs.data(), sampler.inputs.size() * sizeof(float), s.inputs );
			s.outputs.count = sampler.outputs.size();
			appendToBuffer( sampler.outputs.data(), sampler.outputs.size() * sizeof(pod::Vector4f), s.outputs );
		}
		out.channels.reserve( animation.channels.size() );
		for ( auto& channel : animation.channels ) out.channels.emplace_back( Manifest::Animation::Channel{ channel.path, channel.node, channel.sampler } );
		return out;
	}
	Manifest::Skin encode( const pod::Skin& skin, uf::stl::vector<uint8_t>& outBuffer, const uf::stl::string& binFilename ) {
		Manifest::Skin out;
		out.name = skin.name;
		out.joints.assign( skin.joints.begin(), skin.joints.end() );
		out.posed = skin.posed;

		size_t matricesSize = skin.inverseBindMatrices.size() * sizeof(pod::Matrix4f);
		out.inverseBindMatrices = { binFilename, skin.inverseBindMatrices.size(), outBuffer.size(), matricesSize };
		if ( matricesSize > 0 ) {
			const uint8_t* bytes = reinterpret_cast<const uint8_t*>(skin.inverseBindMatrices.data());
			outBuffer.insert(outBuffer.end(), bytes, bytes + matricesSize);
		}
		return out;
	}

	// a mesh input's manifest entry; buffer maps an attribute's buffer to its index in the written list
	Manifest::Input encode( const uf::Mesh::Input& in, const std::function<int32_t( int32_t )>& buffer, bool full = true ) {
		Manifest::Input out;
		out.count = in.count;
		out.first = in.first;
		out.size = in.size;
		out.offset = in.offset;
		out.attributes.reserve( in.attributes.size() );
		for ( auto& attribute : in.attributes ) {
			auto& a = out.attributes.emplace_back();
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
		return out;
	}
	Manifest::Body encode( const uf::Mesh& mesh, uf::stl::vector<uint8_t>& outBuffer, const uf::stl::string& binFilename ) {
		Manifest::Body out;
		const auto same = []( int32_t buffer ) { return buffer; };
		out.inputs = { encode( mesh.vertex, same ), encode( mesh.index, same ), encode( mesh.instance, same ), encode( mesh.indirect, same ) };
		out.buffers.reserve( mesh.buffers.size() );
		for ( auto& buffer : mesh.buffers ) {
			out.buffers.emplace_back( Manifest::Range{ binFilename, outBuffer.size(), buffer.size() } );
			outBuffer.insert(outBuffer.end(), buffer.begin(), buffer.end());
		}
		return out;
	}
	// a mesh's stripified index and draw inputs with their buffers; read over the whole or minified mesh, whose vertices are in the same order
	Manifest::Strip encodeStrips( const uf::Mesh& mesh, uf::stl::vector<uint8_t>& outBuffer, const uf::stl::string& binFilename ) {
		Manifest::Strip out;
		out.topology = "strip";
		uf::stl::vector<int32_t> written; // mesh buffer indices, in written order
		const auto place = [&]( int32_t buffer ) {
			auto at = std::find( written.begin(), written.end(), buffer );
			if ( at == written.end() ) at = written.insert( written.end(), buffer );
			return (int32_t) ( at - written.begin() );
		};
		out.inputs.index = encode( mesh.index, place, false );
		out.inputs.indirect = encode( mesh.indirect, place, false );
		for ( auto buffer : written ) {
			out.buffers.emplace_back( Manifest::Range{ binFilename, outBuffer.size(), mesh.buffers[buffer].size() } );
			outBuffer.insert( outBuffer.end(), mesh.buffers[buffer].begin(), mesh.buffers[buffer].end() );
		}
		return out;
	}
	Manifest::Node encode( const pod::Node& node, const uf::graph::ImportContext& import ) {
		Manifest::Node out;
		const auto& nodes = import.model->nodes;
		const bool among = &node >= nodes.data() && &node < nodes.data() + nodes.size(); // else the root
		out.index = among ? (int32_t) ( &node - nodes.data() ) : -1; // unread
		out.skin = node.skin < 0 ? -1 : node.skin;
		out.mesh = node.mesh < 0 ? -1 : node.mesh;
		out.parent = node.parent < 0 ? -1 : node.parent;
		out.children.assign( node.children.begin(), node.children.end() );
		out.description = node.description; // its entity's description, name and transform included
		return out;
	}
}
uf::stl::string uf::graph::save( const uf::graph::ImportContext& import, const uf::graph::Exporter& exporter, const uf::stl::string& filename ) {
	uf::stl::string directory = uf::io::normalize( uf::io::directory( filename ) + "/" + uf::io::basename(filename) ) + "/";
	uf::stl::string target = uf::io::normalize( uf::io::directory( filename ) + "/" + uf::io::basename(filename) + ".graph" );

	const auto& model = *import.model;
	// pack: the folder's files go into <name>.pack beside it instead, the graph as msgpack
	// into: a folder of a pack being collected, written as packed
	const uf::stl::string into = exporter.into;
	const bool packed = into.empty() && exporter.pack;
	const bool collected = packed || !into.empty();
	if ( !into.empty() ) directory = into.ends_with( "/" ) ? into : into + "/";
	std::shared_ptr<uf::pack::Collector> collector;
	size_t collecting = 0;
	if ( packed ) {
		static std::atomic<size_t> exports = 0;
		const auto uri = FMT_FORMAT( "export{}://", exports++ ); // unique, so concurrent exports do not collide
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
	// dreamcast image and sound variants unless the target is pc; full images unless the target is dreamcast and a dtex exists
	const bool dreamcastVariants = exporter.target != "pc";
	const bool ownImages = exporter.target != "dreamcast";
	
	if ( settings.encoding == "auto" ) settings.encoding = ext::json::PREFERRED_ENCODING;
	if ( settings.compression == "auto" ) settings.compression = ext::json::PREFERRED_COMPRESSION;
	if ( collected ) {
		settings.compression = "none"; // the pack compresses what is not read by range
		settings.combined = false;
	}

	const bool materialsApart = !exporter.everything;
	const uf::stl::string shared = exporter.shared.ends_with( "/" ) ? exporter.shared : exporter.shared + "/";
	const uf::stl::string materialsRoot = shared + "materials/";
	// a separate material's pack path: its name as a path, a glTF one under the model's name
	const uf::stl::string keyPrefix = !import.model->key.empty() ? import.model->key + ":" : uf::stl::string();
	auto materialPathOf = [&]( const uf::stl::string& name ) {
		uf::stl::string relative = !keyPrefix.empty() && name.starts_with( keyPrefix ) ? name.substr( keyPrefix.size() ) : name; // a Source material's path, shared by every map that uses it
		for ( auto& c : relative ) if ( c == ':' || c == '\\' ) c = '/'; else if ( !( std::isalnum( (unsigned char) c ) || c == '_' || c == '-' || c == '.' || c == '/' ) ) c = '_';
		if ( relative.find( '/' ) == uf::stl::string::npos ) relative = uf::io::basename( filename ) + "/" + relative;
		return uf::io::normalize( materialsRoot + ( materialsRoot.ends_with( "/" ) ? "" : "/" ) + relative + ".pack" );
	};

	if ( !settings.combined ) uf::io::mkdir(directory);

	// strips for the PVR, with their BVH; skipped for a mesh with lods past the first, which index the triangle list
	const bool stripsWanted = exporter.strips;
	auto stripsOf = [&]( const uf::stl::string& name, const uf::Mesh& mesh, uf::Mesh& strips ) -> bool {
	#if UF_USE_MESHOPT
		if ( !stripsWanted || mesh.topology != uf::mesh::Topology::TRIANGLES ) return false;
		const auto& primitives = uf::graph::ofHolder<uf::graph::Resources>( import ).primitives.map;
		if ( auto found = primitives.find( name ); found != primitives.end() ) {
			for ( const auto& primitive : found->second ) for ( size_t level = 1; level < 4; ++level ) if ( primitive.lod.levels[level].indices > 0 ) return false;
		}
		strips = mesh.copy();
		strips.narrowIndices(); // as the minified mesh's
		return ext::meshopt::stripify( strips );
	#else
		return false;
	#endif
	};
	// the import's description, not the loader's
	saved.imported = model.imported;
	saved.key = import.model->key;
	// sound.surfaces waves from game archives are copied into the export's sounds/, or shared sounds/ when not everything is packed, plus .adp; data/ ones stay
	const auto* surfacesPath = model.imported ? uf::description::path( "sound.surfaces" ) : nullptr;
	uf::description::Value surfacesValue;
	uf::sound::SurfaceSounds surfaceSounds;
	if ( surfacesPath && uf::description::find( model.imported->values, surfacesPath->hash, surfacesValue ) && uf::description::apply( surfacesValue, *surfacesPath, &surfaceSounds ) ) {
		uf::stl::unordered_map<uf::stl::string, uf::stl::string> copied; // source path -> exported path
		bool moved = false;
		for ( auto& events : surfaceSounds ) for ( auto& sound : events.second ) for ( auto& wave : sound.second.waves ) {
			const auto from = wave;
			if ( from.find( "://" ) == uf::stl::string::npos || !uf::vfs::layoutOf( from ).empty() ) continue;
			auto it = copied.find( from );
			if ( it == copied.end() ) {
				const auto layout = uf::asset::exportLayoutOf( from ); // sounds/<path>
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
		// the description with the waves' new paths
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
	// looked up before the tasks that read them
	const auto& resources = uf::graph::ofHolder<uf::graph::Resources>( import );
	const auto& byMaterial = uf::graph::ofHolder<uf::sound::Surfaces>( import ).byMaterial;
	const auto& probes = uf::graph::ofHolder<pod::AmbientProbes>( import );
	const auto& layers = uf::graph::ofHolder<pod::LightLayers>( import );

	// a separate material's images live only beside it, `<path>/<slot>.png` keyed `<path>#<slot>`, so they are read once
	// an image held as dtex is written from its full file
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

			auto& materials = saved.materials;
			materials.names.assign( model.materials.begin(), model.materials.end() );
			materials.buffer = binName;
			materials.count = flatMaterials.size();
			materials.length = length;
			// surfaces by material index, "" for none
			uf::stl::vector<uf::stl::string> surfaces;
			bool surfaced = false;
			for ( const auto& name : model.materials ) {
				const auto found = byMaterial.find( name );
				surfaces.emplace_back( found != byMaterial.end() ? found->second : uf::stl::string() );
				surfaced = surfaced || found != byMaterial.end();
			}
			if ( surfaced ) materials.surfaces = surfaces;
		}

		// not everything packed: each material is its own asset under shared, referred to by path; the graph keeps a fallback copy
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
		auto& samplers = saved.samplers;
		samplers.names.assign( model.samplers.begin(), model.samplers.end() );
		samplers.descriptors.reserve( model.samplers.size() );
		for ( auto& name : model.samplers ) {
			auto& sampler = resources.samplers.map.at(name);
			samplers.descriptors.emplace_back( Manifest::Sampler{ filters[(size_t) sampler.min], filters[(size_t) sampler.mag], addresses[(size_t) sampler.u], addresses[(size_t) sampler.v], addresses[(size_t) sampler.w] } );
		}
	});

	// ambient probes, lighting for what moves
	tasks.queue([&]{
		uf::stl::vector<uint8_t> blob;
		if ( uf::graph::packAmbientProbes( probes, blob, import.token ) ) {
			uf::stl::string binName = "ambientprobes.bin";
			uf::io::write(directory + "/" + binName, blob.data(), blob.size());
			saved.ambientProbes = { binName, blob.size() };
		}
	});

	// switchable lightmap layers, Source styles and Dark animated lights; without them a loaded graph has nothing to switch
	tasks.queue([&]{
		uf::stl::vector<uint8_t> blob;
		Manifest::LightLayers layout;
		if ( uf::lightmap::pack( layers, model.images, layout, blob ) ) {
			uf::stl::string binName = "lightlayers.bin";
			uf::io::write(directory + "/" + binName, blob.data(), blob.size());
			layout.buffer = binName;
			layout.length = blob.size();
			saved.lightLayers = std::move( layout );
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

			auto& out = saved.meshes.emplace_back();
			static_cast<Manifest::Body&>( out ) = encode( mesh, meshesBuffer, binName );
			out.name = name;

			// to-do: properly flag this
			if ( true ) {
				uf::Mesh minMesh = mesh.copy();
				minMesh.minify( uf::graph::minifyOf( import.importer ) );

				out.min = encode( minMesh, minBuffer, minBinName );
			}
			uf::Mesh strips;
			if ( stripsOf( name, mesh, strips ) ) out.strip = encodeStrips( strips, stripBuffer, stripBinName );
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

		// colliders, uf::graph::colliderOf: their own meshes, read whole
		uf::stl::vector<uint8_t> colliderBuffer;
		const uf::stl::string colliderBinName = "colliders." + (settings.compression == "none" ? "bin" : settings.compression);
		for ( auto& name : model.colliders ) {
			auto found = resources.meshes.map.find( name );
			if ( found == resources.meshes.map.end() ) continue;
			auto& out = saved.colliders.emplace_back();
			static_cast<Manifest::Body&>( out ) = encode( found->second, colliderBuffer, colliderBinName );
			out.name = name;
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

			auto& out = saved.bvhs.emplace_back();
			out.name = name;
			out.filename = binName;
			out.offset = offset;
			out.length = length;

			// stripified again as the meshes were: the same strips
			uf::Mesh strips;
			if ( stripsOf( name, mesh, strips ) ) {
				pod::BVH stripBvh;
				uf::bvh::build( stripBvh, strips );
				auto stripLength = uf::bvh::serialize( stripBvh, stripBuffer, stripOffset );
				out.strip = Manifest::Range{ stripBinName, stripOffset, (size_t) stripLength };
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

		// saved without the key prefix; the reader prefixes its own, as uf::graph::animate expects
		uf::stl::string prefix = import.model->key;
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
			auto& out = saved.images.emplace_back();
			out.name = name;
			out.format = (int32_t) image.getFormat();
			out.layers = image.layers;
			// importer flags
			const auto& entry = resources.images.map.at( name );
			out.cube = entry.kind == uf::renderer::TextureKind::CUBE;
			out.lightmap = entry.lightmap;

			if ( auto apart = imagesApart.find( i ); apart != imagesApart.end() ) {
				out.key = apart->second.key;
				out.filename = apart->second.filename;
			#if UF_USE_DC_TEXCONV
				if ( dreamcastVariants ) {
					auto& dtex = out.dtex.emplace(); // whole file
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
				// dtex only
			} else if ( !settings.combined ) {
				uf::stl::string f = FMT_FORMAT("image.{}.png", i );
				image.save(FMT_FORMAT("{}/{}", directory, f));
				out.filename = f;
			} else {
				uf::stl::vector<uint8_t> pngBytes;
				image.save( pngBytes );

				out.filename = binName;
				out.offset = imagesBuffer.size();
				out.length = pngBytes.size();
				imagesBuffer.insert(imagesBuffer.end(), pngBytes.begin(), pngBytes.end());
			}

			if ( dreamcastVariants && !dtexBytes.empty() ) {
				auto& dtex = out.dtex.emplace();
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
		for ( auto& node : model.nodes ) saved.nodes.emplace_back( encode( node, import ) );
		saved.root = encode( model.root, import );
	});

	uf::thread::execute( tasks );

	if ( !settings.combined ) target = uf::io::normalize( directory + "/graph.json" );
	if ( collected ) {
		// packed: native bytes, graph.native read as graph.json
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

uf::stl::string uf::graph::print( const uf::graph::ImportContext& import ) {
	uf::stl::stringstream ss;
	const auto& model = *import.model;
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
		ss << "Node[" << at << "] " << uf::graph::nameOf( import, at ) << ":\n";
		for ( auto index : node.children ) print( index, indent + 1 );
	};
	print( -1, 1 );
#endif
	return ss.str();
}
uf::Serializer uf::graph::stats( const uf::graph::ImportContext& import ) {
	ext::json::Value json;
	return json;
}
#endif