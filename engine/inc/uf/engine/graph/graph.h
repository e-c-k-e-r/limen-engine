#pragma once

#include <uf/utils/image/atlas.h>
#include <uf/engine/object/object.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/mesh/mesh.h>
#include <uf/utils/renderer/renderer.h>
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/memory/key_map.h>
#include <uf/utils/memory/queue.h>
#include <uf/engine/gi/brick.h>
#include <uf/engine/property/property.h>
#include <uf/engine/graph/exporter.h>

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

namespace graphdetail { struct Layout; }

namespace pod {
	struct Graph;
	struct World;
	// what a node entity of a graph is drawn as: the renderer's (its graphic, pipelines and sets are the backend's), made by the graph and let go with it
	struct UF_API Drawable {
		uf::renderer::DrawableId id = 0;
		uf::renderer::MeshId mesh = 0;
		// what it was made from (uf::graph::initializeGraphics), to be made again after a restart; lost: it had an id when the renderer went
		pod::Graph* graph = NULL;
		uf::Mesh* source = NULL;
		uf::stl::vector<pod::Primitive>* draws = NULL;
		uf::stl::string key;
		bool lost = false;
		// its node's description over its graph's: 3D sky room, static GI world, faces, fragment shader (water's), colour multiplier, ambient cube
		// (+x -x +y -y +z -z; none: its place's)
		struct Overrides {
			bool sky = false, still = false;
			uint8_t face = 0xFF; // FrontFace; 0xFF: its graph's
			uint8_t cull = 0xFF; // uf::renderer::Cull; 0xFF: its graph's
			pod::Vector4f color = { 1, 1, 1, 1 };
			uf::stl::vector<pod::Vector3f> ambient;
		#if !UF_ENV_DREAMCAST
			uf::stl::string fragment;
		#endif
			static const uf::property::Table& properties();
		} overrides;
	};

	struct UF_API Graph {
		uf::stl::string name = "";
		// what it is said to be, farthest first: what its import made of its source (its export's: under `graph`, what its graph's modules read of it
		// too), then its entity's description's layers (what its file and what is over it say); what its settings are read from (uf::graph::loadSettings)
		std::shared_ptr<const uf::description::Description> imported;
		uf::stl::vector<std::shared_ptr<const uf::description::Description>> layers;
		// as it is imported: what its importer says of it and of its nodes as an entity's file says them, made into `imported` and its nodes' descriptions
		// as its import ends (uf::graph::describe), then let go
		struct Said { ext::json::Value graph; uf::stl::vector<ext::json::Value> nodes; };
		std::shared_ptr<Said> said;
		// what the editor says of its nodes over what it is said to be, by their IDs (uf::graph::deltasOf: nearest)
		uf::stl::unordered_map<uf::stl::string, std::shared_ptr<const uf::description::Description>> deltas;
		struct Flags {
			bool ragdolled = false;
		} flags;

		pod::Node root;
		uf::stl::vector<pod::Node> nodes; //

		// Render information
		uf::stl::vector<uf::stl::string> primitives; //
		uf::stl::vector<uf::stl::string> meshes; //
		// what bodies are made of instead of what is drawn (a model's collision model): meshes of the storage that are not drawn, each a drawn mesh's
		// (uf::graph::colliderOf)
		uf::stl::vector<uf::stl::string> colliders;

		uf::stl::vector<uf::stl::string> images; //
		uf::stl::vector<uf::stl::string> materials; //
		uf::stl::vector<uf::stl::string> textures; //
		uf::stl::vector<uf::stl::string> samplers; //

		// Lighting information
		uf::stl::unordered_map<uf::stl::string, pod::Light> lights;

		// Animations
		uf::stl::vector<uf::stl::string> skins;
		uf::stl::vector<uf::stl::string> animations;
		// Animation queue
		uf::stl::queue<uf::stl::string> sequence;
		// animations beside the queue, each its own on the nodes of one skin
		struct Player {
			uf::stl::string name;
			int32_t skin = -1;
			float speed = 1.0f;
			bool loop = true;
		};
		uf::stl::vector<Player> players;

		// ik chains and spring bones after the animation, made from the metadata
		pod::Rig rig;

