#include <limen/engine/property/property.h>
#include <limen/engine/description/description.h>
#include <limen/engine/scene/settings.h>
#include <limen/engine/io/io.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/importer.h>
#include <limen/engine/graph/animated.h>
#include <limen/engine/graph/spawn.h>
#include <limen/engine/asset/asset.h>
#include <limen/engine/object/behaviors/graph.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/engine/animation/animator.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/gi/static.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/hash.h>
#include <limen/utils/debug/profile.h>
#include <limen/utils/thread/thread.h>
#include <limen/utils/string/base64.h>
#include <limen/utils/memory/map.h>
#include <limen/utils/memory/unordered_set.h>
#include <limen/utils/memory/memcpy.h>
#include <limen/ext/xatlas/xatlas.h>
#include <limen/utils/math/physics/broadphase/bvh.h>

#include <limen/utils/init/init.h>
#include <limen/engine/ext.h>

#if LIMEN_ENV_DREAMCAST
	#define LIMEN_DEBUG_TIMER_MULTITRACE_START(...) LIMEN_TIMER_MULTITRACE_START(__VA_ARGS__)
	#define LIMEN_DEBUG_TIMER_MULTITRACE(...) LIMEN_TIMER_MULTITRACE(__VA_ARGS__)
	#define LIMEN_DEBUG_TIMER_MULTITRACE_END(...) LIMEN_TIMER_MULTITRACE_END(__VA_ARGS__)
#else
	#define LIMEN_DEBUG_TIMER_MULTITRACE_START(...)
	#define LIMEN_DEBUG_TIMER_MULTITRACE(...)
	#define LIMEN_DEBUG_TIMER_MULTITRACE_END(...)
#endif


// to-do: fix LOD1+ breaking

#include "graph_internal.h"
#include "../baking/behavior.h"
#include <limen/engine/light/behavior.h>

using namespace graphdetail;

limen::Component& limen::graph::storeOf( limen::graph::ImportContext& import ) {
	if ( !import.store ) import.store = std::make_shared<limen::Component>();
	return *import.store;
}
limen::description::Builder& limen::graph::builderOf( limen::graph::ImportContext& import, const pod::Node& node ) {
	const auto& nodes = import.model->nodes;
	LIMEN_ASSERT( &node >= nodes.data() && &node < nodes.data() + nodes.size() ); // must be one of its nodes, not a copy
	return limen::graph::builderOf( import, (int32_t) ( &node - nodes.data() ) );
}
limen::description::Builder& limen::graph::builderOf( limen::graph::ImportContext& import, int32_t index ) {
	const size_t count = import.model->nodes.size();
	LIMEN_ASSERT( 0 <= index && index < (int32_t) count );
	auto& nodes = import.nodes;
	if ( nodes.size() < count ) nodes.resize( count );
	return nodes[index];
}
limen::description::Builder& limen::graph::builderOf( limen::graph::ImportContext& import ) {
	return import.imported;
}

namespace {
	// a node's description, holding its name and place; while importing, its builder's
	const limen::description::Description* describedOf( const limen::graph::Model& model, const limen::graph::ImportContext* import, int32_t index ) {
		const auto& nodes = model.nodes;
		if ( index < 0 || index >= (int32_t) nodes.size() ) return nullptr;
		if ( const auto* d = nodes[index].description ) return d;
		if ( import && index < (int32_t) import->nodes.size() ) return &import->nodes[index].draft();
		return nullptr;
	}
	const limen::stl::string& nameIn( const limen::graph::Model& model, const limen::graph::ImportContext* import, int32_t index ) {
		static const limen::stl::string none;
		const auto* d = ::describedOf( model, import, index );
		return d ? d->name : none;
	}
	pod::Transform<> localIn( const limen::graph::Model& model, const limen::graph::ImportContext* import, int32_t index ) {
		const auto* d = ::describedOf( model, import, index );
		return d ? limen::description::placed( { d } ) : pod::Transform<>{};
	}
	pod::Matrix4f placeIn( const limen::graph::Model& model, const limen::graph::ImportContext* import, int32_t index ) {
		pod::Matrix4f matrix = limen::matrix::identity();
		using Description = limen::description::Description;
		const auto& nodes = model.nodes;
		for ( size_t depth = 0; 0 <= index && index < (int32_t) nodes.size() && depth <= nodes.size(); ++depth ) {
			matrix = limen::matrix::multiply( limen::transform::model( ::localIn( model, import, index ) ), matrix );
			const auto& described = nodes[index].description; // while importing: under its parent unless the importer placed it absolutely
			const bool under = described ? ( described->transformSet & Description::REFERENCE ) != 0 : !( import && import->absolute.count( index ) );
			const int32_t parent = nodes[index].parent;
			if ( !under || parent == index ) break;
			index = parent;
		}
		return matrix;
	}
}
const limen::stl::string& limen::graph::nameOf( const limen::graph::Model& model, int32_t index ) { return ::nameIn( model, NULL, index ); }
const limen::stl::string& limen::graph::nameOf( const limen::graph::ImportContext& import, int32_t index ) { return ::nameIn( *import.model, &import, index ); }
pod::Transform<> limen::graph::localOf( const limen::graph::Model& model, int32_t index ) { return ::localIn( model, NULL, index ); }
pod::Transform<> limen::graph::localOf( const limen::graph::ImportContext& import, int32_t index ) { return ::localIn( *import.model, &import, index ); }
pod::Matrix4f limen::graph::placeOf( const limen::graph::Model& model, int32_t index ) { return ::placeIn( model, NULL, index ); }
pod::Matrix4f limen::graph::placeOf( const limen::graph::ImportContext& import, int32_t index ) { return ::placeIn( *import.model, &import, index ); }
void limen::graph::describeKeys( limen::graph::ImportContext& import, int32_t index, ext::json::Value keys ) {
	if ( index < 0 || index >= (int32_t) import.model->nodes.size() || !ext::json::isObject( keys ) ) return;
	auto& builder = limen::graph::builderOf( import, index );
	const auto member = []( const ext::json::Value& json, const char* key ) -> const ext::json::Value& { static const ext::json::Value none; return ext::json::isObject( json ) && json.contains( key ) ? json[key] : none; };
	const auto take = [&]( const char* key ) { ext::json::Value value; if ( keys.contains( key ) ) { value = keys[key]; keys.erase( key ); } return value; };
	// an entity file's own keys
	if ( const auto id = take( "id" ); !id.is_null() ) builder.id( limen::description::Id::of( id ) );
	for ( const auto& name : take( "behaviors" ) ) if ( name.is<limen::stl::string>() ) builder.behavior( name.as<limen::stl::string>() );
	// relative paths resolve from the graph's folder
	const auto resolved = [&]( const ext::json::Value& uri ) { return limen::io::resolveURI( uri.as<limen::stl::string>(), import.root ); };
	for ( const auto& uri : take( "imports" ) ) if ( uri.is<limen::stl::string>() ) builder.prefab( resolved( uri ) );
	for ( const auto& uri : take( "assets" ) ) if ( uri.is<limen::stl::string>() ) builder.asset( resolved( uri ) );
	// the region it declares, with bounds or anchor and portals, or the one it is in
	if ( const auto region = take( "region" ); member( region, "id" ).is<int64_t>() ) {
		auto& declared = import.regions.emplace_back();
		declared.id = region["id"].as<int64_t>();
		declared.node = index;
		if ( const auto& bounds = member( region, "bounds" ); ext::json::isArray( bounds ) && bounds.size() == 2 ) {
			declared.bounded = true;
			declared.min = limen::vector::decode( bounds[0], pod::Vector3f{} );
			declared.max = limen::vector::decode( bounds[1], pod::Vector3f{} );
		} else if ( ext::json::isArray( member( region, "anchor" ) ) ) {
			declared.anchored = true;
			declared.anchor = limen::vector::decode( region["anchor"], pod::Vector3f{} );
		}
		for ( const auto& at : member( region, "portals" ) ) {
			if ( !member( at, "to" ).is<int64_t>() ) continue;
			auto& portal = declared.portals.emplace_back();
			portal.to = at["to"].as<int64_t>();
			if ( ext::json::isArray( member( at, "at" ) ) ) portal.at = limen::vector::decode( at["at"], pod::Vector3f{} );
			portal.radius = member( at, "radius" ).as<float>( -1.0f );
		}
	}
	if ( const auto in = take( "region_in" ); in.is<int64_t>() ) import.in.emplace_back( index, in.as<int64_t>() );
	if ( !member( member( keys, "debug" ), "parent node transforms" ).as<bool>( true ) ) import.absolute.insert( index );
	for ( const char* key : { "debug.parent node transforms", "system" } ) limen::property::erase( keys, key );
	// the rest: its properties
	builder.keys( keys, import.model->uri, import.root );
}

