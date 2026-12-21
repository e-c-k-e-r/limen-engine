#include <uf/engine/graph/graph.h>
#include <uf/engine/animation/animator.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/math/physics/narrowphase/ray.h>

#include <utility>

// the stage after the animation (its Animator's rig), as its description says it (`graph.ik`, `graph.springs`, ...: uf::Animator::Rigging) by node name:
namespace {
	using Vec = pod::Vector3f;
	using Quat = pod::Quaternion<>;


	// a node's pose (its joint's: what the rig reads and moves is one)
	pod::Transform<>& poseOf( uf::Object& root, int32_t index ) { return uf::animator::pose( uf::animator::of( root ), index ); }
	// its rig (its Animator's: what calls this has one)
	pod::Rig& rigOf( uf::Object& root ) { return uf::animator::of( root )->rig; }

	// a node's joint, the joint above it, and that one's node (-1: none)
	int32_t jointIn( const uf::Animator& animator, int32_t node ) { return 0 <= node && node < (int32_t) animator.jointOf.size() ? animator.jointOf[node] : -1; }
	int32_t jointAbove( const uf::Animator& animator, int32_t node ) { const int32_t joint = ::jointIn( animator, node ); return joint >= 0 ? animator.joints[joint].parent : -1; }
	int32_t nodeAbove( const uf::Animator& animator, int32_t node ) { const int32_t above = ::jointAbove( animator, node ); return above >= 0 ? animator.joints[above].node : -1; }

	// where a joint is in the world: its instance's root's transform, then each joint above it and its own over it (a scale is taken as even: its x)
	pod::Transform<> armature( uf::Object& root ) {
		if ( !root.hasComponent<pod::Transform<>>() ) return {};
		return uf::transform::flatten( root.getComponent<pod::Transform<>>() );
	}
	pod::Transform<> frameAt( uf::Object& root, const uf::Animator& animator, int32_t joint ) {
		int32_t path[96];
		size_t depth = 0;
		for ( int32_t i = joint; i >= 0 && depth < 96; i = animator.joints[i].parent ) path[depth++] = i;
		pod::Transform<> f = armature( root );
		while ( depth > 0 ) {
			pod::Transform<> local = animator.joints[path[--depth]].pose;
			local.reference = &f;
			f = uf::transform::flatten( local, 1 );
		}
		return f;
	}
	// a node's, and its parent's
	pod::Transform<> frameOf( uf::Object& root, int32_t node ) { const auto& animator = *uf::animator::of( root ); return ::frameAt( root, animator, ::jointIn( animator, node ) ); }
	pod::Transform<> parentFrameOf( uf::Object& root, int32_t node ) { const auto& animator = *uf::animator::of( root ); return ::frameAt( root, animator, ::jointAbove( animator, node ) ); }

	// a node by its name (none: -1)
	int32_t nodeRef( const uf::stl::string& name, const uf::stl::unordered_map<uf::stl::string, int32_t>& names ) {
		auto it = names.find( name );
		return it == names.end() ? -1 : it->second;
	}

