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
	// what its entity is made from, as a file says it: its description (decoded as its graph was processed), over what its graph reads of it itself; the
	// light template its graph puts under a light is its graph's to put, not said
	ext::json::Value metadataOf( const pod::Node& node ) {
		if ( !node.description ) return node.metadata;
		const auto described = uf::description::toJson( *node.description );
		ext::json::Value out = node.metadata;
		if ( described.contains( "metadata" ) ) ext::json::overlay( out, described["metadata"] );
		for ( const char* key : { "behaviors", "assets" } ) if ( described.contains( key ) ) out[key] = described[key];
		const auto* light = uf::description::load( uf::io::resolveURI( "/light.json" ) );
		if ( described.contains( "imports" ) ) ext::json::forEach( described["imports"], [&]( const ext::json::Value& uri ) {
			if ( light && uri.as<uf::stl::string>( "" ) == light->source ) return;
			out["imports"].emplace_back( uri );
		});
		return out;
	}
}
namespace {
	struct EncodingSettings : public ext::json::EncodingSettings {
		bool combined = false;
		uf::stl::string filename = "";
	};

	
	uf::Serializer encode( const pod::Animation& animation, const EncodingSettings& settings, const pod::Graph& graph, uf::stl::vector<uint8_t>& outBuffer, const uf::stl::string& binFilename ) {
		uf::Serializer json;
		json["name"] = animation.name;
		json["start"] = animation.start;
		json["end"] = animation.end;

		auto appendToBuffer = [&](const void* data, size_t size) -> size_t {
			size_t offset = outBuffer.size();
			if (size > 0) {
				const uint8_t* bytes = static_cast<const uint8_t*>(data);
				outBuffer.insert(outBuffer.end(), bytes, bytes + size);
			}
			return offset;
		};

		ext::json::reserve( json["samplers"], animation.samplers.size() );
		auto& samplers = json["samplers"];
		for ( auto& sampler : animation.samplers ) {
			auto& sJson = samplers.emplace_back();
			sJson["interpolator"] = sampler.interpolator;

			size_t inputsSize = sampler.inputs.size() * sizeof(float);
			sJson["inputs"]["count"] = sampler.inputs.size();
			sJson["inputs"]["offset"] = appendToBuffer(sampler.inputs.data(), inputsSize);
			sJson["inputs"]["length"] = inputsSize;

			size_t outputsSize = sampler.outputs.size() * sizeof(pod::Vector4f);
			sJson["outputs"]["count"] = sampler.outputs.size();
			sJson["outputs"]["offset"] = appendToBuffer(sampler.outputs.data(), outputsSize);
			sJson["outputs"]["length"] = outputsSize;
		}

		json["buffer"] = binFilename;

		ext::json::reserve( json["channels"], animation.channels.size() );
		auto& channels = json["channels"];
		for ( auto& channel : animation.channels ) {
			auto& cJson = channels.emplace_back();
			cJson["path"] = channel.path;
			cJson["node"] = channel.node;
			cJson["sampler"] = channel.sampler;
		}

		return json;
	}
	uf::Serializer encode( const pod::Skin& skin, const EncodingSettings& settings, const pod::Graph& graph, uf::stl::vector<uint8_t>& outBuffer, const uf::stl::string& binFilename ) {
		uf::Serializer json;
		json["name"] = skin.name;

		ext::json::reserve( json["joints"], skin.joints.size() );
		for ( auto& joint : skin.joints ) {
			json["joints"].emplace_back( joint );
		}

		size_t matricesSize = skin.inverseBindMatrices.size() * sizeof(pod::Matrix4f);
		size_t offset = outBuffer.size();

		if ( matricesSize > 0 ) {
			const uint8_t* bytes = reinterpret_cast<const uint8_t*>(skin.inverseBindMatrices.data());
			outBuffer.insert(outBuffer.end(), bytes, bytes + matricesSize);
		}

		json["inverseBindMatrices"]["buffer"] = binFilename;
		json["inverseBindMatrices"]["count"] = skin.inverseBindMatrices.size();
		json["inverseBindMatrices"]["offset"] = offset;
		json["inverseBindMatrices"]["length"] = matricesSize;

		return json;
	}
	