namespace {
	// builds each node's description from its importer's builder, under its parent unless placed absolutely
	// an ID belongs to the first node declaring it; a repeat gets none, as deltas, records and mail are keyed by it
	// `debug.simple`: only the world keeps its behaviors, prefabs, assets and children
	void describeEntries( limen::graph::Model& model, limen::graph::ImportContext* import, bool simple ) {
		auto& ids = model.nodeIds;
		ids.clear();
		const auto keyOf = []( const limen::description::Id& id ) { return id.key(); };
		for ( size_t index = 0; index < model.nodes.size(); ++index ) if ( const auto& d = model.nodes[index].description; d && d->id.valid() ) ids.emplace( keyOf( d->id ), (int32_t) index );
		size_t again = 0;
		limen::stl::string example;
		for ( size_t index = 0; index < model.nodes.size(); ++index ) {
			auto& node = model.nodes[index];
			if ( node.description ) continue;
			limen::description::Builder none;
			auto& builder = import && index < import->nodes.size() ? import->nodes[index] : none;
			const auto name = builder.draft().name;
			if ( !( import && import->absolute.count( (int32_t) index ) ) ) builder.referenced();
			auto description = builder.build();
			// what its importer set that no property takes, or as another kind, as a file's would be: logged, and its keys reported unclaimed
			for ( const auto& message : builder.report().messages ) LIMEN_MSG_WARNING( "{}: node {}: {}", model.uri, name, message );
			limen::description::noteUnclaimed( builder.report().unclaimed, model.uri );
			if ( name != "worldspawn" && simple ) { description.behaviors.clear(); description.prefabs.clear(); description.assets.clear(); description.children.clear(); }
			if ( !description.id.valid() ) description.id = { limen::description::Id::NODE, (uint32_t) index };
			if ( !ids.emplace( keyOf( description.id ), (int32_t) index ).second ) {
				if ( !again++ ) example = FMT_FORMAT( "{} ({}, as {} said first)", description.id.text(), name, limen::graph::nameOf( model, ids[keyOf( description.id )] ) );
				description.id = {};
			}
			model.descriptions.emplace_back( std::make_shared<const limen::description::Description>( std::move( description ) ) );
			node.description = model.descriptions.back().get();
		}
		if ( again ) LIMEN_MSG_WARNING( "{}: {} of its nodes say an ID another said first, and have none (the first: {})", model.uri, again, example );
	}
	// describes a model built in code rather than imported, as tests do
	void describeRooted( limen::Object& root ) {
		const auto* importer = std::as_const( root ).getComponentPointer<limen::graph::Importer>();
		::describeEntries( limen::graph::ownModel( root ), NULL, importer && importer->simple );
	}
}
void limen::graph::describe( limen::graph::ImportContext& import ) {
	// the builders are moved out and released once described
	limen::graph::ImportContext taken;
	taken.imported = std::exchange( import.imported, {} );
	taken.nodes = std::exchange( import.nodes, {} );
	taken.absolute = std::exchange( import.absolute, {} );
	taken.regions = std::exchange( import.regions, {} );
	taken.in = std::exchange( import.in, {} );
	auto& model = limen::graph::ownModel( import );
	// `regions.list`: node-declared regions first, `in` memberships applied
	if ( !taken.regions.empty() ) {
		auto regions = taken.regions;
		for ( const auto& [ index, id ] : taken.in ) for ( auto& region : regions ) if ( region.id == id ) { region.members.emplace_back( index ); break; }
		taken.imported.set( "regions.list", regions );
	}
	// the importer's description; the entity's `graph` keys layer over it
	for ( const auto& message : taken.imported.report().messages ) LIMEN_MSG_WARNING( "{}: {}", model.uri, message );
	limen::description::noteUnclaimed( taken.imported.report().unclaimed, model.uri );
	if ( !taken.imported.draft().values.empty() ) model.imported = std::make_shared<const limen::description::Description>( taken.imported.build() );
	::describeEntries( model, &taken, import.importer.simple );
}

