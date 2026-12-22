#include <limen/utils/math/physics/ik.h>
#include <algorithm>
#include <cmath>

namespace {
	using Vec = pod::Vector3f;
	using Quat = pod::Quaternion<>;
	const float epsilon = 1.0e-6f;


	// joint positions and turns in the chain's space, kept as the solvers change one at a time
	struct Pose {
		limen::stl::vector<Vec> position;
		limen::stl::vector<Quat> rotation;
	};
	void refresh( const pod::IKChain& chain, Pose& pose, size_t from ) {
		const size_t count = chain.joints.size();
		pose.position.resize( count );
		pose.rotation.resize( count );
		for ( size_t i = from; i < count; ++i ) {
			auto& joint = chain.joints[i];
			if ( i == 0 ) {
				pose.position[0] = joint.position;
				pose.rotation[0] = joint.rotation;
			} else {
				pose.position[i] = pose.position[i - 1] + limen::quaternion::rotate( pose.rotation[i - 1], joint.position );
				pose.rotation[i] = limen::quaternion::normalize( limen::quaternion::multiply( pose.rotation[i - 1], joint.rotation ) );
			}
		}
	}
	void place( pod::IKChain& chain, Pose& pose, size_t i, const Quat& world ) {
		const Quat parent = i > 0 ? pose.rotation[i - 1] : Quat{ 0, 0, 0, 1 };
		chain.joints[i].rotation = limen::physics::ik::limit( chain.joints[i], limen::quaternion::normalize( limen::quaternion::multiply( limen::quaternion::conjugate( parent ), world ) ) );
		refresh( chain, pose, i );
	}

	// the weight and the rotation of the end: what the solvers do once the end is where it goes
	void finish( pod::IKChain& chain, Pose& pose, const limen::stl::vector<Quat>& original, const limen::physics::ik::Options& options ) {
		const size_t count = chain.joints.size();
		if ( options.tipRotation && count > 0 ) {
			const Quat parent = count > 1 ? pose.rotation[count - 2] : Quat{ 0, 0, 0, 1 };
			const Quat wanted = limen::quaternion::normalize( limen::quaternion::multiply( limen::quaternion::conjugate( parent ), *options.tipRotation ) );
			chain.joints[count - 1].rotation = limen::physics::ik::limit( chain.joints[count - 1], limen::quaternion::nlerp( chain.joints[count - 1].rotation, wanted, std::clamp( options.tipWeight, 0.0f, 1.0f ) ) );
		}
		if ( options.weight < 1.0f ) {
			const float weight = std::clamp( options.weight, 0.0f, 1.0f );
			for ( size_t i = 0; i + 1 < count; ++i ) chain.joints[i].rotation = limen::quaternion::nlerp( original[i], chain.joints[i].rotation, weight );
		}
		refresh( chain, pose, 0 );
	}
	limen::stl::vector<Quat> rotationsOf( const pod::IKChain& chain ) {
		limen::stl::vector<Quat> rotations( chain.joints.size() );
		for ( size_t i = 0; i < rotations.size(); ++i ) rotations[i] = chain.joints[i].rotation;
		return rotations;
	}
}

pod::Vector3f limen::physics::ik::rotationVector( const pod::Quaternion<>& rotation ) {
	Quat q = limen::quaternion::normalize( rotation );
	if ( q.w < 0.0f ) q = { -q.x, -q.y, -q.z, -q.w }; // the turn that is less than half of one
	const float s = std::sqrt( q.x * q.x + q.y * q.y + q.z * q.z );
	if ( s < 1.0e-8f ) return { q.x * 2.0f, q.y * 2.0f, q.z * 2.0f };
	const float angle = 2.0f * std::atan2( s, q.w );
	return { q.x * angle / s, q.y * angle / s, q.z * angle / s };
}

