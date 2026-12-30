#pragma once

#include <limen/utils/image/atlas.h>
#include <limen/engine/object/object.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/mesh/mesh.h>
#include <limen/utils/renderer/renderer.h>
#include <limen/utils/renderer/scene.h>
#include <limen/engine/drawable/drawable.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/memory/unordered_set.h>
#include <limen/utils/memory/deque.h>
#include <limen/utils/memory/key_map.h>
#include <limen/utils/memory/queue.h>
#include <limen/engine/property/property.h>
#include <limen/engine/description/description.h>
#include <limen/engine/graph/exporter.h>
#include <limen/engine/graph/manifest.h>
#include <limen/engine/region/region.h>
#include <limen/engine/sound/sound.h>

#include <cfloat>
#include <queue>
#include <memory>

#define LIMEN_GRAPH_VARYING_MESH 1
#define LIMEN_GRAPH_INDIRECT_DRAW 1

#include "pod.inl"
#include "mesh.inl"
#include "lightmap.inl"
#include "ambient.inl"
#include "reflection.inl"

namespace limen {
	namespace physics {
		class World;
	}
}

namespace limen {
	namespace graph {
		// a graph's source: its nodes, the import's description, the resource names it added and their file spans
		struct LIMEN_API Model {
			// the source or export it was read from, not where its import wrote an export
			limen::stl::string uri = "";
			// the import's description, the lowest layer of the graph's; an export's carries the `graph` keys modules read
			std::shared_ptr<const limen::description::Description> imported;
			pod::Node root;
			limen::stl::vector<pod::Node> nodes;
			// owns each node's description: Node::description points into this
			limen::stl::vector<std::shared_ptr<const limen::description::Description>> descriptions;
			limen::stl::unordered_map<uint64_t, int32_t> nodeIds; // node index by description ID key, filled by limen::graph::describe

			// Render information: a mesh's draws are the registry's `primitives` under its name
			limen::stl::vector<limen::stl::string> meshes;
			// collision meshes, never drawn, each paired with a drawn mesh: limen::graph::colliderOf
			limen::stl::vector<limen::stl::string> colliders;

			limen::stl::vector<limen::stl::string> images;
			limen::stl::vector<limen::stl::string> materials;
			limen::stl::vector<limen::stl::string> textures;

			// Animations
			limen::stl::vector<limen::stl::string> skins;
			limen::stl::vector<limen::stl::string> animations;
			// by node, set as it is built: a bone, made an entity only while something is on it, limen::animator::bonesOf
			limen::stl::vector<uint8_t> bones;
			// clips the importer plays on one skin each, Dark's creatures; played by limen::Animator's players
			struct Player {
				limen::stl::string name;
				int32_t skin = -1;
				float speed = 1.0f;
				float time = 0.0f; // start, seconds: Dark's per-creature phase
				bool loop = true;
			};
			limen::stl::vector<Player> players;

			// file spans by resource name, for streaming to read parts again
			struct Streams {
				limen::stl::unordered_map<limen::stl::string, pod::AnimationStream> animations;
				limen::stl::unordered_map<limen::stl::string, pod::SkinStream> skins;
				limen::stl::unordered_map<limen::stl::string, pod::MeshStream> meshes;
				limen::stl::unordered_map<limen::stl::string, pod::ImageStream> images;
				limen::stl::unordered_map<limen::stl::string, pod::BvhStream> bvhs;
			} streams;
			// what the importer holds to read parts again, a Source map's pakfile mount; freed with the model
			std::shared_ptr<void> source;
			// read from a saved graph: parts are read from their streams as needed; an import reads all of them up front
			bool saved = false;
			limen::stl::string key; // resource name prefix, the importer's `key`
			bool clockwise = true; // winding as imported, `renderer.invert`: the draws' front face when theirs is auto
			bool minified = false; // read whole again for a renderer that does not draw minified meshes
			int32_t world = -1; // worldspawn entry: the world mesh streaming keeps draw levels of
			// bakeable: drawn, no lightmap of its own or beside it; pages: highest auxID + 1; page: texels a side, the importer's `baking.resolution`
			struct { bool bakeable = true; uint32_t pages = 0; pod::Vector2ui page = {}; } lightmaps;
			// built: registry places assigned as its first instance enters, limen::graph::enter; limen::graph::load reuses it as is
			// tagged: unnamed resources such as ambient probes are filed under its builder's token, so it is not reused
			bool built = false, tagged = false;
			// in the registry's `shared.models` once built: other threads may read it, so it is never changed; limen::graph::ownModel copies it
			bool published = false;
		};

		// the scene holds its graphs' state as components of itself: limen::graph::ofCurrentScene, ofGraph; one lock for all, the registry's `mutex`

		// the registry: graph parts by name, each name's place the index the GPU sees; models list the names, limen::graph::release gives them back
		struct LIMEN_API Resources {
			// each mesh's draws as the source has them, read by streaming; the renderer gets copies
			limen::stl::KeyMap<limen::stl::vector<pod::Primitive>> primitives;
			limen::stl::KeyMap<limen::Mesh> meshes; // bodies point at their mesh and BVH: components never move, nor do map nodes
			limen::stl::KeyMap<pod::ImageTexture> images{ false };
			limen::stl::KeyMap<pod::Material> materials;
			limen::stl::KeyMap<pod::Texture> textures;
			limen::stl::KeyMap<pod::Skin> skins;
			limen::stl::KeyMap<pod::Animation> animations;
			limen::stl::KeyMap<pod::BVH> bvhs;

			// built models by share key, added as a first instance enters; limen::graph::load reuses them; not copied
			struct Shared {
				limen::stl::unordered_map<limen::stl::string, std::weak_ptr<const limen::graph::Model>> models;
				Shared() = default;
				Shared( const Shared& ) {}
				Shared& operator=( const Shared& ) { models.clear(); return *this; }
			} shared;

			// guards the scene's graph components: these, Drawn, Residency, Scenery, pod::LightLayers, pod::AmbientProbes, pod::ReflectionProbes, limen::sound::Surfaces,
			// limen::gi::SceneGrid; a released instance's hold checks `alive` against it; copies share it
			std::shared_ptr<std::mutex> mutex = std::make_shared<std::mutex>();
		};

