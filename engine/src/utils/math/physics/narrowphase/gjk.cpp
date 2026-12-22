#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/narrowphase/gjk.h>

namespace {
	pod::Vector3f direction( const pod::Vector3f& dir ) {
		return limen::vector::magnitude( dir ) < EPS2 ? pod::Vector3f{ 1, 0, 0 } : limen::vector::normalize( dir );
	}
	// any vector perpendicular to v
	pod::Vector3f perpendicular( const pod::Vector3f& v ) {
		auto axis = std::fabs( v.x ) < std::fabs( v.y ) && std::fabs( v.x ) < std::fabs( v.z ) ? pod::Vector3f{ 1, 0, 0 } : ( std::fabs( v.y ) < std::fabs( v.z ) ? pod::Vector3f{ 0, 1, 0 } : pod::Vector3f{ 0, 0, 1 } );
		return limen::vector::cross( v, axis );
	}
}

pod::Vector3f impl::support( const pod::PhysicsBody& body, const pod::Vector3f& dir ) {
	const auto transform = impl::getTransform( body );
	switch ( body.collider.type ) {
		case pod::ShapeType::AABB: {
			return {
				( dir.x >= 0.0f ) ? body.bounds.max.x : body.bounds.min.x,
				( dir.y >= 0.0f ) ? body.bounds.max.y : body.bounds.min.y,
				( dir.z >= 0.0f ) ? body.bounds.max.z : body.bounds.min.z
			};
		} break;
		case pod::ShapeType::OBB: {
			// in its frame, turned back but scaled
			auto box = impl::obbToAabb( impl::scaledObb( body.collider.obb, transform.scale ) );
			auto turned = transform;
			turned.scale = { 1, 1, 1 };
			pod::Vector3f localDir = limen::quaternion::rotate( limen::quaternion::inverse(transform.orientation), dir );
			pod::Vector3f localPt = {
				( localDir.x >= 0.0f ) ? box.max.x : box.min.x,
				( localDir.y >= 0.0f ) ? box.max.y : box.min.y,
				( localDir.z >= 0.0f ) ? box.max.z : box.min.z
			};
			return impl::apply( turned, localPt );
		} break;
		case pod::ShapeType::SPHERE: {
			return transform.position + direction( dir ) * impl::scaledRadius( body.collider.sphere.radius, transform.scale );
		} break;
		case pod::ShapeType::PLANE: {
			const auto& plane = body.collider.plane;
			pod::Vector3f n = plane.normal;
			float d = plane.offset;

			pod::Vector3f basePoint = n * d;
			float dot = limen::vector::dot( dir, n );
			if ( std::fabs(dot) > 0.9999f ) return basePoint;

			pod::Vector3f tangent = limen::vector::normalize( dir - (n * dot) );
			return basePoint + tangent * 100000.0f;
		} break;
		case pod::ShapeType::CAPSULE: {
			auto [ p1, p2 ] = impl::getCapsuleSegment( body );
			auto end = ( limen::vector::dot( dir, p1 ) > limen::vector::dot( dir, p2 ) ) ? p1 : p2; // get closest end
			return end + direction( dir ) * impl::scaledRadius( body.collider.capsule.radius, transform.scale );
		}
		case pod::ShapeType::TRIANGLE: {
			const auto& tri = body.collider.triangle;
			float d0 = limen::vector::dot( tri.points[0], dir );
			float d1 = limen::vector::dot( tri.points[1], dir );
			float d2 = limen::vector::dot( tri.points[2], dir );

			if ( d0 > d1 && d0 > d2 ) return tri.points[0];
			if ( d1 > d2 ) return tri.points[1];
			return tri.points[2];
		} break;
		case pod::ShapeType::MESH:
		case pod::ShapeType::CONVEX_HULL: {
			const auto& mesh = *body.collider.convexHull.mesh;
			auto selectedViewIdx = body.viewIndex;

			// the farthest scaled point is the farthest point along the direction scaled: dot( p * s, d ) = dot( p, d * s )
			pod::Vector3f localDir = limen::quaternion::rotate( limen::quaternion::inverse(transform.orientation), dir ) * transform.scale;
			float maxDist = -FLT_MAX;
			pod::Vector3f furthestVertex = {};

			for ( auto viewIdx = 0; viewIdx < mesh.buffer_views.size(); ++viewIdx ) {
				if ( 0 <= selectedViewIdx && selectedViewIdx != viewIdx ) continue; // cringe, but saves code duplication (could just alter the bounds above)
				const auto& view = mesh.buffer_views[viewIdx];
				auto& positions = view["position"];
				for ( size_t i = 0; i < view.vertex.count; ++i ) {
					pod::Vector3f v = limen::mesh::fetchVertex( view, positions, i );
					float dist = limen::vector::dot( v, localDir );
					if ( dist > maxDist ) {
						maxDist = dist;
						furthestVertex = v;
					}
				}
			}

			return impl::apply( transform, furthestVertex );
		} break;

		default: {
			LIMEN_EXCEPTION("unsupported shape: {}", (int)body.collider.type);
		} break;
	}
	return {};
}

pod::Vector3f impl::supportMinkowski( const pod::PhysicsBody& A, const pod::PhysicsBody& B, const pod::Vector3f& dir ) {
	return impl::support( A, dir ) - impl::support( B, -dir );
}

pod::SupportPoint impl::supportMinkowskiDetailed( const pod::PhysicsBody& A, const pod::PhysicsBody& B, const pod::Vector3f& dir ) {
	auto pA = impl::support( A, dir );
	auto pB = impl::support( B, -dir );
	return { pA - pB, pA, pB };
}

