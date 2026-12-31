#pragma once

#include "structs.h"
#include <limen/utils/mesh/mesh.h>
#include "draw.h"

// to-do: organize this mess
namespace impl {
	size_t makePairKey( const pod::PhysicsBody& a, const pod::PhysicsBody& b );
	void wakeBody( pod::PhysicsBody& body );
	// what the media do to the body: water, ladder and buoyancy before integration, drag after
	void LIMEN_API applyMedia( pod::PhysicsBody& body, float dt );
	void LIMEN_API dampInMedia( pod::PhysicsBody& body, float dt );

	void sleepBody( pod::PhysicsBody& body );
	void updateActivity( pod::PhysicsBody& body, float dt );

	pod::Transform<> getTransform( const pod::PhysicsBody& body );
		// turns a body by `dq` about its collider's centre, where its mass is
		void LIMEN_API rotateAboutCenter( pod::PhysicsBody&, const pod::Quaternion<>& dq );
	pod::Vector3f getPosition( const pod::PhysicsBody& body, bool useTransform = false );
	pod::Vector3f apply( const pod::Transform<>& t, const pod::Vector3f& p );
	pod::Vector3f applyInverse( const pod::Transform<>& t, const pod::Vector3f& p );

	pod::PhysicsBody physicsBodyHullView( const pod::PhysicsBody& body, int32_t index = -1 );
	pod::PhysicsBody physicsBodyTriView( const pod::TriangleWithNormal triangle, const pod::PhysicsBody& body = {} );
	pod::PhysicsBody physicsBodyTriView( const pod::PhysicsBody& body, size_t triID );
	
	bool shouldCollide( const pod::Collider& a, const pod::Collider& b );
	bool shouldCollide( const pod::PhysicsBody& a, const pod::PhysicsBody& b );
	bool spares( const pod::PhysicsBody& a, const pod::PhysicsBody& b ); // one spares the other's entity (a projectile and what launched it)

	// portals (portal.cpp): an open one (its partner is there) with its partner and what passing it does; one that leads nowhere is
	// here as another's way out, for what is coming out of it
	struct OpenPortal { pod::Portal self, partner; pod::Transform<> through; bool leads = true; };
	void openPortals( const limen::physics::World&, limen::stl::vector<impl::OpenPortal>& );
	// which opening each body is in, and those whose middle passed one moved out of its partner: after the velocities are integrated
	void portalStep( limen::physics::World&, const limen::stl::vector<impl::OpenPortal>& open, float dt );
	// a pair's contacts behind an opening one of them is in (the other not) are not there: portalCarved, a point where its hole is and what lines it
	void portalFilter( const limen::stl::vector<impl::OpenPortal>& open, pod::Manifold& );
	bool portalCarved( const pod::Portal&, const pod::Vector3f& point );
	// the four boxes that line an opening behind its plane, for what is in it
	constexpr size_t PORTAL_LINING = 4;
	void portalLining( const pod::Portal&, pod::PhysicsBody* bodies, pod::Transform<>* transforms );
	// what is still about the partner, where the part of `body` past the opening is (Source's linked physics: the far side's world carried into the near
	// side's frame): world.bodies' indices; and one of them as such a stand-in (its transform's place given), and a stand-in's contacts but those past the plane
	void portalBeyond( const limen::physics::World&, const impl::OpenPortal&, const pod::PhysicsBody& body, limen::stl::vector<uint32_t>& out );
	void portalStandIn( const impl::OpenPortal&, const pod::PhysicsBody& other, pod::PhysicsBody& standIn, pod::Transform<>& transform );
	void portalPast( const pod::Portal&, pod::Manifold&, const pod::PhysicsBody* standIn = NULL );
	// the nearest open portal a ray goes into before `distance`, and how far along it is: none, NULL
	const impl::OpenPortal* portalEntered( const limen::stl::vector<impl::OpenPortal>& open, const pod::Ray&, float distance, float& at );

	limen::stl::string similarMass( const pod::PhysicsBody& );
	