		// the scene's graphs on the renderer side: a renderer scene, a mesh per key and how it is drawn, keys to resubmit next tick; not copied
		struct LIMEN_API Drawn {
			limen::renderer::SceneId scene = 0; // created by limen::graph::initialize, freed by destroy
			limen::stl::unordered_map<limen::stl::string, limen::renderer::MeshId> meshIds; // by key
			// by key: the renderer draws a mesh one way, its first drawer's, until redrawn; kept across a restart
			limen::stl::unordered_map<limen::stl::string, limen::renderer::DrawState> states;
			// keys to resubmit, limen::graph::touch; each draw's box, computed once its vertices are read
			limen::stl::unordered_set<limen::stl::string> touched;
			bool touchedAll = false;
			limen::stl::unordered_map<limen::stl::string, limen::stl::vector<pod::Instance::Bounds>> bounds;
			bool stale = false; // resubmit draws and the GI grid next tick
			Drawn() = default;
			Drawn( const Drawn& ) {}
			Drawn& operator=( const Drawn& ) { meshIds.clear(); states.clear(); touched.clear(); touchedAll = false; bounds.clear(); return *this; }
		};

		// which of the scene's graph meshes are in memory, see residency.h; not copied
		struct LIMEN_API Residency {
			limen::stl::unordered_map<limen::stl::string, uint8_t> meshes; // by key, limen::graph::MeshState; absent: resident
			size_t outstanding = 0; // reads requested by reloads not yet arrived; their last steps run on the main thread
			Residency() = default;
			Residency( const Residency& ) {}
			Residency& operator=( const Residency& ) { meshes.clear(); return *this; }
		};

		// a map's sky, `sky.image`, and distance fog, `light.fog.distance`, used where the scene sets none; set as an instance is created
		// the sky goes with its image, the fog with the graph whose token set it
		struct LIMEN_API Scenery {
			limen::stl::string sky;
			struct { pod::Vector3f distance = {}, color = { 1, 1, 1 }; } fog;
			uint32_t fogOf = 0;
			pod::Vector3f ambient = { NAN, NAN, NAN }; // `sky.ambient`, a map's sky's light, over the scene's `light.ambient` while it is in; unset: the scene's
			uint32_t ambientOf = 0;
			bool bounced = true; // its lightmaps hold bounced light; false: the GI adds the still world's over them
			uint32_t bouncedOf = 0;
			static const limen::property::Table& properties();
		};

		// how a source is read and built, from its description as an import or read starts; the root keeps it under its `graph.*` binding
		// not exported; it shapes the shared model, limen::graph::load
		struct LIMEN_API Importer {
			enum Unwrap : uint8_t { NONE, ALL, MESHES };
			uint8_t unwrap = MESHES; // `exporter.unwrap`: lightmap uvs for all meshes, none, or those with `meshes.<id>.unwrap`
			limen::stl::string unwrapper = ""; // `baking.unwrapper`: "xatlas" where built in, else the engine's
			pod::Vector2ui page = {}; // `baking.resolution`: lightmap page texels a side as laid out and baked; 0: PAGE, xatlas picks its own
			static constexpr uint32_t PAGE = 2048; // the engine unwrapper's page when none is set, and an export's
			struct { uint32_t padding = 0; float texelsPerUnit = 0; float angle = 45; } unwrapping; // `baking.unwrap`: limen::mesh::unwrap's
			// `baking.settings`: xatlas's
			struct { bool useInputMeshUvs = false; uint32_t maxIterations = 1, maxChartSize = 0, padding = 0; float texelsPerUnit = 0; bool bilinear = true, blockAlign = false, bruteForce = false, createImage = false, rotateChartsToAxis = true, rotateCharts = true; } xatlas;
			// `exporter.optimize`: meshopt, true or settings; `meshes.<id>.optimize` overrides per mesh
			struct { bool enabled = false; size_t level = SIZE_MAX; float simplify = 1.0f; bool print = false, indicesOnly = false, lods = false; } optimize;
			struct { bool windingOrder = true, normals = false, tangents = false; } sanitizer; // `sanitizer`, glTF
			// `grid`: cells along x, y, z for lightmaps, draws and regions, 0 none; and how meshes are cut by it
			struct { pod::Vector3ui size = { 0, 0, 0 }; float epsilon = FLT_EPSILON; bool print = false, clip = true, cleanup = true; } grid;
			// `debug.print`: glTF parts and the node tree on load
			struct { bool images = false, textures = false, materials = false, meshes = false, skins = false, animations = false, lights = false, tree = false; } print;
			bool parented = true; // `debug.parent node transforms`: meshes are laid out under their node's parents
			bool simple = false; // `debug.simple`: only the world keeps its mesh
			limen::stl::string key = ""; // `key`: resource name prefix, recorded on the model
			bool ownStore = false; // `storage.own`: its own resources, for icons and exports
			// `renderer`: glTF winding and x flip `invert`, recorded on the model; image flip, atlas, alpha mode over the materials', a filter over the images'
			// saved meshes are read as strips or minified where drawn so; `minify.normals` keeps octahedral normals
			bool invert = true, flipTextures = true, atlas = false;
			limen::stl::string alphaMode = "";
			uint8_t filter = 0xFF; // limen::renderer::TextureFilter over each image's own (a glTF sampler's); 0xFF: its own, else linear
			bool strips = true, minified = true, minifyNormals = false;
			limen::property::Toggle lightmap = limen::property::Toggle::AUTO; // `lights.lightmap`: draw baked lightmaps, auto unless stale
			// `stream`: what a saved graph streams, auto: the renderer's choice, none without a radius; becomes its Streaming as it is read
			struct {
				limen::property::Toggle enabled = limen::property::Toggle::AUTO;
				bool textures = true;
				int32_t texturesPerReload = 0;
				bool detail = false;
				int32_t detailPerReload = 16;
				bool animations = true;
				float radius = 50.0f;
				float every = 1.0f;
			} stream;
			// (an importer's own settings are its own table: limen/engine/graph/importer.h)
			// per-part overrides of what the importer built, keyed by the part's index in the graph's list, stable for a source; NAN or empty: unchanged
			// textures by key or number, mask sources by name or number; meshes: unwrap, optimize, lightmap texel scale, grid; images: filter
			struct Material {
				pod::Vector4f base = { NAN, NAN, NAN, NAN }, emissive = { NAN, NAN, NAN, NAN };
				pod::Vector3f absorption = { NAN, NAN, NAN };
				float metallic = NAN, roughness = NAN, occlusion = NAN, alphaCutoff = NAN, transmission = NAN, ior = NAN, thickness = NAN, detailScale = NAN, detailFactor = NAN;
				limen::stl::string albedo, normal, emissiveTexture, occlusionTexture, metallicRoughness, transmissionTexture, mask, blendAlbedo, blendNormal, detail;
				limen::stl::string blend, tint, reflection, glow, alpha;
				static const limen::property::Table& properties();
			};
			struct Mesh {
				bool unwrap = false;
				struct { limen::property::Toggle enabled = limen::property::Toggle::AUTO; uint64_t level = SIZE_MAX; float simplify = 1.0f; bool print = false, indicesOnly = false, lods = false; } optimize;
				float lightmapScale = 1.0f;
				struct { pod::Vector3ui size = {}; float epsilon = NAN; limen::property::Toggle print = limen::property::Toggle::AUTO, clip = limen::property::Toggle::AUTO, cleanup = limen::property::Toggle::AUTO; } grid;
				static const limen::property::Table& properties();
			};
			struct Image { uint8_t filter = 0xFF; static const limen::property::Table& properties(); };
			struct {
				limen::stl::unordered_map<limen::stl::string, Material> materials;
				limen::stl::unordered_map<limen::stl::string, Mesh> meshes;
				limen::stl::unordered_map<limen::stl::string, Image> images;
			} parts;