limen::stl::string limen::graph::fileOf( const limen::graph::ImportContext& import ) { return import.uri.empty() ? import.model->uri : import.uri; }
limen::stl::string limen::graph::fileOf( const limen::Object& root ) {
	const auto* instance = limen::graph::instanceOf( root );
	return instance && !instance->uri.empty() ? instance->uri : limen::graph::modelOf( root ).uri;
}
namespace {
	// the baker's `baking.output`, else named after its file, its export's the same as its source's
	limen::stl::string lightmapsIn( const limen::stl::vector<const limen::description::Description*>& layers, const limen::stl::string& file ) {
		limen::stl::string output;
		if ( limen::description::read( layers, "graph.baking.output", output ) && !output.empty() ) return output;
		return "./lightmap." + limen::io::filename( limen::asset::exportBase( limen::io::uncompressed( file ) ) ) + ".%i.png";
	}
}
limen::stl::string limen::graph::lightmapsOf( const limen::graph::ImportContext& import ) { return ::lightmapsIn( limen::graph::layersOf( import ), limen::graph::fileOf( import ) ); }
limen::stl::string limen::graph::lightmapsOf( const limen::Object& root ) { return ::lightmapsIn( limen::graph::layersOf( root ), limen::graph::fileOf( root ) ); }
limen::stl::string limen::graph::lightmapsOf( const limen::Object& root, const limen::stl::string& file ) { return ::lightmapsIn( limen::graph::layersOf( root ), file ); }

