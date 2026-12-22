#pragma once

// the PVR backend's own: what its files share, kept out of the public headers
#include <uf/ext/pvr/formats.h>
#include <uf/ext/pvr/stream.h>
#include <uf/ext/pvr/vram.h>
#include <uf/utils/renderer/backend.h>
#include <uf/utils/raster/raster.h>
#include <uf/utils/mesh/mesh.h>
#include <uf/utils/mesh/skinning.h>
#include <uf/utils/mesh/lighting.h>
#include <uf/utils/image/image.h>
#include <mutex>

namespace pod { struct Light; }

namespace ext {
	namespace pvr {
		// what the engine holds an id of: a slot and its generation (one more each time what was there is let go), so an id of one let go is no other's
		template<typename T>
		struct Pool {
			static constexpr uint32_t SLOT_BITS = 20, SLOT_MASK = ( 1u << SLOT_BITS ) - 1;
			struct Slot { T value{}; uint32_t generation = 1; bool live = false; };
			uf::stl::vector<Slot> slots = uf::stl::vector<Slot>( 1 ); // [0]: none
			uf::stl::vector<uint32_t> unused;

			uint32_t add( const T& value ) {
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
			void clear() { slots.clear(); slots.resize( 1 ); unused.clear(); }
		};

		struct Texture {
			uf::renderer::TextureDesc desc;
			TextureLayout layout;
			uint32_t memory = vram::NONE; // its place in video memory, NONE: nothing the PVR can draw
			TextureLayout faces[6]; // a cube's, each a texture of its own (+x -x +y -y +z -z)
			uint32_t faceMemory[6] = { vram::NONE, vram::NONE, vram::NONE, vram::NONE, vram::NONE, vram::NONE };
			uf::stl::vector<uint8_t> alpha; // a coverage one's alpha as uploaded (layout's size, row by row): the source of world text's masks
			uint32_t version = 0; // one more each time it is uploaded
		};
		struct Scene {
			uf::stl::vector<uint8_t> arrays[(size_t) uf::renderer::SceneArray::COUNT]; // the ones the frame reads, as the engine gave them
			uf::stl::vector<uf::renderer::TextureId> flat, cubes; // its images (setImages): pod::Texture::index counts in flat
		};
		struct Mesh {
			const uf::Mesh* mesh = NULL; // the engine's, alive and as it was given until updateMesh or destroyMesh
			uf::stl::vector<uint32_t> reached; // each draw's: how many of its vertices its indices reach (built at its first frame)
			uf::mesh::Skin skin; // (a skinned one's, built at its first frame)
			uf::stl::vector<pod::Vector3f> normals; // its geometry's, when it has none (a minified one) and is lit, built at its first lit frame (uf::mesh::normalsOf)
			uf::stl::vector<uf::stl::vector<uint32_t>> strips; // each draw's triangles as strips (meshopt's, a restart between two), built at its first frame; a mesh of strips' own, widened when its indices are narrower
			// each draw's triangles, fewer (meshopt's simplified), as a shadow map draws it, built at its first: its corners (the draw's vertices it uses) and its
			// triangles of them
			struct Silhouette { uf::stl::vector<uint32_t> corners, triangles; };
			uf::stl::vector<Silhouette> silhouettes;
			uint32_t version = 1; // one more each time it is updated
		};
		struct Drawable {
			uf::renderer::SceneId scene = 0;
			uf::renderer::MeshId mesh = 0;
			uf::renderer::DrawState state;
			uf::stl::vector<pod::DrawCommand> commands; // the renderer's (updateDraws), read instead of the mesh's; none yet: not drawn
			// each draw's instances' vertices' light as last lit (uf::mesh::displayedRGB, its top byte set once lit), kept while what lights them is the same:
			// its draw of its mesh as it was, its lights as they are read in its object's space (so its transform's too)
			struct Lit { uf::mesh::Lighting by; uint32_t version = 0, draw = ~0u, pose = 0; uf::stl::vector<uint32_t> light; };
			uf::stl::vector<Lit> lit;
			// each draw's instances' places (and normals) as last skinned, of one skinned less often than each frame (settings::skinFarEvery): the frame it was
			// skinned, of its draw of its mesh as it was, and how many times (its light is kept while they are the same: Lit::pose)
			struct Posed { uint32_t version = 0, draw = ~0u, frame = 0, skinned = 0; bool turned = false; uf::stl::vector<pod::Vector3f> positions, normals; };
			uf::stl::vector<Posed> posed;
		};
		constexpr uint32_t LIGHTS = 4; // a draw's strongest, lit on its vertices: its caps' `lights`, the encoder's own whatever backend is current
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
			// a mode by its name (false: none of them, `out` as it was)
			bool lightingOf( const uf::stl::string& name, Lighting& out );
			bool shadowsOf( const uf::stl::string& name, Shadows& out );
		}

