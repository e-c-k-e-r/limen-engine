#pragma once

#include <limen/config.h>
#include <limen/ext/json/json.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/math/matrix.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/map.h>
#include <cstdint>

namespace spec { namespace uni { class Window; } }

#include <limen/utils/mesh/mesh.h>
#include <limen/utils/particles/particles.h>

namespace pod { struct Image; }
namespace limen { namespace property { struct Table; } }

// the renderer the engine talks to: a table its backend fills (as a VFS mount does), which the free functions call through
// an entry a backend does not implement yet is NULL, and nothing calls it until it does
namespace limen {
	namespace renderer {
		enum class Capture : uint8_t {
			SCENE, // the scene's output, or the Gui's layer when no scene draws
			GUI, // the Gui's own layer (menus, imgui)
			SWAPCHAIN, // what was last presented
			FEED, // the first feed's (a camera's, ViewDesc::feed) as it drew it
		};

		// the display's (window.display): the frame raised to 1 / gamma as it is shown (above 1 brighter; over a scene's light.gamma), and the
		// nits an HDR display (a linear or PQ swapchain) shows white at
		struct LIMEN_API Display {
			float gamma = 1.0f;
			float white = 80.0f;
			bool hdr = true; // an HDR output where the display has one
			static const limen::property::Table& properties();
		};

		// what the engine sets and reads itself, the same whichever backend draws; the backends see these as their own
		namespace settings {
			extern LIMEN_API uint32_t width;
			extern LIMEN_API uint32_t height;
			extern LIMEN_API uint8_t msaa;
			extern LIMEN_API Display display;
			namespace experimental {
				extern LIMEN_API bool dedicatedThread;
			}
		}
		namespace states {
			extern LIMEN_API bool rebuild;
			extern LIMEN_API bool resized;
			extern LIMEN_API bool rerecord; // every render mode records again before it next draws (what they drew changed: a drawable gone), nothing rebound or waited for
		}

		// what a backend can do, where the engine would otherwise do without or lower it itself
		struct LIMEN_API Caps {
			bool overlayShapes = false; // the overlay's signed-distance glyphs, their outlines and round boxes
			bool cubes = false; // cube textures sampled as such (else a cube's faces are six of their own)
			bool shadows = false; // lights' shadows (setShadows)
			uint32_t lights = 0; // how many dynamic lights it lights with, 0: none
			bool rt = false; // ray tracing (the path tracer, ray-traced shadows)
			bool gi = false; // the GI volume
			bool post = false; // post passes (bloom, DOF, a scene's own)
			bool upscale = false; // an upscaler (FSR)
			bool vr = false;
			bool bake = false; // lightmap baking (bake)
			// what the engine does for it
			bool motion = false; // last frame's joints (JOINTS_PREVIOUS): what moved, and how
			bool regions = false; // updateTextureRegion (else a texture is updated whole)
			bool streams = false; // a graph's "stream": "auto" streams it
			bool minified = false; // a graph's minified meshes are preferred
			bool strips = false; // a graph's meshes as strips are preferred (limen::mesh::Topology::STRIP: it draws them as they are)
			bool dtex = false; // the Dreamcast's images (.dtex, an export's dtex) are preferred: it draws the PVR's layouts as they are
			bool retained = false; // draws what it recorded until told again: a graph reloaded asks for states::rebuild
		};

		// a texture the backend created from an image, 0: none; its own until destroyed (recreated when updated)
		typedef uint32_t TextureId;
		enum class TextureUsage : uint8_t {
			COLOR,
			COVERAGE, // glyphs: their coverage in red and alpha (a backend that only modulates draws white with it in alpha)
			DATA, // read only as data, never drawn as a colour (a normal map, a mask): a backend that samples no such image keeps none, drawn as no texture
		};
		enum class TextureKind : uint8_t {
			FLAT,
			CUBE, // six faces, stacked down the image
			VOLUME, // `layers` slices, stacked down the image
			ARRAY, // `layers` of the same size, stacked down the image
		};
		enum class TextureFilter : uint8_t { NEAREST, LINEAR };
		enum class TextureAddress : uint8_t { REPEAT, MIRRORED_REPEAT, CLAMP_TO_EDGE };
		struct LIMEN_API TextureDesc {
			TextureKind kind = TextureKind::FLAT;
			TextureUsage usage = TextureUsage::COLOR;
			TextureFilter filter = TextureFilter::LINEAR;
			TextureAddress address = TextureAddress::REPEAT;
			uint32_t layers = 1; // (a cube's 6)
			bool srgb = false;
			bool mips = true;
			bool rgbe = false; // its pixels are RGBE (a lightmap): a backend that does not decode it as it draws converts its own copy
		};