			static const limen::property::Table& properties(); // keyed like `baking.unwrap.padding`
		};

		// on the root: what an instance streams, from a saved graph's importer `stream`, none for a source; world draw levels; outstanding reads
		struct LIMEN_API Streaming {
			bool enabled = false; // meshes and BVHs
			bool textures = true;
			int32_t texturesPerReload = 0; // max textures a reload starts reading, the rest next time; 0 no limit
			bool detail = false; // images drawn only at a coarser lod get a halved texture, rebuilt when they come nearer
			int32_t detailPerReload = 16;
			bool animations = true;
			float every = 1.0f; // seconds between reloads, as the importer's `stream.every`
			// level of each world mesh draw in memory, limen::graph::setWorldDraws, empty until set; its hash and time at the last reload
			limen::stl::vector<int8_t> draws;
			size_t hash = 0;
			float lastUpdate = 0;

			// reads requested and not yet arrived: nothing is requested again meanwhile; other instances' do not block it
			size_t outstanding = 0;
			double outstandingSince = 0;
		};

		// one import's loader state, limen::graph::load and preprocess, until its instance enters the scene: limen::graph::enter
		struct LIMEN_API ImportContext {
			// changed through limen::graph::ownModel, which copies a published one first
			std::shared_ptr<const Model> model = std::make_shared<Model>();
			// the registry share key, empty: not shared; taken: reused as built, taking a reference to its names as it enters
			limen::stl::string sharedAs = "";
			bool taken = false;
			// its meshes the scene had already as it entered, kept as the scene has them (their primitives in its places, their buffers as uploaded): not
			// placed again
			limen::stl::vector<limen::stl::string> kept;
			limen::stl::string exported = ""; // where the import wrote its export, empty none
			// the entity's description layers at load, lowest first, over the import's own; limen::graph::layersOf, the root reads its current ones
			limen::stl::vector<std::shared_ptr<const limen::description::Description>> layers;
			limen::stl::string root = ""; // the entity file's folder: node description paths resolve against it
			limen::stl::string uri = ""; // the entity file's URI for it, the instance's limen::graph::Instance::uri
			bool sceneLightmaps = true; // the scene's `light.lightmaps` as the load was asked for, limen::asset::Payload's: the loader reads no scene
			// read from the description as the import starts, applied as it ends; the root keeps copies
			Importer importer;
			Exporter exporter;
			Streaming streams; // copied to the instance
			limen::asset::Read::container_t reads; // file reads requested, limen::asset::processIO
			// resource owner token for unnamed resources, 0 until asked; copied to the instance
			uint32_t token = 0;
			// components the import reads into instead of the scene's, such as limen::graph::Resources and pod::LightLayers; merged as the instance enters
			// kept by `storage.own` imports, icons, exports, tests, and by the instance; null: reads into the scene's
			std::shared_ptr<limen::Component> store;
			// the importer's description of the model, built into Model::imported, and of each node, turned into descriptions by limen::graph::describe
			// regions to list, `regions.list`, and node memberships by region id
			limen::description::Builder imported;
			limen::stl::deque<limen::description::Builder> nodes; // a deque so references stay valid as nodes are added
			limen::stl::unordered_set<int32_t> absolute; // nodes placed in world space, not under their parent
			limen::stl::vector<limen::region::Outline> regions;
			limen::stl::vector<std::pair<int32_t, int64_t>> in; // node, region id
			// atlases the importer built of its images, glTF's `renderer.atlas`; the atlas image is among the images
			limen::stl::KeyMap<pod::Atlas> atlases;
			ImportContext() = default;
			ImportContext( const ImportContext& ) = delete;
			ImportContext& operator=( const ImportContext& ) = delete;
		};

