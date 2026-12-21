#include <uf/engine/property/property.h>
#include <uf/engine/description/description.h>
#include <uf/engine/scene/settings.h>
#include <uf/engine/io/io.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/graph/spawn.h>
#include <uf/engine/object/behaviors/graph.h>
#include <uf/engine/instantiator/instantiator.h>
#include <uf/engine/animation/animator.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/gi/static.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/math/hash.h>
#include <uf/utils/debug/profile.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/string/base64.h>
#include <uf/utils/memory/map.h>
#include <uf/utils/memory/unordered_set.h>
#include <uf/utils/memory/memcpy.h>
#include <uf/ext/xatlas/xatlas.h>
#include <uf/utils/math/physics/broadphase/bvh.h>

#include <uf/utils/singletons/pre_main.h>
#include <uf/engine/ext.h>

#if UF_ENV_DREAMCAST
	#define UF_DEBUG_TIMER_MULTITRACE_START(...) UF_TIMER_MULTITRACE_START(__VA_ARGS__)
	#define UF_DEBUG_TIMER_MULTITRACE(...) UF_TIMER_MULTITRACE(__VA_ARGS__)
	#define UF_DEBUG_TIMER_MULTITRACE_END(...) UF_TIMER_MULTITRACE_END(__VA_ARGS__)
#else
	#define UF_DEBUG_TIMER_MULTITRACE_START(...)
	#define UF_DEBUG_TIMER_MULTITRACE(...)
	#define UF_DEBUG_TIMER_MULTITRACE_END(...)
#endif


// to-do: fix LOD1+ breaking

#include "graph_internal.h"
#include "../ext/baking/behavior.h"

using namespace graphdetail;

uf::Component& uf::graph::storeOf( uf::graph::ImportContext& import ) {
	if ( !import.store ) import.store = std::make_shared<uf::Component>();
	return *import.store;
}
uf::description::Builder& uf::graph::builderOf( uf::graph::ImportContext& import, const pod::Node& node ) {
	const auto& nodes = import.model->nodes;
	UF_ASSERT( &node >= nodes.data() && &node < nodes.data() + nodes.size() ); // (one of its nodes: not one made beside them)
	return uf::graph::builderOf( import, (int32_t) ( &node - nodes.data() ) );
}
uf::description::Builder& uf::graph::builderOf( uf::graph::ImportContext& import, int32_t index ) {
	const size_t count = import.model->nodes.size();
	UF_ASSERT( 0 <= index && index < (int32_t) count );
	auto& nodes = import.nodes;
	if ( nodes.size() < count ) nodes.resize( count );
	return nodes[index];
}
uf::description::Builder& uf::graph::builderOf( uf::graph::ImportContext& import ) {
	return import.graph;
}

namespace {
	// what says a node's name and place: its description, else (while it is imported) its builder's
	const uf::description::Description* describedOf( const uf::graph::Model& model, const uf::graph::ImportContext* import, int32_t index ) {
		const auto& nodes = model.nodes;
		if ( index < 0 || index >= (int32_t) nodes.size() ) return nullptr;
		if ( const auto& d = nodes[index].description ) return d.get();
		if ( import && index < (int32_t) import->nodes.size() ) return &import->nodes[index].description();
		return nullptr;
	}
	const uf::stl::string& nameIn( const uf::graph::Model& model, const uf::graph::ImportContext* import, int32_t index ) {
		static const uf::stl::string none;
		const auto* d = ::describedOf( model, import, index );
		return d ? d->name : none;
	}
	pod::Transform<> localIn( const uf::graph::Model& model, const uf::graph::ImportContext* import, int32_t index ) {
		const auto* d = ::describedOf( model, import, index );
		return d ? uf::description::placed( { d } ) : pod::Transform<>{};
	}
	pod::Matrix4f placeIn( const uf::graph::Model& model, const uf::graph::ImportContext* import, int32_t index ) {
		pod::Matrix4f matrix = uf::matrix::identity();
		using Description = uf::description::Description;
		const auto& nodes = model.nodes;
		for ( size_t depth = 0; 0 <= index && index < (int32_t) nodes.size() && depth <= nodes.size(); ++depth ) {
			matrix = uf::matrix::multiply( uf::transform::model( ::localIn( model, import, index ) ), matrix );
			const auto& described = nodes[index].description; // (one being imported: under its parent unless its importer put it in the world's)
			const bool under = described ? ( described->transformSet & Description::REFERENCE ) != 0 : !( import && import->absolute.count( index ) );
			const int32_t parent = nodes[index].parent;
			if ( !under || parent == index ) break;
			index = parent;
		}
		return matrix;
	}
}
const uf::stl::string& uf::graph::nameOf( const uf::graph::Model& model, int32_t index ) { return ::nameIn( model, NULL, index ); }
const uf::stl::string& uf::graph::nameOf( const uf::graph::ImportContext& import, int32_t index ) { return ::nameIn( *import.model, &import, index ); }
pod::Transform<> uf::graph::localOf( const uf::graph::Model& model, int32_t index ) { return ::localIn( model, NULL, index ); }
pod::Transform<> uf::graph::localOf( const uf::graph::ImportContext& import, int32_t index ) { return ::localIn( *import.model, &import, index ); }
pod::Matrix4f uf::graph::placeOf( const uf::graph::Model& model, int32_t index ) { return ::placeIn( model, NULL, index ); }
pod::Matrix4f uf::graph::placeOf( const uf::graph::ImportContext& import, int32_t index ) { return ::placeIn( *import.model, &import, index ); }
void uf::graph::describeKeys( uf::graph::ImportContext& import, int32_t index, ext::json::Value keys ) {
	if ( index < 0 || index >= (int32_t) import.model->nodes.size() || !ext::json::isObject( keys ) ) return;
	auto& builder = uf::graph::builderOf( import, index );
	const auto member = []( const ext::json::Value& json, const char* key ) -> const ext::json::Value& { static const ext::json::Value none; return ext::json::isObject( json ) && json.contains( key ) ? json[key] : none; };
	const auto take = [&]( const char* key ) { ext::json::Value value; if ( keys.contains( key ) ) { value = keys[key]; keys.erase( key ); } return value; };
	// an entity file's own keys
	if ( const auto id = take( "id" ); !id.is_null() ) builder.id( uf::description::Id::of( id ) );
	ext::json::forEach( take( "behaviors" ), [&]( const ext::json::Value& name ) { if ( name.is<uf::stl::string>() ) builder.behavior( name.as<uf::stl::string>() ); } );
	// (relative paths: from its graph's folder)
	const auto resolved = [&]( const ext::json::Value& uri ) { return uf::io::resolveURI( uri.as<uf::stl::string>(), import.root ); };
	ext::json::forEach( take( "imports" ), [&]( const ext::json::Value& uri ) { if ( uri.is<uf::stl::string>() ) builder.prefab( resolved( uri ) ); } );
	const auto assets = take( "assets" );
	ext::json::forEach( assets, [&]( const ext::json::Value& uri ) { if ( uri.is<uf::stl::string>() ) builder.asset( resolved( uri ) ); } );
	// the region it is (its box or place, its portals), or the one it is in
	if ( const auto region = take( "region" ); member( region, "id" ).is<int64_t>() ) {
		auto& made = import.regions.emplace_back();
		made.id = region["id"].as<int64_t>();
		made.node = index;
		if ( const auto& bounds = member( region, "bounds" ); ext::json::isArray( bounds ) && bounds.size() == 2 ) {
			made.bounded = true;
			made.min = uf::vector::decode( bounds[0], pod::Vector3f{} );
			made.max = uf::vector::decode( bounds[1], pod::Vector3f{} );
		} else if ( ext::json::isArray( member( region, "anchor" ) ) ) {
			made.anchored = true;
			made.anchor = uf::vector::decode( region["anchor"], pod::Vector3f{} );
		}
		ext::json::forEach( member( region, "portals" ), [&]( const ext::json::Value& at ) {
			if ( !member( at, "to" ).is<int64_t>() ) return;
			auto& portal = made.portals.emplace_back();
			portal.to = at["to"].as<int64_t>();
			if ( ext::json::isArray( member( at, "at" ) ) ) portal.at = uf::vector::decode( at["at"], pod::Vector3f{} );
			portal.radius = member( at, "radius" ).as<float>( -1.0f );
		} );
	}
	if ( const auto in = take( "region_in" ); in.is<int64_t>() ) import.in.emplace_back( index, in.as<int64_t>() );
	if ( !member( member( keys, "debug" ), "parent node transforms" ).as<bool>( true ) ) import.absolute.insert( index );
	for ( const char* key : { "debug.parent node transforms", "system" } ) uf::property::erase( keys, key );
	// the rest: its properties
	builder.keys( keys, import.model->uri, import.root );
}