		// what it is said to be (its description's keys, its entity's `graph.*`: uf::property), and what is made of that while it runs (not written back)
		struct UF_API Settings {
			// how it is drawn (a change makes its drawables again: uf::graph::redraw)
			struct Renderer {
				bool invert = true; // its faces wind clockwise (as a front face of "auto" says)
				uint8_t frontFace = 0; // FrontFace
				uf::renderer::Cull cull = uf::renderer::Cull::BACK;
				bool skinned = false;
				bool separate = false; // each of its meshes drawn alone, not instanced
				bool render = true; // its meshes are drawn (an icon's are not)
				bool sharedSkins = false; // its skinned meshes draw from one skin's joints (each node's entity is not its drawable's)
				uf::renderer::TextureFilter filter = uf::renderer::TextureFilter::LINEAR; // an image's that its `images` does not say
				bool strips = true; // a saved graph's meshes read as strips where the renderer draws them
				bool minified = true; // a saved graph's meshes read minified where the renderer draws them
				bool minifyNormals = false; // what a minified mesh keeps: its normals (octahedral)
				bool flipTextures = true; // (its importer's)
				bool atlas = false;
				uf::stl::string alphaMode = ""; // (over its materials', as its importer reads them)
			} renderer;
			enum FrontFace : uint8_t { AUTO, CW, CCW };
			// its shaders (none: the engine's, or the backend's own)
			struct Shaders {
				uf::stl::string vertex = "/graph/base//vert.spv"; // (skinned. and instanced. put before its vert as it is drawn)
				uf::stl::string geometry = "";
				uf::stl::string fragment = ""; // (none: deferred's, or forward's for what is blended)
				uf::stl::string depth = "/graph/depth/frag.spv"; // a shadow map's fragment shader
				uf::stl::string culling = "";
				uf::stl::string skinning = "/graph/skinning/skinning.comp.spv";
			} shaders;
			struct Debug {
				bool drawArmature = false;
				bool simple = false; // only the world keeps its mesh, its nodes' importer descriptions dropped
				bool still = false; // its lights are left alone by the graph (`debug.static`)
				bool stats = false, tree = false; // printed as it is loaded
			} debug;
			// the lights it makes of its importer's, and its lightmaps
			struct Lights {
				uf::property::Toggle lightmap = uf::property::Toggle::AUTO; // its baked lightmaps are drawn ("auto": unless older than it)
				float scale = 1.0f; // of an imported light's power
				bool shadows = true;
				float bias = NAN; // an imported light's (not said: its own)
				struct { float scale = 1.0f; bool shadows = true; uint32_t resolution = 2048; uf::stl::vector<float> cascades; } sun; // a light_environment's
				bool lightmapped = false; // (its lightmaps are drawn: `lightmap` as its files decide, made by uf::graph::process)
			} lights;
			struct Baking {
				bool enabled = true; // it is baked (a BakingBehavior on its entity, its draws drawn into it)
				bool active = false; // (as it is: not where its lightmaps were read, made by uf::graph::process, or set)
				uint32_t layers = 0; // (its lightmaps' pages: its draws' most auxID + 1)
			} baking;
			bool ambientFollow = false; // each of its meshed nodes is given the light of its place as it moves
			// the grid it is cut by: cells along x, y and z, each a lightmap and a draw of its own as it is imported (glTF, shapes), and a region (none: 0)
			struct { pod::Vector3ui size = { 0, 0, 0 }; } grid;
			uf::stl::string key = ""; // what the names it puts in its storage begin with
			uf::stl::string root = ""; // (where its entity's file is: what its nodes' entities are read from)
			uf::stl::string placedUri = ""; // the URI its entity's file names it by (not its export's): its nodes' IDs are under it, uf::description::idOf
			uf::stl::string player = ""; // the player's file it puts at its info_player_start when the scene has none (none: the scene's player.json, else the stock one)
			bool ownStorage = false; // `storage.own`: its storage is its own, not handed to its scene's (an icon's, an export's)

			// its rig (the stage after the animation: uf::graph::solveRig), its ragdoll, as its importer made them or its entity says them
			uf::stl::vector<pod::rig::Chain> ik;
			uf::stl::vector<pod::rig::Spring> springs;
			uf::stl::vector<pod::rig::Group> springChains;
			uf::stl::vector<pod::rig::Collider> colliders;
			uf::stl::unordered_map<uf::stl::string, uf::stl::vector<pod::rig::Rule>> rules;
			pod::rig::Ground ground;
			pod::rig::Ragdoll ragdoll;
			struct { bool ragdoll = false; } physics; // its skinned, meshed nodes' bodies: a ragdoll

			struct {
				struct { uf::stl::string animation = ""; float speed = 1.0f; } configured; // what it plays as it is loaded (`animations.*`)

				bool loop = true;
				float speed = 1;
				float time = 0;
				uf::stl::string timed;
				struct {
					float a = -std::numeric_limits<float>::max();
					float speed = 1 / 0.125f;
					uf::stl::unordered_map<int32_t, std::pair<pod::Transform<>, pod::Transform<>>> map;
				} override;

				uf::stl::string target = "";
			} animations;

			struct {
				// as configured (`stream.*`): the rest is made from it as a saved graph is read
				struct {
					uf::property::Toggle enabled = uf::property::Toggle::AUTO; // auto: where the renderer streams
					bool textures = true;
					int32_t texturesPerReload = 0;
					bool detail = false;
					int32_t detailPerReload = 16;
					bool animations = true;
					float radius = 50.0f; // 0: not streamed
					float every = 1.0f;
				} configured;

				bool enabled = false;

				float radius = 64.0f;
				float every = 4.0f;

				bool textures = true;
				// max textures a reload starts reading, the rest next time (0: no limit)
				int32_t texturesPerReload = 0;
				// `detail`: images that only draw at a coarser lod get a halved texture, remade when they come nearer
				bool detail = false;
				int32_t detailPerReload = 16;
				bool animations = true;