		// an instance of a model on its root, the entity whose description loads it: a scene for its map, a node's entity for its model, a converted entity
		// entities by node index, NULL when never created, despawned and destroyed, gone or skipped; despawned nodes by limen::graph::keyOf
		struct LIMEN_API Instance {
			// changed through limen::graph::ownModel, which copies a published one first
			std::shared_ptr<const Model> model = std::make_shared<Model>();
			limen::stl::vector<limen::Object*> entities; // a detached entity stays its node's; `despawned` marks it out
			limen::stl::unordered_set<uint64_t> despawned; // recreated or reattached as their region returns
			limen::stl::unordered_set<uint64_t> gone; // removed by the game: never recreated, saved as gone
			// home: the scene or the import's own store `own`; alive: the registry lock, expired when home is gone and nothing is given back
			// token: resource owner token for unnamed resources, 0 until asked
			struct Hold {
				limen::Component* home = NULL;
				std::weak_ptr<std::mutex> alive;
				bool released = false;
				uint32_t token = 0;
				std::shared_ptr<limen::Component> own;
			} hold;
			limen::stl::string uri = ""; // the entity file's URI for it, not the export's; node IDs live under it, limen::description::idOf
			// uids of entities a despawn moved from under node entities to the root, destroyed with them by limen::graph::unload
			limen::stl::vector<size_t> survivors;
			limen::stl::vector<limen::stl::string> hulls; // ragdoll hull meshes it holds in Resources::meshes, given back with it
			// async work such as a reload's reads checks this to know the instance still exists; a reset replaces it
			std::shared_ptr<bool> lifetime = std::make_shared<bool>( true );
			// what its node entities were described from where it took another read's build that is not alike (limen::graph::place); none: `model`
			std::shared_ptr<const Model> described;
			limen::Object* entityOf( int32_t node ) const { return 0 <= node && (size_t) node < entities.size() ? entities[node] : NULL; }
		};
		// what the game removed of an instance (its `gone`), kept on its root by limen::graph::unload for the instance its asset is read again as
		struct LIMEN_API Removed {
			limen::stl::string uri; // the instance's
			limen::stl::unordered_set<uint64_t> gone;
		};
		// a node's entity: the root holding its Instance, the loader's own root while staged and the entity once entered, and its node there
		struct LIMEN_API Part {
			limen::Object* root = NULL;
			int32_t node = -1;
			// detached topmost entity of a despawned node: the transform it was under, by address only since its owner may be gone when it returns
			const pod::Transform<>* under = NULL;
		};
		// a graph file loaded for an entity, outside the scene, handed to the main thread as limen::asset::Payload::product: the import and a detached root
		// holding the instance's root components and node entities; the entity takes them as it enters, limen::graph::enter; never entered, freed with the root
		struct LIMEN_API Staged {
			limen::graph::ImportContext import;
			limen::Object* root = NULL;
			bool again = false; // its model was reused as built but its names were released before it entered: read again
			Staged() = default;
			Staged( const Staged& ) = delete;
			Staged& operator=( const Staged& ) = delete;
			~Staged();
		};
	}
}

namespace limen {
	namespace graph {
		// the model to change, copied first when published since other threads may hold it; an import's, or an instance's on its root
		Model& LIMEN_API ownModel( limen::graph::ImportContext& );
		Model& LIMEN_API ownModel( limen::Object& root );
		const pod::Node* LIMEN_API find( const Model&, int32_t index );
		const pod::Node* LIMEN_API find( const Model&, const limen::stl::string& name );
		// NULL if the entity roots none; never creates one
		Instance* LIMEN_API instanceOf( limen::Object& root );
		const Instance* LIMEN_API instanceOf( const limen::Object& root );
		// an empty model when there is no instance
		const Model& LIMEN_API modelOf( const limen::Object& root );
		// NULL if none; set as the entity is created and removed, along with its Part; the root itself has no Part
		limen::Object* LIMEN_API entityOf( const limen::Object& root, int32_t node );
		void LIMEN_API setEntity( limen::Object& root, int32_t node, limen::Object* );
		// from the entity's Part, with the instance's root
		const pod::Node* LIMEN_API nodeOf( limen::Object& entity, limen::Object** root = NULL );
		// -1 if not this instance's
		int32_t LIMEN_API nodeIn( const limen::Object& root, const limen::Object& entity );
		// on the root, under node overrides pod::Drawable::Overrides, read as the instance is created; a change redraws; `skinned` gates the Animator
		struct LIMEN_API DrawDefaults {
			enum FrontFace : uint8_t { AUTO, CW, CCW };
			uint8_t frontFace = AUTO; // auto: as the model's faces wind
			limen::renderer::Cull cull = limen::renderer::Cull::BACK;
			bool skinned = false;
			bool separate = false; // each mesh drawn alone, not instanced
			bool render = true; // false for icons
			float view = 0.0f; // a view model (an item in the player's hand, limen::ItemBehavior's view): drawn from the eye over everything, this field of view (degrees up and down); 0 none
			// empty: the engine's or the backend's own
			struct {
				limen::stl::string vertex = "/graph/base//vert.spv"; // skinned. and instanced. are prefixed to vert as drawn
				limen::stl::string geometry = "";
				limen::stl::string fragment = ""; // empty: deferred's, or forward's when blended
				limen::stl::string depth = "/graph/depth/frag.spv"; // shadow map fragment shader
				limen::stl::string culling = "";
				limen::stl::string skinning = "/graph/skinning/skinning.comp.spv";
			} shaders;
			bool ambientFollow = false; // meshed nodes sample ambient light where they move
			bool drawArmature = false; // bones drawn by the entity's tick
			enum Changes : uint32_t { REDRAW = 1, SKIN = 2, WAKE = 4, FOLLOW = 8 }; // binding effects
			static const limen::property::Table& properties();
		};
		// on the root: how imported lights become light nodes, `graph.lights.*` and `graph.debug.static`, read from its layers at load as each is made;
		// load-only: not set by name after load nor recorded
		struct LIMEN_API LightDefaults {
			float scale = 1.0f; // imported light power
			bool shadows = true;
			float bias = NAN; // NAN: the light's own
			struct { float scale = 1.0f; bool shadows = true; uint32_t resolution = 2048; limen::stl::vector<float> cascades; } sun; // light_environment
			bool still = false; // the graph leaves its lights alone
			static const limen::property::Table& properties();
		};
		// `graph.player`: the player file spawned at info_player_start when the scene has none; empty: the scene's player.json, else stock; read once
		struct LIMEN_API PlayerSpawn {
			limen::stl::string player = "";
			static const limen::property::Table& properties();
		};
		// defaults when the root has none; asking creates none
		const DrawDefaults& LIMEN_API drawDefaultsOf( const limen::Object& root );
		const Streaming& LIMEN_API streamsOf( const limen::Object& root );
		inline bool skinned( const limen::Object& root ) { return limen::graph::drawDefaultsOf( root ).skinned; }
		// description layers lowest first: the import's, then the entity's; an import's as requested, an instance's as the root has them now
		limen::stl::vector<const limen::description::Description*> LIMEN_API layersOf( const limen::graph::ImportContext& );
		limen::stl::vector<const limen::description::Description*> LIMEN_API layersOf( const limen::Object& root );
		// the importer and exporter tables at the entity's paths: `graph.renderer.strips`, `graph.exporter.pack`
		const limen::property::Table& LIMEN_API importerTable();
		const limen::property::Table& LIMEN_API exporterTable();
		// the entity's layers plus table changes since read: importer, draw and light defaults, baker, rig; what an export re-reads it with
		limen::stl::vector<std::shared_ptr<const limen::description::Description>> LIMEN_API descriptionOf( limen::Object& );
		// the graph layers an entity of this description file would have, lowest first; empty if none
		limen::stl::vector<std::shared_ptr<const limen::description::Description>> LIMEN_API descriptionOf( const limen::stl::string& file );

