#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>

// a map's 3D sky viewpoint, Source's sky_camera: the sky room is drawn from here, offset by the eye's position over its scale
namespace limen {
	namespace SkyCameraBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			float scale = 16.0f; // world size over sky room size

			static const limen::property::Table& properties();
		);
		// a scene's first, or null
		limen::Entity* of( limen::Entity& scene );
	}
}
