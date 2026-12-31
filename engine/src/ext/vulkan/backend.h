#pragma once

// the backend's own: what its files share, kept out of its public header (which much of the engine includes)
#include <limen/ext/vulkan/vulkan.h>
#include <limen/utils/renderer/backend.h>

namespace ext {
	namespace vulkan {
		// the engine's clip space (y up) as Vulkan's (y down): what every projection it is given is drawn with
		inline pod::Matrix4f clipped( pod::Matrix4f projection ) { for ( int c = 0; c < 4; ++c ) projection( 1, c ) = -projection( 1, c ); return projection; }

		// the surface it draws to, from what the window is (surface.cpp)
		limen::stl::vector<limen::stl::string> LIMEN_API surfaceExtensions( const limen::Window::Native&, bool validation );
		void LIMEN_API createSurface( VkInstance, const limen::Window::Native&, VkSurfaceKHR& );

		// its limen::renderer::Backend table's entries (backend.cpp-like: vulkan.cpp registers them), declared here so a step that adds one rebuilds only this backend
		limen::stl::string LIMEN_API describe();

		limen::renderer::TextureId LIMEN_API createTexture( const pod::Image&, const limen::renderer::TextureDesc& );
		void LIMEN_API updateTexture( limen::renderer::TextureId, const pod::Image& );
		void LIMEN_API updateTextureRegion( limen::renderer::TextureId, const pod::Image&, const pod::Vector4ui& rect, uint32_t layer );
		void LIMEN_API destroyTexture( limen::renderer::TextureId );
		limen::renderer::TextureId LIMEN_API placeholder( limen::renderer::TextureKind );
		bool LIMEN_API textureOf( limen::renderer::TextureId, ext::vulkan::Texture& alias ); // (an alias of what it is: none, false)
		VkDescriptorImageInfo LIMEN_API textureInfo( limen::renderer::TextureId, limen::renderer::TextureKind ); // (what a table slot of that kind holds for it: the empty one of its kind if it is not one)

		void LIMEN_API initializeOverlay(); // the Gui's render mode
		void LIMEN_API overlay( const limen::renderer::Overlay& );
		void LIMEN_API destroyOverlay();
		void LIMEN_API worldText( const limen::renderer::WorldText& );
		void LIMEN_API debug( const limen::renderer::Debug& );
		void LIMEN_API worldSprites( const limen::renderer::WorldSprites& );
		void LIMEN_API particles( const limen::renderer::Particles& );

		limen::renderer::ViewId LIMEN_API createView( const limen::renderer::ViewDesc& );
		void LIMEN_API destroyView( limen::renderer::ViewId );
		void LIMEN_API tickViews( bool all = false ); // destroys the views given back a tick ago (all: every view, at the end)
		void LIMEN_API tickRayTracing(); // a view's TLAS, rebuilt when what its scene's drawables and arrays hold changed (before the frame is recorded)
		void LIMEN_API setScale( limen::renderer::ViewId, float );
		void LIMEN_API setCamera( limen::renderer::ViewId, const limen::renderer::Camera& );
		void LIMEN_API setSettings( limen::renderer::ViewId, const limen::renderer::ViewSettings& );
		void LIMEN_API setSky( limen::renderer::ViewId, limen::renderer::TextureId );
		void LIMEN_API setShadows( limen::renderer::ViewId, limen::stl::vector<limen::renderer::Shadow>& );
		void LIMEN_API setScene( limen::renderer::ViewId, limen::renderer::SceneId );
		bool LIMEN_API setPost( limen::renderer::ViewId, const limen::stl::string& pass, bool enabled, const limen::renderer::PostParams& values );
		void LIMEN_API setGI( limen::renderer::ViewId, const limen::renderer::ViewGI& );
		void LIMEN_API setPortals( limen::renderer::ViewId, const limen::renderer::ViewPortals& );
		limen::renderer::TextureId LIMEN_API viewTexture( limen::renderer::ViewId ); // a feed's (ViewDesc::feed)
		bool LIMEN_API viewImageCounts( limen::renderer::ViewId, uint32_t& flat, uint32_t& cube ); // (its scene's images: what its table has before the shadow maps)

		limen::renderer::SceneId LIMEN_API createScene();
		void LIMEN_API destroyScene( limen::renderer::SceneId );
		bool LIMEN_API uploadArray( limen::renderer::SceneId, limen::renderer::SceneArray, const void* data, size_t bytes, const limen::stl::vector<limen::renderer::ByteRange>& changed );
		void LIMEN_API setImages( limen::renderer::SceneId, const limen::stl::vector<limen::renderer::TextureId>& flat, const limen::stl::vector<limen::renderer::TextureId>& cubes, int32_t sky );
		bool LIMEN_API downloadArray( limen::renderer::SceneId, limen::renderer::SceneArray, void* data, size_t bytes );
		size_t LIMEN_API arrayBytes( limen::renderer::SceneId, limen::renderer::SceneArray );
		size_t LIMEN_API arrayLimit();
		bool LIMEN_API sceneImages( limen::renderer::SceneId, limen::stl::vector<limen::renderer::TextureId>& flat, limen::stl::vector<limen::renderer::TextureId>& cubes, int32_t& sky ); // (its view's table's images)
		bool LIMEN_API sceneLive( limen::renderer::SceneId );
		// the fog's noise of the view that draws it (setScene: none yet, the empty one), what its drawables' shaders read as samplerNoise
		void LIMEN_API setSceneNoise( limen::renderer::SceneId, const ext::vulkan::Texture3D& );
		ext::vulkan::Texture3D LIMEN_API sceneNoise( limen::renderer::SceneId );
		// its view's uniforms (the deferred pass's: its eyes and settings), what its drawables' shaders read as `ubo` (the forward pass's fog)
		void LIMEN_API setSceneSettings( limen::renderer::SceneId, const ext::vulkan::Buffer& );
		const ext::vulkan::Buffer& LIMEN_API sceneSettings( limen::renderer::SceneId );
		size_t LIMEN_API arraySent( limen::renderer::SceneId, limen::renderer::SceneArray, uint64_t* version = NULL ); // (the bytes it was last sent; a version that is one more each time it is, LIGHTS with ray tracing on each time it differs)
		bool LIMEN_API sceneTraced( limen::renderer::SceneId, uint64_t& version, limen::stl::vector<pod::Instance>&, limen::stl::vector<pod::Matrix4f>& models, limen::stl::vector<int32_t>& notOpaque ); // (what its TLAS is built from: false when none of it was sent since `version`)
		void LIMEN_API tickScenes( bool all = false ); // frees the ones let go of a tick ago (all: every one, at the end)
		void LIMEN_API releaseShadows( limen::renderer::ViewId ); // (a view's, when it is given back)
		void LIMEN_API tickShadows( bool all = false ); // their cameras, after the renderer's tick; destroys the ones let go of a tick ago (all: every one, at the end)
		bool LIMEN_API isShadowCaster( const ext::vulkan::RenderMode* ); // (its camera is its own: the scene's render is not run for it)
		void LIMEN_API shadowMaps( limen::renderer::ViewId, limen::stl::vector<ext::vulkan::Texture2D>& flat, limen::stl::vector<ext::vulkan::TextureCube>& cube ); // (the ones it reads this frame, in the order of their places)

