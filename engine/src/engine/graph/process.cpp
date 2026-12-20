#include <uf/engine/property/property.h>
#include <uf/engine/description/description.h>
#include <uf/engine/scene/settings.h>
#include <uf/engine/io/io.h>
#include <uf/engine/graph/graph.h>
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

using namespace graphdetail;

namespace {
	// a member of an object, none when it is not there (a lookup that does not make what it looks for)
	const ext::json::Value& member( const ext::json::Value& json, const char* key ) { static const ext::json::Value none; return ext::json::isObject( json ) && json.contains( key ) ? json[key] : none; }
	// what an importer says of a node that is its graph's, not its entity's: the region it is (its box or place, its portals) or the one it is in, that
	// its transform is not under its parent's; taken out of what it says
	void graphsOwn( pod::Graph& graph, int32_t index, ext::json::Value& said, uf::stl::vector<pod::Graph::Made::Region>& regions, uf::stl::vector<std::pair<int32_t, int64_t>>& in ) {
		if ( const auto& region = ::member( said, "region" ); ext::json::isObject( region ) && region.contains( "id" ) && region["id"].is<int64_t>() ) {
			auto& made = regions.emplace_back();
			made.id = region["id"].as<int64_t>();
			made.node = index;
			const auto& box = ::member( region, "bounds" );
			if ( ext::json::isArray( box ) && box.size() == 2 && ext::json::isArray( box[0] ) && ext::json::isArray( box[1] ) ) {
				made.bounded = true;
				made.min = uf::vector::decode( box[0], pod::Vector3f{} );
				made.max = uf::vector::decode( box[1], pod::Vector3f{} );
			} else if ( ext::json::isArray( ::member( region, "anchor" ) ) ) {
				made.anchored = true;
				made.anchor = uf::vector::decode( region["anchor"], pod::Vector3f{} );
			}
			ext::json::forEach( ::member( region, "portals" ), [&]( const ext::json::Value& said ) {
				if ( !ext::json::isObject( said ) || !::member( said, "to" ).is<int64_t>() ) return;
				auto& portal = made.portals.emplace_back();
				portal.to = said["to"].as<int64_t>();
				if ( ext::json::isArray( ::member( said, "at" ) ) ) { portal.placed = true; portal.at = uf::vector::decode( said["at"], pod::Vector3f{} ); }
				portal.radius = ::member( said, "radius" ).as<float>( -1.0f );
			});
		}
		if ( ::member( said, "region_in" ).is<int64_t>() ) in.emplace_back( index, said["region_in"].as<int64_t>() );
		if ( !::member( ::member( said, "debug" ), "parent node transforms" ).as<bool>( true ) ) graph.nodes[index].absolute = true;
		for ( const char* key : { "region", "region_in", "debug.parent node transforms", "system" } ) uf::property::erase( said, key );
	}
}

const uf::property::Table& pod::Drawable::Overrides::properties() {
	using Self = pod::Drawable::Overrides;
	using Cull = uf::renderer::Cull;
	using Settings = pod::Graph::Settings;
	static const auto table = uf::property::table<Self>( "drawn", {
		UF_PROPERTY( sky, "sky", "3D sky room (behind the world)" ),
		UF_PROPERTY( still, "gi.static", "part of the static GI world" ),
		UF_PROPERTY( face, "graph.renderer.front face", "front face winding; none = its graph's" ).named( { { "auto", Settings::AUTO }, { "cw", Settings::CW }, { "ccw", Settings::CCW } } ),
		UF_PROPERTY( cull, "graph.renderer.cull mode", "culled faces; none = its graph's" ).named( { { "back", (int64_t) Cull::BACK }, { "front", (int64_t) Cull::FRONT }, { "none", (int64_t) Cull::NONE }, { "both", (int64_t) Cull::BOTH } } ),
		UF_PROPERTY( color, "color", "colour its draws are multiplied by" ),
		UF_PROPERTY( ambient, "ambient", "light of its place, +x -x +y -y +z -z; none = where it stands" ),
	#if !UF_ENV_DREAMCAST
		UF_PROPERTY( fragment, "graph.shaders.fragment", "fragment shader; none = its graph's" ),
	#endif
	} );
	return table;
}
namespace {
	static uf::StaticInitialization drawnProperties( []{
		uf::property::Binding binding{ &pod::Drawable::Overrides::properties(), []( uf::Entity& entity ) -> void* { return entity.hasComponent<pod::Drawable>() ? (void*) &entity.getComponent<pod::Drawable>().overrides : nullptr; } };
		binding.recorded = false; // (what it was made with: not what a record keeps)
		uf::property::bind( binding );
	} );
}

ext::json::Value& uf::graph::saidOf( pod::Graph& graph, const pod::Node& node ) {
	if ( !graph.said ) graph.said = std::make_shared<pod::Graph::Said>();
	const size_t index = (size_t) ( &node - graph.nodes.data() ); // (one of its nodes: not one made beside them)
	UF_ASSERT( &node >= graph.nodes.data() && index < graph.nodes.size() );
	auto& nodes = graph.said->nodes;
	if ( nodes.size() < graph.nodes.size() ) nodes.resize( graph.nodes.size() );
	return nodes[index];
}
ext::json::Value& uf::graph::saidOf( pod::Graph& graph ) {
	if ( !graph.said ) graph.said = std::make_shared<pod::Graph::Said>();
	return graph.said->graph;
}