pod::Quaternion<> limen::physics::ik::fromRotationVector( const pod::Vector3f& vector ) {
	const float angle = limen::vector::norm( vector );
	if ( angle < 1.0e-8f ) return limen::quaternion::normalize( Quat{ vector.x * 0.5f, vector.y * 0.5f, vector.z * 0.5f, 1.0f } );
	const float half = angle * 0.5f, s = std::sin( half ) / angle;
	return { vector.x * s, vector.y * s, vector.z * s, std::cos( half ) };
}

pod::Quaternion<> limen::physics::ik::limit( const pod::IKJoint& joint, const pod::Quaternion<>& rotation ) {
	if ( !joint.limited ) return rotation;
	Vec rv = limen::physics::ik::rotationVector( limen::quaternion::multiply( limen::quaternion::conjugate( joint.rest ), rotation ) );
	rv.x = std::clamp( rv.x, joint.minimum.x, joint.maximum.x );
	rv.y = std::clamp( rv.y, joint.minimum.y, joint.maximum.y );
	rv.z = std::clamp( rv.z, joint.minimum.z, joint.maximum.z );
	return limen::quaternion::normalize( limen::quaternion::multiply( joint.rest, limen::physics::ik::fromRotationVector( rv ) ) );
}

void limen::physics::ik::forward( const pod::IKChain& chain, limen::stl::vector<pod::Vector3f>& positions, limen::stl::vector<pod::Quaternion<>>& rotations ) {
	Pose pose;
	refresh( chain, pose, 0 );
	positions = std::move( pose.position );
	rotations = std::move( pose.rotation );
}