bool impl::updateSimplex( pod::Simplex& s, pod::Vector3f& dir ) {
	switch (s.pts.size()) {
		case 2: {
			// points
			auto& A = s.pts.back();	// newest
			auto& B = s.pts.front();
			// edges
			auto AB = B.p - A.p;
			auto AO = -A.p;

			if (limen::vector::dot(AB, AO) > 0) {
				dir = limen::vector::cross( limen::vector::cross( AB, AO ), AB );
				if ( limen::vector::magnitude( dir ) <= EPS2 * limen::vector::magnitude( AB ) * limen::vector::magnitude( AB ) * limen::vector::magnitude( AO ) ) dir = perpendicular( AB );
			} else {
				s.pts = {A};
				dir = limen::vector::magnitude( AO ) < EPS2 ? pod::Vector3f{ 1, 0, 0 } : AO;
			}
			return false;
		}
		case 3: {
			// points
			auto& A = s.pts[2]; // newest
			auto& B = s.pts[1];
			auto& C = s.pts[0];
			
			// edges
			auto AB = B.p - A.p;
			auto AC = C.p - A.p;
			auto AO = -A.p;

			auto ABC = limen::vector::cross( AB, AC );
			// newest point is always last, so every reduced simplex is written A last
			if ( limen::vector::dot( limen::vector::cross( AB, ABC ), AO ) > 0 ) {
				s.pts = { B, A };
				return impl::updateSimplex( s, dir );
			}
			if ( limen::vector::dot( limen::vector::cross( ABC, AC ), AO ) > 0 ) {
				s.pts = { C, A };
				return impl::updateSimplex( s, dir );
			}

			if ( limen::vector::dot( ABC, AO ) > 0 ) dir = ABC;
			else { s.pts = { B, C, A }; dir = -ABC; }
			return false;
		}
		case 4: {
			// points
			auto& A = s.pts[3]; // newest
			auto& B = s.pts[2];
			auto& C = s.pts[1];
			auto& D = s.pts[0];
			// line to origin
			auto AO = -A.p;
			// faces
			auto ABC = limen::vector::cross( B.p - A.p, C.p - A.p );
			if ( limen::vector::dot( ABC, AO ) > 0 ) {
				s.pts = { C, B, A };
				return impl::updateSimplex( s, dir );
			}

			auto ACD = limen::vector::cross( C.p - A.p, D.p - A.p );
			if ( limen::vector::dot( ACD, AO ) > 0 ) {
				s.pts = { D, C, A };
				return impl::updateSimplex( s, dir );
			}

			auto ADB = limen::vector::cross( D.p - A.p, B.p - A.p );
			if ( limen::vector::dot( ADB, AO ) > 0 ) {
				s.pts = { B, D, A };
				return impl::updateSimplex( s, dir );
			}

			// origin inside tetrahedron
			return true;
		}
	}
	return false;
}

bool impl::isDegenerate( const pod::Simplex& s, const pod::SupportPoint& newPt ) {
	// compare to existing
	for ( auto& sp : s.pts ) {
		if ( limen::vector::magnitude( sp.p - newPt.p ) < EPS2 ) return true; // duplicate point
	}
	// if simplex already has 3 points, check area
	if ( s.pts.size() >= 2 ) {
		auto& A = s.pts[0].p;
		auto& B = s.pts[1].p;
		auto& C = newPt.p;
		
		float area = limen::vector::magnitude( limen::vector::cross( B - A, C - A ) );
		if ( area < EPS2 ) return true; // collinear with previous
	}
	if ( s.pts.size() >= 3 ) {
		auto& A = s.pts[0].p;
		auto& B = s.pts[1].p;
		auto& C = s.pts[2].p;
		auto& D = newPt.p;

		float volume = fabs( limen::vector::dot( D - A, limen::vector::cross( B - A, C - A ) ) );
		if ( volume < EPS ) return true; // coplanar with triangle
	}
	return false;
}

bool impl::gjk( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Simplex& simplex, int maxIterations ) {
	auto dir = impl::getPosition( b ) - impl::getPosition( a );
	if ( limen::vector::magnitude( dir ) < EPS2 ) dir = {1,0,0}; // fallback direction

	// initial condition
	simplex.pts.clear();
	simplex.pts.emplace_back(impl::supportMinkowskiDetailed( a, b, dir ));
	dir = direction( -simplex.pts[0].p );

	for ( auto it = 0; it < maxIterations; ++it ) {
		auto newPt = impl::supportMinkowskiDetailed( a, b, dir );
		if ( limen::vector::dot( newPt.p, dir ) < 0 ) return false; // didn't pass origin, no collision
		// would invalidate the simplex
		if ( impl::isDegenerate( simplex, newPt ) ) {
			// nudge direction with a small orthogonal component
			if ( fabs(dir.x) < fabs(dir.y) && fabs(dir.x) < fabs(dir.z) ) dir = limen::vector::normalize( pod::Vector3f{1,0,0} + dir * 0.01f );
			else if ( fabs(dir.y) < fabs(dir.z) ) dir = limen::vector::normalize( pod::Vector3f{0,1,0} + dir * 0.01f );
			else dir = limen::vector::normalize( pod::Vector3f{0,0,1} + dir * 0.01f );
			continue; // try again
		}
		// add new point to simplex
		simplex.pts.emplace_back( newPt );
		// update
		if ( impl::updateSimplex(simplex, dir) ) return true; // simplex contains origin, finished
	}

	return false;
}
