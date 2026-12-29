#include <limen/engine/description/description.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/animated.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/thread/thread.h>
#include <limen/utils/string/base64.h>
#include <limen/ext/xatlas/xatlas.h>
#include <limen/ext/texconv/texconv.h>
#include <limen/utils/math/physics/broadphase/bvh.h>
#include <limen/engine/asset/pack.h>
#include <limen/engine/asset/asset.h>
#include <limen/ext/meshopt/meshopt.h>
#include <limen/utils/audio/audio.h>
#include <atomic>

#if !LIMEN_ENV_DREAMCAST
namespace {
	using Manifest = limen::graph::Manifest;

	Manifest::Animation encode( const pod::Animation& animation, limen::stl::vector<uint8_t>& outBuffer, const limen::stl::string& binFilename ) {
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
		out.grid = animation.grid; out.additive = animation.additive; out.local = animation.local; out.weights = animation.weights; out.layers = animation.layers;
		out.motion = animation.motion;
		return out;
	}
	Manifest::Skin encode( const pod::Skin& skin, limen::stl::vector<uint8_t>& outBuffer, const limen::stl::string& binFilename ) {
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
	Manifest::Input encode( const limen::Mesh::Input& in, const std::function<int32_t( int32_t )>& buffer, bool full = true ) {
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
			if ( full && attribute.descriptor.encoding == limen::renderer::AttributeDescriptor::Encoding::OCTAHEDRAL ) d.encoding = "octahedral";
			a.buffer = buffer( attribute.buffer );
			a.offset = attribute.offset;
			a.stride = attribute.stride;
			a.length = attribute.length;
		}
		return out;
	}
	Manifest::Body encode( const limen::Mesh& mesh, limen::stl::vector<uint8_t>& outBuffer, const limen::stl::string& binFilename ) {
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
	Manifest::Strip encodeStrips( const limen::Mesh& mesh, limen::stl::vector<uint8_t>& outBuffer, const limen::stl::string& binFilename ) {
		Manifest::Strip out;
		out.topology = "strip";
		limen::stl::vector<int32_t> written; // mesh buffer indices, in written order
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
	Manifest::Node encode( const pod::Node& node ) {
		Manifest::Node out;
		out.skin = node.skin < 0 ? -1 : node.skin;
		out.mesh = node.mesh < 0 ? -1 : node.mesh;
		out.parent = node.parent < 0 ? -1 : node.parent;
		out.children.assign( node.children.begin(), node.children.end() );
		out.description = node.description; // its entity's description, name and transform included; kept alive by the model
		return out;
	}
}
limen::stl::string limen::graph::save( const limen::graph::ImportContext& import, const limen::graph::Exporter& exporter, const limen::stl::string& filename ) {
	limen::stl::string directory = limen::io::normalize( limen::io::directory( filename ) + "/" + limen::io::basename(filename) ) + "/";

	const auto& model = *import.model;
	// pack: the folder's files go into <name>.pack beside it instead, the graph as msgpack
	// into: a folder of a pack being collected, written as packed
	const limen::stl::string into = exporter.into;
	const bool packed = into.empty() && exporter.pack;
	const bool collected = packed || !into.empty();
	if ( !into.empty() ) directory = into.ends_with( "/" ) ? into : into + "/";
	std::shared_ptr<limen::pack::Collector> collector;
	size_t collecting = 0;
	if ( packed ) {
		static std::atomic<size_t> exports = 0;
		const auto uri = FMT_FORMAT( "export{}://", exports++ ); // unique, so concurrent exports do not collide
		collector = std::make_shared<limen::pack::Collector>();
		collecting = limen::vfs::mount( limen::pack::collect( uri, collector ) ).hash;
		directory = uri;
	}

	Manifest saved;

	// dreamcast image and sound variants unless the target is pc; full images unless the target is dreamcast and a dtex exists
	const bool dreamcastVariants = exporter.target != "pc";
	const bool ownImages = exporter.target != "dreamcast";
	// the pack compresses what is not read by range
	const limen::stl::string compression = collected ? "none" : exporter.compression == "auto" ? ext::json::PREFERRED_COMPRESSION : exporter.compression;
	const limen::stl::string compressed = compression == "none" ? "bin" : compression; // buffers' extension

	const bool materialsApart = !exporter.everything;
	// a material an animated texture of which it draws stays the graph's, its frames being the graph's images
	limen::stl::unordered_set<limen::stl::string> animated;
	if ( materialsApart && model.imported ) {
		limen::graph::TextureAnimations animations;
		limen::description::load( { model.imported.get() }, limen::graph::TextureAnimations::properties(), &animations );
		for ( const auto& animation : animations.list ) animated.insert( animation.texture );
	}
	const auto animates = [&]( const pod::Material& material ) {
		for ( const auto& field : limen::graph::materialTextures() ) {
			const int32_t index = material.*field.index;
			if ( 0 <= index && index < (int32_t) model.textures.size() && animated.count( model.textures[index] ) ) return true;
		}
		return false;
	};
	const limen::stl::string shared = exporter.shared.ends_with( "/" ) ? exporter.shared : exporter.shared + "/";
	const limen::stl::string materialsRoot = shared + "materials/";
	// a separate material's pack path: its name as a path, a glTF one under its model's own path (scene://dev/world.glb's under scene/dev/world/), so two
	// models never share a folder and one model's are the same wherever it is exported from
	const limen::stl::string keyPrefix = !import.model->key.empty() ? import.model->key + ":" : limen::stl::string();
	// names are written without the key: the reader prefixes its own
	const auto unkeyed = [&]( const limen::stl::string& name ) { return !keyPrefix.empty() && name.starts_with( keyPrefix ) ? name.substr( keyPrefix.size() ) : name; };
	const auto asPath = []( const limen::stl::string& name ) {
		limen::stl::string relative = limen::string::replace( name, "://", "/", false ); // a scheme a folder
		for ( auto& c : relative ) if ( c == ':' || c == '\\' ) c = '/'; else if ( !( std::isalnum( (unsigned char) c ) || c == '_' || c == '-' || c == '.' || c == '/' ) ) c = '_';
		return relative;
	};
	const auto modelFolder = asPath( limen::asset::exportBase( model.uri.empty() ? filename : model.uri ) );
	auto materialPathOf = [&]( const limen::stl::string& name ) {
		limen::stl::string relative = asPath( unkeyed( name ) ); // a Source material's path, shared by every map that uses it
		if ( relative.find( '/' ) == limen::stl::string::npos ) relative = modelFolder + "/" + relative;
		return limen::io::normalize( materialsRoot + ( materialsRoot.ends_with( "/" ) ? "" : "/" ) + relative + LIMEN_PACK_SUFFIX );
	};
	// names the source left without the key (a game's material paths): the reader keeps them as they are
	if ( !keyPrefix.empty() ) {
		limen::stl::unordered_set<limen::stl::string> noted;
		const auto note = [&]( const limen::stl::string& name ) { if ( !name.starts_with( keyPrefix ) && noted.insert( name ).second ) saved.shared.emplace_back( name ); };
		for ( const auto* names : { &model.materials, &model.textures, &model.images, &model.meshes, &model.colliders, &model.animations, &model.skins } ) for ( const auto& name : *names ) note( name );
		for ( const auto& player : model.players ) note( player.name );
	}

	limen::io::mkdir(directory);

	// strips for the PVR, with their BVH; skipped for a mesh with lods past the first, which index the triangle list
	const bool stripsWanted = exporter.strips;
	auto stripsOf = [&]( const limen::stl::string& name, const limen::Mesh& mesh, limen::Mesh& strips ) -> bool {
	#if LIMEN_USE_MESHOPT
		if ( !stripsWanted || mesh.topology != limen::mesh::Topology::TRIANGLES ) return false;
		const auto& primitives = limen::graph::ofHolder<limen::graph::Resources>( import ).primitives.map;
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
	saved.imported = model.imported.get();
	// sound.surfaces waves from game archives are copied into the export's sounds/, or shared sounds/ when not everything is packed, plus .adp; data/ ones stay
	const auto* surfacesPath = model.imported ? limen::description::path( "sound.surfaces" ) : nullptr;
	limen::description::Value surfacesValue;
	limen::sound::SurfaceSounds surfaceSounds;
	if ( surfacesPath && limen::description::find( model.imported->values, surfacesPath->hash, surfacesValue ) && limen::description::apply( surfacesValue, *surfacesPath, &surfaceSounds ) ) {
		limen::stl::unordered_map<limen::stl::string, limen::stl::string> copied; // source path -> exported path
		bool moved = false;
		for ( auto& events : surfaceSounds ) for ( auto& sound : events.second ) for ( auto& wave : sound.second.waves ) {
			const auto from = wave;
			if ( from.find( "://" ) == limen::stl::string::npos || !limen::vfs::layoutOf( from ).empty() ) continue;
			auto it = copied.find( from );
			if ( it == copied.end() ) {
				const auto layout = limen::asset::exportLayoutOf( from ); // sounds/<path>
				const limen::stl::string to = exporter.everything ? layout : shared + layout;
				const limen::stl::string at = exporter.everything ? directory + "/" + to : to;
				limen::stl::vector<uint8_t> bytes;
				if ( !limen::vfs::read( from, bytes ) ) {
					LIMEN_MSG_WARNING( "{}: {} is not there, its sound is not in the export", model.uri, from );
					it = copied.emplace( from, from ).first;
				} else {
					limen::io::write( at, bytes.data(), bytes.size() );
				#if LIMEN_USE_ADP_ENCODER
					pod::PCM pcm;
					if ( dreamcastVariants && limen::audio::decode( from, pcm ) ) {
						const auto adp = limen::audio::encode( "adp", pcm );
						if ( !adp.empty() ) limen::io::write( limen::io::replace_extension( at, "adp" ), adp.data(), adp.size() );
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
			auto rewritten = std::make_shared<limen::description::Description>( *model.imported );
			limen::description::put( rewritten->values, *surfacesPath, &surfaceSounds );
			saved.descriptions.emplace_back( rewritten );
			saved.imported = rewritten.get();
		}
	}

#if LIMEN_GRAPH_LOAD_MULTITHREAD
	auto tasks = limen::thread::schedule(true);
#else
	auto tasks = limen::thread::schedule(false);
#endif
	// looked up before the tasks that read them
	const auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
	const auto& byMaterial = limen::graph::ofHolder<limen::sound::Surfaces>( import ).byMaterial;
	const auto& probes = limen::graph::ofHolder<pod::AmbientProbes>( import );
	const auto& layers = limen::graph::ofHolder<pod::LightLayers>( import );

	// a separate material's images live only beside it, `<path>/<slot>.png` keyed `<path>#<slot>`, so they are read once
	// an image held as dtex is written from its full file
	limen::stl::unordered_map<limen::stl::string, pod::Image> fullImages;
	for ( const auto& name : model.images ) {
		pod::Image full;
		if ( limen::graph::readFull( resources.images.map.at( name ), full ) ) fullImages[name] = std::move( full );
	}
	const auto wholeImage = [&]( const limen::stl::string& name ) -> const pod::Image& {
		auto it = fullImages.find( name );
		return it != fullImages.end() ? it->second : resources.images.map.at( name ).data;
	};

	struct ImageApart { limen::stl::string key, filename, dtex, dtexFormat; };
	limen::stl::unordered_map<size_t, ImageApart> imagesApart;
	if ( materialsApart ) {
		for ( const auto& name : model.materials ) {
			const auto path = materialPathOf( name );
			const auto& material = resources.materials.map.at( name );
			if ( animates( material ) ) continue;
			for ( const auto& field : limen::graph::materialTextures() ) {
				const char* slot = field.name;
				const int32_t index = material.*field.index;
				if ( index < 0 || index >= (int32_t) model.textures.size() ) continue;
				const auto& texture = resources.textures.map.at( model.textures[index] );
				if ( texture.index < 0 || texture.index >= (int32_t) model.images.size() || imagesApart.count( texture.index ) ) continue;
				const auto& image = wholeImage( model.images[texture.index] );
				imagesApart[texture.index] = ImageApart{ path + "#" + slot, path + "/" + slot + ".png", path + "/" + slot + ".dtex.png", limen::graph::dtexFormatOf( image, slot ) };
			}
		}
	}

	tasks.queue([&]{
		limen::stl::vector<pod::Material> flatMaterials;
		flatMaterials.reserve(model.materials.size());
		for ( auto& name : model.materials ) {
			flatMaterials.emplace_back(resources.materials.map.at(name));
		}

		if (!flatMaterials.empty()) {
			size_t length = flatMaterials.size() * sizeof(pod::Material);
			limen::stl::string binName = "materials.bin";
			limen::io::write(directory + "/" + binName, flatMaterials.data(), length);

			auto& materials = saved.materials;
			for ( const auto& name : model.materials ) materials.names.emplace_back( unkeyed( name ) );
			materials.buffer = binName;
			// surfaces by material index, "" for none
			limen::stl::vector<limen::stl::string> surfaces;
			bool surfaced = false;
			for ( const auto& name : model.materials ) {
				const auto found = byMaterial.find( name );
				surfaces.emplace_back( found != byMaterial.end() ? found->second : limen::stl::string() );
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
				if ( animates( material ) ) { paths.emplace_back(); continue; }
				limen::stl::vector<std::pair<limen::stl::string, const pod::Image*>> images;
				for ( const auto& field : limen::graph::materialTextures() ) {
					const char* slot = field.name;
					const int32_t index = material.*field.index;
					if ( index < 0 || index >= (int32_t) model.textures.size() ) continue;
					const auto& texture = resources.textures.map.at( model.textures[index] );
					if ( texture.index < 0 || texture.index >= (int32_t) model.images.size() ) continue;
					images.emplace_back( slot, &wholeImage( model.images[texture.index] ) );
				}
				const bool written = limen::graph::writeMaterial( path, material, images );
				if ( !written ) LIMEN_MSG_ERROR( "material {} could not be written to {}", model.materials[i], path );
				paths.emplace_back( written ? path : limen::stl::string() );
			}
		}
	});

	tasks.queue([&]{
		limen::stl::vector<pod::Texture> flatTextures;
		flatTextures.reserve(model.textures.size());
		for ( auto& name : model.textures ) {
			flatTextures.emplace_back(resources.textures.map.at(name));
		}

		if (!flatTextures.empty()) {
			size_t length = flatTextures.size() * sizeof(pod::Texture);
			limen::stl::string binName = "textures.bin";
			limen::io::write(directory + "/" + binName, flatTextures.data(), length);

			for ( const auto& name : model.textures ) saved.textures.names.emplace_back( unkeyed( name ) );
			saved.textures.buffer = binName;
		}
	});

	// ambient probes, lighting for what moves
	tasks.queue([&]{
		limen::stl::vector<uint8_t> blob;
		if ( limen::graph::packAmbientProbes( probes, blob, import.token ) ) {
			limen::stl::string binName = "ambientprobes.bin";
			limen::io::write(directory + "/" + binName, blob.data(), blob.size());
			saved.ambientProbes = { binName };
		}
	});

	// switchable lightmap layers, Source styles and Dark animated lights; without them a loaded graph has nothing to switch
	tasks.queue([&]{
		limen::stl::vector<uint8_t> blob;
		Manifest::LightLayers layout;
		if ( limen::lightmap::pack( layers, model.images, keyPrefix, layout, blob ) ) {
			limen::stl::string binName = "lightlayers.bin";
			limen::io::write(directory + "/" + binName, blob.data(), blob.size());
			layout.buffer = binName;
			saved.lightLayers = std::move( layout );
		}
	});

	tasks.queue([&]{
		// each mesh's draws, under its name
		limen::stl::vector<pod::Primitive> flatPrimitives;
		size_t totalPrimitives = 0;
		for ( auto& name : model.meshes ) {
			if ( const auto found = resources.primitives.map.find( name ); found != resources.primitives.map.end() ) totalPrimitives += found->second.size();
		}
		flatPrimitives.reserve(totalPrimitives);

		saved.primitives.reserve( model.meshes.size() );

		for ( const auto& name : model.meshes ) {
			const auto found = resources.primitives.map.find( name );
			if ( found == resources.primitives.map.end() ) continue;
			auto& primArray = found->second;

			size_t byteOffset = flatPrimitives.size() * sizeof(pod::Primitive);

			flatPrimitives.insert(flatPrimitives.end(), primArray.begin(), primArray.end());

			saved.primitives.emplace_back( Manifest::Primitive{ unkeyed( name ), primArray.size(), byteOffset } );
		}

		if ( !flatPrimitives.empty() ) {
			limen::stl::string binName = "primitives.bin";
			limen::io::write(directory + "/" + binName, flatPrimitives.data(), flatPrimitives.size() * sizeof(pod::Primitive));
		}
	});

	tasks.queue([&]{
		saved.meshes.reserve( model.meshes.size() );

		limen::stl::vector<uint8_t> meshesBuffer;
		limen::stl::vector<uint8_t> minBuffer;
		limen::stl::vector<uint8_t> stripBuffer;

		limen::stl::string binName = "meshes." + compressed;
		limen::stl::string minBinName = "meshes.min." + compressed;
		limen::stl::string stripBinName = "meshes.strip." + compressed;

		for ( auto& name : model.meshes ) {
			auto& mesh = resources.meshes.map.at(name);

			auto& out = saved.meshes.emplace_back();
			static_cast<Manifest::Body&>( out ) = encode( mesh, meshesBuffer, binName );
			out.name = unkeyed( name );

			// to-do: properly flag this
			if ( true ) {
				limen::Mesh minMesh = mesh.copy();
				minMesh.minify( limen::graph::minifyOf( import.importer ) );

				out.min = encode( minMesh, minBuffer, minBinName );
			}
			limen::Mesh strips;
			if ( stripsOf( name, mesh, strips ) ) out.strip = encodeStrips( strips, stripBuffer, stripBinName );
		}

		if ( !meshesBuffer.empty() ) {
			limen::io::write(directory + "/" + binName, meshesBuffer);
		}
		if ( !minBuffer.empty() ) {
			limen::io::write(directory + "/" + minBinName, minBuffer);
		}
		if ( !stripBuffer.empty() ) {
			limen::io::write(directory + "/" + stripBinName, stripBuffer);
		}

		// colliders, limen::graph::colliderOf: their own meshes, read whole
		limen::stl::vector<uint8_t> colliderBuffer;
		const limen::stl::string colliderBinName = "colliders." + compressed;
		for ( auto& name : model.colliders ) {
			auto found = resources.meshes.map.find( name );
			if ( found == resources.meshes.map.end() ) continue;
			auto& out = saved.colliders.emplace_back();
			static_cast<Manifest::Body&>( out ) = encode( found->second, colliderBuffer, colliderBinName );
			out.name = unkeyed( name );
		}
		if ( !colliderBuffer.empty() ) {
			limen::io::write(directory + "/" + colliderBinName, colliderBuffer);
		}
	});

	tasks.queue([&]{
		saved.bvhs.reserve( model.meshes.size() );

		limen::stl::vector<uint8_t> buffer, stripBuffer;
		limen::stl::string binName = "bvhs." + compressed;
		limen::stl::string stripBinName = "bvhs.strip." + compressed;

		auto offset = 0;
		size_t stripOffset = 0;
		for ( auto& name : model.meshes ) {
			auto& mesh = resources.meshes.map.at(name);
			pod::BVH bvh;
			limen::bvh::build( bvh, mesh );

			auto length = limen::bvh::serialize( bvh, buffer, offset );

			auto& out = saved.bvhs.emplace_back();
			out.name = unkeyed( name );
			out.filename = binName;
			out.offset = offset;
			out.length = length;

			// stripified again as the meshes were: the same strips
			limen::Mesh strips;
			if ( stripsOf( name, mesh, strips ) ) {
				pod::BVH stripBvh;
				limen::bvh::build( stripBvh, strips );
				auto stripLength = limen::bvh::serialize( stripBvh, stripBuffer, stripOffset );
				out.strip = Manifest::Range{ stripBinName, stripOffset, (size_t) stripLength };
				stripOffset += stripLength;
			}

			offset += length;
		}

		if ( !buffer.empty() ) {
			limen::io::write(directory + "/" + binName, buffer);
		}
		if ( !stripBuffer.empty() ) {
			limen::io::write(directory + "/" + stripBinName, stripBuffer);
		}
	});

	tasks.queue([&]{
		limen::stl::vector<uint8_t> animsBuffer;
		limen::stl::string binName = "animations.bin";

		for ( auto& name : model.animations ) {
			auto& animation = resources.animations.map.at(name);
			saved.animations[unkeyed( name )] = encode( animation, animsBuffer, binName );
		}
		// players: their clips by the names above
		saved.players.reserve( model.players.size() );
		for ( const auto& player : model.players ) saved.players.emplace_back( Manifest::Player{ .name = unkeyed( player.name ), .skin = player.skin, .speed = player.speed, .time = player.time, .once = !player.loop } );

		if ( !animsBuffer.empty() ) {
			limen::io::write(directory + "/" + binName, animsBuffer);
		}
	});

	tasks.queue([&]{
		saved.skins.reserve( model.skins.size() );

		limen::stl::vector<uint8_t> skinsBuffer;
		limen::stl::string binName = "skins.bin";

		for ( auto& name : model.skins ) {
			auto& skin = resources.skins.map.at(name);
			saved.skins.emplace_back( encode( skin, skinsBuffer, binName ) );
		}

		if ( !skinsBuffer.empty() ) {
			limen::io::write(directory + "/" + binName, skinsBuffer);
		}
	});

	tasks.queue([&]{
		saved.images.reserve( model.images.size() );

		limen::stl::vector<uint8_t> dtexBuffer;
		limen::stl::string dtexBinName = "images.dtex.bin";

		for ( size_t i = 0; i < model.images.size(); ++i ) {
			auto& name = model.images[i];
			const auto& image = wholeImage( name );
			auto& out = saved.images.emplace_back();
			out.name = unkeyed( name );
			out.format = (int32_t) image.format;
			out.layers = image.layers;
			// importer flags
			const auto& entry = resources.images.map.at( name );
			out.cube = entry.kind == limen::renderer::TextureKind::CUBE;
			out.lightmap = entry.lightmap;
			out.address = entry.desc.address;
			out.filter = entry.filter;

			if ( auto apart = imagesApart.find( i ); apart != imagesApart.end() ) {
				out.key = apart->second.key;
				out.filename = apart->second.filename;
			#if LIMEN_USE_DC_TEXCONV
				if ( dreamcastVariants ) {
					auto& dtex = out.dtex.emplace(); // whole file
					dtex.filename = apart->second.dtex;
					dtex.format = apart->second.dtexFormat;
				}
			#endif
				continue;
			}

			limen::stl::vector<uint8_t> dtexBytes;
			limen::stl::string dtexFormat;
		#if LIMEN_USE_DC_TEXCONV
			if ( dreamcastVariants ) limen::graph::dtexOf( image, name, dtexBytes, dtexFormat );
		#endif
			if ( ownImages || dtexBytes.empty() ) { // else dtex only
				limen::stl::string f = FMT_FORMAT("image.{}.png", i );
				limen::image::save( image, FMT_FORMAT("{}/{}", directory, f) );
				out.filename = f;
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

	#if LIMEN_USE_DC_TEXCONV
		if ( !dtexBuffer.empty() ) {
			limen::io::write(directory + "/" + dtexBinName, dtexBuffer);
		}
	#endif
	});

	tasks.queue([&]{
		saved.nodes.reserve( model.nodes.size() );
		for ( auto& node : model.nodes ) saved.nodes.emplace_back( encode( node ) );
		saved.root = encode( model.root );
	});

	limen::thread::execute( tasks );

	limen::stl::string target = limen::io::normalize( directory + "/graph.json" );
	if ( collected ) {
		// packed: native bytes, graph.native read as graph.json
		const auto bytes = saved.toBytes();
		limen::io::write( limen::io::replace_extension( target, "native" ), bytes.data(), bytes.size() );
	} else ext::json::write( target, saved.toJson() );

	if ( packed ) {
		limen::pack::Manifest manifest;
		manifest.name = limen::io::basename( filename );
		manifest.root = "graph.json";
		const auto bytes = limen::pack::bytesOf( manifest );
		collector->writer.put( "pack.json", bytes.data(), bytes.size(), limen::pack::Format::NATIVE );
		limen::vfs::unmount( collecting );

		const auto file = limen::io::normalize( limen::io::directory( filename ) + "/" + limen::io::basename( filename ) + LIMEN_PACK_SUFFIX );
		if ( !collector->writer.write( file ) ) LIMEN_MSG_ERROR( "{} could not be written", file );
		target = file + "/graph.json";
	}
	LIMEN_MSG_DEBUG_IN(Graph, "Saved graph to {}", target);


	return target;
}

limen::stl::string limen::graph::print( const limen::graph::ImportContext& import ) {
	limen::stl::stringstream ss;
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
		ss << "Node[" << at << "] " << limen::graph::nameOf( import, at ) << ":\n";
		for ( auto index : node.children ) print( index, indent + 1 );
	};
	print( -1, 1 );
#endif
	return ss.str();
}
#endif