// builds the model once in its import's store, touching nothing of the scene's; another import of the model reuses it
// describes entries, finds lightmaps, sets image upload descriptors and applies material deltas; registry placement is graphdetail::placeModel
static void buildModel( limen::graph::ImportContext& import ) {
	LIMEN_DEBUG_TIMER_MULTITRACE_START("Building {}", import.model->uri);
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
	limen::graph::describe( import ); // models built in code are described here too
	limen::graph::ownModel( import ).bones = limen::animator::bonesOf( *import.model, resources );

	const bool sceneLightmaps = import.sceneLightmaps;

	// stores temporary metadata for textures (that can be deduced at runtime)
	limen::stl::unordered_map<limen::stl::string, TextureDescriptor> textureDescriptors;

	// process lightmap
	LIMEN_DEBUG_TIMER_MULTITRACE("Parsing lightmaps");
	// whether it may be baked and draw lightmaps; lightmaps of its own say otherwise
	const auto& importer = import.importer;
	bool bakeable = true;
	uint32_t pages = 0; // highest draw auxID + 1
	// lightmaps the importer supplied, a map's per cell
	limen::stl::vector<limen::stl::string> ownLightmaps;
	for ( const auto& key : import.model->images ) if ( const auto found = resources.images.map.find( key ); found != resources.images.map.end() && found->second.lightmap ) ownLightmaps.emplace_back( key );
	if ( !ownLightmaps.empty() ) {
		bakeable = false;
		if ( sceneLightmaps ) {
			for ( const auto& key : ownLightmaps ) {
				textureDescriptors[key].srgb = false;
			#if !LIMEN_ENV_DREAMCAST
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
		const auto output = limen::graph::lightmapsOf( import );
		const auto folder = limen::io::directory( limen::graph::fileOf( import ) );
		limen::stl::unordered_map<size_t, limen::stl::string> filenames;
		limen::stl::unordered_map<size_t, size_t> lightmapIDs;
		uint32_t lightmapCount = 0;

		for ( const auto& name : import.model->meshes ) {
			auto& primitives = resources.primitives[name];
			for ( auto& primitive : primitives ) {
				filenames[primitive.instance.auxID] = limen::string::replace( output, "%i", FMT_FORMAT( "{}", primitive.instance.auxID ) );

				lightmapCount = std::max( lightmapCount, primitive.instance.auxID + 1 );
			}
		}

		bool lightmapped = sceneLightmaps && importer.lightmap != limen::property::Toggle::OFF;
		if ( importer.lightmap == limen::property::Toggle::OFF || !sceneLightmaps ) bakeable = false;

		if ( lightmapped && importer.lightmap == limen::property::Toggle::AUTO ) {
			uint32_t mtime = limen::io::mtime( import.model->uri );
			// lightmaps are considered stale if they're older than the graph's source
			bool stale = false;
			for ( auto& pair : filenames ) {
				limen::stl::string filename = limen::io::resolveURI( pair.second, folder );
				auto time = limen::io::mtime(filename);
				if ( !limen::io::exists( filename ) ) continue;
				if ( time < mtime ) {
					LIMEN_MSG_INFO("Stale lightmap detected, disabling use of lightmaps: {}", filename);
					stale = true;
					break;
				}
			}
			lightmapped = !stale;
		}


		pages = lightmapCount;

		if ( lightmapped ) {
			for ( auto& pair : filenames ) {
				auto f = limen::io::resolveURI( pair.second, folder );
				if ( !limen::io::exists( f ) ) {
					lightmapped = false; // unbaked: use none
					break;
				}
			}
		}
		if ( lightmapped ) {
			auto& model = limen::graph::ownModel( import ); // lightmaps become model images
			for ( auto& pair : filenames ) {
				auto i = pair.first;
				auto f = limen::io::locate( pair.second, folder ); // the key: the original image, whatever the renderer reads
				const auto file = limen::io::preferred( f ); // what the renderer reads

				auto textureID = model.textures.size();
				auto imageID = model.images.size();

				auto& texture = resources.textures[model.textures.emplace_back(f)];
				auto& entry = resources.images[model.images.emplace_back(f)];
				auto& image = entry.data;
			#if !LIMEN_ENV_DREAMCAST // every Dreamcast renderer draws dtex
				if ( file != f && limen::io::extension( file ) == "dtex" ) entry.full = { f, 0, 0 }; // the original, for renderers without dtex
			#endif
				if ( !import.streams.textures ) {
					limen::image::open( image, file, false );
				} else {
					// streamed like the model's images; without a stream entry it stays dark
					model.streams.images[f] = { file, 0, 0 };
					image.filename = file;
				}

				texture.index = imageID;

				lightmapIDs[i] = textureID;

				bakeable = false;

				textureDescriptors[f].srgb = false;
			#if !LIMEN_ENV_DREAMCAST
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
		auto& built = limen::graph::ownModel( import );
		// a page's size once: as set, else the unwrapper's, xatlas's own or the engine's
		const pod::Vector2ui page = importer.page.x ? importer.page : built.lightmaps.page.x ? built.lightmaps.page : pod::Vector2ui{ limen::graph::Importer::PAGE, limen::graph::Importer::PAGE };
		built.lightmaps = { bakeable, pages, page };
		built.clockwise = importer.invert;
		// parent links from children; `debug.simple` keeps only the world's mesh; the worldspawn index is read by reloads before its entity starts
		auto& entries = built.nodes;
		built.world = -1;
		for ( int32_t index = 0; index < (int32_t) entries.size(); ++index ) {
			for ( auto child : entries[index].children ) if ( 0 <= child && child < (int32_t) entries.size() ) entries[child].parent = index;
			const bool world = limen::graph::nameOf( import, index ) == "worldspawn";
			if ( world ) built.world = index;
			if ( importer.simple && !world ) entries[index].mesh = -1;
		}
	}

	const auto& model = *import.model;
	// importers' cube maps, exported
	for ( const auto& key : model.images ) if ( const auto found = resources.images.map.find( key ); found != resources.images.map.end() && found->second.kind == limen::renderer::TextureKind::CUBE ) textureDescriptors[key].layers = 6;

	// figure out what texture is what exactly
	LIMEN_DEBUG_TIMER_MULTITRACE("Determining format of textures");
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
	// an animated texture's frames are uploaded as its own image is
	{
		limen::graph::TextureAnimations animations;
		limen::description::load( limen::graph::layersOf( import ), limen::graph::TextureAnimations::properties(), &animations );
		for ( const auto& animation : animations.list ) {
			auto texture = resources.textures.map.find( animation.texture );
			if ( texture == resources.textures.map.end() || texture->second.index < 0 || texture->second.index >= (int32_t) model.images.size() ) continue;
			const auto own = textureDescriptors[model.images[texture->second.index]];
			for ( const auto& frame : animation.frames ) textureDescriptors[frame] = own;
		}
	}

	LIMEN_DEBUG_TIMER_MULTITRACE("Processing images...");
	for ( size_t imageID = 0; imageID < model.images.size(); ++imageID ) {
		const auto& key = model.images[imageID];
		auto& entry = resources.images[key];
		auto& image = entry.data;
		if ( entry.texture ) continue;
		// kind is set up front so a streamed or empty image keeps its slot; the backend's empty texture stands in until it arrives
		entry.kind = textureDescriptors[key].layers == 6 ? limen::renderer::TextureKind::CUBE : limen::renderer::TextureKind::FLAT;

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
		uint8_t filter = importer.filter != 0xFF ? importer.filter : entry.filter != 0xFF ? entry.filter : (uint8_t) limen::renderer::TextureFilter::LINEAR;
		if ( const auto* delta = limen::graph::imageDeltaOf( import, (int32_t) imageID ); delta && delta->filter != 0xFF ) filter = delta->filter;
		desc.filter = (limen::renderer::TextureFilter) filter;
	}

	// patch materials/textures
	LIMEN_DEBUG_TIMER_MULTITRACE("Patching textures/materials");
	// `materials.<id>` deltas over the importer's material: a material its delta changes is its own, keyed by the delta, so another instance of the model
	// (its share key differs by the delta) keeps the importer's
	for ( size_t materialID = 0; materialID < model.materials.size(); ++materialID ) {
		const auto* delta = limen::graph::materialDeltaOf( import, (int32_t) materialID );
		if ( !delta ) continue;
		const auto name = model.materials[materialID];
		limen::stl::vector<uint8_t> bytes;
		limen::stl::writer w( bytes );
		limen::property::packAll( limen::graph::Importer::Material::properties(), delta, w );
		const auto own = FMT_FORMAT( "{}@{:016x}", name, limen::algo::fnv1a<uint64_t>( limen::stl::string( bytes.begin(), bytes.end() ) ) );
		auto material = resources.materials[name];
		limen::graph::applyMaterial( material, *delta, resources );
		resources.materials[own] = material;
		if ( !import.importer.ownStore ) resources.materials.erase( name ); // read into its own store, then merged: the importer's entry would replace another instance's
		auto& surfaces = limen::graph::ofHolder<limen::sound::Surfaces>( import ).byMaterial;
		if ( const auto found = surfaces.find( name ); found != surfaces.end() ) surfaces[own] = found->second;
		limen::graph::ownModel( import ).materials[materialID] = own;
	}
	// unnamed data under its token: ambient probes
	limen::graph::ownModel( import ).tagged = import.token != 0 && limen::graph::ambient::count( limen::graph::ofHolder<pod::AmbientProbes>( import ), import.token ) > 0;
	LIMEN_DEBUG_TIMER_MULTITRACE_END("Built graph.");
}
// remaps the model's indices into the registry its store was merged into, then uploads its images; on the main thread, registry locked
void graphdetail::placeModel( limen::graph::ImportContext& import, limen::Component& holder ) {
	LIMEN_DEBUG_TIMER_MULTITRACE_START("Placing {}", import.model->uri);
	auto& resources = holder.getComponent<limen::graph::Resources>();
	const auto& model = *import.model;

	// remap textures->images IDs
	LIMEN_DEBUG_TIMER_MULTITRACE("Remapping texture -> image IDs");

	// separate texture2Ds and textureCubes from images
	limen::stl::vector<int32_t> gpuIndex2D(resources.images.keys.size(), -1);
	limen::stl::vector<int32_t> gpuIndexCube(resources.images.keys.size(), -1);

	int32_t count2D = 0;
	int32_t countCube = 0;
	for ( size_t i = 0; i < resources.images.keys.size(); ++i ) {
		auto& key = resources.images.keys[i];
		const auto kind = resources.images.map[key].kind;

		if ( kind == limen::renderer::TextureKind::CUBE ) {
			gpuIndexCube[i] = countCube++;
		} else if ( kind == limen::renderer::TextureKind::FLAT ) {
			gpuIndex2D[i] = count2D++;
		} else {
			LIMEN_MSG_DEBUG_IN(Graph, "Invalid kind {} for: {}", (int) kind, key );
		}
	}

	for ( auto& name : model.textures ) {
		auto& texture = resources.textures[name];
		auto& keys = resources.images.keys;
		auto& indices = resources.images.indices;

		if ( !(0 <= texture.index && texture.index < model.images.size()) ) continue;

		auto& needle = model.images[texture.index];
		int32_t imageIndex = indices[needle];

		if ( resources.images.map[keys[imageIndex]].kind == limen::renderer::TextureKind::CUBE ) {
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
	LIMEN_DEBUG_TIMER_MULTITRACE("Remapping material -> texture IDs");
	for ( auto& name : model.materials ) {
		auto& material = resources.materials[name];
		// test bench: engine.scenes.gi.debug.glossy
		for ( const auto& rule : limen::scene::settings.gi.debug.glossy ) {
			if ( rule.match.empty() || name.find( rule.match ) == limen::stl::string::npos ) continue;
			if ( !limen::property::isUnset( rule.roughness ) ) material.factorRoughness = rule.roughness;
			if ( !limen::property::isUnset( rule.metallic ) ) material.factorMetallic = rule.metallic;
		}
		auto& keys = resources.textures.keys;
		auto& indices = resources.textures.indices;
		limen::stl::vector<int32_t*> IDs = { &material.indexCubemap };
		for ( const auto& field : limen::graph::materialTextures() ) IDs.emplace_back( &( material.*field.index ) );
		for ( auto* pointer : IDs ) {
			auto& ID = *pointer;
			if ( !(0 <= ID && ID < model.textures.size()) ) continue;
			remapTextureID( ID );
		}
	}

	// remap instance variables
	LIMEN_DEBUG_TIMER_MULTITRACE("Remapping instance -> material IDs");
	for ( auto& name : model.meshes ) {
		if ( std::find( import.kept.begin(), import.kept.end(), name ) != import.kept.end() ) continue; // (the scene's, in its places already)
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
	limen::graph::useImages( resources );
	LIMEN_DEBUG_TIMER_MULTITRACE("Uploading images...");
	for ( size_t imageID = 0; imageID < model.images.size(); ++imageID ) {
		const auto& key = model.images[imageID];
		auto& entry = resources.images[key];
		auto& image = entry.data;
		if ( entry.texture || import.streams.textures ) continue; // shared with another graph, or uploaded when streamed in
		if ( image.pixels.empty() || image.size.x == 0 || image.size.y == 0 ) {
			LIMEN_MSG_WARNING("Image has no pixels, using the empty texture: {}", key);
			continue;
		}
		pod::Image scratch;
		entry.texture = limen::renderer::createTexture( graphdetail::drawnImage( image, entry.desc, 0, scratch ), entry.desc );
	#if LIMEN_ENV_DREAMCAST
		if ( holder.getComponent<pod::LightLayers>().atlases.count( key ) == 0 ) limen::image::clear( image );
	#endif
	}

	// built: other graphs of this registry reuse it as is, unless `tagged`
	limen::graph::ownModel( import ).built = true;
	LIMEN_DEBUG_TIMER_MULTITRACE_END("Placed graph.");
}
void graphdetail::readDefaults( limen::Object& root ) {
	const auto layers = limen::graph::layersOf( root );
	auto& draws = root.getComponent<limen::graph::DrawDefaults>();
	draws = {};
	limen::description::load( layers, limen::graph::DrawDefaults::properties(), &draws );
	auto& lights = root.getComponent<limen::graph::LightDefaults>();
	lights = {};
	limen::description::load( layers, limen::graph::LightDefaults::properties(), &lights );
}
// an instance of its model outside the scene: draw and light defaults, its baker, its nodes' entities, not started
static void makeInstance( limen::Object& root ) {
	const auto& model = limen::graph::modelOf( root );
	LIMEN_DEBUG_TIMER_MULTITRACE_START("Making an instance of {}", model.uri);
	graphdetail::readDefaults( root );
	// its baker from `graph.baking.*`, on the root whether it bakes or not; active only if enabled and the model is bakeable
	{
		using Baker = limen::BakingBehavior::State;
		const auto& table = Baker::ofGraph();
		auto& baker = root.getComponent<Baker>();
		limen::property::copy( table, &baker, table.defaults ); // unset keys keep their defaults
		limen::description::load( limen::graph::layersOf( root ), table, &baker );
		if ( baker.file.empty() ) baker.file = limen::graph::lightmapsOf( root );
		baker.root = limen::io::directory( limen::graph::fileOf( root ) );
		baker.size = model.lightmaps.page;
		baker.max.layers = model.lightmaps.pages;
		limen::BakingBehavior::loaded( baker );
		baker.active = baker.enabled && model.lightmaps.bakeable;
	}

	// process nodes
	LIMEN_DEBUG_TIMER_MULTITRACE("Processing nodes");
	for ( auto index : model.root.children ) limen::graph::makeSubtree( root, index, root );
	LIMEN_DEBUG_TIMER_MULTITRACE_END("Made an instance.");
}
// what an instance adds to the scene, released with it: map sky and fog, surface sounds, its skeleton before its entities start, its static grid slices
// registry locked
void graphdetail::enterScene( limen::Object& root ) {
	const auto& model = limen::graph::modelOf( root );
	{
		limen::graph::Scenery read;
		limen::description::load( limen::graph::layersOf( root ), limen::graph::Scenery::properties(), &read );
		auto& scenery = limen::graph::ofHolder<limen::graph::Scenery>( root );
		if ( !read.sky.empty() ) scenery.sky = read.sky;
		if ( read.fog.distance.z > 0.0f ) { scenery.fog = read.fog; scenery.fogOf = limen::graph::tokenOf( root ); }
		if ( !limen::property::isUnset( read.ambient.x ) ) { scenery.ambient = read.ambient; scenery.ambientOf = limen::graph::tokenOf( root ); LIMEN_MSG_DEBUG( "graph: its sky's ambient {:.3f} {:.3f} {:.3f}, over the scene's", read.ambient.x, read.ambient.y, read.ambient.z ); }
		if ( !read.bounced ) { scenery.bounced = false; scenery.bouncedOf = limen::graph::tokenOf( root ); }
	}
	// its animated textures, played with the scene's
	{
		limen::graph::TextureAnimations read;
		limen::description::load( limen::graph::layersOf( root ), limen::graph::TextureAnimations::properties(), &read );
		if ( !read.list.empty() ) limen::graph::addAnimations( limen::graph::ofHolder<limen::graph::TextureAnimations>( root ), read );
	}
	// its materials whose colour swings, played with the scene's
	{
		limen::graph::MaterialAnimations read;
		limen::description::load( limen::graph::layersOf( root ), limen::graph::MaterialAnimations::properties(), &read );
		if ( !read.list.empty() ) limen::graph::addAnimations( limen::graph::ofHolder<limen::graph::MaterialAnimations>( root ), read );
	}
	// its images that show a feed
	{
		limen::graph::ImageFeeds read;
		limen::description::load( limen::graph::layersOf( root ), limen::graph::ImageFeeds::properties(), &read );
		auto& feeds = limen::graph::ofHolder<limen::graph::ImageFeeds>( root );
		for ( const auto& [ image, feed ] : read.shows ) feeds.shows[image] = feed;
	}
	// its reflection probes, by their cube maps' places
	{
		limen::graph::reflection::Probes read;
		limen::description::load( limen::graph::layersOf( root ), limen::graph::reflection::Probes::properties(), &read );
		const auto& textures = limen::graph::ofHolder<limen::graph::Resources>( root ).textures;
		auto& probes = limen::graph::ofHolder<pod::ReflectionProbes>( root );
		for ( const auto& probe : read.probes ) {
			const auto found = textures.map.find( probe.texture );
			const auto place = textures.indices.find( probe.texture );
			if ( found == textures.map.end() || found->second.index < 0 || place == textures.indices.end() ) continue;
			limen::graph::reflection::add( probes, probe.position, (int32_t) place->second, limen::graph::tokenOf( root ) );
		}
	}

	// an export's waves are relative to its model
	{
		const limen::stl::string directory = limen::io::directory( model.uri );
		limen::sound::GraphSounds sounds;
		limen::description::load( limen::graph::layersOf( root ), limen::sound::GraphSounds::properties(), &sounds );
		auto& surfaces = limen::graph::ofHolder<limen::sound::Surfaces>( root );
		for ( const auto& [ surface, events ] : sounds.surfaces ) for ( const auto& [ event, sound ] : events ) {
			auto& at = surfaces.sounds[surface];
			surfaces.soundsOf[surface + "/" + event].insert( limen::graph::tokenOf( root ) ); // held by each graph that declares it
			if ( at.count( event ) ) continue; // first graph's: a game's surfaces are the same in all of them
			auto& put = at[event] = sound;
			for ( auto& wave : put.waves ) if ( wave.find( "://" ) == limen::stl::string::npos ) wave = directory + wave;
		}
	}

	if ( limen::graph::skinned( root ) || !model.skins.empty() || !model.animations.empty() ) limen::animator::build( root ); // a rig without a skin too, for VRM spring bones

#if !LIMEN_ENV_DREAMCAST
	// static world as a signed distance, meshes loaded so far, later ones come in as they load
	limen::gi::meshChanged( root );
#endif
}

void limen::graph::instantiate( limen::graph::ImportContext& import, limen::Object& root ) {
	// its model, streaming and tables as imported; placement happens as it enters
	auto& instance = root.getComponent<limen::graph::Instance>();
	instance = {};
	instance.uri = import.uri;
	root.getComponent<limen::graph::Importer>() = import.importer;
	for ( const auto& settings : limen::graph::registeredImporterSettings() ) settings.keep( import, root ); // (the importers' own)
	root.getComponent<limen::graph::Streaming>() = import.streams;

	if ( !import.model->built ) ::buildModel( import );
	instance.model = import.model;
	instance.hold.token = import.token; // owns what the import put under it: probes
	::makeInstance( root );
}
void limen::graph::stage( limen::graph::Staged& staged, const limen::stl::string& filename ) {
	auto& import = staged.import;
	limen::graph::load( import, filename );
	// the load's layers on the root's origin: its tables are read from them until it enters
	auto* root = new limen::Object;
	root->getComponent<limen::ObjectBehavior::State>().system.root = import.root;
	auto& origin = root->getComponent<limen::description::Origin>();
	for ( const auto& layer : import.layers ) if ( layer ) { origin.over.emplace_back( layer.get() ); origin.own.emplace_back( layer ); }
	staged.root = root;
	limen::graph::instantiate( import, *root );
#if !LIMEN_ENV_DREAMCAST
	if ( import.importer.print.tree ) LIMEN_MSG_INFO("{}", limen::graph::print( import ));
#endif
}
namespace {
	using Description = limen::description::Description;
	// a flag over a node's deltas, farthest first: the nearest that sets it decides; 1 on, 0 off, -1 unset
	int nearest( const limen::stl::vector<std::shared_ptr<const Description>>& deltas, uint8_t setFlag, uint8_t is ) {
		for ( auto it = deltas.rbegin(); it != deltas.rend(); ++it ) if ( (*it)->flags & setFlag ) return ( (*it)->flags & is ) ? 1 : 0;
		return -1;
	}
}
void limen::graph::makeSubtree( limen::Object& root, int32_t index, limen::Object& parent ) {
	if ( !limen::graph::modelOf( root ).nodes[index].description ) ::describeRooted( root ); // a model turned into entities without being processed, as in tests
	const auto& node = limen::graph::modelOf( root ).nodes[index];
	const auto& name = limen::graph::nameOf( limen::graph::modelOf( root ), index );

	// skipped: pesky light_Orientation nodes, nodes a delta ignores, nodes the game removed
	if ( limen::string::split( name, "_" ).back() == "Orientation" ) return;
	if ( ::nearest( limen::graph::deltasOf( root, index ), Description::IGNORE_SET, Description::IGNORE ) == 1 ) return;
	if ( limen::graph::gone( root, index ) ) return;
	if ( limen::animator::bare( root, index ) ) return; // a bone nothing is on: posed by the Animator, an entity when asked, limen::animator::attach

	limen::Object& entity = *new limen::Object;
	parent.addChild( entity );
	limen::graph::setEntity( root, index, &entity );

	limen::graph::make( root, index, entity );

	for ( auto childIndex : node.children ) limen::graph::makeSubtree( root, childIndex, entity );
}
bool limen::graph::make( limen::Object& root, int32_t index, limen::Object& entity ) {
	if ( index < 0 || index >= (int32_t) limen::graph::modelOf( root ).nodes.size() ) return false;
	if ( !limen::graph::modelOf( root ).nodes[index].description ) ::describeRooted( root );
	const auto& model = limen::graph::modelOf( root );
	const auto& node = model.nodes[index];
	const auto& name = limen::graph::nameOf( model, index );
	auto& metadata = entity.getComponent<limen::ObjectBehavior::State>();
	const auto deltas = limen::graph::deltasOf( root, index );

	// its imported description, then the instance's light layer, then its deltas from file and editor
	// a delta's anchor places it under another node's entity by name, if that entity exists yet
	limen::description::Placement placement;
	placement.root = root.getComponent<limen::ObjectBehavior::State>().system.root;
	placement.start = root.isValid(); // a staged instance's entities start as it enters
	placement.anchor = [&root]( pod::Transform<>& transform, const Description& layer ) {
		const auto& model = limen::graph::modelOf( root );
		auto* node = limen::graph::find( model, layer.anchor );
		auto* under = node ? limen::graph::entityOf( root, (int32_t) ( node - model.nodes.data() ) ) : NULL;
		if ( !under || !under->hasComponent<pod::Transform<>>() ) return;
		transform = limen::transform::reference( transform, under->getComponent<pod::Transform<>>(), ( layer.transformSet & Description::REORIENT ) != 0 );
		transform.position = -transform.position;
	};

	if ( const int still = ::nearest( deltas, Description::STATIC_SET, Description::STATIC ); still >= 0 ) metadata.system.ignoreGraph = still == 1; // a light's is set below

	// an imported light, by its light.power: scaled by the graph's light defaults, a sun by its own; range to where it is too dim unless set
	const limen::stl::vector<const Description*> layers{ node.description };
	float power = 0.0f;
	if ( limen::description::read( layers, "light.power", power ) ) {
		static const limen::graph::LightDefaults none;
		const auto* defaults = std::as_const( root ).getComponentPointer<limen::graph::LightDefaults>();
		const auto& lights = defaults ? *defaults : none;
		metadata.system.ignoreGraph = !limen::renderer::caps().lights || lights.still; // a renderer without lights leaves them alone
		using limen::LightBehavior::SPOT, limen::LightBehavior::DIRECTIONAL;
		const float LIGHT_POWER_CUTOFF = 0.005f;
		limen::LightBehavior::Type type = limen::LightBehavior::POINT;
		float range = 0.0f, outer = 180.0f, inner = 180.0f, exponent = 1.0f, spread = 0.0f;
		float attenuation[3] = {};
		pod::Vector3f color = { 1, 1, 1 };
		bool moves = false; // what its importer says: a light that is in no lightmap lights the lightmapped world itself (Source's light_dynamic)
		limen::description::read( layers, "light.dynamic", moves );
		limen::description::read( layers, "light.type", type );
		limen::description::read( layers, "light.color", color );
		limen::description::read( layers, "light.range", range );
		limen::description::read( layers, "light.attenuation", attenuation );
		limen::description::read( layers, "light.cone.outer", outer );
		limen::description::read( layers, "light.cone.inner", inner );
		limen::description::read( layers, "light.cone.exponent", exponent );
		limen::description::read( layers, "light.spread", spread );
		power *= type == DIRECTIONAL ? lights.sun.scale : lights.scale;
		if ( range <= 0.0f ) {
			if ( power > LIGHT_POWER_CUTOFF ) {
				range = std::sqrt( (power / LIGHT_POWER_CUTOFF) - 1.0f );
			} else {
				range = 0.001f;
			}
		}

		limen::description::Builder light;
		light.set( "light.radius", pod::Vector2f{ range, 0.001f } ); // [far, near]: its shadow map's reversed depth ends at its range
		light.set( "light.power", power );
		// a source light's own falloff: the importer set power at distance 0 and range where it ends
		if ( attenuation[0] + attenuation[1] + attenuation[2] > 0.0f ) light.set( "light.attenuation", attenuation );
		light.set( "light.color", color );
		light.set( "light.shadows", lights.shadows );
		light.set( "light.dynamic", moves );
		// (an area light has no shadow map: a map is a frustum, it lights a half space; its shadows are the grid's masks', the rays')
		if ( type == limen::LightBehavior::AREA ) light.set( "light.shadows", false );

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
		if ( !limen::property::isUnset( lights.bias ) ) light.set( "light.bias.shader", lights.bias );
		for ( const auto& message : light.report().messages ) LIMEN_MSG_WARNING( "{}: its light: {}", name, message );
		placement.over.emplace_back( std::make_shared<const Description>( light.build() ) );
	}
	for ( const auto& delta : deltas ) placement.over.emplace_back( delta );

	// the graph node behavior first: its body is sized from its mesh
	if ( const auto* found = limen::instantiator::behaviorOf( "GraphNodeBehavior" ) ) entity.addBehavior( *found, true );

	static const auto nothing = std::make_shared<const limen::description::Description>();
	return entity.load( node.description ? *node.description : *nothing, std::move( placement ) );
}

limen::renderer::ObjectId graphdetail::addObject( limen::Object& root, const pod::Node& node, limen::Object& entity ) {
	const auto& model = limen::graph::modelOf( root );
	const int32_t index = (int32_t) ( &node - model.nodes.data() );
	const auto& overrides = entity.getComponent<pod::Drawable>().overrides;
	pod::Instance::Object object{ .model = limen::transform::model( entity.getComponent<pod::Transform<>>() ) };
	object.previous = object.model;
	object.color = overrides.color;
	if ( overrides.ambient.size() == 6 ) limen::graph::setAmbient( object, overrides.ambient.data() );
#if !LIMEN_ENV_DREAMCAST
	// a view model: seen from the eye with its own field of view (its fog's start)
	if ( const float view = limen::graph::drawDefaultsOf( root ).view; view > 0.0f && !overrides.sky && limen::graph::nameOf( model, index ) != "skybox" ) {
		object.sky = 2;
		object.fogStart = view * ( 3.14159265358979f / 180.0f );
	} else if ( limen::graph::nameOf( model, index ) == "skybox" || overrides.sky ) {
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
// ambient follows it as it moves: a body with mass, a skinned mesh, one that says so (its drawable's `ambient.follow`: what a train carries), or all
// with the graph's `ambient.follow`
bool graphdetail::follows( const limen::Object& root, const pod::Node& node, limen::Object& entity ) {
	const auto& body = limen::ObjectBehavior::physicsOf( entity );
	const bool massive = body.type != limen::ObjectBehavior::NONE && body.mass > 0.0f;
	const bool said = entity.hasComponent<pod::Drawable>() && entity.getComponent<pod::Drawable>().overrides.follows;
	return body.category == "dynamic" || ( body.category.empty() && massive ) || node.skin >= 0 || said || limen::graph::drawDefaultsOf( root ).ambientFollow;
}
size_t limen::graph::updateFollowing( limen::Object& root ) {
	const auto& model = limen::graph::modelOf( root );
	size_t updated = 0;
	for ( int32_t index = 0; index < (int32_t) model.nodes.size(); ++index ) {
		auto* entity = limen::graph::entityOf( root, index );
		const auto object = limen::graph::objectOf( entity );
		if ( !object ) continue;
		limen::drawable::follow( object, graphdetail::follows( root, model.nodes[index], *entity ) );
		++updated;
	}
	return updated;
}

LIMEN_BEHAVIOR_REGISTER_CPP(limen::GraphNodeBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::GraphNodeBehavior, ticks = false, renders = false, thread = "")
void limen::GraphNodeBehavior::initialize( limen::Object& self ) {
	limen::Object* of = NULL;
	auto* entry = limen::graph::nodeOf( self, &of );
	if ( !entry || !of ) return;
	auto& root = *of;
	const auto& model = limen::graph::modelOf( root );
	const auto& node = *entry;
	const int32_t index = (int32_t) ( entry - model.nodes.data() );
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );

	// draw overrides, and the graph's draw defaults unless it loads its own model, whose `graph.*` they are
	if ( node.mesh >= 0 ) {
		auto& overrides = self.getComponent<pod::Drawable>().overrides;
		overrides = {};
		limen::description::load( self, pod::Drawable::Overrides::properties(), &overrides );
		if ( !limen::drawable::loadsModel( self ) ) limen::description::load( self, pod::Drawable::Overrides::ofDefaults(), &overrides );
	}

	// a joint a delta places absolutely, not by offset or anchor, is held over its animation: a bone the editor moved
	auto& transform = self.getComponent<pod::Transform<>>();
	{
		constexpr uint8_t PLACED = Description::POSITION | Description::ORIENTATION | Description::SCALE;
		bool held = false;
		for ( const auto& delta : limen::graph::deltasOf( root, index ) ) {
			const uint8_t sets = delta->transformSet;
			if ( sets & Description::OFFSET ) continue;
			held = delta->anchor.empty() && ( held || ( sets & PLACED ) );
		}
		if ( held ) if ( auto* joint = limen::animator::jointOf( limen::animator::of( root ), index ) ) { joint->held = transform; joint->holding = true; }
	}

	if ( 0 <= node.mesh && node.mesh < model.meshes.size() ) {
		std::lock_guard<std::mutex> lock( *resources.mutex );
		graphdetail::addObject( root, node, self );

		pod::Instance::Bounds bounds = {};
		for ( auto& primitive : resources.primitives.map[model.meshes[node.mesh]] ) {
			bounds.min = limen::vector::min( bounds.min, primitive.instance.bounds.min );
			bounds.max = limen::vector::max( bounds.max, primitive.instance.bounds.max );
		}
		bounds.center = (bounds.max + bounds.min) * 0.5f;
		bounds.extent = limen::vector::abs(bounds.max - bounds.min) * 0.5f;

		// its body's shape size defaults to its mesh bounds
		{
			auto& physics = self.getComponent<limen::ObjectBehavior::State>().physics; // as physicsOf read it; a mesh body pins its mesh, see limen::graph::canEvictMesh
			if ( physics.type != limen::ObjectBehavior::NONE && !limen::ObjectBehavior::ofItsMesh( physics ) ) {
				if ( !limen::vector::isValid( physics.center ) ) physics.center = bounds.center;
				if ( !limen::vector::isValid( physics.extent ) ) physics.extent = bounds.extent;
				if ( !limen::vector::isValid( physics.min ) ) physics.min = bounds.min;
				if ( !limen::vector::isValid( physics.max ) ) physics.max = bounds.max;
			}
		}
	}
}
void limen::GraphNodeBehavior::tick( limen::Object& self ) {}
void limen::GraphNodeBehavior::render( limen::Object& self ) {}
void limen::GraphNodeBehavior::destroy( limen::Object& self ) {}
