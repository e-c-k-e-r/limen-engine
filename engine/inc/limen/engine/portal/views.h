#pragma once

#include <limen/config.h>
#include <limen/utils/math/matrix.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/renderer/backend.h>

// what the eye sees through portals (limen::PortalBehavior's, the physics' pod::Portal): the views a scene's view draws after its own
namespace limen {
	namespace portal {
		// for each open portal in front of the eye and within what it sees, its partner's side seen from the eye carried through, and within those again,
		// `depth` deep (Portal 1's two); each with last frame's for what moved
		limen::renderer::ViewPortals LIMEN_API views( const pod::Matrix4f& view, const pod::Matrix4f& projection, const pod::Vector3f& eye, uint32_t depth = 2 );
		// an eye past the plane of the opening its body is in (`in`, pod::PhysicsBody::portal), within it: seen from where it goes (Source's CalcPortalView).
		// `back`: its views' turn there (a view matrix times it); false: not past one
		bool LIMEN_API through( const pod::Vector3f& eye, uint32_t in, pod::Matrix4f& back, pod::Vector3f& moved );
	}
}
