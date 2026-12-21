#pragma once

#include <uf/utils/image/atlas.h>
#include <uf/engine/object/object.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/mesh/mesh.h>
#include <uf/utils/renderer/renderer.h>
#include <uf/utils/renderer/scene.h>
#include <uf/engine/drawable/drawable.h>
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/memory/unordered_set.h>
#include <uf/utils/memory/deque.h>
#include <uf/utils/memory/key_map.h>
#include <uf/utils/memory/queue.h>
#include <uf/engine/property/property.h>
#include <uf/engine/description/description.h>
#include <uf/engine/graph/exporter.h>
#include <uf/engine/graph/manifest.h>
#include <uf/engine/region/region.h>
#include <uf/engine/sound/sound.h>

#include <cfloat>
#include <queue>
#include <memory>

#define UF_GRAPH_VARYING_MESH 1
#define UF_GRAPH_INDIRECT_DRAW 1

#include "pod.inl"
#include "mesh.inl"
#include "rig.inl"
#include "lightmap.inl"
#include "ambient.inl"

namespace pod {
	struct World;
}

namespace uf {
	namespace graph {
		// what a graph's source is: its nodes, what its import said of it, the names it put in its storage and where each is in its files
		struct UF_API Model {
			// what it was read from (its export's path once its import wrote one: what its shaders' and its bake's paths resolve against)
			uf::stl::string uri = "";
			// what its import made of its source (its export's: under `graph`, what its graph's modules read of it too): the farthest of what its graph is said to be
			std::shared_ptr<const uf::description::Description> imported;
			pod::Node root;
			uf::stl::vector<pod::Node> nodes;
			uf::stl::unordered_map<uint64_t, int32_t> nodeIds; // node index by description ID key (filled by uf::graph::describe)

			// Render information
			uf::stl::vector<uf::stl::string> primitives;
			uf::stl::vector<uf::stl::string> meshes;
			// what bodies are made of instead of what is drawn (a model's collision model): meshes of the storage that are not drawn, each a drawn mesh's
			// (uf::graph::colliderOf)
			uf::stl::vector<uf::stl::string> colliders;

			uf::stl::vector<uf::stl::string> images;
			uf::stl::vector<uf::stl::string> materials;
			uf::stl::vector<uf::stl::string> textures;
			uf::stl::vector<uf::stl::string> samplers;

			// Animations
			uf::stl::vector<uf::stl::string> skins;
			uf::stl::vector<uf::stl::string> animations;
			// clips its importer plays on one skin each (Dark's creatures; playing: uf::Animator's players)
			struct Player {
				uf::stl::string name;
				int32_t skin = -1;
				float speed = 1.0f;
				bool loop = true;
			};
			uf::stl::vector<Player> players;

			// where each of its parts is in its files, by its name in the storage (what streaming reads it again from)
			struct Streams {
				uf::stl::unordered_map<uf::stl::string, pod::AnimationStream> animations;
				uf::stl::unordered_map<uf::stl::string, pod::SkinStream> skins;
				uf::stl::unordered_map<uf::stl::string, pod::MeshStream> meshes;
				uf::stl::unordered_map<uf::stl::string, pod::ImageStream> images;
				uf::stl::unordered_map<uf::stl::string, pod::BvhStream> bvhs;
			} streams;
			// what its importer keeps to read its parts again (a Source map's pakfile mount): let go with it
			std::shared_ptr<void> source;
			// read from a saved graph: its parts are where its streams say, read as they are needed as its graph's `streams` say (an import's are all read
			// as it is made)
			bool saved = false;
			uf::stl::string key; // prefix of its storage names (its importer's `key`)
			bool clockwise = true; // faces wind clockwise as imported (`renderer.invert`): the draws' front face when theirs is auto
			bool minified = false; // meshes read minified: read whole again for a renderer that does not draw them so
			int32_t world = -1; // worldspawn entry: the world mesh streaming keeps draw levels of
			// lightmaps as built: bakeable (none of its own or beside it, and drawn), draw pages (most auxID + 1), page texels a side as laid out (its
			// importer's `baking.resolution`: what its baker bakes at)
			struct { bool bakeable = true; uint32_t pages = 0; pod::Vector2ui page = {}; } lightmaps;
			// its build is done (uf::graph::process): another graph of its storage takes it as it is (uf::graph::load), unless its build put what has no name
			// in its storage under its builder's token (`tagged`: ambient probes; that graph would have none, and its builder's release would take them from it)
			bool built = false, tagged = false;
		};

		// what the scene holds of its graphs, each a component of it (uf::graph::ofCurrentScene, ofGraph); one lock for all of them, the registry's `mutex`

		// the registry: its graphs' parts by their names, each name's place what the GPU is told (a model's lists name them; uf::graph::release gives them back)
		struct UF_API Resources {
			// each mesh's draws, as its source has them (what streaming reads; the renderer is given copies)
			uf::stl::KeyMap<uf::stl::vector<pod::Primitive>> primitives;
			uf::stl::KeyMap<uf::Mesh> meshes; // (a body keeps a pointer to its mesh and its BVH: a component is never moved, nor are a map's nodes)
			uf::stl::KeyMap<pod::ImageTexture> images{ false };
			uf::stl::KeyMap<pod::Material> materials;
			uf::stl::KeyMap<pod::Texture> textures;
			uf::stl::KeyMap<pod::TextureSampler> samplers; // (written with its graphs' exports only: never sent to the GPU)
			uf::stl::KeyMap<pod::Skin> skins;
			uf::stl::KeyMap<pod::Animation> animations;
			uf::stl::KeyMap<pod::BVH> bvhs;

			// its graphs' models by what each is shared as (uf::graph::load: another graph read so takes one as it was built); not copied with it
			struct Shared {
				uf::stl::unordered_map<uf::stl::string, std::weak_ptr<const uf::graph::Model>> models;
				Shared() = default;
				Shared( const Shared& ) {}
				Shared& operator=( const Shared& ) { models.clear(); return *this; }
			} shared;

			// the lock of what the scene holds of its graphs (these, uf::graph::Drawn, Residency, Scenery, pod::LightLayers, pod::AmbientProbes, uf::sound::Surfaces,
			// uf::gi::SceneGrid), and what an instance given back checks it lives by (its hold's `alive`); a copy shares it
			std::shared_ptr<std::mutex> mutex = std::make_shared<std::mutex>();
		};