		// the 2D layer over everything (the Gui's), a frame's worth
		struct LIMEN_API OverlayVertex {
			pod::Vector2f position; // the screen's pixels, y down
			pod::Vector2f uv;
			pod::Vector4f color;
			pod::Vector2f style; // x: 0 solid, 1 a signed-distance glyph, 2 its outline (y its width), 3 a glyph as it is, 4 an image (y its slot), 5 a round box
			pod::Vector4f shape; // a round box's half size, radius and edge (0: filled)
		};
		struct LIMEN_API Overlay {
			const limen::stl::vector<OverlayVertex>& vertices;
			const limen::stl::vector<uint32_t>& indices; // triangles
			const limen::stl::vector<TextureId>& textures; // [0] the glyphs, then an image's by its slot
		};

		// text in the world, a frame's worth: a quad a glyph, turned to face the eye, its signed distances drawn with an outline under each
		struct LIMEN_API WorldGlyph {
			pod::Vector3f anchor; // in the world
			pod::Vector4f box; // its corner and size from the anchor, y down: metres along the eye's right and up, or the screen's half size when `screen`
			pod::Vector4f uv; // in the atlas: top left, bottom right
			pod::Vector4f color;
			bool screen = false; // as big on the screen at any distance
			bool depth = true; // hidden behind what is in front of it
		};
		struct LIMEN_API WorldText {
			const limen::stl::vector<WorldGlyph>& glyphs;
			TextureId atlas; // the glyphs' signed distances, in red
			const pod::Matrix4f& view; // the eye's
			const pod::Matrix4f& projection;
		};

		// pictures in the world, a frame's worth (limen::effect: explosions, decals, tracers): quads of a texture in the forward pass, turned as each eye
		// that draws them sees them (a portal's too)
		struct LIMEN_API WorldSprite {
			// its quad's corners, in order round it: in the world (FIXED: a decal's); from `at`, along the eye's right and up (EYE: x, y); from `at`,
			// along `axis` and across it as the eye sees it (AXIS: y along, x across: a tracer's)
			pod::Vector3f corners[4];
			enum Facing : uint8_t { FIXED, EYE, AXIS } facing = FIXED;
			pod::Vector3f at = {}, axis = {};
			pod::Vector4f uv = { 0, 0, 1, 1 }; // its texture's: top left, bottom right
			pod::Vector4f color = { 1, 1, 1, 1 };
			TextureId texture = 0;
			enum Blend : uint8_t { ALPHA, ADDITIVE, MODULATE } blend = ALPHA; // over what is behind by its alpha; added to it (light, fire); darkening it as its texel is below grey (Source's DecalModulate)
			bool depth = true; // hidden behind what is in front of it
			bool view = false; // a view model's (a muzzle's flash): in their band of depth, hidden by the gun in front of it, over the world
			// with one: a portal's frame (Portal's PortalRefract fire): its texture a noise picture scrolled two ways, this the colours its flames take
			// (a row, dark to bright); its colour: x how bright, y how open (the hole's radius), z its static (1: the hole filled: unpaired), w the
			// time (s); its uv 0 to 1 over its quad (the opening, as Portal draws it), v down. A backend without its shader leaves it out
			TextureId ramp = 0;
			// what a backend without that shader draws for it: this picture (a ring round the opening) added over what is behind, in this colour
			TextureId ring = 0;
			pod::Vector4f tint = {};
		};
		struct LIMEN_API WorldSprites {
			const limen::stl::vector<WorldSprite>& sprites;
			const pod::Matrix4f& view; // the eye's
			const pod::Matrix4f& projection;
		};
		// its corners in the world as an eye (its view) sees it (a backend that turns them itself: the vertex shader's way)
		void LIMEN_API cornersOf( const WorldSprite&, const pod::Matrix4f& view, pod::Vector3f out[4] );

		// particles a backend moves itself (limen::particles, the GPU's), a frame's worth: each emitter's settings, where it is, what it sends out now, its
		// picture; the attractors
		struct LIMEN_API ParticleEmitterFrame {
			uint64_t owner = 0; // its entity's uid: kept from frame to frame
			pod::ParticleSettings settings;
			pod::Matrix4f model = limen::matrix::identity();
			pod::Vector3f velocity = {};
			uint64_t spawned = 0; // sent out before this frame
			uint32_t count = 0; // sent out over this frame
			TextureId texture = 0; // its picture, a sheet of columns by rows of frames in `region` of it (fps 0: over a particle's life; less: each its own at random)
			uint32_t columns = 1, rows = 1;
			float fps = 0.0f, aspect = 1.0f; // (a frame's width over its height)
			pod::Vector4f region = { 0, 0, 1, 1 }; // left, top, right, bottom
			WorldSprite::Blend blend = WorldSprite::ADDITIVE;
		};
		struct LIMEN_API Particles {
			const limen::stl::vector<ParticleEmitterFrame>& emitters;
			const limen::stl::vector<pod::ParticleAttractor>& attractors;
			float dt = 0.0f;
		};

