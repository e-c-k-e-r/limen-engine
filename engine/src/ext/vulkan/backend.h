#pragma once

// the backend's own: what its files share, kept out of its public header (which much of the engine includes)
#include <uf/ext/vulkan/vulkan.h>
#include <uf/utils/renderer/backend.h>

namespace ext {
	namespace vulkan {
		// the engine's clip space (y up) as Vulkan's (y down): what every projection it is given is drawn with
		inline pod::Matrix4f clipped( pod::Matrix4f projection ) { for ( int c = 0; c < 4; ++c ) projection( 1, c ) = -projection( 1, c ); return projection; }

		// the surface it draws to, from what the window is (surface.cpp)
		uf::stl::vector<uf::stl::string> UF_API surfaceExtensions( const uf::Window::Native&, bool validation );
		void UF_API createSurface( VkInstance, const uf::Window::Native&, VkSurfaceKHR& );

		// its uf::renderer::Backend table's entries (backend.cpp-like: vulkan.cpp registers them), declared here so a step that adds one rebuilds only this backend
		uf::stl::string UF_API describe();

		uf::renderer::TextureId UF_API createTexture( const uf::Image&, const uf::renderer::TextureDesc& );
		void UF_API updateTexture( uf::renderer::TextureId, const uf::Image& );
		void UF_API updateTextureRegion( uf::renderer::TextureId, const uf::Image&, const pod::Vector4ui& rect, uint32_t layer );
		void UF_API destroyTexture( uf::renderer::TextureId );
		uf::renderer::TextureId UF_API placeholder( uf::renderer::TextureKind );
		bool UF_API textureOf( uf::renderer::TextureId, ext::vulkan::Texture& alias ); // (an alias of what it is: none, false)
		VkDescriptorImageInfo UF_API textureInfo( uf::renderer::TextureId, uf::renderer::TextureKind ); // (what a table slot of that kind holds for it: the empty one of its kind if it is not one)

		void UF_API initializeOverlay(); // the Gui's render mode
		void UF_API overlay( const uf::renderer::Overlay& );
		void UF_API destroyOverlay();
		void UF_API worldText( const uf::renderer::WorldText& );
		void UF_API debug( const uf::renderer::Debug& );

		uf::renderer::ViewId UF_API createView( const uf::renderer::ViewDesc& );
		void UF_API destroyView( uf::renderer::ViewId );
		void UF_API tickViews( bool all = false ); // destroys the views given back a tick ago (all: every view, at the end)
		void UF_API tickRayTracing(); // a view's TLAS, made again when what its scene's drawables and arrays hold changed (before the frame is recorded)
		void UF_API setScale( uf::renderer::ViewId, float );
		void UF_API setCamera( uf::renderer::ViewId, const uf::renderer::Camera& );
		void UF_API setSettings( uf::renderer::ViewId, const uf::renderer::ViewSettings& );
		void UF_API setSky( uf::renderer::ViewId, uf::renderer::TextureId );
		void UF_API setShadows( uf::renderer::ViewId, uf::stl::vector<uf::renderer::Shadow>& );
		void UF_API setScene( uf::renderer::ViewId, uf::renderer::SceneId );
		bool UF_API setPost( uf::renderer::ViewId, const uf::stl::string& pass, bool enabled, const uf::renderer::PostParams& values );
		void UF_API setGI( uf::renderer::ViewId, const uf::renderer::ViewGI& );
		bool UF_API viewImageCounts( uf::renderer::ViewId, uint32_t& flat, uint32_t& cube ); // (its scene's images: what its table has before the shadow maps)