		// what the renderer has of the scene's graphs: their renderer scene, a mesh per key, the keys whose draws are given again next tick; not copied with it
		struct UF_API Drawn {
			uf::renderer::SceneId scene = 0; // (uf::graph::initialize makes it, destroy lets it go)
			uf::stl::unordered_map<uf::stl::string, uf::renderer::MeshId> meshIds; // by key
			// keys whose draws are given again (uf::graph::touch); each draw's box from its vertices, once they are read
			uf::stl::unordered_set<uf::stl::string> touched;
			bool touchedAll = false;
			uf::stl::unordered_map<uf::stl::string, uf::stl::vector<pod::Instance::Bounds>> bounds;
			bool stale = false; // draws given to the renderer again next tick (and the GI's grid sent)
			bool shouldRebind = false; // the last tick made an array again: its graphs are woken to bind it
			Drawn() = default;
			Drawn( const Drawn& ) {}
			Drawn& operator=( const Drawn& ) { meshIds.clear(); touched.clear(); touchedAll = false; bounds.clear(); return *this; }
		};

		// what of the scene's graphs' meshes is in memory (uf/engine/graph/residency.h); not copied with it
		struct UF_API Residency {
			uf::stl::unordered_map<uf::stl::string, uint8_t> meshes; // by key, uf::graph::MeshState; none: resident
			uf::stl::unordered_set<uf::renderer::ObjectId> wanted; // shown when their mesh is back
			size_t outstanding = 0; // what its graphs' reloads asked to be read and has not arrived (its last steps are the main thread's)
			Residency() = default;
			Residency( const Residency& ) {}
			Residency& operator=( const Residency& ) { meshes.clear(); wanted.clear(); return *this; }
		};

		// sky (`sky.image`) and distance fog (`light.fog.distance`) a map gives its scene, used where the scene sets none; set as an instance is made; the sky
		// goes with its image, the fog with the graph that set it (by its token)
		struct UF_API Scenery {
			uf::stl::string sky;
			struct { pod::Vector3f distance = {}, color = { 1, 1, 1 }; } fog;
			uint32_t fogOf = 0;
			static const uf::property::Table& properties();
		};

		// how its source is read and built (its description's, read as an import or a read starts; its instance's root keeps what it was read with, its
		// `graph.*` binding); not in its export; shapes the shared model (uf::graph::load)
		struct UF_API Importer {
			enum Unwrap : uint8_t { NONE, ALL, MESHES };
			uint8_t unwrap = MESHES; // `exporter.unwrap`: its meshes laid out for its lightmaps: all (true), none (false), those its `meshes.<id>.unwrap` says
			uf::stl::string unwrapper = ""; // `baking.unwrapper`: "xatlas" (where it is built), else the engine's
			pod::Vector2ui page = {}; // `baking.resolution`: a lightmap page's texels a side (its width) as it is laid out (0: 2048, xatlas's own); the baker's
			struct { uint32_t padding = 0; float texelsPerUnit = 0; float angle = 45; } unwrapping; // `baking.unwrap`: the engine's (uf::mesh::unwrap)
			// `baking.settings`: xatlas's
			struct { bool useInputMeshUvs = false; uint32_t maxIterations = 1, maxChartSize = 0, padding = 0; float texelsPerUnit = 0; bool bilinear = true, blockAlign = false, bruteForce = false, createImage = false, rotateChartsToAxis = true, rotateCharts = true; } xatlas;
			// `exporter.optimize`: its meshes optimized (meshopt): true, or how; each mesh's `meshes.<id>.optimize` over it
			struct { bool enabled = false; size_t level = SIZE_MAX; float simplify = 1.0f; bool print = false, indicesOnly = false, lods = false; } optimize;
			struct { bool windingOrder = true, normals = false, tangents = false; } sanitizer; // `sanitizer` (glTF)
			// `grid`: cells along x, y, z (a lightmap, draw and region each; 0: none), and how meshes are cut by it
			struct { pod::Vector3ui size = { 0, 0, 0 }; float epsilon = FLT_EPSILON; bool print = false, clip = true, cleanup = true; } grid;
			// `debug.print` (glTF), and stats and node tree on load
			struct { bool images = false, samplers = false, textures = false, materials = false, meshes = false, skins = false, animations = false, lights = false, stats = false, tree = false; } print;
			bool parented = true; // `debug.parent node transforms`: a mesh is laid out where its node's parents put it
			bool simple = false; // `debug.simple`: only the world keeps its mesh
			uf::stl::string key = ""; // `key`: storage name prefix (recorded on its model)
			bool ownStorage = false; // `storage.own`: keeps its own storage (an icon's, an export's)
			// `renderer`: glTF winding and x flip (`invert`, recorded on its model for its draws), image flip, atlas, alpha mode over its materials'; default
			// image filter; a saved graph's meshes read as strips / minified where drawn so (`minify.normals`: minified keeps octahedral normals)
			bool invert = true, flipTextures = true, atlas = false;
			uf::stl::string alphaMode = "";
			uf::renderer::TextureFilter filter = uf::renderer::TextureFilter::LINEAR;
			bool strips = true, minified = true, minifyNormals = false;
			uf::property::Toggle lightmap = uf::property::Toggle::AUTO; // `lights.lightmap`: draw baked lightmaps ("auto": unless stale)
			// `stream`: what of a saved graph streams ("auto": the renderer's; none with no radius), made its `streams` as it is read
			struct {
				uf::property::Toggle enabled = uf::property::Toggle::AUTO;
				bool textures = true;
				int32_t texturesPerReload = 0;
				bool detail = false;
				int32_t detailPerReload = 16;
				bool animations = true;
				float radius = 50.0f;
				float every = 1.0f;
			} stream;
			// `valve`: a model's level of detail, scale (none: the game's), body group, skin, its sequences (all, or those named; a ragdoll's own too); a map's chunks
			struct { int32_t lod = 0; float scale = NAN; int32_t body = 0, skin = 0; bool animations = false; uf::stl::vector<uf::stl::string> sequences; uint32_t chunkTriangles = 4096; float chunkMetres = 32.0f; } valve;
			struct { bool idle = true; } dark; // `dark.creatures.idle`: a creature stands as its idle motion has it
			// what its description says of its parts over what its importer made of them, by each part's place in its graph's list (the same for the same
			// source): a material's fields (none said: as it is), a texture by its key or its number, a mask's source by name or number; how a mesh is
			// imported (unwrapped, optimized: none said, as its importer's `optimize`; its lightmap's texels to the rest's; the grid it is cut by); an
			// image's filter (none said: its graph's)
			struct Material {
				pod::Vector4f base = { NAN, NAN, NAN, NAN }, emissive = { NAN, NAN, NAN, NAN };
				pod::Vector3f absorption = { NAN, NAN, NAN };
				float metallic = NAN, roughness = NAN, occlusion = NAN, alphaCutoff = NAN, transmission = NAN, ior = NAN, thickness = NAN;
				uf::stl::string albedo, normal, emissiveTexture, occlusionTexture, metallicRoughness, transmissionTexture, mask, blendAlbedo, blendNormal;
				uf::stl::string blend, tint, reflection, glow, alpha;
				static const uf::property::Table& properties();
			};
			struct Mesh {
				bool unwrap = false;
				struct { uf::property::Toggle enabled = uf::property::Toggle::AUTO; uint64_t level = SIZE_MAX; float simplify = 1.0f; bool print = false, indicesOnly = false, lods = false; } optimize;
				float lightmapScale = 1.0f;
				struct { pod::Vector3ui size = {}; float epsilon = NAN; uf::property::Toggle print = uf::property::Toggle::AUTO, clip = uf::property::Toggle::AUTO, cleanup = uf::property::Toggle::AUTO; } grid;
				static const uf::property::Table& properties();
			};
			struct Image { uint8_t filter = 0xFF; static const uf::property::Table& properties(); };
			struct {
				uf::stl::unordered_map<uf::stl::string, Material> materials;
				uf::stl::unordered_map<uf::stl::string, Mesh> meshes;
				uf::stl::unordered_map<uf::stl::string, Image> images;
			} parts;

