#pragma once

#include <limen/config.h>
#include <limen/engine/nav/nav.h>
#include <limen/utils/memory/vector.h>

namespace ext {
	namespace valve {
		// Source .nav as limen::nav::Mesh: areas, connections, named places, ladders; versions 5 to 16
		// in engine space, `scale` is metres per map unit; false and a reason if it isn't one
		bool LIMEN_API loadNav( const limen::stl::vector<uint8_t>& data, limen::nav::Mesh& mesh, limen::stl::string& error, float scale = 0.0254f );
	}
}