namespace {
	// a model's entries described, each from its importer's builder (none: as it is said, by its place), under its parent's place unless its importer put
	// it in the world's; IDs each once: the first node to say one has it (a repeat gets none: its deltas, records and mail aren't its), kept as the node's
	// index; `simple` (`debug.simple`): only the world keeps its behaviors, prefabs, assets and children
	void describeEntries( uf::graph::Model& model, uf::graph::ImportContext* import, bool simple ) {
		auto& ids = model.nodeIds;
		ids.clear();
		const auto keyOf = []( const uf::description::Id& id ) { return id.key(); };
		for ( size_t index = 0; index < model.nodes.size(); ++index ) if ( const auto& d = model.nodes[index].description; d && d->id.valid() ) ids.emplace( keyOf( d->id ), (int32_t) index );
		size_t again = 0;
		uf::stl::string example;
		for ( size_t index = 0; index < model.nodes.size(); ++index ) {
			auto& node = model.nodes[index];
			if ( node.description ) continue;
			uf::description::Builder none;
			auto& builder = import && index < import->nodes.size() ? import->nodes[index] : none;
			const auto name = builder.description().name;
			if ( !( import && import->absolute.count( (int32_t) index ) ) ) builder.referenced();
			auto description = builder.build();
			if ( name != "worldspawn" && simple ) { description.behaviors.clear(); description.prefabs.clear(); description.assets.clear(); description.children.clear(); }
			if ( !description.id.valid() ) description.id = { uf::description::Id::NODE, (uint32_t) index };
			if ( !ids.emplace( keyOf( description.id ), (int32_t) index ).second ) {
				if ( !again++ ) example = FMT_FORMAT( "{} ({}, as {} said first)", description.id.text(), name, uf::graph::nameOf( model, ids[keyOf( description.id )] ) );
				description.id = {};
			}
			node.description = std::make_shared<const uf::description::Description>( std::move( description ) );
		}
		if ( again ) UF_MSG_WARNING( "{}: {} of its nodes say an ID another said first, and have none (the first: {})", model.uri, again, example );
	}
	// an instance's model described where it was made in code, not imported (a test's): what it was said to be
	void describeRooted( uf::Object& root ) {
		const auto* importer = std::as_const( root ).getComponentPointer<uf::graph::Importer>();
		::describeEntries( uf::graph::ownModel( root ), NULL, importer && importer->simple );
	}
}
void uf::graph::describe( uf::graph::ImportContext& import ) {
	// its builders taken: let go as it is described
	uf::graph::ImportContext taken;
	taken.graph = std::exchange( import.graph, {} );
	taken.nodes = std::exchange( import.nodes, {} );
	taken.absolute = std::exchange( import.absolute, {} );
	taken.regions = std::exchange( import.regions, {} );
	taken.in = std::exchange( import.in, {} );
	import.described = true;
	auto& model = uf::graph::ownModel( import );
	// `regions.list`: node-declared regions first, `in` memberships applied
	if ( !taken.regions.empty() ) {
		auto regions = taken.regions;
		for ( const auto& [ index, id ] : taken.in ) for ( auto& region : regions ) if ( region.id == id ) { region.members.emplace_back( index ); break; }
		taken.graph.set( "regions.list", regions );
	}
	// its importer's, under what its entity says (`graph`)
	if ( !taken.graph.description().values.empty() ) model.imported = std::make_shared<const uf::description::Description>( taken.graph.build() );
	::describeEntries( model, &taken, import.importer.simple );
}

