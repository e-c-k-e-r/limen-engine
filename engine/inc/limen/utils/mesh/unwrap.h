#pragma once

#include <limen/config.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/memory/vector.h>

namespace pod {
	// how a lightmap page's triangles are laid out (limen::mesh::unwrap)
	struct LIMEN_API Unwrap {
		struct Settings {
			uint32_t resolution = 512; // a page's texels a side
			uint32_t padding = 0; // texels between charts (a bake that covers what a face touches needs none)
			float texelsPerUnit = 0; // its density: 0 is the most that fits the page
			float angle = 45; // degrees a face may turn from the one it joins and still be of its chart (a sharper crease is a seam)
		};
		limen::stl::vector<pod::Vector2f> sts; // each corner's (three a triangle), over the page
		limen::stl::vector<uint32_t> charts; // each triangle's chart
		uint32_t count = 0; // charts
		float texelsPerUnit = 0; // what it was packed at
		float filled = 0; // of the page, what its charts' rectangles take
		float covered = 0; // of the page, what its triangles do
	};
}

namespace limen {
	namespace mesh {
		// a lightmap page of triangles (their corners in world units, three a triangle) cut into charts: faces that join, each laid flat against the one it
		// joins as it is (unfolded: no seam across a wall, a floor or round a column) up to a crease sharper than `angle`, and over none of the chart's
		// others; each turned to its smallest rectangle, its edge texels' centres just inside its edges (as Source's luxels: what a chart's edge is drawn
		// with is its own texels), and packed by its shape (the small ones into what the big ones leave) at the most texels a unit that fit; false when
		// they do not fit the page
		bool LIMEN_API unwrap( const limen::stl::vector<pod::Vector3f>& corners, const pod::Unwrap::Settings& settings, pod::Unwrap& out );
	}
}
