#pragma once

#include <limen/config.h>
#include <limen/engine/property/property.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>
#include <cmath>

namespace ext {
	namespace valve {
		// a Source import's own settings, `graph.valve.*` (limen/engine/graph/importer.h): a model's LOD, scale (unset: the game's), body group,
		// skin, its sequences as animations (all, or those named, a ragdoll's too); a map's world chunks, or one of its brush models alone
		struct Import {
			int32_t lod = 0;
			float scale = NAN;
			int32_t body = 0, skin = 0;
			limen::stl::vector<int32_t> skins; // more of its skins, each a mesh of its own beside its skin's (`<model>#body<b>skin<s>`): what is shown by turns
			bool animations = false;
			limen::stl::vector<limen::stl::string> sequences;
			uint32_t chunkTriangles = 4096;
			float chunkMetres = 32.0f;
			int32_t brush = 0; // a map's brush model (its *N) alone, at its origin; 0 the whole map
			static const limen::property::Table& properties();
		};
	}
}
