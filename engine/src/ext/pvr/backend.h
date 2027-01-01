#pragma once

// the PVR backend's own: what its files share, kept out of the public headers
#include <limen/ext/pvr/formats.h>
#include <limen/ext/pvr/stream.h>
#include <limen/ext/pvr/vram.h>
#include <limen/utils/renderer/backend.h>
#include <limen/utils/raster/raster.h>
#include <limen/utils/mesh/mesh.h>
#include <limen/utils/mesh/skinning.h>
#include <limen/utils/mesh/lighting.h>
#include <limen/utils/image/image.h>
#include <mutex>

namespace pod { struct Light; }

namespace ext {
	namespace pvr {
		// what the engine holds an id of: a slot and its generation (one more each time what was there is let go), so an id of one let go is no other's
		template<typename T>
		struct Pool {
			static constexpr uint32_t SLOT_BITS = 20, SLOT_MASK = ( 1u << SLOT_BITS ) - 1;
			struct Slot { T value{}; uint32_t generation = 1; bool live = false; };
			limen::stl::vector<Slot> slots = limen::stl::vector<Slot>( 1 ); // [0]: none
			limen::stl::vector<uint32_t> unused;
			uint32_t changed = 1; // one more each time one is added or let go (a pointer to one is of the pool as it was; and what holds one may count its own changes)

			uint32_t add( const T& value ) {
				++changed;
				uint32_t slot;
				if ( !unused.empty() ) { slot = unused.back(); unused.pop_back(); }
				else { slot = (uint32_t) slots.size(); slots.emplace_back(); }
				slots[slot].value = value;
				slots[slot].live = true;
				return ( slots[slot].generation << SLOT_BITS ) | slot;
			}
			T* get( uint32_t id ) {
				const uint32_t slot = id & SLOT_MASK;
				if ( !slot || slot >= slots.size() ) return NULL;
				auto& s = slots[slot];
				return s.live && s.generation == ( id >> SLOT_BITS ) ? &s.value : NULL;
			}
			bool remove( uint32_t id ) {
				if ( !get( id ) ) return false;
				++changed;
				auto& s = slots[id & SLOT_MASK];
				s.value = T{};
				s.live = false;
				const uint32_t next = ( s.generation + 1 ) & ( ~0u >> SLOT_BITS );
				s.generation = next ? next : 1;
				unused.emplace_back( id & SLOT_MASK );
				return true;
			}
			template<typename F> void each( F&& f ) { for ( uint32_t i = 1; i < slots.size(); ++i ) if ( slots[i].live ) f( ( slots[i].generation << SLOT_BITS ) | i, slots[i].value ); }
			size_t size() const { size_t n = 0; for ( auto& s : slots ) n += s.live; return n; }
			void clear() { slots.clear(); slots.resize( 1 ); unused.clear(); ++changed; }
		};

