#include <limen/engine/graph/graph.h>
#include <limen/engine/animation/animator.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/physics/narrowphase/ray.h>

#include <utility>

// the rig stage after animation: ik chains, spring bones and feet, from limen::Animator::Rigging by node name
namespace {
	using Vec = pod::Vector3f;
	using Quat = pod::Quaternion<>;


	// a node's pose; every node the rig reads or moves is a joint
	pod::Transform<>& poseOf( limen::Object& root, int32_t index ) { return limen::animator::pose( limen::animator::of( root ), index ); }
	// callers have an animator
	pod::Rig& rigOf( limen::Object& root ) { return limen::animator::of( root )->rig; }

	// a node's joint, its parent joint, and that joint's node; -1 if none
	int32_t jointIn( const limen::Animator& animator, int32_t node ) { return 0 <= node && node < (int32_t) animator.jointOf.size() ? animator.jointOf[node] : -1; }
	int32_t jointAbove( const limen::Animator& animator, int32_t node ) { const int32_t joint = ::jointIn( animator, node ); return joint >= 0 ? animator.joints[joint].parent : -1; }
	int32_t nodeAbove( const limen::Animator& animator, int32_t node ) { const int32_t above = ::jointAbove( animator, node ); return above >= 0 ? animator.joints[above].node : -1; }

	// a joint's world frame: the root's transform, then each joint down to it; scale is taken as uniform, its x
	pod::Transform<> armature( limen::Object& root ) {
		if ( !root.hasComponent<pod::Transform<>>() ) return {};
		return limen::transform::flatten( root.getComponent<pod::Transform<>>() );
	}
	pod::Transform<> frameAt( limen::Object& root, const limen::Animator& animator, int32_t joint ) {
		int32_t path[96];
		size_t depth = 0;
		for ( int32_t i = joint; i >= 0 && depth < 96; i = animator.joints[i].parent ) path[depth++] = i;
		pod::Transform<> f = armature( root );
		while ( depth > 0 ) {
			pod::Transform<> local = animator.joints[path[--depth]].pose;
			local.reference = &f;
			f = limen::transform::flatten( local, 1 );
		}
		return f;
	}
	// a node's frame, and its parent's
	pod::Transform<> frameOf( limen::Object& root, int32_t node ) { const auto& animator = *limen::animator::of( root ); return ::frameAt( root, animator, ::jointIn( animator, node ) ); }
	pod::Transform<> parentFrameOf( limen::Object& root, int32_t node ) { const auto& animator = *limen::animator::of( root ); return ::frameAt( root, animator, ::jointAbove( animator, node ) ); }

	// a node by name, -1 if none
	int32_t nodeRef( const limen::stl::string& name, const limen::stl::unordered_map<limen::stl::string, int32_t>& names ) {
		auto it = names.find( name );
		return it == names.end() ? -1 : it->second;
	}