		// a node's deltas, `graph.nodes.<id>` by node ID along its root's layers, lowest first; from a WHOLE one (the editor's) on, the ones under it left out
		limen::stl::vector<std::shared_ptr<const limen::description::Description>> LIMEN_API deltasOf( const limen::Object& root, int32_t node );
		// the description's override of a part by its index in the model's list; NULL if none
		const Importer::Material* LIMEN_API materialDeltaOf( const limen::graph::ImportContext&, int32_t index );
		const Importer::Mesh* LIMEN_API meshDeltaOf( const limen::graph::ImportContext&, int32_t index );
		const Importer::Image* LIMEN_API imageDeltaOf( const limen::graph::ImportContext&, int32_t index );
		// "" if none: the importer's, a Source hammerid, a Dark object's, a glTF `extras.id`, l<index> a Source lump entry, s<index> a static prop
		// else n<index>; empty for a duplicate of an earlier node's
		limen::stl::string LIMEN_API idOf( const Model&, int32_t index );
		// numeric ID for per-node state maps; nodes without one use n<index>
		uint64_t LIMEN_API keyOf( const Model&, int32_t index );
		int32_t LIMEN_API nodeOf( const Model&, uint64_t key ); // -1 if none
		// -1 for "" or no match
		int32_t LIMEN_API nodeOf( const Model&, const limen::stl::string& id );
		// NAN or empty fields of the delta leave the material as it is
		void LIMEN_API applyMaterial( pod::Material&, const Importer::Material& delta, const limen::graph::Resources& );
		// the importer's description of a node, or of the graph itself, whose keys are named under `graph`
		limen::description::Builder& LIMEN_API builderOf( limen::graph::ImportContext&, const pod::Node& );
		limen::description::Builder& LIMEN_API builderOf( limen::graph::ImportContext&, int32_t node );
		limen::description::Builder& LIMEN_API builderOf( limen::graph::ImportContext& );
		// the import's own store, created on first ask
		limen::Component& LIMEN_API storeOf( limen::graph::ImportContext& );
		// from the description, the builder's while importing; localOf: under its parent, placeOf: model space up to a node placed in world space
		const limen::stl::string& LIMEN_API nameOf( const Model&, int32_t node );
		const limen::stl::string& LIMEN_API nameOf( const limen::graph::ImportContext&, int32_t node );
		pod::Transform<> LIMEN_API localOf( const Model&, int32_t node );
		pod::Transform<> LIMEN_API localOf( const limen::graph::ImportContext&, int32_t node );
		pod::Matrix4f LIMEN_API placeOf( const Model&, int32_t node );
		pod::Matrix4f LIMEN_API placeOf( const limen::graph::ImportContext&, int32_t node );
		// a node's description from entity file keys in a source's JSON, a glTF node's extras: id, behaviors, imports, assets, region with id,
		// bounds or anchor and portals, region_in, `debug.parent node transforms`; the rest are properties
		void LIMEN_API describeKeys( limen::graph::ImportContext&, int32_t node, ext::json::Value keys );
		// the importer's worldspawn: a static body of its mesh; its regions are the map's own, BSP clusters or Dark rooms
		void LIMEN_API describeWorld( limen::graph::ImportContext&, const pod::Node& );

		// holds the scene's graph components, limen::graph::Resources and the rest: the current scene, else limen::Entity::null for the program's life
		// startup tests run before the first scene rely on the null holder
		limen::Component& LIMEN_API currentHolder();
		// an import's store while it has one, an instance's hold home while it lives, else the current scene
		limen::Component& LIMEN_API holderOf( const limen::graph::ImportContext& );
		limen::Component& LIMEN_API holderOf( const limen::Object& root );
		// created on first ask
		template<typename T> T& ofCurrentScene() { return limen::graph::currentHolder().getComponent<T>(); }
		template<typename T> T& ofHolder( const limen::graph::ImportContext& import ) { return limen::graph::holderOf( import ).getComponent<T>(); }
		template<typename T> T& ofHolder( const limen::Object& root ) { return limen::graph::holderOf( root ).getComponent<T>(); }
		pod::AABB LIMEN_API bounds( limen::Object& root, const pod::Matrix4f& into = limen::matrix::identity() ); // mesh nodes through their place then `into`; min over max when empty

		// rebuilds each mesh's draws per the current draw defaults and baker; returns how many
		size_t LIMEN_API redraw( limen::Object& root );
		// each meshed node's object lit by where it moves or not, as its body, skin and `graph.ambient.follow` say; how many
		size_t LIMEN_API updateFollowing( limen::Object& root );
		// builds `imported` and each node's description, releasing the builders
		void LIMEN_API describe( limen::graph::ImportContext& );
		// builds the model once into the import's store, nothing of the scene's; a model reused from another import stays as built
		// then creates the instance on `root`: root components, node entities under it, not started; the loader's root is detached until its entity enters
		void LIMEN_API instantiate( limen::graph::ImportContext&, limen::Object& root );
		// reads a graph file and stages an instance; layers, folder and URI set beforehand; runs on the loader thread, writing nothing of the scene's
		// and reading the scene's registry under its lock
		void LIMEN_API stage( limen::graph::Staged&, const limen::stl::string& filename );
		// a node and its subtree as entities under `parent`, skipping excluded nodes; each made by limen::graph::make
		void LIMEN_API makeSubtree( limen::Object& root, int32_t node, limen::Object& parent );
		// a node as an entity: its description under the instance's lights and its deltas, an anchor's under another node's entity, placed as they or the
		// root say; its Part is set through setEntity and limen::GraphNodeBehavior sets it up as it starts
		bool LIMEN_API make( limen::Object& root, int32_t node, limen::Object& entity );
		// main thread: merges a processed import into the scene's registry, or its own store, reusing a model built meanwhile; uploads images, places parts,
		// publishes the model, sets the hold; false and nothing done when the model was reused but its names have been released
		bool LIMEN_API place( limen::graph::ImportContext&, limen::Object& root );
		// main thread, one step: places the staged instance, moves its root components and node entities onto the entity, applies sky, fog, surface sounds,
		// skeleton and static grid, then starts it: node entities, the player at its spawn if it is the scene's own and the scene has none, ragdolls, draws and bodies
		// false: nothing staged, or `again`
		bool LIMEN_API enter( limen::Object& root, limen::graph::Staged& );
		// takes the instance off its root, as its asset is read again: releases its resources, removes node entities, despawn survivors and root components
		// the root's other children stay, a scene's player and other files
		void LIMEN_API unload( limen::Object& root );
		// resource owner token for unnamed resources, created on first ask, never 0
		uint32_t LIMEN_API tokenOf( limen::Object& root );
		uint32_t LIMEN_API tokenOf( limen::graph::ImportContext& );
		// the entity's drawable object, 0 if none or released
		limen::renderer::ObjectId LIMEN_API objectOf( const limen::Object* );
		inline limen::renderer::ObjectId objectOf( const limen::Object& root, int32_t node ) { return limen::graph::objectOf( limen::graph::entityOf( root, node ) ); }
		inline bool hasObject( const limen::Object& root, int32_t node ) { return limen::graph::objectOf( root, node ) != 0; }
		// releases what an instance added to the registry, leaving holes so the rest does not move
		bool LIMEN_API release( limen::graph::Instance& );
		// one node's object and static grid slices
		bool LIMEN_API release( limen::Object& root, const pod::Node& );
		// on limen::Object::queueDeletion: the instance it roots, and its node
		bool LIMEN_API release( limen::Object& );

