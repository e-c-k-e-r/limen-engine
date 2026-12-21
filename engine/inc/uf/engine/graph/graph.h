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
		// a graph's source: its nodes, the import's description, the resource names it added and their file spans
		struct UF_API Model {
			// the source or export it was read from, not where its import wrote an export
			uf::stl::string uri = "";
			// the import's description, the lowest layer of the graph's; an export's carries the `graph` keys modules read
			std::shared_ptr<const uf::description::Description> imported;
			pod::Node root;
			uf::stl::vector<pod::Node> nodes;
			uf::stl::unordered_map<uint64_t, int32_t> nodeIds; // node index by description ID key, filled by uf::graph::describe

			// Render information
			uf::stl::vector<uf::stl::string> primitives;
			uf::stl::vector<uf::stl::string> meshes;
			// collision meshes, never drawn, each paired with a drawn mesh: uf::graph::colliderOf
			uf::stl::vector<uf::stl::string> colliders;

			uf::stl::vector<uf::stl::string> images;
			uf::stl::vector<uf::stl::string> materials;
			uf::stl::vector<uf::stl::string> textures;
			uf::stl::vector<uf::stl::string> samplers;

			// Animations
			uf::stl::vector<uf::stl::string> skins;
			uf::stl::vector<uf::stl::string> animations;
			// clips the importer plays on one skin each, Dark's creatures; played by uf::Animator's players
			struct Player {
				uf::stl::string name;
				int32_t skin = -1;
				float speed = 1.0f;
				bool loop = true;
			};
			uf::stl::vector<Player> players;

			// file spans by resource name, for streaming to read parts again
			struct Streams {
				uf::stl::unordered_map<uf::stl::string, pod::AnimationStream> animations;
				uf::stl::unordered_map<uf::stl::string, pod::SkinStream> skins;
				uf::stl::unordered_map<uf::stl::string, pod::MeshStream> meshes;
				uf::stl::unordered_map<uf::stl::string, pod::ImageStream> images;
				uf::stl::unordered_map<uf::stl::string, pod::BvhStream> bvhs;
			} streams;
			// what the importer holds to read parts again, a Source map's pakfile mount; freed with the model
			std::shared_ptr<void> source;
			// read from a saved graph: parts are read from their streams as needed; an import reads all of them up front
			bool saved = false;
			uf::stl::string key; // resource name prefix, the importer's `key`
			bool clockwise = true; // winding as imported, `renderer.invert`: the draws' front face when theirs is auto
			bool minified = false; // read whole again for a renderer that does not draw minified meshes
			int32_t world = -1; // worldspawn entry: the world mesh streaming keeps draw levels of
			// bakeable: drawn, no lightmap of its own or beside it; pages: highest auxID + 1; page: texels a side, the importer's `baking.resolution`
			struct { bool bakeable = true; uint32_t pages = 0; pod::Vector2ui page = {}; } lightmaps;
			// built: registry places assigned as its first instance enters, uf::graph::enter; uf::graph::load reuses it as is
			// tagged: unnamed resources such as ambient probes are filed under its builder's token, so it is not reused
			bool built = false, tagged = false;
			// in the registry's `shared.models` once built: other threads may read it, so it is never changed; uf::graph::ownModel copies it
			bool published = false;
		};

		// the scene holds its graphs' state as components of itself: uf::graph::ofCurrentScene, ofGraph; one lock for all, the registry's `mutex`

		// the registry: graph parts by name, each name's place the index the GPU sees; models list the names, uf::graph::release gives them back
		struct UF_API Resources {
			// each mesh's draws as the source has them, read by streaming; the renderer gets copies
			uf::stl::KeyMap<uf::stl::vector<pod::Primitive>> primitives;
			uf::stl::KeyMap<uf::Mesh> meshes; // bodies point at their mesh and BVH: components never move, nor do map nodes
			uf::stl::KeyMap<pod::ImageTexture> images{ false };
			uf::stl::KeyMap<pod::Material> materials;
			uf::stl::KeyMap<pod::Texture> textures;
			uf::stl::KeyMap<pod::TextureSampler> samplers; // only written to exports, never sent to the GPU
			uf::stl::KeyMap<pod::Skin> skins;
			uf::stl::KeyMap<pod::Animation> animations;
			uf::stl::KeyMap<pod::BVH> bvhs;

			// built models by share key, added as a first instance enters; uf::graph::load reuses them; not copied
			struct Shared {
				uf::stl::unordered_map<uf::stl::string, std::weak_ptr<const uf::graph::Model>> models;
				Shared() = default;
				Shared( const Shared& ) {}
				Shared& operator=( const Shared& ) { models.clear(); return *this; }
			} shared;

			// guards the scene's graph components: these, Drawn, Residency, Scenery, pod::LightLayers, pod::AmbientProbes, uf::sound::Surfaces,
			// uf::gi::SceneGrid; a released instance's hold checks `alive` against it; copies share it
			std::shared_ptr<std::mutex> mutex = std::make_shared<std::mutex>();
		};

		// the scene's graphs on the renderer side: a renderer scene, a mesh per key, keys to resubmit next tick; not copied
		struct UF_API Drawn {
			uf::renderer::SceneId scene = 0; // created by uf::graph::initialize, freed by destroy
			uf::stl::unordered_map<uf::stl::string, uf::renderer::MeshId> meshIds; // by key
			// keys to resubmit, uf::graph::touch; each draw's box, computed once its vertices are read
			uf::stl::unordered_set<uf::stl::string> touched;
			bool touchedAll = false;
			uf::stl::unordered_map<uf::stl::string, uf::stl::vector<pod::Instance::Bounds>> bounds;
			bool stale = false; // resubmit draws and the GI grid next tick
			bool shouldRebind = false; // an array was reallocated last tick: graphs are woken to rebind it
			Drawn() = default;
			Drawn( const Drawn& ) {}
			Drawn& operator=( const Drawn& ) { meshIds.clear(); touched.clear(); touchedAll = false; bounds.clear(); return *this; }
		};

		// which of the scene's graph meshes are in memory, see residency.h; not copied
		struct UF_API Residency {
			uf::stl::unordered_map<uf::stl::string, uint8_t> meshes; // by key, uf::graph::MeshState; absent: resident
			uf::stl::unordered_set<uf::renderer::ObjectId> wanted; // shown when their mesh is back
			size_t outstanding = 0; // reads requested by reloads not yet arrived; their last steps run on the main thread
			Residency() = default;
			Residency( const Residency& ) {}
			Residency& operator=( const Residency& ) { meshes.clear(); wanted.clear(); return *this; }
		};

		// a map's sky, `sky.image`, and distance fog, `light.fog.distance`, used where the scene sets none; set as an instance is created
		// the sky goes with its image, the fog with the graph whose token set it
		struct UF_API Scenery {
			uf::stl::string sky;
			struct { pod::Vector3f distance = {}, color = { 1, 1, 1 }; } fog;
			uint32_t fogOf = 0;
			static const uf::property::Table& properties();
		};

		// how a source is read and built, from its description as an import or read starts; the root keeps it under its `graph.*` binding
		// not exported; it shapes the shared model, uf::graph::load
		struct UF_API Importer {
			enum Unwrap : uint8_t { NONE, ALL, MESHES };
			uint8_t unwrap = MESHES; // `exporter.unwrap`: lightmap uvs for all meshes, none, or those with `meshes.<id>.unwrap`
			uf::stl::string unwrapper = ""; // `baking.unwrapper`: "xatlas" where built in, else the engine's
			pod::Vector2ui page = {}; // `baking.resolution`: lightmap page texels a side as laid out and baked; 0: 2048, xatlas picks its own
			struct { uint32_t padding = 0; float texelsPerUnit = 0; float angle = 45; } unwrapping; // `baking.unwrap`: uf::mesh::unwrap's
			// `baking.settings`: xatlas's
			struct { bool useInputMeshUvs = false; uint32_t maxIterations = 1, maxChartSize = 0, padding = 0; float texelsPerUnit = 0; bool bilinear = true, blockAlign = false, bruteForce = false, createImage = false, rotateChartsToAxis = true, rotateCharts = true; } xatlas;
			// `exporter.optimize`: meshopt, true or settings; `meshes.<id>.optimize` overrides per mesh
			struct { bool enabled = false; size_t level = SIZE_MAX; float simplify = 1.0f; bool print = false, indicesOnly = false, lods = false; } optimize;
			struct { bool windingOrder = true, normals = false, tangents = false; } sanitizer; // `sanitizer`, glTF
			// `grid`: cells along x, y, z for lightmaps, draws and regions, 0 none; and how meshes are cut by it
			struct { pod::Vector3ui size = { 0, 0, 0 }; float epsilon = FLT_EPSILON; bool print = false, clip = true, cleanup = true; } grid;
			// `debug.print`: glTF parts, stats and the node tree on load
			struct { bool images = false, samplers = false, textures = false, materials = false, meshes = false, skins = false, animations = false, lights = false, stats = false, tree = false; } print;
			bool parented = true; // `debug.parent node transforms`: meshes are laid out under their node's parents
			bool simple = false; // `debug.simple`: only the world keeps its mesh
			uf::stl::string key = ""; // `key`: resource name prefix, recorded on the model
			bool ownStore = false; // `storage.own`: its own resources, for icons and exports
			// `renderer`: glTF winding and x flip `invert`, recorded on the model; image flip, atlas, alpha mode over the materials', default filter
			// saved meshes are read as strips or minified where drawn so; `minify.normals` keeps octahedral normals
			bool invert = true, flipTextures = true, atlas = false;
			uf::stl::string alphaMode = "";
			uf::renderer::TextureFilter filter = uf::renderer::TextureFilter::LINEAR;
			bool strips = true, minified = true, minifyNormals = false;
			uf::property::Toggle lightmap = uf::property::Toggle::AUTO; // `lights.lightmap`: draw baked lightmaps, auto unless stale
			// `stream`: what a saved graph streams, auto: the renderer's choice, none without a radius; becomes its Streaming as it is read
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
			// `valve`: a model's lod, scale NAN: the game's, body group, skin, sequences: all or those named, a ragdoll's too; a map's chunk size
			struct { int32_t lod = 0; float scale = NAN; int32_t body = 0, skin = 0; bool animations = false; uf::stl::vector<uf::stl::string> sequences; uint32_t chunkTriangles = 4096; float chunkMetres = 32.0f; } valve;
			struct { bool idle = true; } dark; // `dark.creatures.idle`: creatures stand in their idle pose
			// per-part overrides of what the importer built, keyed by the part's index in the graph's list, stable for a source; NAN or empty: unchanged
			// textures by key or number, mask sources by name or number; meshes: unwrap, optimize, lightmap texel scale, grid; images: filter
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

			static const uf::property::Table& properties(); // keyed like `baking.unwrap.padding`
		};

		// on the root: what an instance streams, from a saved graph's importer `stream`, none for a source; world draw levels; outstanding reads
		struct UF_API Streaming {
			bool enabled = false; // meshes and BVHs
			bool textures = true;
			int32_t texturesPerReload = 0; // max textures a reload starts reading, the rest next time; 0 no limit
			bool detail = false; // images drawn only at a coarser lod get a halved texture, rebuilt when they come nearer
			int32_t detailPerReload = 16;
			bool animations = true;
			float every = 4.0f; // seconds between reloads
			// level of each world mesh draw in memory, uf::graph::setWorldDraws, empty until set; its hash and time at the last reload
			uf::stl::vector<int8_t> draws;
			size_t hash = 0;
			float lastUpdate = 0;

			// reads requested and not yet arrived: nothing is requested again meanwhile; other instances' do not block it
			size_t outstanding = 0;
			double outstandingSince = 0;
		};

		// on the root: the editor's node overrides by node ID, over the description; uf::graph::deltasOf finds the nearest
		struct UF_API Deltas {
			uf::stl::unordered_map<uf::stl::string, std::shared_ptr<const uf::description::Description>> nodes;
		};

		// one import's loader state, uf::graph::load and preprocess, until its instance enters the scene: uf::graph::enter
		struct UF_API ImportContext {
			// changed through uf::graph::ownModel, which copies a published one first
			std::shared_ptr<const Model> model = std::make_shared<Model>();
			// the registry share key, empty: not shared; taken: reused as built, taking a reference to its names as it enters
			uf::stl::string sharedAs = "";
			bool taken = false;
			uf::stl::string exported = ""; // where the import wrote its export, empty none
			// the entity's description layers at load, lowest first, over the import's own; uf::graph::layersOf, the root reads its current ones
			uf::stl::vector<std::shared_ptr<const uf::description::Description>> layers;
			uf::stl::string root = ""; // the entity file's folder: node description paths resolve against it
			uf::stl::string uri = ""; // the entity file's URI for it, the instance's uf::graph::Instance::uri
			// read from the description as the import starts, applied as it ends; the root keeps copies
			Importer importer;
			Exporter exporter;
			Streaming streams; // copied to the instance
			uf::asset::Read::container_t reads; // file reads requested, uf::asset::processIO
			// resource owner token for unnamed resources, 0 until asked; copied to the instance
			uint32_t token = 0;
			// components the import reads into instead of the scene's, such as uf::graph::Resources and pod::LightLayers; merged as the instance enters
			// kept by `storage.own` imports, icons, exports, tests, and by the instance; null: reads into the scene's
			std::shared_ptr<uf::Component> store;
			// the importer's description of the model, built into Model::imported, and of each node, turned into descriptions by uf::graph::describe
			// regions to list, `regions.list`, and node memberships by region id
			uf::description::Builder imported;
			uf::stl::deque<uf::description::Builder> nodes; // a deque so references stay valid as nodes are added
			uf::stl::unordered_set<int32_t> absolute; // nodes placed in world space, not under their parent
			uf::stl::vector<uf::region::Outline> regions;
			uf::stl::vector<std::pair<int32_t, int64_t>> in; // node, region id
			bool described = false;
			// atlases the importer built of its images, glTF's `renderer.atlas`; the atlas image is among the images
			uf::stl::KeyMap<uf::Atlas> atlases;
			ImportContext() = default;
			ImportContext( const ImportContext& ) = delete;
			ImportContext& operator=( const ImportContext& ) = delete;
		};

		// an instance of a model on its root, the entity whose description loads it: a scene for its map, a node's entity for its model, a converted entity
		// entities by node index, NULL when never created, despawned and destroyed, gone or skipped; despawned nodes by uf::graph::keyOf
		struct UF_API Instance {
			// changed through uf::graph::ownModel, which copies a published one first
			std::shared_ptr<const Model> model = std::make_shared<Model>();
			uf::stl::vector<uf::Object*> entities; // a detached entity stays its node's; `despawned` marks it out
			uf::stl::unordered_set<uint64_t> despawned; // recreated or reattached as their region returns
			uf::stl::unordered_set<uint64_t> gone; // removed by the game: never recreated, saved as gone
			// home: the scene or the import's own store `own`; alive: the registry lock, expired when home is gone and nothing is given back
			// token: resource owner token for unnamed resources, 0 until asked
			struct Hold {
				uf::Component* home = NULL;
				std::weak_ptr<std::mutex> alive;
				bool released = false;
				uint32_t token = 0;
				std::shared_ptr<uf::Component> own;
			} hold;
			uf::stl::string uri = ""; // the entity file's URI for it, not the export's; node IDs live under it, uf::description::idOf
			// uids of entities a despawn moved from under node entities to the root, destroyed with them by uf::graph::unload
			uf::stl::vector<size_t> survivors;
			// async work such as a reload's reads checks this to know the instance still exists; a reset replaces it
			std::shared_ptr<bool> lifetime = std::make_shared<bool>( true );
			uf::Object* entityOf( int32_t node ) const { return 0 <= node && (size_t) node < entities.size() ? entities[node] : NULL; }
		};
		// a node's entity: the root holding its Instance, the loader's own root while staged and the entity once entered, and its node there
		struct UF_API Part {
			uf::Object* root = NULL;
			int32_t node = -1;
			// detached topmost entity of a despawned node: the transform it was under, by address only since its owner may be gone when it returns
			const pod::Transform<>* under = NULL;
		};
		// a graph file loaded for an entity, outside the scene, handed to the main thread as uf::asset::Payload::product: the import and a detached root
		// holding the instance's root components and node entities; the entity takes them as it enters, uf::graph::enter; never entered, freed with the root
		struct UF_API Staged {
			uf::graph::ImportContext import;
			uf::Object* root = NULL;
			bool again = false; // its model was reused as built but its names were released before it entered: read again
			Staged() = default;
			Staged( const Staged& ) = delete;
			Staged& operator=( const Staged& ) = delete;
			~Staged();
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
		// the model to change, copied first when published since other threads may hold it; an import's, or an instance's on its root
		Model& UF_API ownModel( uf::graph::ImportContext& );
		Model& UF_API ownModel( uf::Object& root );
		const pod::Node* UF_API find( const Model&, int32_t index );
		const pod::Node* UF_API find( const Model&, const uf::stl::string& name );
		// NULL if the entity roots none; never creates one
		Instance* UF_API instanceOf( uf::Object& root );
		const Instance* UF_API instanceOf( const uf::Object& root );
		// an empty model when there is no instance
		const Model& UF_API modelOf( const uf::Object& root );
		// NULL if none; set as the entity is created and removed, along with its Part; the root itself has no Part
		uf::Object* UF_API entityOf( const uf::Object& root, int32_t node );
		void UF_API setEntity( uf::Object& root, int32_t node, uf::Object* );
		// from the entity's Part, with the instance's root
		const pod::Node* UF_API nodeOf( uf::Object& entity, uf::Object** root = NULL );
		// -1 if not this instance's
		int32_t UF_API nodeIn( const uf::Object& root, const uf::Object& entity );
		// a joint held at its entity's transform returns to the animation
		bool UF_API letGo( uf::Object& entity );
		// whether a joint's entity holds its bone where it was put
		bool UF_API holding( uf::Object& entity );
		// on the root, under node overrides pod::Drawable::Overrides, read as the instance is created; a change redraws; `skinned` gates the Animator
		struct UF_API DrawDefaults {
			enum FrontFace : uint8_t { AUTO, CW, CCW };
			uint8_t frontFace = AUTO; // auto: as the model's faces wind
			uf::renderer::Cull cull = uf::renderer::Cull::BACK;
			bool skinned = false;
			bool separate = false; // each mesh drawn alone, not instanced
			bool render = true; // false for icons
			// empty: the engine's or the backend's own
			struct {
				uf::stl::string vertex = "/graph/base//vert.spv"; // skinned. and instanced. are prefixed to vert as drawn
				uf::stl::string geometry = "";
				uf::stl::string fragment = ""; // empty: deferred's, or forward's when blended
				uf::stl::string depth = "/graph/depth/frag.spv"; // shadow map fragment shader
				uf::stl::string culling = "";
				uf::stl::string skinning = "/graph/skinning/skinning.comp.spv";
			} shaders;
			bool ambientFollow = false; // meshed nodes sample ambient light where they move
			bool drawArmature = false; // bones drawn by the entity's tick
			enum Changes : uint32_t { REDRAW = 1, SKIN = 2, WAKE = 4 }; // binding effects
			static const uf::property::Table& properties();
		};
		// on the root: how imported lights become light nodes, `graph.lights.*` and `graph.debug.static`, read as each is created
		struct UF_API LightDefaults {
			float scale = 1.0f; // imported light power
			bool shadows = true;
			float bias = NAN; // NAN: the light's own
			struct { float scale = 1.0f; bool shadows = true; uint32_t resolution = 2048; uf::stl::vector<float> cascades; } sun; // light_environment
			bool still = false; // the graph leaves its lights alone
			static const uf::property::Table& properties();
		};
		// `graph.player`: the player file spawned at info_player_start when the scene has none; empty: the scene's player.json, else stock; read once
		struct UF_API PlayerSpawn {
			uf::stl::string player = "";
			static const uf::property::Table& properties();
		};
		// defaults when the root has none; asking creates none
		const DrawDefaults& UF_API drawDefaultsOf( const uf::Object& root );
		const Streaming& UF_API streamsOf( const uf::Object& root );
		inline bool skinned( const uf::Object& root ) { return uf::graph::drawDefaultsOf( root ).skinned; }
		// description layers lowest first: the import's, then the entity's; an import's as requested, an instance's as the root has them now
		uf::stl::vector<const uf::description::Description*> UF_API layersOf( const uf::graph::ImportContext& );
		uf::stl::vector<const uf::description::Description*> UF_API layersOf( const uf::Object& root );
		// the importer and exporter tables at the entity's paths: `graph.renderer.strips`, `graph.exporter.pack`
		const uf::property::Table& UF_API importerTable();
		const uf::property::Table& UF_API exporterTable();
		// the entity's layers plus table changes since read: importer, draw and light defaults, baker, rig; what an export re-reads it with
		uf::stl::vector<std::shared_ptr<const uf::description::Description>> UF_API descriptionOf( uf::Object& );
		// the graph layers an entity of this description file would have, lowest first; empty if none
		uf::stl::vector<std::shared_ptr<const uf::description::Description>> UF_API descriptionOf( const uf::stl::string& file );

		// a node's deltas, `graph.nodes.<id>` by node ID, lowest first, the editor's uf::graph::Deltas last
		uf::stl::vector<std::shared_ptr<const uf::description::Description>> UF_API deltasOf( const uf::Object& root, int32_t node );
		// the description's override of a part by its index in the model's list; NULL if none
		const Importer::Material* UF_API materialDeltaOf( const uf::graph::ImportContext&, int32_t index );
		const Importer::Mesh* UF_API meshDeltaOf( const uf::graph::ImportContext&, int32_t index );
		const Importer::Image* UF_API imageDeltaOf( const uf::graph::ImportContext&, int32_t index );
		// "" if none: the importer's, a Source hammerid, a Dark object's, a glTF `extras.id`, l<index> a Source lump entry, s<index> a static prop
		// else n<index>; empty for a duplicate of an earlier node's
		uf::stl::string UF_API idOf( const Model&, int32_t index );
		// numeric ID for per-node state maps; nodes without one use n<index>
		uint64_t UF_API keyOf( const Model&, int32_t index );
		int32_t UF_API nodeOf( const Model&, uint64_t key ); // -1 if none
		// -1 for "" or no match
		int32_t UF_API nodeOf( const Model&, const uf::stl::string& id );
		// NAN or empty fields of the delta leave the material as it is
		void UF_API applyMaterial( pod::Material&, const Importer::Material& delta, const uf::graph::Resources& );
		// the importer's description of a node, or of the graph itself, whose keys are named under `graph`
		uf::description::Builder& UF_API builderOf( uf::graph::ImportContext&, const pod::Node& );
		uf::description::Builder& UF_API builderOf( uf::graph::ImportContext&, int32_t node );
		uf::description::Builder& UF_API builderOf( uf::graph::ImportContext& );
		// the import's own store, created on first ask
		uf::Component& UF_API storeOf( uf::graph::ImportContext& );
		// from the description, the builder's while importing; localOf: under its parent, placeOf: model space up to a node placed in world space
		const uf::stl::string& UF_API nameOf( const Model&, int32_t node );
		const uf::stl::string& UF_API nameOf( const uf::graph::ImportContext&, int32_t node );
		pod::Transform<> UF_API localOf( const Model&, int32_t node );
		pod::Transform<> UF_API localOf( const uf::graph::ImportContext&, int32_t node );
		pod::Matrix4f UF_API placeOf( const Model&, int32_t node );
		pod::Matrix4f UF_API placeOf( const uf::graph::ImportContext&, int32_t node );
		// a node's description from entity file keys in a source's JSON, a glTF node's extras: id, behaviors, imports, assets, region with id,
		// bounds or anchor and portals, region_in, `debug.parent node transforms`; the rest are properties
		void UF_API describeKeys( uf::graph::ImportContext&, int32_t node, ext::json::Value keys );
		// the importer's worldspawn: a static body of its mesh; its regions are the map's own, BSP clusters or Dark rooms
		void UF_API describeWorld( uf::graph::ImportContext&, const pod::Node& );

		// holds the scene's graph components, uf::graph::Resources and the rest: the current scene, else uf::Entity::null for the program's life
		// startup tests run before the first scene rely on the null holder
		uf::Component& UF_API currentHolder();
		// an import's store while it has one, an instance's hold home while it lives, else the current scene
		uf::Component& UF_API holderOf( const uf::graph::ImportContext& );
		uf::Component& UF_API holderOf( const uf::Object& root );
		// created on first ask
		template<typename T> T& ofCurrentScene() { return uf::graph::currentHolder().getComponent<T>(); }
		template<typename T> T& ofHolder( const uf::graph::ImportContext& import ) { return uf::graph::holderOf( import ).getComponent<T>(); }
		template<typename T> T& ofHolder( const uf::Object& root ) { return uf::graph::holderOf( root ).getComponent<T>(); }
		pod::AABB UF_API bounds( uf::Object& root, const pod::Matrix4f& into = uf::matrix::identity() ); // mesh nodes through their place then `into`; min over max when empty

		// rebuilds each mesh's draws per the current draw defaults and baker; returns how many
		size_t UF_API redraw( uf::Object& root );
		// builds `imported` and each node's description, releasing the builders
		void UF_API describe( uf::graph::ImportContext& );
		// builds the model once into the import's store, nothing of the scene's; a model reused from another import stays as built
		// then creates the instance on `root`: root components, node entities under it, not started; the loader's root is detached until its entity enters
		void UF_API process( uf::graph::ImportContext&, uf::Object& root );
		// reads a graph file and stages an instance; layers, folder and URI set beforehand; runs on the loader thread, writing nothing of the scene's
		// and reading the scene's registry under its lock
		void UF_API stage( uf::graph::Staged&, const uf::stl::string& filename );
		// a node and its subtree as entities under `parent`, skipping excluded nodes
		void UF_API process( uf::Object& root, int32_t, uf::Object& parent );
		// a node as an entity: its description under the instance's lights and its deltas, an anchor's under another node's entity, placed as they or the
		// root say; its Part is set through setEntity and uf::GraphNodeBehavior sets it up as it starts
		bool UF_API make( uf::Object& root, int32_t node, uf::Object& entity );
		// main thread: merges a processed import into the scene's registry, or its own store, reusing a model built meanwhile; uploads images, places parts,
		// publishes the model, sets the hold; false and nothing done when the model was reused but its names have been released
		bool UF_API place( uf::graph::ImportContext&, uf::Object& root );
		// main thread, one step: places the staged instance, moves its root components and node entities onto the entity, applies sky, fog, surface sounds,
		// skeleton and static grid, then starts it: node entities, the player at its spawn if the scene has none, ragdolls, draws and bodies
		// false: nothing staged, or `again`
		bool UF_API enter( uf::Object& root, uf::graph::Staged& );
		// takes the instance off its root, as its asset is read again: releases its resources, removes node entities, despawn survivors and root components
		// the root's other children stay, a scene's player and other files
		void UF_API unload( uf::Object& root );
		// resource owner token for unnamed resources, created on first ask, never 0
		uint32_t UF_API tokenOf( uf::Object& root );
		uint32_t UF_API tokenOf( uf::graph::ImportContext& );
		// the entity's drawable object, 0 if none or released
		uf::renderer::ObjectId UF_API objectOf( const uf::Object* );
		inline uf::renderer::ObjectId objectOf( const uf::Object& root, int32_t node ) { return uf::graph::objectOf( uf::graph::entityOf( root, node ) ); }
		inline bool hasObject( const uf::Object& root, int32_t node ) { return uf::graph::objectOf( root, node ) != 0; }
		// releases what an instance added to the registry, leaving holes so the rest does not move
		bool UF_API release( uf::graph::Instance& );
		// one node's object and static grid slices
		bool UF_API release( uf::Object& root, const pod::Node& );
		// on uf::Object::queueDeletion: the instance it roots, and its node
		bool UF_API release( uf::Object& );

		// resubmits a key's draws next tick; all keys, or an instance's
		void UF_API touch( uf::graph::Drawn&, const uf::stl::string& key );
		void UF_API touch( uf::graph::Drawn& );
		void UF_API touch( uf::Object& root );
		// registry locked: sends touched draws, materials and textures; sendImages sends images by kind in texture index order, with the sky's cube slot
		// from the scene, else the map's `scenery`
		void UF_API sendDraws( uf::graph::Drawn&, uf::graph::Resources& );
		void UF_API sendImages( const uf::graph::Drawn&, uf::graph::Resources&, const uf::graph::Scenery& );
		// wakes the current scene's graphs so they rebind a reallocated array
		void UF_API wakeGraphs();

		// the root's own tick: a streaming reload every `every` seconds; animation runs in the scene's phase, uf::animator::tick
		void UF_API update( uf::Object& root );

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
		// light style level: 1 as baked, 0 off; atlases rebuilt next tick; on a holder, else the current scene
		void UF_API setLightLevel( uf::Component& holder, int32_t id, float level );
		void UF_API setLightLevel( int32_t id, float level );
		float UF_API lightLevel( int32_t id );
		// world-axis ambient cube in the platform's form: floats for shaders, RGBE on the Dreamcast; ambientOf false: none
		void UF_API setAmbient( pod::Instance::Object& object, const pod::Vector3f cube[6] );
		bool UF_API ambientOf( const pod::Instance::Object& object, pod::Vector3f cube[6] );
		bool UF_API packAmbientProbes( const pod::AmbientProbes& probes, uf::stl::vector<uint8_t>& blob, uint32_t owner = 0 );
		bool UF_API unpackAmbientProbes( const uf::stl::vector<uint8_t>& blob, pod::AmbientProbes& probes, uint32_t owner = 0 );
		// a graph cache's materials, `count` in `bytes`; older 80-byte caches read as far as they go, the rest default
		uf::stl::vector<pod::Material> UF_API unpackMaterials( const uint8_t* data, size_t bytes, size_t count );

		// a material asset: a pack or folder laid out as one, or a bare image used as albedo
		// material.bin is the in-memory pod::Material, its texture indices only marking which slots have an image; each slot an image beside it,
		// albedo.png, normal.png, ..., its Dreamcast variant `<slot>.dtex.png`, with pack.json giving each dtex format
		// texture slots, not the cubemap which is the place's: name, `<name>.png` in an asset, and field
		struct MaterialTexture { const char* name; int32_t pod::Material::* index; };
		const uf::stl::vector<MaterialTexture>& UF_API materialTextures();
		// mask effects and the pod::Material::Mask field naming their source: none, mask.r to mask.a, albedo.a, normal.a
		struct MaterialMask { const char* name; int32_t pod::Material::* from; };
		const uf::stl::vector<MaterialMask>& UF_API materialMasks(); // blend, tint, reflection, glow
		const char* UF_API maskName( int32_t from );
		int32_t UF_API maskFrom( const uf::stl::string& name ); // -1: unknown name
		struct UF_API MaterialSlot {
			uf::stl::string slot, filename, dtex, dtexFormat;
			int32_t pod::Material::* index = NULL; // the material field holding this slot's texture
		};
		bool UF_API readMaterial( const uf::stl::string& path, pod::Material& material, uf::stl::vector<MaterialSlot>& slots );
		// adds a material asset's slot images and textures to an import under `<path>#<slot>`, so other users share them, and points the indices at them
		// images are read through the import's reads, uf::asset::processIO; false when it cannot be read
		bool UF_API linkMaterial( uf::graph::ImportContext&, const uf::stl::string& path, pod::Material& material );
		// `path` a .pack; images by slot: albedo, normal, emissive, occlusion, metallicRoughness, transmission
		// `size`: metres per texture repeat, pack.json's `size`, written only when not 1
		bool UF_API writeMaterial( const uf::stl::string& path, const pod::Material& material, const uf::stl::vector<std::pair<uf::stl::string, const uf::Image*>>& images, const pod::Vector2f& size = { 1, 1 } );
		// metres per texture repeat along u and v from pack.json's `size`, a number or [ u, v ]; 1 if unset or a bare image
		pod::Vector2f UF_API materialSize( const uf::stl::string& path );
		// Dreamcast form: 64 px ARGB4444, lightmaps 128 px RGB565 tone-mapped from RGBE; false: no converter in this build
		bool UF_API dtexOf( const uf::Image& image, const uf::stl::string& name, uf::stl::vector<uint8_t>& out, uf::stl::string& format );
		uf::stl::string UF_API dtexFormatOf( const uf::Image& image, const uf::stl::string& name );
		// rewrites a pack's material.bin from the material, keeping its images
		bool UF_API rewriteMaterial( const uf::stl::string& path, const pod::Material& material );

		// an entity's graph assets, from its file's folder; not packs or graph caches
		uf::stl::vector<uf::stl::string> UF_API sourcesOf( uf::Object& entity );
		// an entity's assets that are exports: `<name>/graph.json` folders or `<name>.pack` packs
		uf::stl::vector<uf::stl::string> UF_API exportsOf( uf::Object& entity );
		// re-imports a source into its own resources and exports it to uf::asset::exportOf's path, unless `exporter.path` or `exporter.into` set it
		// returns what was written, "" if nothing
		uf::stl::string UF_API exportFrom( const uf::stl::string& source, const uf::stl::vector<std::shared_ptr<const uf::description::Description>>& layers, uf::graph::Exporter exporter );
		// gives a mover the ambient light of its place once it is `step` metres from where it last sampled
		bool UF_API followAmbient( const pod::AmbientProbes& probes, const pod::Vector3f& position, pod::Vector3f& at, bool& valid, pod::Instance::Object& object, float step = 0.5f );
		// probes from baked lightmaps, Dark's way: each surface's light half a metre off it, added to its probe cell on the cube sides facing it
		// a side nothing faced gets the cell's mean
		struct UF_API AmbientBake {
			struct Cell { pod::Vector3f at = {}; float weight = 0.0f; pod::Vector3f side[6] = {}; float sides[6] = {}; };
			float cell = 4.0f; // probe grid cell size
			uf::stl::unordered_map<uint64_t, Cell> cells;
			void add( const pod::Vector3f& middle, const pod::Vector3f& normal, float area, const pod::Vector3f& light );
			size_t into( pod::AmbientProbes& probes, uint32_t owner = 0 ) const; // how many
		};
		// from an instance's lightmapped surfaces where they are now, each draw's st into layer `auxID`; returns how many probes
		size_t UF_API ambientFromLightmaps( uf::Object& root, const uf::stl::vector<uf::Image>& layers, pod::AmbientProbes&, uint32_t owner = 0 );
		uf::stl::string UF_API probesOf( const uf::stl::string& file ); // `<file>.probes` beside it; an export's source's, beside the export
		// the instance's file, Instance::uri, else the model's: what lives beside it and is named after it, shaders, lightmaps, probes, GI cache, ragdoll hulls
		uf::stl::string UF_API fileOf( const uf::graph::ImportContext& );
		uf::stl::string UF_API fileOf( const uf::Object& root );
		// lightmap page pattern with %i, relative to the file's folder: `baking.output`, else `./lightmap.<file name>.%i.png` so models sharing a folder
		// don't collide
		uf::stl::string UF_API lightmapsOf( const uf::graph::ImportContext& );
		uf::stl::string UF_API lightmapsOf( const uf::Object& root );
		size_t UF_API bakeAmbient( uf::Object& root, const uf::stl::vector<uf::Image>& layers ); // probes from RGBE lightmaps, written and applied; how many
		size_t UF_API bakeAmbient( uf::Object& root ); // from the lightmaps written beside it
		size_t UF_API readAmbient( uf::graph::ImportContext& ); // reads baked probes beside it when it has none, exports carry their own; how many
		// rebuilds atlases whose lights changed into their images, registry locked; how many
		size_t UF_API updateLightmaps( pod::LightLayers&, uf::graph::Resources&, bool upload = true );
		void UF_API override( uf::Object& root );
		void UF_API animate( uf::Object& root, const uf::stl::string&, float = 1, bool = true );

		uf::stl::vector<pod::Bone> UF_API collectBones( uf::Object& root, const pod::Node& node );
		uf::stl::vector<pod::OBB> UF_API obbFromSkin( uf::Object& root, const pod::Node& node );
		// gives a skinned meshed node's joints bodies; `start`: posed first in the ragdoll's start animation, on load
		void UF_API rigRagdoll( uf::Object& root, const pod::Node& node, bool start = true );
		// on: ragdolls the skinned meshed nodes from their current pose; off: removes the bodies and returns the joints to the animation
		// no change when already so; set through `graph.physics.ragdoll`
		void UF_API ragdoll( uf::Object& root, bool on );

		// creates the renderer scene for the current scene, a scene, or a Drawn; destroy frees it with the registry's holdings, for a scene or own store
		void UF_API initialize();
		void UF_API initialize( uf::Object& scene );
		void UF_API initialize( uf::graph::Drawn& );
		void UF_API destroy();
		void UF_API destroy( uf::Component& holder );
		// after a renderer restart: uploads every image with pixels again per its `desc`; ones still held are not released; how many
		size_t UF_API reupload( uf::graph::Resources& );
		// renderer restart: lost forgets every scene's renderer handles before it goes, gained recreates them after
		size_t UF_API reading(); // reload reads not yet arrived; a restart waits for them
		void UF_API lost();
		void UF_API gained();
		size_t UF_API readMeshesAgain( uf::Object& root ); // minified meshes read whole for a renderer that does not draw them so; how many
		size_t UF_API readImagesAgain( uf::Object& root ); // Dreamcast-layout images read plain for a renderer that does not draw those; how many
		bool UF_API readFull( const pod::ImageTexture&, uf::Image& ); // the plain image behind a Dreamcast-layout one, from `full`; else false

		// reads a file into the import's own store per its layers, set beforehand; a model of that file already built with the same shaping settings is
		// reused without reading, taking a reference to each name as it enters
		void UF_API load( uf::graph::ImportContext&, const uf::stl::string& );
		// graph file readers by name, "graph.json", or extension, "bsp", registered at static initialization; also the asset loader for those files,
		// staging an instance for its entity: uf::graph::Staged
		typedef std::function<void( uf::graph::ImportContext&, const uf::stl::string& filename )> reader_t;
		bool UF_API registerReader( const uf::stl::vector<uf::stl::string>& keys, const reader_t& read );
		// sources edited as they are, the mapper's .geom: a scene's one file keeps them beside its export
		void UF_API keepSource( const uf::stl::vector<uf::stl::string>& extensions );
		bool UF_API keepsSource( const uf::stl::string& filename );

		// adds what an entity and its descendants draw to the registry as an instance of a model built from them, rooted on it
		// `process`: also creates node entities under it
		uf::graph::Instance& UF_API convert( uf::Object&, bool process = false );
		// adds what an entity draws to the registry, released with the entity
		bool UF_API attach( uf::Object& );
		// as an import starts: reads the importer and exporter from its layers, which the import keeps
		void UF_API preprocess( uf::graph::ImportContext&, const uf::stl::string& filename = "" );
		void UF_API postprocess( uf::graph::ImportContext& ); // applies post-processing for format importing
		// lightmap STs for meshes with the importer's `unwrap` or `meshes.<id>.unwrap`: each page's triangles, by draw auxID, in world space, laid out by
		// uf::mesh::unwrap with the importer's `page` and `unwrapping`; a mesh's `lightmap scale` scales its texel density; returns how many pages
		size_t UF_API unwrap( uf::graph::ImportContext& );
		// merges the import's store into the current scene's and frees it; or one holder's graph components into another's, under the other's lock
		void UF_API import( uf::graph::ImportContext& );
		void UF_API import( uf::Component& to, uf::Component& from );
		size_t UF_API releaseReplacedImages( uf::graph::Resources& to, uf::graph::Resources& from, size_t* shared = NULL );
		// writes the import at `filename` per `exporter`; returns where it was written
		uf::stl::string UF_API save( const uf::graph::ImportContext&, const uf::graph::Exporter& exporter, const uf::stl::string& filename );

		uf::stl::string UF_API print( const uf::graph::ImportContext& );
		uf::Serializer UF_API stats( const uf::graph::ImportContext& );
		void UF_API reload( uf::Object& root );
		void UF_API reload( uf::Object& root, const pod::Node& node );
		void UF_API reload();

		// the current scene's registry: a material's name and material by place; a missing key gives an empty one
		uf::stl::string UF_API getMaterialName( size_t id );
		pod::Material UF_API getMaterial( size_t id );
		// a material's surface, "default" when its graph sets none; soundOf picks one of the surface's waves for an event, not the last one picked, with volume
		// and pitch in its ranges: stepleft, stepright, impactsoft, impacthard, scrapesmooth, scraperough, bulletimpact, rolling, break, strain
		// falls back to the default surface, then sounds/surfaces.json; filename "" when none has one; the current scene's
		struct Sound { uf::stl::string filename; float volume = 1.0f, pitch = 1.0f; };
		uf::stl::string UF_API surfaceOf( int32_t materialID );
		// `minify.normals` keeps octahedral normals for meshes lit by them
		inline uf::Mesh::Minify minifyOf( const Importer& importer ) {
			uf::Mesh::Minify options;
			options.normals = importer.minifyNormals;
			return options;
		}
		// the resource name of a drawn mesh's collision model, "" if none; its body is built from that
		uf::stl::string UF_API colliderOf( const Model&, const uf::stl::string& meshName );
		inline uf::stl::string colliderNameOf( const uf::stl::string& meshName ) { return meshName + "#collider"; }
		Sound UF_API soundOf( int32_t materialID, const uf::stl::string& event );
		// sounds for moving graph bodies from the physics' last collisions, by material, a mesh's by the triangle touched: an impact on contact, hard or soft
		// by speed and as loud as its square, and a scrape while sliding, rough or smooth by speed; engine.audio.collisions sets the speeds
		void UF_API soundCollisions( pod::World& world );
		// the material of a BVH feature's triangle, a registry place from its draw; -1 for none, collision models have no draws
		int32_t UF_API materialOf( const uf::graph::Resources&, const uf::Mesh& mesh, uint32_t feature );
	}
}

namespace uf {
	namespace lightmap {
		// texels are RGBE: uf::quant::encodeRGBE, decodeRGBE
		float UF_API level( const pod::LightLayers&, int32_t id );
		// source light styles 1 to 12, 0 is steady: brightness at a time
		float UF_API preset( int32_t style, double seconds );
		// a letter per tenth of a second: 'a' dark, 'm' as baked, 'z' two and a half times that; "" not a preset
		const char* UF_API pattern( int32_t style );
		void UF_API composite( const pod::LightmapTile&, const pod::LightLayers&, uint8_t* out );
		// saved atlas layers: structure in the export's `lightLayers`, pixels in `blob`
		bool UF_API pack( const pod::LightLayers& lights, const uf::stl::vector<uf::stl::string>& imageKeys, uf::graph::Manifest::LightLayers& layout, uf::stl::vector<uint8_t>& blob );
		bool UF_API unpack( const uf::graph::Manifest::LightLayers& layout, const uf::stl::vector<uint8_t>& blob, const uf::stl::string& keyPrefix, pod::LightLayers& lights );
		// fills texels no face drew, alpha 0 between charts or past slanted edges, from drawn neighbours `passes` texels out, so chart edges sample their own light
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