				int32_t world = -1;
				// level each draw of the world mesh is at in memory (uf::graph::setWorldDraws), empty until set
				uf::stl::vector<int8_t> draws;
				
				size_t hash = 0;
				float lastUpdate = 0;
			} stream;
			bool minified = false; // a saved graph's meshes read minified (the renderer's caps().minified when it was read)

			// what a change of a property makes again (uf::property)
			enum Changes : uint32_t { REDRAW = 1, SKIN = 2, RIG = 4, ANIMATE = 8, WAKE = 16, BAKE = 32 };
			static const uf::property::Table& properties(); // (by its description's keys: `renderer.skinned`)
		} settings;

		// how its source is read: what its importer is told (its description's, read as its import starts: uf::graph::importerOf), not in its export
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
			struct { float epsilon = FLT_EPSILON; bool print = false, clip = true, cleanup = true; } grid; // `grid` as its meshes are cut by it (its size: its settings')
			struct { bool images = false, samplers = false, textures = false, materials = false, meshes = false, skins = false, animations = false, lights = false; } print; // `debug.print` (glTF)
			bool parented = true; // `debug.parent node transforms`: a mesh is laid out where its node's parents put it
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
		} importer;
		uf::graph::Exporter exporter; // how it is written as its import ends (its description's `exporter`, read as its import starts)

		// what its importer made of its source beside its parts: read as it is processed and as it runs, written into its export and read back from it
		// (its table: its description's keys, as JSON and as bytes)
		struct UF_API Made {
			// what a surface sounds like at an event: one of its waves, as loud and as high as between its two
			struct Sound { uf::stl::vector<uf::stl::string> waves; pod::Vector2f volume = { 1, 1 }, pitch = { 1, 1 }; static const uf::property::Table& properties(); };
			typedef uf::stl::unordered_map<uf::stl::string, uf::stl::unordered_map<uf::stl::string, Sound>> Sounds; // by surface, by event
			uf::stl::unordered_map<uf::stl::string, uf::stl::string> surfaces; // `surfaces`: a material's (what it is to walk on and hit), by its name
			Sounds sounds; // `sounds`
			// `schemas`: sounds by name and by tags (Dark's schema database: uf::sound's `schema:`, `tags:`), each tag a key and a value ("": any), lowercased;
			// one of its waves as loud as `volume`, heard to `radius` metres, once or looped
			struct Schema { uf::stl::string name; uf::stl::vector<std::pair<uf::stl::string, uf::stl::string>> tags; uf::stl::vector<uf::stl::string> waves; float volume = 1, radius = 0; bool once = false; static const uf::property::Table& properties(); };
			uf::stl::vector<Schema> schemas;
			uf::stl::vector<uf::stl::string> cubemaps; // `cubemaps`: its textures that are cube maps
			// `sky`: its cube map (a texture's key: what the scene shows behind it), the fog of its 3D sky (its colour 0-255, start and end, metres)
			struct { uf::stl::string image; bool fogged = false; pod::Vector3f color = {}; float start = 0, end = 0; } sky;
			struct { bool said = false; float from = 0, to = 0, most = 1; pod::Vector3f color = { 1, 1, 1 }; } fog; // `fog`: by distance (a scene with none of its own)
			uf::stl::unordered_map<uf::stl::string, int32_t> lightmaps; // `lightmaps`: its own (a map's), its textures by key
			// `regions`: what it is cut into (a BSP's clusters, Dark's rooms): a box or a place, the runs of them each sees, the node that is it (what is
			// below it is in it), the nodes in it (and what is below them), where a viewer goes from it into another (a radius < 0: none said)
			struct Portal { int64_t to = 0; pod::Vector3f at = {}; float radius = -1; bool placed = false; static const uf::property::Table& properties(); };
			struct Region {
				int64_t id = 0; bool bounded = false, anchored = false; pod::Vector3f min = {}, max = {}, anchor = {}; uf::stl::vector<std::pair<int64_t, int64_t>> visible;
				int32_t node = -1; uf::stl::vector<int32_t> members; uf::stl::vector<Portal> portals;
				static const uf::property::Table& properties();
			};
			uf::stl::vector<Region> regions;
			uf::stl::vector<uf::stl::vector<int64_t>> chunks; // `chunks`: the regions each of its world's chunks is of
			// `valve.models`: a model's mass, its surface, its collision model's centre, by its mesh
			struct Model { float mass = 0; uf::stl::string surface; bool centered = false; pod::Vector3f center = {}; static const uf::property::Table& properties(); };
			uf::stl::unordered_map<uf::stl::string, Model> models;
			// `nav`: its mesh (uf::nav::pack, base64), else a file to read it from; the cell one is built at (none: not), where it is built from, its places;
			// one baked as it runs (`nav bake`) is in its export
			struct Place { uf::stl::string name; uf::stl::vector<pod::Vector4f> rects; static const uf::property::Table& properties(); };
			struct { uf::stl::string mesh, file; float build = 0; uf::stl::vector<pod::Vector3f> seeds; uf::stl::vector<Place> places; bool baked = false; } nav;
			// `town`: its houses (where each is, its door, which way it faces, its furniture by kind), its sky's cube map (painted again as the day goes)
			struct House { uf::stl::string name; pod::Vector3f position = {}, door = {}; float yaw = 0; uf::stl::unordered_map<uf::stl::string, pod::Vector3f> furniture; static const uf::property::Table& properties(); };
			struct { uf::stl::vector<House> houses; uf::stl::string sky; } town;
			uf::stl::string cache; // `gi.cache`: what the masks of its static GI are kept under (none: its name)

