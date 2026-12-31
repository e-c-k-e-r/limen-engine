#pragma once

// the backend's own: what its files share, kept out of its public header (which much of the engine includes)
#include <limen/ext/opengl/opengl.h>
#include <limen/utils/renderer/backend.h>

namespace ext {
	namespace opengl {
		// its limen::renderer::Backend table's entries (backend.cpp-like: vulkan.cpp registers them), declared here so a step that adds one rebuilds only this backend
		limen::stl::string LIMEN_API describe();

		limen::renderer::TextureId LIMEN_API createTexture( const pod::Image&, const limen::renderer::TextureDesc& );
		void LIMEN_API updateTexture( limen::renderer::TextureId, const pod::Image& );
		void LIMEN_API updateTextureRegion( limen::renderer::TextureId, const pod::Image&, const pod::Vector4ui& rect, uint32_t layer );
		void LIMEN_API destroyTexture( limen::renderer::TextureId );
		pod::Vector4f LIMEN_API averageOf( limen::renderer::TextureId ); // its texels' average (a detail fixed function draws as it), 1 not known
		limen::renderer::TextureId LIMEN_API placeholder( limen::renderer::TextureKind );
		bool LIMEN_API textureOf( limen::renderer::TextureId, uint32_t layer, ext::opengl::Texture::Descriptor& ); // (a layer's, a cube's face: none, false)
		bool LIMEN_API textureOf( limen::renderer::TextureId, ext::opengl::Texture& alias ); // (a flat one's: none, or layered, false)

		void LIMEN_API initializeOverlay(); // the Gui's render mode
		void LIMEN_API overlay( const limen::renderer::Overlay& );
		void LIMEN_API destroyOverlay();
		void LIMEN_API worldText( const limen::renderer::WorldText& );
		void LIMEN_API debug( const limen::renderer::Debug& );
		void LIMEN_API worldSprites( const limen::renderer::WorldSprites& );

		limen::renderer::ViewId LIMEN_API createView( const limen::renderer::ViewDesc& );
		void LIMEN_API destroyView( limen::renderer::ViewId );
		void LIMEN_API tickViews( bool all = false ); // destroys the views given back a tick ago (all: every view, at the end)
		limen::renderer::TextureId LIMEN_API viewTexture( limen::renderer::ViewId ); // a feed's (ViewDesc::feed)
		void LIMEN_API gatherFeeds(); // each frame before it is drawn: the feeds into the render modes of their scenes' views
		pod::Image LIMEN_API feedScreenshot(); // the first feed's texture as it was drawn (none: empty)
		void LIMEN_API setScale( limen::renderer::ViewId, float );
		void LIMEN_API setPortals( limen::renderer::ViewId, const limen::renderer::ViewPortals& );
		void LIMEN_API setCamera( limen::renderer::ViewId, const limen::renderer::Camera& );
		void LIMEN_API setSettings( limen::renderer::ViewId, const limen::renderer::ViewSettings& );
		void LIMEN_API setSky( limen::renderer::ViewId, limen::renderer::TextureId );
		void LIMEN_API setShadows( limen::renderer::ViewId, limen::stl::vector<limen::renderer::Shadow>& );
		void LIMEN_API setScene( limen::renderer::ViewId, limen::renderer::SceneId );

		limen::renderer::SceneId LIMEN_API createScene();
		void LIMEN_API destroyScene( limen::renderer::SceneId );
		bool LIMEN_API uploadArray( limen::renderer::SceneId, limen::renderer::SceneArray, const void* data, size_t bytes, const limen::stl::vector<limen::renderer::ByteRange>& changed );
		void LIMEN_API setImages( limen::renderer::SceneId, const limen::stl::vector<limen::renderer::TextureId>& flat, const limen::stl::vector<limen::renderer::TextureId>& cubes, int32_t sky );
		bool LIMEN_API sceneImages( limen::renderer::SceneId, limen::stl::vector<limen::renderer::TextureId>& flat, limen::stl::vector<limen::renderer::TextureId>& cubes, int32_t& sky );
		limen::renderer::TextureId LIMEN_API sceneSky( limen::renderer::SceneId ); // the map's sky cube, 0: none
		bool LIMEN_API sceneLive( limen::renderer::SceneId );
		void LIMEN_API tickScenes( bool all = false ); // frees the ones let go of a tick ago (all: every one, at the end)

		limen::renderer::MeshId LIMEN_API registerMesh( const limen::Mesh& );
		bool LIMEN_API updateMesh( limen::renderer::MeshId, const limen::Mesh& );
		void LIMEN_API destroyMesh( limen::renderer::MeshId );
		limen::renderer::DrawableId LIMEN_API addDrawable( limen::renderer::SceneId, limen::renderer::MeshId, const limen::renderer::DrawState& );
		void LIMEN_API removeDrawable( limen::renderer::DrawableId );
		void LIMEN_API updateDraws( limen::renderer::DrawableId, const pod::DrawCommand* commands, size_t count );
		void LIMEN_API drawableGraphics( limen::stl::vector<ext::opengl::Graphic*>&, bool initialized = true ); // (what the render modes record, with the entities' own graphics)
		void LIMEN_API tickDrawables( bool all = false );
		Graphics* LIMEN_API immediatesOf( limen::renderer::SceneId scene ); // the world text's and the debug's graphics of a scene (created on first ask), NULL: no scene
		void LIMEN_API immediateGraphics( limen::stl::vector<ext::opengl::Graphic*>&, bool initialized = true ); // (what the render modes record, with the drawables)
		void LIMEN_API tickImmediates( bool all = false ); // a set of a scene let go of is destroyed a few ticks on (all: every one, at the end)
		// a graphic newly made ready to draw: its pipelines bound in each render mode, and the modes that draw it alone recorded again, not every
		// mode rebuilt
		void LIMEN_API adoptGraphic( ext::opengl::Graphic& );
		uint32_t LIMEN_API sceneImagesVersion( limen::renderer::SceneId );
	}
}