	// chains and spring bones resolved to nodes, keeping existing targets; rebuilt when rig.stale
	bool resolve( limen::Object& root ) {
		auto& rig = ::rigOf( root );
		if ( !rig.stale ) return false;
		rig.stale = false;
		auto& animator = *limen::animator::of( root );
		const auto& settings = animator.rigging;
		auto old = std::move( rig.chains );
		rig.chains.clear();
		rig.springs.clear();

		bool restored = false;
		for ( auto& d : rig.driven ) {
			if ( !d.valid ) continue;
			auto& transform = ::poseOf( root, d.node );
			if ( transform.orientation == d.written ) transform.orientation = d.base;
			if ( transform.position == d.writtenPosition ) transform.position = d.basePosition;
			restored = true;
		}
		rig.driven.clear();

		const bool hasChains = !settings.ik.empty();
		const bool hasSprings = !settings.springs.empty();
		const bool hasGroups = !settings.springChains.empty();
		rig.colliders.clear();
		rig.groups.clear();
		rig.rules.clear();
		const limen::physics::World* world = rig.ground.world;
		float drop = rig.ground.drop;
		rig.ground = pod::Rig::Ground{};
		rig.ground.world = world;
		rig.ground.drop = drop;
		if ( !hasChains && !hasSprings && !hasGroups ) return restored;

		limen::stl::unordered_map<limen::stl::string, int32_t> nodes;
		for ( int32_t i = (int32_t) limen::graph::modelOf( root ).nodes.size() - 1; i >= 0; --i ) nodes[limen::graph::nameOf( limen::graph::modelOf( root ), i )] = i; // the first of a name
		limen::stl::unordered_map<int32_t, size_t> driven;
		auto drive = [&]( int32_t node ) {
			auto it = driven.find( node );
			if ( it != driven.end() ) return it->second;
			limen::animator::add( limen::graph::modelOf( root ), animator, node ); // what it moves must be a joint
			auto& d = rig.driven.emplace_back();
			d.node = node;
			return driven[node] = rig.driven.size() - 1;
		};

		// colliders the spring bones stay out of, and a lookup by name
		for ( const auto& entry : settings.colliders ) {
			pod::Rig::Collider collider;
			collider.name = entry.name;
			collider.node = ::nodeRef( entry.node, nodes );
			if ( collider.node < 0 ) { LIMEN_MSG_WARNING( "Collider '{}' is on a node that the graph does not have: not used", collider.name ); continue; }
			limen::animator::add( limen::graph::modelOf( root ), animator, collider.node ); // its place is read each frame
			collider.local.capsule = entry.shape == "capsule";
			collider.local.inside = entry.inside;
			collider.local.head = entry.offset;
			collider.local.tail = collider.local.capsule ? entry.tail : collider.local.head;
			collider.local.radius = entry.radius;
			collider.world = collider.local;
			rig.colliders.emplace_back( std::move( collider ) );
		}
		auto collidersOf = [&]( const limen::stl::vector<limen::stl::string>& names ) {
			limen::stl::vector<size_t> found;
			for ( const auto& name : names ) for ( size_t i = 0; i < rig.colliders.size(); ++i ) if ( rig.colliders[i].name == name ) found.emplace_back( i );
			return found;
		};

		for ( const auto& entry : settings.ik ) {
			pod::Rig::Chain chain;
			chain.name = entry.name;
			bool ok = entry.joints.size() >= 2;
			if ( ok ) for ( const auto& name : entry.joints ) {
				auto it = nodes.find( name );
				if ( it == nodes.end() ) { ok = false; break; }
				limen::animator::add( limen::graph::modelOf( root ), animator, it->second );
				if ( !chain.joints.empty() && ::nodeAbove( animator, it->second ) != chain.joints.back() ) { ok = false; break; } // each is the child of the one before
				chain.joints.emplace_back( it->second );
			}
			if ( !ok ) {
				LIMEN_MSG_WARNING( "IK chain '{}' does not name joints that are each the child of the one before: not used", chain.name );
				continue;
			}
			chain.pole = entry.pole;
			chain.sole = entry.sole;
			chain.limits.resize( chain.joints.size() );
			for ( size_t i = 0; i < chain.joints.size(); ++i ) {
				auto& limit = chain.limits[i];
				limit.rest = ::poseOf( root, chain.joints[i] ).orientation;
				if ( const auto found = entry.limits.find( limen::graph::nameOf( limen::graph::modelOf( root ), chain.joints[i] ) ); found != entry.limits.end() ) {
					const auto& is = found->second;
					limit.limited = true;
					limit.minimum = is.min; limit.maximum = is.max;
					if ( !limen::math::isNaN( is.rest.x ) ) limit.rest = limen::quaternion::normalize( Quat{ is.rest.x, is.rest.y, is.rest.z, is.rest.w } );
				}
				chain.driven.emplace_back( drive( chain.joints[i] ) );
			}
			for ( auto& before : old ) if ( before.name == chain.name ) {
				chain.targeted = before.targeted; chain.target = before.target; chain.weight = before.weight;
				chain.rotated = before.rotated; chain.rotation = before.rotation; chain.rotationWeight = before.rotationWeight;
			}
			rig.chains.emplace_back( std::move( chain ) );
		}

		for ( const auto& entry : settings.springs ) {
			auto it = nodes.find( entry.bone );
			if ( it == nodes.end() ) {
				LIMEN_MSG_WARNING( "Spring bone '{}' is not a node of the graph: not used", entry.bone );
				continue;
			}
			pod::Rig::Spring spring;
			spring.node = it->second;
			auto& bone = spring.bone;
			bone.flags = entry.flags;
			bone.left = entry.left; bone.up = entry.up; bone.forward = entry.forward;
			bone.length = entry.length;
			bone.gravity = entry.gravity;
			bone.yawStiffness = entry.yaw.x; bone.yawDamping = entry.yaw.y;
			bone.pitchStiffness = entry.pitch.x; bone.pitchDamping = entry.pitch.y;
			bone.alongStiffness = entry.along.x; bone.alongDamping = entry.along.y;
			bone.angleLimit = entry.angle;
			bone.minYaw = entry.yawLimit.x; bone.maxYaw = entry.yawLimit.y;
			bone.minPitch = entry.pitchLimit.x; bone.maxPitch = entry.pitchLimit.y;
			bone.baseGravity = entry.base.gravity;
			bone.baseStiffness = entry.base.stiffness;
			bone.baseDamping = entry.base.damping;
			bone.baseMinimum = entry.base.min; bone.baseMaximum = entry.base.max; bone.baseFriction = entry.base.friction;
			spring.driven = drive( spring.node );
			spring.colliders = collidersOf( entry.colliders );
			rig.springs.emplace_back( std::move( spring ) );
		}

		for ( const auto& entry : settings.springChains ) {
			pod::Rig::Group group;
			group.name = entry.name;
			group.colliders = collidersOf( entry.colliders );
			pod::SpringLink common;
			common.stiffness = entry.stiffness;
			common.drag = entry.drag;
			common.gravity = entry.gravity;
			common.gravityDirection = entry.gravityDir;
			common.radius = entry.radius;
			for ( const auto& is : entry.bones ) {
				const int32_t node = ::nodeRef( is.node, nodes );
				if ( node < 0 ) continue;
				pod::Rig::Group::Bone bone;
				bone.node = node;
				bone.link = common;
				// per-bone overrides of the chain's
				if ( !limen::math::isNaN( is.stiffness ) ) bone.link.stiffness = is.stiffness;
				if ( !limen::math::isNaN( is.drag ) ) bone.link.drag = is.drag;
				if ( !limen::math::isNaN( is.gravity ) ) bone.link.gravity = is.gravity;
				if ( !limen::math::isNaN( is.gravityDir.x ) ) bone.link.gravityDirection = is.gravityDir;
				if ( !limen::math::isNaN( is.radius ) ) bone.link.radius = is.radius;
				bone.driven = drive( node );
				group.bones.emplace_back( std::move( bone ) );
			}
			// tail: the first child joint, in the bone's axes; with none, a bit past the parent
			for ( auto& bone : group.bones ) {
				const int32_t joint = ::jointIn( animator, bone.node );
				const auto& transform = animator.joints[joint].pose;
				Vec toward = {};
				float distance = 0.0f;
				for ( size_t child = joint + 1; child < animator.joints.size(); ++child ) if ( animator.joints[child].parent == joint ) {
					toward = animator.joints[child].pose.position;
					distance = limen::vector::norm( toward );
					break;
				}
				// a child that is not a joint, VRM 1.0's end: its rest position
				if ( const auto& children = limen::graph::modelOf( root ).nodes[bone.node].children; distance < 1.0e-6f && !children.empty() ) {
					toward = limen::graph::localOf( limen::graph::modelOf( root ), children[0] ).position;
					distance = limen::vector::norm( toward );
				}
				if ( distance < 1.0e-6f ) {
					distance = 0.07f;
					toward = limen::vector::norm( transform.position ) > 1.0e-6f ? limen::quaternion::rotate( limen::quaternion::conjugate( transform.orientation ), transform.position ) : Vec{ 0, 1, 0 };
				}
				bone.axis = toward * ( 1.0f / std::max( limen::vector::norm( toward ), 1.0e-9f ) );
				bone.length = distance;
			}
			if ( !group.bones.empty() ) rig.groups.emplace_back( std::move( group ) );
		}
		// where each animation has a chain on the ground
		for ( const auto& [ animation, list ] : settings.rules ) for ( const auto& entry : list ) {
			pod::Rig::Rule rule;
			bool found = false;
			for ( size_t i = 0; i < rig.chains.size(); ++i ) if ( rig.chains[i].name == entry.chain ) { rule.chain = i; found = true; }
			if ( !found ) continue;
			rule.type = entry.type;
			rule.start = entry.start; rule.peak = entry.peak;
			rule.tail = entry.tail; rule.end = entry.end;
			rig.rules[animation].emplace_back( rule );
		}

		// feet on the ground
		{
			const auto& entry = settings.ground;
			auto& ground = rig.ground;
			for ( const auto& name : entry.feet ) for ( size_t i = 0; i < rig.chains.size(); ++i ) if ( rig.chains[i].name == name ) ground.feet.emplace_back( i );
			ground.probe = entry.probe;
			ground.margin = entry.margin;
			ground.rate = entry.rate;
			ground.floor = entry.floor;
			ground.align = entry.align;
			ground.lock = entry.lock;
			ground.body = entry.body.empty() ? -1 : ::nodeRef( entry.body, nodes );
			if ( ground.body < 0 && !ground.feet.empty() ) {
				ground.body = ::nodeAbove( animator, rig.chains[ground.feet[0]].joints[0] );
				for ( auto i : ground.feet ) if ( ::nodeAbove( animator, rig.chains[i].joints[0] ) != ground.body ) ground.body = -1;
			}
			if ( ground.body >= 0 ) ground.bodyDriven = drive( ground.body );
			ground.enabled = !ground.feet.empty();
		}
		LIMEN_MSG_DEBUG_IN( Asset, "Rig: {} chains and {} spring bones ({} nodes of them)", rig.chains.size(), rig.springs.size(), rig.driven.size() );
		return restored;
	}