		// resubmits a key's draws next tick; all keys, or an instance's
		void LIMEN_API touch( limen::graph::Drawn&, const limen::stl::string& key );
		void LIMEN_API touch( limen::graph::Drawn& );
		void LIMEN_API touch( limen::Object& root );
		// registry locked: sends touched draws, materials and textures; sendImages sends images by kind in texture index order, with the sky's cube slot
		// from the scene, else the map's `scenery`
		void LIMEN_API sendDraws( limen::graph::Drawn&, limen::graph::Resources& );
		struct LIMEN_API ImageFeeds;
		void LIMEN_API sendImages( const limen::graph::Drawn&, limen::graph::Resources&, const limen::graph::Scenery&, const limen::graph::ImageFeeds* feeds = NULL );

		// the root's own tick: a streaming reload every `every` seconds; animation runs in the scene's phase, limen::animator::tick
		void LIMEN_API update( limen::Object& root );

		// light style level: 1 as baked, 0 off; atlases rebuilt next tick; on a holder, else the current scene
		void LIMEN_API setLightLevel( limen::Component& holder, int32_t id, float level );
		void LIMEN_API setLightLevel( int32_t id, float level );
		float LIMEN_API lightLevel( int32_t id );
		// world-axis ambient cube in the platform's form: floats for shaders, RGBE on the Dreamcast; ambientOf false: none
		void LIMEN_API setAmbient( pod::Instance::Object& object, const pod::Vector3f cube[6] );
		bool LIMEN_API ambientOf( const pod::Instance::Object& object, pod::Vector3f cube[6] );
		bool LIMEN_API packAmbientProbes( const pod::AmbientProbes& probes, limen::stl::vector<uint8_t>& blob, uint32_t owner = 0 );
		bool LIMEN_API unpackAmbientProbes( const limen::stl::vector<uint8_t>& blob, pod::AmbientProbes& probes, uint32_t owner = 0 );
		// a graph cache's materials, `count` in `bytes`; older 80-byte caches read as far as they go, the rest default
		limen::stl::vector<pod::Material> LIMEN_API unpackMaterials( const uint8_t* data, size_t bytes, size_t count );

		// a material asset: a pack or folder laid out as one, or a bare image used as albedo
		// material.bin is the in-memory pod::Material, its texture indices only marking which slots have an image; each slot an image beside it,
		// albedo.png, normal.png, ..., its Dreamcast variant `<slot>.dtex.png`, with pack.json giving each dtex format
		// texture slots, not the cubemap which is the place's: name, `<name>.png` in an asset, and field
		struct MaterialTexture { const char* name; int32_t pod::Material::* index; limen::renderer::TextureUsage usage; }; // usage: COLOR drawn as a colour, DATA only read
		const limen::stl::vector<MaterialTexture>& LIMEN_API materialTextures();
		// mask effects and the pod::Material::Mask field naming their source: none, mask.r to mask.a, albedo.a, normal.a
		struct MaterialMask { const char* name; int32_t pod::Material::* from; };
		const limen::stl::vector<MaterialMask>& LIMEN_API materialMasks(); // blend, tint, reflection, glow
		const char* LIMEN_API maskName( int32_t from );
		int32_t LIMEN_API maskFrom( const limen::stl::string& name ); // -1: unknown name
		struct LIMEN_API MaterialSlot {
			limen::stl::string slot, filename, dtex, dtexFormat;
			int32_t pod::Material::* index = NULL; // the material field holding this slot's texture
		};
		bool LIMEN_API readMaterial( const limen::stl::string& path, pod::Material& material, limen::stl::vector<MaterialSlot>& slots );
		// adds a material asset's slot images and textures to an import under `<path>#<slot>`, so other users share them, and points the indices at them
		// images are read through the import's reads, limen::asset::processIO; false when it cannot be read
		bool LIMEN_API linkMaterial( limen::graph::ImportContext&, const limen::stl::string& path, pod::Material& material );
		// `path` a .pack; images by slot: albedo, normal, emissive, occlusion, metallicRoughness, transmission
		// `size`: metres per texture repeat, pack.json's `size`, written only when not 1
		bool LIMEN_API writeMaterial( const limen::stl::string& path, const pod::Material& material, const limen::stl::vector<std::pair<limen::stl::string, const pod::Image*>>& images, const pod::Vector2f& size = { 1, 1 } );
		// metres per texture repeat along u and v from pack.json's `size`, a number or [ u, v ]; 1 if unset or a bare image
		pod::Vector2f LIMEN_API materialSize( const limen::stl::string& path );
		// Dreamcast form: 64 px ARGB4444, lightmaps 128 px RGB565 tone-mapped from RGBE; false: no converter in this build
		bool LIMEN_API dtexOf( const pod::Image& image, const limen::stl::string& name, limen::stl::vector<uint8_t>& out, limen::stl::string& format );
		limen::stl::string LIMEN_API dtexFormatOf( const pod::Image& image, const limen::stl::string& name );
		// rewrites a pack's material.bin from the material, keeping its images
		bool LIMEN_API rewriteMaterial( const limen::stl::string& path, const pod::Material& material );