			static const uf::property::Table& properties();
		} made;

		struct StreamRegistry {
			uf::stl::unordered_map<uf::stl::string, pod::AnimationStream> animations;
			uf::stl::unordered_map<uf::stl::string, pod::SkinStream> skins;
			uf::stl::unordered_map<uf::stl::string, pod::MeshStream> meshes;
			uf::stl::unordered_map<uf::stl::string, pod::ImageStream> images;
			uf::stl::unordered_map<uf::stl::string, pod::BvhStream> bvhs;

			uf::asset::Read::container_t queue;
			// what its reloads asked to be read and has not arrived: none is asked again meanwhile (another graph's do not hold its back)
			size_t outstanding = 0;
			double outstandingSince = 0;
		} streams;

		// Local storage, used for save/load
		struct Storage {
			enum StorageType : uint32_t {
				OBJECT,
				GRAPH,
				SCENE,
				GLOBAL,
			};

			uf::renderer::SceneId scene = 0; // what it is on the GPU: the renderer's (uf::graph::initialize makes it, destroy lets it go)

			uf::stl::KeyMap<uf::stl::vector<pod::Primitive>> primitives;
			uf::stl::KeyMap<uf::stl::vector<pod::Instance>> instances;
			uf::stl::KeyMap<uf::Mesh> meshes;

			uf::stl::KeyMap<pod::ImageTexture> images{ false };
			uf::stl::KeyMap<pod::Material> materials;
			uf::stl::KeyMap<pod::Texture> textures;
			uf::stl::KeyMap<pod::TextureSampler> samplers;
			uf::stl::vector<pod::Light> lights;
			uf::stl::KeyMap<pod::Skin> skins;
			uf::stl::KeyMap<pod::Animation> animations;

			// maps without direct analogues
			uf::stl::KeyMap<pod::BVH> bvhs;
			uf::stl::KeyMap<uf::Atlas> atlases;
			uf::stl::KeyMap<pod::Instance::Object> objects{ false };
			uf::stl::KeyMap<uf::stl::vector<pod::Matrix4f>> joints{ false };
			uf::stl::KeyMap<uf::Entity*> entities{ false };
			
#if !UF_ENV_DREAMCAST
			// static surfaces as signed distance bricks (uf/engine/gi/brick.h), uploaded to the shaders when changed
			std::shared_ptr<uf::gi::BrickGrid> giStatic;
			std::shared_ptr<uf::gi::StaticWorld> giWorld; // the slices, by what streams together
			bool giStaticDirty = false;
			// threads the radiance passes take
			struct GIPass { uint32_t surface = 0, bricks = 0; uint32_t lattice[4] = {}; } giPass;
			uint32_t giLightWords = 0;
			// mask file state: grid key, whether still to save or read, ticks since
			uint64_t giMaskKey = 0; uint8_t giMaskState = 0; uint8_t giMaskTries = 0; uint32_t giMaskTicks = 0;
			uf::stl::vector<uint64_t> giBrickKeys;
#endif

			// lights that change lightmaps (Source styles, Dark animated lights) and their brightness
			pod::LightLayers lightLayers;

			// ambient light about places, and objects given the light of their place as they move
			pod::AmbientProbes ambientProbes;

			// what each material is to walk on and hit (its surface: by its key here), and each surface's sounds by event, as the graphs in it say them
			// (what their importers made), put here as each is processed: what uf::graph::soundOf plays
			uf::stl::unordered_map<uf::stl::string, uf::stl::string> surfaces;
			pod::Graph::Made::Sounds sounds;
			uf::stl::unordered_set<uf::stl::string> ambientFollowers;

			// flattened variants
			uf::stl::vector<pod::Primitive> flattenedPrimitives;

