#pragma once

#include <limen/utils/math/matrix.h>

namespace pod {
	struct LIMEN_API Uniform {
		pod::Matrix4f modelView = limen::matrix::identity();
		pod::Matrix4f projection = limen::matrix::identity();

		pod::Vector4f color = pod::Vector4f{1.0f, 1.0f, 1.0f, 1.0f};
	};
}