	bool ragdolled( const limen::graph::Instance* instance, int32_t node ) {
		const auto* entity = instance ? instance->entityOf( node ) : NULL;
		return entity && entity->hasComponent<pod::PhysicsBody>();
	}

	// drives a node: the animation's pose saved as its base, the stage's result written
	void drive( limen::Object& root, size_t index, const Quat& rotation, const Vec* position = NULL ) {
		auto& d = ::rigOf( root ).driven[index];
		auto& transform = ::poseOf( root, d.node );
		if ( !d.valid ) { d.base = transform.orientation; d.basePosition = transform.position; }
		transform.orientation = rotation;
		if ( position ) transform.position = *position;
		d.written = transform.orientation;
		d.writtenPosition = transform.position;
		d.valid = true;
		::rigOf( root ).active = true;
	}

	// rotation between two orthonormal axis sets of the same handedness
	Quat turnBetween( const pod::SpringFrame& from, const pod::SpringFrame& to ) {
		const Vec a[3] = { from.left, from.up, from.forward }, b[3] = { to.left, to.up, to.forward };
		float m[3][3] = {};
		auto comp = []( const Vec& v, int k ) { return k == 0 ? v.x : k == 1 ? v.y : v.z; };
		for ( int i = 0; i < 3; ++i ) for ( int j = 0; j < 3; ++j ) m[i][j] = comp( b[0], i ) * comp( a[0], j ) + comp( b[1], i ) * comp( a[1], j ) + comp( b[2], i ) * comp( a[2], j );
		Quat q;
		const float trace = m[0][0] + m[1][1] + m[2][2];
		if ( trace > 0.0f ) {
			const float s = std::sqrt( trace + 1.0f ) * 2.0f;
			q = { ( m[2][1] - m[1][2] ) / s, ( m[0][2] - m[2][0] ) / s, ( m[1][0] - m[0][1] ) / s, 0.25f * s };
		} else if ( m[0][0] > m[1][1] && m[0][0] > m[2][2] ) {
			const float s = std::sqrt( 1.0f + m[0][0] - m[1][1] - m[2][2] ) * 2.0f;
			q = { 0.25f * s, ( m[0][1] + m[1][0] ) / s, ( m[0][2] + m[2][0] ) / s, ( m[2][1] - m[1][2] ) / s };
		} else if ( m[1][1] > m[2][2] ) {
			const float s = std::sqrt( 1.0f + m[1][1] - m[0][0] - m[2][2] ) * 2.0f;
			q = { ( m[0][1] + m[1][0] ) / s, 0.25f * s, ( m[1][2] + m[2][1] ) / s, ( m[0][2] - m[2][0] ) / s };
		} else {
			const float s = std::sqrt( 1.0f + m[2][2] - m[0][0] - m[1][1] ) * 2.0f;
			q = { ( m[0][2] + m[2][0] ) / s, ( m[1][2] + m[2][1] ) / s, 0.25f * s, ( m[1][0] - m[0][1] ) / s };
		}
		return limen::quaternion::normalize( q );
	}