			static const uf::property::Table& properties(); // (by its description's keys: `baking.unwrap.padding`)
		};

		// what of an instance streams (a saved graph's, from its importer's `stream`; a source's: none), its world draw levels, its outstanding reads; on its root
		struct UF_API Streaming {
			bool enabled = false; // meshes and BVHs
			bool textures = true;
			int32_t texturesPerReload = 0; // max textures a reload starts reading, the rest next time (0: no limit)
			bool detail = false; // images that only draw at a coarser lod get a halved texture, remade when they come nearer
			int32_t detailPerReload = 16;
			bool animations = true;
			float every = 4.0f; // seconds between reloads
			// level of each world mesh draw in memory (uf::graph::setWorldDraws), empty until set; its hash at the last reload, and when
			uf::stl::vector<int8_t> draws;
			size_t hash = 0;
			float lastUpdate = 0;

			// what its reloads asked to be read and has not arrived: none is asked again meanwhile (another instance's do not hold its back)
			size_t outstanding = 0;
			double outstandingSince = 0;
		};

		// what the editor says of an instance's nodes over what it is said to be, by their IDs, on its root (uf::graph::deltasOf: nearest)
		struct UF_API Deltas {
			uf::stl::unordered_map<uf::stl::string, std::shared_ptr<const uf::description::Description>> nodes;
		};

		// the loader's for one import (uf::graph::load, uf::graph::preprocess): what it reads and how, until an instance of it is made (uf::graph::process)
		struct UF_API ImportContext {
			// what it reads (changed through uf::graph::ownModel; made as a Model, so its own one is changed in place)
			std::shared_ptr<const Model> model = std::make_shared<Model>();
			// what it is said to be over what its import makes of its source, farthest first: its entity's description's layers as the load was asked
			// (uf::graph::layersOf; its instance's root reads its own as they are now)
			uf::stl::vector<std::shared_ptr<const uf::description::Description>> layers;
			uf::stl::string root = ""; // its entity file's folder: node description paths resolve against it
			uf::stl::string uri = ""; // the URI its entity's file names it by (its instance's, uf::graph::Instance::uri)
			// how it is read and written as its import ends (its description's, read as its import starts); its instance's root keeps copies
			Importer importer;
			Exporter exporter;
			Streaming streams; // what of it streams (its instance's, as it is made)
			uf::asset::Read::container_t reads; // what its read asked of its files (uf::asset::processIO)
			// what it is called by in storage for what has no name, 0 until asked (its instance's, as it is made)
			uint32_t token = 0;
			// what its import reads into in place of the scene (each a component the scene holds: uf::graph::Resources, pod::LightLayers, ...), merged into
			// the scene's; kept by an import that keeps its own (`storage.own`: an icon's, an export's; a test's, another import's too), and by its
			// instance; none: it reads into the scene's
			std::shared_ptr<uf::Component> store;
			// what its importer says of it and of its nodes (made their descriptions by uf::graph::describe), regions to list (`regions.list`), node
			// memberships by region id
			uf::description::Builder graph;
			uf::stl::deque<uf::description::Builder> nodes; // (a deque: one held stays as more nodes are made)
			uf::stl::unordered_set<int32_t> absolute; // nodes placed in the world's space, not under their parent
			uf::stl::vector<uf::region::Outline> regions;
			uf::stl::vector<std::pair<int32_t, int64_t>> in; // node, region id
			bool described = false;
			// atlases its importer made of its images (glTF's `renderer.atlas`; the atlas image is among its images)
			uf::stl::KeyMap<uf::Atlas> atlases;
			ImportContext() = default;
			ImportContext( const ImportContext& ) = delete;
			ImportContext& operator=( const ImportContext& ) = delete;
		};