		struct View {
			uf::renderer::Camera camera;
			uf::renderer::ViewSettings settings;
			uf::renderer::SceneId scene = 0;
			uf::renderer::TextureId sky = 0; // a cube, drawn behind everything
			// the scene's own modes (its metadata's `pvr`: `lighting`, `shadows`), else the settings'
			bool ownLighting = false, ownShadows = false;
			settings::Lighting lighting = settings::Lighting::DIRECTIONAL;
			settings::Shadows shadows = settings::Shadows::OFF;
			settings::Lighting lightingMode() const { return ownLighting ? lighting : settings::lighting; }
			settings::Shadows shadowsMode() const { return ownShadows ? shadows : settings::shadows; }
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
			uf::stl::vector<Retired> retired;
			struct {
				uf::stl::vector<uf::renderer::OverlayVertex> vertices;
				uf::stl::vector<uint32_t> indices;
				uf::stl::vector<uf::renderer::TextureId> textures;
			} overlay; // the Gui's layer, the frame's (uf::renderer::overlay)
			struct {
				uf::stl::vector<uf::renderer::WorldGlyph> glyphs;
				uf::renderer::TextureId atlas = 0;
				pod::Matrix4f view, projection;
			} worldText; // the frame's (uf::renderer::worldText)
			struct {
				uf::stl::vector<uf::renderer::DebugVertex> lines;
				uf::stl::vector<uf::renderer::WorldGlyph> labels;
				uf::renderer::TextureId atlas = 0;
				bool depth = true;
				float width = 1.0f;
			} debug; // the frame's (uf::renderer::debug)
			// world text's masks: its atlas's signed distances cut at the outline's and the fill's (one punch-through reference serves the frame)
			struct {
				uf::renderer::TextureId atlas = 0;
				uint32_t version = 0;
				TextureLayout edge, fill;
				uint32_t edgeMemory = vram::NONE, fillMemory = vram::NONE;
			} textMasks;
			// blob shadows' texture: a soft dark disc (its middle the shadow scale), white past its edge
			struct { uint8_t scale = 0; TextureLayout layout; uint32_t memory = vram::NONE; } blob;
			// render-to-texture shadows' map: a frame of its own (the casters flat on white), drawn into its texture before the frame that reads it
			struct { Frame frame; TextureLayout layout; uint32_t memory = vram::NONE; bool drawn = false; } shadowMap;
			Frame frame; // the last one sent
			uf::raster::Buffer<uint32_t> image; // what the reference drew of it (the PC's)
			struct { size_t headers = 0, vertices = 0, items = 0; } counts; // the last frame's
			struct { size_t now = 0, most = 0; } texels; // bytes of images it holds in main memory (coverage ones' alpha, a conversion's scratch): now, and at most
		};
		State& state();

		// resources.cpp
		uf::renderer::TextureId createTexture( const pod::Image&, const uf::renderer::TextureDesc& );
		void updateTexture( uf::renderer::TextureId, const pod::Image& );
		void destroyTexture( uf::renderer::TextureId );
		void releaseAll(); // every resource let go (destroy)
		void tickRetired( bool all );

		uf::renderer::ViewId createView( const uf::renderer::ViewDesc& );
		void destroyView( uf::renderer::ViewId );
		void setSky( uf::renderer::ViewId, uf::renderer::TextureId );
		void setCamera( uf::renderer::ViewId, const uf::renderer::Camera& );
		void setSettings( uf::renderer::ViewId, const uf::renderer::ViewSettings& );
		void setScene( uf::renderer::ViewId, uf::renderer::SceneId );

		uf::renderer::SceneId createScene();
		void destroyScene( uf::renderer::SceneId );
		bool uploadArray( uf::renderer::SceneId, uf::renderer::SceneArray, const void* data, size_t bytes, const uf::stl::vector<uf::renderer::ByteRange>& changed );
		void setImages( uf::renderer::SceneId, const uf::stl::vector<uf::renderer::TextureId>& flat, const uf::stl::vector<uf::renderer::TextureId>& cubes, int32_t sky );

		uf::renderer::MeshId registerMesh( const uf::Mesh& );
		bool updateMesh( uf::renderer::MeshId, const uf::Mesh& );
		void destroyMesh( uf::renderer::MeshId );
		uf::renderer::DrawableId addDrawable( uf::renderer::SceneId, uf::renderer::MeshId, const uf::renderer::DrawState& );
		void removeDrawable( uf::renderer::DrawableId );
		void updateDraws( uf::renderer::DrawableId, const pod::DrawCommand* commands, size_t count );

		// frame.cpp: a frame of TA parameters (under the state's lock): begun, a view's scene, the Gui's layer over it
		void begin( State&, Frame& );
		void encode( State&, const View&, Frame& );
		void encodeOverlay( State&, Frame& );
		void encodeWorld( State&, const View*, Frame& ); // world text and debug lines
	#if !UF_ENV_DREAMCAST
		// (the PC's) the frame as the PVR would draw it, the projected shadows' map into its texture first
		void drawReference( State&, const Frame&, uf::raster::Buffer<uint32_t>& image );
	#endif
		void forgetMaps(); // the shadow maps built and being built (the frames they were of are gone)
		// (tests) clip-space vertices sent as a draw's are: its triangles as a list, or the same triangles as strips (strip: restarts of ~0 between them)
		size_t sendForTests( ParameterList&, const pod::Vector4f* clip, const uint32_t* colors, size_t count, const uint32_t* indices, size_t n, bool strip, Cull cull, uint32_t width, uint32_t height );
		size_t volumeForTests( Frame&, const pod::Matrix4f& viewProjection, const pod::Vector3f& min, const pod::Vector3f& max, const pod::Light&, const pod::Vector3f& eye ); // a box's shadow volume (its triangles)
		bool visibilityForTests( const pod::Light*, size_t count, const pod::Vector3f& eye, const pod::Vector3f* casters, size_t corners, const pod::Vector3f* at, float* seen, size_t places ); // a depth map of the casters' triangles, read at places
	}
}