	bool sameFrame( const pod::SpringFrame& a, const pod::SpringFrame& b, float tolerance ) {
		return limen::vector::norm( a.position - b.position ) <= tolerance && limen::vector::norm( a.forward - b.forward ) <= 1.0e-5f && limen::vector::norm( a.up - b.up ) <= 1.0e-5f && limen::vector::norm( a.left - b.left ) <= 1.0e-5f;
	}
}

namespace {
	void claim( limen::Object& root, size_t index );
	void commit( limen::Object& root, size_t index );

	// foot lock: while the animation's rule has the foot down, it is held where it landed
	bool lockFoot( limen::Object& root, size_t index, pod::Rig::Chain& chain, Vec& target ) {
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
		const auto* animator = limen::animator::of( root );
		const bool playing = animator && !animator->sequence.empty();
		chain.latched = chain.latched && playing;
		if ( !playing ) return false;
		auto animation = resources.animations.map.find( animator->sequence.front() );
		if ( animation == resources.animations.map.end() || animation->second.end <= 0.0f ) { chain.latched = false; return false; }
		auto rules = ::rigOf( root ).rules.find( animation->second.name );
		if ( rules == ::rigOf( root ).rules.end() ) { chain.latched = false; return false; }
		for ( auto& rule : rules->second ) {
			if ( rule.chain != index ) continue;
			float p = std::clamp( ( animator->timed == animator->sequence.front() ? animator->time : 0.0f ) / animation->second.end, 0.0f, 1.0f );
			if ( rule.end > 1.0f && p < rule.start ) p += 1.0f;
			float weight = 0.0f;
			if ( p >= rule.peak && p <= rule.tail ) {
				weight = 1.0f;
				if ( !chain.latched ) { chain.latch = target; chain.latched = true; }
			} else if ( p > rule.tail && p < rule.end ) {
				const float a = 1.0f - ( p - rule.tail ) / std::max( rule.end - rule.tail, 1.0e-4f );
				weight = a * a * ( 3.0f - 2.0f * a );
			}
			if ( !chain.latched || weight <= 0.0f ) { chain.latched = false; return false; }
			if ( limen::vector::norm( chain.latch - target ) > 0.75f ) { chain.latched = false; return false; }
			target = target + ( chain.latch - target ) * weight;
			return true;
		}
		chain.latched = false;
		return false;
	}

	// feet on the ground: where the ground is under each foot, lower the body to the lowest
	void groundFeet( limen::Object& root, float delta ) {
		auto& rig = ::rigOf( root );
		auto& ground = rig.ground;
		const pod::Transform<> armature = ::armature( root );
		const float floor = armature.position.y - ground.floor * armature.scale.x; // the floor the animation was authored on
		const float follow = 1.0f - std::exp( -ground.rate * delta );
		const limen::physics::World& world = ground.world ? *ground.world : limen::physics::getWorld();
		float lowest = 0.0f;
		for ( auto index : ground.feet ) {
			auto& chain = rig.chains[index];
			chain.grounded = false;
			if ( ( chain.targeted && chain.weight > 0.0f ) || chain.joints.empty() ) continue;

			const pod::Transform<> foot = ::frameOf( root, chain.joints.back() );
			const float sole = chain.sole * foot.scale.x;
			const float clearance = foot.position.y - floor - sole;
			float lift = 0.0f, weight = 0.0f;
			Vec normal = { 0, 1, 0 };
			// ground under it: from above the foot to below
			const pod::RayQuery hit = limen::physics::rayCast( pod::Ray{ Vec{ foot.position.x, foot.position.y + ground.probe, foot.position.z }, Vec{ 0, -1, 0 } }, world, NULL, ground.probe * 2.0f, pod::Collider::CATEGORY_STATIC | pod::Collider::CATEGORY_DYNAMIC );
			if ( hit.hit ) {
				const float level = hit.contact.point.y;
				weight = std::clamp( 1.0f - clearance / std::max( ground.margin, 1.0e-4f ), 0.0f, 1.0f );
				if ( weight > 0.0f ) lift = std::max( foot.position.y + ( level - floor ) * weight, level + sole ) - foot.position.y; // and never into the ground
				normal = hit.contact.normal.y < 0.0f ? hit.contact.normal * -1.0f : hit.contact.normal;
			}
			chain.lift += ( lift - chain.lift ) * follow;
			chain.groundWeight += ( weight - chain.groundWeight ) * follow;
			chain.normal = { chain.normal.x + ( normal.x - chain.normal.x ) * follow, chain.normal.y + ( normal.y - chain.normal.y ) * follow, chain.normal.z + ( normal.z - chain.normal.z ) * follow };
			const float size = limen::vector::norm( chain.normal );
			if ( size > 1.0e-6f ) chain.normal = chain.normal * ( 1.0f / size ); else chain.normal = { 0, 1, 0 };
			lowest = std::min( lowest, chain.lift );
			Vec target = { foot.position.x, foot.position.y + chain.lift, foot.position.z };
			const bool locked = ground.lock && ::lockFoot( root, index, chain, target );
			if ( !locked && std::fabs( chain.lift ) < 1.0e-4f && chain.groundWeight < 1.0e-3f ) continue;

			chain.grounded = true;
			chain.groundTarget = target;
			const Quat toSlope = limen::quaternion::unitVectors( Vec{ 0, 1, 0 }, chain.normal );
			const float w = std::clamp( chain.groundWeight, 0.0f, 1.0f );
			const Quat part = limen::quaternion::normalize( Quat{ toSlope.x * w, toSlope.y * w, toSlope.z * w, 1.0f + ( toSlope.w - 1.0f ) * w } );
			chain.groundRotation = limen::quaternion::normalize( limen::quaternion::multiply( part, foot.orientation ) );
		}
		// the body goes down to the lowest foot and never up, the capsule is on the highest ground
		ground.drop += ( lowest - ground.drop ) * follow;
		if ( ground.body >= 0 && std::fabs( ground.drop ) > 1.0e-5f ) {
			::claim( root, ground.bodyDriven );
			const pod::Transform<> parent = ::parentFrameOf( root, ground.body );
			auto& pose = ::poseOf( root, ground.body );
			pose.position = pose.position + limen::quaternion::rotate( limen::quaternion::conjugate( parent.orientation ), Vec{ 0, ground.drop, 0 } ) * ( 1.0f / parent.scale.x );
			::commit( root, ground.bodyDriven );
		}
	}

