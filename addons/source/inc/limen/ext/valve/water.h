#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>

namespace ext {
	namespace valve {
		// a Source surface is water if its material is `Water` or compiled as water (`%compilewater`)
		bool isWater( const limen::stl::string& shader, int compileWater, bool hasAboveWater );

		// water to PBR: surface tint and absorption per metre (-ln(colour) / distance, as KHR_materials_volume)
		struct Water {
			float tint[3] = { 1.0f, 1.0f, 1.0f };
			float absorption[3] = { 0.0f, 0.0f, 0.0f };
			float fogColor[3] = { 0.1f, 0.1f, 0.06f };
			float fogEnd = 3.81f; // metres
			bool above = true;
		};
		Water water( const limen::stl::string& color, const limen::stl::string& fogColor, float fogEnd, bool above );
		// "{25 25 15}" (of 255) or "[0.1 0.1 0.06]" (of 1) as 0-1, false unless three
		bool colorOf( const limen::stl::string& value, float out[3], float most = 1.0f ); // (0 to `most`; a tint's may be over 1, as $color2's)
	}
}