		// debug lines and labels in the world, a frame's worth (limen::debug: the physics' shapes, drawLine, drawText)
		struct LIMEN_API DebugVertex {
			pod::Vector3f position;
			pod::Vector4f color;
		};
		struct LIMEN_API Debug {
			const limen::stl::vector<DebugVertex>& lines; // two a line
			const limen::stl::vector<WorldGlyph>& labels; // glyphs as they are (no outline), their boxes in the layout's units
			TextureId atlas; // the labels' glyphs
			bool depth = true; // hidden behind what is in front of them
			float width = 1.0f; // the lines', in pixels
		};

		// what a scene's graph draws from on the GPU: its arrays and images (later its materials, instances and drawables); the renderer's, so it lives as long as the frames that read it
		// (destroyScene lets it go, the backend frees it when they are done), 0: none
		typedef uint32_t SceneId;
		// a scene as it is drawn into the window (its render mode, its camera and settings, its shadows), drawing a SceneId (setScene), 0: none
		typedef uint32_t ViewId;
		// a post pass (vulkan: compute over the frame after its stage); a scene's override the renderer's of the same name
		typedef limen::stl::map<limen::stl::string, limen::stl::vector<double>> PostParams; // uniform members by name
		struct LIMEN_API Post {
			limen::stl::string name, shader, stage; // none: the renderer's
			int8_t enabled = -1; // -1: the renderer's
			PostParams params;
			static const limen::property::Table& properties();
		};
		struct LIMEN_API ViewDesc {
			float scale = 1.0f; // of the window's size (an upscaler's)
			uint8_t eyes = 1; // 2: stereo
			// what its fog's density is read from (Vulkan: a volume of perlin noise): its seed (-1: the process's), amplitude, size and coefficients
			struct { int64_t seed = -1; float amplitude = 1.5f; pod::Vector3ui size = { 64, 64, 64 }; pod::Vector3f coefficients = { 3, 3, 3 }; } noise;
			limen::stl::vector<Post> post; // over engine.ext.vulkan.post
			struct { limen::stl::string lighting, shadows; } pvr; // the PVR's modes, over its settings ("": its settings')
			// a feed: drawn into a texture of this size (viewTexture) each frame, not to the window: a camera that screens show (Source's point_camera);
			// its scene's other view, whose shadows, texture table and lights it shares, draws the window
			pod::Vector2ui feed = {};
		};
		// the path tracer's (a scene's `rt`, over the config's `engine.scenes.rt`)
		struct LIMEN_API RtSettings {
			float maxDistance = 256.0;
			float lightClearance = 0.75;
			float tail = 0.0;
			float extrapolate = 1.0;
			float field = 0.0;
			float lagFrom = 14.0;
			float lagOver = 28.0;
			float lagKeeps = 3.0;
			float lightShare = 0.1;
			float tailGrid = 1.0;
			uint32_t calibrate = 4;
			uint32_t split = 1;
			uint32_t sparse = 2;
			uint32_t checker = 1;
			float fireflies = 16.0;
			float skyLight = 0.0;
			uint32_t samples = 1; // paths a pixel a frame
			uint32_t paths = 1; // places a path meets
			uint32_t temporal = 0;
			bool bakedGI = true;
			bool accumulate = false;
			uint32_t accumulateLimit = 0;
			bool rebuild = false; // (once: its acceleration structure rebuilt)
		};
		// what an eye sees, in the engine's clip space
		struct LIMEN_API Eye {
			pod::Matrix4f view;
			pod::Matrix4f projection;
		};
		// projections are in the engine's clip space (y up, depth 0-1 reversed): a backend whose clip space differs converts them as it takes them (Vulkan: y down)
		struct LIMEN_API Camera {
			Eye eyes[2];
			uint8_t count = 1;
			pod::Matrix4f sky[2]; // each eye's view of the sky (a map's 3D skybox's camera)
			pod::Vector3f position;
		};
		// how a view is shaded, set when it changes
		struct LIMEN_API ViewSettings {
			pod::Vector3f ambient = {};
			float exposure = 1.0f;
			float gamma = 2.2f;
			// how the frame is shown: its curve (Curve), and its exposure found from how bright it is (Source's auto exposure; Vulkan's): the
			// brightest `bright` share of it is put at `target` (shown), unless its middle would show darker than `floor`, kept within min to max
			// and gone toward at `rate` (down up to 3 times faster); `hold` (0 and up) is held instead (a blend's), and adapted from where it is let go
			enum Curve : uint8_t { EXPONENTIAL, LINEAR }; // 1 - e^-x; the light as it is, white at 1 (Source's, the GL and PVR backends')
			uint8_t curve = EXPONENTIAL;
			struct {
				bool enabled = false;
				float min = 0.5f, max = 2.0f, rate = 1.0f;
				float bright = 0.02f, target = 0.6f, floor = 0.03f;
				float hold = -1.0f;
			} adaptation;
			struct {
				pod::Vector3f color = {};
				pod::Vector3f offset = {};
				pod::Vector2f range = {};
				float stepScale = 0.0f;
				float densityScale = 0.0f;
				float densityThreshold = 0.0f;
				float densityMultiplier = 0.0f;
				float absorption = 0.0f;
				// by the distance from the eye (a map's: Source's env_fog_controller), linearly toward its colour: from, to (metres), the most of it (0: none); not the sky
				pod::Vector3f distance = {};
				pod::Vector3f distanceColor = {};
			} fog;
			// the water the eye is under: what the whole view is seen through
			struct {
				bool under = false;
				float surface = 0.0f; // its height
				pod::Vector3f color = {}; // at `end` metres down
				float end = 0.0f;
			} water;
			uint32_t maxShadows = 0;
			uint32_t shadowSamples = 0;
			bool lightmaps = true;
			uint32_t mode = 0; // a shading mode to look at, and its parameters
			uint32_t scalar = 0;
			pod::Vector4f parameters = {};
			uint32_t frame = 0; // frames accumulated since the view last changed (all ones: every pass, as a GI warm-up wants)
			float skyScale = 0.0f; // a map's 3D skybox's scale (its camera's: what the depth of field makes of its depths), 0: none
			struct { float threshold = 1.0f, smoothness = 1.0f; uint32_t size = 1; float scale = 1.0f; } bloom; // (scale: how strong)
			struct { float distance = 7.5f, range = 40.0f, maxCoc = 0.6f, speed = 4.0f; bool autofocus = true; } dof;
			RtSettings rt;
		};
		// what the GI makes of a frame for a view's passes (limen::gi, each frame before setCamera): what moves as shapes, and whether the field and what moves are still
		struct LIMEN_API ViewGI {
			static constexpr uint32_t PROXIES = 32;
			uint32_t count = 0;
			pod::Vector4f center[PROXIES] = {}, extent[PROXIES] = {}, rotation[PROXIES] = {}, albedo[PROXIES] = {};
			bool dynamicFrozen = false;
			bool fieldIdle = false;
			uint32_t lightEpoch = 0; // what the lights' masks were computed for, 0: none
		};
		// what the eye sees through portals (limen::portal::views, each frame before setCamera): the scene again from other eyes, each kept to where its opening
		// is seen; laid out as the shaders read it (PORTALS). A view is seen through an opening in its parent's world (0: the camera's; else 1 + the view's)
		struct LIMEN_API PortalView {
			pod::Matrix4f view; // its eye's: the parent's carried through
			pod::Matrix4f back; // its world into its parent's
			pod::Matrix4f previous; // last frame's projection * view (what moved, for motion)
			pod::Vector4f eye = {}; // where its eye is; w: its parent
			pod::Vector4f parentEye = {}; // where its parent's is
			// the opening it is seen through, in the parent's world: its middle (w: 1 its whole rectangle, 0 the oval in it), its half width and half height
			// along its right and up, the way it faces
			pod::Vector4f centre = {}, right = {}, up = {}, normal = {};
		};
		// what is halfway through a portal drawn again where it comes out (its object turned through, kept to what is past the partner): the engine gives its
		// ObjectId (limen::renderer::setPortals makes it its row)
		struct LIMEN_API PortalGhost {
			pod::Matrix4f through; // the pair's: the opening's world into the partner's
			pod::Vector4f centre = {}, right = {}, up = {}, normal = {}; // the opening it is in (as PortalView's)
			pod::Vector4f exit = {}; // the partner's plane: the way it faces, and how far that way it is from the origin
			uint32_t object = 0;
			// what draws it, its mesh's (setPortals'): the backend draws that alone again for it, not the scene (the shaders read the object alone)
			uint32_t drawable = 0;
			uint32_t pad[2] = {};
		};
		struct LIMEN_API ViewPortals {
			static constexpr uint32_t MAX = 8, GHOSTS = 8;
			uint32_t count = 0, ghosts = 0, pad[2] = {};
			pod::Vector4f eye = {}; // the camera's
			pod::Vector4f sky = {}; // the 3D sky's camera (Source's sky_camera): where it is, and its scale (w; 0: none), each view's sky room seen from it as the view's eye is from the world's origin
			PortalView views[MAX];
			PortalGhost ghost[GHOSTS];
		};
		// what each eye of a view may see of its scene by the world's own visibility (a BSP's PVS, limen::region's): the boxes its world is cut into (its
		// regions', one or more each), and of them the ones each eye sees, the camera's and then each view through portals' (ViewPortals' order). A draw whose
		// box meets boxes, none of them seen by the eye drawing it, is not drawn; one meeting none is. No boxes, or an eye not given: all of it may be seen
		struct LIMEN_API ViewSeen {
			uint64_t version = 0; // which boxes (another: they are not the ones before; 0: none)
			const limen::stl::vector<pod::Vector3f>* lo = NULL, * hi = NULL; // where they are in the world, read during the call alone
			uint32_t words = 0; // an eye's bits by box, in words of 32
			uint32_t eyes = 0;
			limen::stl::vector<uint32_t> bits; // eyes x words
		};
		// a scene's arrays, laid out as the shaders read them (pod::Camera::Viewports, pod::DrawCommand, pod::Instance, pod::Material, pod::Texture, pod::Light, ...): the camera's is written by the view that draws it
		enum class SceneArray : uint8_t {
			CAMERA, TIME, DRAW_COMMANDS, INSTANCES, ADDRESSES, LOD_METADATA, JOINTS, JOINTS_PREVIOUS, OBJECTS, MATERIALS, TEXTURES, LIGHTS,
			// the static GI's (limen::gi: its bricks, their pages, radiance, lattice, surface, cascades, the lights' masks, what moves) and the path tracer's emitters
			GI_PAGES, GI_VOXELS, GI_RADIANCE, GI_LATTICE, GI_SURFACE, GI_CASCADES, GI_LIGHT_MASK, GI_DYN_DRAWS, GI_DYNAMIC, GI_DYN_RADIANCE, PT_EMITTERS,
			GI_RADIANCE_MOVING, // (the static voxels' light from what moves and dynamic lights alone: what a lightmapped surface gathers)
			PORTALS, // (ViewPortals: written by the view that draws it, as its camera)
			VERTEX_LIGHTS, // (objects' vertices' baked light, RGBE a vertex: pod::Instance::Object::vertexLight)
			COUNT,
		};
		struct LIMEN_API ByteRange {
			size_t offset = 0;
			size_t length = 0;
		};
		// a light's shadow map, the backend's while the scene gives it (setShadows, each frame: one not given is let go), drawn from its views when it is due and read through the light's entries
		// in LIGHTS, whose indexMap the engine fills in from the backend's answer (`map`)
		struct LIMEN_API Shadow {
			uint64_t owner = 0; // its light (an entity's uid): what it is kept by from one frame to the next
			uint32_t light = 0; // its first entry in LIGHTS
			uint32_t count = 0; // its entries there (0: not read this frame)
			uint32_t typeMap = 0; // how they read it (pod::Light::typeMap): 0 an entry a view, its 2D map; 1 one entry, a point light's 6 views as a cube; 2 one entry, its 6 views' 2D maps
			pod::Vector2ui size = { 512, 512 };
			struct { float constant = 0.0f, slope = 0.0f, clamp = 0.0f; } bias; // the rasterizer's depth bias when it is drawn
			bool due = true; // drawn this frame
			limen::stl::vector<Eye> views; // a spot's 1, a point's 6, a sun's cascades
			int32_t map = -1; // (setShadows' answer) its first place in the texture table, among the 2D maps (typeMap 0: an entry's is this and the entry's number after it; 2) or the cubes (1); -1: none to read (not drawn, nor drawn this frame)
		};
		// what a drawable is drawn with: a mesh the backend was given, its draws' state
		typedef uint32_t MeshId;
		typedef uint32_t DrawableId;
		enum class Cull : uint8_t { NONE, BACK, FRONT, BOTH };
		struct LIMEN_API DrawState {
			Cull cull = Cull::BACK;
			bool clockwise = true; // its front faces wind clockwise
			bool sky = false; // a map's sky geometry: drawn behind everything
			float view = 0.0f; // a view model's field of view, radians up and down: drawn from the eye over everything, with its own; 0 none
			bool forward = false; // blended: the forward pass
			bool depthWrite = true; // false: it leaves the depth as it was (one whose surfaces drawn are all added light: Source's additive ones)
			bool skinned = false;
			bool instanced = false;
			bool baking = false; // drawn into baked lightmaps too
			// its shaders as the engine resolved them (a graph's metadata, an entity's): a backend maps them to its own (Vulkan's shaders, GL's CPU modules); empty: its default
			limen::stl::string vertex = "";
			limen::stl::string fragment = "";
			limen::stl::string geometry = "";
			limen::stl::string depth = ""; // (its shadow maps' fragment)
			limen::stl::string culling = ""; // (compute)
			limen::stl::string skinning = ""; // (compute)
		};
		// lightmaps baked of a scene: which face each texel is of (its drawables created with `baking`, drawn where their lightmap UVs put them), then those lit as
		// the renderer's shading lights its surfaces, by what lights the whole world (its lights that stay, with their shadows, and paths where the device traces
		// rays), a tile of `tile` texels a side a frame; read back a layer at a time
		typedef uint32_t BakeId;
		struct LIMEN_API BakeDesc {
			pod::Vector2ui size = { 1024, 1024 };
			uint32_t layers = 1;
			uint32_t samples = 64; // paths a texel
			uint32_t bounces = 3; // places a path (0: the lights alone)
			uint32_t frame = 50; // milliseconds a frame of it aims at: what it lights a frame, a band of a page, grows or shrinks to it
			bool rays = true; // where the device traces them (false: the lights' shadow maps, and no paths)
		};