	// claims a node for the stage without moving it, saving the animation's pose as its base
	void claim( limen::Object& root, size_t index ) {
		auto& d = ::rigOf( root ).driven[index];
		auto& transform = ::poseOf( root, d.node );
		if ( !d.valid ) { d.base = transform.orientation; d.basePosition = transform.position; d.valid = true; }
		::rigOf( root ).active = true;
	}
	void commit( limen::Object& root, size_t index ) {
		auto& d = ::rigOf( root ).driven[index];
		auto& transform = ::poseOf( root, d.node );
		d.written = transform.orientation;
		d.writtenPosition = transform.position;
	}

	// vrm spring bones: verlet tails in 1/60 s steps, the bone turned to point at the tail
	void stepGroups( limen::Object& root, float delta ) {
		auto& rig = ::rigOf( root );
		const float tick = 1.0f / 60.0f;
		for ( auto& group : rig.groups ) {
			// a frame shorter than a step takes none
			group.accumulated += std::min( delta, 0.1f );
			int steps = std::min( (int) ( group.accumulated / tick ), 4 );
			group.accumulated = steps == 4 ? 0.0f : group.accumulated - steps * tick;

			pod::SpringCollider touched[16];
			size_t touching = 0;
			for ( auto index : group.colliders ) if ( touching < 16 ) touched[touching++] = rig.colliders[index].world;

			// a group that was teleported or idle restarts from where it is
			const pod::Transform<> top = ::frameOf( root, group.bones[0].node );
			bool restart = delta > 0.5f;
			if ( group.hasLast ) {
				float reach = 0.0f;
				for ( auto& bone : group.bones ) reach += bone.length;
				restart = restart || limen::vector::norm( top.position - group.lastRoot ) > std::max( 1.0f, reach * top.scale.x * 2.0f );
			}
			group.lastRoot = top.position;
			group.hasLast = true;
			if ( restart ) for ( auto& bone : group.bones ) { bone.tail.initialized = false; bone.delta = { 0, 0, 0, 1 }; }

			for ( auto& bone : group.bones ) ::claim( root, bone.driven );
			for ( int s = 0; s < std::max( steps, 1 ); ++s ) {
				const bool simulate = s < steps;
				for ( auto& bone : group.bones ) {
					auto& pose = ::poseOf( root, bone.node );
					const pod::Transform<> parent = ::parentFrameOf( root, bone.node );
					const Quat base = rig.driven[bone.driven].base;
					const Quat restWorld = limen::quaternion::normalize( limen::quaternion::multiply( parent.orientation, base ) );
					const Vec origin = limen::transform::apply( parent, pose.position );
					const Vec direction = limen::quaternion::rotate( restWorld, bone.axis );
					const float size = bone.length * parent.scale.x * ( std::fabs( pose.scale.x ) > 1.0e-6f ? pose.scale.x : 1.0f );
					if ( simulate ) {
						const Vec tail = limen::physics::spring::step( bone.link, bone.tail, origin, direction, size, touched, touching, tick );
						bone.delta = limen::quaternion::unitVectors( direction, tail - origin );
					}
					pose.orientation = limen::quaternion::normalize( limen::quaternion::multiply( limen::quaternion::multiply( limen::quaternion::multiply( limen::quaternion::conjugate( parent.orientation ), bone.delta ), parent.orientation ), base ) );
				}
			}
			for ( auto& bone : group.bones ) ::commit( root, bone.driven );
		}
	}
}