			struct TickCache {
				struct Item {
					uf::Entity** entity = NULL;
					pod::Instance::Object* object = NULL;
					uint32_t revision = (uint32_t) -1;
					pod::Transform<>* transform = NULL;
					pod::Transform<> flat;
					bool flatValid = false;
					bool prevStale = false;
					bool follows = false;
					pod::Vector3f ambientAt = {}; // where it was last given it
					bool ambientValid = false;
				};
				uf::stl::vector<Item> items;
				uint32_t entitiesRevision = (uint32_t) -1, objectsRevision = (uint32_t) -1;
				size_t keys = 0;
				// last uploaded objects so unmoved ones are not touched; set uploadedValid = false after writing the buffer elsewhere
				uf::stl::vector<pod::Instance::Object> objects;
				bool uploadedValid = false;
				// same for the joints, given to the previous-joints buffer when these change
				uf::stl::vector<pod::Matrix4f> joints;
				bool jointsSettled = false;
				// where an object's draws are in its own space (xyz and sphere radius, w < 0 unknown)
				uf::stl::vector<pod::Vector4f> bounds;
				uf::stl::vector<uint8_t> skinned;
				TickCache() = default;
				TickCache( const TickCache& ) {}
				TickCache& operator=( const TickCache& ) { items.clear(); keys = 0; entitiesRevision = objectsRevision = (uint32_t) -1; objects.clear(); uploadedValid = false; joints.clear(); jointsSettled = false; bounds.clear(); skinned.clear(); return *this; }
			} tickCache;

			// how draws are laid out in the flat arrays, kept between ticks so only changes are sent
			struct DrawLayout {
				std::shared_ptr<graphdetail::Layout> layout;
				DrawLayout() = default;
				DrawLayout( const DrawLayout& ) {}
				DrawLayout& operator=( const DrawLayout& ) { layout.reset(); return *this; }
			} drawLayout;

			// what the last tick changed for things that cache a picture: bounding spheres before and after,
			// `all` when unknown. Made by the tick under `mutex`
			struct Changed {
				uf::stl::vector<pod::Vector4f> spheres;
				bool all = false;
				uint64_t version = 0; // how many ticks changed any
			} changed;

			bool stale = false;
			bool shouldRebind = false; 

			// key of the sky cube map in `images`, under `mutex` as its graph is processed on another thread
			uf::stl::string sky;
			// its fog by distance (graph metadata `fog`: from, to, most, color), what a scene with none of its own is fogged by, under `mutex`
			struct { pod::Vector3f distance = {}, color = {}; } fog;

			std::shared_ptr<std::mutex> mutex = std::make_shared<std::mutex>();
		}/* storage*/;

		pod::Graph::Storage* storage = NULL;

		// storage the graph was put in, a graph is given back to it (a reloaded scene has its own)
		pod::Graph::Storage* home = NULL;
		std::weak_ptr<std::mutex> homeAlive;
		bool released = false;
		// what its importer keeps to read its parts again (a Source map's pakfile mount): let go with it (released or destroyed)
		std::shared_ptr<void> source;
		// what the graph is called by in storage with no name for it, 0 until asked
		uint32_t token = 0;
	};
}

namespace uf {
	namespace graph {
		extern UF_API size_t initialBufferElements;
		extern UF_API uint32_t storageMode;
		extern UF_API pod::Graph::Storage globalStorage;
	}
}

namespace uf {
	namespace graph {
		// whether the last tick changed something drawn within `sphere` (world xyz + radius)
		bool UF_API changedWithin( pod::Graph::Storage& storage, const pod::Vector4f& sphere );
		pod::Node* UF_API find( pod::Graph& graph, int32_t index );
		pod::Node* UF_API find( pod::Graph& graph, const uf::stl::string& name );
		// the node an entity is of (in the graph of the nearest of its parents that has one), and that graph
		pod::Node* UF_API nodeOf( uf::Object& entity, pod::Graph** graph = NULL );
		// a joint held where its entity was put goes back to the animation
		bool UF_API letGo( uf::Object& entity );

		const pod::Graph::Flags& UF_API flags( pod::Graph& );
		inline bool skinned( const pod::Graph& graph ) { return graph.settings.renderer.skinned; }
		// what it is said to be, farthest first (what its import made, then its entity's layers: pod::Graph::layers), as one list
		uf::stl::vector<const uf::description::Description*> UF_API layersOf( const pod::Graph& );
		// its settings', its importer's and its exporter's tables at its entity's paths (`graph.renderer.skinned`, `graph.exporter.pack`)
		const uf::property::Table& UF_API settingsTable();
		const uf::property::Table& UF_API importerTable();
		const uf::property::Table& UF_API exporterTable();
		// its settings, its importer's and its exporter's read from what it is said to be (layersOf), all of them as they say them (what they do not say:
		// the defaults); its rig made again
		void UF_API loadSettings( pod::Graph& );
		// what of its settings is not as what it is said to be says, written into `into` (the rest of it left as it says): its entity's, for an export
		void UF_API saveSettings( const pod::Graph&, ext::json::Value& into );
		// what its entity says it is (its layers), and what was changed of its settings since they were read over them: what an export reads it again with
		uf::stl::vector<std::shared_ptr<const uf::description::Description>> UF_API descriptionOf( uf::Object& );
		// a saved graph's description (graph.json) as bytes and back: its tables' fields in order, its metadata as what its importer made and its
		// description's values, its nodes' as their descriptions' bytes; false (what it says that has no place in them in `unsaid`) where it can't be
		bool UF_API toNative( const ext::json::Value& graph, uf::stl::vector<uint8_t>& out, uf::stl::vector<uf::stl::string>* unsaid = NULL );
		bool UF_API fromNative( const uf::stl::vector<uint8_t>& bytes, ext::json::Value& graph );
		// a saved graph's description read from its file, whichever form it is in
		bool UF_API readDescription( const uf::stl::string& filename, ext::json::Value& graph );
		// a schema's or a query's tags ("Event StateChange, DoorType Metal"): each a key and a value ("": the key alone), lowercased
		uf::stl::vector<std::pair<uf::stl::string, uf::stl::string>> UF_API tagsOf( const uf::stl::string& );