limen::physics::ik::Result limen::physics::ik::solveTwoBone( pod::IKChain& chain, const pod::Vector3f& target, const pod::Vector3f& pole, const limen::physics::ik::Options& options ) {
	if ( chain.joints.size() != 3 ) return limen::physics::ik::solveCCD( chain, target, options );

	Result result;
	const auto original = rotationsOf( chain );
	Pose pose;
	refresh( chain, pose, 0 );

	const float l1 = limen::vector::norm( chain.joints[1].position ), l2 = limen::vector::norm( chain.joints[2].position );
	const Vec root = pose.position[0];
	const Vec toTarget = target - root;
	const float distance = limen::vector::norm( toTarget );
	if ( l1 > epsilon && l2 > epsilon && distance > epsilon ) {
		const Vec direction = toTarget * ( 1.0f / distance );
		const float low = std::fabs( l1 - l2 ), high = l1 + l2;
		const float reach = std::max( std::clamp( distance, low, high ), 1.0e-5f );
		const float along = ( l1 * l1 - l2 * l2 + reach * reach ) / ( 2.0f * reach );
		const float height = std::sqrt( std::max( 0.0f, l1 * l1 - along * along ) );

		// the side the middle goes to: the pole's part not along the way to the target, else the side it's on, else any
		Vec bend = limen::vector::norm( pole ) > epsilon ? pole : pose.position[1] - root;
		bend = bend - direction * limen::vector::dot( bend, direction );
		if ( limen::vector::norm( bend ) < 1.0e-5f ) {
			const Vec axis = std::fabs( direction.y ) < 0.9f ? Vec{ 0, 1, 0 } : Vec{ 1, 0, 0 };
			bend = axis - direction * limen::vector::dot( axis, direction );
		}
		bend = bend * ( 1.0f / limen::vector::norm( bend ) );

		const Vec middle = root + direction * along + bend * height;
		const Vec goal = root + direction * reach;

		place( chain, pose, 0, limen::quaternion::multiply( limen::quaternion::unitVectors( pose.position[1] - root, middle - root ), pose.rotation[0] ) );

		// a hinge (knee, elbow) bends about one axis, at right angles to the plane of the joints
		const auto& hinge = chain.joints[1];
		int free = -1, locked = 0;
		if ( hinge.limited ) for ( int axis = 0; axis < 3; ++axis ) {
			const float range = ( axis == 0 ? hinge.maximum.x - hinge.minimum.x : axis == 1 ? hinge.maximum.y - hinge.minimum.y : hinge.maximum.z - hinge.minimum.z );
			if ( range < 1.0e-3f ) ++locked; else free = axis;
		}
		if ( locked == 2 && free >= 0 ) {
			const Vec bone = pose.position[1] - root, next = goal - pose.position[1];
			const Vec normal = { bone.y * next.z - bone.z * next.y, bone.z * next.x - bone.x * next.z, bone.x * next.y - bone.y * next.x };
			if ( limen::vector::norm( bone ) > epsilon && limen::vector::norm( normal ) > 1.0e-5f * limen::vector::norm( bone ) * limen::vector::norm( next ) ) {
				const Vec k = bone * ( 1.0f / limen::vector::norm( bone ) );
				const float low = free == 0 ? hinge.minimum.x : free == 1 ? hinge.minimum.y : hinge.minimum.z, high = free == 0 ? hinge.maximum.x : free == 1 ? hinge.maximum.y : hinge.maximum.z;
				// hinge axis in the first joint's frame now and wanted: the plane normal and the side the hinge bends toward
				const Vec axisLocal = free == 0 ? Vec{ 1, 0, 0 } : free == 1 ? Vec{ 0, 1, 0 } : Vec{ 0, 0, 1 };
				const Vec now = limen::quaternion::rotate( pose.rotation[0], limen::quaternion::rotate( hinge.rest, axisLocal ) );
				const Vec wanted = normal * ( ( low + high > 0.0f ? 1.0f : -1.0f ) / limen::vector::norm( normal ) );
				const Vec a = now - k * limen::vector::dot( now, k ), b = wanted - k * limen::vector::dot( wanted, k );
				if ( limen::vector::norm( a ) > epsilon && limen::vector::norm( b ) > epsilon ) {
					const Vec c = { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
					const float roll = std::atan2( limen::vector::dot( c, k ), limen::vector::dot( a, b ) );
					place( chain, pose, 0, limen::quaternion::multiply( limen::quaternion::axisAngle( k, roll ), pose.rotation[0] ) );
				}
			}
		}
		place( chain, pose, 1, limen::quaternion::multiply( limen::quaternion::unitVectors( pose.position[2] - pose.position[1], goal - pose.position[1] ), pose.rotation[1] ) );
	}
	finish( chain, pose, original, options );
	result.error = limen::vector::norm( target - pose.position[2] );
	result.iterations = 1;
	result.reached = result.error <= options.tolerance;
	return result;
}

limen::physics::ik::Result limen::physics::ik::solveCCD( pod::IKChain& chain, const pod::Vector3f& target, const limen::physics::ik::Options& options ) {
	Result result;
	const size_t count = chain.joints.size();
	const auto original = rotationsOf( chain );
	Pose pose;
	refresh( chain, pose, 0 );
	if ( count >= 2 ) {
		int iteration = 0;
		for ( ; iteration < options.iterations; ++iteration ) {
			if ( limen::vector::norm( target - pose.position[count - 1] ) <= options.tolerance ) break;
			for ( size_t i = count - 1; i-- > 0; ) {
				const Vec toEnd = pose.position[count - 1] - pose.position[i], toTarget = target - pose.position[i];
				if ( limen::vector::norm( toEnd ) < epsilon || limen::vector::norm( toTarget ) < epsilon ) continue;
				place( chain, pose, i, limen::quaternion::multiply( limen::quaternion::unitVectors( toEnd, toTarget ), pose.rotation[i] ) );
			}
		}
		result.iterations = iteration;
	}
	finish( chain, pose, original, options );
	result.error = count > 0 ? limen::vector::norm( target - pose.position[count - 1] ) : 0.0f;
	result.reached = result.error <= options.tolerance;
	return result;
}

limen::physics::ik::Result limen::physics::ik::solve( pod::IKChain& chain, const pod::Vector3f& target, const pod::Vector3f& pole, const limen::physics::ik::Options& options ) {
	return chain.joints.size() == 3 ? limen::physics::ik::solveTwoBone( chain, target, pole, options ) : limen::physics::ik::solveCCD( chain, target, options );
}