void uf::graph::describe( pod::Graph& graph ) {
	const auto said = std::move( graph.said );
	graph.said = nullptr;
	// what its importer said of it, under what its entity says (`graph`)
	if ( said && ext::json::isObject( said->graph ) && !said->graph.empty() ) {
		ext::json::Value file;
		file["metadata"]["graph"] = said->graph; // (an entity's keys, as its file says them)
		graph.imported = std::make_shared<const uf::description::Description>( uf::description::fromJson( file, "", graph.settings.root ) );
	}
	// its IDs, each once: the first node to say one is it (what says it again has none: its deltas, its records and its mail are not its)
	uf::stl::unordered_map<uint64_t, int32_t> ids;
	const auto keyOf = []( const uf::description::Id& id ) { return ( (uint64_t) id.kind << 32 ) | id.value; };
	for ( size_t index = 0; index < graph.nodes.size(); ++index ) if ( const auto& d = graph.nodes[index].description; d && d->id.valid() ) ids.emplace( keyOf( d->id ), (int32_t) index );
	size_t again = 0;
	uf::stl::string example;
	uf::stl::vector<pod::Graph::Made::Region> regions;
	uf::stl::vector<std::pair<int32_t, int64_t>> in;
	for ( size_t index = 0; index < graph.nodes.size(); ++index ) {
		auto& node = graph.nodes[index];
		if ( node.description ) continue;
		ext::json::Value own;
		if ( said && index < said->nodes.size() ) own = std::move( said->nodes[index] );
		::graphsOwn( graph, (int32_t) index, own, regions, in );
		if ( node.name != "worldspawn" && graph.settings.debug.simple ) for ( const char* key : { "behaviors", "imports", "assets" } ) uf::property::erase( own, key );
		// what it is made with, as an entity's file says it: the classes it is (their properties are in its metadata), files it is made of, its assets (a model,
		// a script), and the description of a graph of its own
		ext::json::Value file;
		if ( !ext::json::isNull( ::member( own, "id" ) ) ) file["id"] = own["id"]; // (its importer's: else its I/O's, `io.id`)
		uf::property::erase( own, "id" );
		for ( const char* key : { "behaviors", "imports", "assets" } ) {
			if ( ext::json::isArray( ::member( own, key ) ) ) ext::json::forEach( own[key], [&]( const ext::json::Value& name ){ if ( name.is<uf::stl::string>() || ( key == uf::stl::string( "assets" ) && ext::json::isObject( name ) ) ) file[key].emplace_back( name ); } );
			uf::property::erase( own, key );
		}
		node.ownsGraph = ext::json::isArray( ::member( file, "assets" ) ) && ext::json::isObject( ::member( own, "graph" ) );
		// a light (its importer's) is the light entity's file under what else it is
		const auto nameID = FMT_FORMAT( "{}_{}", node.name, index );
		if ( graph.lights.count( nameID ) > 0 || graph.lights.count( node.name ) > 0 ) file["imports"].emplace_back( "/light.json" );
		if ( ext::json::isObject( own ) && !own.empty() ) file["metadata"] = own;
		auto description = uf::description::fromJson( file, "", graph.settings.root ); // (what nothing claims: its scene's report)
		if ( !description.id.valid() ) description.id = { uf::description::Id::NODE, (uint32_t) index };
		if ( !ids.emplace( keyOf( description.id ), (int32_t) index ).second ) {
			if ( !again++ ) example = FMT_FORMAT( "{} ({}, as {} said first)", description.id.text(), node.name, graph.nodes[ids[keyOf( description.id )]].name );
			description.id = {};
		}
		node.description = std::make_shared<const uf::description::Description>( std::move( description ) );
	}
	if ( again ) UF_MSG_WARNING( "{}: {} of its nodes say an ID another said first, and have none (the first: {})", graph.name, again, example );
	// (the regions its nodes are, before those it lists; a node said to be in one is its)
	graph.made.regions.insert( graph.made.regions.begin(), regions.begin(), regions.end() );
	for ( const auto& [ index, id ] : in ) for ( auto& region : graph.made.regions ) if ( region.id == id ) { region.members.emplace_back( index ); break; }
}

size_t uf::graph::redraw( pod::Graph& graph ) {
	uf::stl::vector<uf::Object*> drawers;
	auto& scene = uf::scene::getCurrentScene();
	const auto drawsIt = [&]( uf::Entity* e ) {
		if ( !e->hasComponent<pod::Drawable>() ) return;
		const auto& drawable = e->getComponent<pod::Drawable>();
		if ( drawable.graph == &graph && drawable.source && drawable.draws && drawable.id ) drawers.emplace_back( &e->as<uf::Object>() );
	};
	drawsIt( &scene );
	scene.process( drawsIt );
	for ( auto* entity : drawers ) {
		auto& drawable = entity->getComponent<pod::Drawable>();
		const uf::stl::string key = drawable.key; // (a copy: it is written over as it is made)
		uf::graph::initializeGraphics( graph, *entity, *drawable.source, *drawable.draws, key );
	}
	return drawers.size();
}

