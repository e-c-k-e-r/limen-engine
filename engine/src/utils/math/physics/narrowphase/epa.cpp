#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/narrowphase/gjk.h>
#include <limen/utils/math/physics/narrowphase/epa.h>

void impl::addOrRemoveBorder( limen::stl::vector<std::pair<pod::SupportPoint, pod::SupportPoint>>& edges, std::pair<pod::SupportPoint, pod::SupportPoint> e) {
	// look for reversed edge
	auto it = std::find_if( edges.begin(), edges.end(), [&]( auto& ex ) {
		return ( ex.first.p == e.second.p && ex.second.p == e.first.p );
	});

	if ( it != edges.end() ) edges.erase(it); // internal edge cancels out
	else edges.emplace_back(e); // keep border edge
}

bool impl::isValidSimplex( const pod::Simplex& s ) {
	if ( s.pts.size() < 4 ) return false;

	const auto& A = s.pts[0].p;
	const auto& B = s.pts[1].p;
	const auto& C = s.pts[2].p;
	const auto& D = s.pts[3].p;

	return fabs( limen::vector::dot( (B - A), limen::vector::cross(C - A, D - A) ) ) > EPS;
}

pod::Face impl::makeFace( const pod::SupportPoint& a, const pod::SupportPoint& b, const pod::SupportPoint& c, const pod::Vector3f& interior ) {
	pod::Face face{ a, b, c };

	auto cross = limen::vector::cross( b.p - a.p, c.p - a.p );
	// sliver: new support collinear with a border edge, normal ~0 would win closest-face, never closest
	if ( limen::vector::magnitude( cross ) <= EPS2 * limen::vector::magnitude( b.p - a.p ) * limen::vector::magnitude( c.p - a.p ) ) {
		face.normal = {};
		face.distance = FLT_MAX;
		return face;
	}
	float crossLength2 = limen::vector::magnitude( cross );
	if ( !( crossLength2 > 1.0e-30f ) ) {
		face.normal = {};
		face.distance = FLT_MAX;
		return face;
	}
	face.normal = cross / std::sqrt( crossLength2 );
	// outward is away from a point inside the polytope, not from the origin: with the origin on the face's plane the distance is 0 and the sign means nothing
	if ( limen::vector::dot( face.normal, a.p - interior ) < 0 ) {
		std::swap( face.b, face.c );
		face.normal = -face.normal;
	}
	face.distance = std::max( 0.0f, limen::vector::dot( face.normal, a.p ) );
	return face;
};

namespace {
	// the face of a box most along `n`, wound outwards
	void boxFace( const pod::Vector3f& min, const pod::Vector3f& max, const pod::Vector3f& n, pod::Vector3f outPoly[4] ) {
		pod::Vector3f absN = limen::vector::abs( n );
		// dominant axis
		if ( absN.x > absN.y && absN.x > absN.z ) {
			float x = (n.x > 0) ? max.x : min.x;
			outPoly[0] = {x, min.y, max.z};
			outPoly[1] = {x, min.y, min.z};
			outPoly[2] = {x, max.y, min.z};
			outPoly[3] = {x, max.y, max.z};
			if ( n.x < 0 ) std::swap(outPoly[1], outPoly[3]);
		} else if ( absN.y > absN.z ) {
			float y = (n.y > 0) ? max.y : min.y;
			outPoly[0] = {max.x, y, max.z};
			outPoly[1] = {max.x, y, min.z};
			outPoly[2] = {min.x, y, min.z};
			outPoly[3] = {min.x, y, max.z};
			if ( n.y < 0 ) std::swap(outPoly[1], outPoly[3]);
		} else {
			float z = (n.z > 0) ? max.z : min.z;
			outPoly[0] = {min.x, max.y, z};
			outPoly[1] = {min.x, min.y, z};
			outPoly[2] = {max.x, min.y, z};
			outPoly[3] = {max.x, max.y, z};
			if (n.z < 0) std::swap(outPoly[1], outPoly[3]);
		}
	}
}