		struct Texture {
			limen::renderer::TextureDesc desc;
			TextureLayout layout;
			uint32_t memory = vram::NONE; // its place in video memory, NONE: nothing the PVR can draw
			TextureLayout faces[6]; // a cube's, each a texture of its own (+x -x +y -y +z -z)
			uint32_t faceMemory[6] = { vram::NONE, vram::NONE, vram::NONE, vram::NONE, vram::NONE, vram::NONE };
			limen::stl::vector<uint8_t> alpha; // a coverage one's alpha as uploaded (layout's size, row by row): the source of world text's masks
			uint32_t version = 0; // one more each time it is uploaded
			pod::Vector4f average = { 1, 1, 1, 1 }; // its texels' (one uploaded as 8-bit colour: a .dtex's are not read, 1), a detail drawn as it (`detailOf`)
		};
		struct Scene {
			limen::stl::vector<uint8_t> arrays[(size_t) limen::renderer::SceneArray::COUNT]; // the ones the frame reads, as the engine gave them
			limen::stl::vector<limen::renderer::TextureId> flat, cubes; // its images (setImages): pod::Texture::index counts in flat
			int32_t sky = -1; // the map's sky among cubes, -1: the view's own
			// the boxes its world is cut into (setSeen's, kept while its version is the same)
			struct { uint64_t version = 0; limen::stl::vector<pod::Vector3f> lo, hi; } boxes;
			// one more each time what its draws are recorded with changes (Drawable::Item): a material's textures, blend, detail or flags (not its colour, read
			// as it is drawn), a texture's image place, its images; and each time its lights do (its draws' lights chosen again)
			uint32_t recorded = 1, lit = 1;
		};
		// a mesh attribute of a draw, from its first vertex: where it is, how it is stored
		struct Attribute {
			const uint8_t* data = NULL;
			size_t stride = 0;
			uint32_t type = 0, components = 0;
			bool quantized = false, octahedral = false;
			float scale[4] = { 1, 1, 1, 1 }, offset[4] = {};
		};
		struct Mesh {
			const limen::Mesh* mesh = NULL; // the engine's, alive and as it was given until updateMesh or destroyMesh
			// its attributes found by name once (not each frame: a string compared for each): each draw's, and what skins it
			struct Draw { Attribute positions, uvs, sts, colors, normals, indices; };
			limen::stl::vector<Draw> draws;
			struct Skinning { const limen::Mesh::Attribute* position = NULL, * joints = NULL, * weights = NULL, * normal = NULL; bool found = false; } skinning;
			limen::stl::vector<uint32_t> reached; // each draw's: how many of its vertices its indices reach (built at its first frame)
			limen::mesh::Skin skin; // (a skinned one's, built at its first frame)
			limen::stl::vector<pod::Vector3f> normals; // its geometry's, when it has none (a minified one) and is lit, built at its first lit frame (limen::mesh::normalsOf)
			limen::stl::vector<limen::stl::vector<uint32_t>> strips; // each draw's triangles as strips (meshopt's, a restart between two), built at its first frame
			// each draw's strips in 16 bits when its vertices are fewer than 0xFFFF (meshopt's, or a mesh of strips' own of other widths): what is sent reads
			// one width, so one routine sends them, small enough to share the SH4's instruction cache with the lighting
			limen::stl::vector<limen::stl::vector<uint16_t>> narrow;
			// each draw's triangles, fewer (meshopt's simplified), as a shadow map draws it, built at its first: its corners (the draw's vertices it uses) and its
			// triangles of them
			struct Silhouette { limen::stl::vector<uint32_t> corners, triangles; };
			limen::stl::vector<Silhouette> silhouettes;
			uint32_t version = 1; // one more each time it is updated
		};
		constexpr uint32_t LIGHTS = 4; // a draw's strongest, lit on its vertices: its caps' `lights`, the encoder's own whatever backend is current
		struct Drawable {
			limen::renderer::SceneId scene = 0;
			limen::renderer::MeshId mesh = 0;
			limen::renderer::DrawState state;
			limen::stl::vector<pod::DrawCommand> commands; // the renderer's (updateDraws), read instead of the mesh's; none yet: not drawn
			// each draw's instances as last recorded (the camera's view's; a portal's decides as it goes): what it is drawn with (its textures, its tint by its
			// detail, which list), where its bounds' middle is and how far they reach, whether it casts a shadow, and its passes (each one's header, list, cull,
			// which UVs it reads, whether its vertices fog it); recorded again only when what decided them changed (`Stamp`; its passes when `Passed` did). As
			// the OpenGL backend's command buffers are recorded once and drawn every frame, but each draw its own: one that changed is recorded again alone.
			// What each frame decides: where it is on the screen, its colour, its pose, its light, its shadow
			struct Item {
				// (both zeroed before they are filled: two of the same are the same byte for byte)
				struct Stamp {
					pod::Matrix4f model; pod::Instance::Bounds bounds;
					uint32_t material, object, mesh, recorded, textures; int32_t lightmap, joint;
					uint8_t shadows; // (which kinds there are: volumes 1, blobs 2, projected 4, maps 8)
				} stamp;
				struct Passed { float fogScale; bool colored, lit, offsetLit, fogged, shadowing, mapping; } passed;
				bool valid = false, passesValid = false;
				const Texture* albedo = NULL, * lightmap = NULL, * blendAlbedo = NULL, * iris = NULL; // (of the textures' pool as it was: Pool::changed is stamped)
				pod::Vector3f tint = { 1, 1, 1 }, center = {};
				float radius = 0, reach = 0; // (reach: the sphere round its bounds, however its axes are scaled)
				bool bounded = false, caster = false, additive = false, unlit = false;
				List list = List::OP;
				struct Pass { Header header; List list = List::OP; Cull cull = Cull::NONE; bool st = false, fogged = false; } passes[4];
				uint32_t count = 0;
				bool vertexFog = false;
				int32_t strongest = -1; uint32_t strongestLit = 0; // (the light its shadow volume is cast from, as the scene's lights were: Scene::lit)
				// its shadow volume in the world, made for where it is, its shape and its light (the way a sun's is, where another's is): its corners where they
				// are and the way each is pushed from its light, those a hair past them (`near`), the triangles it is sent as (three corners each: under n near,
				// n on pushed), and the rest that close it with the caster (its faces that look at the light). Each frame pushes it as far as it may go (to
				// the near plane)
				struct Cast {
					bool valid = false;
					int32_t type = 0; pod::Vector3f position = {}, direction = {};
					limen::stl::vector<pod::Vector3f> corners, away, near;
					limen::stl::vector<uint8_t> sent, closing;
				} cast;
			};
			limen::stl::vector<Item> items;
			// each draw's instances' lights as last chosen (limen::mesh::Lighting: choose, ambient, simplify, shadow), chosen again only when what chose them
			// changed: where it is and how big, the lights it takes (what choose reads of them, and their places in LIGHTS), the light all around it, how
			// they are read. Choosing was half of a small draw's own cost on the Dreamcast (its lights into its object's space: a matrix inverse each
			// frame). `generation` one more each time they light it otherwise than before
			struct Chosen {
				// (zeroed before it is filled: two of the same are the same byte for byte)
				struct Key {
					pod::Matrix4f model; pod::Vector3f center; float radius;
					uint32_t count; uint32_t sources[LIGHTS];
					struct Seen { pod::Vector3f position, color, direction; float range, intensity, cosOuter, cosInner, exponent, lobe, attenuation[3]; int32_t type; } seen[LIGHTS];
					alignas( 4 ) uint8_t ambient[sizeof( pod::Instance::Object::ambient )]; pod::Vector3f sceneAmbient;
					int32_t shadow; uint8_t mode; bool moving;
				} key;
				limen::mesh::Lighting lighting;
				uint32_t generation = 0, lit = 0; // (lit: the scene's lights' count of changes as they were chosen)
				bool valid = false;
			};
			limen::stl::vector<Chosen> chosen;
			// each draw's instances' vertices' light as last lit (limen::mesh::displayedRGB, its top byte set once lit), kept while what lights them is the same:
			// its draw of its mesh as it was, its lights as chosen (Chosen::generation: as they are read in its object's space, so its transform's too)
			struct Lit { uint32_t generation = 0, version = 0, draw = ~0u, pose = 0; limen::stl::vector<uint32_t> light; };
			limen::stl::vector<Lit> lit;
			// each draw's instances' places (and normals) as last skinned, of one skinned less often than each frame (settings::skinFarEvery): the frame it was
			// skinned, of its draw of its mesh as it was, and how many times (its light is kept while they are the same: Lit::pose)
			struct Posed { uint32_t version = 0, draw = ~0u, frame = 0, skinned = 0; bool turned = false; limen::stl::vector<pod::Vector3f> positions, normals; };
			limen::stl::vector<Posed> posed;
			// each draw's instances' boxes of its scene (setSeen's) that their own meet where they were placed, found again when one moves or those change
			// (`key`: its place and box)
			struct Placed { uint64_t version = 0; uint32_t key = 0; limen::stl::vector<uint32_t> boxes; };
			limen::stl::vector<Placed> placed;
		};
		// engine.ext.pvr, read before initialize
		namespace settings {
			extern bool strips; // a draw's triangles sent as strips (meshopt's), else as a list
			extern bool dma; // (Dreamcast) a list sent to the TA by DMA (ch2, waited on), else through the store queues (KallistiOS's list ends go through them either way)
			extern uint32_t vertexBuffer; // (Dreamcast) the TA's vertex buffer, bytes (two of it: one filled while the other is drawn); what is past it is lost
			// (Dreamcast) the object pointer buffers: words a tile's bin holds per list (opaque, opaque modifier, translucent, translucent modifier,
			// punch-through: 0, 8, 16 or 32), and how many more sets of bins a tile takes when one fills (what is past the last is lost)
			extern uint8_t bins[5];
			extern uint32_t binOverflow;
			extern bool tileCut; // (Dreamcast) a render target (the projected shadows' map) drawn through its own tiles, not the screen's
			// (portals) how many of the views through portals the camera sees (the first level's, the first given) are drawn, each a frame of its own into a
			// texture `portalSide` texels square before the frame that reads it: 0 none (their openings are the surface they are on)
			extern uint32_t portals;
			extern uint32_t portalSide;
			// how draws are lit: not at all (their textures as they are); by the light all around them (an ambient cube: their place's probes, the scene's
			// ambient, their lights folded in); and their lights as directions from where they are; and each light at each vertex
			enum class Lighting : uint8_t { FLAT, AMBIENT, DIRECTIONAL, VERTEX };
			extern Lighting lighting; // "flat", "ambient", "directional", "vertex"
			// how moving things cast shadows: not at all; blobs (what is under each drawn again, multiplied by a soft dark disc laid on it from above, less as the
			// caster is higher); shadow volumes (their bounds pushed away from their light as modifier volumes: what is in one is drawn darker); render-to-texture
			// shadows (the casters drawn flat into a map along the light, what is under the map and looks at the light drawn again multiplied by it). Each is as
			// dark as `shadowScale` (0-1) at its darkest
			// shadow maps (the casters' depth along the light drawn by the SH4, read by the vertices its light lights: only its share taken, a caster shadowing
			// itself; what is not lit by its vertices takes shadow volumes)
			enum class Shadows : uint8_t { OFF, BLOB, VOLUMES, PROJECTED, MAPS };
			extern Shadows shadows; // "off", "blob", "volumes", "projected", "maps"
			extern float shadowScale;
			// (skin.farEvery, skin.farDistance) a skinned model further than skinFarDistance metres from the eye skinned again every skinFarEvery frames, drawn
			// as it was last skinned between (1: every frame, as a near one)
			extern uint32_t skinFarEvery;
			extern float skinFarDistance;
			// (compile time, LIMEN_PVR_SKINNED_LIGHT_EVERY) a skinned model skinned each frame has its vertices lit again every this many frames, their light
			// kept between (at 2 its shading is a frame behind its pose, for half the lighting); 1: every frame
		#ifndef LIMEN_PVR_SKINNED_LIGHT_EVERY
			#define LIMEN_PVR_SKINNED_LIGHT_EVERY 2
		#endif
			constexpr uint32_t skinnedLightEvery = LIMEN_PVR_SKINNED_LIGHT_EVERY;
			static_assert( skinnedLightEvery >= 1, "LIMEN_PVR_SKINNED_LIGHT_EVERY: a model is lit at least every frame it is skinned" );
			// a mode by its name (false: none of them, `out` as it was)
			bool lightingOf( const limen::stl::string& name, Lighting& out );
			bool shadowsOf( const limen::stl::string& name, Shadows& out );
		}