		struct LIMEN_API Backend {
			const char* name = ""; // also the key of its settings under engine.ext
			void (*configure)( ext::json::Value& ) = NULL; // reads its own settings, before initialize
			void (*initialize)() = NULL;
			void (*tick)() = NULL;
			void (*render)() = NULL;
			void (*synchronize)( uint8_t flags ) = NULL;
			void (*flush)() = NULL; // waits out the transient command buffers in flight
			void (*destroy)() = NULL;
			pod::Image (*screenshot)( Capture ) = NULL; // empty when nothing capturable is drawn
			limen::stl::string (*describe)() = NULL; // its passes and state, for the console
			bool (*lost)() = NULL; // its device was lost (or hung): it draws nothing until it is recreated (the engine restarts it)
			bool (*traces)() = NULL; // its shading traces rays now (caps().rt, and its setting): the lights' shadows are rays, not maps
			void (*lose)() = NULL; // as if its device were lost, to try the recovery (the console's `renderer lose`)
			Caps caps = {};

			// textures
			TextureId (*createTexture)( const pod::Image&, const TextureDesc& ) = NULL;
			void (*updateTexture)( TextureId, const pod::Image& ) = NULL; // all of it, recreated
			void (*updateTextureRegion)( TextureId, const pod::Image&, const pod::Vector4ui& rect, uint32_t layer ) = NULL; // the image into the rect (x, y, w, h) of a layer (a cube's face)
			void (*destroyTexture)( TextureId ) = NULL; // when the frames in flight are done with it
			TextureId (*placeholder)( TextureKind ) = NULL; // what is drawn for a texture that is not there (its own: not destroyed)