		// an entity's graph assets, from its file's folder; not packs or graph caches
		limen::stl::vector<limen::stl::string> LIMEN_API sourcesOf( limen::Object& entity );
		// an entity's assets that are exports: `<name>/graph.json` folders or `<name>.pack` packs
		limen::stl::vector<limen::stl::string> LIMEN_API exportsOf( limen::Object& entity );
		// re-imports a source into its own resources and exports it to limen::asset::exportOf's path, unless `exporter.path` or `exporter.into` set it
		// returns what was written, "" if nothing
		limen::stl::string LIMEN_API exportFrom( const limen::stl::string& source, const limen::stl::vector<std::shared_ptr<const limen::description::Description>>& layers, limen::graph::Exporter exporter );
		// gives a mover the ambient light of its place once it is `step` metres from where it last sampled
		bool LIMEN_API followAmbient( const pod::AmbientProbes& probes, const pod::Vector3f& position, pod::Vector3f& at, bool& valid, pod::Instance::Object& object, float step = 0.5f );
		// a cube eased a step toward another, `rate` of the way a second over `dt` (Source's r_lightinterp); true while it is not there yet
		bool LIMEN_API easeAmbient( pod::Vector3f now[6], const pod::Vector3f to[6], float rate, float dt );
		// ... the cube of its place (`cube`), not given: true once there is a new one (eased into by its caller)
		bool LIMEN_API followAmbient( const pod::AmbientProbes& probes, const pod::Vector3f& position, pod::Vector3f& at, bool& valid, pod::Vector3f cube[6], float step = 0.5f );
		// probes from baked lightmaps, Dark's way: each surface's light half a metre off it, added to its probe cell on the cube sides facing it
		// a side nothing faced gets the cell's mean
		struct LIMEN_API AmbientBake {
			struct Cell { pod::Vector3f at = {}; float weight = 0.0f; pod::Vector3f side[6] = {}; float sides[6] = {}; };
			float cell = 4.0f; // probe grid cell size
			limen::stl::unordered_map<uint64_t, Cell> cells;
			void add( const pod::Vector3f& middle, const pod::Vector3f& normal, float area, const pod::Vector3f& light );
			size_t into( pod::AmbientProbes& probes, uint32_t owner = 0 ) const; // how many
		};
		// from an instance's lightmapped surfaces where they are now, each draw's st into layer `auxID`; returns how many probes
		size_t LIMEN_API ambientFromLightmaps( limen::Object& root, const limen::stl::vector<pod::Image>& layers, pod::AmbientProbes&, uint32_t owner = 0 );
		limen::stl::string LIMEN_API probesOf( const limen::stl::string& file ); // `<file>.probes` beside it; an export's source's, beside the export
		// the instance's file, Instance::uri, else the model's: what lives beside it and is named after it, shaders, lightmaps, probes, GI cache, ragdoll hulls
		limen::stl::string LIMEN_API fileOf( const limen::graph::ImportContext& );
		limen::stl::string LIMEN_API fileOf( const limen::Object& root );
		// lightmap page pattern with %i, relative to the file's folder: `baking.output`, else `./lightmap.<file name>.%i.png` so models sharing a folder
		// don't collide
		limen::stl::string LIMEN_API lightmapsOf( const limen::graph::ImportContext& );
		limen::stl::string LIMEN_API lightmapsOf( const limen::Object& root );
		limen::stl::string LIMEN_API lightmapsOf( const limen::Object& root, const limen::stl::string& file ); // as read from `file`, an export of it
		size_t LIMEN_API bakeAmbient( limen::Object& root, const limen::stl::vector<pod::Image>& layers ); // probes from RGBE lightmaps, written and applied; how many
		size_t LIMEN_API bakeAmbient( limen::Object& root ); // from the lightmaps written beside it
		size_t LIMEN_API readAmbient( limen::graph::ImportContext& ); // reads baked probes beside it when it has none, exports carry their own; how many
		// rebuilds atlases whose lights changed into their images, registry locked; how many
		size_t LIMEN_API updateLightmaps( pod::LightLayers&, limen::graph::Resources&, bool upload = true );

		// creates the renderer scene for a scene or a Drawn; destroy frees it with the registry's holdings, for a scene or own store
		void LIMEN_API initialize( limen::Object& scene );
		void LIMEN_API initialize( limen::graph::Drawn& );
		void LIMEN_API destroy( limen::Component& holder );
		// after a renderer restart: uploads every image with pixels again per its `desc`; ones still held are not released; how many
		size_t LIMEN_API reupload( limen::graph::Resources& );
		// each flat image's usage as the materials sample it (materialTextures: COLOR from any's colour slot, DATA from their other slots alone; one none
		// names, a lightmap, COLOR), one drawn already whose usage changed made again at it; how many were made again
		size_t LIMEN_API useImages( limen::graph::Resources& );
		// renderer restart: lost forgets every scene's renderer handles before it goes, gained recreates them after
		size_t LIMEN_API reading(); // reload reads not yet arrived; a restart waits for them
		void LIMEN_API lost();
		void LIMEN_API gained();
		size_t LIMEN_API readMeshesAgain( limen::Object& root ); // minified meshes read whole for a renderer that does not draw them so; how many
		size_t LIMEN_API readImagesAgain( limen::Object& root ); // Dreamcast-layout images read plain for a renderer that does not draw those; how many
		bool LIMEN_API readFull( const pod::ImageTexture&, pod::Image& ); // the plain image behind a Dreamcast-layout one, from `full`; else false