void uf::graph::initializeGraphics( pod::Graph& graph, uf::Object& entity, uf::Mesh& mesh, uf::stl::vector<pod::Primitive>& primitives, const uf::stl::string& key ) {
	auto& storage = uf::graph::getStorage( graph );
	const auto& settings = graph.settings;
	auto& entityName = entity.getName();
	const auto& overrides = entity.getComponent<pod::Drawable>().overrides;

	// faces, culling, 3D sky room, blended (forward pass), static GI
	uf::renderer::DrawState state;
	state.clockwise = settings.renderer.invert;
	state.cull = settings.renderer.cull;
	state.sky = entityName == "skybox" || overrides.sky;
	state.giStatic = entityName == "worldspawn" || overrides.still;

	// the graph's, or its node's over it (a water node's)
	const uint8_t face = overrides.face != 0xFF ? overrides.face : settings.renderer.frontFace;
	if ( face == pod::Graph::Settings::CW ) state.clockwise = true;
	else if ( face == pod::Graph::Settings::CCW ) state.clockwise = false;
	if ( overrides.cull != 0xFF ) state.cull = (uf::renderer::Cull) overrides.cull;
	// query materials if culling needs to be disabled
	if ( entityName != "worldspawn" ) {
		for ( auto& primitive : primitives ) {
			// a draw's material is its place in the storage's, made from the graph's own index by `process`, see uf::graph::imageOf
			auto materialID = primitive.instance.materialID;
			if ( 0 <= materialID && materialID < (int32_t) storage.materials.keys.size() ) {
				auto& materialName = storage.materials.keys[materialID];
				auto& material = storage.materials[materialName];
				if ( material.modeCull == pod::Material::CullMode::NONE ) state.cull = uf::renderer::Cull::NONE;
				// forward tests the world's depth, sky is seen through the sky camera
				if ( ( material.modeAlpha == pod::Material::AlphaMode::BLEND || material.modeAlpha == pod::Material::AlphaMode::ADDITIVE ) && !state.sky ) state.forward = true;
			}
		}
	}
	state.skinned = settings.renderer.skinned;
	state.instanced = !settings.renderer.separate;
	state.baking = settings.baking.active;

	// its shaders, as the graph and the entity name them (the backend's own passes, its shadow maps', culling, skinning, have theirs here too)
	{
		const uf::stl::string root = uf::io::directory( graph.name );
		uf::stl::string vertex = settings.shaders.vertex;
		if ( state.skinned ) vertex = uf::string::replace( vertex, "vert", "skinned.vert" );
		if ( state.instanced ) vertex = uf::string::replace( vertex, "vert", "instanced.vert" );
		state.vertex = entity.resolveURI( vertex, root );
		if ( settings.shaders.geometry != "" ) state.geometry = entity.resolveURI( settings.shaders.geometry, root );
		const uf::stl::string dir = state.forward ? "/base/graph/" : "/graph/base/";
		const uf::stl::string fragment = settings.shaders.fragment.empty() ? FMT_FORMAT( "{}/{}", dir, "frag.spv" ) : settings.shaders.fragment;
	#if !UF_ENV_DREAMCAST
		state.fragment = entity.resolveURI( overrides.fragment.empty() ? fragment : overrides.fragment, root );
	#else
		state.fragment = entity.resolveURI( fragment, root );
	#endif
		state.depth = entity.resolveURI( settings.shaders.depth, root );
		// (none named: the backend's own)
		if ( !settings.shaders.culling.empty() ) state.culling = entity.resolveURI( settings.shaders.culling, root );
		state.skinning = entity.resolveURI( settings.shaders.skinning, root );
	}

	auto& meshId = graphdetail::layoutOf( storage ).meshIds[key];
	if ( !meshId ) meshId = uf::renderer::registerMesh( mesh );
	auto& drawable = entity.getComponent<pod::Drawable>();
	const bool remade = drawable.id != 0;
	uf::renderer::removeDrawable( drawable.id ); // (one made before, for a mesh given up)
	drawable.mesh = meshId;
	drawable.id = uf::renderer::addDrawable( storage.scene, meshId, state, &primitives );
	drawable.graph = &graph; drawable.source = &mesh; drawable.draws = &primitives; drawable.key = key; drawable.lost = false;
	// one made again: its draws' rows are laid out again, with where its buffers are now (the ones of before are freed a few frames on)
	if ( remade ) uf::graph::touch( storage, key );
	else storage.stale = true;
}