	pod::Matrix3f computeWorldInverseInertia( const pod::PhysicsBody& b );
	pod::Vector3f normalizeDelta( const pod::Vector3f& delta, float dist, const pod::Vector3f& fallback = pod::Vector3f{0,1,0} );
	pod::Vector3f computeTangent( const pod::Vector3f& normal );
	// contact coefficient from the bodies' (higher priority mode wins: AVERAGE < MIN < MULTIPLY < MAX)
	float combineMaterial( pod::CombineMode a, pod::CombineMode b, float valueA, float valueB );
	
	pod::Vector3f closestPointOnSegment( const pod::Vector3f& p, const pod::Vector3f& a, const pod::Vector3f& b );
	std::pair<pod::Vector3f, pod::Vector3f> closestSegmentSegment( const pod::Vector3f& A, const pod::Vector3f& B, const pod::Vector3f& C, const pod::Vector3f& D );
	pod::Vector3f closestPointSegmentAabb( const pod::Vector3f& p1, const pod::Vector3f& p2, const pod::AABB& box );
	
	pod::Vector3f computeBarycentric( const pod::Vector3f& p, const pod::Vector3f& a, const pod::Vector3f& b, const pod::Vector3f& c, bool clamps = false );
	pod::Vector3f computeBarycentric(const pod::Vector3f& p, const pod::Triangle& tri, bool clamps = false );
	pod::Vector3f interpolateWithBarycentric( const pod::Vector3f& bary, const pod::Vector3f a, const pod::Vector3f b, const pod::Vector3f c );
	pod::Vector3f interpolateWithBarycentric( const pod::Vector3f& bary, const pod::Vector3f points[3] );
	bool pointInTriangle( const pod::Vector3f& p, const pod::Vector3f& a, const pod::Vector3f& b, const pod::Vector3f& c );
	bool pointInTriangle( const pod::Vector3f& p, const pod::Triangle& tri );
	pod::Vector3f closestPointOnTriangle( const pod::Vector3f& p, const pod::Vector3f& a, const pod::Vector3f& b, const pod::Vector3f& c );
	pod::Vector3f closestPointOnTriangle( const pod::Vector3f& p, const pod::Triangle& tri );
	pod::Vector3f orientNormalToAB( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Vector3f n );
	float segmentTriangleDistanceSq( const pod::Vector3f& p0, const pod::Vector3f& p1, const pod::Triangle& tri, pod::Vector3f& outSeg, pod::Vector3f& outTri );
	bool testSeparatingAxis( const pod::Triangle& triangle, const pod::OBB& box, const pod::Vector3f& axis, const pod::Vector3f axes[3], float& outMinOverlap, pod::Vector3f& outBestAxis );
	bool testSeparatingAxis( const pod::OBB& boxA, const pod::OBB& boxB, const pod::Vector3f axesA[3], const pod::Vector3f axesB[3], const pod::Vector3f& axis, float& outMinOverlap, pod::Vector3f& outBestAxis );
	void clipPolygon( pod::Vector3f* poly, int& polyCount, const pod::Plane& plane );
	void clipPolygon( pod::Vector3f* poly, int& polyCount, const pod::AABB& plane );
	pod::Vector3f triangleCenter( const pod::Triangle& tri );
	pod::Vector3f triangleNormal( const pod::Triangle& tri );
	pod::Vector3f triangleNormal( const pod::TriangleWithNormal& tri );
	pod::TriangleWithNormal fetchTriangle( const limen::Mesh& mesh, size_t triID, const pod::PhysicsBody& body );

	float getMaterialTransmittance( const limen::stl::string& materialName );
	limen::stl::string getMaterialName( const pod::PhysicsBody& body, uint32_t triID );