namespace {
	// (its baker's `baking.output`, else its own name's)
	uf::stl::string lightmapsIn( const uf::stl::vector<const uf::description::Description*>& layers, const uf::graph::Model& model ) {
		uf::stl::string output;
		if ( uf::description::read( layers, "graph.baking.output", output ) && !output.empty() ) return output;
		return "./lightmap." + uf::io::basename( uf::io::uncompressed( model.uri ) ) + ".%i.png";
	}
}
uf::stl::string uf::graph::lightmapsOf( const uf::graph::ImportContext& import ) { return ::lightmapsIn( uf::graph::layersOf( import ), *import.model ); }
uf::stl::string uf::graph::lightmapsOf( const uf::Object& root ) { return ::lightmapsIn( uf::graph::layersOf( root ), uf::graph::modelOf( root ) ); }

// what the registry holds of its model, made once (another import that takes the model takes it as it is): its entries described, each under the one
// whose child it is, as `debug.simple` leaves them; its lightmaps (its own, or those its bake left beside it put in its images); its images as they are
// uploaded; its materials as its description says; its parts' places in the registry where its lists had them; registry locked
static void buildModel( uf::graph::ImportContext& graph, uf::graph::Resources& resources ) {
	UF_DEBUG_TIMER_MULTITRACE_START("Building {}", graph.model->uri);
	uf::graph::describe( graph ); // (one made in code: what it was said to be)

	auto& scene = uf::scene::getCurrentScene();
	bool sceneLightmaps = true;
	uf::property::get( scene, "light.lightmaps", sceneLightmaps );

	// stores temporary metadata for textures (that can be deduced at runtime)
	uf::stl::unordered_map<uf::stl::string, TextureDescriptor> textureDescriptors;

	// process lightmap
	UF_DEBUG_TIMER_MULTITRACE("Parsing lightmaps");
	// whether it may be baked, and its lightmaps drawn: unless what it has says otherwise (its model's lightmaps)
	const auto& importer = graph.importer;
	bool bakeable = true;
	uint32_t pages = 0; // (as many as its draws say)
	// its importer's own lightmaps (a map's, by cell)
	uf::stl::vector<uf::stl::string> ownLightmaps;
	for ( const auto& key : graph.model->images ) if ( const auto found = resources.images.map.find( key ); found != resources.images.map.end() && found->second.lightmap ) ownLightmaps.emplace_back( key );
	if ( !ownLightmaps.empty() ) {
		bakeable = false;
		if ( sceneLightmaps ) {
			for ( const auto& key : ownLightmaps ) {
				textureDescriptors[key].srgb = false;
			#if !UF_ENV_DREAMCAST
				textureDescriptors[key].rgbe = true; // (a backend that does not decode it as it draws converts its copy; the Dreamcast's were made its own when exported)
			#endif
			}
		} else {
			for ( const auto& name : graph.model->primitives ) {
				auto& primitives = resources.primitives[name];
				for ( auto& primitive : primitives ) {
					primitive.instance.auxID = -1;
					primitive.instance.lightmapID = -1;
				}
			}
		}
	} else {
		// (its own bake's, by page: where its baker writes them, from its file's folder)
		const auto output = uf::graph::lightmapsOf( graph );
		uf::stl::unordered_map<size_t, uf::stl::string> filenames;
		uf::stl::unordered_map<size_t, size_t> lightmapIDs;
		uint32_t lightmapCount = 0;

		for ( const auto& name : graph.model->primitives ) {
			auto& primitives = resources.primitives[name];
			for ( auto& primitive : primitives ) {
				filenames[primitive.instance.auxID] = uf::string::replace( output, "%i", FMT_FORMAT( "{}", primitive.instance.auxID ) );

				lightmapCount = std::max( lightmapCount, primitive.instance.auxID + 1 );
			}
		}

		bool lightmapped = sceneLightmaps && importer.lightmap != uf::property::Toggle::OFF;
		if ( importer.lightmap == uf::property::Toggle::OFF || !sceneLightmaps ) bakeable = false;

		if ( lightmapped && importer.lightmap == uf::property::Toggle::AUTO ) {
			uint32_t mtime = uf::io::mtime( graph.model->uri );
			// lightmaps are considered stale if they're older than the graph's source
			bool stale = false;
			for ( auto& pair : filenames ) {
				uf::stl::string filename = uf::io::resolveURI( pair.second, uf::io::directory( graph.model->uri ) );
				auto time = uf::io::mtime(filename);
				if ( !uf::io::exists( filename ) ) continue;
				if ( time < mtime ) {
					UF_MSG_INFO("Stale lightmap detected, disabling use of lightmaps: {}", filename);
					stale = true;
					break;
				}
			}
			lightmapped = !stale;
		}


		pages = lightmapCount;

		if ( lightmapped ) {
			for ( auto& pair : filenames ) {
				auto f = uf::io::resolveURI( pair.second, uf::io::directory( graph.model->uri ) );
				if ( !uf::io::exists( f ) ) {
					lightmapped = false; // (not baked: none is used)
					break;
				}
			}
		}
		if ( lightmapped ) {
			auto& model = uf::graph::ownModel( graph ); // (its lightmaps are its images)
			for ( auto& pair : filenames ) {
				auto i = pair.first;
				auto f = uf::io::locate( pair.second, uf::io::directory( graph.model->uri ) ); // (its name: the image itself, whatever draws)
				const auto file = uf::io::preferred( f ); // (what the renderer reads of it)

				auto textureID = model.textures.size();
				auto imageID = model.images.size();

				auto& texture = resources.textures[model.textures.emplace_back(f)];
				auto& entry = resources.images[model.images.emplace_back(f)];
				auto& image = entry.data;
			#if !UF_ENV_DREAMCAST // (the Dreamcast's renderers all draw them)
				if ( file != f && uf::io::extension( file ) == "dtex" ) entry.full = { f, 0, 0 }; // (the image itself, for what does not draw the Dreamcast's)
			#endif
				if ( !graph.streams.textures ) {
					image.open( file, false );
				} else {
					// (streamed in as its graph's images are, from that file: not in its images, it had none and stayed dark)
					model.streams.images[f] = { file, 0, 0 };
					image.setFilename( file );
				}

				texture.index = imageID;

				lightmapIDs[i] = textureID;

				bakeable = false;

				textureDescriptors[f].srgb = false;
			#if !UF_ENV_DREAMCAST
				textureDescriptors[f].rgbe = true; // (as the baker writes them)
			#endif
			}
		}
				
		for ( const auto& name : graph.model->primitives ) {
			auto& primitives = resources.primitives[name];
			for ( auto& primitive : primitives ) {
				if ( lightmapIDs.count( primitive.instance.auxID ) == 0 ) continue;
				primitive.instance.lightmapID = lightmapIDs[primitive.instance.auxID];
			}
		}
	}

	{
		auto& built = uf::graph::ownModel( graph );
		built.lightmaps = { bakeable, pages, importer.page };
		built.clockwise = importer.invert;
		// its entries: each under the one whose child it is; `debug.simple`: only the world keeps its mesh; its worldspawn entry (read by reloads before
		// its entity starts)
		auto& entries = built.nodes;
		built.world = -1;
		for ( int32_t index = 0; index < (int32_t) entries.size(); ++index ) {
			for ( auto child : entries[index].children ) if ( 0 <= child && child < (int32_t) entries.size() ) entries[child].parent = index;
			const bool world = uf::graph::nameOf( graph, index ) == "worldspawn";
			if ( world ) built.world = index;
			if ( importer.simple && !world ) entries[index].mesh = -1;
		}
	}

	const auto& model = *graph.model;
	// importers' cube maps (exported)
	for ( const auto& key : model.images ) if ( const auto found = resources.images.map.find( key ); found != resources.images.map.end() && found->second.kind == uf::renderer::TextureKind::CUBE ) textureDescriptors[key].layers = 6;

	// figure out what texture is what exactly
	UF_DEBUG_TIMER_MULTITRACE("Determining format of textures");
	for ( auto& key : model.materials ) {
		auto& material = resources.materials[key];

		if ( 0 <= material.indexCubemap && material.indexCubemap < model.textures.size() ) {
			auto texName = model.textures[material.indexCubemap];
			textureDescriptors[texName].layers = 6;
			textureDescriptors[texName].srgb = true;
		}

		if ( (0 <= material.indexAlbedo && material.indexAlbedo < model.textures.size() ) ) {
			auto texName = model.textures[material.indexAlbedo];
			textureDescriptors[texName].srgb = true;
		}

		if ( (0 <= material.indexNormal && material.indexNormal < model.textures.size() ) ) {
			auto texName = model.textures[material.indexNormal];
			textureDescriptors[texName].srgb = false;
		}
	}

	UF_DEBUG_TIMER_MULTITRACE("Processing images...");
	for ( size_t imageID = 0; imageID < model.images.size(); ++imageID ) {
		const auto& key = model.images[imageID];
		auto& entry = resources.images[key];
		auto& image = entry.data;
		if ( entry.texture ) continue;
		// what it is drawn as is known before it is drawn: a streamed or pixel-less one keeps its slot among its kind (the backend's empty one of it until it is there)
		entry.kind = textureDescriptors[key].layers == 6 ? uf::renderer::TextureKind::CUBE : uf::renderer::TextureKind::FLAT;

		// how it is uploaded, now or when it is streamed in
		auto& desc = entry.desc;
		desc = {};
		desc.kind = entry.kind;
		desc.layers = textureDescriptors[key].layers; // (stacked down the image)
		desc.srgb = textureDescriptors[key].srgb;
		desc.rgbe = textureDescriptors[key].rgbe;
		desc.filter = importer.filter; // (its graph's, unless its delta says its own)
		if ( const auto* delta = uf::graph::imageDeltaOf( graph, (int32_t) imageID ); delta && delta->filter != 0xFF ) desc.filter = (uf::renderer::TextureFilter) delta->filter;

		if ( graph.streams.textures ) continue;
		if ( image.getPixels().empty() || image.size.x == 0 || image.size.y == 0 ) {
			UF_MSG_WARNING("Image has no pixels, using the empty texture: {}", key);
			continue;
		}
		uf::Image scratch;
		entry.texture = uf::renderer::createTexture( graphdetail::drawnImage( image, desc, 0, scratch ), desc );
	#if UF_ENV_DREAMCAST
		if ( uf::graph::ofHolder<pod::LightLayers>( graph ).atlases.count( key ) == 0 ) image.clear();
	#endif
	}

	// patch materials/textures
	UF_DEBUG_TIMER_MULTITRACE("Patching textures/materials");
	for ( size_t materialID = 0; materialID < model.materials.size(); ++materialID ) {
		const auto& name = model.materials[materialID];
		auto& material = resources.materials[name];

		// what its description says of it over what its importer made (`materials.<id>`)
		if ( const auto* delta = uf::graph::materialDeltaOf( graph, (int32_t) materialID ) ) uf::graph::applyMaterial( material, *delta, resources );
	}

	// remap textures->images IDs
	UF_DEBUG_TIMER_MULTITRACE("Remapping texture -> image IDs");

	// separate texture2Ds and textureCubes from images
	uf::stl::vector<int32_t> gpuIndex2D(resources.images.keys.size(), -1);
	uf::stl::vector<int32_t> gpuIndexCube(resources.images.keys.size(), -1);

	int32_t count2D = 0;
	int32_t countCube = 0;
	for ( size_t i = 0; i < resources.images.keys.size(); ++i ) {
		auto& key = resources.images.keys[i];
		const auto kind = resources.images.map[key].kind;

		if ( kind == uf::renderer::TextureKind::CUBE ) {
			gpuIndexCube[i] = countCube++;
		} else if ( kind == uf::renderer::TextureKind::FLAT ) {
			gpuIndex2D[i] = count2D++;
		} else {
			UF_MSG_DEBUG_IN(Graph, "Invalid kind {} for: {}", (int) kind, key );
		}
	}

	for ( auto& name : model.textures ) {
		auto& texture = resources.textures[name];
		auto& keys = resources.images.keys;
		auto& indices = resources.images.indices;

		if ( !(0 <= texture.index && texture.index < model.images.size()) ) continue;

		auto& needle = model.images[texture.index];
		int32_t storageImageIndex = indices[needle];

		if ( resources.images.map[keys[storageImageIndex]].kind == uf::renderer::TextureKind::CUBE ) {
			texture.index = gpuIndexCube[storageImageIndex];
		} else {
			texture.index = gpuIndex2D[storageImageIndex];
		}
	}

	// a texture that was neither 2D nor cube has index -1, anything pointing at it must read as no texture
	// shaders guard on id >= 0, else the bindless sampler array is indexed with -1 and the GPU faults
	auto remapTextureID = [&]( int32_t& ID ) {
		auto& needle = model.textures[ID];
		ID = resources.textures[needle].index < 0 ? -1 : resources.textures.indices[needle];
	};

	// remap materials->texture IDs
	UF_DEBUG_TIMER_MULTITRACE("Remapping material -> texture IDs");
	for ( auto& name : model.materials ) {
		auto& material = resources.materials[name];
		// test bench: engine.scenes.gi.debug.glossy
		for ( const auto& rule : uf::scene::settings.gi.debug.glossy ) {
			if ( rule.match.empty() || name.find( rule.match ) == uf::stl::string::npos ) continue;
			if ( !uf::property::isUnset( rule.roughness ) ) material.factorRoughness = rule.roughness;
			if ( !uf::property::isUnset( rule.metallic ) ) material.factorMetallic = rule.metallic;
		}
		auto& keys = resources.textures.keys;
		auto& indices = resources.textures.indices;
		uf::stl::vector<int32_t*> IDs = { &material.indexCubemap };
		for ( const auto& field : uf::graph::materialTextures() ) IDs.emplace_back( &( material.*field.index ) );
		for ( auto* pointer : IDs ) {
			auto& ID = *pointer;
			if ( !(0 <= ID && ID < model.textures.size()) ) continue;
			remapTextureID( ID );
		}
	}

	// remap instance variables
	UF_DEBUG_TIMER_MULTITRACE("Remapping instance -> material IDs");
	for ( auto& name : model.primitives ) {
		for ( auto& primitive : resources.primitives[name] ) {
			auto& instance = primitive.instance;
			
			if ( 0 <= instance.materialID && instance.materialID < model.materials.size() ) {
				auto& keys = resources.materials.keys;
				auto& indices = resources.materials.indices;
				
				if ( !(0 <= instance.materialID && instance.materialID < model.materials.size()) ) continue;

				auto& needle = model.materials[instance.materialID];
				instance.materialID = indices[needle];
			}
			if ( 0 <= instance.lightmapID && instance.lightmapID < model.textures.size() ) {
				auto& keys = resources.textures.keys;
				auto& indices = resources.textures.indices;

				if ( !(0 <= instance.lightmapID && instance.lightmapID < model.textures.size()) ) continue;

				remapTextureID( instance.lightmapID );
			}
			if ( 0 <= instance.cubemapID && instance.cubemapID < model.textures.size() ) {
				auto& keys = resources.textures.keys;
				auto& indices = resources.textures.indices;

				if ( !(0 <= instance.cubemapID && instance.cubemapID < model.textures.size()) ) continue;

				remapTextureID( instance.cubemapID );
			}
		}
	}

	// done: another graph of its registry takes it as it is, unless what it made of what has no name is its builder's (by its token)
	auto& built = uf::graph::ownModel( graph );
	built.tagged = graph.token != 0 && uf::graph::ofHolder<pod::AmbientProbes>( graph ).count( graph.token ) > 0;
	built.built = true;
	UF_DEBUG_TIMER_MULTITRACE_END("Built graph.");
}
void graphdetail::readDefaults( uf::Object& root ) {
	const auto layers = uf::graph::layersOf( root );
	auto& draws = root.getComponent<uf::graph::DrawDefaults>();
	draws = {};
	uf::description::load( layers, uf::graph::DrawDefaults::properties(), &draws );
	auto& lights = root.getComponent<uf::graph::LightDefaults>();
	lights = {};
	uf::description::load( layers, uf::graph::LightDefaults::properties(), &lights );
}
uf::Object* graphdetail::rootOf( const uf::graph::Instance& instance ) {
	for ( auto* entity : instance.entities ) {
		if ( !entity ) continue;
		const auto& at = std::as_const( *entity );
		if ( at.getComponentPointer<uf::graph::Instance>() == &instance ) return entity; // (one converted: its root is its first node's entity)
		if ( const auto* part = at.getComponentPointer<uf::graph::Part>(); part && part->root ) return part->root;
	}
	return NULL;
}
// an instance of its model: its draw and light defaults, its baker, the sky and fog it gives its scene, its skeleton, its nodes' entities, the sounds of its
// surfaces, its slices of the static grid (its token's), its draws given; registry locked
static void makeInstance( uf::Object& root ) {
	const auto& model = uf::graph::modelOf( root );
	UF_DEBUG_TIMER_MULTITRACE_START("Making an instance of {}", model.uri);
	graphdetail::readDefaults( root );
	// its baker (`graph.baking.*`, on its root whether it bakes or not): its model's pages and page size, where its lightmaps go (none said: its own
	// name's); active as said, unless its model may not be baked
	{
		using Baker = ext::BakingBehavior::Metadata;
		const auto& table = Baker::ofGraph();
		auto& baker = root.getComponent<Baker>();
		uf::property::copy( table, &baker, table.defaults ); // (what it does not say: its default)
		uf::description::load( uf::graph::layersOf( root ), table, &baker );
		if ( baker.file.empty() ) baker.file = uf::graph::lightmapsOf( root );
		baker.root = uf::io::directory( model.uri );
		baker.size = model.lightmaps.page;
		baker.max.layers = model.lightmaps.pages;
		baker.loaded();
		baker.active = baker.enabled && model.lightmaps.bakeable;
	}

	// sky and fog for the scene (Source `skyname`, env_fog_controller): the fog its own, given back with it
	{
		uf::graph::Scenery read;
		uf::description::load( uf::graph::layersOf( root ), uf::graph::Scenery::properties(), &read );
		auto& scenery = uf::graph::ofHolder<uf::graph::Scenery>( root );
		if ( !read.sky.empty() ) scenery.sky = read.sky;
		if ( read.fog.distance.z > 0.0f ) { scenery.fog = read.fog; scenery.fogOf = uf::graph::tokenOf( root ); }
	}

	// its skeleton (before the nodes: a spawn may hold a joint)
	if ( uf::graph::skinned( root ) || !model.skins.empty() || !model.animations.empty() ) uf::animator::build( root ); // (skinned: a rig with no skin too, VRM spring bones)

	// process nodes
	UF_DEBUG_TIMER_MULTITRACE("Processing nodes");
	for ( auto index : model.root.children ) uf::graph::process( root, index, root );

	// surface sounds into the scene's (an export's waves are relative to its model), given back with it
	{
		const uf::stl::string directory = uf::io::directory( model.uri );
		uf::sound::GraphSounds sounds;
		uf::description::load( uf::graph::layersOf( root ), uf::sound::GraphSounds::properties(), &sounds );
		auto& surfaces = uf::graph::ofHolder<uf::sound::Surfaces>( root );
		for ( const auto& [ surface, events ] : sounds.surfaces ) for ( const auto& [ event, sound ] : events ) {
			auto& at = surfaces.sounds[surface];
			if ( at.count( event ) ) continue; // (the first graph's: a game's surfaces are the same in all of them)
			auto& put = at[event] = sound;
			for ( auto& wave : put.waves ) if ( wave.find( "://" ) == uf::stl::string::npos ) wave = directory + wave;
			surfaces.soundsOf[surface + "/" + event] = uf::graph::tokenOf( root );
		}
	}

#if !UF_ENV_DREAMCAST
	// static world as a signed distance, meshes loaded so far, later ones come in as they load
	UF_DEBUG_TIMER_MULTITRACE("Making the static distance bricks");
	uf::gi::meshChanged( root );
#endif

	UF_DEBUG_TIMER_MULTITRACE("Updating master graph");
	uf::graph::reload( root );
	uf::graph::reload();

	UF_DEBUG_TIMER_MULTITRACE_END("Made an instance.");
}