	// chains and spring bones from the settings as nodes, existing targets kept (made again when they changed: rig.stale)
	bool resolve( uf::Object& root ) {
		auto& rig = ::rigOf( root );
		if ( !rig.stale ) return false;
		rig.stale = false;
		auto& animator = *uf::animator::of( root );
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
		const pod::World* world = rig.ground.world;
		float drop = rig.ground.drop;
		rig.ground = pod::Rig::Ground{};
		rig.ground.world = world;
		rig.ground.drop = drop;
		if ( !hasChains && !hasSprings && !hasGroups ) return restored;

		uf::stl::unordered_map<uf::stl::string, int32_t> nodes;
		for ( int32_t i = (int32_t) uf::graph::modelOf( root ).nodes.size() - 1; i >= 0; --i ) nodes[uf::graph::nameOf( uf::graph::modelOf( root ), i )] = i; // the first of a name
		uf::stl::unordered_map<int32_t, size_t> driven;
		auto drive = [&]( int32_t node ) {
			auto it = driven.find( node );
			if ( it != driven.end() ) return it->second;
			uf::animator::add( uf::graph::modelOf( root ), animator, node ); // (what it moves is a joint: posed, kept)
			auto& d = rig.driven.emplace_back();
			d.node = node;
			return driven[node] = rig.driven.size() - 1;
		};

		// what the spring bones are kept out of, and a list of them by name
		for ( const auto& said : settings.colliders ) {
			pod::Rig::Collider collider;
			collider.name = said.name;
			collider.node = ::nodeRef( said.node, nodes );
			if ( collider.node < 0 ) { UF_MSG_WARNING( "Collider '{}' is on a node that the graph does not have: not used", collider.name ); continue; }
			uf::animator::add( uf::graph::modelOf( root ), animator, collider.node ); // its place is read each frame
			collider.local.capsule = said.shape == "capsule";
			collider.local.inside = said.inside;
			collider.local.head = said.offset;
			collider.local.tail = collider.local.capsule ? said.tail : collider.local.head;
			collider.local.radius = said.radius;
			collider.world = collider.local;
			rig.colliders.emplace_back( std::move( collider ) );
		}
		auto collidersOf = [&]( const uf::stl::vector<uf::stl::string>& names ) {
			uf::stl::vector<size_t> found;
			for ( const auto& name : names ) for ( size_t i = 0; i < rig.colliders.size(); ++i ) if ( rig.colliders[i].name == name ) found.emplace_back( i );
			return found;
		};

		for ( const auto& said : settings.ik ) {
			pod::Rig::Chain chain;
			chain.name = said.name;
			bool ok = said.joints.size() >= 2;
			if ( ok ) for ( const auto& name : said.joints ) {
				auto it = nodes.find( name );
				if ( it == nodes.end() ) { ok = false; break; }
				uf::animator::add( uf::graph::modelOf( root ), animator, it->second );
				if ( !chain.joints.empty() && ::nodeAbove( animator, it->second ) != chain.joints.back() ) { ok = false; break; } // each is the child of the one before
				chain.joints.emplace_back( it->second );
			}
			if ( !ok ) {
				UF_MSG_WARNING( "IK chain '{}' does not name joints that are each the child of the one before: not used", chain.name );
				continue;
			}
			chain.pole = said.pole;
			chain.sole = said.sole;
			chain.limits.resize( chain.joints.size() );
			for ( size_t i = 0; i < chain.joints.size(); ++i ) {
				auto& limit = chain.limits[i];
				limit.rest = ::poseOf( root, chain.joints[i] ).orientation;
				if ( const auto found = said.limits.find( uf::graph::nameOf( uf::graph::modelOf( root ), chain.joints[i] ) ); found != said.limits.end() ) {
					const auto& is = found->second;
					limit.limited = true;
					limit.minimum = is.min; limit.maximum = is.max;
					if ( !std::isnan( is.rest.x ) ) limit.rest = uf::quaternion::normalize( Quat{ is.rest.x, is.rest.y, is.rest.z, is.rest.w } );
				}
				chain.driven.emplace_back( drive( chain.joints[i] ) );
			}
			for ( auto& before : old ) if ( before.name == chain.name ) {
				chain.targeted = before.targeted; chain.target = before.target; chain.weight = before.weight;
				chain.rotated = before.rotated; chain.rotation = before.rotation; chain.rotationWeight = before.rotationWeight;
			}
			rig.chains.emplace_back( std::move( chain ) );
		}

		for ( const auto& said : settings.springs ) {
			auto it = nodes.find( said.bone );
			if ( it == nodes.end() ) {
				UF_MSG_WARNING( "Spring bone '{}' is not a node of the graph: not used", said.bone );
				continue;
			}
			pod::Rig::Spring spring;
			spring.node = it->second;
			auto& bone = spring.bone;
			bone.flags = said.flags;
			bone.left = said.left; bone.up = said.up; bone.forward = said.forward;
			bone.length = said.length;
			bone.gravity = said.gravity;
			bone.yawStiffness = said.yaw.x; bone.yawDamping = said.yaw.y;
			bone.pitchStiffness = said.pitch.x; bone.pitchDamping = said.pitch.y;
			bone.alongStiffness = said.along.x; bone.alongDamping = said.along.y;
			bone.angleLimit = said.angle;
			bone.minYaw = said.yawLimit.x; bone.maxYaw = said.yawLimit.y;
			bone.minPitch = said.pitchLimit.x; bone.maxPitch = said.pitchLimit.y;
			bone.baseGravity = said.base.gravity;
			bone.baseStiffness = said.base.stiffness;
			bone.baseDamping = said.base.damping;
			bone.baseMinimum = said.base.min; bone.baseMaximum = said.base.max; bone.baseFriction = said.base.friction;
			spring.driven = drive( spring.node );
			spring.colliders = collidersOf( said.colliders );
			rig.springs.emplace_back( std::move( spring ) );
		}

		for ( const auto& said : settings.springChains ) {
			pod::Rig::Group group;
			group.name = said.name;
			group.colliders = collidersOf( said.colliders );
			pod::SpringLink common;
			common.stiffness = said.stiffness;
			common.drag = said.drag;
			common.gravity = said.gravity;
			common.gravityDirection = said.gravityDir;
			common.radius = said.radius;
			for ( const auto& is : said.bones ) {
				const int32_t node = ::nodeRef( is.node, nodes );
				if ( node < 0 ) continue;
				pod::Rig::Group::Bone bone;
				bone.node = node;
				bone.link = common;
				// (what it says over its chain's)
				if ( !std::isnan( is.stiffness ) ) bone.link.stiffness = is.stiffness;
				if ( !std::isnan( is.drag ) ) bone.link.drag = is.drag;
				if ( !std::isnan( is.gravity ) ) bone.link.gravity = is.gravity;
				if ( !std::isnan( is.gravityDir.x ) ) bone.link.gravityDirection = is.gravityDir;
				if ( !std::isnan( is.radius ) ) bone.link.radius = is.radius;
				bone.driven = drive( node );
				group.bones.emplace_back( std::move( bone ) );
			}
			// tail, once its bones are joints: where the first child joint is, in the bone's axes; with none, a bit away from the parent
			for ( auto& bone : group.bones ) {
				const int32_t joint = ::jointIn( animator, bone.node );
				const auto& transform = animator.joints[joint].pose;
				Vec toward = {};
				float distance = 0.0f;
				for ( size_t child = joint + 1; child < animator.joints.size(); ++child ) if ( animator.joints[child].parent == joint ) {
					toward = animator.joints[child].pose.position;
					distance = uf::vector::norm( toward );
					break;
				}
				// (a child that is no joint, VRM 1.0's end: where it rests)
				if ( const auto& children = uf::graph::modelOf( root ).nodes[bone.node].children; distance < 1.0e-6f && !children.empty() ) {
					toward = uf::graph::localOf( uf::graph::modelOf( root ), children[0] ).position;
					distance = uf::vector::norm( toward );
				}
				if ( distance < 1.0e-6f ) {
					distance = 0.07f;
					toward = uf::vector::norm( transform.position ) > 1.0e-6f ? uf::quaternion::rotate( uf::quaternion::conjugate( transform.orientation ), transform.position ) : Vec{ 0, 1, 0 };
				}
				bone.axis = toward * ( 1.0f / std::max( uf::vector::norm( toward ), 1.0e-9f ) );
				bone.length = distance;
			}
			if ( !group.bones.empty() ) rig.groups.emplace_back( std::move( group ) );
		}
		// where each animation has a chain on the ground
		for ( const auto& [ animation, list ] : settings.rules ) for ( const auto& said : list ) {
			pod::Rig::Rule rule;
			bool found = false;
			for ( size_t i = 0; i < rig.chains.size(); ++i ) if ( rig.chains[i].name == said.chain ) { rule.chain = i; found = true; }
			if ( !found ) continue;
			rule.type = said.type;
			rule.start = said.start; rule.peak = said.peak;
			rule.tail = said.tail; rule.end = said.end;
			rig.rules[animation].emplace_back( rule );
		}

		// feet on the ground
		{
			const auto& said = settings.ground;
			auto& ground = rig.ground;
			for ( const auto& name : said.feet ) for ( size_t i = 0; i < rig.chains.size(); ++i ) if ( rig.chains[i].name == name ) ground.feet.emplace_back( i );
			ground.probe = said.probe;
			ground.margin = said.margin;
			ground.rate = said.rate;
			ground.floor = said.floor;
			ground.align = said.align;
			ground.lock = said.lock;
			ground.body = said.body.empty() ? -1 : ::nodeRef( said.body, nodes );
			if ( ground.body < 0 && !ground.feet.empty() ) {
				ground.body = ::nodeAbove( animator, rig.chains[ground.feet[0]].joints[0] );
				for ( auto i : ground.feet ) if ( ::nodeAbove( animator, rig.chains[i].joints[0] ) != ground.body ) ground.body = -1;
			}
			if ( ground.body >= 0 ) ground.bodyDriven = drive( ground.body );
			ground.enabled = !ground.feet.empty();
		}
		UF_MSG_DEBUG_IN( Asset, "Rig: {} chains and {} spring bones ({} nodes of them)", rig.chains.size(), rig.springs.size(), rig.driven.size() );
		return restored;
	}