		limen::renderer::MeshId LIMEN_API registerMesh( const limen::Mesh& );
		bool LIMEN_API updateMesh( limen::renderer::MeshId, const limen::Mesh& );
		void LIMEN_API destroyMesh( limen::renderer::MeshId );
		limen::renderer::DrawableId LIMEN_API addDrawable( limen::renderer::SceneId, limen::renderer::MeshId, const limen::renderer::DrawState& );
		void LIMEN_API removeDrawable( limen::renderer::DrawableId );
		void LIMEN_API updateDraws( limen::renderer::DrawableId, const pod::DrawCommand* commands, size_t count );
		bool LIMEN_API addressesOf( limen::renderer::DrawableId, pod::Instance::Addresses& );
		void LIMEN_API drawableGraphics( limen::stl::vector<ext::vulkan::Graphic*>&, bool initialized = true, limen::renderer::SceneId scene = 0 ); // (what the render modes record, with the entities' own graphics; of one scene, or all)
		ext::vulkan::Graphic* LIMEN_API drawableGraphic( limen::renderer::DrawableId ); // one drawable's (NULL: none of that id)
		void LIMEN_API tickDrawables( bool all = false ); // rebinds to reallocated arrays, destroys the ones given up a while ago (all: every one, at the end)
		Graphics* LIMEN_API immediatesOf( limen::renderer::SceneId scene ); // the world text's and the debug's graphics of a scene (created on first ask), NULL: no scene
		void LIMEN_API immediateGraphics( limen::stl::vector<ext::vulkan::Graphic*>&, bool initialized = true ); // (what the render modes record, with the drawables)
		void LIMEN_API tickImmediates( bool all = false ); // a set of a scene let go of is destroyed a few ticks on (all: every one, at the end)
		// a graphic newly made ready to draw: its pipelines bound in each render mode that draws it, and those modes alone recorded again (slot by
		// slot where they can), not every mode rebuilt (its sets are new: nothing in use changes)
		void LIMEN_API adoptGraphic( ext::vulkan::Graphic& );
		// a graphic whose buffers were made again (its mesh outgrew them): the modes that draw it record again (slot by slot where they can), not
		// every mode rebuilt; its old buffers are retired after the frames in flight, and only its commands hold them (none of its sets)
		void LIMEN_API rerecordGraphic( const ext::vulkan::Graphic& );
		void LIMEN_API rebindDrawables( limen::renderer::SceneId ); // (a scene's, bound again: what they bake into changed)
		void LIMEN_API releaseRenderModeDrawables( const limen::stl::string& name ); // (every drawable's pipelines and sets for a render mode that is gone)

		limen::renderer::BakeId LIMEN_API bake( limen::renderer::SceneId, const limen::renderer::BakeDesc& );
		uint32_t LIMEN_API baked( limen::renderer::BakeId ); // (1: done)
		pod::Image LIMEN_API bakedLayer( limen::renderer::BakeId, uint32_t layer );
		void LIMEN_API destroyBake( limen::renderer::BakeId );
		void LIMEN_API tickBakes( bool all = false ); // moves the bake that is going on along (its surface pass, then its tiles), destroys the ones given back a tick ago (all: every one, at the end)
		// a bake's descriptor set (BAKE_SET: its images and the tile it lights), and its layout (created with the first bake)
		VkDescriptorSetLayout LIMEN_API bakeSetLayout();
		VkDescriptorSet LIMEN_API bakeSet();
		// what a scene's bake has its shading do this frame: a tile of this side (0: nothing), with rays or without; a frame submitted with it reports it (bakeShaded)
		struct BakeShading { uint32_t width = 0, height = 0; bool traces = false; }; // (what a frame of it lights: a band of a page)
		BakeShading LIMEN_API bakeShading( limen::renderer::SceneId );
		void LIMEN_API bakeShaded( limen::renderer::SceneId );
		bool LIMEN_API canTrace(); // the device traces rays (ray queries and acceleration structures)
		bool LIMEN_API tracing(); // rays are traced: by the renderer's shading (`rt`), or by a bake's
		void LIMEN_API traceDrawables( limen::renderer::SceneId ); // a scene's drawables' bottom structures, the ones that have none (a bake that traces with `rt` off)
	}
}