			// a frame's immediate drawing, each frame, nothing to draw included
			void (*overlay)( const Overlay& ) = NULL;
			void (*worldText)( const WorldText& ) = NULL;
			void (*debug)( const Debug& ) = NULL;
			void (*worldSprites)( const WorldSprites& ) = NULL; // (none: not drawn)
			void (*particles)( const Particles& ) = NULL; // each frame; none: limen::particles moves them on the CPU and they are world sprites

			// views
			ViewId (*createView)( const ViewDesc& ) = NULL;
			void (*destroyView)( ViewId ) = NULL;
			void (*setScale)( ViewId, float ) = NULL;
			void (*setCamera)( ViewId, const Camera& ) = NULL; // each frame
			void (*setSettings)( ViewId, const ViewSettings& ) = NULL;
			void (*setSky)( ViewId, TextureId ) = NULL; // a cube
			void (*setShadows)( ViewId, limen::stl::vector<Shadow>& ) = NULL; // each frame: answers each one's `map`
			void (*setScene)( ViewId, SceneId ) = NULL; // what it draws
			bool (*setPost)( ViewId, const limen::stl::string& pass, bool enabled, const PostParams& values ) = NULL; // false: the view has no such pass
			void (*setGI)( ViewId, const ViewGI& ) = NULL; // each frame, before setCamera
			void (*setPortals)( ViewId, const ViewPortals& ) = NULL; // each frame, before setCamera; none: what portals lead to is not seen
			void (*setSeen)( ViewId, const ViewSeen& ) = NULL; // each frame, after setPortals; none: its frustum alone leaves out what it does not see
			TextureId (*viewTexture)( ViewId ) = NULL; // a feed's (ViewDesc::feed): what it drew, the frame before's; 0 none (none: feeds are not drawn)

