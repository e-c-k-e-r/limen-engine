#pragma once

// what a clip is made of besides its own channels: a grid of clips its animator's parameters weigh, and the clips that play along with it
#include <limen/config.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>

namespace limen { namespace property { struct Table; } }

namespace pod {
	namespace clip {
		// a grid of clips weighed by one or two of its animator's parameters (limen::animator::setParameter; Source's blended sequences: aim_yaw by
		// aim_pitch, move_yaw): `columns` along the first from `from.x` to `to.x`, `rows` along the second, cells row by row, each played at the
		// share of its own length its grid is at; no cells: none
		struct LIMEN_API Grid {
			limen::stl::vector<limen::stl::string> parameters;
			pod::Vector2f from = {}, to = {};
			uint32_t columns = 1, rows = 1;
			limen::stl::vector<limen::stl::string> cells; // clips by their model's names (unkeyed)
			static const limen::property::Table& properties();
		};
		// a clip that plays along with another at its share of its length (Source's autolayers): weighed in from `start` to `peak`, out from `tail`
		// to `end` (shares of its length; all 0: wholly, throughout), along a spline where `eased`
		struct LIMEN_API Layer {
			limen::stl::string clip; // by its model's name (unkeyed)
			float start = 0, peak = 0, tail = 0, end = 0;
			bool eased = false;
			static const limen::property::Table& properties();
		};
	}
}