	bool ragdolled( const uf::graph::Instance* instance, int32_t node ) {
		const auto* entity = instance ? instance->entityOf( node ) : NULL;
		return entity && entity->hasComponent<pod::PhysicsBody>();
	}

	// takes a node: what the animation had it at is kept, and it is given what the stage made of it
	void drive( uf::Object& root, size_t index, const Quat& rotation, const Vec* position = NULL ) {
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
		return uf::quaternion::normalize( q );
	}

	bool sameFrame( const pod::SpringFrame& a, const pod::SpringFrame& b, float tolerance ) {
		return uf::vector::norm( a.position - b.position ) <= tolerance && uf::vector::norm( a.forward - b.forward ) <= 1.0e-5f && uf::vector::norm( a.up - b.up ) <= 1.0e-5f && uf::vector::norm( a.left - b.left ) <= 1.0e-5f;
	}
}

namespace {
	void claim( uf::Object& root, size_t index );
	void commit( uf::Object& root, size_t index );

	// foot lock: the animation says when the foot is down, then it's held where it was put
	bool lockFoot( uf::Object& root, size_t index, pod::Rig::Chain& chain, Vec& target ) {
		auto& storage = uf::graph::ofHolder<uf::graph::Resources>( root );
		const auto* animator = uf::animator::of( root );
		const bool playing = animator && !animator->sequence.empty();
		chain.latched = chain.latched && playing;
		if ( !playing ) return false;
		auto animation = storage.animations.map.find( animator->sequence.front() );
		if ( animation == storage.animations.map.end() || animation->second.end <= 0.0f ) { chain.latched = false; return false; }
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
			if ( uf::vector::norm( chain.latch - target ) > 0.75f ) { chain.latched = false; return false; }
			target = target + ( chain.latch - target ) * weight;
			return true;
		}
		chain.latched = false;
		return false;
	}

	// feet on the ground: where the ground is under each foot, lower the body to the lowest
	void groundFeet( uf::Object& root, float delta ) {
		auto& rig = ::rigOf( root );
		auto& ground = rig.ground;
		const pod::Transform<> armature = ::armature( root );
		const float floor = armature.position.y - ground.floor * armature.scale.x; // the level the animation was made on
		const float follow = 1.0f - std::exp( -ground.rate * delta );
		const pod::World& world = ground.world ? *ground.world : uf::physics::getWorld();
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
			const pod::RayQuery hit = uf::physics::rayCast( pod::Ray{ Vec{ foot.position.x, foot.position.y + ground.probe, foot.position.z }, Vec{ 0, -1, 0 } }, world, NULL, ground.probe * 2.0f, pod::Collider::CATEGORY_STATIC | pod::Collider::CATEGORY_DYNAMIC );
			if ( hit.hit ) {
				const float level = hit.contact.point.y;
				weight = std::clamp( 1.0f - clearance / std::max( ground.margin, 1.0e-4f ), 0.0f, 1.0f );
				if ( weight > 0.0f ) lift = std::max( foot.position.y + ( level - floor ) * weight, level + sole ) - foot.position.y; // and never into the ground
				normal = hit.contact.normal.y < 0.0f ? hit.contact.normal * -1.0f : hit.contact.normal;
			}
			chain.lift += ( lift - chain.lift ) * follow;
			chain.groundWeight += ( weight - chain.groundWeight ) * follow;
			chain.normal = { chain.normal.x + ( normal.x - chain.normal.x ) * follow, chain.normal.y + ( normal.y - chain.normal.y ) * follow, chain.normal.z + ( normal.z - chain.normal.z ) * follow };
			const float size = uf::vector::norm( chain.normal );
			if ( size > 1.0e-6f ) chain.normal = chain.normal * ( 1.0f / size ); else chain.normal = { 0, 1, 0 };
			lowest = std::min( lowest, chain.lift );
			Vec target = { foot.position.x, foot.position.y + chain.lift, foot.position.z };
			const bool locked = ground.lock && ::lockFoot( root, index, chain, target );
			if ( !locked && std::fabs( chain.lift ) < 1.0e-4f && chain.groundWeight < 1.0e-3f ) continue;

			chain.grounded = true;
			chain.groundTarget = target;
			const Quat toSlope = uf::quaternion::unitVectors( Vec{ 0, 1, 0 }, chain.normal );
			const float w = std::clamp( chain.groundWeight, 0.0f, 1.0f );
			const Quat part = uf::quaternion::normalize( Quat{ toSlope.x * w, toSlope.y * w, toSlope.z * w, 1.0f + ( toSlope.w - 1.0f ) * w } );
			chain.groundRotation = uf::quaternion::normalize( uf::quaternion::multiply( part, foot.orientation ) );
		}
		// the body goes down to the lowest foot and never up, the capsule is on the highest ground
		ground.drop += ( lowest - ground.drop ) * follow;
		if ( ground.body >= 0 && std::fabs( ground.drop ) > 1.0e-5f ) {
			::claim( root, ground.bodyDriven );
			const pod::Transform<> parent = ::parentFrameOf( root, ground.body );
			auto& pose = ::poseOf( root, ground.body );
			pose.position = pose.position + uf::quaternion::rotate( uf::quaternion::conjugate( parent.orientation ), Vec{ 0, ground.drop, 0 } ) * ( 1.0f / parent.scale.x );
			::commit( root, ground.bodyDriven );
		}
	}

	// takes a node for the stage without changing it: what the animation has it at is kept
	void claim( uf::Object& root, size_t index ) {
		auto& d = ::rigOf( root ).driven[index];
		auto& transform = ::poseOf( root, d.node );
		if ( !d.valid ) { d.base = transform.orientation; d.basePosition = transform.position; d.valid = true; }
		::rigOf( root ).active = true;
	}
	void commit( uf::Object& root, size_t index ) {
		auto& d = ::rigOf( root ).driven[index];
		auto& transform = ::poseOf( root, d.node );
		d.written = transform.orientation;
		d.writtenPosition = transform.position;
	}

	// vrm spring bones: verlet tails in 1/60 s steps, the bone turned to point at the tail
	void stepGroups( uf::Object& root, float delta ) {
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

			// a group that was carried somewhere (or has been out of the picture) starts again from where it is
			const pod::Transform<> top = ::frameOf( root, group.bones[0].node );
			bool restart = delta > 0.5f;
			if ( group.hasLast ) {
				float reach = 0.0f;
				for ( auto& bone : group.bones ) reach += bone.length;
				restart = restart || uf::vector::norm( top.position - group.lastRoot ) > std::max( 1.0f, reach * top.scale.x * 2.0f );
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
					const Quat restWorld = uf::quaternion::normalize( uf::quaternion::multiply( parent.orientation, base ) );
					const Vec origin = uf::transform::apply( parent, pose.position );
					const Vec direction = uf::quaternion::rotate( restWorld, bone.axis );
					const float size = bone.length * parent.scale.x * ( std::fabs( pose.scale.x ) > 1.0e-6f ? pose.scale.x : 1.0f );
					if ( simulate ) {
						const Vec tail = uf::physics::spring::step( bone.link, bone.tail, origin, direction, size, touched, touching, tick );
						bone.delta = uf::quaternion::unitVectors( direction, tail - origin );
					}
					pose.orientation = uf::quaternion::normalize( uf::quaternion::multiply( uf::quaternion::multiply( uf::quaternion::multiply( uf::quaternion::conjugate( parent.orientation ), bone.delta ), parent.orientation ), base ) );
				}
			}
			for ( auto& bone : group.bones ) ::commit( root, bone.driven );
		}
	}
}