		// an instance of a model, on its root: the entity whose description loads it (a scene's map: the scene; a node's model: the node's entity; one
		// converted: the entity). Each node's entity by its index (NULL: never made, out of the scene, gone or left out), its nodes that are out of the
		// scene by their keys (uf::graph::keyOf)
		struct UF_API Instance {
			// what it is of (changed through uf::graph::ownModel: copied first when another holds it too)
			std::shared_ptr<const Model> model = std::make_shared<Model>();
			uf::stl::vector<uf::Object*> entities;
			uf::stl::unordered_set<uint64_t> despawned; // with their region: made again as it comes back
			uf::stl::unordered_set<uint64_t> gone; // the game took them out: never made again, saved as gone
			// its hold on what it was put in: what holds it (the scene, or the store its import kept of its own, `own`), its registry's lock (gone: so is what
			// it was put in, nothing is given back), whether it was given back, what it is called by in storage for what has no name (0 until asked)
			struct Hold {
				uf::Component* home = NULL;
				std::weak_ptr<std::mutex> alive;
				bool released = false;
				uint32_t token = 0;
				std::shared_ptr<uf::Component> own;
			} hold;
			uf::stl::string uri = ""; // the URI its entity's file names it by (not its export's): its nodes' IDs are under it (uf::description::idOf)
			// what a despawn kept of what was under its nodes' entities, moved under its root, by uid: taken out with its nodes' entities (uf::graph::unload)
			uf::stl::vector<size_t> survivors;
			// what work that comes back to it frames later (a reload's reads) finds it is still there by: gone with it (a reset makes another)
			std::shared_ptr<bool> lifetime = std::make_shared<bool>( true );
			uf::Object* entityOf( int32_t node ) const { return 0 <= node && (size_t) node < entities.size() ? entities[node] : NULL; }
		};
		// a node's entity: the root of its instance (what holds the Instance: the loader's root of its own while staged, its entity once entered) and its
		// node there; `meshIn`: its mesh came in before it was set up (drawn as it is: uf::GraphNodeBehavior)
		struct UF_API Part {
			uf::Object* root = NULL;
			int32_t node = -1;
			bool meshIn = false;
		};
		// what its loader made of a graph file for an entity, out of the scene: each a root of its own (detached) with its instance's root components and its
		// nodes' entities under it, in the order read; the entity takes the first as it enters it (uf::graph::enter)
		struct UF_API Staged {
			uf::stl::vector<uf::Object*> roots;
		};
	}
}

namespace uf {
	namespace graph {
		extern UF_API size_t initialBufferElements;
	}
}

namespace uf {
	namespace graph {
		// its model as its own to change: copied first when another holds it too (not held past where it could be handed to another graph): an import's, an
		// instance's (on its root)
		Model& UF_API ownModel( uf::graph::ImportContext& );
		Model& UF_API ownModel( uf::Object& root );
		const pod::Node* UF_API find( const Model&, int32_t index );
		const pod::Node* UF_API find( const Model&, const uf::stl::string& name );
		// the instance an entity is the root of (none: NULL; never made by asking)
		Instance* UF_API instanceOf( uf::Object& root );
		const Instance* UF_API instanceOf( const uf::Object& root );
		// what its instance is of (none: an empty model)
		const Model& UF_API modelOf( const uf::Object& root );
		// a node's entity (none: NULL); set as it is made and as it goes, its Part with it (the root's own: none; an entity that roots none keeps none)
		uf::Object* UF_API entityOf( const uf::Object& root, int32_t node );
		void UF_API setEntity( uf::Object& root, int32_t node, uf::Object* );
		// the node an entity is of (its Part's), and the root of its instance
		const pod::Node* UF_API nodeOf( uf::Object& entity, uf::Object** root = NULL );
		// an entity's node in an instance (-1: not one of its)
		int32_t UF_API nodeIn( const uf::Object& root, const uf::Object& entity );
		// a joint held where its entity was put goes back to the animation
		bool UF_API letGo( uf::Object& entity );
		// whether a joint's entity holds its bone where it was put
		bool UF_API holding( uf::Object& entity );
		// an instance's draw defaults under its nodes' overrides (pod::Drawable::Overrides), on its root entity, read as it is made; a change redraws;
		// `skinned` gates its Animator
		struct UF_API DrawDefaults {
			enum FrontFace : uint8_t { AUTO, CW, CCW };
			uint8_t frontFace = AUTO; // (auto: as its model's faces wind)
			uf::renderer::Cull cull = uf::renderer::Cull::BACK;
			bool skinned = false;
			bool separate = false; // each of its meshes drawn alone, not instanced
			bool render = true; // its meshes are drawn (an icon's are not)
			// its shaders (none: the engine's, or the backend's own)
			struct {
				uf::stl::string vertex = "/graph/base//vert.spv"; // (skinned. and instanced. put before its vert as it is drawn)
				uf::stl::string geometry = "";
				uf::stl::string fragment = ""; // (none: deferred's, or forward's for what is blended)
				uf::stl::string depth = "/graph/depth/frag.spv"; // a shadow map's fragment shader
				uf::stl::string culling = "";
				uf::stl::string skinning = "/graph/skinning/skinning.comp.spv";
			} shaders;
			bool ambientFollow = false; // each of its meshed nodes is given the light of its place as it moves
			bool drawArmature = false; // bones drawn by its entity's tick
			enum Changes : uint32_t { REDRAW = 1, SKIN = 2, WAKE = 4 }; // (its binding's effects)
			static const uf::property::Table& properties();
		};
		// how its importer's lights become its light nodes (`graph.lights.*`, `graph.debug.static`), on its root entity, read as each is made
		struct UF_API LightDefaults {
			float scale = 1.0f; // of an imported light's power
			bool shadows = true;
			float bias = NAN; // an imported light's (not said: its own)
			struct { float scale = 1.0f; bool shadows = true; uint32_t resolution = 2048; uf::stl::vector<float> cascades; } sun; // a light_environment's
			bool still = false; // its lights are left alone by the graph
			static const uf::property::Table& properties();
		};
		// `graph.player`: the player file spawned at its info_player_start when the scene has none (none: the scene's player.json, else stock); read once
		struct UF_API PlayerSpawn {
			uf::stl::string player = "";
			static const uf::property::Table& properties();
		};
		// its root's draw defaults, its streams (none: the defaults; asked, none is made)
		const DrawDefaults& UF_API drawDefaultsOf( const uf::Object& root );
		const Streaming& UF_API streamsOf( const uf::Object& root );
		inline bool skinned( const uf::Object& root ) { return uf::graph::drawDefaultsOf( root ).skinned; }
		// what it is said to be, farthest first, as one list: what its import made, then what its entity's description says (an import's: its layers as
		// asked; an instance's: its root's, as they are now)
		uf::stl::vector<const uf::description::Description*> UF_API layersOf( const uf::graph::ImportContext& );
		uf::stl::vector<const uf::description::Description*> UF_API layersOf( const uf::Object& root );
		// its importer's and its exporter's tables at its entity's paths (`graph.renderer.strips`, `graph.exporter.pack`)
		const uf::property::Table& UF_API importerTable();
		const uf::property::Table& UF_API exporterTable();
		// its entity's layers, plus what changed of its tables since read (importer, draw and light defaults, baker, rig): what an export re-reads it with
		uf::stl::vector<std::shared_ptr<const uf::description::Description>> UF_API descriptionOf( uf::Object& );
		// what an entity made of a description file would say of its graph: the file's chain, farthest first (none: empty)
		uf::stl::vector<std::shared_ptr<const uf::description::Description>> UF_API descriptionOf( const uf::stl::string& file );