void impl::getSupportFace( const pod::PhysicsBody& body, const pod::Vector3f& dir, pod::Vector3f outPoly[MAX_SUPPORT_FACE], int& outCount ) {
	outCount = 0;
	const auto transform = impl::getTransform(body);
	pod::Vector3f localDir = limen::quaternion::rotate(limen::quaternion::inverse(transform.orientation), dir);

	switch (body.collider.type) {
		case pod::ShapeType::TRIANGLE: {
			outCount = 3;
			bool hasTransform = ( body.transform != nullptr );
			FOR_EACH(3, {
				outPoly[i] = hasTransform ? impl::apply( transform, body.collider.triangle.points[i] ) : body.collider.triangle.points[i];
			});
		} break;
		case pod::ShapeType::AABB: {
			// its box in the world, as impl::support takes it
			outCount = 4;
			::boxFace( body.bounds.min, body.bounds.max, dir, outPoly );
		} break;
		case pod::ShapeType::OBB: {
			// in its frame, turned back but scaled, then turned and placed
			outCount = 4;
			const auto box = impl::obbToAabb( impl::scaledObb( body.collider.obb, transform.scale ) );
			auto turned = transform;
			turned.scale = { 1, 1, 1 };
			::boxFace( box.min, box.max, localDir, outPoly );
			FOR_EACH(4, {
				outPoly[i] = impl::apply( turned, outPoly[i] );
			});
		} break;
		case pod::ShapeType::SPHERE: {
			outCount = 1;
			outPoly[0] = transform.position + limen::vector::normalize( dir ) * impl::scaledRadius( body.collider.sphere.radius, transform.scale );
		} break;
		case pod::ShapeType::CAPSULE: {
			auto up = limen::quaternion::rotate( transform.orientation, body.collider.capsule.up * transform.scale );
			auto p1 = transform.position + up;
			auto p2 = transform.position - up;
			const float radius = impl::scaledRadius( body.collider.capsule.radius, transform.scale );

			if ( std::fabs( limen::vector::dot( dir, up ) ) < 0.01f ) {
				outCount = 2;
				pod::Vector3f offset = limen::vector::normalize( dir ) * radius;
				outPoly[0] = p1 + offset;
				outPoly[1] = p2 + offset;
			} else {
				outCount = 1;
				auto end = ( limen::vector::dot( dir, p1 ) > limen::vector::dot( dir, p2 ) ) ? p1 : p2;
				outPoly[0] = end + limen::vector::normalize( dir ) * radius;
			}
		} break;
		case pod::ShapeType::MESH:
		case pod::ShapeType::CONVEX_HULL: {
			if ( !body.collider.convexHull.mesh ) return;
			const auto& mesh = *body.collider.convexHull.mesh;
			auto selectedViewIdx = body.viewIndex;

			float bestDot = -FLT_MAX;
			pod::Triangle bestTri;
			pod::Vector3f bestNormal = {};

			for ( auto viewIdx = 0; viewIdx < mesh.buffer_views.size(); ++viewIdx ) {
				if ( 0 <= selectedViewIdx && selectedViewIdx != viewIdx ) continue;

				const auto& view = mesh.buffer_views[viewIdx];
				auto& indices = view["index"];
				auto& positions = view["position"];
				for ( size_t i = 0, slots = limen::mesh::triangleSlots( view ); i < slots; ++i ) {
					if ( !limen::mesh::isTriangle( view, indices, i ) ) continue;
					pod::Triangle tri = limen::mesh::fetchTriangle( view, indices, positions, i );
					pod::Vector3f normal = impl::triangleNormal( tri );
					float d = limen::vector::dot( impl::scaledNormal( normal, transform.scale ), localDir );
					if ( d > bestDot ) {
						bestDot = d;
						bestTri = tri;
						bestNormal = normal;
					}
				}
			}

			// support face is the whole polygon, not the one triangle most against the direction
			const float scale = std::max( { limen::vector::norm( bestTri.points[1] - bestTri.points[0] ), limen::vector::norm( bestTri.points[2] - bestTri.points[1] ), limen::vector::norm( bestTri.points[0] - bestTri.points[2] ) } );
			const float tolerance = std::max( scale * 1.0e-3f, 1.0e-6f );
			const float planeOffset = limen::vector::dot( bestNormal, bestTri.points[0] );
			constexpr int MAX_COPLANAR = 64;
			pod::Vector3f corners[MAX_COPLANAR];
			int cornerCount = 0;
			for ( auto viewIdx = 0; viewIdx < mesh.buffer_views.size(); ++viewIdx ) {
				if ( 0 <= selectedViewIdx && selectedViewIdx != viewIdx ) continue;

				const auto& view = mesh.buffer_views[viewIdx];
				auto& indices = view["index"];
				auto& positions = view["position"];
				for ( size_t i = 0, slots = limen::mesh::triangleSlots( view ); i < slots; ++i ) {
					if ( !limen::mesh::isTriangle( view, indices, i ) ) continue;
					pod::Triangle tri = limen::mesh::fetchTriangle( view, indices, positions, i );
					if ( limen::vector::dot( impl::triangleNormal( tri ), bestNormal ) < 0.9995f ) continue;
					bool coplanar = true;
					FOR_EACH(3, { coplanar = coplanar && std::fabs( limen::vector::dot( bestNormal, tri.points[i] ) - planeOffset ) <= tolerance; });
					if ( !coplanar ) continue;
					FOR_EACH(3, {
						bool known = false;
						for ( int k = 0; k < cornerCount && !known; ++k ) known = limen::vector::magnitude( corners[k] - tri.points[i] ) <= tolerance * tolerance;
						if ( !known && cornerCount < MAX_COPLANAR ) corners[cornerCount++] = tri.points[i];
					});
				}
			}

			if ( cornerCount < 3 ) {
				outCount = 3;
				FOR_EACH(3, { outPoly[i] = impl::apply(transform, bestTri.points[i]); });
				break;
			}

			pod::Vector3f u = limen::vector::normalize( std::fabs( bestNormal.y ) < 0.9f ? limen::vector::cross( bestNormal, pod::Vector3f{ 0, 1, 0 } ) : limen::vector::cross( bestNormal, pod::Vector3f{ 1, 0, 0 } ) );
			pod::Vector3f v = limen::vector::cross( bestNormal, u );
			int order[MAX_COPLANAR];
			float xs[MAX_COPLANAR], ys[MAX_COPLANAR];
			for ( int i = 0; i < cornerCount; ++i ) { order[i] = i; xs[i] = limen::vector::dot( corners[i], u ); ys[i] = limen::vector::dot( corners[i], v ); }
			std::sort( order, order + cornerCount, [&]( int a, int b ){ return xs[a] < xs[b] || ( xs[a] == xs[b] && ys[a] < ys[b] ); });
			int outline[2 * MAX_COPLANAR];
			int hullCount = 0;
			auto cross2 = [&]( int o, int a, int b ){ return ( xs[a] - xs[o] ) * ( ys[b] - ys[o] ) - ( ys[a] - ys[o] ) * ( xs[b] - xs[o] ); };
			for ( int i = 0; i < cornerCount; ++i ) { // the lower half
				while ( hullCount >= 2 && cross2( outline[hullCount - 2], outline[hullCount - 1], order[i] ) <= 0.0f ) --hullCount;
				outline[hullCount++] = order[i];
			}
			for ( int i = cornerCount - 2, lower = hullCount + 1; i >= 0; --i ) { // the upper
				while ( hullCount >= lower && cross2( outline[hullCount - 2], outline[hullCount - 1], order[i] ) <= 0.0f ) --hullCount;
				outline[hullCount++] = order[i];
			}
			--hullCount; // the last is the first again
			if ( hullCount < 3 ) {
				outCount = 3;
				FOR_EACH(3, { outPoly[i] = impl::apply(transform, bestTri.points[i]); });
				break;
			}
			// more corners than a manifold wants, take every few, still a convex polygon
			outCount = std::min( hullCount, MAX_SUPPORT_FACE );
			for ( int i = 0; i < outCount; ++i ) outPoly[i] = impl::apply( transform, corners[outline[( i * hullCount ) / outCount]] );
		} break;
		// unsupported, fallback to single contact point
		default: {
			outCount = 0;
		} break;
	}
}