void limen::animator::solveRig( limen::Object& root, float delta ) {
	auto* animator = limen::animator::of( root );
	if ( !animator ) return;
	auto& rig = animator->rig;
	rig.active = ::resolve( root );
	if ( rig.driven.empty() ) return;
	if ( animator->ragdolled ) return; // the joints are the bodies'
	const auto* instance = limen::graph::instanceOf( std::as_const( root ) );

	// put a node back where the animation had it if it is as the stage left it
	for ( auto& d : rig.driven ) {
		if ( !d.valid ) continue;
		auto& transform = ::poseOf( root, d.node );
		if ( transform.orientation == d.written ) transform.orientation = d.base; else d.base = transform.orientation;
		if ( transform.position == d.writtenPosition ) transform.position = d.basePosition; else d.basePosition = transform.position;
		d.valid = false;
		rig.active = true;
	}

	// feet on the ground; a paused simulation holds them, as with the springs and groups below
	if ( rig.ground.enabled ) ::groundFeet( root, delta );
	else for ( auto& chain : rig.chains ) chain.grounded = false;

	// the chains that have a target
	for ( auto& chain : rig.chains ) {
		const bool asked = chain.targeted && chain.weight > 0.0f;
		if ( !asked && !chain.grounded ) continue;
		bool bodies = false;
		for ( auto node : chain.joints ) bodies = bodies || ::ragdolled( instance, node );
		if ( bodies ) continue;

		pod::IKChain ik;
		ik.joints.resize( chain.joints.size() );
		for ( size_t i = 0; i < chain.joints.size(); ++i ) {
			auto& transform = ::poseOf( root, chain.joints[i] );
			ik.joints[i] = chain.limits[i];
			ik.joints[i].position = transform.position;
			ik.joints[i].rotation = transform.orientation;
		}
		// chain is solved in the space of its root's parent
		const pod::Transform<> base = ::parentFrameOf( root, chain.joints[0] );
		const Vec target = limen::transform::applyInverse( base, asked ? chain.target : chain.groundTarget );
		const Vec pole = limen::quaternion::rotate( ik.joints[0].rotation, chain.pole );
		const Quat tip = limen::quaternion::normalize( limen::quaternion::multiply( limen::quaternion::conjugate( base.orientation ), asked ? chain.rotation : chain.groundRotation ) );
		limen::physics::ik::Options options;
		options.weight = asked ? chain.weight : 1.0f;
		if ( asked && chain.rotated ) { options.tipRotation = &tip; options.tipWeight = chain.rotationWeight; }
		else if ( !asked && rig.ground.align ) { options.tipRotation = &tip; options.tipWeight = 1.0f; }
		limen::physics::ik::solve( ik, target, pole, options );
		for ( size_t i = 0; i < chain.joints.size(); ++i ) ::drive( root, chain.driven[i], ik.joints[i].rotation );
	}

	for ( auto& collider : rig.colliders ) {
		const pod::Transform<> f = ::frameOf( root, collider.node );
		collider.world.capsule = collider.local.capsule;
		collider.world.inside = collider.local.inside;
		collider.world.head = limen::transform::apply( f, collider.local.head );
		collider.world.tail = limen::transform::apply( f, collider.local.tail );
		collider.world.radius = collider.local.radius * f.scale.x;
	}

	// the spring bones, on the pose the chains left
	if ( !rig.springs.empty() ) {
		const Vec down = { 0, -1, 0 };
		const float tick = 1.0f / 90.0f;
		for ( auto& spring : rig.springs ) {
			if ( ::ragdolled( instance, spring.node ) ) continue;
			const pod::Transform<> world = ::frameOf( root, spring.node );
			auto& bone = spring.bone;
			pod::SpringFrame goal;
			goal.position = world.position;
			goal.left = limen::quaternion::rotate( world.orientation, bone.left ); goal.up = limen::quaternion::rotate( world.orientation, bone.up ); goal.forward = limen::quaternion::rotate( world.orientation, bone.forward );

			const float jump = std::max( 1.0f, bone.length * world.scale.x * 10.0f );
			if ( spring.hasLast && limen::vector::norm( goal.position - spring.lastGoal.position ) > jump ) spring.state.initialized = false;
			if ( delta > 0.5f ) spring.state.initialized = false;
			const bool resting = spring.stillFrames >= 15 && spring.hasLast && ::sameFrame( goal, spring.lastGoal, 1.0e-6f );

			pod::SpringFrame out = goal;
			if ( !spring.state.initialized ) {
				limen::physics::spring::reset( bone, spring.state, goal, world.scale.x );
				spring.stillFrames = 0;
				spring.delta = { 0, 0, 0, 1 };
				spring.offset = {};
			} else if ( resting || delta <= 0.0f ) {
			} else {
				const float frame = std::min( delta, 0.05f );
				const int steps = std::clamp( (int) std::ceil( frame / tick ), 1, 6 );
				const float h = frame / steps;
				pod::SpringCollider touched[8]; // colliders its tip stays out of
				size_t touching = 0;
				for ( auto index : spring.colliders ) if ( touching < 8 ) touched[touching++] = rig.colliders[index].world;
				for ( int k = 1; k <= steps; ++k ) {
					pod::SpringFrame g = goal;
					if ( spring.hasLast ) {
						const float a = (float) k / steps;
						g.position = spring.lastGoal.position + ( goal.position - spring.lastGoal.position ) * a;
					}
					out = limen::physics::spring::step( bone, spring.state, g, world.scale.x, down, h, touched, touching );
				}
				spring.stillFrames = limen::physics::spring::still( spring.state, 1.0e-3f ) ? spring.stillFrames + 1 : 0;
				spring.delta = ::turnBetween( goal, out );
				spring.offset = out.position - goal.position;
			}
			spring.lastGoal = goal;
			spring.hasLast = true;

			// the result as the node's rotation, in its parent's space, and position
			const pod::Transform<> parent = ::parentFrameOf( root, spring.node );
			const auto& pose = ::poseOf( root, spring.node );
			const Quat local = limen::quaternion::normalize( limen::quaternion::multiply( limen::quaternion::multiply( limen::quaternion::multiply( limen::quaternion::conjugate( parent.orientation ), spring.delta ), parent.orientation ), pose.orientation ) );
			if ( bone.flags & pod::SpringBone::BASE ) {
				const Vec position = pose.position + limen::quaternion::rotate( limen::quaternion::conjugate( parent.orientation ), spring.offset ) * ( 1.0f / parent.scale.x );
				::drive( root, spring.driven, local, &position );
			} else {
				::drive( root, spring.driven, local );
			}
		}
	}

	// the groups of spring bones of the VRM kind
	if ( !rig.groups.empty() ) ::stepGroups( root, delta );

	if ( rig.active ) for ( auto& skinned : animator->skinned ) skinned.sent = 0;
}