			// scenes
			SceneId (*createScene)() = NULL;
			void (*destroyScene)( SceneId ) = NULL;
			bool (*uploadArray)( SceneId, SceneArray, const void* data, size_t bytes, const limen::stl::vector<ByteRange>& changed ) = NULL; // changed empty: all of it; true: reallocated (bigger), what is bound to it is bound again
			bool (*downloadArray)( SceneId, SceneArray, void* data, size_t bytes ) = NULL; // what the GPU wrote to it (the lights' masks, kept in a cache): false, none
			size_t (*arrayBytes)( SceneId, SceneArray ) = NULL; // how big it is now
			size_t (*arrayLimit)() = NULL; // the most an array can be (a storage buffer's range): 0, no limit known
			void (*setImages)( SceneId, const limen::stl::vector<TextureId>& flat, const limen::stl::vector<TextureId>& cubes, int32_t sky ) = NULL; // the order pod::Texture::index counts in; sky: its place among the cubes, -1 the view's own

			// meshes and their graphics (called by the renderer's scenes, scene.h)
			MeshId (*registerMesh)( const limen::Mesh& ) = NULL; // by reference: the engine's, alive until updateMesh or destroyMesh (GL draws from its arrays)
			bool (*updateMesh)( MeshId, const limen::Mesh& ) = NULL; // its buffers again: true, recorded again
			void (*destroyMesh)( MeshId ) = NULL; // when the frames in flight are done with it
			DrawableId (*addDrawable)( SceneId, MeshId, const DrawState& ) = NULL;
			void (*removeDrawable)( DrawableId ) = NULL; // freed when the frames in flight are done with it
			void (*updateDraws)( DrawableId, const pod::DrawCommand* commands, size_t count ) = NULL; // its draw commands (copied)
			bool (*addressesOf)( DrawableId, pod::Instance::Addresses& ) = NULL; // its buffers' device addresses; false: none