		// what what it is said to be says over one of its nodes (its deltas: `graph.nodes.<id>`, by its node's ID), farthest first, the editor's last
		uf::stl::vector<std::shared_ptr<const uf::description::Description>> UF_API deltasOf( const pod::Graph&, int32_t node );
		// what its description says of one of its other parts over what its importer made of it, by the part's place in its graph's list (none: NULL)
		const pod::Graph::Importer::Material* UF_API materialDeltaOf( const pod::Graph&, int32_t index );
		const pod::Graph::Importer::Mesh* UF_API meshDeltaOf( const pod::Graph&, int32_t index );
		const pod::Graph::Importer::Image* UF_API imageDeltaOf( const pod::Graph&, int32_t index );
		// a node's ID in its graph, as text ("" none): its importer's (Source's hammerid, Dark's object's, a glTF node's `extras.id`; l<index> a Source
		// entity's place in its lump, s<index> a static prop's), else its place in its graph (n<index>); none where another node said it first
		uf::stl::string UF_API idOf( const pod::Graph&, int32_t index );
		// the node of an ID ("": none, -1)
		int32_t UF_API nodeOf( const pod::Graph&, const uf::stl::string& id );
		// a material as a delta says it, over what it is (what it does not say: as it is)
		void UF_API applyMaterial( pod::Material&, const pod::Graph::Importer::Material& delta, const pod::Graph::Storage& );
		// what its importer says of a node as an entity's file says it, as it is imported (pod::Graph::said); of the graph itself (under `graph`)
		ext::json::Value& UF_API saidOf( pod::Graph&, const pod::Node& );
		ext::json::Value& UF_API saidOf( pod::Graph& );
		// a map's world (its importer's worldspawn): a body of its mesh that does not move (its regions are the map's own: a BSP's clusters, Dark's rooms)
		void UF_API describeWorld( pod::Graph&, pod::Node& );

		pod::Matrix4f UF_API local( pod::Graph&, int32_t );
		pod::Matrix4f UF_API matrix( pod::Graph&, int32_t );

		pod::Graph::Storage& UF_API getStorage( pod::Graph& );
		pod::Graph::Storage& UF_API getStorage( uf::Object& );
		
		const pod::Graph::Storage& UF_API getStorage( const pod::Graph& );
		const pod::Graph::Storage& UF_API getStorage( const uf::Object& );
		pod::AABB UF_API bounds( pod::Graph& graph, const pod::Matrix4f& into = uf::matrix::identity() ); // its meshes': every mesh node's through the node's place, then `into` (none: the world's); min over max when it has none

	//	void UF_API process( uf::Object& entity );
		// a node's drawable (pod::Drawable): the renderer's, made of its mesh (registered once per key) and its draws (their device addresses are written into them)
		void UF_API initializeGraphics( pod::Graph& graph, uf::Object& entity, uf::Mesh& mesh, uf::stl::vector<pod::Primitive>&, const uf::stl::string& key );
		// what draws a graph made again, its states as its settings say now (`renderer`, `shaders`, `baking`): each of the scene's drawables of it; how many
		size_t UF_API redraw( pod::Graph& graph );
		// what its importer said of it and of its nodes (pod::Graph::said) as descriptions: `imported`, each node's; what is said of its regions as its own
		// (pod::Graph::Made::regions); then let go
		void UF_API describe( pod::Graph& );
		void UF_API process( pod::Graph& graph );
		void UF_API process( pod::Graph& graph, int32_t, uf::Object& parent );
		void UF_API reload( pod::Graph& );
		void UF_API initialize( pod::Graph& graph );
		// token a graph is called by in a storage for what has no name, made on first ask, never 0
		uint32_t UF_API tokenOf( pod::Graph& );
		// What the object of a node is once it was given back
		constexpr int32_t OBJECT_GIVEN_BACK = std::numeric_limits<int32_t>::min();
		// gives back what the graph put in its storage, leaving holes so the rest does not move
		bool UF_API release( pod::Graph& );
		// only what one node put in storage: object, joints, instances and static grid slices
		bool UF_API release( pod::Graph&, pod::Node& );
		// an entity that goes (uf::Object::queueDeletion): its graph's, and its node's, which is its no longer
		bool UF_API release( uf::Object& );

		// what the draws of a key are made from changed, lay them out and send again next tick; all keys or those a graph named
		void UF_API touch( pod::Graph::Storage&, const uf::stl::string& key );
		void UF_API touch( pod::Graph::Storage& );
		void UF_API touch( pod::Graph& );