namespace {
	pod::Rig::Chain* chainOf( limen::Object& root, const limen::stl::string& name ) {
		if ( !limen::animator::of( root ) ) return NULL;
		if ( ::resolve( root ) ) ::rigOf( root ).active = true;
		for ( auto& chain : ::rigOf( root ).chains ) if ( chain.name == name ) return &chain;
		return NULL;
	}
}

bool limen::animator::ikTarget( limen::Object& root, const limen::stl::string& name, const pod::Vector3f& world, float weight ) {
	auto* chain = ::chainOf( root, name );
	if ( !chain ) return false;
	chain->targeted = true;
	chain->target = world;
	chain->weight = weight;
	return true;
}

bool limen::animator::ikRotation( limen::Object& root, const limen::stl::string& name, const pod::Quaternion<>& world, float weight ) {
	auto* chain = ::chainOf( root, name );
	if ( !chain ) return false;
	chain->rotated = true;
	chain->rotation = world;
	chain->rotationWeight = weight;
	return true;
}

namespace {
	pod::PhysicsBody* bodyOf( limen::Object& root, int32_t node ) {
		const auto& animator = *limen::animator::of( root );
		const auto* instance = limen::graph::instanceOf( std::as_const( root ) );
		if ( !instance ) return NULL;
		for ( int32_t joint = ::jointIn( animator, node ); joint >= 0; joint = animator.joints[joint].parent ) {
			auto* entity = instance->entityOf( animator.joints[joint].node );
			if ( entity && entity->hasComponent<pod::PhysicsBody>() ) return &entity->getComponent<pod::PhysicsBody>();
		}
		return NULL;
	}
}

bool limen::animator::ragdollPin( limen::Object& root, const limen::stl::string& name, const pod::Vector3f& world, float frequency, float damping, float maxForce ) {
	auto* chain = ::chainOf( root, name );
	if ( !chain || chain->joints.empty() ) return false;
	const int32_t node = chain->joints.back();
	auto* body = ::bodyOf( root, node );
	if ( !body ) return false;
	auto* pin = limen::physics::findPin( *body );
	if ( !pin ) {
		const auto& instance = *limen::graph::instanceOf( std::as_const( root ) ); // bodyOf found a body through it
		float mass = 0.0f;
		for ( auto* other : instance.entities ) if ( other && other->hasComponent<pod::PhysicsBody>() ) {
			auto& b = other->getComponent<pod::PhysicsBody>();
			if ( b.inverseMass > 0.0f ) mass += 1.0f / b.inverseMass;
		}
		auto* entity = instance.entityOf( node );
		const bool own = entity && entity->hasComponent<pod::PhysicsBody>() && &entity->getComponent<pod::PhysicsBody>() == body;
		Vec joint = world;
		if ( own && body->transform ) joint = limen::transform::flatten( *body->transform ).position; // the joint is the body's origin
		else joint = limen::matrix::multiply<float>( limen::animator::worldOf( root, node ), Vec{ 0, 0, 0 }, 1.0f ); // its entity's, else where it hangs under the body above
		pin = &limen::physics::pin( *body, joint, frequency, damping, mass, maxForce );
	}
	pin->pin.frequency = frequency;
	pin->pin.damping = damping;
	pin->pin.maxForce = maxForce;
	limen::physics::pinTarget( *pin, world );
	return true;
}

bool limen::animator::ragdollRelease( limen::Object& root, const limen::stl::string& name ) {
	if ( !limen::animator::of( root ) ) return false;
	::resolve( root );
	bool found = false;
	for ( auto& chain : ::rigOf( root ).chains ) if ( !chain.joints.empty() && ( name.empty() || chain.name == name ) ) {
		auto* body = ::bodyOf( root, chain.joints.back() );
		if ( body && limen::physics::findPin( *body ) ) { limen::physics::unpin( *body ); found = true; }
	}
	return found;
}

bool limen::animator::ikRelease( limen::Object& root, const limen::stl::string& name ) {
	if ( !limen::animator::of( root ) ) return false;
	if ( ::resolve( root ) ) ::rigOf( root ).active = true;
	bool found = false;
	for ( auto& chain : ::rigOf( root ).chains ) if ( name.empty() || chain.name == name ) {
		chain.targeted = chain.rotated = false;
		found = true;
	}
	return found;
}

