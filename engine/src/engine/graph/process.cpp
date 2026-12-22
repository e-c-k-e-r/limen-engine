#include <uf/engine/property/property.h>
#include <uf/engine/description/description.h>
#include <uf/engine/scene/settings.h>
#include <uf/engine/io/io.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/graph/spawn.h>
#include <uf/engine/asset/asset.h>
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
#include "../ext/light/behavior.h"

using namespace graphdetail;

uf::Component& uf::graph::storeOf( uf::graph::ImportContext& import ) {
	if ( !import.store ) import.store = std::make_shared<uf::Component>();
	return *import.store;
}
uf::description::Builder& uf::graph::builderOf( uf::graph::ImportContext& import, const pod::Node& node ) {
	const auto& nodes = import.model->nodes;
	UF_ASSERT( &node >= nodes.data() && &node < nodes.data() + nodes.size() ); // must be one of its nodes, not a copy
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
	return import.imported;
}

namespace {
	// a node's description, holding its name and place; while importing, its builder's
	const uf::description::Description* describedOf( const uf::graph::Model& model, const uf::graph::ImportContext* import, int32_t index ) {
		const auto& nodes = model.nodes;
		if ( index < 0 || index >= (int32_t) nodes.size() ) return nullptr;
		if ( const auto* d = nodes[index].description ) return d;
		if ( import && index < (int32_t) import->nodes.size() ) return &import->nodes[index].draft();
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
			const auto& described = nodes[index].description; // while importing: under its parent unless the importer placed it absolutely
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
	// relative paths resolve from the graph's folder
	const auto resolved = [&]( const ext::json::Value& uri ) { return uf::io::resolveURI( uri.as<uf::stl::string>(), import.root ); };
	ext::json::forEach( take( "imports" ), [&]( const ext::json::Value& uri ) { if ( uri.is<uf::stl::string>() ) builder.prefab( resolved( uri ) ); } );
	const auto assets = take( "assets" );
	ext::json::forEach( assets, [&]( const ext::json::Value& uri ) { if ( uri.is<uf::stl::string>() ) builder.asset( resolved( uri ) ); } );
	// the region it declares, with bounds or anchor and portals, or the one it is in
	if ( const auto region = take( "region" ); member( region, "id" ).is<int64_t>() ) {
		auto& declared = import.regions.emplace_back();
		declared.id = region["id"].as<int64_t>();
		declared.node = index;
		if ( const auto& bounds = member( region, "bounds" ); ext::json::isArray( bounds ) && bounds.size() == 2 ) {
			declared.bounded = true;
			declared.min = uf::vector::decode( bounds[0], pod::Vector3f{} );
			declared.max = uf::vector::decode( bounds[1], pod::Vector3f{} );
		} else if ( ext::json::isArray( member( region, "anchor" ) ) ) {
			declared.anchored = true;
			declared.anchor = uf::vector::decode( region["anchor"], pod::Vector3f{} );
		}
		ext::json::forEach( member( region, "portals" ), [&]( const ext::json::Value& at ) {
			if ( !member( at, "to" ).is<int64_t>() ) return;
			auto& portal = declared.portals.emplace_back();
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
	// builds each node's description from its importer's builder, under its parent unless placed absolutely
	// an ID belongs to the first node declaring it; a repeat gets none, as deltas, records and mail are keyed by it
	// `debug.simple`: only the world keeps its behaviors, prefabs, assets and children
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
			const auto name = builder.draft().name;
			if ( !( import && import->absolute.count( (int32_t) index ) ) ) builder.referenced();
			auto description = builder.build();
			// what its importer set that no property takes, or as another kind, as a file's would be: logged, and its keys reported unclaimed
			for ( const auto& message : builder.report().messages ) UF_MSG_WARNING( "{}: node {}: {}", model.uri, name, message );
			uf::description::noteUnclaimed( builder.report().unclaimed, model.uri );
			if ( name != "worldspawn" && simple ) { description.behaviors.clear(); description.prefabs.clear(); description.assets.clear(); description.children.clear(); }
			if ( !description.id.valid() ) description.id = { uf::description::Id::NODE, (uint32_t) index };
			if ( !ids.emplace( keyOf( description.id ), (int32_t) index ).second ) {
				if ( !again++ ) example = FMT_FORMAT( "{} ({}, as {} said first)", description.id.text(), name, uf::graph::nameOf( model, ids[keyOf( description.id )] ) );
				description.id = {};
			}
			model.descriptions.emplace_back( std::make_shared<const uf::description::Description>( std::move( description ) ) );
			node.description = model.descriptions.back().get();
		}
		if ( again ) UF_MSG_WARNING( "{}: {} of its nodes say an ID another said first, and have none (the first: {})", model.uri, again, example );
	}
	// describes a model built in code rather than imported, as tests do
	void describeRooted( uf::Object& root ) {
		const auto* importer = std::as_const( root ).getComponentPointer<uf::graph::Importer>();
		::describeEntries( uf::graph::ownModel( root ), NULL, importer && importer->simple );
	}
}
void uf::graph::describe( uf::graph::ImportContext& import ) {
	// the builders are moved out and released once described
	uf::graph::ImportContext taken;
	taken.imported = std::exchange( import.imported, {} );
	taken.nodes = std::exchange( import.nodes, {} );
	taken.absolute = std::exchange( import.absolute, {} );
	taken.regions = std::exchange( import.regions, {} );
	taken.in = std::exchange( import.in, {} );
	auto& model = uf::graph::ownModel( import );
	// `regions.list`: node-declared regions first, `in` memberships applied
	if ( !taken.regions.empty() ) {
		auto regions = taken.regions;
		for ( const auto& [ index, id ] : taken.in ) for ( auto& region : regions ) if ( region.id == id ) { region.members.emplace_back( index ); break; }
		taken.imported.set( "regions.list", regions );
	}
	// the importer's description; the entity's `graph` keys layer over it
	for ( const auto& message : taken.imported.report().messages ) UF_MSG_WARNING( "{}: {}", model.uri, message );
	uf::description::noteUnclaimed( taken.imported.report().unclaimed, model.uri );
	if ( !taken.imported.draft().values.empty() ) model.imported = std::make_shared<const uf::description::Description>( taken.imported.build() );
	::describeEntries( model, &taken, import.importer.simple );
}

uf::stl::string uf::graph::fileOf( const uf::graph::ImportContext& import ) { return import.uri.empty() ? import.model->uri : import.uri; }
uf::stl::string uf::graph::fileOf( const uf::Object& root ) {
	const auto* instance = uf::graph::instanceOf( root );
	return instance && !instance->uri.empty() ? instance->uri : uf::graph::modelOf( root ).uri;
}
namespace {
	// the baker's `baking.output`, else named after its file, its export's the same as its source's
	uf::stl::string lightmapsIn( const uf::stl::vector<const uf::description::Description*>& layers, const uf::stl::string& file ) {
		uf::stl::string output;
		if ( uf::description::read( layers, "graph.baking.output", output ) && !output.empty() ) return output;
		return "./lightmap." + uf::io::filename( uf::asset::exportBase( uf::io::uncompressed( file ) ) ) + ".%i.png";
	}
}
uf::stl::string uf::graph::lightmapsOf( const uf::graph::ImportContext& import ) { return ::lightmapsIn( uf::graph::layersOf( import ), uf::graph::fileOf( import ) ); }
uf::stl::string uf::graph::lightmapsOf( const uf::Object& root ) { return ::lightmapsIn( uf::graph::layersOf( root ), uf::graph::fileOf( root ) ); }
uf::stl::string uf::graph::lightmapsOf( const uf::Object& root, const uf::stl::string& file ) { return ::lightmapsIn( uf::graph::layersOf( root ), file ); }

// builds the model once in its import's store, touching nothing of the scene's; another import of the model reuses it
// describes entries, finds lightmaps, sets image upload descriptors and applies material deltas; registry placement is graphdetail::placeModel
static void buildModel( uf::graph::ImportContext& import ) {
	UF_DEBUG_TIMER_MULTITRACE_START("Building {}", import.model->uri);
	auto& resources = uf::graph::ofHolder<uf::graph::Resources>( import );
	uf::graph::describe( import ); // models built in code are described here too
	uf::graph::ownModel( import ).bones = uf::animator::bonesOf( *import.model, resources );

	const bool sceneLightmaps = import.sceneLightmaps;

	// stores temporary metadata for textures (that can be deduced at runtime)
	uf::stl::unordered_map<uf::stl::string, TextureDescriptor> textureDescriptors;

	// process lightmap
	UF_DEBUG_TIMER_MULTITRACE("Parsing lightmaps");
	// whether it may be baked and draw lightmaps; lightmaps of its own say otherwise
	const auto& importer = import.importer;
	bool bakeable = true;
	uint32_t pages = 0; // highest draw auxID + 1
	// lightmaps the importer supplied, a map's per cell
	uf::stl::vector<uf::stl::string> ownLightmaps;
	for ( const auto& key : import.model->images ) if ( const auto found = resources.images.map.find( key ); found != resources.images.map.end() && found->second.lightmap ) ownLightmaps.emplace_back( key );
	if ( !ownLightmaps.empty() ) {
		bakeable = false;
		if ( sceneLightmaps ) {
			for ( const auto& key : ownLightmaps ) {
				textureDescriptors[key].srgb = false;
			#if !UF_ENV_DREAMCAST
				textureDescriptors[key].rgbe = true; // a backend that cannot decode rgbe converts its copy; the Dreamcast's are converted at export
			#endif
			}
		} else {
			for ( const auto& name : import.model->meshes ) {
				auto& primitives = resources.primitives[name];
				for ( auto& primitive : primitives ) {
					primitive.instance.auxID = -1;
					primitive.instance.lightmapID = -1;
				}
			}
		}
	} else {
		// its own bake's pages, where the baker writes them, relative to its file
		const auto output = uf::graph::lightmapsOf( import );
		const auto folder = uf::io::directory( uf::graph::fileOf( import ) );
		uf::stl::unordered_map<size_t, uf::stl::string> filenames;
		uf::stl::unordered_map<size_t, size_t> lightmapIDs;
		uint32_t lightmapCount = 0;

		for ( const auto& name : import.model->meshes ) {
			auto& primitives = resources.primitives[name];
			for ( auto& primitive : primitives ) {
				filenames[primitive.instance.auxID] = uf::string::replace( output, "%i", FMT_FORMAT( "{}", primitive.instance.auxID ) );

				lightmapCount = std::max( lightmapCount, primitive.instance.auxID + 1 );
			}
		}

		bool lightmapped = sceneLightmaps && importer.lightmap != uf::property::Toggle::OFF;
		if ( importer.lightmap == uf::property::Toggle::OFF || !sceneLightmaps ) bakeable = false;

		if ( lightmapped && importer.lightmap == uf::property::Toggle::AUTO ) {
			uint32_t mtime = uf::io::mtime( import.model->uri );
			// lightmaps are considered stale if they're older than the graph's source
			bool stale = false;
			for ( auto& pair : filenames ) {
				uf::stl::string filename = uf::io::resolveURI( pair.second, folder );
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
				auto f = uf::io::resolveURI( pair.second, folder );
				if ( !uf::io::exists( f ) ) {
					lightmapped = false; // unbaked: use none
					break;
				}
			}
		}
		if ( lightmapped ) {
			auto& model = uf::graph::ownModel( import ); // lightmaps become model images
			for ( auto& pair : filenames ) {
				auto i = pair.first;
				auto f = uf::io::locate( pair.second, folder ); // the key: the original image, whatever the renderer reads
				const auto file = uf::io::preferred( f ); // what the renderer reads

				auto textureID = model.textures.size();
				auto imageID = model.images.size();

				auto& texture = resources.textures[model.textures.emplace_back(f)];
				auto& entry = resources.images[model.images.emplace_back(f)];
				auto& image = entry.data;
			#if !UF_ENV_DREAMCAST // every Dreamcast renderer draws dtex
				if ( file != f && uf::io::extension( file ) == "dtex" ) entry.full = { f, 0, 0 }; // the original, for renderers without dtex
			#endif
				if ( !import.streams.textures ) {
					uf::image::open( image, file, false );
				} else {
					// streamed like the model's images; without a stream entry it stays dark
					model.streams.images[f] = { file, 0, 0 };
					image.filename = file;
				}

				texture.index = imageID;

				lightmapIDs[i] = textureID;

				bakeable = false;

				textureDescriptors[f].srgb = false;
			#if !UF_ENV_DREAMCAST
				textureDescriptors[f].rgbe = true; // the baker writes rgbe
			#endif
			}
		}
				
		for ( const auto& name : import.model->meshes ) {
			auto& primitives = resources.primitives[name];
			for ( auto& primitive : primitives ) {
				if ( lightmapIDs.count( primitive.instance.auxID ) == 0 ) continue;
				primitive.instance.lightmapID = lightmapIDs[primitive.instance.auxID];
			}
		}
	}

	{
		auto& built = uf::graph::ownModel( import );
		// a page's size once: as set, else the unwrapper's, xatlas's own or the engine's
		const pod::Vector2ui page = importer.page.x ? importer.page : built.lightmaps.page.x ? built.lightmaps.page : pod::Vector2ui{ uf::graph::Importer::PAGE, uf::graph::Importer::PAGE };
		built.lightmaps = { bakeable, pages, page };
		built.clockwise = importer.invert;
		// parent links from children; `debug.simple` keeps only the world's mesh; the worldspawn index is read by reloads before its entity starts
		auto& entries = built.nodes;
		built.world = -1;
		for ( int32_t index = 0; index < (int32_t) entries.size(); ++index ) {
			for ( auto child : entries[index].children ) if ( 0 <= child && child < (int32_t) entries.size() ) entries[child].parent = index;
			const bool world = uf::graph::nameOf( import, index ) == "worldspawn";
			if ( world ) built.world = index;
			if ( importer.simple && !world ) entries[index].mesh = -1;
		}
	}

	const auto& model = *import.model;
	// importers' cube maps, exported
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
		// kind is set up front so a streamed or empty image keeps its slot; the backend's empty texture stands in until it arrives
		entry.kind = textureDescriptors[key].layers == 6 ? uf::renderer::TextureKind::CUBE : uf::renderer::TextureKind::FLAT;

		// how it is uploaded, now or when it is streamed in
		auto& desc = entry.desc;
		const auto address = desc.address; // the importer's or the export's: a glTF sampler's wrap
		desc = {};
		desc.address = address;
		desc.kind = entry.kind;
		desc.layers = textureDescriptors[key].layers; // stacked vertically in the image
		desc.srgb = textureDescriptors[key].srgb;
		desc.rgbe = textureDescriptors[key].rgbe;
		// its delta's, else the graph's `renderer.filter`, else its source's own, else linear
		uint8_t filter = importer.filter != 0xFF ? importer.filter : entry.filter != 0xFF ? entry.filter : (uint8_t) uf::renderer::TextureFilter::LINEAR;
		if ( const auto* delta = uf::graph::imageDeltaOf( import, (int32_t) imageID ); delta && delta->filter != 0xFF ) filter = delta->filter;
		desc.filter = (uf::renderer::TextureFilter) filter;
	}

	// patch materials/textures
	UF_DEBUG_TIMER_MULTITRACE("Patching textures/materials");
	// `materials.<id>` deltas over the importer's material: a material its delta changes is its own, keyed by the delta, so another instance of the model
	// (its share key differs by the delta) keeps the importer's
	for ( size_t materialID = 0; materialID < model.materials.size(); ++materialID ) {
		const auto* delta = uf::graph::materialDeltaOf( import, (int32_t) materialID );
		if ( !delta ) continue;
		const auto name = model.materials[materialID];
		uf::stl::vector<uint8_t> bytes;
		uf::stl::writer w( bytes );
		uf::property::packAll( uf::graph::Importer::Material::properties(), delta, w );
		const auto own = FMT_FORMAT( "{}@{:016x}", name, uf::algo::fnv1a<uint64_t>( uf::stl::string( bytes.begin(), bytes.end() ) ) );
		auto material = resources.materials[name];
		uf::graph::applyMaterial( material, *delta, resources );
		resources.materials[own] = material;
		if ( !import.importer.ownStore ) resources.materials.erase( name ); // read into its own store, then merged: the importer's entry would replace another instance's
		auto& surfaces = uf::graph::ofHolder<uf::sound::Surfaces>( import ).byMaterial;
		if ( const auto found = surfaces.find( name ); found != surfaces.end() ) surfaces[own] = found->second;
		uf::graph::ownModel( import ).materials[materialID] = own;
	}
	// unnamed data under its token: ambient probes
	uf::graph::ownModel( import ).tagged = import.token != 0 && uf::graph::ambient::count( uf::graph::ofHolder<pod::AmbientProbes>( import ), import.token ) > 0;
	UF_DEBUG_TIMER_MULTITRACE_END("Built graph.");
}
// remaps the model's indices into the registry its store was merged into, then uploads its images; on the main thread, registry locked
void graphdetail::placeModel( uf::graph::ImportContext& import, uf::Component& holder ) {
	UF_DEBUG_TIMER_MULTITRACE_START("Placing {}", import.model->uri);
	auto& resources = holder.getComponent<uf::graph::Resources>();
	const auto& model = *import.model;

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
		int32_t imageIndex = indices[needle];

		if ( resources.images.map[keys[imageIndex]].kind == uf::renderer::TextureKind::CUBE ) {
			texture.index = gpuIndexCube[imageIndex];
		} else {
			texture.index = gpuIndex2D[imageIndex];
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
	for ( auto& name : model.meshes ) {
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

	// its images uploaded at their usage, as the registry's materials sample them (a shared one drawn another way until now made again)
	uf::graph::useImages( resources );
	UF_DEBUG_TIMER_MULTITRACE("Uploading images...");
	for ( size_t imageID = 0; imageID < model.images.size(); ++imageID ) {
		const auto& key = model.images[imageID];
		auto& entry = resources.images[key];
		auto& image = entry.data;
		if ( entry.texture || import.streams.textures ) continue; // shared with another graph, or uploaded when streamed in
		if ( image.pixels.empty() || image.size.x == 0 || image.size.y == 0 ) {
			UF_MSG_WARNING("Image has no pixels, using the empty texture: {}", key);
			continue;
		}
		pod::Image scratch;
		entry.texture = uf::renderer::createTexture( graphdetail::drawnImage( image, entry.desc, 0, scratch ), entry.desc );
	#if UF_ENV_DREAMCAST
		if ( holder.getComponent<pod::LightLayers>().atlases.count( key ) == 0 ) uf::image::clear( image );
	#endif
	}

	// built: other graphs of this registry reuse it as is, unless `tagged`
	uf::graph::ownModel( import ).built = true;
	UF_DEBUG_TIMER_MULTITRACE_END("Placed graph.");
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
// an instance of its model outside the scene: draw and light defaults, its baker, its nodes' entities, not started
static void makeInstance( uf::Object& root ) {
	const auto& model = uf::graph::modelOf( root );
	UF_DEBUG_TIMER_MULTITRACE_START("Making an instance of {}", model.uri);
	graphdetail::readDefaults( root );
	// its baker from `graph.baking.*`, on the root whether it bakes or not; active only if enabled and the model is bakeable
	{
		using Baker = ext::BakingBehavior::Metadata;
		const auto& table = Baker::ofGraph();
		auto& baker = root.getComponent<Baker>();
		uf::property::copy( table, &baker, table.defaults ); // unset keys keep their defaults
		uf::description::load( uf::graph::layersOf( root ), table, &baker );
		if ( baker.file.empty() ) baker.file = uf::graph::lightmapsOf( root );
		baker.root = uf::io::directory( uf::graph::fileOf( root ) );
		baker.size = model.lightmaps.page;
		baker.max.layers = model.lightmaps.pages;
		ext::BakingBehavior::loaded( baker );
		baker.active = baker.enabled && model.lightmaps.bakeable;
	}

	// process nodes
	UF_DEBUG_TIMER_MULTITRACE("Processing nodes");
	for ( auto index : model.root.children ) uf::graph::makeSubtree( root, index, root );
	UF_DEBUG_TIMER_MULTITRACE_END("Made an instance.");
}
// what an instance adds to the scene, released with it: map sky and fog, surface sounds, its skeleton before its entities start, its static grid slices
// registry locked
void graphdetail::enterScene( uf::Object& root ) {
	const auto& model = uf::graph::modelOf( root );
	{
		uf::graph::Scenery read;
		uf::description::load( uf::graph::layersOf( root ), uf::graph::Scenery::properties(), &read );
		auto& scenery = uf::graph::ofHolder<uf::graph::Scenery>( root );
		if ( !read.sky.empty() ) scenery.sky = read.sky;
		if ( read.fog.distance.z > 0.0f ) { scenery.fog = read.fog; scenery.fogOf = uf::graph::tokenOf( root ); }
	}

	// an export's waves are relative to its model
	{
		const uf::stl::string directory = uf::io::directory( model.uri );
		uf::sound::GraphSounds sounds;
		uf::description::load( uf::graph::layersOf( root ), uf::sound::GraphSounds::properties(), &sounds );
		auto& surfaces = uf::graph::ofHolder<uf::sound::Surfaces>( root );
		for ( const auto& [ surface, events ] : sounds.surfaces ) for ( const auto& [ event, sound ] : events ) {
			auto& at = surfaces.sounds[surface];
			surfaces.soundsOf[surface + "/" + event].insert( uf::graph::tokenOf( root ) ); // held by each graph that declares it
			if ( at.count( event ) ) continue; // first graph's: a game's surfaces are the same in all of them
			auto& put = at[event] = sound;
			for ( auto& wave : put.waves ) if ( wave.find( "://" ) == uf::stl::string::npos ) wave = directory + wave;
		}
	}

	if ( uf::graph::skinned( root ) || !model.skins.empty() || !model.animations.empty() ) uf::animator::build( root ); // a rig without a skin too, for VRM spring bones

#if !UF_ENV_DREAMCAST
	// static world as a signed distance, meshes loaded so far, later ones come in as they load
	uf::gi::meshChanged( root );
#endif
}

void uf::graph::instantiate( uf::graph::ImportContext& import, uf::Object& root ) {
	// its model, streaming and tables as imported; placement happens as it enters
	auto& instance = root.getComponent<uf::graph::Instance>();
	instance = {};
	instance.uri = import.uri;
	root.getComponent<uf::graph::Importer>() = import.importer;
	root.getComponent<uf::graph::Streaming>() = import.streams;

	if ( !import.model->built ) ::buildModel( import );
	instance.model = import.model;
	instance.hold.token = import.token; // owns what the import put under it: probes
	::makeInstance( root );
}
void uf::graph::stage( uf::graph::Staged& staged, const uf::stl::string& filename ) {
	auto& import = staged.import;
	uf::graph::load( import, filename );
	// the load's layers on the root's origin: its tables are read from them until it enters
	auto* root = new uf::Object;
	root->getComponent<uf::ObjectBehavior::Metadata>().system.root = import.root;
	auto& origin = root->getComponent<uf::description::Origin>();
	for ( const auto& layer : import.layers ) if ( layer ) { origin.over.emplace_back( layer.get() ); origin.own.emplace_back( layer ); }
	staged.root = root;
	uf::graph::instantiate( import, *root );
#if !UF_ENV_DREAMCAST
	if ( import.importer.print.tree ) UF_MSG_INFO("{}", uf::graph::print( import ));
#endif
}
namespace {
	using Description = uf::description::Description;
	// a flag over a node's deltas, farthest first: the nearest that sets it decides; 1 on, 0 off, -1 unset
	int nearest( const uf::stl::vector<std::shared_ptr<const Description>>& deltas, uint8_t setFlag, uint8_t is ) {
		for ( auto it = deltas.rbegin(); it != deltas.rend(); ++it ) if ( (*it)->flags & setFlag ) return ( (*it)->flags & is ) ? 1 : 0;
		return -1;
	}
}
void uf::graph::makeSubtree( uf::Object& root, int32_t index, uf::Object& parent ) {
	if ( !uf::graph::modelOf( root ).nodes[index].description ) ::describeRooted( root ); // a model turned into entities without being processed, as in tests
	const auto& node = uf::graph::modelOf( root ).nodes[index];
	const auto& name = uf::graph::nameOf( uf::graph::modelOf( root ), index );

	// skipped: pesky light_Orientation nodes, nodes a delta ignores, nodes the game removed
	if ( uf::string::split( name, "_" ).back() == "Orientation" ) return;
	if ( ::nearest( uf::graph::deltasOf( root, index ), Description::IGNORE_SET, Description::IGNORE ) == 1 ) return;
	if ( uf::graph::gone( root, index ) ) return;
	if ( uf::animator::bare( root, index ) ) return; // a bone nothing is on: posed by the Animator, an entity when asked, uf::animator::attach

	uf::Object& entity = *new uf::Object;
	parent.addChild( entity );
	uf::graph::setEntity( root, index, &entity );

	uf::graph::make( root, index, entity );

	for ( auto childIndex : node.children ) uf::graph::makeSubtree( root, childIndex, entity );
}
bool uf::graph::make( uf::Object& root, int32_t index, uf::Object& entity ) {
	if ( index < 0 || index >= (int32_t) uf::graph::modelOf( root ).nodes.size() ) return false;
	if ( !uf::graph::modelOf( root ).nodes[index].description ) ::describeRooted( root );
	const auto& model = uf::graph::modelOf( root );
	const auto& node = model.nodes[index];
	const auto& name = uf::graph::nameOf( model, index );
	auto& metadata = entity.getComponent<uf::ObjectBehavior::Metadata>();
	const auto deltas = uf::graph::deltasOf( root, index );

	// its imported description, then the instance's light layer, then its deltas from file and editor
	// a delta's anchor places it under another node's entity by name, if that entity exists yet
	uf::description::Placement placement;
	placement.root = root.getComponent<uf::ObjectBehavior::Metadata>().system.root;
	placement.start = root.isValid(); // a staged instance's entities start as it enters
	placement.anchor = [&root]( pod::Transform<>& transform, const Description& layer ) {
		const auto& model = uf::graph::modelOf( root );
		auto* node = uf::graph::find( model, layer.anchor );
		auto* under = node ? uf::graph::entityOf( root, (int32_t) ( node - model.nodes.data() ) ) : NULL;
		if ( !under || !under->hasComponent<pod::Transform<>>() ) return;
		transform = uf::transform::reference( transform, under->getComponent<pod::Transform<>>(), ( layer.transformSet & Description::REORIENT ) != 0 );
		transform.position = -transform.position;
	};

	if ( const int still = ::nearest( deltas, Description::STATIC_SET, Description::STATIC ); still >= 0 ) metadata.system.ignoreGraph = still == 1; // a light's is set below

	// an imported light, by its light.power: scaled by the graph's light defaults, a sun by its own; range to where it is too dim unless set
	const uf::stl::vector<const Description*> layers{ node.description };
	float power = 0.0f;
	if ( uf::description::read( layers, "light.power", power ) ) {
		static const uf::graph::LightDefaults none;
		const auto* defaults = std::as_const( root ).getComponentPointer<uf::graph::LightDefaults>();
		const auto& lights = defaults ? *defaults : none;
		metadata.system.ignoreGraph = !uf::renderer::caps().lights || lights.still; // a renderer without lights leaves them alone
		using ext::LightBehavior::SPOT, ext::LightBehavior::DIRECTIONAL;
		const float LIGHT_POWER_CUTOFF = 0.005f;
		ext::LightBehavior::Type type = ext::LightBehavior::POINT;
		float range = 0.0f, outer = 180.0f, inner = 180.0f, exponent = 1.0f, spread = 0.0f;
		float attenuation[3] = {};
		pod::Vector3f color = { 1, 1, 1 };
		uf::description::read( layers, "light.type", type );
		uf::description::read( layers, "light.color", color );
		uf::description::read( layers, "light.range", range );
		uf::description::read( layers, "light.attenuation", attenuation );
		uf::description::read( layers, "light.cone.outer", outer );
		uf::description::read( layers, "light.cone.inner", inner );
		uf::description::read( layers, "light.cone.exponent", exponent );
		uf::description::read( layers, "light.spread", spread );
		power *= type == DIRECTIONAL ? lights.sun.scale : lights.scale;
		if ( range <= 0.0f ) {
			if ( power > LIGHT_POWER_CUTOFF ) {
				range = std::sqrt( (power / LIGHT_POWER_CUTOFF) - 1.0f );
			} else {
				range = 0.001f;
			}
		}

		uf::description::Builder light;
		light.set( "light.radius", pod::Vector2f{ range, 0.001f } ); // [far, near]: its shadow map's reversed depth ends at its range
		light.set( "light.power", power );
		// a source light's own falloff: the importer set power at distance 0 and range where it ends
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
			// cascade reach and biases live in the shader and behavior unless the graph's `lights.sun` overrides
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

	// the graph node behavior first: its body is sized from its mesh
	if ( const auto* found = uf::instantiator::behaviorOf( "GraphNodeBehavior" ) ) entity.addBehavior( *found, true );

	static const auto nothing = std::make_shared<const uf::description::Description>();
	return entity.load( node.description ? *node.description : *nothing, std::move( placement ) );
}

uf::renderer::ObjectId graphdetail::addObject( uf::Object& root, const pod::Node& node, uf::Object& entity ) {
	const auto& model = uf::graph::modelOf( root );
	const int32_t index = (int32_t) ( &node - model.nodes.data() );
	const auto& overrides = entity.getComponent<pod::Drawable>().overrides;
	pod::Instance::Object object{ .model = uf::transform::model( entity.getComponent<pod::Transform<>>() ) };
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
	return graphdetail::addObject( root, node, entity, object, graphdetail::follows( root, node, entity ) );
}
// ambient follows it as it moves: a body with mass, a skinned mesh, or the graph's `ambient.follow`
bool graphdetail::follows( const uf::Object& root, const pod::Node& node, uf::Object& entity ) {
	const auto& body = uf::ObjectBehavior::physicsOf( entity );
	const bool massive = body.type != uf::ObjectBehavior::NONE && body.mass > 0.0f;
	return body.category == "dynamic" || ( body.category.empty() && massive ) || node.skin >= 0 || uf::graph::drawDefaultsOf( root ).ambientFollow;
}
size_t uf::graph::updateFollowing( uf::Object& root ) {
	const auto& model = uf::graph::modelOf( root );
	size_t updated = 0;
	for ( int32_t index = 0; index < (int32_t) model.nodes.size(); ++index ) {
		auto* entity = uf::graph::entityOf( root, index );
		const auto object = uf::graph::objectOf( entity );
		if ( !object ) continue;
		uf::drawable::follow( object, graphdetail::follows( root, model.nodes[index], *entity ) );
		++updated;
	}
	return updated;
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

	// draw overrides, and the graph's draw defaults unless it loads its own model, whose `graph.*` they are
	if ( node.mesh >= 0 ) {
		auto& overrides = self.getComponent<pod::Drawable>().overrides;
		overrides = {};
		uf::description::load( self, pod::Drawable::Overrides::properties(), &overrides );
		if ( !uf::drawable::loadsModel( self ) ) uf::description::load( self, pod::Drawable::Overrides::ofDefaults(), &overrides );
	}

	// a joint a delta places absolutely, not by offset or anchor, is held over its animation: a bone the editor moved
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
		graphdetail::addObject( root, node, self );

		pod::Instance::Bounds bounds = {};
		for ( auto& primitive : resources.primitives.map[model.meshes[node.mesh]] ) {
			bounds.min = uf::vector::min( bounds.min, primitive.instance.bounds.min );
			bounds.max = uf::vector::max( bounds.max, primitive.instance.bounds.max );
		}
		bounds.center = (bounds.max + bounds.min) * 0.5f;
		bounds.extent = uf::vector::abs(bounds.max - bounds.min) * 0.5f;

		// its body's shape size defaults to its mesh bounds
		{
			auto& physics = self.getComponent<uf::ObjectBehavior::Metadata>().physics; // as physicsOf read it; a mesh body pins its mesh, see uf::graph::canEvictMesh
			if ( physics.type != uf::ObjectBehavior::NONE && !uf::ObjectBehavior::ofItsMesh( physics ) ) {
				if ( !uf::vector::isValid( physics.center ) ) physics.center = bounds.center;
				if ( !uf::vector::isValid( physics.extent ) ) physics.extent = bounds.extent;
				if ( !uf::vector::isValid( physics.min ) ) physics.min = bounds.min;
				if ( !uf::vector::isValid( physics.max ) ) physics.max = bounds.max;
			}
		}
	}
}
void uf::GraphNodeBehavior::tick( uf::Object& self ) {}
void uf::GraphNodeBehavior::render( uf::Object& self ) {}
void uf::GraphNodeBehavior::destroy( uf::Object& self ) {}