bool impl::generateClippingManifold( const pod::PhysicsBody& a, const pod::PhysicsBody& b, const pod::Contact& contact, pod::Manifold& manifold ) {
	if ( !limen::vector::isValid(contact.point) ) return false;

	auto normal = contact.normal;

	pod::Vector3f polyA[MAX_SUPPORT_FACE];
	pod::Vector3f polyB[MAX_SUPPORT_FACE];
	int countA = 0;
	int countB = 0;
	impl::getSupportFace(a, normal, polyA, countA);
	impl::getSupportFace(b, -normal, polyB, countB);

	// (its own contact whatever the manifold holds already: a compound's other pieces' (a wall beside the floor stood on) are not this one's)
	if ( countA < 3 || countB < 3 ) {
		manifold.points.emplace_back(contact);
		return true;
	}

	pod::Vector3f normalA = limen::vector::normalize(limen::vector::cross(polyA[1] - polyA[0], polyA[2] - polyA[0]));
	pod::Vector3f normalB = limen::vector::normalize(limen::vector::cross(polyB[1] - polyB[0], polyB[2] - polyB[0]));

	float dotA = limen::vector::dot(normalA, normal);
	float dotB = limen::vector::dot(normalB, -normal);

	pod::Vector3f* refPoly;
	pod::Vector3f* incPoly;
	int refCount, incCount;
	pod::Vector3f refNormal;

	if ( dotA > dotB ) {
		refPoly = polyA; refCount = countA; refNormal = normalA;
		incPoly = polyB; incCount = countB;
	} else {
		refPoly = polyB; refCount = countB; refNormal = normalB;
		incPoly = polyA; incCount = countA;
		// normal stays A -> B whichever face is the reference, refNormal only measures depth
	}

	pod::Vector3f clipBuffer[2 * MAX_SUPPORT_FACE + 4];
	int clipCount = incCount;
	for ( auto i = 0; i < incCount; ++i ) clipBuffer[i] = incPoly[i];

	for ( auto i = 0; i < refCount; ++i ) {
		pod::Vector3f edgeStart = refPoly[i];
		pod::Vector3f edgeEnd = refPoly[(i + 1) % refCount];
		pod::Vector3f edgeVector = edgeEnd - edgeStart;

		pod::Plane edgePlane;
		edgePlane.normal = limen::vector::normalize(limen::vector::cross(edgeVector, refNormal));
		edgePlane.offset = limen::vector::dot(edgePlane.normal, edgeStart);

		impl::clipPolygon( clipBuffer, clipCount, edgePlane );
		if ( clipCount == 0 ) break;
	}

	float refOffset = limen::vector::dot(refNormal, refPoly[0]);

	const size_t firstPoint = manifold.points.size();
	for (int i = 0; i < clipCount; ++i) {
		float distance = limen::vector::dot(clipBuffer[i], refNormal) - refOffset;
		// point is penetrating or touching
		if ( distance <= EPS ) {
			pod::Contact c;
			c.point = clipBuffer[i] - refNormal * (distance * 0.5f);
			c.normal = normal;
			c.penetration = -distance;
			manifold.points.emplace_back(c);
		}
	}

	impl::reduceContacts( manifold.points, firstPoint );
	if ( manifold.points.size() == firstPoint ) manifold.points.emplace_back(contact);
	return true;
}