void uf::graph::solveRig( uf::Object& root, float delta ) {
	auto* animator = uf::animator::of( root );
	if ( !animator ) return;
	auto& rig = animator->rig;
	rig.active = ::resolve( root );
	if ( rig.driven.empty() ) return;
	if ( animator->ragdolled ) return; // the joints are the bodies'
	const auto* instance = uf::graph::instanceOf( std::as_const( root ) );

	// put a node back where the animation had it if it is as the stage left it
	for ( auto& d : rig.driven ) {
		if ( !d.valid ) continue;
		auto& transform = ::poseOf( root, d.node );
		if ( transform.orientation == d.written ) transform.orientation = d.base; else d.base = transform.orientation;
		if ( transform.position == d.writtenPosition ) transform.position = d.basePosition; else d.basePosition = transform.position;
		d.valid = false;
		rig.active = true;
	}

	// feet on the ground (the chains they are of, and the body); a paused simulation (no time) holds what they were, as the springs and groups below do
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
		const Vec target = uf::transform::applyInverse( base, asked ? chain.target : chain.groundTarget );
		const Vec pole = uf::quaternion::rotate( ik.joints[0].rotation, chain.pole );
		const Quat tip = uf::quaternion::normalize( uf::quaternion::multiply( uf::quaternion::conjugate( base.orientation ), asked ? chain.rotation : chain.groundRotation ) );
		uf::physics::ik::Options options;
		options.weight = asked ? chain.weight : 1.0f;
		if ( asked && chain.rotated ) { options.tipRotation = &tip; options.tipWeight = chain.rotationWeight; }
		else if ( !asked && rig.ground.align ) { options.tipRotation = &tip; options.tipWeight = 1.0f; }
		uf::physics::ik::solve( ik, target, pole, options );
		for ( size_t i = 0; i < chain.joints.size(); ++i ) ::drive( root, chain.driven[i], ik.joints[i].rotation );
	}

	for ( auto& collider : rig.colliders ) {
		const pod::Transform<> f = ::frameOf( root, collider.node );
		collider.world.capsule = collider.local.capsule;
		collider.world.inside = collider.local.inside;
		collider.world.head = uf::transform::apply( f, collider.local.head );
		collider.world.tail = uf::transform::apply( f, collider.local.tail );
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
			goal.left = uf::quaternion::rotate( world.orientation, bone.left ); goal.up = uf::quaternion::rotate( world.orientation, bone.up ); goal.forward = uf::quaternion::rotate( world.orientation, bone.forward );

			const float jump = std::max( 1.0f, bone.length * world.scale.x * 10.0f );
			if ( spring.hasLast && uf::vector::norm( goal.position - spring.lastGoal.position ) > jump ) spring.state.initialized = false;
			if ( delta > 0.5f ) spring.state.initialized = false;
			const bool resting = spring.stillFrames >= 15 && spring.hasLast && ::sameFrame( goal, spring.lastGoal, 1.0e-6f );

			pod::SpringFrame out = goal;
			if ( !spring.state.initialized ) {
				uf::physics::spring::reset( bone, spring.state, goal, world.scale.x );
				spring.stillFrames = 0;
				spring.delta = { 0, 0, 0, 1 };
				spring.offset = {};
			} else if ( resting || delta <= 0.0f ) {
			} else {
				const float frame = std::min( delta, 0.05f );
				const int steps = std::clamp( (int) std::ceil( frame / tick ), 1, 6 );
				const float h = frame / steps;
				pod::SpringCollider touched[8]; // what its tip is kept out of
				size_t touching = 0;
				for ( auto index : spring.colliders ) if ( touching < 8 ) touched[touching++] = rig.colliders[index].world;
				for ( int k = 1; k <= steps; ++k ) {
					pod::SpringFrame g = goal;
					if ( spring.hasLast ) {
						const float a = (float) k / steps;
						g.position = spring.lastGoal.position + ( goal.position - spring.lastGoal.position ) * a;
					}
					out = uf::physics::spring::step( bone, spring.state, g, world.scale.x, down, h, touched, touching );
				}
				spring.stillFrames = uf::physics::spring::still( spring.state, 1.0e-3f ) ? spring.stillFrames + 1 : 0;
				spring.delta = ::turnBetween( goal, out );
				spring.offset = out.position - goal.position;
			}
			spring.lastGoal = goal;
			spring.hasLast = true;

			// what it did, as the node's rotation (turned in the space of its parent) and its place
			const pod::Transform<> parent = ::parentFrameOf( root, spring.node );
			const auto& pose = ::poseOf( root, spring.node );
			const Quat local = uf::quaternion::normalize( uf::quaternion::multiply( uf::quaternion::multiply( uf::quaternion::multiply( uf::quaternion::conjugate( parent.orientation ), spring.delta ), parent.orientation ), pose.orientation ) );
			if ( bone.flags & pod::SpringBone::BASE ) {
				const Vec position = pose.position + uf::quaternion::rotate( uf::quaternion::conjugate( parent.orientation ), spring.offset ) * ( 1.0f / parent.scale.x );
				::drive( root, spring.driven, local, &position );
			} else {
				::drive( root, spring.driven, local );
			}
		}
	}

	// the groups of spring bones of the VRM kind
	if ( !rig.groups.empty() ) ::stepGroups( root, delta );

	if ( rig.active ) {
		auto& storage = uf::graph::ofHolder<uf::graph::Resources>( root );
		for ( const auto& name : uf::graph::modelOf( root ).skins ) storage.skins[name].settled = false;
	}
}

