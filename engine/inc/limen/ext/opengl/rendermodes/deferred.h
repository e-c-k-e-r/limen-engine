#pragma once

#include <limen/ext/opengl/rendermode.h>
#include <limen/ext/opengl/graphic.h>

namespace ext {
	namespace opengl {
		struct LIMEN_API DeferredRenderMode : public RenderMode {
			// its view's fog by distance (setSettings: from, to, the most of it; its colour), what its world is seen through and its sky is not
			struct { pod::Vector3f distance = {}; pod::Vector3f color = {}; } fog;

			// the views through portals its camera sees (setPortals: the first level's), drawn after its world where the stencil says each one's opening
			// is seen, cut at the plane of the portal they come out of
			struct Portal {
				pod::Matrix4f view, sky; // its eye's, and its sky camera's (a map's 3D sky)
				pod::Vector4f centre = {}, right = {}, up = {}, normal = {}; // the opening, in the camera's world (limen::renderer::PortalView's)
				pod::Vector4f clip = {}; // what its eye sees is what is in front of this plane in its world: ax + by + cz + d >= 0
			};
			static constexpr uint32_t PORTALS = 8;
			Portal portals[PORTALS];
			uint32_t portalCount = 0;
			pod::Matrix4f view, projection; // its camera's (setCamera), the openings are seen by
			// the camera feeds of its scene (views of ViewDesc::feed): each drawn first into a corner of the frame from its eye, copied into its texture,
			// before its own view clears the frame
			struct Feed {
				pod::Matrix4f view, projection, sky; // its eye's, its lens, its sky camera's
				uint32_t image = 0, side = 0; // its texture's GL name, and its size
			};
			static constexpr uint32_t FEEDS = 2;
			Feed feeds[FEEDS];
			uint32_t feedCount = 0;
			std::function<void( const pod::Matrix4f& )> skyThrough; // its sky's cube drawn as an eye of this view turns
			// the one whose world was drawn last (the stencil has its openings' marks); a drawing of that world over it after (the overlays' sprites and
			// text in the world, depth tested) kept, where an opening is seen, to what is in front of the opening (what is behind it is not seen there)
			static const DeferredRenderMode* drawn;
			static void overPortals( const std::function<void()>& draw );

			// RAII
			virtual const limen::stl::string getType() const;

			virtual GraphicDescriptor bindGraphicDescriptor( const GraphicDescriptor&, size_t = 0 );

			virtual void createCommandBuffers( const limen::stl::vector<ext::opengl::Graphic*>& graphics );
			virtual void initialize( Device& device );
			virtual void tick();
			virtual void render();
			virtual void destroy();
		};
	}
}