void impl::reduceContacts( limen::stl::vector<pod::Contact>& points, size_t first, size_t maxCount ) {
	if ( first >= points.size() ) return;

	// the same point more than once, as on a floor of triangles
	for ( size_t i = first; i < points.size(); ++i ) {
		for ( size_t j = i + 1; j < points.size(); ) {
			if ( limen::vector::magnitude( points[i].point - points[j].point ) < 1.0e-6f ) {
				if ( points[j].penetration > points[i].penetration ) points[i] = points[j];
				points.erase( points.begin() + j );
			} else ++j;
		}
	}
	const size_t count = points.size() - first;
	if ( count <= maxCount || maxCount < 3 ) return;

	limen::stl::vector<pod::Contact> candidates( points.begin() + first, points.end() );
	limen::stl::vector<pod::Contact> kept;
	std::vector<bool> taken( candidates.size(), false );
	auto take = [&]( size_t i ){ taken[i] = true; kept.emplace_back( candidates[i] ); };

	size_t a = 0;
	for ( size_t i = 1; i < candidates.size(); ++i ) if ( candidates[i].penetration > candidates[a].penetration ) a = i;
	take( a );
	size_t b = a == 0 ? 1 : 0;
	for ( size_t i = 0; i < candidates.size(); ++i ) if ( !taken[i] && limen::vector::magnitude( candidates[i].point - candidates[a].point ) > limen::vector::magnitude( candidates[b].point - candidates[a].point ) ) b = i;
	take( b );

	// one on each side of the line between the two: the farthest from it
	const auto line = candidates[b].point - candidates[a].point;
	const auto n = candidates[a].normal;
	size_t high = candidates.size(), low = candidates.size();
	float highSide = 0.0f, lowSide = 0.0f;
	for ( size_t i = 0; i < candidates.size(); ++i ) {
		if ( taken[i] ) continue;
		float side = limen::vector::dot( limen::vector::cross( line, candidates[i].point - candidates[a].point ), n );
		if ( side > highSide ) { highSide = side; high = i; }
		if ( side < lowSide ) { lowSide = side; low = i; }
	}
	if ( high < candidates.size() ) take( high );
	if ( low < candidates.size() && kept.size() < maxCount ) take( low );
	while ( kept.size() < maxCount ) {
		size_t best = candidates.size(); float bestDistance = -1.0f;
		for ( size_t i = 0; i < candidates.size(); ++i ) {
			if ( taken[i] ) continue;
			float nearest = FLT_MAX;
			for ( auto& k : kept ) nearest = std::min( nearest, limen::vector::magnitude( candidates[i].point - k.point ) );
			if ( nearest > bestDistance ) { bestDistance = nearest; best = i; }
		}
		if ( best >= candidates.size() ) break;
		take( best );
	}
	// each way it is pushed keeps its deepest whatever the area of the rest (a compound's pieces: the wall beside the floor stood on, whose contact the
	// floor's corners would leave out, and it walked through)
	limen::stl::vector<size_t> ways;
	for ( size_t i = 0; i < candidates.size(); ++i ) {
		auto way = std::find_if( ways.begin(), ways.end(), [&]( size_t w ) { return limen::vector::dot( candidates[w].normal, candidates[i].normal ) > 0.866f; } );
		if ( way == ways.end() ) ways.emplace_back( i );
		else if ( candidates[i].penetration > candidates[*way].penetration ) *way = i;
	}
	if ( ways.size() > 1 ) for ( const size_t w : ways ) {
		bool covered = false;
		for ( const auto& k : kept ) covered |= limen::vector::dot( k.normal, candidates[w].normal ) > 0.866f && k.penetration >= candidates[w].penetration;
		if ( !covered && !taken[w] ) take( w );
	}
	points.erase( points.begin() + first, points.end() );
	for ( auto& k : kept ) points.emplace_back( k );
}