		// what what it is said to be says over one of its nodes (its deltas: `graph.nodes.<id>`, by its node's ID), farthest first, the editor's last (its
		// root's uf::graph::Deltas)
		uf::stl::vector<std::shared_ptr<const uf::description::Description>> UF_API deltasOf( const uf::Object& root, int32_t node );
		// what its description says of one of its other parts over what its importer made of it, by the part's place in its model's list (none: NULL)
		const Importer::Material* UF_API materialDeltaOf( const uf::graph::ImportContext&, int32_t index );
		const Importer::Mesh* UF_API meshDeltaOf( const uf::graph::ImportContext&, int32_t index );
		const Importer::Image* UF_API imageDeltaOf( const uf::graph::ImportContext&, int32_t index );
		// a node's ID in its model, as text ("" none): its importer's (Source's hammerid, Dark's object's, a glTF node's `extras.id`; l<index> a Source
		// entity's place in its lump, s<index> a static prop's), else its place in its model (n<index>); none where another node said it first
		uf::stl::string UF_API idOf( const Model&, int32_t index );
		// its ID as a number, for maps of a node's state (one with none: n<index>)
		uint64_t UF_API keyOf( const Model&, int32_t index );
		int32_t UF_API nodeOf( const Model&, uint64_t key ); // (none: -1)
		// the node of an ID ("": none, -1)
		int32_t UF_API nodeOf( const Model&, const uf::stl::string& id );
		// a material as a delta says it, over what it is (what it does not say: as it is)
		void UF_API applyMaterial( pod::Material&, const Importer::Material& delta, const uf::graph::Resources& );
		// an importer's description of a node, and of the graph itself (its `graph.*` keys, as they are named under `graph`)
		uf::description::Builder& UF_API builderOf( uf::graph::ImportContext&, const pod::Node& );
		uf::description::Builder& UF_API builderOf( uf::graph::ImportContext&, int32_t node );
		uf::description::Builder& UF_API builderOf( uf::graph::ImportContext& );
		// the store an import reads into of its own (made as it is asked)
		uf::Component& UF_API storeOf( uf::graph::ImportContext& );
		// a node's name and place as its description says them (while it is imported: its builder's); its place under its parent (unreferenced),
		// and in its model's space (under its parents, up to one placed in the world's)
		const uf::stl::string& UF_API nameOf( const Model&, int32_t node );
		const uf::stl::string& UF_API nameOf( const uf::graph::ImportContext&, int32_t node );
		pod::Transform<> UF_API localOf( const Model&, int32_t node );
		pod::Transform<> UF_API localOf( const uf::graph::ImportContext&, int32_t node );
		pod::Matrix4f UF_API placeOf( const Model&, int32_t node );
		pod::Matrix4f UF_API placeOf( const uf::graph::ImportContext&, int32_t node );
		// a node's description from an entity file's keys in a source's own JSON (a glTF node's extras): id, behaviors, imports, assets,
		// region (id, bounds | anchor, portals), region_in, `debug.parent node transforms`; the rest its properties
		void UF_API describeKeys( uf::graph::ImportContext&, int32_t node, ext::json::Value keys );
		// a map's world (its importer's worldspawn): a body of its mesh that does not move (its regions are the map's own: a BSP's clusters, Dark's rooms)
		void UF_API describeWorld( uf::graph::ImportContext&, const pod::Node& );

		// what holds what the scene has of its graphs (each a component of it: uf::graph::Resources, ...): the current scene (with no scene, uf::Entity::null
		// holds them, for as long as the program runs: the start-up tests, run before the first scene, put theirs there and read them back)
		uf::Component& UF_API currentHolder();
		// what holds an import's: the store it reads into while it has one, else the current scene; an instance's: what it was put in (its hold's home, while
		// that lives), else the current scene
		uf::Component& UF_API holderOf( const uf::graph::ImportContext& );
		uf::Component& UF_API holderOf( const uf::Object& root );
		// one of them, the current scene's, an import's and an instance's (made on first ask)
		template<typename T> T& ofCurrentScene() { return uf::graph::currentHolder().getComponent<T>(); }
		template<typename T> T& ofHolder( const uf::graph::ImportContext& import ) { return uf::graph::holderOf( import ).getComponent<T>(); }
		template<typename T> T& ofHolder( const uf::Object& root ) { return uf::graph::holderOf( root ).getComponent<T>(); }
		pod::AABB UF_API bounds( uf::Object& root, const pod::Matrix4f& into = uf::matrix::identity() ); // its meshes': every mesh node's through the node's place, then `into` (none: the world's); min over max when it has none

		// what an instance draws made again as its draw defaults and its baker say now: each mesh of it; how many
		size_t UF_API redraw( uf::Object& root );
		// its importer's descriptions made: `imported`, each node's (its builders let go)
		void UF_API describe( uf::graph::ImportContext& );
		// its model built (once: one taken from another import is as it was built), then an instance of it made on `root`: its root components (the
		// Instance, its tables, its Animator), its nodes' entities under it (the loader's: a root of its own, out of the scene, its entity's to enter)
		void UF_API process( uf::graph::ImportContext&, uf::Object& root );
		// a node and what is under it made into entities under `parent` (what is left out: not)
		void UF_API process( uf::Object& root, int32_t, uf::Object& parent );
		// one of its nodes made into an entity: its description under the light its instance makes of it and its deltas (an anchor's: under another node's
		// entity), still where they or its root say, its instance's part of it set up as it starts (uf::GraphNodeBehavior, through its Part: setEntity)
		bool UF_API make( uf::Object& root, int32_t node, uf::Object& entity );
		// the instance its loader staged for an entity put on it in one step (uf::graph::Staged: its root components moved onto it, the same objects; its
		// nodes' entities moved under it), then started: its nodes' entities set up, the scene's player made at its spawn where it has none, its ragdoll;
		// false: none was staged
		bool UF_API enter( uf::Object& root );
		// an instance taken off its root (its asset read again): what it put in the storage given back, its nodes' entities and its despawns' survivors taken
		// out, its root components gone; the root's other children stay (a scene's: the player, its other files)
		void UF_API unload( uf::Object& root );
		// token an instance (an import) is called by in a storage for what has no name, made on first ask, never 0
		uint32_t UF_API tokenOf( uf::Object& root );
		uint32_t UF_API tokenOf( uf::graph::ImportContext& );
		// an entity's object: its drawable's (0: none, or given back); a node's, its entity's
		uf::renderer::ObjectId UF_API objectOf( const uf::Object* );
		inline uf::renderer::ObjectId objectOf( const uf::Object& root, int32_t node ) { return uf::graph::objectOf( uf::graph::entityOf( root, node ) ); }
		inline bool hasObject( const uf::Object& root, int32_t node ) { return uf::graph::objectOf( root, node ) != 0; }
		// gives back what an instance put in its storage, leaving holes so the rest does not move
		bool UF_API release( uf::graph::Instance& );
		// one node's: its object and static grid slices
		bool UF_API release( uf::Object& root, const pod::Node& );
		// an entity that goes (uf::Object::queueDeletion): the instance it roots, and its node, which is its no longer
		bool UF_API release( uf::Object& );