namespace {
	pod::Rig::Chain* chainOf( uf::Object& root, const uf::stl::string& name ) {
		if ( !uf::animator::of( root ) ) return NULL;
		if ( ::resolve( root ) ) ::rigOf( root ).active = true;
		for ( auto& chain : ::rigOf( root ).chains ) if ( chain.name == name ) return &chain;
		return NULL;
	}
}

bool uf::graph::ikTarget( uf::Object& root, const uf::stl::string& name, const pod::Vector3f& world, float weight ) {
	auto* chain = ::chainOf( root, name );
	if ( !chain ) return false;
	chain->targeted = true;
	chain->target = world;
	chain->weight = weight;
	return true;
}

bool uf::graph::ikRotation( uf::Object& root, const uf::stl::string& name, const pod::Quaternion<>& world, float weight ) {
	auto* chain = ::chainOf( root, name );
	if ( !chain ) return false;
	chain->rotated = true;
	chain->rotation = world;
	chain->rotationWeight = weight;
	return true;
}

namespace {
	pod::PhysicsBody* bodyOf( uf::Object& root, int32_t node ) {
		const auto& animator = *uf::animator::of( root );
		const auto* instance = uf::graph::instanceOf( std::as_const( root ) );
		if ( !instance ) return NULL;
		for ( int32_t joint = ::jointIn( animator, node ); joint >= 0; joint = animator.joints[joint].parent ) {
			auto* entity = instance->entityOf( animator.joints[joint].node );
			if ( entity && entity->hasComponent<pod::PhysicsBody>() ) return &entity->getComponent<pod::PhysicsBody>();
		}
		return NULL;
	}
}

