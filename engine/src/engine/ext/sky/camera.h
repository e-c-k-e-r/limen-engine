#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/property/property.h>

// a map's 3D sky viewpoint, Source's sky_camera: the sky room is drawn from here, offset by the eye's position over its scale
namespace ext {
	namespace SkyCameraBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			float scale = 16.0f; // world size over sky room size

			static const uf::property::Table& properties();
		);
		// a scene's first, or null
		uf::Entity* of( uf::Entity& scene );
	}
}
