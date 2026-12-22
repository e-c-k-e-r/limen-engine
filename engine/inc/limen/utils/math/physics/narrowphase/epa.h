#pragma once

#include "../structs.h"

namespace impl {
	// most vertices a clipped face has: 4 for a box, any convex polygon for a hull (a cylinder's cap), cut to this
	constexpr int MAX_SUPPORT_FACE = 12;
	// keep a handful of contacts: deepest, farthest from it, and one each side of the line, for area
	void reduceContacts( limen::stl::vector<pod::Contact>& points, size_t first, size_t maxCount = 4 );
	void addOrRemoveBorder( limen::stl::vector<std::pair<pod::SupportPoint, pod::SupportPoint>>& edges, std::pair<pod::SupportPoint, pod::SupportPoint> e);
	bool isValidSimplex( const pod::Simplex& s );
	pod::Face makeFace( const pod::SupportPoint& a, const pod::SupportPoint& b, const pod::SupportPoint& c, const pod::Vector3f& interior );
	void getSupportFace( const pod::PhysicsBody& body, const pod::Vector3f& dir, pod::Vector3f outPoly[MAX_SUPPORT_FACE], int& outCount );
	bool generateClippingManifold( const pod::PhysicsBody& a, const pod::PhysicsBody& b, const pod::Contact& contact, pod::Manifold& manifold );
	limen::stl::vector<pod::Face> initialPolytope( const pod::Simplex& s, const pod::Vector3f& interior );
	// a face sees `p` when p is more than `epsilon` in front of it
	void expandPolytope( limen::stl::vector<pod::Face>& faces, const pod::SupportPoint& p, const pod::Vector3f& interior, float epsilon = 0.0f );

	pod::Contact epa( const pod::PhysicsBody& a, const pod::PhysicsBody& b, const pod::Simplex& simplex, uint32_t maxIterations = 128 ); // (a deep overlap of curved shapes needed more than 64)
}