		// a key's draws changed: given to the renderer again next tick; all keys, or an instance's
		void UF_API touch( uf::graph::Drawn&, const uf::stl::string& key );
		void UF_API touch( uf::graph::Drawn& );
		void UF_API touch( uf::Object& root );
		// touched keys' draws, and the materials and textures, given to the renderer (registry locked); the images it draws with, by kind in the order the
		// texture indices count in, and where the scene's sky is among the cubes (its own, else a map's: `scenery`)
		void UF_API sendDraws( uf::graph::Drawn&, uf::graph::Resources& );
		void UF_API sendImages( const uf::graph::Drawn&, uf::graph::Resources&, const uf::graph::Scenery& );
		// the graphs of the current scene woken (an array made again: bound again)
		void UF_API wakeGraphs();

		void UF_API update( uf::Object& root );
		void UF_API update( uf::Object& root, float );

		void UF_API updateAnimation( uf::Object& root, float );
		// solve ik chains and spring bones after the animation
		void UF_API solveRig( uf::Object& root, float delta );
		// asks a chain to put its end at a place in the world until released, `weight` 0-1 from the animation's pose
		// false if the instance has no chain of that name
		bool UF_API ikTarget( uf::Object& root, const uf::stl::string& chain, const pod::Vector3f& world, float weight = 1.0f );
		bool UF_API ikRotation( uf::Object& root, const uf::stl::string& chain, const pod::Quaternion<>& world, float weight = 1.0f );
		bool UF_API ikRelease( uf::Object& root, const uf::stl::string& chain = "" ); // no name: all of them
		// same for a ragdoll: the end of the chain is pulled to a world place softly
		bool UF_API ragdollPin( uf::Object& root, const uf::stl::string& chain, const pod::Vector3f& world, float frequency = 6.0f, float damping = 1.0f, float maxForce = std::numeric_limits<float>::max() );
		bool UF_API ragdollRelease( uf::Object& root, const uf::stl::string& chain = "" );
		// light style level: 1 as baked, 0 off, atlases remade next tick (what holds them: a scene, a store of its own; the current scene's)
		void UF_API setLightLevel( uf::Component& holder, int32_t id, float level );
		void UF_API setLightLevel( int32_t id, float level );
		float UF_API lightLevel( int32_t id );
		// an object's ambient cube (world axes) as the platform keeps it (floats for a shader, RGBE on the Dreamcast): set, and read back (false: none)
		void UF_API setAmbient( pod::Instance::Object& object, const pod::Vector3f cube[6] );
		bool UF_API ambientOf( const pod::Instance::Object& object, pod::Vector3f cube[6] );
		// gives a mover the ambient light of its place once it is `step` metres from where it last got it
		bool UF_API packAmbientProbes( const pod::AmbientProbes& probes, uf::stl::vector<uint8_t>& blob, uint32_t owner = 0 );
		bool UF_API unpackAmbientProbes( const uf::stl::vector<uint8_t>& blob, pod::AmbientProbes& probes, uint32_t owner = 0 );
		// materials of a graph's cache, `count` of them in `bytes`; older caches (80 bytes) read as far as they go, rest default
		uf::stl::vector<pod::Material> UF_API unpackMaterials( const uint8_t* data, size_t bytes, size_t count );

		// a material that is an asset of its own: a pack (or a folder) laid out as one, or a bare image
		// material.bin is the pod::Material as it is in memory (its texture indices say only which slots have an image), each slot an image beside it
		// (albedo.png, normal.png, ...), its Dreamcast variant as `<slot>.dtex.png`, and pack.json says each one's dtex format; a bare image is a
		// material with it as its albedo
		// a material's textures (not its cubemap: the place's, not an image of its own): each one's name (a material asset's image of it, `<name>.png`) and field
		struct MaterialTexture { const char* name; int32_t pod::Material::* index; };
		const uf::stl::vector<MaterialTexture>& UF_API materialTextures();
		// its masks: each effect's name and the field that says where it is read from (pod::Material::Mask), by name: none, mask.r to mask.a, albedo.a, normal.a
		struct MaterialMask { const char* name; int32_t pod::Material::* from; };
		const uf::stl::vector<MaterialMask>& UF_API materialMasks(); // blend, tint, reflection, glow
		const char* UF_API maskName( int32_t from );
		int32_t UF_API maskFrom( const uf::stl::string& name ); // -1: a name of none
		struct UF_API MaterialSlot {
			uf::stl::string slot, filename, dtex, dtexFormat;
			int32_t pod::Material::* index = NULL; // the material's field that is this slot's texture
		};
		bool UF_API readMaterial( const uf::stl::string& path, pod::Material& material, uf::stl::vector<MaterialSlot>& slots );
		// one read into an import: its slots' images and textures the import's, under `<path>#<slot>` (another that uses it has the same keys, so shares
		// them), its texture indices theirs (their images read through the import's reads: uf::asset::processIO); false when it cannot be read
		bool UF_API linkMaterial( uf::graph::ImportContext&, const uf::stl::string& path, pod::Material& material );
		// written as one (`path` a .pack), its images by slot (albedo, normal, emissive, occlusion, metallicRoughness, transmission)
		// `size`: how big its textures are in the world, metres a repeat (pack.json's `size`; said only when not 1)
		bool UF_API writeMaterial( const uf::stl::string& path, const pod::Material& material, const uf::stl::vector<std::pair<uf::stl::string, const uf::Image*>>& images, const pod::Vector2f& size = { 1, 1 } );
		// how big a material asset's textures are in the world, metres a repeat of them along u and v (its pack.json's `size`: a number, or [ u, v ]); 1 where it
		// says none (a bare image says none)
		pod::Vector2f UF_API materialSize( const uf::stl::string& path );
		// an image as the Dreamcast reads it (64 px ARGB4444; a lightmap's 128 px RGB565, RGBE tone-mapped); false: no converter in this build
		bool UF_API dtexOf( const uf::Image& image, const uf::stl::string& name, uf::stl::vector<uint8_t>& out, uf::stl::string& format );
		uf::stl::string UF_API dtexFormatOf( const uf::Image& image, const uf::stl::string& name ); // (which of those it is)
		// a material pack's material.bin written again (its images kept): what the material is now, its texture indices only saying which slots it has
		bool UF_API rewriteMaterial( const uf::stl::string& path, const pod::Material& material );