	/*FORCE_INLINE*/ bool aabbOverlap( const pod::AABB& a, const pod::AABB& b );
	/*FORCE_INLINE*/ float aabbSurfaceArea( const pod::AABB& aabb );
	/*FORCE_INLINE*/ pod::AABB computeSegmentAABB( const pod::Vector3f& p1, const pod::Vector3f p2, float r );
	/*FORCE_INLINE*/ pod::Vector3f closestPointOnAABB( const pod::Vector3f& p, const pod::AABB& box );
	/*FORCE_INLINE*/ pod::AABB computeTriangleAABB( const pod::Triangle& tri );
	pod::AABB computeConvexHullAABB( const limen::Mesh::View& view, const limen::Mesh::AttributeView& positions, pod::AABB bounds = { {  FLT_MAX,  FLT_MAX,  FLT_MAX }, { -FLT_MAX, -FLT_MAX, -FLT_MAX } }  );
	/*FORCE_INLINE*/ pod::AABB computeConvexHullAABB( const limen::Mesh::View& view, pod::AABB bounds = { {  FLT_MAX,  FLT_MAX,  FLT_MAX }, { -FLT_MAX, -FLT_MAX, -FLT_MAX } }  );
	/*FORCE_INLINE*/ pod::AABB mergeAabb( const pod::AABB& a, const pod::AABB& b );
	/*FORCE_INLINE*/ pod::Vector3f aabbCenter( const pod::AABB& aabb );
	/*FORCE_INLINE*/ pod::Vector3f aabbExtent( const pod::AABB& aabb );
	/*FORCE_INLINE*/ pod::Vector3f obbMin( const pod::OBB& obb );
	/*FORCE_INLINE*/ pod::Vector3f obbMax( const pod::OBB& obb );
	/*FORCE_INLINE*/ pod::OBB aabbToObb( const pod::AABB& aabb );
	/*FORCE_INLINE*/ pod::AABB obbToAabb( const pod::OBB& obb );
	/*FORCE_INLINE*/ void boxAxes( pod::Vector3f axes[3] );
	/*FORCE_INLINE*/ void boxAxes( pod::Vector3f axes[3], const pod::Transform<>& transform );
	/*FORCE_INLINE*/ pod::Vector3f extentFromAxes( const pod::OBB& box, const pod::Vector3f axes[3] );
	/*FORCE_INLINE*/ float projectExtents( const pod::OBB& box, const pod::Vector3f& normal, const pod::Vector3f axes[3] );

	void getCorners( const pod::AABB& aabb, pod::Vector3f corners[8] );
	void getCorners( const pod::AABB& aabb, const pod::Transform<>& transform, pod::Vector3f corners[8] );
	pod::AABB transformAabbToWorld( const pod::AABB& localBox, const pod::Transform<>& transform );
	pod::AABB scaleAabb( const pod::AABB& box, const pod::Vector3f& scale );
	// a collider's shape in the world, by the rule at pod::Collider
	float scaledRadius( float radius, const pod::Vector3f& scale );
	float radiusOf( const pod::PhysicsBody& body ); // a sphere's or a capsule's
	pod::Vector3f scaledNormal( const pod::Vector3f& normal, const pod::Vector3f& scale ); // a mesh's or hull's, before it is turned
	pod::OBB scaledObb( const pod::OBB& box, const pod::Vector3f& scale ); // in its body's frame, before it is turned and placed
	pod::OBB worldObb( const pod::OBB& box, const pod::Transform<>& transform ); // along boxAxes( axes, transform )
	std::pair<pod::Vector3f, pod::Vector3f> getCapsuleSegment( const pod::PhysicsBody& body );
	pod::AABB computeAABB( const pod::PhysicsBody& body );
	pod::AABB transformAabbToLocal( const pod::AABB& box, const pod::Transform<>& transform );

	/*FORCE_INLINE*/ bool aabbOverlap( const pod::qAABB& a, const pod::qAABB& b );
	/*FORCE_INLINE*/ pod::qAABB mergeAabb( const pod::qAABB& a, const pod::qAABB& b );
	/*FORCE_INLINE*/ pod::qAABB quantizeAABB( const pod::AABB& box, const pod::AABB& root, const pod::Vector3f& invScale );
	/*FORCE_INLINE*/ pod::AABB dequantizeAABB( const pod::qAABB& qbox, const pod::AABB& root );
	/*FORCE_INLINE*/ pod::AABB dequantizeAABB( const pod::qAABB& qbox, const pod::AABB& root, const pod::Vector3f& scale );
	/*FORCE_INLINE*/ pod::Vector3f computeDequantizeScale( const pod::AABB& root );
	/*FORCE_INLINE*/ pod::Vector3f computeQuantizeScale( const pod::AABB& root );

}