// property tables of the rig description's list entries
const limen::property::Table& pod::rig::Limit::properties() {
	using Self = pod::rig::Limit;
	static const auto table = limen::property::table<Self>( "limit", { LIMEN_PROPERTY( min, "min", "min about each axis, degrees" ), LIMEN_PROPERTY( max, "max", "max about each axis, degrees" ), LIMEN_PROPERTY( rest, "rest", "rest (quaternion); none = its node's" ) } );
	return table;
}
const limen::property::Table& pod::rig::Chain::properties() {
	using Self = pod::rig::Chain;
	static const auto table = limen::property::table<Self>( "chain", { LIMEN_PROPERTY( name, "name", "name" ), LIMEN_PROPERTY( joints, "joints", "joints, each the child of the one before" ), LIMEN_PROPERTY( pole, "pole", "pole direction" ), LIMEN_PROPERTY( sole, "sole", "sole height, metres" ), LIMEN_PROPERTY( limits, "limits", "limits by joint" ) } );
	return table;
}
const limen::property::Table& pod::rig::Spring::properties() {
	using Self = pod::rig::Spring;
	static const auto table = limen::property::table<Self>( "spring", {
		LIMEN_PROPERTY( bone, "bone", "bone" ), LIMEN_PROPERTY( flags, "flags", "flags (pod::SpringBone)" ),
		LIMEN_PROPERTY( left, "axes.left", "left axis" ), LIMEN_PROPERTY( up, "axes.up", "up axis" ), LIMEN_PROPERTY( forward, "axes.forward", "forward axis" ),
		LIMEN_PROPERTY( length, "length", "length" ), LIMEN_PROPERTY( gravity, "gravity", "gravity" ), LIMEN_PROPERTY( angle, "angle", "angle limit, radians" ),
		LIMEN_PROPERTY( yaw, "yaw", "yaw stiffness, damping" ), LIMEN_PROPERTY( pitch, "pitch", "pitch stiffness, damping" ), LIMEN_PROPERTY( along, "along", "along stiffness, damping" ),
		LIMEN_PROPERTY( yawLimit, "yawLimit", "yaw min, max, radians" ), LIMEN_PROPERTY( pitchLimit, "pitchLimit", "pitch min, max, radians" ),
		LIMEN_PROPERTY( base.gravity, "base.gravity", "base gravity" ), LIMEN_PROPERTY( base.stiffness, "base.stiffness", "base stiffness" ), LIMEN_PROPERTY( base.damping, "base.damping", "base damping" ),
		LIMEN_PROPERTY( base.min, "base.min", "base min" ), LIMEN_PROPERTY( base.max, "base.max", "base max" ), LIMEN_PROPERTY( base.friction, "base.friction", "base friction" ),
		LIMEN_PROPERTY( colliders, "colliders", "colliders by name" ),
	} );
	return table;
}
const limen::property::Table& pod::rig::Bone::properties() {
	using Self = pod::rig::Bone;
	static const auto table = limen::property::table<Self>( "bone", { LIMEN_PROPERTY( node, "node", "node" ), LIMEN_PROPERTY( stiffness, "stiffness", "stiffness; none = its chain's" ), LIMEN_PROPERTY( drag, "drag", "drag" ), LIMEN_PROPERTY( gravity, "gravity", "gravity" ), LIMEN_PROPERTY( gravityDir, "gravityDir", "gravity direction" ), LIMEN_PROPERTY( radius, "radius", "tail radius" ) } );
	return table;
}
const limen::property::Table& pod::rig::Group::properties() {
	using Self = pod::rig::Group;
	static const auto table = limen::property::table<Self>( "group", { LIMEN_PROPERTY( name, "name", "name" ), LIMEN_PROPERTY( colliders, "colliders", "colliders by name" ), LIMEN_PROPERTY( stiffness, "stiffness", "stiffness" ), LIMEN_PROPERTY( drag, "drag", "drag" ), LIMEN_PROPERTY( gravity, "gravity", "gravity" ), LIMEN_PROPERTY( gravityDir, "gravityDir", "gravity direction" ), LIMEN_PROPERTY( radius, "radius", "tail radius" ), LIMEN_PROPERTY( bones, "bones", "bones" ) } );
	return table;
}
const limen::property::Table& pod::rig::Collider::properties() {
	using Self = pod::rig::Collider;
	static const auto table = limen::property::table<Self>( "collider", { LIMEN_PROPERTY( name, "name", "name" ), LIMEN_PROPERTY( node, "node", "node" ), LIMEN_PROPERTY( shape, "shape", "sphere or capsule" ), LIMEN_PROPERTY( inside, "inside", "kept inside" ), LIMEN_PROPERTY( offset, "offset", "offset" ), LIMEN_PROPERTY( tail, "tail", "capsule tail" ), LIMEN_PROPERTY( radius, "radius", "radius" ) } );
	return table;
}
const limen::property::Table& pod::rig::Rule::properties() {
	using Self = pod::rig::Rule;
	static const auto table = limen::property::table<Self>( "rule", { LIMEN_PROPERTY( chain, "chain", "chain" ), LIMEN_PROPERTY( type, "type", "type" ), LIMEN_PROPERTY( start, "start", "start" ), LIMEN_PROPERTY( peak, "peak", "peak" ), LIMEN_PROPERTY( tail, "tail", "tail" ), LIMEN_PROPERTY( end, "end", "end" ) } );
	return table;
}
const limen::property::Table& pod::rig::Hull::properties() {
	using Self = pod::rig::Hull;
	static const auto table = limen::property::table<Self>( "hull", { LIMEN_PROPERTY( center, "center", "centre" ), LIMEN_PROPERTY( points, "points", "points, x y z each" ), LIMEN_PROPERTY( indices, "indices", "triangles" ) } );
	return table;
}
const limen::property::Table& pod::rig::Body::properties() {
	using Self = pod::rig::Body;
	static const auto table = limen::property::table<Self>( "body", { LIMEN_PROPERTY( name, "name", "joint" ), LIMEN_PROPERTY( mass, "mass", "mass, kg" ), LIMEN_PROPERTY( damping, "damping", "damping; < 0 = default" ), LIMEN_PROPERTY( rotdamping, "rotdamping", "rotation damping; < 0 = default" ), LIMEN_PROPERTY( surfaceprop, "surfaceprop", "surface" ), LIMEN_PROPERTY( hull, "hull", "hull" ) } );
	return table;
}
const limen::property::Table& pod::rig::Constraint::properties() {
	using Self = pod::rig::Constraint;
	static const auto table = limen::property::table<Self>( "constraint", { LIMEN_PROPERTY( child, "child", "child joint" ), LIMEN_PROPERTY( limits, "limits", "min, max about x, y, z, degrees" ) } );
	return table;
}