		// what an entity's graphs are read from: its assets that are graphs (from its file's folder), not a pack or a graph's cache
		uf::stl::vector<uf::stl::string> UF_API sourcesOf( uf::Object& entity );
		// what it reads as exported already: its assets that are a graph's export (a folder's graph, `<name>/graph.json`, or a pack, `<name>.pack`)
		uf::stl::vector<uf::stl::string> UF_API exportsOf( uf::Object& entity );
		// a graph read again from its source into one of its own and exported (where uf::asset::exportOf says, unless `exporter.path` or `exporter.into` does)
		// what was written, "" when nothing was
		uf::stl::string UF_API exportFrom( const uf::stl::string& source, const uf::stl::vector<std::shared_ptr<const uf::description::Description>>& layers, uf::graph::Exporter exporter );
		bool UF_API followAmbient( const pod::AmbientProbes& probes, const pod::Vector3f& position, pod::Vector3f& at, bool& valid, pod::Instance::Object& object, float step = 0.5f );
		// probes from what baked lightmaps say of the surfaces (Dark's way, by cell and by side): a surface's light half a metre off it, in the cell of the
		// probe grid that is in, on the sides of the cube that face it; a side nothing faced has the cell's mean
		struct UF_API AmbientBake {
			struct Cell { pod::Vector3f at = {}; float weight = 0.0f; pod::Vector3f side[6] = {}; float sides[6] = {}; };
			float cell = 4.0f; // (the probes' grid's)
			uf::stl::unordered_map<uint64_t, Cell> cells;
			void add( const pod::Vector3f& middle, const pod::Vector3f& normal, float area, const pod::Vector3f& light );
			size_t into( pod::AmbientProbes& probes, uint32_t owner = 0 ) const; // how many
		};
		// an instance's lightmapped surfaces (each draw's st into its layer, `auxID`), where they are now; how many probes
		size_t UF_API ambientFromLightmaps( uf::Object& root, const uf::stl::vector<uf::Image>& layers, pod::AmbientProbes&, uint32_t owner = 0 );
		uf::stl::string UF_API probesOf( const Model& ); // where its bake left its probes: `<model>.probes` beside it (an export's: its source's, beside the export)
		// where its bake writes its lightmaps and it reads them from (a page's: %i), from its file's folder: its baker's `baking.output`, else its own name's
		// (`./lightmap.<its file's name>.%i.png`: another model's in its folder are not its); an import's, an instance's
		uf::stl::string UF_API lightmapsOf( const uf::graph::ImportContext& );
		uf::stl::string UF_API lightmapsOf( const uf::Object& root );
		size_t UF_API bakeAmbient( uf::Object& root, const uf::stl::vector<uf::Image>& layers ); // its probes from its lightmaps (RGBE, as baked), written there and used; how many
		size_t UF_API bakeAmbient( uf::Object& root ); // (from its lightmaps as they are written beside it)
		size_t UF_API readAmbient( uf::graph::ImportContext& ); // those its bake left beside it, when it has none (read with it: an export holds them); how many
		// the atlases whose lights changed made again into their images (the registry's; locked); how many
		size_t UF_API updateLightmaps( pod::LightLayers&, uf::graph::Resources&, bool upload = true );
		void UF_API override( uf::Object& root );
		void UF_API animate( uf::Object& root, const uf::stl::string&, float = 1, bool = true );

		uf::stl::vector<pod::Bone> UF_API collectBones( uf::Object& root, const pod::Node& node );
		uf::stl::vector<pod::OBB> UF_API obbFromSkin( uf::Object& root, const pod::Node& node );
		// a skinned, meshed node's joints given bodies (`start`: posed first as its ragdoll's start says, as it loads)
		void UF_API rigRagdoll( uf::Object& root, const pod::Node& node, bool start = true );
		// its skinned, meshed nodes' joints a ragdoll from where they are (on), or their bodies gone and the joints the animation's again (off); as it
		// is already: left (its `graph.physics.ragdoll` set as it runs)
		void UF_API ragdoll( uf::Object& root, bool on );

		// what a scene has of its graphs on the GPU: its renderer scene made (the current scene's, a scene's, one's); let go with what the registry holds
		// (what holds them: a scene, a store of its own)
		void UF_API initialize();
		void UF_API initialize( uf::Object& scene );
		void UF_API initialize( uf::graph::Drawn& );
		void UF_API destroy();
		void UF_API destroy( uf::Component& holder );
		// every image that has its pixels, uploaded again as it was described (`desc`): after a restart, when the renderer's textures are gone with it (one still held is not given back); how many
		size_t UF_API reupload( uf::graph::Resources& );
		// a restart: what the storages and the drawables of every scene hold of the renderer is forgotten (lost, before it goes), then made again with the next (gained)
		size_t UF_API reading(); // what reloads asked to be read and has not arrived yet (a restart lets it arrive first)
		void UF_API lost();
		void UF_API gained();
		size_t UF_API readMeshesAgain( uf::Object& root ); // a saved graph's meshes read minified, read whole again for a renderer that does not draw them so (a swap); how many
		size_t UF_API readImagesAgain( uf::Object& root ); // its images read as the Dreamcast's layouts, read as themselves for a renderer that does not draw those (a swap); how many
		bool UF_API readFull( const pod::ImageTexture&, uf::Image& ); // the image itself of one held as the Dreamcast's layout of it (`full`), else false