void uf::graph::process( pod::Graph& graph ) {
	UF_DEBUG_TIMER_MULTITRACE_START("Processing {}", graph.name);

	// root entity should already be bound, but just in case
	if ( !graph.root.entity ) {
		graph.root.entity = new uf::Object;
	//	UF_MSG_DEBUG("binding root: {}", (void*) graph.root.entity);
	}
	
	// copy lighting settings from graph
	auto& scene = uf::scene::getCurrentScene();
	const auto& made = graph.made;
	auto& storage = uf::graph::getStorage( graph );
	graph.home = &storage;
	graph.homeAlive = storage.mutex;
	graph.released = false;

	std::lock_guard<std::mutex> lock(*storage.mutex);
	uf::graph::initialize( storage );
	uf::graph::describe( graph ); // (one made in code: what it was said to be)

	bool sceneLightmaps = true;
	uf::property::get( scene, "light.lightmaps", sceneLightmaps );

	// stores temporary metadata for textures (that can be deduced at runtime)
	uf::stl::unordered_map<uf::stl::string, TextureDescriptor> textureDescriptors;

	// process lightmap
	UF_DEBUG_TIMER_MULTITRACE("Parsing lightmaps");
	// whether it is baked, and its lightmaps drawn: as said, unless what it has says otherwise (what is so, not written back: its settings' baking.active, lights.lightmapped)
	auto& settings = graph.settings;
	settings.baking.active = settings.baking.enabled;
	settings.lights.lightmapped = false;
	settings.baking.layers = 0; // (as many as its draws say)
	// its importer's own lightmaps (a map's, by cell)
	if ( !made.lightmaps.empty() ) {
		settings.baking.active = false;
		settings.lights.lightmapped = sceneLightmaps;
		if ( sceneLightmaps ) {
			for ( const auto& [ key, texture ] : made.lightmaps ) {
				textureDescriptors[key].srgb = false;
			#if !UF_ENV_DREAMCAST
				textureDescriptors[key].rgbe = true; // (a backend that does not decode it as it draws converts its copy; the Dreamcast's were made its own when exported)
			#endif
			}
		} else {
			for ( auto& name : graph.primitives ) {
				auto& primitives = storage.primitives[name];
				for ( auto& primitive : primitives ) {
					primitive.instance.auxID = -1;
					primitive.instance.lightmapID = -1;
				}
			}
		}
	} else {
		constexpr const char* UF_GRAPH_DEFAULT_LIGHTMAP = "./lightmap.%i.png";
		uf::stl::unordered_map<size_t, uf::stl::string> filenames;
		uf::stl::unordered_map<size_t, size_t> lightmapIDs;
		uint32_t lightmapCount = 0;

		for ( auto& name : graph.primitives ) {
			auto& primitives = storage.primitives[name];
			for ( auto& primitive : primitives ) {
				filenames[primitive.instance.auxID] = uf::string::replace(UF_GRAPH_DEFAULT_LIGHTMAP, "%i", keyedID(primitive.instance.auxID));

				lightmapCount = std::max( lightmapCount, primitive.instance.auxID + 1 );
			}
		}

		bool& lightmapped = settings.lights.lightmapped;
		lightmapped = sceneLightmaps && settings.lights.lightmap != uf::property::Toggle::OFF;
		if ( settings.lights.lightmap == uf::property::Toggle::OFF || !sceneLightmaps ) settings.baking.active = false;

		if ( lightmapped && settings.lights.lightmap == uf::property::Toggle::AUTO ) {
			uint32_t mtime = uf::io::mtime( graph.name );
			// lightmaps are considered stale if they're older than the graph's source
			bool stale = false;
			for ( auto& pair : filenames ) {
				uf::stl::string filename = uf::io::resolveURI( pair.second, uf::io::directory( graph.name ) );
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


		settings.baking.layers = lightmapCount;
		
		if ( lightmapped ) {
			for ( auto& pair : filenames ) {
				auto f = uf::io::resolveURI( pair.second, uf::io::directory( graph.name ) );
				if ( !uf::io::exists( f ) ) {
					lightmapped = false; // (not baked: none is used)
					break;
				}
			}
		}
		if ( lightmapped ) {
			for ( auto& pair : filenames ) {
				auto i = pair.first;
				auto f = uf::io::locate( pair.second, uf::io::directory( graph.name ) ); // (its name: the image itself, whatever draws)
				const auto file = uf::io::preferred( f ); // (what the renderer reads of it)

				auto textureID = graph.textures.size();
				auto imageID = graph.images.size();

				auto& texture = storage.textures[graph.textures.emplace_back(f)];
				auto& entry = storage.images[graph.images.emplace_back(f)];
				auto& image = entry.data;
			#if !UF_ENV_DREAMCAST // (the Dreamcast's renderers all draw them)
				if ( file != f && uf::io::extension( file ) == "dtex" ) entry.full = { f, 0, 0 }; // (the image itself, for what does not draw the Dreamcast's)
			#endif
				if ( !graph.settings.stream.textures ) {
					image.open( file, false );
				} else {
					// (streamed in as its graph's images are, from that file: not in its images, it had none and stayed dark)
					graph.streams.images[f] = { file, 0, 0 };
					image.setFilename( file );
				}

				texture.index = imageID;

				lightmapIDs[i] = textureID;

				settings.baking.active = false;

				textureDescriptors[f].srgb = false;
			#if !UF_ENV_DREAMCAST
				textureDescriptors[f].rgbe = true; // (as the baker writes them)
			#endif
			}
		}
				
		for ( auto& name : graph.primitives ) {
			auto& primitives = storage.primitives[name];
			for ( auto& primitive : primitives ) {
				if ( lightmapIDs.count( primitive.instance.auxID ) == 0 ) continue;
				primitive.instance.lightmapID = lightmapIDs[primitive.instance.auxID];
			}
		}
	}

	// sky of the graph (a Source map's `skyname`) is what the scene shows behind the world
	if ( !made.sky.image.empty() ) storage.sky = made.sky.image;
	if ( made.fog.said ) {
		storage.fog.distance = { made.fog.from, made.fog.to, made.fog.most };
		storage.fog.color = made.fog.color;
	}

	// process cubemaps
	for ( const auto& name : made.cubemaps ) textureDescriptors[name].layers = 6;

	// figure out what texture is what exactly
	UF_DEBUG_TIMER_MULTITRACE("Determining format of textures");
	for ( auto& key : graph.materials ) {
		auto& material = storage.materials[key];

		if ( 0 <= material.indexCubemap && material.indexCubemap < graph.textures.size() ) {
			auto texName = graph.textures[material.indexCubemap];
			textureDescriptors[texName].layers = 6;
			textureDescriptors[texName].srgb = true;
		}

		if ( (0 <= material.indexAlbedo && material.indexAlbedo < graph.textures.size() ) ) {
			auto texName = graph.textures[material.indexAlbedo];
			textureDescriptors[texName].srgb = true;
		}

		if ( (0 <= material.indexNormal && material.indexNormal < graph.textures.size() ) ) {
			auto texName = graph.textures[material.indexNormal];
			textureDescriptors[texName].srgb = false;
		}
	}

	UF_DEBUG_TIMER_MULTITRACE("Processing images...");
	for ( size_t imageID = 0; imageID < graph.images.size(); ++imageID ) {
		const auto& key = graph.images[imageID];
		auto& entry = storage.images[key];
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
		desc.filter = settings.renderer.filter; // (its graph's, unless its delta says its own)
		if ( const auto* delta = uf::graph::imageDeltaOf( graph, (int32_t) imageID ); delta && delta->filter != 0xFF ) desc.filter = (uf::renderer::TextureFilter) delta->filter;

		if ( graph.settings.stream.textures ) continue;
		if ( image.getPixels().empty() || image.size.x == 0 || image.size.y == 0 ) {
			UF_MSG_WARNING("Image has no pixels, using the empty texture: {}", key);
			continue;
		}
		uf::Image scratch;
		entry.texture = uf::renderer::createTexture( graphdetail::drawnImage( image, desc, 0, scratch ), desc );
	#if UF_ENV_DREAMCAST
		if ( storage.lightLayers.atlases.count( key ) == 0 ) image.clear();
	#endif
	}
	
	// process nodes
	UF_DEBUG_TIMER_MULTITRACE("Processing nodes");
	for ( auto index : graph.root.children ) {
		process( graph, index, *graph.root.entity );

		auto& node = graph.nodes[index];
	//	if ( node.entity ) UF_DEBUG_TIMER_MULTITRACE("Processed node: {}", node.name);
	}

	// patch materials/textures
	// what its materials are to walk on and hit and those surfaces' sounds, into the storage (a wave an export holds is by its place in it: beside its graph)
	{
		const auto& said = made.surfaces;
		const uf::stl::string keyed = !settings.key.empty() ? settings.key + ":" : uf::stl::string();
		if ( !said.empty() ) for ( auto& name : graph.materials ) {
			const uf::stl::string own = !keyed.empty() && name.starts_with( keyed ) ? name.substr( keyed.size() ) : name; // (an export's are its names with the key of what loads it)
			auto found = said.find( name );
			if ( found == said.end() ) found = said.find( own );
			if ( found != said.end() ) storage.surfaces[name] = found->second;
		}
		const uf::stl::string directory = uf::io::directory( graph.name );
		for ( const auto& [ surface, events ] : made.sounds ) for ( const auto& [ event, sound ] : events ) {
			auto& at = storage.sounds[surface];
			if ( at.count( event ) ) continue; // (the first graph's: a game's surfaces are the same in all of them)
			auto& put = at[event] = sound;
			for ( auto& wave : put.waves ) if ( wave.find( "://" ) == uf::stl::string::npos ) wave = directory + wave;
		}
	}

	UF_DEBUG_TIMER_MULTITRACE("Patching textures/materials");
	for ( size_t materialID = 0; materialID < graph.materials.size(); ++materialID ) {
		const auto& name = graph.materials[materialID];
		auto& material = storage.materials[name];

		// what its description says of it over what its importer made (`materials.<id>`)
		if ( const auto* delta = uf::graph::materialDeltaOf( graph, (int32_t) materialID ) ) uf::graph::applyMaterial( material, *delta, storage );
	}

	// remap textures->images IDs
	UF_DEBUG_TIMER_MULTITRACE("Remapping texture -> image IDs");

	// separate texture2Ds and textureCubes from images
	uf::stl::vector<int32_t> gpuIndex2D(storage.images.keys.size(), -1);
	uf::stl::vector<int32_t> gpuIndexCube(storage.images.keys.size(), -1);

	int32_t count2D = 0;
	int32_t countCube = 0;
	for ( size_t i = 0; i < storage.images.keys.size(); ++i ) {
		auto& key = storage.images.keys[i];
		const auto kind = storage.images.map[key].kind;

		if ( kind == uf::renderer::TextureKind::CUBE ) {
			gpuIndexCube[i] = countCube++;
		} else if ( kind == uf::renderer::TextureKind::FLAT ) {
			gpuIndex2D[i] = count2D++;
		} else {
			UF_MSG_DEBUG_IN(Graph, "Invalid kind {} for: {}", (int) kind, key );
		}
	}

	for ( auto& name : graph.textures ) {
		auto& texture = storage.textures[name];
		auto& keys = storage.images.keys;
		auto& indices = storage.images.indices;

		if ( !(0 <= texture.index && texture.index < graph.images.size()) ) continue;

		auto& needle = graph.images[texture.index];
		int32_t storageImageIndex = indices[needle];

		if ( storage.images.map[keys[storageImageIndex]].kind == uf::renderer::TextureKind::CUBE ) {
			texture.index = gpuIndexCube[storageImageIndex];
		} else {
			texture.index = gpuIndex2D[storageImageIndex];
		}
	}

	// a texture that was neither 2D nor cube has index -1, anything pointing at it must read as no texture
	// shaders guard on id >= 0, else the bindless sampler array is indexed with -1 and the GPU faults
	auto remapTextureID = [&]( int32_t& ID ) {
		auto& needle = graph.textures[ID];
		ID = storage.textures[needle].index < 0 ? -1 : storage.textures.indices[needle];
	};

	// remap materials->texture IDs
	UF_DEBUG_TIMER_MULTITRACE("Remapping material -> texture IDs");
	for ( auto& name : graph.materials ) {
		auto& material = storage.materials[name];
		// test bench: engine.scenes.gi.debug.glossy
		for ( const auto& rule : uf::scene::settings.gi.debug.glossy ) {
			if ( rule.match.empty() || name.find( rule.match ) == uf::stl::string::npos ) continue;
			if ( !uf::property::isUnset( rule.roughness ) ) material.factorRoughness = rule.roughness;
			if ( !uf::property::isUnset( rule.metallic ) ) material.factorMetallic = rule.metallic;
		}
		auto& keys = storage.textures.keys;
		auto& indices = storage.textures.indices;
		uf::stl::vector<int32_t*> IDs = { &material.indexCubemap };
		for ( const auto& field : uf::graph::materialTextures() ) IDs.emplace_back( &( material.*field.index ) );
		for ( auto* pointer : IDs ) {
			auto& ID = *pointer;
			if ( !(0 <= ID && ID < graph.textures.size()) ) continue;
			remapTextureID( ID );
		}
	}

	// remap instance variables
	UF_DEBUG_TIMER_MULTITRACE("Remapping instance -> material IDs");
	for ( auto& name : graph.primitives ) {
		for ( auto& primitive : storage.primitives[name] ) {
			auto& instance = primitive.instance;
			
			if ( 0 <= instance.materialID && instance.materialID < graph.materials.size() ) {
				auto& keys = storage.materials.keys;
				auto& indices = storage.materials.indices;
				
				if ( !(0 <= instance.materialID && instance.materialID < graph.materials.size()) ) continue;

				auto& needle = graph.materials[instance.materialID];
				instance.materialID = indices[needle];
			}
			if ( 0 <= instance.lightmapID && instance.lightmapID < graph.textures.size() ) {
				auto& keys = storage.textures.keys;
				auto& indices = storage.textures.indices;

				if ( !(0 <= instance.lightmapID && instance.lightmapID < graph.textures.size()) ) continue;

				remapTextureID( instance.lightmapID );
			}
			if ( 0 <= instance.cubemapID && instance.cubemapID < graph.textures.size() ) {
				auto& keys = storage.textures.keys;
				auto& indices = storage.textures.indices;

				if ( !(0 <= instance.cubemapID && instance.cubemapID < graph.textures.size()) ) continue;

				remapTextureID( instance.cubemapID );
			}
		}

		for ( auto& instance : storage.instances.map[name] ) {
			if ( 0 <= instance.materialID && instance.materialID < graph.materials.size() ) {
				auto& keys = storage.materials.keys;
				auto& indices = storage.materials.indices;
				auto& needle = graph.materials[instance.materialID];
				instance.materialID = indices[needle];
			}
			if ( 0 <= instance.lightmapID && instance.lightmapID < graph.textures.size() ) {
				auto& keys = storage.textures.keys;
				auto& indices = storage.textures.indices;
				remapTextureID( instance.lightmapID );
			}
			if ( 0 <= instance.cubemapID && instance.cubemapID < graph.textures.size() ) {
				auto& keys = storage.textures.keys;
				auto& indices = storage.textures.indices;
				remapTextureID( instance.cubemapID );
			}
		}
	}

#if !UF_ENV_DREAMCAST
	// static world as a signed distance, meshes loaded so far, later ones come in as they load
	UF_DEBUG_TIMER_MULTITRACE("Making the static distance bricks");
	uf::gi::meshChanged( graph );
#endif

	UF_DEBUG_TIMER_MULTITRACE("Updating master graph");
	uf::graph::reload( graph );
	uf::graph::reload();
	
	UF_DEBUG_TIMER_MULTITRACE_END("Processed graph.");
}
void uf::graph::process( pod::Graph& graph, int32_t index, uf::Object& parent ) {

	auto& scene = uf::scene::getCurrentScene();
	auto& storage = uf::graph::getStorage( graph );

	auto& node = graph.nodes[index];
	node.index = index;
	if ( !node.description ) uf::graph::describe( graph ); // (a graph made into entities without being processed: a test's)

	// 
	bool ignore = false;
	// ignore pesky light_Orientation nodes
	if ( uf::string::split( node.name, "_" ).back() == "Orientation" ) ignore = true;

	// what what it is said to be says over what its importer made (`graph.nodes.<id>`), farthest first: the nearest that says it is left out decides
	using Description = uf::description::Description;
	const auto deltas = uf::graph::deltasOf( graph, index );
	const auto nearest = [&]( uint8_t said, uint8_t is ) -> int { for ( auto it = deltas.rbegin(); it != deltas.rend(); ++it ) if ( (*it)->flags & said ) return ( (*it)->flags & is ) ? 1 : 0; return -1; };
	if ( nearest( Description::IGNORE_SET, Description::IGNORE ) == 1 ) ignore = true;
	if ( node.gone ) ignore = true; // (the game took it out)

	if ( ignore ) return;
		
	// create child
	uf::Object* pointer = new uf::Object;
	parent.addChild(*pointer);

	uf::Object& entity = *pointer;
	node.entity = &entity;
	
	auto nameID = FMT_FORMAT( "{}_{}", node.name, index );
	bool setName = entity.getName() == "Entity";
	auto& metadata = entity.getComponent<uf::ObjectBehavior::Metadata>();

	// worldspawn
	if ( node.name == "worldspawn" ) graph.settings.stream.world = node.index;

	// what its description says it is (its importer's), under the light its graph makes of it and its deltas (what its file and the editor say of it)
	uf::description::Placement placement;
	placement.transform = false; // (its node's, below)
	placement.root = graph.settings.root;

	if ( const int still = nearest( Description::STATIC_SET, Description::STATIC ); still >= 0 ) metadata.system.ignoreGraph = still == 1; // (a light's is its graph's, below)

	// as a light (its importer's): as bright as its graph says its importer's lights are (a sun: its own scale), out to where it is too dim to see (unless it
	// says), its own falloff; a spot's cone, a sun's shadows (its cascades, as wide as it says it looks) and light everywhere
	const auto lightName = graph.lights.count( nameID ) > 0 ? nameID : node.name;
	const bool lit = graph.lights.count( lightName ) > 0;
	if ( lit ) {
		auto& l = graph.lights[lightName];
		
		const auto& lights = graph.settings.lights;
		metadata.system.ignoreGraph = !uf::renderer::caps().lights || graph.settings.debug.still; // (a renderer that lights with none leaves its lights alone)
		constexpr int32_t SPOT = 2, DIRECTIONAL = 4; // (pod::Light's type, the light's own)
		constexpr float DEGREES = 180.0f / 3.14159265358979f;
		const float LIGHT_POWER_CUTOFF = 0.005f;
		float power = l.intensity * ( l.type == DIRECTIONAL ? lights.sun.scale : lights.scale );
		float range = l.range;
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
		if ( l.attenuation[0] + l.attenuation[1] + l.attenuation[2] > 0.0f ) light.set( "light.attenuation", l.attenuation );
		light.set( "light.color", pod::Vector3f{ l.color.x, l.color.y, l.color.z } );
		light.set( "light.shadows", lights.shadows );
		light.set( "light.dynamic", false );

		if ( l.type == SPOT && l.cosOuter > -1.0f ) {
			const auto degrees = []( float cosine ) { return std::round( std::acos( std::clamp( cosine, -1.0f, 1.0f ) ) * DEGREES * 1000.0f ) / 1000.0f; };
			const float outer = degrees( l.cosOuter );
			light.set( "light.type", SPOT );
			light.set( "light.cone.outer", outer );
			light.set( "light.cone.inner", std::min( degrees( l.cosInner ), outer ) );
			light.set( "light.cone.exponent", l.exponent );
			// a shadow map is a frustum, not a hemisphere
			light.set( "light.fov", std::clamp( outer * 2.0f, 10.0f, 170.0f ) );
		}
		else if ( l.type == DIRECTIONAL ) {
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
			light.set( "light.spread", l.spread );
		}
		if ( !uf::property::isUnset( lights.bias ) ) light.set( "light.bias.shader", lights.bias );
		for ( const auto& message : light.report().messages ) UF_MSG_WARNING( "{}: its light: {}", node.name, message );
		placement.over.emplace_back( std::make_shared<const Description>( light.build() ) );
	}
	for ( const auto& delta : deltas ) placement.over.emplace_back( delta );

	static const auto nothing = std::make_shared<const uf::description::Description>();
	uf::description::make( entity, node.description ? node.description : nothing, std::move( placement ) );

	// its draw overrides (one that loads a graph of its own: that graph's `graph.*`)
	if ( node.mesh >= 0 ) {
		auto& overrides = entity.getComponent<pod::Drawable>().overrides;
		overrides = {};
		uf::description::load( entity, pod::Drawable::Overrides::properties(), &overrides );
		if ( node.ownsGraph ) {
			overrides.face = overrides.cull = 0xFF;
		#if !UF_ENV_DREAMCAST
			overrides.fragment.clear();
		#endif
		}
	}

	// set name
	if ( setName ) {
		entity.setName( node.name );
	}

	// its place: its node's, under its parent's (unless its node is the world's), then what its deltas say of it, farthest first: put by (an offset to its
	// own), where it is (held there over its animation: a bone the editor moved, as one moved while running is, see the joints' entities in
	// animation.cpp), or under another node (by its name)
	auto& transform = entity.getComponent<pod::Transform<>>();
	{
		transform = node.transform;
		if ( !node.absolute ) transform.reference = &parent.getComponent<pod::Transform<>>();
		constexpr uint8_t PLACED = Description::POSITION | Description::ORIENTATION | Description::SCALE;
		bool held = false;
		for ( const auto& delta : deltas ) {
			const uint8_t sets = delta->transformSet;
			const auto& at = delta->transform;
			if ( sets & Description::OFFSET ) {
				if ( sets & Description::POSITION ) transform.position += at.position;
				if ( sets & Description::ORIENTATION ) transform.orientation = uf::quaternion::multiply( at.orientation, transform.orientation );
				continue;
			}
			if ( sets & Description::POSITION ) transform.position = at.position;
			if ( sets & Description::ORIENTATION ) transform.orientation = at.orientation;
			if ( sets & Description::SCALE ) transform.scale = at.scale;
			if ( delta->anchor.empty() ) { held = held || ( sets & PLACED ); continue; }
			held = false;
			const bool reorient = sets & Description::REORIENT;
			if ( auto* under = uf::graph::find( graph, delta->anchor ) ) {
				// (its entity's transform, where it is made already; else its node's)
				if ( under->entity && under->entity->hasComponent<pod::Transform<>>() ) {
					transform = uf::transform::reference( transform, under->entity->getComponent<pod::Transform<>>(), reorient );
					transform.position = -transform.position;
				} else transform = uf::transform::reference( transform, under->transform, reorient );
			}
		}
		if ( held ) { node.held = transform; node.holding = true; }
	}

	// temporarily disable models for non-worldspawn
	if ( graph.settings.debug.simple && node.name != "worldspawn" ) node.mesh = -1;

	// 
	if ( 0 <= node.mesh && node.mesh < graph.meshes.size() ) {
		auto model = uf::transform::model( transform );
		node.object = allocateObjectID( storage );
		auto objectKeyName = keyedID( node.object );

		storage.entities.place( node.object, objectKeyName ) = &entity;	
		storage.objects.place( node.object, objectKeyName ) = pod::Instance::Object{
			.model = model,
			.previous = model,
			.color = {1, 1, 1, 1},
		};
		// colour multiplier, and an ambient cube where it sets one
		{
			const auto& overrides = entity.getComponent<pod::Drawable>().overrides;
			auto& object = storage.objects[objectKeyName];
			object.color = overrides.color;
			if ( overrides.ambient.size() == 6 ) uf::graph::setAmbient( object, overrides.ambient.data() );
		}
	#if !UF_ENV_DREAMCAST
		if ( node.name == "skybox" || entity.getComponent<pod::Drawable>().overrides.sky ) {
			auto& object = storage.objects[objectKeyName];
			object.sky = 1;
			const auto& sky = graph.made.sky;
			if ( sky.fogged ) {
				auto channel = [&]( size_t i ) { return (uint32_t) std::clamp( sky.color[i], 0.0f, 255.0f ); };
				object.fogColor = channel( 0 ) | ( channel( 1 ) << 8 ) | ( channel( 2 ) << 16 ) | 0x1000000u;
				object.fogStart = sky.start;
				object.fogEnd = sky.end;
			}
		}
	#endif
		// moving things get the light of where they are (a body with mass, as it is made: its own with its delta's over it; a skinned one), and what its
		// graph's `ambient.follow` says
		const auto& body = uf::ObjectBehavior::physicsOf( entity );
		const bool massive = body.type != uf::ObjectBehavior::NONE && body.mass > 0.0f;
		if ( body.category == "dynamic" || ( body.category.empty() && massive ) || node.skin >= 0 || graph.settings.ambientFollow ) {
			storage.ambientFollowers.insert( objectKeyName );
		}

		if ( node.skin >= 0 && node.skin < graph.skins.size() ) {
			// it has its room in the joints now: the next skinned object's offset starts where the ones before end, so an empty list would put them all at 0
			storage.joints[objectKeyName] = uf::stl::vector<pod::Matrix4f>( storage.skins[graph.skins[node.skin]].joints.size(), uf::matrix::identity() );
		}

		auto& mesh = storage.meshes.map[graph.meshes[node.mesh]];
		auto primitiveName = graph.primitives[node.mesh];
		auto& primitives = storage.primitives.map[primitiveName];

		pod::Instance::Bounds bounds = {};

		auto& grouped = storage.instances[primitiveName];
		for ( auto drawID = 0; drawID < primitives.size(); ++drawID ) {
			pod::Instance newInstance = primitives[drawID].instance;
			newInstance.objectID = node.object;
			if ( node.skin >= 0 && node.skin < graph.skins.size() ) {
				newInstance.jointID = allocateJointID( storage, keyedID(node.object) );
			} else {
				newInstance.jointID = -1;
			}

			bounds.min = uf::vector::min( bounds.min, newInstance.bounds.min );
			bounds.max = uf::vector::max( bounds.max, newInstance.bounds.max );

			grouped.emplace_back(newInstance);
		}

		bounds.center = (bounds.max + bounds.min) * 0.5f;
		bounds.extent = uf::vector::abs(bounds.max - bounds.min) * 0.5f;

		
		// its body (its own, its delta's over it): a shape's size, unless said, its mesh's
		{
			auto& physics = entity.getComponent<uf::ObjectBehavior::Metadata>().physics; // (as physicsOf read it)
			node.meshBody = physics.ofItsMesh(); // (its mesh is kept for it: uf::graph::evictable)
			if ( physics.type != uf::ObjectBehavior::NONE && !physics.ofItsMesh() ) {
				if ( !uf::vector::isValid( physics.center ) ) physics.center = bounds.center;
				if ( !uf::vector::isValid( physics.extent ) ) physics.extent = bounds.extent;
				if ( !uf::vector::isValid( physics.min ) ) physics.min = bounds.min;
				if ( !uf::vector::isValid( physics.max ) ) physics.max = bounds.max;
			}
		}
	}

	for ( auto childIndex : node.children ) {
		uf::graph::process( graph, childIndex, entity );
		graph.nodes[childIndex].parent = index;
	}
}