void uf::graph::process( uf::graph::ImportContext& import, uf::Object& root ) {
	auto& holder = uf::graph::holderOf( import );
	auto& resources = holder.getComponent<uf::graph::Resources>();
	// what it is of, where it was put (its import's own store kept with it), what of it streams, and its tables as its import read them
	auto& instance = root.getComponent<uf::graph::Instance>();
	instance = {};
	instance.uri = import.uri;
	instance.hold.home = &holder;
	instance.hold.alive = resources.mutex;
	instance.hold.own = &holder == import.store.get() ? import.store : nullptr;
	root.getComponent<uf::graph::Importer>() = import.importer;
	root.getComponent<uf::graph::Exporter>() = import.exporter;
	root.getComponent<uf::graph::Streaming>() = import.streams;

	std::lock_guard<std::mutex> lock(*resources.mutex);
	uf::graph::initialize( holder.getComponent<uf::graph::Drawn>() );
	if ( !import.model->built ) ::buildModel( import, resources );
	instance.model = import.model;
	instance.hold.token = import.token; // (what its import put under it: its probes)
	::makeInstance( root );
}
namespace {
	using Description = uf::description::Description;
	// what a node's deltas (farthest first) say of a flag: the nearest that says it decides (1: it is, 0: it is not, -1: none says)
	int nearest( const uf::stl::vector<std::shared_ptr<const Description>>& deltas, uint8_t said, uint8_t is ) {
		for ( auto it = deltas.rbegin(); it != deltas.rend(); ++it ) if ( (*it)->flags & said ) return ( (*it)->flags & is ) ? 1 : 0;
		return -1;
	}
}
void uf::graph::process( uf::Object& root, int32_t index, uf::Object& parent ) {
	if ( !uf::graph::modelOf( root ).nodes[index].description ) ::describeRooted( root ); // (a model made into entities without being processed: a test's)
	const auto& node = uf::graph::modelOf( root ).nodes[index];
	const auto& name = uf::graph::nameOf( uf::graph::modelOf( root ), index );

	// left out: pesky light_Orientation nodes, one its deltas say is (`graph.nodes.<id>`), one the game took out
	if ( uf::string::split( name, "_" ).back() == "Orientation" ) return;
	if ( ::nearest( uf::graph::deltasOf( root, index ), Description::IGNORE_SET, Description::IGNORE ) == 1 ) return;
	if ( uf::graph::gone( root, index ) ) return;

	uf::Object& entity = *new uf::Object;
	parent.addChild( entity );
	uf::graph::setEntity( root, index, &entity );

	uf::graph::make( root, index, entity );

	for ( auto childIndex : node.children ) uf::graph::process( root, childIndex, entity );
}
bool uf::graph::make( uf::Object& root, int32_t index, uf::Object& entity ) {
	if ( index < 0 || index >= (int32_t) uf::graph::modelOf( root ).nodes.size() ) return false;
	if ( !uf::graph::modelOf( root ).nodes[index].description ) ::describeRooted( root );
	const auto& model = uf::graph::modelOf( root );
	const auto& node = model.nodes[index];
	const auto& name = uf::graph::nameOf( model, index );
	auto& metadata = entity.getComponent<uf::ObjectBehavior::Metadata>();
	const auto deltas = uf::graph::deltasOf( root, index );

	// its description (its importer's: its name and place too), under the light its instance makes of it and its deltas (its file's and the editor's); a
	// delta's anchor puts it under another node's entity (by name; one not made yet: not)
	uf::description::Placement placement;
	placement.root = root.getComponent<uf::ObjectBehavior::Metadata>().system.root;
	placement.anchor = [&root]( pod::Transform<>& transform, const Description& layer ) {
		const auto& model = uf::graph::modelOf( root );
		auto* node = uf::graph::find( model, layer.anchor );
		auto* under = node ? uf::graph::entityOf( root, (int32_t) ( node - model.nodes.data() ) ) : NULL;
		if ( !under || !under->hasComponent<pod::Transform<>>() ) return;
		transform = uf::transform::reference( transform, under->getComponent<pod::Transform<>>(), ( layer.transformSet & Description::REORIENT ) != 0 );
		transform.position = -transform.position;
	};

	if ( const int still = ::nearest( deltas, Description::STATIC_SET, Description::STATIC ); still >= 0 ) metadata.system.ignoreGraph = still == 1; // (a light's is its graph's, below)

	// as a light (its importer's: its description says its power): as bright as its graph's light defaults say (a sun: its own scale), out to where it
	// is too dim to see (unless it says), its own falloff; a spot's cone, a sun's shadows (its cascades, as wide as it says it looks) and light everywhere
	const uf::stl::vector<const Description*> said{ node.description.get() };
	float power = 0.0f;
	if ( uf::description::read( said, "light.power", power ) ) {
		static const uf::graph::LightDefaults none;
		const auto* defaults = std::as_const( root ).getComponentPointer<uf::graph::LightDefaults>();
		const auto& lights = defaults ? *defaults : none;
		metadata.system.ignoreGraph = !uf::renderer::caps().lights || lights.still; // (a renderer that lights with none leaves its lights alone)
		constexpr int32_t SPOT = 2, DIRECTIONAL = 4;
		const float LIGHT_POWER_CUTOFF = 0.005f;
		int32_t type = 1;
		float range = 0.0f, outer = 180.0f, inner = 180.0f, exponent = 1.0f, spread = 0.0f;
		float attenuation[3] = {};
		pod::Vector3f color = { 1, 1, 1 };
		uf::description::read( said, "light.type", type );
		uf::description::read( said, "light.color", color );
		uf::description::read( said, "light.range", range );
		uf::description::read( said, "light.attenuation", attenuation );
		uf::description::read( said, "light.cone.outer", outer );
		uf::description::read( said, "light.cone.inner", inner );
		uf::description::read( said, "light.cone.exponent", exponent );
		uf::description::read( said, "light.spread", spread );
		power *= type == DIRECTIONAL ? lights.sun.scale : lights.scale;
		if ( range <= 0.0f ) {
			if ( power > LIGHT_POWER_CUTOFF ) {
				range = std::sqrt( (power / LIGHT_POWER_CUTOFF) - 1.0f );
			} else {
				range = 0.001f;
			}
		}

		uf::description::Builder light;
		light.set( "light.radius", pod::Vector2f{ range, 0.001f } );
		light.set( "light.power", power );
		// a source light's own falloff: the importer made its power the one at distance 0 and its range where it ends
		if ( attenuation[0] + attenuation[1] + attenuation[2] > 0.0f ) light.set( "light.attenuation", attenuation );
		light.set( "light.color", color );
		light.set( "light.shadows", lights.shadows );
		light.set( "light.dynamic", false );

		if ( type == SPOT && outer < 180.0f ) {
			light.set( "light.type", SPOT );
			light.set( "light.cone.outer", outer );
			light.set( "light.cone.inner", std::min( inner, outer ) );
			light.set( "light.cone.exponent", exponent );
			// a shadow map is a frustum, not a hemisphere
			light.set( "light.fov", std::clamp( outer * 2.0f, 10.0f, 170.0f ) );
		}
		else if ( type == DIRECTIONAL ) {
			const auto& sun = lights.sun;
			light.set( "light.type", DIRECTIONAL );
			// cascade reach and biases are in the shader and behavior, a scene's graph's `lights.sun` may say otherwise
			light.set( "light.shadows", sun.shadows );
			light.set( "light.resolution", pod::Vector2ui{ sun.resolution, sun.resolution } );
			if ( !sun.cascades.empty() ) light.set( "light.cascades", sun.cascades );
			light.set( "light.bias.constant", 0.0f );
			light.set( "light.bias.slope", 0.0f );
			light.set( "light.bias.shader", 0.0f );
			light.set( "light.global", true );
			light.set( "light.spread", spread );
		}
		if ( !uf::property::isUnset( lights.bias ) ) light.set( "light.bias.shader", lights.bias );
		for ( const auto& message : light.report().messages ) UF_MSG_WARNING( "{}: its light: {}", name, message );
		placement.over.emplace_back( std::make_shared<const Description>( light.build() ) );
	}
	for ( const auto& delta : deltas ) placement.over.emplace_back( delta );

	// its graph's part of it, set up before the rest of it starts (its body is made with its mesh's size)
	if ( const auto found = uf::instantiator::behaviors->find( "GraphNodeBehavior" ); found != uf::instantiator::behaviors->end() ) entity.addBehavior( found->second, true );

	static const auto nothing = std::make_shared<const uf::description::Description>();
	return entity.load( node.description ? node.description : nothing, std::move( placement ) );
}

