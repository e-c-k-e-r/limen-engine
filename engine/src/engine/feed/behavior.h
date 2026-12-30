#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/renderer/backend.h>

namespace limen { namespace record { class Writer; class Reader; } }

// a camera whose view screens show: while on and a screen that shows it is within `reach` of the eye (the nearest one's, of those into the same
// texture: Source's cameras whose monitors are seen), its scene drawn from where it is (its transform, looking along +z) into a texture of `size`,
// which its scene's graph images by the key `texture` take (a material whose image is that key shows it). Source's point_camera into _rt_Camera
namespace limen {
	namespace FeedBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string texture = "_rt_camera"; // the graph image key the screens show it by
			float fov = 90.0f; // degrees, up and down
			pod::Vector2ui size = { 256, 256 };
			pod::Vector2f clip = { 0.1f, 0.0f }; // near and far (m); far 0: none, the reversed infinite depth the renderer draws with (the player's)
			float reach = 120.0f; // (m) how near the eye one of its screens is for it to draw
			bool on = false;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// each frame, after its view's: the scene's feeds that are on drawn (made as they come on, given back as they go off), with its view's settings,
		// their textures put where the scene's graph images by their keys are
		void draw( limen::Object& scene, limen::renderer::SceneId graphScene, const limen::renderer::ViewSettings& settings, const limen::renderer::ViewGI& gi, const pod::Vector3f& eye );
		// a scene going: its feeds' views given back
		void release( limen::Object& scene );
		// the renderer was lost: every view forgotten (made again as they are drawn)
		void lost();
	}
	// what shows a camera's feed (its material's image is the feed's texture): the camera it shows, by name (Source's func_monitor, its target;
	// SetCamera)
	namespace ScreenBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string camera;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
	}
}