		struct View {
			limen::renderer::Camera camera;
			limen::renderer::ViewSettings settings;
			limen::renderer::SceneId scene = 0;
			limen::renderer::TextureId sky = 0; // a cube, drawn behind everything
			// the scene's own modes (its metadata's `pvr`: `lighting`, `shadows`), else the settings'
			bool ownLighting = false, ownShadows = false;
			settings::Lighting lighting = settings::Lighting::DIRECTIONAL;
			settings::Shadows shadows = settings::Shadows::OFF;
			settings::Lighting lightingMode() const { return ownLighting ? lighting : settings::lighting; }
			settings::Shadows shadowsMode() const { return ownShadows ? shadows : settings::shadows; }
			limen::renderer::ViewPortals portals; // what its camera sees through portals (setPortals, each frame)
			// what each eye may see of its scene's boxes (setSeen, each frame): bits by box, `words` an eye; and which eye draws it (0 the camera's, 1 + a
			// view's through portals)
			limen::stl::vector<uint32_t> seen;
			uint32_t words = 0, eyes = 0, eye = 0;
			// a feed's (ViewDesc::feed): drawn each frame as a frame of its own (State::feeds) into its texture (a square, a power of two `feed`
			// across), as a portal's view is, not to the screen
			uint32_t feed = 0;
			limen::renderer::TextureId texture = 0;
		};