			// lightmap baking (caps().bake)
			BakeId (*bake)( SceneId, const BakeDesc& ) = NULL; // starts it, 0: cannot
			uint32_t (*baked)( BakeId ) = NULL; // 1 when it is done
			pod::Image (*bakedLayer)( BakeId, uint32_t layer ) = NULL; // a lightmap, read back
			void (*destroyBake)( BakeId ) = NULL; // when the frames in flight are done with it
		};

		extern LIMEN_API const Backend* backend; // the one in use: the one selected, else the first registered
		extern LIMEN_API spec::uni::Window* window; // what it draws to (the client's; a null window when headless), taken at initialize
		bool LIMEN_API registerBackend( const Backend& );
		bool LIMEN_API select( const limen::stl::string& name ); // the registered one of that name is the one in use; false: none is (it stays)
		limen::stl::vector<limen::stl::string> LIMEN_API backends(); // the names of the ones built in
		// asks for the renderer to be recreated at the next frame's start (named: that one instead, a swap); the engine does it (limen::tick)
		void LIMEN_API restart( const limen::stl::string& name = "" );
		bool LIMEN_API restartAsked( limen::stl::string& name ); // and forgets it: true once for each ask

		inline void configure( ext::json::Value& json ) { backend->configure( json ); }
		inline void initialize() { backend->initialize(); }
		inline void tick() { backend->tick(); }
		inline void render() { backend->render(); }
		inline void synchronize( uint8_t flags = 0b11 ) { backend->synchronize( flags ); }
		inline void flush() { backend->flush(); }
		inline void destroy() { backend->destroy(); }
		pod::Image LIMEN_API screenshot( Capture capture = Capture::SCENE );
		inline bool lost() { return backend->lost && backend->lost(); }
		inline bool traces() { return backend->traces && backend->traces(); }
		inline bool lose() { if ( !backend->lose ) return false; backend->lose(); return true; }
		inline limen::stl::string describe() { return backend->describe ? backend->describe() : limen::stl::string(); }
		inline const Caps& caps() { return backend->caps; }