		// reads a file into the import's own store per its layers, set beforehand; a model of that file already built with the same shaping settings is
		// reused without reading, taking a reference to each name as it enters
		void LIMEN_API load( limen::graph::ImportContext&, const limen::stl::string& );
		// graph file readers by name, "graph.json", or extension, "bsp", registered at static initialization; also the asset loader for those files,
		// staging an instance for its entity: limen::graph::Staged
		typedef std::function<void( limen::graph::ImportContext&, const limen::stl::string& filename )> reader_t;
		bool LIMEN_API registerReader( const limen::stl::vector<limen::stl::string>& keys, const reader_t& read );
		bool LIMEN_API unregisterReader( const limen::stl::vector<limen::stl::string>& keys );
		// whether a model file is a ragdoll by its own physics, several solids joined at its bones (a Source model's .phy), asked of its format
		// without reading the model: a spawn of it is a ragdoll (`graph.physics.ragdoll`), else a prop; false for a format that registered none
		typedef std::function<bool( const limen::stl::string& filename )> ragdoll_t;
		bool LIMEN_API registerRagdoll( const limen::stl::vector<limen::stl::string>& extensions, const ragdoll_t& );
		bool LIMEN_API unregisterRagdoll( const limen::stl::vector<limen::stl::string>& extensions );
		bool LIMEN_API ragdoll( const limen::stl::string& model );

		// adds what an entity and its descendants draw to the registry as an instance of a model built from them, rooted on it
		limen::graph::Instance& LIMEN_API convert( limen::Object& );
		// adds what an entity draws to the registry, released with the entity
		bool LIMEN_API attach( limen::Object& );
		// as an import starts: reads the importer and exporter from its layers, which the import keeps
		void LIMEN_API preprocess( limen::graph::ImportContext&, const limen::stl::string& filename = "" );
		void LIMEN_API postprocess( limen::graph::ImportContext& ); // applies post-processing for format importing
		// lightmap STs for meshes with the importer's `unwrap` or `meshes.<id>.unwrap`: each page's triangles, by draw auxID, in world space, laid out by
		// limen::mesh::unwrap with the importer's `page` and `unwrapping`; a mesh's `lightmap scale` scales its texel density; returns how many pages
		size_t LIMEN_API unwrap( limen::graph::ImportContext& );
		// merges the import's store into the current scene's and frees it; or one holder's graph components into another's, under the other's lock
		void LIMEN_API import( limen::graph::ImportContext& );
		void LIMEN_API import( limen::Component& to, limen::Component& from, limen::stl::vector<limen::stl::string>* kept = NULL ); // (`kept`: the meshes `to` had)
		size_t LIMEN_API releaseReplacedImages( limen::graph::Resources& to, limen::graph::Resources& from, size_t* shared = NULL );
		// writes the import at `filename` per `exporter`; returns where it was written
		limen::stl::string LIMEN_API save( const limen::graph::ImportContext&, const limen::graph::Exporter& exporter, const limen::stl::string& filename );

		limen::stl::string LIMEN_API print( const limen::graph::ImportContext& );
		void LIMEN_API reload( limen::Object& root );
		void LIMEN_API reload( limen::Object& root, const pod::Node& node );

		// the current scene's registry: a material's name and material by place; a missing key gives an empty one
		limen::stl::string LIMEN_API getMaterialName( size_t id );
		pod::Material LIMEN_API getMaterial( size_t id );
		// `minify.normals` keeps octahedral normals for meshes lit by them
		inline limen::Mesh::Minify minifyOf( const Importer& importer ) {
			limen::Mesh::Minify options;
			options.normals = importer.minifyNormals;
			return options;
		}
		// the resource name of a drawn mesh's collision model, "" if none; its body is built from that
		limen::stl::string LIMEN_API colliderOf( const Model&, const limen::stl::string& meshName );
		inline limen::stl::string colliderNameOf( const limen::stl::string& meshName ) { return meshName + "#collider"; }
		// an entity's body of a mesh of the root's: its collision model's, else the mesh's, per its physics (limen::ObjectBehavior), once; a node's of
		// its own mesh as it arrives (reload), a holder's of its own model as it enters. bodyMeshOf: the mesh of a model a holder's is of, its first
		// with a collision model, else its first; "" none
		void LIMEN_API meshBody( limen::Object& root, limen::Object& entity, const limen::stl::string& meshName );
		limen::stl::string LIMEN_API bodyMeshOf( const Model& );
		// sounds for moving graph bodies from the physics' last collisions, by material, a mesh's by the triangle touched: an impact on contact, hard or soft
		// by speed and as loud as its square, and a scrape while sliding, rough or smooth by speed; engine.audio.collisions sets the speeds
		void LIMEN_API soundCollisions( limen::physics::World& world );
		// the material a body's surface has at a feature (a ray's or a contact's), a registry place: a mesh's triangle's, else its node's mesh's first, else its model's; -1 none
		int32_t LIMEN_API materialAt( const pod::PhysicsBody& body, uint32_t feature );
		// the material of a BVH feature's triangle, a registry place from its draw; -1 for none, collision models have no draws
		int32_t LIMEN_API materialOf( const limen::graph::Resources&, const limen::Mesh& mesh, uint32_t feature );
	}
}

namespace limen {
	namespace lightmap {
		// texels are RGBE: limen::quant::encodeRGBE, decodeRGBE
		float LIMEN_API level( const pod::LightLayers&, int32_t id );
		// source light styles 1 to 12, 0 is steady: brightness at a time
		float LIMEN_API preset( int32_t style, double seconds );
		// a letter per tenth of a second: 'a' dark, 'm' as baked, 'z' two and a half times that; "" not a preset
		const char* LIMEN_API pattern( int32_t style );
		void LIMEN_API composite( const pod::LightmapTile&, const pod::LightLayers&, uint8_t* out );
		// saved atlas layers: structure in the export's `lightLayers`, pixels in `blob`; image keys saved without `keyPrefix`, unpack names them as the reader does its images
		bool LIMEN_API pack( const pod::LightLayers& lights, const limen::stl::vector<limen::stl::string>& imageKeys, const limen::stl::string& keyPrefix, limen::graph::Manifest::LightLayers& layout, limen::stl::vector<uint8_t>& blob );
		bool LIMEN_API unpack( const limen::graph::Manifest::LightLayers& layout, const limen::stl::vector<uint8_t>& blob, const std::function<limen::stl::string( const limen::stl::string& )>& nameOf, pod::LightLayers& lights );
		// fills texels no face drew, alpha 0 between charts or past slanted edges, from drawn neighbours `passes` texels out, so chart edges sample their own light
		void LIMEN_API dilate( pod::Image& image, size_t passes );
	}
}

namespace pod {
	namespace payloads {
		// animation:Set: the animation an instance plays
		struct LIMEN_API QueueAnimationPayload {
			bool loop = true;
			float speed = 1.0f;
			limen::stl::string name = "";
			static const limen::property::Table& properties();
		};
	}
}