limen::stl::vector<pod::Face> impl::initialPolytope( const pod::Simplex& s, const pod::Vector3f& interior ) {
	if ( s.pts.size() != 4 ) return {};

	const auto& A = s.pts[0];
	const auto& B = s.pts[1];
	const auto& C = s.pts[2];
	const auto& D = s.pts[3];

	return {
		impl::makeFace( A, B, C, interior ),
		impl::makeFace( A, C, D, interior ),
		impl::makeFace( A, D, B, interior ),
		impl::makeFace( B, D, C, interior )
	};
}

void impl::expandPolytope( limen::stl::vector<pod::Face>& faces, const pod::SupportPoint& p, const pod::Vector3f& interior, float epsilon ) {
	limen::stl::vector<uint32_t> remove;
	limen::stl::vector<std::pair<pod::SupportPoint, pod::SupportPoint>> borders;
	
	remove.reserve( faces.size() );
	borders.reserve( faces.size() );

	// find faces visible to point
	for ( auto i = 0; i < faces.size(); ++i ) {
		if ( limen::vector::dot( faces[i].normal, p.p - faces[i].a.p ) > epsilon ) {
			remove.emplace_back(i);
			impl::addOrRemoveBorder( borders, { faces[i].a, faces[i].b } );
			impl::addOrRemoveBorder( borders, { faces[i].b, faces[i].c } );
			impl::addOrRemoveBorder( borders, { faces[i].c, faces[i].a } );
		}
	}

	// remove visible faces
	for ( auto i = (int32_t) remove.size() - 1; i >= 0; --i ) {
		auto idx = remove[i];
		faces[idx] = faces.back();
		faces.pop_back();
	}

	// stitch new faces from border edges to new point
	for ( auto& e : borders ) {
		faces.emplace_back(impl::makeFace( e.first, e.second, p, interior ));
	}
}