		inline TextureId createTexture( const pod::Image& image, const TextureDesc& desc ) { return backend->createTexture( image, desc ); }
		inline TextureId createTexture( const pod::Image& image, TextureUsage usage = TextureUsage::COLOR ) { TextureDesc desc; desc.usage = usage; return backend->createTexture( image, desc ); }
		inline void updateTexture( TextureId texture, const pod::Image& image ) { backend->updateTexture( texture, image ); }
		inline void updateTextureRegion( TextureId texture, const pod::Image& image, const pod::Vector4ui& rect, uint32_t layer = 0 ) { backend->updateTextureRegion( texture, image, rect, layer ); }
		inline void destroyTexture( TextureId texture ) { if ( texture ) backend->destroyTexture( texture ); }
		inline TextureId placeholder( TextureKind kind = TextureKind::FLAT ) { return backend->placeholder( kind ); }

		inline void overlay( const Overlay& frame ) { backend->overlay( frame ); }
		inline void worldText( const WorldText& frame ) { backend->worldText( frame ); }
		inline void debug( const Debug& frame ) { backend->debug( frame ); }
		inline void worldSprites( const WorldSprites& frame ) { if ( backend->worldSprites ) backend->worldSprites( frame ); }
		inline bool movesParticles() { return backend && backend->particles; }
		inline void particles( const Particles& frame ) { if ( backend->particles ) backend->particles( frame ); }

		inline ViewId createView( const ViewDesc& desc ) { return backend->createView( desc ); }
		inline void destroyView( ViewId view ) { if ( view ) backend->destroyView( view ); }
		inline void setScale( ViewId view, float scale ) { backend->setScale( view, scale ); }
		inline void setCamera( ViewId view, const Camera& camera ) { backend->setCamera( view, camera ); }
		inline void setSettings( ViewId view, const ViewSettings& settings ) { backend->setSettings( view, settings ); }
		inline void setSky( ViewId view, TextureId cube ) { backend->setSky( view, cube ); }
		inline void setShadows( ViewId view, limen::stl::vector<Shadow>& shadows ) { backend->setShadows( view, shadows ); }
		inline void setScene( ViewId view, SceneId scene ) { backend->setScene( view, scene ); }
		inline bool setPost( ViewId view, const limen::stl::string& pass, bool enabled, const PostParams& values ) { return backend->setPost && backend->setPost( view, pass, enabled, values ); }
		inline void setGI( ViewId view, const ViewGI& gi ) { if ( backend->setGI ) backend->setGI( view, gi ); }
		inline TextureId viewTexture( ViewId view ) { return view && backend->viewTexture ? backend->viewTexture( view ) : 0; }
		inline bool drawsFeeds() { return backend && backend->viewTexture; }

		inline SceneId createScene() { return backend->createScene(); }
		extern LIMEN_API size_t initialBufferElements; // a scene's storage arrays' first size, elements: `engine.graph.initial buffer elements`
		void LIMEN_API destroyScene( SceneId scene ); // (its layout too, scene.cpp)
		inline bool uploadArray( SceneId scene, SceneArray array, const void* data, size_t bytes, const limen::stl::vector<ByteRange>& changed = {} ) { return scene && backend->uploadArray( scene, array, data, bytes, changed ); }
		inline bool downloadArray( SceneId scene, SceneArray array, void* data, size_t bytes ) { return scene && backend->downloadArray && backend->downloadArray( scene, array, data, bytes ); }
		inline size_t arrayBytes( SceneId scene, SceneArray array ) { return scene && backend->arrayBytes ? backend->arrayBytes( scene, array ) : 0; }
		inline size_t arrayLimit() { return backend->arrayLimit ? backend->arrayLimit() : 0; }
		inline void setImages( SceneId scene, const limen::stl::vector<TextureId>& flat, const limen::stl::vector<TextureId>& cubes, int32_t sky = -1 ) { backend->setImages( scene, flat, cubes, sky ); }

		inline MeshId registerMesh( const limen::Mesh& mesh ) { return backend->registerMesh( mesh ); }
		bool LIMEN_API updateMesh( MeshId id, const limen::Mesh& mesh ); // (its graphics' addresses again, scene.cpp)
		void LIMEN_API destroyMesh( MeshId id ); // (its graphics too, scene.cpp)

		inline BakeId bake( SceneId scene, const BakeDesc& desc ) { return scene && backend->bake ? backend->bake( scene, desc ) : 0; }
		inline uint32_t baked( BakeId id ) { return id && backend->baked ? backend->baked( id ) : 0; }
		pod::Image LIMEN_API bakedLayer( BakeId id, uint32_t layer );
		inline void destroyBake( BakeId id ) { if ( id && backend->destroyBake ) backend->destroyBake( id ); }
	}
}