bool uf::graph::ragdollPin( uf::Object& root, const uf::stl::string& name, const pod::Vector3f& world, float frequency, float damping, float maxForce ) {
	auto* chain = ::chainOf( root, name );
	if ( !chain || chain->joints.empty() ) return false;
	const int32_t node = chain->joints.back();
	auto* body = ::bodyOf( root, node );
	if ( !body ) return false;
	auto* pin = uf::physics::findPin( *body );
	if ( !pin ) {
		const auto& instance = *uf::graph::instanceOf( std::as_const( root ) ); // (a body was found by it)
		float mass = 0.0f;
		for ( auto* other : instance.entities ) if ( other && other->hasComponent<pod::PhysicsBody>() ) {
			auto& b = other->getComponent<pod::PhysicsBody>();
			if ( b.inverseMass > 0.0f ) mass += 1.0f / b.inverseMass;
		}
		auto* entity = instance.entityOf( node );
		const bool own = entity && entity->hasComponent<pod::PhysicsBody>() && &entity->getComponent<pod::PhysicsBody>() == body;
		Vec joint = world;
		if ( own && body->transform ) joint = uf::transform::flatten( *body->transform ).position; // the joint is the body's origin
		else if ( entity && entity->hasComponent<pod::Transform<>>() ) joint = uf::transform::flatten( entity->getComponent<pod::Transform<>>() ).position;
		pin = &uf::physics::pin( *body, joint, frequency, damping, mass, maxForce );
	}
	pin->pin.frequency = frequency;
	pin->pin.damping = damping;
	pin->pin.maxForce = maxForce;
	uf::physics::pinTarget( *pin, world );
	return true;
}