		void UF_API update( pod::Graph& );
		void UF_API update( pod::Graph&, float );

		void UF_API updateAnimation( pod::Graph&, float );
		// solve ik chains and spring bones after the animation
		void UF_API solveRig( pod::Graph&, float delta );
		// asks a chain to put its end at a place in the world until released, `weight` 0-1 from the animation's pose
		// false if the graph has no chain of that name
		bool UF_API ikTarget( pod::Graph&, const uf::stl::string& chain, const pod::Vector3f& world, float weight = 1.0f );
		bool UF_API ikRotation( pod::Graph&, const uf::stl::string& chain, const pod::Quaternion<>& world, float weight = 1.0f );
		bool UF_API ikRelease( pod::Graph&, const uf::stl::string& chain = "" ); // no name: all of them
		// same for a ragdoll: the end of the chain is pulled to a world place softly
		bool UF_API ragdollPin( pod::Graph&, const uf::stl::string& chain, const pod::Vector3f& world, float frequency = 6.0f, float damping = 1.0f, float maxForce = std::numeric_limits<float>::max() );
		bool UF_API ragdollRelease( pod::Graph&, const uf::stl::string& chain = "" );
		void UF_API updateAnimation( pod::Graph&, pod::Node& );
		// light style level: 1 as baked, 0 off, atlases remade next tick
		void UF_API setLightLevel( pod::Graph::Storage&, int32_t id, float level );
		void UF_API setLightLevel( int32_t id, float level ); // the current scene's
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
		// one read into a graph: its slots' images and textures the graph's, under `<path>#<slot>` (another graph that uses it has the same keys, so shares
		// them), its texture indices theirs (their images read through the graph's streams.queue: uf::asset::processIO); false when it cannot be read
		bool UF_API linkMaterial( pod::Graph& graph, const uf::stl::string& path, pod::Material& material );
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
		// a graph's lightmapped surfaces (each draw's st into its layer, `auxID`), where they are now; how many probes
		size_t UF_API ambientFromLightmaps( pod::Graph&, const uf::stl::vector<uf::Image>& layers, pod::AmbientProbes&, uint32_t owner = 0 );
		uf::stl::string UF_API probesOf( const pod::Graph& ); // where its bake left its probes: `<model>.probes` beside it (an export's: its source's, beside the export)
		size_t UF_API bakeAmbient( pod::Graph&, const uf::stl::vector<uf::Image>& layers ); // its probes from its lightmaps (RGBE, as baked), written there and used; how many
		size_t UF_API bakeAmbient( pod::Graph& ); // (from its lightmaps as they are written beside it)
		size_t UF_API readAmbient( pod::Graph& ); // those its bake left beside it, when it has none (read with it: an export holds them); how many
		size_t UF_API updateLightmaps( pod::Graph::Storage&, bool upload = true );
		void UF_API override( pod::Graph& );
		void UF_API animate( pod::Graph&, const uf::stl::string&, float = 1, bool = true );

		uf::stl::vector<pod::Bone> UF_API collectBones( const pod::Graph& graph, const pod::Node& node );
		uf::stl::vector<pod::OBB> UF_API obbFromSkin( const pod::Graph& graph, const pod::Node& node );
		void UF_API rigRagdoll( pod::Graph& graph, pod::Node& node );
		
		void UF_API destroy( pod::Graph& );
		
		void UF_API initialize();
		void UF_API tick();
		void UF_API render();
		void UF_API destroy( bool soft = false );

		void UF_API initialize( uf::Object&, size_t = uf::graph::initialBufferElements );
		void UF_API initialize( pod::Graph::Storage&, size_t = uf::graph::initialBufferElements );
		void UF_API tick( uf::Object& );
		bool UF_API tick( pod::Graph::Storage& );
		void UF_API render( uf::Object& );
		void UF_API render( pod::Graph::Storage& );
		void UF_API destroy( uf::Object&, bool soft = false );
		void UF_API destroy( pod::Graph::Storage&, bool soft = false );
		// every image that has its pixels, uploaded again as it was described (`desc`): after a restart, when the renderer's textures are gone with it (one still held is not given back); how many
		size_t UF_API reupload( pod::Graph::Storage& );
		// a restart: what the storages and the drawables of every scene hold of the renderer is forgotten (lost, before it goes), then made again with the next (gained)
		size_t UF_API reading(); // what reloads asked to be read and has not arrived yet (a restart lets it arrive first)
		void UF_API lost();
		void UF_API gained();
		size_t UF_API readMeshesAgain( pod::Graph& ); // a saved graph's meshes read minified, read whole again for a renderer that does not draw them so (a swap); how many
		size_t UF_API readImagesAgain( pod::Graph& ); // its images read as the Dreamcast's layouts, read as themselves for a renderer that does not draw those (a swap); how many
		bool UF_API readFull( const pod::ImageTexture&, uf::Image& ); // the image itself of one held as the Dreamcast's layout of it (`full`), else false

