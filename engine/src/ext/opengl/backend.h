#pragma once

// the backend's own: what its files share, kept out of its public header (which much of the engine includes)
#include <uf/ext/opengl/opengl.h>
#include <uf/utils/renderer/backend.h>

namespace ext {
	namespace opengl {
		// its uf::renderer::Backend table's entries (backend.cpp-like: vulkan.cpp registers them), declared here so a step that adds one rebuilds only this backend
		uf::stl::string UF_API describe();

		uf::renderer::TextureId UF_API createTexture( const pod::Image&, const uf::renderer::TextureDesc& );
		void UF_API updateTexture( uf::renderer::TextureId, const pod::Image& );
		void UF_API updateTextureRegion( uf::renderer::TextureId, const pod::Image&, const pod::Vector4ui& rect, uint32_t layer );
		void UF_API destroyTexture( uf::renderer::TextureId );
		uf::renderer::TextureId UF_API placeholder( uf::renderer::TextureKind );
		bool UF_API textureOf( uf::renderer::TextureId, uint32_t layer, ext::opengl::Texture::Descriptor& ); // (a layer's, a cube's face: none, false)
		bool UF_API textureOf( uf::renderer::TextureId, ext::opengl::Texture& alias ); // (a flat one's: none, or layered, false)

		void UF_API initializeOverlay(); // the Gui's render mode
		void UF_API overlay( const uf::renderer::Overlay& );
		void UF_API destroyOverlay();
		void UF_API worldText( const uf::renderer::WorldText& );
		void UF_API debug( const uf::renderer::Debug& );

		uf::renderer::ViewId UF_API createView( const uf::renderer::ViewDesc& );
		void UF_API destroyView( uf::renderer::ViewId );
		void UF_API tickViews( bool all = false ); // destroys the views given back a tick ago (all: every view, at the end)
		void UF_API setScale( uf::renderer::ViewId, float );
		void UF_API setCamera( uf::renderer::ViewId, const uf::renderer::Camera& );
		void UF_API setSettings( uf::renderer::ViewId, const uf::renderer::ViewSettings& );
		void UF_API setSky( uf::renderer::ViewId, uf::renderer::TextureId );
		void UF_API setShadows( uf::renderer::ViewId, uf::stl::vector<uf::renderer::Shadow>& );
		void UF_API setScene( uf::renderer::ViewId, uf::renderer::SceneId );

		uf::renderer::SceneId UF_API createScene();
		void UF_API destroyScene( uf::renderer::SceneId );
		bool UF_API uploadArray( uf::renderer::SceneId, uf::renderer::SceneArray, const void* data, size_t bytes, const uf::stl::vector<uf::renderer::ByteRange>& changed );
		void UF_API setImages( uf::renderer::SceneId, const uf::stl::vector<uf::renderer::TextureId>& flat, const uf::stl::vector<uf::renderer::TextureId>& cubes, int32_t sky );
		bool UF_API sceneImages( uf::renderer::SceneId, uf::stl::vector<uf::renderer::TextureId>& flat, uf::stl::vector<uf::renderer::TextureId>& cubes, int32_t& sky );
		bool UF_API sceneLive( uf::renderer::SceneId );
		void UF_API tickScenes( bool all = false ); // frees the ones let go of a tick ago (all: every one, at the end)

		uf::renderer::MeshId UF_API registerMesh( const uf::Mesh& );
		bool UF_API updateMesh( uf::renderer::MeshId, const uf::Mesh& );
		void UF_API destroyMesh( uf::renderer::MeshId );
		uf::renderer::DrawableId UF_API addDrawable( uf::renderer::SceneId, uf::renderer::MeshId, const uf::renderer::DrawState& );
		void UF_API removeDrawable( uf::renderer::DrawableId );
		void UF_API updateDraws( uf::renderer::DrawableId, const pod::DrawCommand* commands, size_t count );
		void UF_API drawableGraphics( uf::stl::vector<ext::opengl::Graphic*>&, bool initialized = true ); // (what the render modes record, with the entities' own graphics)
		void UF_API tickDrawables( bool all = false );
		Graphics* UF_API immediatesOf( uf::renderer::SceneId scene ); // the world text's and the debug's graphics of a scene (created on first ask), NULL: no scene
		void UF_API immediateGraphics( uf::stl::vector<ext::opengl::Graphic*>&, bool initialized = true ); // (what the render modes record, with the drawables)
		void UF_API tickImmediates( bool all = false ); // a set of a scene let go of is destroyed a few ticks on (all: every one, at the end)
		uint32_t UF_API sceneImagesVersion( uf::renderer::SceneId );
	}
}