		struct State {
			std::mutex mutex; // the engine's loaders make textures, meshes and arrays on their own threads
			Pool<Texture> textures;
			Pool<Scene> scenes;
			Pool<Mesh> meshes;
			Pool<Drawable> drawables;
			uint32_t drawn = 0; // one more each time a drawable is added, let go or shown or hidden, or its mesh changed (what is kept of them is rebuilt)
			Pool<View> views;
			struct Retired { uint32_t memory = vram::NONE; uint8_t ticks = 2; }; // video memory a frame the PVR still draws may read
			limen::stl::vector<Retired> retired;
			struct {
				limen::stl::vector<limen::renderer::OverlayVertex> vertices;
				limen::stl::vector<uint32_t> indices;
				limen::stl::vector<limen::renderer::TextureId> textures;
			} overlay; // the Gui's layer, the frame's (limen::renderer::overlay)
			struct {
				limen::stl::vector<limen::renderer::WorldGlyph> glyphs;
				limen::renderer::TextureId atlas = 0;
				pod::Matrix4f view, projection;
			} worldText; // the frame's (limen::renderer::worldText)
			struct {
				limen::stl::vector<limen::renderer::WorldSprite> sprites;
				pod::Matrix4f view, projection;
			} worldSprites; // the frame's (limen::renderer::worldSprites)
			struct {
				limen::stl::vector<limen::renderer::DebugVertex> lines;
				limen::stl::vector<limen::renderer::WorldGlyph> labels;
				limen::renderer::TextureId atlas = 0;
				bool depth = true;
				float width = 1.0f;
			} debug; // the frame's (limen::renderer::debug)
			// world text's masks: its atlas's signed distances cut at the outline's and the fill's (one punch-through reference serves the frame)
			struct {
				limen::renderer::TextureId atlas = 0;
				uint32_t version = 0;
				TextureLayout edge, fill;
				uint32_t edgeMemory = vram::NONE, fillMemory = vram::NONE;
			} textMasks;
			// blob shadows' texture: a soft dark disc (its middle the shadow scale), white past its edge
			struct { uint8_t scale = 0; TextureLayout layout; uint32_t memory = vram::NONE; } blob;
			// render-to-texture shadows' map: a frame of its own (the casters flat on white), drawn into its texture before the frame that reads it
			struct { Frame frame; TextureLayout layout; uint32_t memory = vram::NONE; bool drawn = false; } shadowMap;
			// the views through portals drawn this frame (settings::portals): each a frame of its own into its texture, drawn before the frame that reads it
			static constexpr uint32_t PORTALS = 2;
			struct Portal { Frame frame; TextureLayout layout; uint32_t memory = vram::NONE; bool drawn = false; } portals[PORTALS];
			// the feeds' frames this frame, by their view (View::feed)
			struct Feed { Frame frame; bool drawn = false; };
			limen::stl::unordered_map<limen::renderer::ViewId, Feed> feeds;
			Frame frame; // the last one sent
			limen::raster::Buffer<uint32_t> image; // what the reference drew of it (the PC's)
			struct { size_t headers = 0, vertices = 0, items = 0, prepared = 0, lit = 0, skinned = 0; } counts; // the last frame's (prepared: vertices transformed; lit, skinned: on the CPU)
			struct { size_t now = 0, most = 0; } texels; // bytes of images it holds in main memory (coverage ones' alpha, a conversion's scratch): now, and at most
		};
		State& state();

