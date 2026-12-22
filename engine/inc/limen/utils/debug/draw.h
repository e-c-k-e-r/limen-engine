#pragma once

#include <limen/config.h>
#include <limen/utils/math/shapes.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/math/transform.h>

namespace limen {
	namespace debug {
		void LIMEN_API drawLine( const pod::Vector3f& start, const pod::Vector3f& end, const pod::Vector4f& color = { 1, 1, 1, 1 } );

		void LIMEN_API drawShape( const pod::AABB& aabb, const pod::Transform<>& transform = {} );
		void LIMEN_API drawShape( const pod::OBB& obb, const pod::Transform<>& transform = {} );
		void LIMEN_API drawShape( const pod::Sphere& sphere, const pod::Transform<>& transform = {} );
		void LIMEN_API drawShape( const pod::Capsule& capsule, const pod::Transform<>& transform = {} );
		void LIMEN_API drawShape( const pod::Plane& plane, const pod::Transform<>& transform = {} );
		void LIMEN_API drawShape( const pod::Triangle& tri, const pod::Transform<>& transform = {} );
		
		void LIMEN_API addLine( const pod::Vector3f& start, const pod::Vector3f& end, const pod::Vector4f& color = { 1, 1, 1, 1 }, float ttl = 1.0f );
		void LIMEN_API drawLines( float dt = 0 );
		
		void LIMEN_API drawText( const limen::stl::string& string, const pod::Vector3f& position, const pod::Vector4f& color = { 1, 1, 1, 1 } );
		void LIMEN_API drawTexts( float dt = 0 );
		void LIMEN_API draw( float dt = 0 );
		void LIMEN_API lost(); // a restart: its atlas went with the renderer, rebuilt with the next text
	}
}