bool uf::graph::ragdollRelease( uf::Object& root, const uf::stl::string& name ) {
	if ( !uf::animator::of( root ) ) return false;
	::resolve( root );
	bool found = false;
	for ( auto& chain : ::rigOf( root ).chains ) if ( !chain.joints.empty() && ( name.empty() || chain.name == name ) ) {
		auto* body = ::bodyOf( root, chain.joints.back() );
		if ( body && uf::physics::findPin( *body ) ) { uf::physics::unpin( *body ); found = true; }
	}
	return found;
}

bool uf::graph::ikRelease( uf::Object& root, const uf::stl::string& name ) {
	if ( !uf::animator::of( root ) ) return false;
	if ( ::resolve( root ) ) ::rigOf( root ).active = true;
	bool found = false;
	for ( auto& chain : ::rigOf( root ).chains ) if ( name.empty() || chain.name == name ) {
		chain.targeted = chain.rotated = false;
		found = true;
	}
	return found;
}

// what its lists' parts are said by
const uf::property::Table& pod::rig::Limit::properties() {
	using Self = pod::rig::Limit;
	static const auto table = uf::property::table<Self>( "limit", { UF_PROPERTY( min, "min", "min about each axis, degrees" ), UF_PROPERTY( max, "max", "max about each axis, degrees" ), UF_PROPERTY( rest, "rest", "rest (quaternion); none = its node's" ) } );
	return table;
}
const uf::property::Table& pod::rig::Chain::properties() {
	using Self = pod::rig::Chain;
	static const auto table = uf::property::table<Self>( "chain", { UF_PROPERTY( name, "name", "name" ), UF_PROPERTY( joints, "joints", "joints, each the child of the one before" ), UF_PROPERTY( pole, "pole", "pole direction" ), UF_PROPERTY( sole, "sole", "sole height, metres" ), UF_PROPERTY( limits, "limits", "limits by joint" ) } );
	return table;
}
const uf::property::Table& pod::rig::Spring::properties() {
	using Self = pod::rig::Spring;
	static const auto table = uf::property::table<Self>( "spring", {
		UF_PROPERTY( bone, "bone", "bone" ), UF_PROPERTY( flags, "flags", "flags (pod::SpringBone)" ),
		UF_PROPERTY( left, "axes.left", "left axis" ), UF_PROPERTY( up, "axes.up", "up axis" ), UF_PROPERTY( forward, "axes.forward", "forward axis" ),
		UF_PROPERTY( length, "length", "length" ), UF_PROPERTY( gravity, "gravity", "gravity" ), UF_PROPERTY( angle, "angle", "angle limit, radians" ),
		UF_PROPERTY( yaw, "yaw", "yaw stiffness, damping" ), UF_PROPERTY( pitch, "pitch", "pitch stiffness, damping" ), UF_PROPERTY( along, "along", "along stiffness, damping" ),
		UF_PROPERTY( yawLimit, "yawLimit", "yaw min, max, radians" ), UF_PROPERTY( pitchLimit, "pitchLimit", "pitch min, max, radians" ),
		UF_PROPERTY( base.gravity, "base.gravity", "base gravity" ), UF_PROPERTY( base.stiffness, "base.stiffness", "base stiffness" ), UF_PROPERTY( base.damping, "base.damping", "base damping" ),
		UF_PROPERTY( base.min, "base.min", "base min" ), UF_PROPERTY( base.max, "base.max", "base max" ), UF_PROPERTY( base.friction, "base.friction", "base friction" ),
		UF_PROPERTY( colliders, "colliders", "colliders by name" ),
	} );
	return table;
}
const uf::property::Table& pod::rig::Bone::properties() {
	using Self = pod::rig::Bone;
	static const auto table = uf::property::table<Self>( "bone", { UF_PROPERTY( node, "node", "node" ), UF_PROPERTY( stiffness, "stiffness", "stiffness; none = its chain's" ), UF_PROPERTY( drag, "drag", "drag" ), UF_PROPERTY( gravity, "gravity", "gravity" ), UF_PROPERTY( gravityDir, "gravityDir", "gravity direction" ), UF_PROPERTY( radius, "radius", "tail radius" ) } );
	return table;
}
const uf::property::Table& pod::rig::Group::properties() {
	using Self = pod::rig::Group;
	static const auto table = uf::property::table<Self>( "group", { UF_PROPERTY( name, "name", "name" ), UF_PROPERTY( colliders, "colliders", "colliders by name" ), UF_PROPERTY( stiffness, "stiffness", "stiffness" ), UF_PROPERTY( drag, "drag", "drag" ), UF_PROPERTY( gravity, "gravity", "gravity" ), UF_PROPERTY( gravityDir, "gravityDir", "gravity direction" ), UF_PROPERTY( radius, "radius", "tail radius" ), UF_PROPERTY( bones, "bones", "bones" ) } );
	return table;
}
const uf::property::Table& pod::rig::Collider::properties() {
	using Self = pod::rig::Collider;
	static const auto table = uf::property::table<Self>( "collider", { UF_PROPERTY( name, "name", "name" ), UF_PROPERTY( node, "node", "node" ), UF_PROPERTY( shape, "shape", "sphere or capsule" ), UF_PROPERTY( inside, "inside", "kept inside" ), UF_PROPERTY( offset, "offset", "offset" ), UF_PROPERTY( tail, "tail", "capsule tail" ), UF_PROPERTY( radius, "radius", "radius" ) } );
	return table;
}
const uf::property::Table& pod::rig::Rule::properties() {
	using Self = pod::rig::Rule;
	static const auto table = uf::property::table<Self>( "rule", { UF_PROPERTY( chain, "chain", "chain" ), UF_PROPERTY( type, "type", "type" ), UF_PROPERTY( start, "start", "start" ), UF_PROPERTY( peak, "peak", "peak" ), UF_PROPERTY( tail, "tail", "tail" ), UF_PROPERTY( end, "end", "end" ) } );
	return table;
}
const uf::property::Table& pod::rig::Hull::properties() {
	using Self = pod::rig::Hull;
	static const auto table = uf::property::table<Self>( "hull", { UF_PROPERTY( center, "center", "centre" ), UF_PROPERTY( points, "points", "points, x y z each" ), UF_PROPERTY( indices, "indices", "triangles" ) } );
	return table;
}
const uf::property::Table& pod::rig::Body::properties() {
	using Self = pod::rig::Body;
	static const auto table = uf::property::table<Self>( "body", { UF_PROPERTY( name, "name", "joint" ), UF_PROPERTY( mass, "mass", "mass, kg" ), UF_PROPERTY( damping, "damping", "damping; < 0 = default" ), UF_PROPERTY( rotdamping, "rotdamping", "rotation damping; < 0 = default" ), UF_PROPERTY( surfaceprop, "surfaceprop", "surface" ), UF_PROPERTY( hull, "hull", "hull" ) } );
	return table;
}
const uf::property::Table& pod::rig::Constraint::properties() {
	using Self = pod::rig::Constraint;
	static const auto table = uf::property::table<Self>( "constraint", { UF_PROPERTY( child, "child", "child joint" ), UF_PROPERTY( limits, "limits", "min, max about x, y, z, degrees" ) } );
	return table;
}
