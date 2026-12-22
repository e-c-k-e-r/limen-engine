#pragma once

#include <limen/config.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/image/image.h>

namespace limen {
	namespace graph {
		// a model drawn on the CPU into `size` square pixels, transparent around it; loaded into its own resources, nothing on the GPU
		// seen from the front, a side and a little above, lit from above the eye
		bool LIMEN_API picture( const limen::stl::string& model, pod::Image& out, uint32_t size = 128 );
		// cached under data/cache/icons, drawn on the async thread two at a time; "" until the file exists, ask again
		// `failed`: no triangles or no such model
		limen::stl::string LIMEN_API icon( const limen::stl::string& model, uint32_t size = 128, bool* failed = NULL );

		namespace pictures {
			// image NULL draws its colour; cutout discards where the image is clear
			struct Triangle {
				pod::Vector3f position[3] = {};
				pod::Vector2f uv[3] = {};
				pod::Vector3f normal[3] = {};
				const pod::Image* image = NULL;
				pod::Vector4f color = { 1, 1, 1, 1 };
				bool cutout = false;
			};
			// orthographic along `toEye`, model to eye, framed to fill `size`; depth tested, drawn at twice the size and halved
			pod::Image LIMEN_API draw( const limen::stl::vector<Triangle>& triangles, uint32_t size, const pod::Vector3f& toEye );
		}
	}
}
