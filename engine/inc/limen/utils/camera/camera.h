#pragma once

#include <limen/config.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/math/matrix.h>
#include <limen/utils/math/quaternion.h>
#include <limen/utils/math/transform.h>

namespace limen {
	namespace camera {
		extern LIMEN_API bool reverseInfiniteProjection;
		constexpr const size_t maxViews = 6;
	}
}

namespace pod {
	struct LIMEN_API Camera {
		pod::Transform<> transform = {};
		struct Viewports {
			struct Matrices{
				pod::Matrix4f view = limen::matrix::identity();
				pod::Matrix4f projection = limen::matrix::identity();
			} matrices[limen::camera::maxViews];
		} viewport;
		size_t views = 1;
		bool stereoscopic = true;
	};
}

namespace limen {
	namespace camera {
		pod::Vector3f LIMEN_API eye( const pod::Camera&, int = 0 );
		void LIMEN_API view( pod::Camera&, const pod::Matrix4&, int = -1 );
		void LIMEN_API projection( pod::Camera&, const pod::Matrix4&, int = -1 );
		const pod::Matrix4& LIMEN_API view( const pod::Camera&, size_t = 0 );
		const pod::Matrix4& LIMEN_API projection( const pod::Camera&, size_t = 0 );
		void LIMEN_API update( pod::Camera& );
	}
}

namespace limen {
	// pod::Camera + limen::camera::* above; no wrapper
}