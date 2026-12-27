#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/narrowphase.h>
#include <limen/utils/math/physics/constraints.h>
#include <limen/utils/math/physics/draw.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/graph/graph.h>


void impl::drawManifold( const pod::Manifold& manifold ) {
	if ( !limen::physics::settings.debugDraw.contacts ) return;
	for ( auto& contact : manifold.points ) {
		auto& start = contact.point;
		auto end = contact.point + (contact.normal * MIN(contact.penetration, 0.1f) * 2);

		limen::debug::addLine( start, end, pod::Vector4f{ 1, 0, 0, 1 } );
	}
}
void impl::drawBody( const pod::PhysicsBody& body ) {
	if ( !(body.collider.category & limen::physics::settings.debugDraw.mask) ) return;
	// draw wireframe
	switch ( body.collider.type ) {
		case pod::ShapeType::AABB:
			impl::drawAabb( body );
		break;
		case pod::ShapeType::OBB:
			impl::drawObb( body );
		break;
		case pod::ShapeType::SPHERE:
			impl::drawSphere( body );
		break;
		case pod::ShapeType::CAPSULE:
			impl::drawCapsule( body );
		break;
		case pod::ShapeType::PLANE:
			impl::drawPlane( body );
		break;
		case pod::ShapeType::TRIANGLE:
			impl::drawTriangle( body );
		break;
		case pod::ShapeType::MESH:
			impl::drawMesh( body );
		break;
		case pod::ShapeType::CONVEX_HULL:
			impl::drawHull( body );
		break;
	}
	// draw name
	auto& scene = limen::scene::current();
	auto& controller = scene.getController();
	auto& camera = scene.getCamera( controller );
	auto& bounds = body.bounds;
	
	auto transform = impl::getTransform( body );
	auto cameraTransform = limen::transform::flatten( camera.transform );
	auto cameraAxes = limen::transform::axes( cameraTransform );
	const auto& projection = limen::camera::projection( camera );
	auto fov = std::atan(1.0f / fabs(projection(1,1)));	
	auto angleThreshold = std::cos(fov * 1.5f);
	auto viewThresholdSq = std::pow(10, 2);

	cameraTransform.position.y -= 1;

	// continuously pick the closest point on the AABB
	auto position = impl::closestPointOnAABB( cameraTransform.position, bounds );
	auto dir = position - cameraTransform.position;
	auto magSq = limen::vector::magnitude( dir );
	if ( magSq > EPS2 ) dir /= std::sqrt( magSq );
	auto dot = limen::vector::dot( cameraAxes.forward, dir );
	position -= cameraAxes.forward * 0.1f;

	if ( magSq < viewThresholdSq && dot > angleThreshold ) {
		STATIC_THREAD_LOCAL(limen::stl::vector<limen::stl::string>, strings);
		strings.emplace_back( FMT_FORMAT("{}\n", limen::string::toString( *body.object ) ) );
		strings.emplace_back( FMT_FORMAT("Mass: {:.3f} kg ({})\n", body.inverseMass == 0.0f ? 0.0f : 1.0f / body.inverseMass, impl::similarMass( body )) );
		strings.emplace_back( FMT_FORMAT(
			"Position: {} | Pitch: {:.1f} | Yaw: {:.1f} | Roll: {:.1f}\n",
			limen::vector::toString( transform.position, "{}" ),
			(RAD_2_DEG) * limen::quaternion::pitch( transform.orientation ),
			(RAD_2_DEG) * limen::quaternion::yaw( transform.orientation ),
			(RAD_2_DEG) * limen::quaternion::roll( transform.orientation )
		) );
		if ( limen::vector::magnitude( body.velocity ) > EPS2 || limen::vector::magnitude( body.angularVelocity ) > EPS2 ) {
			strings.emplace_back( FMT_FORMAT( "Velocity: {} | Angular Velocity: {}\n", limen::vector::toString( body.velocity, "{}" ), limen::vector::toString( body.angularVelocity, "{}" ) ) ); 
		}
		strings.emplace_back( FMT_FORMAT("Awake: {} | Timer: {:.3f} | Grounded: {}\n", body.activity.awake, body.activity.sleepTimer, body.activity.grounded) );
		strings.emplace_back( FMT_FORMAT("Category: {:#X} | Mask: {:#X}", body.collider.category, body.collider.mask) );
		limen::debug::drawText( limen::string::join(strings, ""), position );
	}
}
void impl::drawConstraint( const pod::Constraint& constraint, bool always ) {
	if ( !always ) {
		if ( !limen::physics::settings.debugDraw.constraints ) return;
		if ( !(constraint.a->collider.category & limen::physics::settings.debugDraw.mask) ) return;
		if ( !(constraint.b->collider.category & limen::physics::settings.debugDraw.mask) ) return;
	}

	switch( constraint.type ) {
		case pod::ConstraintType::BALL_AND_SOCKET:
			impl::drawBallSocket( constraint );
		break;
		case pod::ConstraintType::HINGE:
			impl::drawHinge( constraint );
		break;
		case pod::ConstraintType::CONE_TWIST:
			impl::drawConeTwist( constraint );
		break;
		case pod::ConstraintType::RAGDOLL:
			impl::drawRagdoll( constraint );
		break;
		case pod::ConstraintType::SLIDER:
			impl::drawSlider( constraint );
		break;
		case pod::ConstraintType::DISTANCE:
			impl::drawDistance( constraint );
		break;
		case pod::ConstraintType::WELD:
			impl::drawWeld( constraint );
		break;
		case pod::ConstraintType::SPRING:
			impl::drawSpring( constraint );
		break;
		case pod::ConstraintType::PIN:
		case pod::ConstraintType::MOTOR:
		break;
	}
}

void impl::draw( const limen::physics::World& world, float dt ) {
	for ( auto* body : world.bodies ) impl::drawBody( *body );
	for ( auto* constraint : world.constraints ) impl::drawConstraint( *constraint );
}