		// resources.cpp
		limen::renderer::TextureId viewTexture( limen::renderer::ViewId ); // a feed's
		limen::renderer::TextureId createTexture( const pod::Image&, const limen::renderer::TextureDesc& );
		void updateTexture( limen::renderer::TextureId, const pod::Image& );
		void destroyTexture( limen::renderer::TextureId );
		void releaseAll(); // every resource let go (destroy)
		void tickRetired( bool all );

		limen::renderer::ViewId createView( const limen::renderer::ViewDesc& );
		void destroyView( limen::renderer::ViewId );
		void setSky( limen::renderer::ViewId, limen::renderer::TextureId );
		void setCamera( limen::renderer::ViewId, const limen::renderer::Camera& );
		void setSettings( limen::renderer::ViewId, const limen::renderer::ViewSettings& );
		void setScene( limen::renderer::ViewId, limen::renderer::SceneId );
		void setPortals( limen::renderer::ViewId, const limen::renderer::ViewPortals& );
		void setSeen( limen::renderer::ViewId, const limen::renderer::ViewSeen& );

		limen::renderer::SceneId createScene();
		void destroyScene( limen::renderer::SceneId );
		bool uploadArray( limen::renderer::SceneId, limen::renderer::SceneArray, const void* data, size_t bytes, const limen::stl::vector<limen::renderer::ByteRange>& changed );
		void setImages( limen::renderer::SceneId, const limen::stl::vector<limen::renderer::TextureId>& flat, const limen::stl::vector<limen::renderer::TextureId>& cubes, int32_t sky );