		void UF_API aggregate();
		void UF_API aggregate( uf::Object&, pod::Graph::Storage& );

		// read from its file, as what it is said to be says (its layers: set before)
		void UF_API load( pod::Graph&, const uf::stl::string& );
		// what reads a kind of graph file, by its name ("graph.json") or its extension ("bsp"): each importer its own, registered at static initialization; also the asset loader of those files (read, then processed)
		typedef std::function<void( pod::Graph&, const uf::stl::string& filename )> reader_t;
		bool UF_API registerReader( const uf::stl::vector<uf::stl::string>& keys, const reader_t& read );
		// a kind of source that is edited as it is (the mapper's .geom), not only imported: a scene's one file keeps it beside its export, to be edited again
		void UF_API keepSource( const uf::stl::vector<uf::stl::string>& extensions );
		bool UF_API keptSource( const uf::stl::string& filename );

		pod::Graph& UF_API convert( uf::Object&, bool = false );
		// puts what an entity draws in the storage, given back with the entity
		bool UF_API attach( uf::Object& );
		// as an import starts: its settings, its importer's and its exporter's read from what it is said to be, what it says kept as it is imported
		void UF_API preprocess( pod::Graph&, const uf::stl::string& filename = "" );
		void UF_API postprocess( pod::Graph& ); // applies post-processing for format importing
		// the lightmap STs of its meshes that ask for them (its importer's `unwrap`, or a mesh's `meshes.<id>.unwrap`): each lightmap page's (its draws' auxID)
		// triangles, where they are in the world, laid out by uf::mesh::unwrap (its importer's `page` and `unwrapping`; a mesh's `lightmap scale` its texels a
		// unit to the rest's); how many pages
		size_t UF_API unwrap( pod::Graph& );
		void UF_API import( pod::Graph::Storage& to, pod::Graph::Storage& from, bool move = true  ); // moves storage from one to the other
		size_t UF_API releaseReplacedImages( pod::Graph::Storage& to, pod::Graph::Storage& from, size_t* shared = NULL );
		uf::stl::string UF_API save( const pod::Graph&, const uf::stl::string& ); // saves a graph to disk

		uf::stl::string UF_API print( const pod::Graph& graph );
		uf::Serializer UF_API stats( const pod::Graph& graph );
		void UF_API reload( pod::Graph& graph );
		void UF_API reload( pod::Graph& graph, pod::Node& node );
		void UF_API reload();

		// access helpers
		// to-do: the other storage values (although I don't foresee ever needing more)
		uf::stl::string UF_API getMaterialName( pod::Graph& graph, size_t id );
		pod::Material UF_API getMaterial( pod::Graph& graph, size_t id );
		// what a material is to walk on and hit ("default" when its graph does not say), and a sound of that surface for an event (stepleft, stepright, impactsoft,
		// impacthard, scrapesmooth, scraperough, bulletimpact, rolling, break, strain): one of its waves, not the one it gave last, with a volume and a pitch
		// in the ranges it says; the surface's, else the default's, else what sounds/surfaces.json says of either; a filename of "" when none has one
		struct Sound { uf::stl::string filename; float volume = 1.0f, pitch = 1.0f; };
		uf::stl::string UF_API surfaceOf( pod::Graph& graph, int32_t materialID );
		// what its minified meshes keep (`minify.normals`, octahedral, for what is lit by them rather than by its geometry's)
		inline uf::Mesh::Minify minifyOf( const pod::Graph& graph ) {
			uf::Mesh::Minify options;
			options.normals = graph.settings.renderer.minifyNormals;
			return options;
		}
		// a drawn mesh's collision model (its name in the storage), "" when it has none: a body of it is made of that
		uf::stl::string UF_API colliderOf( const pod::Graph& graph, const uf::stl::string& meshName );
		inline uf::stl::string colliderNameOf( const uf::stl::string& meshName ) { return meshName + "#collider"; }
		Sound UF_API soundOf( pod::Graph& graph, int32_t materialID, const uf::stl::string& event );
		// what moving bodies of graphs sound like by the physics' last collisions: each one its material's (a mesh's by the triangle it touched) impact as it
		// meets what it hits (hard or soft by how fast, as loud as that squared), and its scrape while it slides along it (rough or smooth by how fast, as
		// loud), from its entity; engine.audio.collisions says how fast
		void UF_API soundCollisions( pod::World& world );
		pod::Primitive UF_API getPrimitive( pod::Graph& graph, size_t id );
		pod::Instance UF_API getInstance( pod::Graph& graph, size_t id );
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
		// layers of the graph's atlases when saved: structure in `json`, pixels in `blob`
		bool UF_API pack( const pod::LightLayers& lights, const uf::stl::vector<uf::stl::string>& imageKeys, ext::json::Value& json, uf::stl::vector<uint8_t>& blob );
		bool UF_API unpack( ext::json::Value& json, const uf::stl::vector<uint8_t>& blob, const uf::stl::string& keyPrefix, pod::LightLayers& lights );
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