		uf::renderer::SceneId UF_API createScene();
		void UF_API destroyScene( uf::renderer::SceneId );
		bool UF_API uploadArray( uf::renderer::SceneId, uf::renderer::SceneArray, const void* data, size_t bytes, const uf::stl::vector<uf::renderer::ByteRange>& changed );
		void UF_API setImages( uf::renderer::SceneId, const uf::stl::vector<uf::renderer::TextureId>& flat, const uf::stl::vector<uf::renderer::TextureId>& cubes, int32_t sky );
		bool UF_API downloadArray( uf::renderer::SceneId, uf::renderer::SceneArray, void* data, size_t bytes );
		size_t UF_API arrayBytes( uf::renderer::SceneId, uf::renderer::SceneArray );
		size_t UF_API arrayLimit();
		bool UF_API sceneImages( uf::renderer::SceneId, uf::stl::vector<uf::renderer::TextureId>& flat, uf::stl::vector<uf::renderer::TextureId>& cubes, int32_t& sky ); // (what its view's table is made of)
		bool UF_API sceneLive( uf::renderer::SceneId );
		// the fog's noise of the view that draws it (setScene: none yet, the empty one), what its drawables' shaders read as samplerNoise
		void UF_API setSceneNoise( uf::renderer::SceneId, const ext::vulkan::Texture3D& );
		ext::vulkan::Texture3D UF_API sceneNoise( uf::renderer::SceneId );
		// its view's uniforms (the deferred pass's: its eyes and settings), what its drawables' shaders read as `ubo` (the forward pass's fog)
		void UF_API setSceneSettings( uf::renderer::SceneId, const ext::vulkan::Buffer& );
		const ext::vulkan::Buffer& UF_API sceneSettings( uf::renderer::SceneId );
		size_t UF_API arraySent( uf::renderer::SceneId, uf::renderer::SceneArray, uint64_t* version = NULL ); // (the bytes it was last sent; a version that is one more each time it is, LIGHTS with ray tracing on each time it differs)
		bool UF_API sceneTraced( uf::renderer::SceneId, uint64_t& version, uf::stl::vector<pod::Instance>&, uf::stl::vector<pod::Matrix4f>& models, uf::stl::vector<int32_t>& notOpaque ); // (what its TLAS is made of: false when none of it was sent since `version`)
		void UF_API tickScenes( bool all = false ); // frees the ones let go of a tick ago (all: every one, at the end)
		void UF_API releaseShadows( uf::renderer::ViewId ); // (a view's, when it is given back)
		void UF_API tickShadows( bool all = false ); // their cameras, after the renderer's tick; destroys the ones let go of a tick ago (all: every one, at the end)
		bool UF_API isShadowCaster( const ext::vulkan::RenderMode* ); // (its camera is its own: the scene's render is not run for it)
		void UF_API shadowMaps( uf::renderer::ViewId, uf::stl::vector<ext::vulkan::Texture2D>& flat, uf::stl::vector<ext::vulkan::TextureCube>& cube ); // (the ones it reads this frame, in the order of their places)

		uf::renderer::MeshId UF_API registerMesh( const uf::Mesh& );
		bool UF_API updateMesh( uf::renderer::MeshId, const uf::Mesh& );
		void UF_API destroyMesh( uf::renderer::MeshId );
		uf::renderer::DrawableId UF_API addDrawable( uf::renderer::SceneId, uf::renderer::MeshId, const uf::renderer::DrawState& );
		void UF_API removeDrawable( uf::renderer::DrawableId );
		void UF_API updateDraws( uf::renderer::DrawableId, const pod::DrawCommand* commands, size_t count );
		bool UF_API addressesOf( uf::renderer::DrawableId, pod::Instance::Addresses& );
		void UF_API drawableGraphics( uf::stl::vector<ext::vulkan::Graphic*>&, bool initialized = true, uf::renderer::SceneId scene = 0 ); // (what the render modes record, with the entities' own graphics; of one scene, or all)
		void UF_API tickDrawables( bool all = false ); // binds again what a remade array has, destroys the ones given up a while ago (all: every one, at the end)
		Graphics* UF_API immediatesOf( uf::renderer::SceneId scene ); // the world text's and the debug's graphics of a scene (made as asked for), NULL: no scene
		void UF_API immediateGraphics( uf::stl::vector<ext::vulkan::Graphic*>&, bool initialized = true ); // (what the render modes record, with the drawables)
		void UF_API tickImmediates( bool all = false ); // a set of a scene let go of is destroyed a few ticks on (all: every one, at the end)
		void UF_API rebindDrawables( uf::renderer::SceneId ); // (a scene's, bound again: what they bake into changed)
		void UF_API releaseRenderModeDrawables( const uf::stl::string& name ); // (every drawable's pipelines and sets for a render mode that is gone)

		uf::renderer::BakeId UF_API bake( uf::renderer::SceneId, const uf::renderer::BakeDesc& );
		uint32_t UF_API baked( uf::renderer::BakeId ); // (1: done)
		uf::Image UF_API bakedLayer( uf::renderer::BakeId, uint32_t layer );
		void UF_API destroyBake( uf::renderer::BakeId );
		void UF_API tickBakes( bool all = false ); // moves the bake that is going on along (its surface pass, then its tiles), destroys the ones given back a tick ago (all: every one, at the end)
		// a bake's descriptor set (BAKE_SET: its images and the tile it lights), and its layout (made with the first bake)
		VkDescriptorSetLayout UF_API bakeSetLayout();
		VkDescriptorSet UF_API bakeSet();
		// what a scene's bake has its shading do this frame: a tile of this side (0: nothing), with rays or without; a frame submitted with it says so (bakeShaded)
		struct BakeShading { uint32_t width = 0, height = 0; bool traces = false; }; // (what a frame of it lights: a band of a page)
		BakeShading UF_API bakeShading( uf::renderer::SceneId );
		void UF_API bakeShaded( uf::renderer::SceneId );
		bool UF_API canTrace(); // the device traces rays (ray queries and acceleration structures)
		bool UF_API tracing(); // rays are traced: by the renderer's shading (`rt`), or by a bake's
		void UF_API traceDrawables( uf::renderer::SceneId ); // a scene's drawables' bottom structures, the ones that have none (a bake that traces with `rt` off)
	}
}