		// read from its file, as what it is said to be says (its layers: set before); a model of that file its storage has built under what of that shapes it
		// is taken as it is, nothing of it read again (a share of each name it lists its own)
		void UF_API load( uf::graph::ImportContext&, const uf::stl::string& );
		// what reads a kind of graph file, by its name ("graph.json") or its extension ("bsp"): each importer its own, registered at static initialization; also
		// the asset loader of those files (read, then an instance of it staged for its entity: uf::graph::Staged)
		typedef std::function<void( uf::graph::ImportContext&, const uf::stl::string& filename )> reader_t;
		bool UF_API registerReader( const uf::stl::vector<uf::stl::string>& keys, const reader_t& read );
		// a kind of source that is edited as it is (the mapper's .geom), not only imported: a scene's one file keeps it beside its export, to be edited again
		void UF_API keepSource( const uf::stl::vector<uf::stl::string>& extensions );
		bool UF_API keptSource( const uf::stl::string& filename );

		// what an entity and those under it draw put in the storage as an instance of a model made of them, rooted on it (its nodes' entities: it and those
		// under it; `process`: entities made of them under it)
		uf::graph::Instance& UF_API convert( uf::Object&, bool process = false );
		// puts what an entity draws in the storage, given back with the entity
		bool UF_API attach( uf::Object& );
		// as an import starts: its importer's and its exporter's read from what it is said to be, what it says kept as it is imported
		void UF_API preprocess( uf::graph::ImportContext&, const uf::stl::string& filename = "" );
		void UF_API postprocess( uf::graph::ImportContext& ); // applies post-processing for format importing
		// the lightmap STs of its meshes that ask for them (its importer's `unwrap`, or a mesh's `meshes.<id>.unwrap`): each lightmap page's (its draws' auxID)
		// triangles, where they are in the world, laid out by uf::mesh::unwrap (its importer's `page` and `unwrapping`; a mesh's `lightmap scale` its texels a
		// unit to the rest's); how many pages
		size_t UF_API unwrap( uf::graph::ImportContext& );
		// what its import read into its store merged into the current scene's (its store let go); what one holder has of graphs merged into another's (under
		// the other's lock)
		void UF_API import( uf::graph::ImportContext& );
		void UF_API import( uf::Component& to, uf::Component& from );
		size_t UF_API releaseReplacedImages( uf::graph::Resources& to, uf::graph::Resources& from, size_t* shared = NULL );
		// an import written to disk as `exporter` says, at `filename`: where it was written
		uf::stl::string UF_API save( const uf::graph::ImportContext&, const uf::graph::Exporter& exporter, const uf::stl::string& filename );

		uf::stl::string UF_API print( const uf::graph::ImportContext& );
		uf::Serializer UF_API stats( const uf::graph::ImportContext& );
		void UF_API reload( uf::Object& root );
		void UF_API reload( uf::Object& root, const pod::Node& node );
		void UF_API reload();

		// what the current scene's registry has: a material's name and the material by its place (`map[key]` of a missing one: none)
		uf::stl::string UF_API getMaterialName( size_t id );
		pod::Material UF_API getMaterial( size_t id );
		// what a material is to walk on and hit ("default" when its graph does not say), and a sound of that surface for an event (stepleft, stepright, impactsoft,
		// impacthard, scrapesmooth, scraperough, bulletimpact, rolling, break, strain): one of its waves, not the one it gave last, with a volume and a pitch
		// in the ranges it says; the surface's, else the default's, else what sounds/surfaces.json says of either; a filename of "" when none has one (the
		// current scene's)
		struct Sound { uf::stl::string filename; float volume = 1.0f, pitch = 1.0f; };
		uf::stl::string UF_API surfaceOf( int32_t materialID );
		// what its minified meshes keep (`minify.normals`, octahedral, for what is lit by them rather than by its geometry's)
		inline uf::Mesh::Minify minifyOf( const Importer& importer ) {
			uf::Mesh::Minify options;
			options.normals = importer.minifyNormals;
			return options;
		}
		// a drawn mesh's collision model (its name in the storage), "" when it has none: a body of it is made of that
		uf::stl::string UF_API colliderOf( const Model&, const uf::stl::string& meshName );
		inline uf::stl::string colliderNameOf( const uf::stl::string& meshName ) { return meshName + "#collider"; }
		Sound UF_API soundOf( int32_t materialID, const uf::stl::string& event );
		// what moving bodies of graphs sound like by the physics' last collisions: each one its material's (a mesh's by the triangle it touched) impact as it
		// meets what it hits (hard or soft by how fast, as loud as that squared), and its scrape while it slides along it (rough or smooth by how fast, as
		// loud), from its entity; engine.audio.collisions says how fast
		void UF_API soundCollisions( pod::World& world );
		// material of a mesh's triangle (a BVH feature): its draw's, a storage place; -1 for none (a collision model has no draws)
		int32_t UF_API materialOf( const uf::graph::Resources&, const uf::Mesh& mesh, uint32_t feature );
	}
}

namespace uf {
	namespace lightmap {
		// (a texel's light: RGBE, uf::quant::encodeRGBE / decodeRGBE)
		float UF_API level( const pod::LightLayers&, int32_t id );
		// source light styles 1 to 12 (0 is steady), brightness at a time
		float UF_API preset( int32_t style, double seconds );
		// their letters, a tenth of a second each ('a' dark, 'm' as baked, 'z' twice and a half that; "": not one of them)
		const char* UF_API pattern( int32_t style );
		void UF_API composite( const pod::LightmapTile&, const pod::LightLayers&, uint8_t* out );
		// layers of the graph's atlases when saved: structure in its export's `lightLayers`, pixels in `blob`
		bool UF_API pack( const pod::LightLayers& lights, const uf::stl::vector<uf::stl::string>& imageKeys, uf::graph::Manifest::LightLayers& said, uf::stl::vector<uint8_t>& blob );
		bool UF_API unpack( const uf::graph::Manifest::LightLayers& said, const uf::stl::vector<uint8_t>& blob, const uf::stl::string& keyPrefix, pod::LightLayers& lights );
		// a baked page's texels no face drew (alpha 0: between charts, past a slanted edge) as the ones beside them that one did, `passes` texels out, so what
		// is drawn by a chart's edge is its own light
		void UF_API dilate( pod::Image& image, size_t passes );
	}
}

namespace pod {
	namespace payloads {
		struct QueueAnimationPayload {
			bool loop = true;
			float speed = 1.0f;
			uf::stl::string name = "";
		};
	}
}