UF_BEHAVIOR_REGISTER_CPP(uf::GraphNodeBehavior)
UF_BEHAVIOR_TRAITS_CPP(uf::GraphNodeBehavior, ticks = false, renders = false, thread = "")
void uf::GraphNodeBehavior::initialize( uf::Object& self ) {
	uf::Object* of = NULL;
	auto* entry = uf::graph::nodeOf( self, &of );
	if ( !entry || !of ) return;
	auto& root = *of;
	const auto& model = uf::graph::modelOf( root );
	const auto& node = *entry;
	const int32_t index = (int32_t) ( entry - model.nodes.data() );
	auto& resources = uf::graph::ofHolder<uf::graph::Resources>( root );

	// its draw overrides; of its graph's draw defaults too, unless it loads a model of its own (its `graph.*` are that model's)
	if ( node.mesh >= 0 ) {
		auto& overrides = self.getComponent<pod::Drawable>().overrides;
		overrides = {};
		uf::description::load( self, pod::Drawable::Overrides::properties(), &overrides );
		if ( !pod::Drawable::Overrides::loadsModel( self ) ) uf::description::load( self, pod::Drawable::Overrides::ofDefaults(), &overrides );
	}

	// a joint a delta places (not by an offset or under another node) is held there over its animation: a bone the editor moved
	auto& transform = self.getComponent<pod::Transform<>>();
	{
		constexpr uint8_t PLACED = Description::POSITION | Description::ORIENTATION | Description::SCALE;
		bool held = false;
		for ( const auto& delta : uf::graph::deltasOf( root, index ) ) {
			const uint8_t sets = delta->transformSet;
			if ( sets & Description::OFFSET ) continue;
			held = delta->anchor.empty() && ( held || ( sets & PLACED ) );
		}
		if ( held ) if ( auto* joint = uf::animator::jointOf( uf::animator::of( root ), index ) ) { joint->held = transform; joint->holding = true; }
	}

	if ( 0 <= node.mesh && node.mesh < model.meshes.size() ) {
		std::lock_guard<std::mutex> lock( *resources.mutex );
		const auto& overrides = self.getComponent<pod::Drawable>().overrides;
		pod::Instance::Object object{ .model = uf::transform::model( transform ) };
		object.previous = object.model;
		object.color = overrides.color;
		if ( overrides.ambient.size() == 6 ) uf::graph::setAmbient( object, overrides.ambient.data() );
	#if !UF_ENV_DREAMCAST
		if ( uf::graph::nameOf( model, index ) == "skybox" || overrides.sky ) {
			object.sky = 1;
			const auto& fog = overrides.fog;
			if ( fog.enabled ) {
				auto channel = [&]( size_t i ) { return (uint32_t) std::clamp( fog.color[i] * 255.0f + 0.5f, 0.0f, 255.0f ); };
				object.fogColor = channel( 0 ) | ( channel( 1 ) << 8 ) | ( channel( 2 ) << 16 ) | 0x1000000u;
				object.fogStart = fog.start;
				object.fogEnd = fog.end;
			}
		}
	#endif
		// lit by where it is as it moves: a body with mass, a skinned one, or as its graph's `ambient.follow` says
		const auto& body = uf::ObjectBehavior::physicsOf( self );
		const bool massive = body.type != uf::ObjectBehavior::NONE && body.mass > 0.0f;
		const bool follows = body.category == "dynamic" || ( body.category.empty() && massive ) || node.skin >= 0 || uf::graph::drawDefaultsOf( root ).ambientFollow;
		graphdetail::addObject( root, node, self, object, follows );

		pod::Instance::Bounds bounds = {};
		for ( auto& primitive : resources.primitives.map[model.primitives[node.mesh]] ) {
			bounds.min = uf::vector::min( bounds.min, primitive.instance.bounds.min );
			bounds.max = uf::vector::max( bounds.max, primitive.instance.bounds.max );
		}
		bounds.center = (bounds.max + bounds.min) * 0.5f;
		bounds.extent = uf::vector::abs(bounds.max - bounds.min) * 0.5f;

		// its body (its own, its delta's over it): a shape's size, unless said, its mesh's
		{
			auto& physics = self.getComponent<uf::ObjectBehavior::Metadata>().physics; // (as physicsOf read it; one of its mesh keeps its mesh: uf::graph::canEvictMesh)
			if ( physics.type != uf::ObjectBehavior::NONE && !physics.ofItsMesh() ) {
				if ( !uf::vector::isValid( physics.center ) ) physics.center = bounds.center;
				if ( !uf::vector::isValid( physics.extent ) ) physics.extent = bounds.extent;
				if ( !uf::vector::isValid( physics.min ) ) physics.min = bounds.min;
				if ( !uf::vector::isValid( physics.max ) ) physics.max = bounds.max;
			}
		}
	}

	// its mesh came in before it was set up (its body made then, uf::graph::reload): drawn now, unless it was given up since
	auto& part = self.getComponent<uf::graph::Part>();
	if ( part.meshIn ) {
		part.meshIn = false;
		if ( uf::graph::objectOf( &self ) && uf::graph::ofHolder<uf::graph::Residency>( root ).meshes.count( model.meshes[node.mesh] ) == 0 ) graphdetail::drawNode( root, node, self );
	}
}
void uf::GraphNodeBehavior::tick( uf::Object& self ) {}
void uf::GraphNodeBehavior::render( uf::Object& self ) {}
void uf::GraphNodeBehavior::destroy( uf::Object& self ) {}
