#pragma once

#include <uf/config.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/math/matrix.h>
#include <uf/utils/math/quaternion.h>
#include <uf/utils/math/transform.h>

namespace uf {
	namespace camera {
		extern UF_API bool reverseInfiniteProjection;
		constexpr const size_t maxViews = 6;
	}
}

namespace pod {
	struct UF_API Camera {
		pod::Transform<> transform = {};
		struct Viewports {
			struct Matrices{
				pod::Matrix4f view = uf::matrix::identity();
				pod::Matrix4f projection = uf::matrix::identity();
			} matrices[uf::camera::maxViews];
		} viewport;
		size_t views = 1;
		bool stereoscopic = true;
	};
}

namespace uf {
	namespace camera {
		pod::Vector3f UF_API eye( const pod::Camera&, int = 0 );
		void UF_API view( pod::Camera&, const pod::Matrix4&, int = -1 );
		void UF_API projection( pod::Camera&, const pod::Matrix4&, int = -1 );
		const pod::Matrix4& UF_API view( const pod::Camera&, size_t = 0 );
		const pod::Matrix4& UF_API projection( const pod::Camera&, size_t = 0 );
		void UF_API update( pod::Camera& );
	}
}

namespace uf {
	// pod::Camera + uf::camera::* above; no wrapper
}