#include <limen/utils/math/math.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/math/matrix.h>

limen::stl::vector<pod::Vector3f> limen::math::fibonacciSphere( int num ) {
	limen::stl::vector<pod::Vector3f> points;
	points.reserve( num );

	const float goldenAngle = M_PI * ( 3.0f - std::sqrt( 5.0f ) );
	for ( auto i = 0; i < num; ++i ) {
		float y = 1.0f - ( i / float( num - 1 ) ) * 2.0f;
		float radius = std::sqrt( 1.0f - y * y );
		float theta = goldenAngle * i;

		points.emplace_back( pod::Vector3f{
			.x = std::cos( theta ) * radius,
			.y = y,
			.z = std::sin( theta ) * radius,
		});
	}

	return points;
}