	uf::Serializer encode( const uf::Mesh& mesh, const EncodingSettings& settings, const pod::Graph& graph, uf::stl::vector<uint8_t>& outBuffer, const uf::stl::string& binFilename ) {
		uf::Serializer json;
		#define SERIALIZE_MESH(N) {\
			auto& input = json["inputs"][#N];\
			input["count"] = mesh.N.count;\
			input["first"] = mesh.N.first;\
			input["size"] = mesh.N.size;\
			input["offset"] = mesh.N.offset;\
			ext::json::reserve( input["attributes"], mesh.N.attributes.size() );\
			for ( auto& attribute : mesh.N.attributes ) {\
				auto& a = input["attributes"].emplace_back();\
				a["descriptor"]["offset"] = attribute.descriptor.offset;\
				a["descriptor"]["size"] = attribute.descriptor.size;\
				a["descriptor"]["format"] = attribute.descriptor.format;\
				a["descriptor"]["name"] = attribute.descriptor.name;\
				a["descriptor"]["type"] = attribute.descriptor.type;\
				a["descriptor"]["components"] = attribute.descriptor.components;\
				if ( attribute.descriptor.quantized() ) {\
					a["descriptor"]["quantization"]["scale"] = uf::vector::encode( attribute.descriptor.quantization->scale );\
					a["descriptor"]["quantization"]["offset"] = uf::vector::encode( attribute.descriptor.quantization->offset );\
				}\
				if ( attribute.descriptor.encoding == uf::renderer::AttributeDescriptor::Encoding::OCTAHEDRAL ) a["descriptor"]["encoding"] = "octahedral";\
				a["buffer"] = attribute.buffer;\
				a["offset"] = attribute.offset;\
				a["stride"] = attribute.stride;\
				a["length"] = attribute.length;\
			}\
		}

		SERIALIZE_MESH(vertex);
		SERIALIZE_MESH(index);
		SERIALIZE_MESH(instance);
		SERIALIZE_MESH(indirect);

		ext::json::reserve( json["buffers"], mesh.buffers.size() );
		for ( auto i = 0; i < mesh.buffers.size(); ++i ) {
			size_t offset = outBuffer.size();
			size_t length = mesh.buffers[i].size();

			outBuffer.insert(outBuffer.end(), mesh.buffers[i].begin(), mesh.buffers[i].end());

			auto& bufJson = json["buffers"].emplace_back();
			bufJson["filename"] = binFilename;
			bufJson["offset"] = offset;
			bufJson["length"] = length;
		}

		#undef SERIALIZE_MESH

		return json;
	}
	// a mesh's strips (ext::meshopt::stripify): its index and draw-command inputs and their buffers alone, read in place of those of whichever of its meshes
	// is read (the whole one or the minified: the same vertices in the same order)
	uf::Serializer encodeStrips( const uf::Mesh& mesh, uf::stl::vector<uint8_t>& outBuffer, const uf::stl::string& binFilename ) {
		uf::Serializer json;
		json["topology"] = "strip";
		uf::stl::vector<int32_t> written; // the mesh's buffers it writes, in the order of its own list
		auto input = [&]( const char* name, const uf::Mesh::Input& in ) {
			auto& out = json["inputs"][name];
			out["count"] = in.count; out["first"] = in.first; out["size"] = in.size; out["offset"] = in.offset;
			out["attributes"] = ext::json::array();
			for ( auto& attribute : in.attributes ) {
				auto at = std::find( written.begin(), written.end(), attribute.buffer );
				if ( at == written.end() ) at = written.insert( written.end(), attribute.buffer );
				auto& a = out["attributes"].emplace_back();
				a["descriptor"]["offset"] = attribute.descriptor.offset;
				a["descriptor"]["size"] = attribute.descriptor.size;
				a["descriptor"]["format"] = attribute.descriptor.format;
				a["descriptor"]["name"] = attribute.descriptor.name;
				a["descriptor"]["type"] = attribute.descriptor.type;
				a["descriptor"]["components"] = attribute.descriptor.components;
				a["buffer"] = (int32_t) ( at - written.begin() );
				a["offset"] = attribute.offset;
				a["stride"] = attribute.stride;
				a["length"] = attribute.length;
			}
		};
		input( "index", mesh.index );
		input( "indirect", mesh.indirect );
		for ( auto buffer : written ) {
			auto& b = json["buffers"].emplace_back();
			b["filename"] = binFilename;
			b["offset"] = outBuffer.size();
			b["length"] = mesh.buffers[buffer].size();
			outBuffer.insert( outBuffer.end(), mesh.buffers[buffer].begin(), mesh.buffers[buffer].end() );
		}
		return json;
	}
	uf::Serializer encode( const pod::Node& node, const EncodingSettings& settings, const pod::Graph& graph ) {
		uf::Serializer json;
		json["name"] = node.name;
		json["index"] = node.index;
		if ( node.skin >= 0 ) json["skin"] = node.skin;
		if ( node.mesh >= 0 ) json["mesh"] = node.mesh;
		if ( node.parent >= 0 ) json["parent"] = node.parent;
		ext::json::reserve( json["children"], node.children.size() );
		for ( auto& child : node.children ) json["children"].emplace_back(child);

		json["transform"] = uf::transform::encode( node.transform, false, settings );
		json["metadata"] = ::metadataOf( node );
		return json;
	}
	// what `json` says that `given` says too, taken out of it (objects key by key, what is left of one kept)
	void leaveOut( ext::json::Value& json, const ext::json::Value& given ) {
		if ( !ext::json::isObject( json ) || !ext::json::isObject( given ) ) return;
		ext::json::forEach( given, [&]( const uf::stl::string& key, const ext::json::Value& value ) {
			if ( !json.contains( key ) ) return;
			auto& mine = json[key];
			if ( ext::json::isObject( mine ) && ext::json::isObject( value ) ) {
				::leaveOut( mine, value );
				if ( mine.empty() ) json.erase( key );
			} else if ( mine == value ) json.erase( key );
		});
	}
	// what says nothing (a null: what reading a key that was not there made it), taken out, and what is left empty of it
	void leaveOutNothing( ext::json::Value& json ) {
		if ( !ext::json::isObject( json ) ) return;
		uf::stl::vector<uf::stl::string> nothing;
		ext::json::forEach( json, [&]( const uf::stl::string& key, ext::json::Value& value ) {
			::leaveOutNothing( value );
			if ( ext::json::isNull( value ) || ( ext::json::isObject( value ) && value.empty() ) ) nothing.emplace_back( key );
		});
		for ( const auto& key : nothing ) json.erase( key );
	}
}
uf::stl::string uf::graph::save( const pod::Graph& graph, const uf::stl::string& filename ) {
	uf::stl::string directory = uf::io::normalize( uf::io::directory( filename ) + "/" + uf::io::basename(filename) ) + "/";
	uf::stl::string target = uf::io::normalize( uf::io::directory( filename ) + "/" + uf::io::basename(filename) + ".graph" );

	// how it is written: its exporter's (its description's `exporter`, read as its import started)
	const auto& exporter = graph.exporter;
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

	uf::Serializer serializer;
	uf::Serializer metadata;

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
	const uf::stl::string keyPrefix = !graph.settings.key.empty() ? graph.settings.key + ":" : uf::stl::string();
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
		const auto& primitives = uf::graph::getStorage( graph ).primitives.map;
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
	serializer["metadata"] = graph.metadata;
	// what its reading made, not what it was read with: what the load was given (its entity's, uf::graph::load) is left out, so what loads the export
	// says its own (two entities of one model, one a ragdoll, are each what they say) with what the reading made put over it, as the reading did; and
	// its key, which names what is in it. How it is read and written is not (its exporter's, its importer's); what its importer made is, as it is
	{
		auto& written = serializer["metadata"];
		if ( !ext::json::isNull( exporter.given ) ) {
			::leaveOut( written, exporter.given );
			if ( graph.metadata.contains( "key" ) && graph.metadata["key"].is<uf::stl::string>() ) written["key"] = graph.metadata["key"];
		}
		if ( ext::json::isObject( written ) && written.contains( "exporter" ) ) written.erase( "exporter" );
		::leaveOutNothing( written );
		uf::graph::saveMade( graph.made, written );
	}
	// its surfaces' sounds from a game's archives: into the export (sounds/ beside its graph), or data/sounds/ when not everything is packed; with
	// their .adp where one can be made. One under data/ is referred to as it is
	if ( serializer["metadata"].contains( "sounds" ) && ext::json::isObject( serializer["metadata"]["sounds"] ) ) {
		uf::stl::unordered_map<uf::stl::string, uf::stl::string> copied; // where it was, where it is
		ext::json::forEach( serializer["metadata"]["sounds"], [&]( const uf::stl::string&, ext::json::Value& events ) {
			ext::json::forEach( events, [&]( const uf::stl::string&, ext::json::Value& sound ) {
				ext::json::forEach( sound["waves"], [&]( ext::json::Value& wave ) {
					const auto from = wave.as<uf::stl::string>( "" );
					if ( from.find( "://" ) == uf::stl::string::npos || !uf::vfs::layoutOf( from ).empty() ) return;
					auto it = copied.find( from );
					if ( it == copied.end() ) {
						const auto layout = uf::asset::exportLayoutOf( from ); // (sounds/<its path>)
						const uf::stl::string to = exporter.everything ? layout : shared + layout;
						const uf::stl::string at = exporter.everything ? directory + "/" + to : to;
						uf::stl::vector<uint8_t> bytes;
						if ( !uf::vfs::read( from, bytes ) ) {
							UF_MSG_WARNING( "{}: {} is not there, its sound is not in the export", graph.name, from );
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
					wave = it->second;
				});
			});
		});
	}

#if UF_GRAPH_LOAD_MULTITHREAD
	auto tasks = uf::thread::schedule(true);
#else
	auto tasks = uf::thread::schedule(false);
#endif
	auto& storage = uf::graph::getStorage( graph );

	// what of the graph's images a material written apart has: kept there only, the graph's entry for it is where it is (`<path>/<slot>.png`,
	// under the key the material's reader gives it, `<path>#<slot>`), so it is read once whichever reads it
	// the images themselves: one held as the Dreamcast's layout of it (read for a renderer that draws those) is written from its own file
	uf::stl::unordered_map<uf::stl::string, uf::Image> fullImages;
	for ( const auto& name : graph.images ) {
		uf::Image full;
		if ( uf::graph::readFull( storage.images.map.at( name ), full ) ) fullImages[name] = std::move( full );
	}
	const auto wholeImage = [&]( const uf::stl::string& name ) -> const uf::Image& {
		auto it = fullImages.find( name );
		return it != fullImages.end() ? it->second : storage.images.map.at( name ).data;
	};

	struct ImageApart { uf::stl::string key, filename, dtex, dtexFormat; };
	uf::stl::unordered_map<size_t, ImageApart> imagesApart;
	if ( materialsApart ) {
		for ( const auto& name : graph.materials ) {
			const auto path = materialPathOf( name );
			const auto& material = storage.materials.map.at( name );
			for ( const auto& field : uf::graph::materialTextures() ) {
				const char* slot = field.name;
				const int32_t index = material.*field.index;
				if ( index < 0 || index >= (int32_t) graph.textures.size() ) continue;
				const auto& texture = storage.textures.map.at( graph.textures[index] );
				if ( texture.index < 0 || texture.index >= (int32_t) graph.images.size() || imagesApart.count( texture.index ) ) continue;
				const auto& image = wholeImage( graph.images[texture.index] );
				imagesApart[texture.index] = ImageApart{ path + "#" + slot, path + "/" + slot + ".png", path + "/" + slot + ".dtex.png", uf::graph::dtexFormatOf( image, slot ) };
			}
		}
	}

	tasks.queue([&]{
		uf::stl::vector<pod::Material> flatMaterials;
		flatMaterials.reserve(graph.materials.size());
		for ( auto& name : graph.materials ) {
			flatMaterials.emplace_back(storage.materials.map.at(name));
		}

		if (!flatMaterials.empty()) {
			size_t length = flatMaterials.size() * sizeof(pod::Material);
			uf::stl::string binName = "materials.bin";
			uf::io::write(directory + "/" + binName, flatMaterials.data(), length);

			serializer["materials"]["names"] = graph.materials;
			serializer["materials"]["buffer"] = binName;
			serializer["materials"]["count"] = flatMaterials.size();
			serializer["materials"]["length"] = length;
		}

		// not everything packed: each material an asset of its own under `shared`, referred to by its path (the graph keeps a copy, read when that is not there)
		if ( materialsApart ) {
			auto& paths = serializer["materials"]["paths"];
			for ( size_t i = 0; i < graph.materials.size(); ++i ) {
				const auto path = materialPathOf( graph.materials[i] );
				const auto& material = storage.materials.map.at( graph.materials[i] );
				uf::stl::vector<std::pair<uf::stl::string, const uf::Image*>> images;
				for ( const auto& field : uf::graph::materialTextures() ) {
					const char* slot = field.name;
					const int32_t index = material.*field.index;
					if ( index < 0 || index >= (int32_t) graph.textures.size() ) continue;
					const auto& texture = storage.textures.map.at( graph.textures[index] );
					if ( texture.index < 0 || texture.index >= (int32_t) graph.images.size() ) continue;
					images.emplace_back( slot, &wholeImage( graph.images[texture.index] ) );
				}
				const bool written = uf::graph::writeMaterial( path, material, images );
				if ( !written ) UF_MSG_ERROR( "material {} could not be written to {}", graph.materials[i], path );
				paths.emplace_back( written ? path : uf::stl::string() );
			}
		}
	});

	tasks.queue([&]{
		uf::stl::vector<pod::Texture> flatTextures;
		flatTextures.reserve(graph.textures.size());
		for ( auto& name : graph.textures ) {
			flatTextures.emplace_back(storage.textures.map.at(name));
		}

		if (!flatTextures.empty()) {
			size_t length = flatTextures.size() * sizeof(pod::Texture);
			uf::stl::string binName = "textures.bin";
			uf::io::write(directory + "/" + binName, flatTextures.data(), length);

			serializer["textures"]["names"] = graph.textures;
			serializer["textures"]["buffer"] = binName;
			serializer["textures"]["count"] = flatTextures.size();
			serializer["textures"]["length"] = length;
		}
	});

	tasks.queue([&]{
		if ( graph.samplers.empty() ) return;
		static const char* filters[] = { "nearest", "linear" };
		static const char* addresses[] = { "repeat", "mirrored", "clamp" };
		auto& node = serializer["samplers"];
		node["names"] = graph.samplers;
		ext::json::reserve( node["descriptors"], graph.samplers.size() );
		auto& descriptors = node["descriptors"];
		for ( auto& name : graph.samplers ) {
			auto& sampler = storage.samplers.map.at(name);
			auto& sJson = descriptors.emplace_back();
			sJson["min"] = filters[(size_t) sampler.min];
			sJson["mag"] = filters[(size_t) sampler.mag];
			sJson["u"] = addresses[(size_t) sampler.u];
			sJson["v"] = addresses[(size_t) sampler.v];
			sJson["w"] = addresses[(size_t) sampler.w];
		}
	});

	tasks.queue([&]{
		uf::stl::vector<pod::Light> flatLights;
		uf::stl::vector<uf::stl::string> lightNames;
		flatLights.reserve(graph.lights.size());
		lightNames.reserve(graph.lights.size());

		for ( auto& pair : graph.lights ) {
			lightNames.emplace_back(pair.first);
			flatLights.emplace_back(pair.second);
		}

		if (!flatLights.empty()) {
			size_t length = flatLights.size() * sizeof(pod::Light);
			uf::stl::string binName = "lights.bin";
			uf::io::write(directory + "/" + binName, flatLights.data(), length);

			serializer["lights"]["names"] = lightNames;
			serializer["lights"]["buffer"] = binName;
			serializer["lights"]["count"] = flatLights.size();
			serializer["lights"]["length"] = length;
		}
	});

	// what is known of the light about places, for what moves
	tasks.queue([&]{
		uf::stl::vector<uint8_t> blob;
		if ( uf::graph::packAmbientProbes( storage.ambientProbes, blob, graph.token ) ) {
			uf::stl::string binName = "ambientprobes.bin";
			uf::io::write(directory + "/" + binName, blob.data(), blob.size());
			serializer["ambientProbes"]["buffer"] = binName;
			serializer["ambientProbes"]["length"] = blob.size();
		}
	});

	// the lights that make the lightmaps change (Source styles, Dark animated lights), else a loaded graph has nothing to switch
	tasks.queue([&]{
		uf::stl::vector<uint8_t> blob;
		ext::json::Value json;
		if ( uf::lightmap::pack( storage.lightLayers, graph.images, json, blob ) ) {
			uf::stl::string binName = "lightlayers.bin";
			uf::io::write(directory + "/" + binName, blob.data(), blob.size());
			json["buffer"] = binName;
			json["length"] = blob.size();
			serializer["lightLayers"] = json;
		}
	});

	tasks.queue([&]{
		uf::stl::vector<pod::Primitive> flatPrimitives;
		size_t totalPrimitives = 0;
		for ( auto& name : graph.primitives ) {
			totalPrimitives += storage.primitives.map.at(name).size();
		}
		flatPrimitives.reserve(totalPrimitives);

		ext::json::reserve( serializer["primitives"], graph.primitives.size() );

		for ( size_t i = 0; i < graph.primitives.size(); ++i ) {
			auto& name = graph.primitives[i];
			auto& primArray = storage.primitives.map.at(name);

			size_t byteOffset = flatPrimitives.size() * sizeof(pod::Primitive);
			size_t byteLength = primArray.size() * sizeof(pod::Primitive);

			flatPrimitives.insert(flatPrimitives.end(), primArray.begin(), primArray.end());

			auto& json = serializer["primitives"].emplace_back();
			json["name"] = name;
			json["count"] = primArray.size();
			json["offset"] = byteOffset;
			json["length"] = byteLength;
		}

		if ( !flatPrimitives.empty() ) {
			uf::stl::string binName = "primitives.bin";
			uf::io::write(directory + "/" + binName, flatPrimitives.data(), flatPrimitives.size() * sizeof(pod::Primitive));
		}
	});

	tasks.queue([&]{
		ext::json::reserve( serializer["meshes"], graph.meshes.size() );

		uf::stl::vector<uint8_t> meshesBuffer;
		uf::stl::vector<uint8_t> minBuffer;
		uf::stl::vector<uint8_t> stripBuffer;
		
		uf::stl::string binName = "meshes." + (settings.compression == "none" ? "bin" : settings.compression);
		uf::stl::string minBinName = "meshes.min." + (settings.compression == "none" ? "bin" : settings.compression);
		uf::stl::string stripBinName = "meshes.strip." + (settings.compression == "none" ? "bin" : settings.compression);

		for ( auto& name : graph.meshes ) {
			auto& mesh = storage.meshes.map.at(name);

			auto json = encode(mesh, settings, graph, meshesBuffer, binName);
			json["name"] = name;

			// to-do: properly flag this
			if ( true ) {
				uf::Mesh minMesh = mesh.copy();
				minMesh.minify( uf::graph::minifyOf( graph ) );

				json["min"] = encode( minMesh, settings, graph, minBuffer, minBinName );
			}
			uf::Mesh strips;
			if ( stripsOf( name, mesh, strips ) ) json["strip"] = encodeStrips( strips, stripBuffer, stripBinName );

			serializer["meshes"].emplace_back(json);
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
		for ( auto& name : graph.colliders ) {
			auto found = storage.meshes.map.find( name );
			if ( found == storage.meshes.map.end() ) continue;
			auto json = encode( found->second, settings, graph, colliderBuffer, colliderBinName );
			json["name"] = name;
			serializer["colliders"].emplace_back( json );
		}
		if ( !colliderBuffer.empty() ) {
			uf::io::write(directory + "/" + colliderBinName, colliderBuffer);
		}
	});

	tasks.queue([&]{
		ext::json::reserve( serializer["bvhs"], graph.meshes.size() );

		uf::stl::vector<uint8_t> buffer, stripBuffer;
		uf::stl::string binName = "bvhs." + (settings.compression == "none" ? "bin" : settings.compression);
		uf::stl::string stripBinName = "bvhs.strip." + (settings.compression == "none" ? "bin" : settings.compression);

		auto offset = 0;
		size_t stripOffset = 0;
		for ( auto& name : graph.meshes ) {
			auto& mesh = storage.meshes.map.at(name);
			pod::BVH bvh;
			uf::bvh::build( bvh, mesh );

			auto length = uf::bvh::serialize( bvh, buffer, offset );

			uf::Serializer json;
			json["name"] = name;
			json["filename"] = binName;
			json["offset"] = offset;
			json["length"] = length;

			// (its strips' are made again as the meshes' are: the same strips)
			uf::Mesh strips;
			if ( stripsOf( name, mesh, strips ) ) {
				pod::BVH stripBvh;
				uf::bvh::build( stripBvh, strips );
				auto stripLength = uf::bvh::serialize( stripBvh, stripBuffer, stripOffset );
				json["strip"]["filename"] = stripBinName;
				json["strip"]["offset"] = stripOffset;
				json["strip"]["length"] = stripLength;
				stripOffset += stripLength;
			}
			serializer["bvhs"].emplace_back(json);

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
		ext::json::reserve( serializer["animations"], graph.animations.size() );

		uf::stl::vector<uint8_t> animsBuffer;
		uf::stl::string binName = "animations.bin";

		// (saved by their own names: what reads it puts its key before them, as uf::graph::animate looks for them)
		uf::stl::string prefix = graph.settings.key;
		if ( !prefix.empty() ) prefix += ":";
		for ( auto& name : graph.animations ) {
			auto& animation = storage.animations.map.at(name);
			serializer["animations"][!prefix.empty() && name.starts_with( prefix ) ? name.substr( prefix.size() ) : name] = encode(animation, settings, graph, animsBuffer, binName);
		}

		if ( !animsBuffer.empty() ) {
			uf::io::write(directory + "/" + binName, animsBuffer);
		}
	});

	tasks.queue([&]{
		ext::json::reserve( serializer["skins"], graph.skins.size() );

		uf::stl::vector<uint8_t> skinsBuffer;
		uf::stl::string binName = "skins.bin";

		for ( auto& name : graph.skins ) {
			auto& skin = storage.skins.map.at(name);
			serializer["skins"].emplace_back( encode(skin, settings, graph, skinsBuffer, binName) );
		}

		if ( !skinsBuffer.empty() ) {
			uf::io::write(directory + "/" + binName, skinsBuffer);
		}
	});

	tasks.queue([&]{
		ext::json::reserve( serializer["images"], graph.images.size() );

		uf::stl::vector<uint8_t> imagesBuffer;
		uf::stl::vector<uint8_t> dtexBuffer;
		uf::stl::string binName = "images.bin";
		uf::stl::string dtexBinName = "images.dtex.bin";

		for ( size_t i = 0; i < graph.images.size(); ++i ) {
			auto& name = graph.images[i];
			const auto& image = wholeImage( name );
			uf::Serializer json;
			json["name"] = name;
			json["format"] = image.getFormat();
			json["layers"] = image.layers;

			if ( auto apart = imagesApart.find( i ); apart != imagesApart.end() ) {
				json["key"] = apart->second.key;
				json["filename"] = apart->second.filename;
			#if UF_USE_DC_TEXCONV
				if ( dreamcastVariants ) {
					json["dtex"]["filename"] = apart->second.dtex;
					json["dtex"]["offset"] = 0;
					json["dtex"]["length"] = 0; // (all of it)
					json["dtex"]["format"] = apart->second.dtexFormat;
				}
			#endif
				serializer["images"].emplace_back( json );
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
				json["filename"] = f;
			} else {
				uf::stl::vector<uint8_t> pngBytes;
				image.save( pngBytes );

				size_t offset = imagesBuffer.size();
				size_t length = pngBytes.size();
				imagesBuffer.insert(imagesBuffer.end(), pngBytes.begin(), pngBytes.end());

				json["filename"] = binName;
				json["offset"] = offset;
				json["length"] = length;
			}
			json["layers"] = image.layers;

			if ( dreamcastVariants && !dtexBytes.empty() ) {
				size_t dtexOffset = dtexBuffer.size();
				size_t dtexLength = dtexBytes.size();
				dtexBuffer.insert(dtexBuffer.end(), dtexBytes.begin(), dtexBytes.end());

				json["dtex"]["filename"] = dtexBinName;
				json["dtex"]["offset"] = dtexOffset;
				json["dtex"]["length"] = dtexLength;
				json["dtex"]["format"] = dtexFormat;
			}

			serializer["images"].emplace_back( json );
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
		ext::json::reserve( serializer["nodes"], graph.nodes.size() );
		for ( auto& node : graph.nodes ) serializer["nodes"].emplace_back( encode(node, settings, graph) );
		serializer["root"] = encode(graph.root, settings, graph);
	});

	uf::thread::execute( tasks );

	if ( !settings.combined ) target = uf::io::normalize( directory + "/graph.json" );
	if ( collected ) {
		// (in a pack: its bytes, graph.native as graph.json; what has no place in them said)
		uf::stl::vector<uint8_t> bytes;
		uf::stl::vector<uf::stl::string> unsaid;
		const bool native = uf::graph::toNative( serializer, bytes, &unsaid );
		for ( const auto& key : unsaid ) UF_MSG_WARNING( "{}: {}", filename, key );
		if ( native ) uf::io::write( uf::io::replace_extension( target, "native" ), bytes.data(), bytes.size() );
		else {
			UF_MSG_ERROR( "{}: its description is not all of what its bytes hold: written as msgpack", filename );
			ext::json::EncodingSettings binary;
			binary.encoding = "msgpack";
			serializer.writeToFile( target, binary );
		}
	} else serializer.writeToFile( target );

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

uf::stl::string uf::graph::print( const pod::Graph& graph ) {
	uf::stl::stringstream ss;
#if 1
	ss << "Graph Data:"
		"\n\tImages: " << graph.images.size() << ""
		"\n\tTextures: " << graph.textures.size() << ""
		"\n\tMaterials: " << graph.materials.size() << ""
		"\n\tLights: " << graph.lights.size() << ""
		"\n\tMeshes: " << graph.meshes.size() << ""
		"\n\tAnimations: " << graph.animations.size() << ""
		"\n\tNodes: " << graph.nodes.size() << ""
		"\n";
	ss << "Graph Tree: \n";
	std::function<void(const pod::Node&, size_t)> print = [&]( const pod::Node& node, size_t indent ) {
		for ( size_t i = 0; i < indent; ++i ) ss << "\t";
		ss << "Node[" << node.index << "] " << node.name << ":\n";
		for ( auto index : node.children ) print( graph.nodes[index], indent + 1 );
	};
	print( graph.root, 1 );
#endif
	return ss.str();
}
uf::Serializer uf::graph::stats( const pod::Graph& graph ) {
	ext::json::Value json;
	return json;
}
#endif