pod::Contact impl::epa( const pod::PhysicsBody& a, const pod::PhysicsBody& b, const pod::Simplex& simplex, uint32_t maxIterations ) {
	// EPA can't start from a flat or collinear simplex (touching shapes), and must not take the engine down
	// an invalid point marks the contact invalid, which generateClippingManifold() treats as no contact
	pod::Contact failed{};
	failed.point = { NAN, NAN, NAN };
	if ( !impl::isValidSimplex(simplex) ) return failed;

	auto interior = ( simplex.pts[0].p + simplex.pts[1].p + simplex.pts[2].p + simplex.pts[3].p ) * 0.25f;
	auto faces = impl::initialPolytope(simplex, interior);
	if ( faces.empty() ) return failed;
	size_t points = 4;

	for ( auto it = 0; it < maxIterations; ++it ) {
		// find closest face
		int32_t idx = -1;
		float minDist = FLT_MAX;
		for ( auto i = 0; i < faces.size(); ++i ) {
			if ( faces[i].distance < minDist ) {
				minDist = faces[i].distance;
				idx = i;
			}
		}
		
		if ( idx == -1 ) return failed; // no usable face (NaN distances)
		auto& f = faces[idx];

		// new support
		auto sp = impl::supportMinkowskiDetailed( a, b, f.normal );
		float d = limen::vector::dot( sp.p, f.normal );

		// converged when the support along the face's normal is no farther than the face, within float noise, which grows
		// with the shapes (an absolute EPS turned last-bit differences into expansions by a point already on the face),
		// or when the support is a point the polytope has (box faces tie: expanding by it only makes slivers)
		const float tolerance = 1.0e-4f * std::max( 1.0f, std::fabs( d ) );
		bool converged = d - f.distance <= tolerance || it == maxIterations - 1 || faces.size() > 8 * maxIterations; // (bounded work, whatever the polytope does)
		for ( size_t i = 0; !converged && i < faces.size(); ++i ) {
			const auto& face = faces[i];
			for ( const auto* v : { &face.a.p, &face.b.p, &face.c.p } ) if ( limen::vector::distanceSquared( *v, sp.p ) <= tolerance * tolerance ) { converged = true; break; }
		}

		if ( converged ) {
			// project origin onto triangle (in Minkowski space)
			auto bary = impl::computeBarycentric({}, f.a.p, f.b.p, f.c.p, true);

			// use barycentrics to blend real-body points
			auto pA = ( f.a.pA * bary.x ) + ( f.b.pA * bary.y ) + ( f.c.pA * bary.z );
			auto pB = ( f.a.pB * bary.x ) + ( f.b.pB * bary.y ) + ( f.c.pB * bary.z );

			auto contact = ( pA + pB ) * 0.5f;
			auto normal = f.normal;
			float penetration = limen::vector::dot( (pB - pA), normal );

			// flip normal
			if ( penetration < 0.0f ) {
				f.normal = -f.normal;
				penetration = -penetration;
			}

			return { contact, normal, penetration };
		}

		// outward is judged from the mean of the polytope's points: inside it, and farther from its faces as it grows, where the
		// simplex's centre (near a face's plane when GJK ended flat) flipped faces at random, broke the pairing of edges, and the
		// polytope grew by every face it saw
		interior = ( interior * float( points ) + sp.p ) / float( points + 1 ); ++points;
		impl::expandPolytope( faces, sp, interior, tolerance );
	}
	return failed;
}