		limen::renderer::MeshId registerMesh( const limen::Mesh& );
		bool updateMesh( limen::renderer::MeshId, const limen::Mesh& );
		void destroyMesh( limen::renderer::MeshId );
		limen::renderer::DrawableId addDrawable( limen::renderer::SceneId, limen::renderer::MeshId, const limen::renderer::DrawState& );
		void removeDrawable( limen::renderer::DrawableId );
		void updateDraws( limen::renderer::DrawableId, const pod::DrawCommand* commands, size_t count );

		// frame.cpp: a frame of TA parameters (under the state's lock): begun, a view's scene, the Gui's layer over it
		void begin( State&, Frame& );
		// `through`: a view through a portal's (no shadows, no view models, its world's projection one whose near plane is where it comes out: the PVR's
		// depth is 1/w, so z is read only by the near plane's cut)
		void encode( State&, const View&, Frame&, const pod::Matrix4f* through = NULL );
		void encodePortals( State&, const View&, Frame& ); // after the view's: each portal view's frame, and its opening in the view's
		void encodeOverlay( State&, Frame& );
		void encodeWorld( State&, const View*, Frame& ); // world text and debug lines
	#if !LIMEN_ENV_DREAMCAST
		// (the PC's) the frame as the PVR would draw it, the projected shadows' map into its texture first
		void drawReference( State&, const Frame&, limen::raster::Buffer<uint32_t>& image );
	#endif
		void forgetMaps(); // the shadow maps built and being built (the frames they were of are gone)
		// (tests) clip-space vertices sent as a draw's are: its triangles as a list, or the same triangles as strips (strip: restarts of ~0 between them)
		size_t sendForTests( ParameterList&, const pod::Vector4f* clip, const uint32_t* colors, size_t count, const uint32_t* indices, size_t n, bool strip, Cull cull, uint32_t width, uint32_t height );
		size_t volumeForTests( Frame&, const pod::Matrix4f& viewProjection, const pod::Vector3f& min, const pod::Vector3f& max, const pod::Light&, const pod::Vector3f& eye ); // a box's shadow volume (its triangles)
		bool visibilityForTests( const pod::Light*, size_t count, const pod::Vector3f& eye, const pod::Vector3f* casters, size_t corners, const pod::Vector3f* at, float* seen, size_t places ); // a depth map of the casters' triangles, read at places
	}
}
