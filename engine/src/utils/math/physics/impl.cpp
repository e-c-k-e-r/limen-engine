#include <limen/utils/math/physics/impl.h>
#include <deque>
#include <limen/engine/settings/settings.h>

#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/narrowphase.h>
#include <limen/utils/math/physics/broadphase.h>
#include <limen/utils/math/physics/integration.h>
#include <limen/utils/math/physics/solvers.h>
#include <limen/utils/math/physics/constraints.h>

#include <limen/engine/scene/scene.h>
#include <limen/engine/ext.h>
#include <limen/utils/time/time.h>
#include <limen/engine/graph/graph.h>

#include <future>
#include <mutex>
#include <optional>
#include <limen/utils/debug/profile.h>
#include <memory>


namespace {
	// step is profiled (`profile start`, `profile summary`): stage() ends the previous zone, begins the next
	struct Stages {
		std::optional<limen::profile::Zone> zone;
		void next( const char* name ) { zone.reset(); zone.emplace( name ); }
		void end() { zone.reset(); }
	};
}

pod::PhysicsSettings limen::physics::settings;

// Bindings
void limen::physics::initialize() {
	limen::physics::initialize( limen::scene::current() );
}
void limen::physics::initialize( limen::Object& object ) {
	limen::physics::initialize( object.getComponent<limen::physics::World>() );
}
void limen::physics::initialize( limen::physics::World& world ) {
	// to-do: any additional initialization (since it's not needed right now)
}
void limen::physics::tick() {
	limen::physics::tick( limen::scene::current() );
}
void limen::physics::tick( limen::Object& scene ) {
	// the frame's clock, then the simulation's
	limen::time::previous = limen::time::current;
	limen::time::current = limen::time::clock.elapsed();
	limen::time::delta = limen::time::current - limen::time::previous;
	if ( limen::time::delta > limen::time::clamp ) limen::time::delta = limen::time::clamp;

	auto& dt = limen::physics::time::delta;
	if ( !limen::physics::time::paused ) dt = limen::time::delta;
	else if ( limen::physics::time::steps > 0 ) { --limen::physics::time::steps; dt = limen::physics::settings.timestep > 0 ? limen::physics::settings.timestep : 1.0f / 60.0f; }
	else dt = 0;
	limen::physics::time::previous = limen::physics::time::current;
	limen::physics::time::current += dt;

	// the steps run later in the frame, after the entities' tick (dispatch(), and join() for async ones): what the entities moved this frame is
	// where they are as of the time the steps go to (a lift's floor at its own speed: frame dt it moved by, frame dt it is stepped through)
}
namespace {
	// bodies are created and destroyed from loader threads and the main thread while a step may run, which holds worldMutex throughout
	// create() never waits (loader tasks use the workers a step's islands need, it could deadlock): during a step the body goes in `pending` for sync() before the next
	// destroy() waits, nothing may point at a freed body, main thread outside the step only; queueDestroy() only records, nothing is touched until sync()
	std::mutex worldMutex;
	std::mutex pendingMutex;
	limen::stl::vector<std::pair<limen::physics::World*, pod::PhysicsBody*>> pendingBodies;
	limen::stl::vector<limen::Object*> pendingReleases;

	void insertBody( limen::physics::World& world, pod::PhysicsBody& body ) { // worldMutex held
		if ( std::find( world.bodies.begin(), world.bodies.end(), &body ) == world.bodies.end() ) { world.bodies.emplace_back( &body ); ++world.bodiesRevision; }
		( body.inverseMass == 0.0f ? world.staticBvh : world.dynamicBvh ).dirty = true;
	}

	// the body no longer takes part in anything the world does (worldMutex held); it frees nothing
	void detach( pod::PhysicsBody& body ) {
		auto& world = *body.world;
		{
			std::lock_guard<std::mutex> pendingLock( ::pendingMutex );
			pendingBodies.erase( std::remove_if( pendingBodies.begin(), pendingBodies.end(), [&]( const auto& pair ) { return pair.second == &body; } ), pendingBodies.end() );
		}
		// wake whatever rested on or touched it, before the pairs are erased
		auto wakeOther = [&]( pod::PhysicsBody* other ) { if ( other && other != &body && other->inverseMass != 0.0f ) impl::wakeBody( *other ); };
		for ( auto& pair : world.activeCollisions ) { if ( pair.a == &body ) wakeOther( pair.b ); else if ( pair.b == &body ) wakeOther( pair.a ); }
		for ( auto* constraint : world.constraints ) { if ( constraint->a == &body ) wakeOther( constraint->b ); else if ( constraint->b == &body ) wakeOther( constraint->a ); }
		limen::physics::unconstrain( body );

		auto it = std::find( world.bodies.begin(), world.bodies.end(), &body );
		if ( it != world.bodies.end() ) { world.bodies.erase( it ); ++world.bodiesRemoved; }
		++world.bodiesRevision;
		world.staticBvh.dirty = world.dynamicBvh.dirty = true;

		// nothing the world keeps may point at it any more
		for ( auto* other : world.bodies ) {
			if ( other->activity.referenceFrame == &body ) other->activity.referenceFrame = NULL;
			if ( other->activity.emerging == &body ) other->activity.emerging = NULL;
			if ( other->parent == &body ) { other->parent = NULL; other->parentSeen = NULL; }
		}
		auto references = [&]( const auto& pair ) { return pair.a == &body || pair.b == &body; };
		world.activeCollisions.erase( std::remove_if( world.activeCollisions.begin(), world.activeCollisions.end(), references ), world.activeCollisions.end() );
		world.previousCollisions.erase( std::remove_if( world.previousCollisions.begin(), world.previousCollisions.end(), references ), world.previousCollisions.end() );
		world.collisionEvents.erase( std::remove_if( world.collisionEvents.begin(), world.collisionEvents.end(), references ), world.collisionEvents.end() );
		world.eventIndex.valid = false;
	}
	// remove any pointered collider data
	void freeCollider( pod::PhysicsBody& body ) {
		switch ( body.collider.type ) {
			case pod::ShapeType::MESH:
			case pod::ShapeType::CONVEX_HULL: {
				if ( body.collider.mesh.bvh && body.collider.mesh.ownsBvh ) delete body.collider.mesh.bvh;
				body.collider.mesh.bvh = NULL;
				body.collider.mesh.mesh = NULL;
			} break;
		}
	}
	// every body of an object (worldMutex held), compound extras are heap allocated and go with it
	void destroyChain( limen::Object& object ) {
		if ( !object.hasComponent<pod::PhysicsBody>() ) return;
		auto& root = object.getComponent<pod::PhysicsBody>();
		auto* current = &root;
		while ( current ) {
			auto* next = current->next;
			if ( current->world ) {
				detach( *current );
				freeCollider( *current );
				current->world = NULL;
			}
			if ( current != &root ) delete current;
			current = next;
		}
		root.next = NULL;
	}

	// not simulated this step: asleep, or static and not moved
	bool resting( const pod::PhysicsBody& body ) {
		return body.inverseMass == 0.0f ? !body.activity.kinematic : !body.activity.awake;
	}
	// gameplay calls wake a body and keep it from sleeping for the full time
	void activate( pod::PhysicsBody& body ) {
		impl::wakeBody( body );
		body.activity.sleepTimer = 0.0f;
	}

	bool interpolating() {
		return limen::physics::settings.interpolate;
	}
	bool same( const pod::Vector3f& a, const pod::Vector3f& b ) { return a[0] == b[0] && a[1] == b[1] && a[2] == b[2]; }
	bool same( const pod::Quaternion<>& a, const pod::Quaternion<>& b ) { return a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && a[3] == b[3]; }

	// a massless body moved since the last step by anything but its own velocity (see PhysicsBody::moved): the velocity that move had over a step,
	// found before the step's own move; it is a moving one while it moves and a few steps after (a frame of several steps moves it in its first).
	// Its entity's new place is where it is to be at the frames' time: it goes there from its last such place, as far as the step's end is between
	// their times (a lift at its own speed whatever steps a frame takes, which the frame's time does not match: what stands on it is not thrown)
	constexpr uint8_t STILL_AFTER = 8;
	void moving( limen::physics::World& world, pod::PhysicsBody& body, float dt, uint32_t stepsLeft ) {
		auto& moved = body.moved;
		moved.velocity = moved.angularVelocity = {};
		if ( body.inverseMass != 0.0f ) { moved.valid = false; moved.travelling = false; return; }
		if ( !moved.valid || dt <= 0.0f ) return;
		// (its sim transform compared as it is, the body's own place, with its offset, worked out only when it moved)
		auto& sim = *body.transform;
		// moved since the last step: where it is to be by the frame's last step, from where it was; this step goes its share of the way there
		const double start = world.time - dt, end = world.time; // (this step's)
		if ( !same( sim.position, moved.position ) || !same( sim.orientation, moved.orientation ) ) {
			// (from where it is now, on its way to the last, which the steps are yet to reach the time of; a world stepped by itself: there by the
			// frame's last step)
			moved.fromPosition = moved.position; moved.fromOrientation = moved.orientation; moved.fromTime = start;
			moved.travelling = true;
			moved.targetPosition = sim.position;
			moved.targetOrientation = sim.orientation;
			moved.targetTime = world.frameTime >= start + dt * 0.5 ? world.frameTime : start + (double) dt * std::max<uint32_t>( 1, stepsLeft );
		}
		if ( moved.travelling ) {
			const double span = moved.targetTime - moved.fromTime;
			const float share = span > 1.0e-9 ? (float) std::clamp( ( end - moved.fromTime ) / span, 0.0, 1.0 ) : 1.0f;
			sim.position = share >= 1.0f ? moved.targetPosition : moved.fromPosition + ( moved.targetPosition - moved.fromPosition ) * share;
			sim.orientation = share >= 1.0f ? moved.targetOrientation : limen::quaternion::slerp( moved.fromOrientation, moved.targetOrientation, share );
			if ( share >= 1.0f ) moved.travelling = false;
		}
		const bool turned = !same( sim.orientation, moved.orientation );
		if ( !same( sim.position, moved.position ) || turned ) {
			pod::Transform<> was = sim;
			was.position = moved.position; was.orientation = moved.orientation;
			const pod::Transform<> offset = { .position = body.offsetPosition, .orientation = body.offsetOrientation, .scale = { 1, 1, 1 }, .reference = &was };
			const auto before = limen::transform::flatten( offset ), now = impl::getTransform( body );
			moved.velocity = ( now.position - before.position ) / dt;
			if ( turned ) {
				auto dq = limen::quaternion::multiply( now.orientation, limen::quaternion::inverse( before.orientation ) );
				if ( dq.w < 0.0f ) dq = dq * -1.0f;
				const float s = std::sqrt( std::max( 0.0f, 1.0f - dq.w * dq.w ) );
				if ( s > 1.0e-6f ) moved.angularVelocity = pod::Vector3f{ dq.x, dq.y, dq.z } / s * ( 2.0f * std::acos( std::min( 1.0f, dq.w ) ) / dt );
			}
			moved.still = 0;
			activate( body );
		} else if ( moved.still < 255 ) ++moved.still;
	}
	// the velocity of a place `x` that `by` carries (what a massless body under another is carried at: an elevator's floor under its train), its
	// own about its place and what carries it in turn; `angular` its turn's
	pod::Vector3f carriedAt( const pod::PhysicsBody* by, const pod::Vector3f& x, pod::Vector3f& angular ) {
		pod::Vector3f velocity = {};
		angular = {};
		for ( uint32_t depth = 0; by && by->transform && depth < 8; ++depth ) {
			velocity += by->velocity + limen::vector::cross( by->angularVelocity, x - by->transform->position );
			angular += by->angularVelocity;
			by = by->inverseMass == 0.0f ? by->parent : nullptr;
		}
		return velocity;
	}
	// its own velocity again after the step, and where it is now
	void moveEnded( pod::PhysicsBody& body ) {
		if ( body.inverseMass != 0.0f ) return;
		auto& moved = body.moved;
		// (its first step's too, where what carries it moved: an elevator button's model under its door as a save is read back mid-move kept its
		// door's speed as its own, and went on up)
		if ( moved.valid || limen::vector::magnitude( moved.velocity ) > 0.0f || limen::vector::magnitude( moved.angularVelocity ) > 0.0f ) { body.velocity = moved.ownVelocity; body.angularVelocity = moved.ownAngularVelocity; }
		moved.position = body.transform->position;
		moved.orientation = body.transform->orientation;
		moved.velocity = moved.angularVelocity = {};
		moved.valid = true;
	}

	// bodies of one object share its pose and sim transform (compound colliders chain through `next`), the first owns them
	bool bridged( const pod::PhysicsBody& body ) { return body.entityTransform && body.owner == &body; }
	uint32_t bridgePass = 0; // under worldMutex

	// the body whose entity transform `body`'s is parented under, when there is one
	pod::PhysicsBody* parentOf( limen::physics::World& world, pod::PhysicsBody& body ) {
		const pod::Transform<>* reference = body.entityTransform->reference;
		const bool stale = reference != body.parentSeen || ( !body.parent && reference && body.parentRevision != world.bodiesRevision );
		if ( stale ) {
			body.parent = NULL;
			body.parentSeen = reference;
			body.parentRevision = world.bodiesRevision;
			if ( reference ) {
				auto& index = world.bodyIndex;
				if ( index.revision != world.bodiesRevision ) {
					index.map.clear();
					for ( auto* other : world.bodies ) if ( bridged( *other ) ) index.map[other->entityTransform] = other;
					index.revision = world.bodiesRevision;
				}
				auto found = index.map.find( reference );
				if ( found != index.map.end() && found->second != &body ) body.parent = found->second;
			}
		}
		return body.parent;
	}
	pod::Transform<> toWorld( const pod::Transform<>& parent, const pod::Transform<>& local ) {
		pod::Transform<> combined = local;
		combined.reference = NULL;
		combined.position = parent.position + limen::quaternion::rotate( parent.orientation, local.position * parent.scale );
		combined.orientation = limen::quaternion::multiply( parent.orientation, local.orientation );
		combined.scale = local.scale * parent.scale;
		return combined;
	}
	void toLocal( const pod::Transform<>& parent, const pod::Vector3f& worldPosition, const pod::Quaternion<>& worldOrientation, pod::Vector3f& position, pod::Quaternion<>& orientation ) {
		position = impl::applyInverse( parent, worldPosition );
		orientation = limen::quaternion::multiply( limen::quaternion::inverse( parent.orientation ), worldOrientation );
	}
	// a massless body under a body that moves goes with it step by step, where it is on it as each step ends, at its place's velocity (else a frame's
	// several steps move it at once in the first, at that move's speed, and what stands on it is thrown)
	void carried( limen::physics::World& world, pod::PhysicsBody& body ) {
		if ( body.inverseMass != 0.0f || !bridged( body ) || !body.pose.valid || !body.entityTransform->reference || body.simTouched ) return;
		auto* parent = parentOf( world, body );
		if ( !parent || !parent->transform ) return;
		pod::Vector3f angular;
		const auto velocity = carriedAt( parent, impl::getTransform( body ).position, angular );
		if ( limen::vector::magnitude( velocity ) <= 0.0f && limen::vector::magnitude( angular ) <= 0.0f ) return;
		pod::Transform<> local = *body.entityTransform;
		local.position = body.pose.currPosition;
		local.orientation = body.pose.currOrientation;
		body.sim = toWorld( parent->sim, local );
		body.moved.velocity = velocity;
		body.moved.angularVelocity = angular;
		body.moved.still = 0;
		activate( body );
	}

	// sync(): adopt what the engine wrote to the entity's transform and derive the sim transform where the sim follows it, parent's body first
	void importBody( limen::physics::World& world, pod::PhysicsBody& body ) {
		auto& pose = body.pose;
		if ( pose.pass == bridgePass ) return;
		pose.pass = bridgePass;
		auto& transform = *body.entityTransform;
		pod::PhysicsBody* parent = transform.reference ? parentOf( world, body ) : NULL;
		if ( parent ) importBody( world, *parent );

		const bool first = !pose.valid;
		bool adopted = false, adoptedAxis[3] = { false, false, false }, adoptedOrientation = false;
		if ( first ) {
			pose.prevPosition = pose.currPosition = pose.presentedPosition = transform.position;
			pose.prevOrientation = pose.currOrientation = pose.presentedOrientation = transform.orientation;
			pose.valid = true;
		} else {
			// position axis by axis, orientation whole, so turning or moving one coordinate keeps the interpolation
			for ( int axis = 0; axis < 3; ++axis ) {
				if ( transform.position[axis] == pose.presentedPosition[axis] ) continue;
				pose.prevPosition[axis] = pose.currPosition[axis] = pose.presentedPosition[axis] = transform.position[axis];
				adopted = adoptedAxis[axis] = true;
			}
			if ( !same( transform.orientation, pose.presentedOrientation ) ) {
				pose.prevOrientation = pose.currOrientation = pose.presentedOrientation = transform.orientation;
				adopted = adoptedOrientation = true;
			}
		}
		if ( adopted ) activate( body );

		// what it is under, in the world
		pod::Transform<> outer;
		if ( transform.reference ) outer = parent ? parent->sim : limen::transform::flatten( *transform.reference );
		// a step never scales it: a scale other than its sim's was set (the editor), its own or what it is under
		const bool rescaled = !first && !same( transform.reference ? transform.scale * outer.scale : transform.scale, body.sim.scale );

		// sim was written between steps (applyRotation, doors), newer, the pose follows it in what the entity did not write itself (a turn
		// applied to the sim in a tick its place was also set kept: the player's mouse turn as it steps up)
		const bool touched = body.simTouched && !first;
		body.simTouched = false;
		if ( touched ) {
			pod::Vector3f position = body.sim.position;
			pod::Quaternion<> orientation = body.sim.orientation;
			if ( transform.reference ) toLocal( outer, body.sim.position, body.sim.orientation, position, orientation );
			for ( int axis = 0; axis < 3; ++axis ) if ( !adoptedAxis[axis] ) pose.currPosition[axis] = position[axis];
			if ( !adoptedOrientation ) pose.currOrientation = orientation;
		}

		if ( first || adopted || rescaled || ( !touched && transform.reference && body.inverseMass == 0.0f ) ) {
			pod::Transform<> local = transform;
			local.position = pose.currPosition;
			local.orientation = pose.currOrientation;
			if ( !transform.reference ) { body.sim = local; body.sim.reference = NULL; }
			else body.sim = toWorld( outer, local );
		}

		// its shapes take the scale where they are, bounds and inertia; a massless one has moved for what it now reaches
		if ( rescaled ) for ( auto* each = &body; each; each = each->next ) {
			limen::physics::update( *each );
			activate( *each );
			if ( each->inverseMass == 0.0f ) each->moved.still = 0;
		}
	}
	// the state at the start of a fixed step is what the presented pose interpolates from
	void latch( limen::physics::World& world ) {
		if ( !interpolating() ) return;
		for ( auto* body : world.bodies ) {
			if ( !bridged( *body ) ) continue;
			auto& pose = body->pose;
			pose.prevPosition = pose.currPosition;
			pose.prevOrientation = pose.currOrientation;
		}
	}
	// after a fixed step hand the sim transform back in the parent's space, a dynamic body under a parent too when it moves
	void capture( limen::physics::World& world ) {
		for ( auto* pointer : world.bodies ) {
			auto& body = *pointer;
			if ( !bridged( body ) || !body.pose.valid ) continue;
			auto& pose = body.pose;
			auto& transform = *body.entityTransform;
			if ( !body.activity.awake && !( transform.reference && body.inverseMass != 0.0f ) && !body.portalCut ) continue;
			// massless and moved only by its entity or what it is under (a lift, a button's top on its door, a bone's follower): where it is is its
			// entity's, the steps moved none of it of their own (given back, a place a step behind its entity's (Moved) would pull its entity back,
			// and one against its parent's newer place would undo the parent's move)
			if ( body.inverseMass == 0.0f && !body.portalCut && limen::vector::magnitude( body.velocity ) == 0.0f && limen::vector::magnitude( body.angularVelocity ) == 0.0f ) continue;
			if ( !transform.reference ) {
				pose.currPosition = body.sim.position;
				pose.currOrientation = body.sim.orientation;
			} else {
				pod::PhysicsBody* parent = parentOf( world, body );
				toLocal( parent ? parent->sim : limen::transform::flatten( *transform.reference ), body.sim.position, body.sim.orientation, pose.currPosition, pose.currOrientation );
			}
			// it passed a portal: drawn where it is, not on the way from where it was
			if ( body.portalCut ) {
				pose.prevPosition = pose.currPosition;
				pose.prevOrientation = pose.currOrientation;
				body.portalCut = false;
			}
		}
	}

namespace {
	bool keepEvents = false;
}
	void advance( limen::physics::World& world, float dt ) {
		std::lock_guard<std::mutex> lock( worldMutex );
		if ( !limen::physics::settings.fixedStep ) {
			world.frameTime = world.time + dt;
			world.stepsLeft = 1;
			latch( world );
			if ( limen::physics::settings.substeps > 0 ) limen::physics::substep( world, dt, limen::physics::settings.substeps );
			else limen::physics::step( world, dt );
			capture( world );
			world.timeAccumulator = 0.0f;
			return;
		}
		float timestep = limen::physics::settings.timestep;
		world.timeAccumulator += dt;
		keepEvents = false;
		// (as many as `maxSteps`: what a slow frame left over is let go, its fraction kept for the interpolation)
		if ( limen::physics::settings.maxSteps > 0 && world.timeAccumulator >= timestep * ( limen::physics::settings.maxSteps + 1 ) ) world.timeAccumulator = timestep * limen::physics::settings.maxSteps + std::fmod( world.timeAccumulator, timestep );
		world.stepsLeft = (uint32_t) std::max( 1.0f, std::floor( world.timeAccumulator / timestep ) );
		world.frameTime = world.time + world.timeAccumulator; // (the entities' places are of the simulation's time and what it is yet to step)
		while ( world.timeAccumulator >= timestep ) {
			LIMEN_PROFILE_ZONE("physics: fixed step");
			latch( world );
			if ( limen::physics::settings.substeps > 0 ) limen::physics::substep( world, timestep, limen::physics::settings.substeps );
			else limen::physics::step( world, timestep );
			capture( world );
			world.timeAccumulator -= timestep;
			world.stepsLeft = std::max<uint32_t>( 1, world.stepsLeft - 1 );
			keepEvents = true; // and the ones after it keep its events
		}
		keepEvents = false;
	}

	struct {
		std::future<void> future;
		limen::physics::World* world = NULL;
		float dt = 0;
	} inFlight;
}
void limen::physics::sync( limen::physics::World& world ) {
	std::lock_guard<std::mutex> lock( ::worldMutex );
	{
		limen::stl::vector<limen::Object*> releases;
		{
			std::lock_guard<std::mutex> pendingLock( ::pendingMutex );
			for ( auto it = pendingBodies.begin(); it != pendingBodies.end(); ) {
				if ( it->first != &world ) { ++it; continue; }
				insertBody( world, *it->second );
				it = pendingBodies.erase( it );
			}
			releases.swap( pendingReleases );
		}
		for ( auto* object : releases ) destroyChain( *object );
	}
	++::bridgePass;
	for ( auto* body : world.bodies ) if ( ::bridged( *body ) ) ::importBody( world, *body );
}
void limen::physics::present( limen::physics::World& world ) {
	const float alpha = ::interpolating() && limen::physics::settings.fixedStep ? std::clamp( world.timeAccumulator / limen::physics::settings.timestep, 0.0f, 1.0f ) : 1.0f;
	for ( auto* pointer : world.bodies ) {
		auto& body = *pointer;
		if ( !::bridged( body ) || !body.pose.valid ) continue;
		auto& pose = body.pose;
		auto& transform = *body.entityTransform;
		const bool lerped = alpha < 1.0f && ( !::same( pose.prevPosition, pose.currPosition ) || !::same( pose.prevOrientation, pose.currOrientation ) );
		auto position = lerped ? limen::vector::lerp( pose.prevPosition, pose.currPosition, (double) alpha ) : pose.currPosition;
		auto orientation = lerped ? limen::quaternion::slerp( pose.prevOrientation, pose.currOrientation, alpha ) : pose.currOrientation;
		if ( !::same( transform.position, position ) ) transform.position = position;
		if ( !::same( transform.orientation, orientation ) ) transform.orientation = orientation;
		pose.presentedPosition = position;
		pose.presentedOrientation = orientation;
	}
	if ( limen::physics::settings.fixedStep && limen::physics::settings.debugDraw.mask != pod::Collider::CATEGORY_NONE ) impl::draw( world, limen::physics::time::delta );
}
void limen::physics::dispatch() {
	if ( limen::scene::scenes.empty() ) return;
	// on this thread: adopt, simulate, present, as the scene's tick is done
	if ( !limen::physics::settings.async ) { limen::physics::tick( limen::scene::current(), limen::physics::time::delta ); return; }
	limen::physics::join();
	auto& world = limen::physics::getWorld();
	limen::physics::sync( world );
	// steps only touch the world's own state so they run while the renderer ticks, join() waits before anything reads the result
	auto promise = std::make_shared<std::promise<void>>();
	inFlight.future = promise->get_future();
	inFlight.world = &world;
	float dt = limen::physics::time::delta;
	limen::thread::queue( "Physics", [&world, dt, promise](){
		advance( world, dt );
		promise->set_value();
	});
}
void limen::physics::join() {
	if ( !inFlight.world ) return;
	inFlight.future.wait();
	auto* world = inFlight.world;
	inFlight.world = NULL;
	limen::physics::present( *world );
}
void limen::physics::tick( float dt ) {
	limen::physics::tick( limen::scene::current(), dt );
}
void limen::physics::tick( limen::Object& object, float dt ) {
	limen::physics::tick( object.getComponent<limen::physics::World>(), dt );
}
namespace {
	// a body outside the world (NaN or kilometres under) is logged once with what was left of the world
	void watch( limen::physics::World& world ) {
		static std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();
		static limen::stl::unordered_set<const pod::PhysicsBody*> logged;
		const auto now = std::chrono::steady_clock::now();
		if ( now - last < std::chrono::seconds( 4 ) ) return;
		last = now;
		size_t awake = 0, dynamic = 0;
		for ( auto* body : world.bodies ) { if ( body->inverseMass == 0.0f ) continue; ++dynamic; if ( body->activity.awake ) ++awake; }
		for ( auto* body : world.bodies ) {
			if ( !body || body->inverseMass == 0.0f || logged.count( body ) ) continue;
			const auto& p = body->sim.position; const auto& v = body->velocity;
			const bool finite = limen::math::isFinite( p.x ) && limen::math::isFinite( p.y ) && limen::math::isFinite( p.z ) && limen::math::isFinite( v.x ) && limen::math::isFinite( v.y ) && limen::math::isFinite( v.z );
			if ( finite && p.y > -500.0f ) continue;
			logged.insert( body );
			LIMEN_MSG_WARNING( "Physics: `{}` is out of the world, at {:.1f} {:.1f} {:.1f} with velocity {:.1f} {:.1f} {:.1f} ({}, {} of {} dynamic bodies awake, {} bodies)", body->object ? body->object->name() : limen::stl::string( "?" ), p.x, p.y, p.z, v.x, v.y, v.z, finite ? "finite" : "NOT A NUMBER", awake, dynamic, world.bodies.size() );
		}
	}
}
namespace {
	// first stage of a step where a body is not a number, logged with its state
	bool checkStage( const char* stage, const limen::stl::vector<pod::PhysicsBody*>& bodies ) {
		static const bool on = limen::settings::get( "engine.physics.watch" ).as<bool>( true ); // (once)
		if ( !on ) return true;
		static limen::stl::unordered_set<const pod::PhysicsBody*> logged;
		bool all = true;
		for ( auto* body : bodies ) {
			if ( !body || body->inverseMass == 0.0f ) continue;
			const auto& p = body->sim.position; const auto& q = body->sim.orientation; const auto& v = body->velocity; const auto& w = body->angularVelocity;
			if ( limen::vector::isValid( p ) && limen::vector::isValid( q ) && limen::vector::isValid( v ) && limen::vector::isValid( w ) ) continue;
			all = false;
			if ( !logged.insert( body ).second ) continue;
			LIMEN_MSG_WARNING( "Physics: `{}` is not a number after `{}`: position {:.3f} {:.3f} {:.3f}, orientation {:.3f} {:.3f} {:.3f} {:.3f}, velocity {:.3f} {:.3f} {:.3f}, angular velocity {:.3f} {:.3f} {:.3f}, inverse mass {}, awake {}, collider {}", body->object ? body->object->name() : limen::stl::string( "?" ), stage, p.x, p.y, p.z, q.x, q.y, q.z, q.w, v.x, v.y, v.z, w.x, w.y, w.z, body->inverseMass, body->activity.awake, int( body->collider.type ) );
		}
		return all;
	}
}
void limen::physics::tick( limen::physics::World& world, float dt ) {
	// everything on the calling thread: adopt, simulate, present
	limen::physics::sync( world );
	advance( world, dt );
	limen::physics::present( world );
	watch( world );
}
void limen::physics::refresh( limen::physics::World& world ) {
	if ( inFlight.world == &world ) limen::physics::join();
	limen::physics::sync( world );
	std::lock_guard<std::mutex> lock( ::worldMutex );
	const bool split = limen::physics::settings.useSplitBvhs;
	if ( split && world.staticBvh.dirty ) impl::buildBroadphaseBVH( world.staticBvh, world.bodies, limen::physics::settings.broadphaseBvhCapacity, split, true );
	if ( world.dynamicBvh.dirty ) impl::buildBroadphaseBVH( world.dynamicBvh, world.bodies, limen::physics::settings.broadphaseBvhCapacity, split, false );
	world.staticBvh.removed = world.dynamicBvh.removed = world.bodiesRemoved;
}
void limen::physics::terminate() {
	limen::physics::terminate( limen::scene::current() );
}
void limen::physics::terminate( limen::Object& object ) {
	limen::physics::terminate( object.getComponent<limen::physics::World>() );
}
void limen::physics::terminate( limen::physics::World& world ) {
	if ( inFlight.world == &world ) limen::physics::join();
	std::lock_guard<std::mutex> lock( ::worldMutex );
	// storage belongs to the object (first body inline, rest of a compound heap allocated), go through objects
	limen::stl::vector<limen::Object*> objects;
	{
		std::lock_guard<std::mutex> pendingLock( ::pendingMutex );
		for ( auto it = pendingBodies.begin(); it != pendingBodies.end(); ) {
			if ( it->first != &world ) { ++it; continue; }
			insertBody( world, *it->second );
			it = pendingBodies.erase( it );
		}
		objects.swap( pendingReleases );
	}
	for ( auto* body : world.bodies ) objects.emplace_back( body->object );
	std::sort( objects.begin(), objects.end() );
	objects.erase( std::unique( objects.begin(), objects.end() ), objects.end() );
	for ( auto* object : objects ) if ( object ) destroyChain( *object );
	world.bodies.clear(); // bodies that had no object to go through
	++world.bodiesRevision;
	++world.bodiesRemoved;
	world.activeCollisions.clear();
	world.previousCollisions.clear();
	world.collisionEvents.clear();
	world.eventIndex.valid = false;
	world.staticBvh.dirty = world.dynamicBvh.dirty = true;
}

// Implementation
void limen::physics::substep( limen::physics::World& world, float dt, int substeps ) {
	float h = dt / substeps;
	const bool kept = keepEvents;
	const uint32_t left = world.stepsLeft; // (the frame's steps left, each its substeps)
	for ( auto i = 0; i < substeps; ++i ) {
		if ( i > 0 ) keepEvents = true;
		world.stepsLeft = ( left - 1 ) * (uint32_t) substeps + (uint32_t) ( substeps - i );
		limen::physics::step( world, h );
	}
	world.stepsLeft = left;
	keepEvents = kept;
}
void limen::physics::step( limen::physics::World& world, float dt ) {
	Stages stage;
	stage.next("physics: integrate");
	auto& bodies = world.bodies;
	auto& constraints = world.constraints;
	auto& dynamicBvh = world.dynamicBvh;
	auto& staticBvh = world.staticBvh;
	auto& activeCollisions = world.activeCollisions;
	auto& collisionEvents = world.collisionEvents;

	auto& previousCollisions = world.previousCollisions;
	std::swap( previousCollisions, activeCollisions );
	// events describe the most recent tick, so a tick without a step keeps the last step's
	if ( !keepEvents ) collisionEvents.clear();
	world.eventIndex.valid = false;
	world.time += dt; // (its end)

	if ( bodies.empty() ) {
		// nothing can be colliding; do not keep pointers to bodies that are gone
		previousCollisions.clear();
		activeCollisions.clear();
		return;
	}

	++limen::physics::settings.frameCounter;

	activeCollisions.reserve(previousCollisions.size());

	limen::profile::count( "physics: bodies", bodies.size() );
	limen::profile::count( "physics: steps" );

	checkStage( "the start of a step (what was adopted from the entities, and what the step before left)", bodies );
	for ( auto* body : bodies ) ::moving( world, *body, dt, world.stepsLeft );
	for ( auto* body : bodies ) impl::integrateKinematic( *body, dt );
	for ( auto* body : bodies ) ::carried( world, *body );
	{ std::lock_guard<std::mutex> mediaLock( world.media.mutex ); for ( auto* body : bodies ) impl::integrate( *body, dt ); }
	checkStage( "integrating the velocities", bodies );
	// a massless body that moves (scripts drive doors and lifts) would invalidate the static BVH every step, so it stays with the dynamic ones while it moves
	// starting and stopping each cost one rebuild
	bool kinematicMoving = false;
	for ( auto* body : bodies ) {
		if ( body->inverseMass != 0.0f ) continue;
		// (one moved between steps: that move's velocity is its own while the step solves, what it pushes and carries)
		auto& moved = body->moved;
		moved.ownVelocity = body->velocity; moved.ownAngularVelocity = body->angularVelocity;
		body->velocity += moved.velocity; body->angularVelocity += moved.angularVelocity;
		bool moving = body->activity.awake && ( limen::vector::magnitude( body->velocity ) > 0.0f || limen::vector::magnitude( body->angularVelocity ) > 0.0f || ( moved.valid && moved.still < ::STILL_AFTER ) );
		kinematicMoving |= moving;
		if ( moving || body->activity.kinematic ) body->bounds = impl::computeAABB( *body );
		if ( moving == body->activity.kinematic ) continue;
		body->activity.kinematic = moving;
		staticBvh.dirty = dynamicBvh.dirty = true;
	}
	// portals: which opening each body is in, and what passed one, out of its partner (before the broadphase: it is where it went)
	limen::stl::vector<impl::OpenPortal> open;
	impl::openPortals( world, open );
	if ( !open.empty() || world.portals.inUse ) {
		impl::portalStep( world, open, dt );
		world.portals.inUse = !open.empty();
		checkStage( "passing portals", bodies );
	}
	stage.next("physics: bvh update");

	// rebuild static bvh if dirty
	if ( staticBvh.dirty && limen::physics::settings.useSplitBvhs ) {
		limen::profile::count( "physics: static bvh rebuilds" );
		impl::buildBroadphaseBVH( staticBvh, bodies, limen::physics::settings.broadphaseBvhCapacity, limen::physics::settings.useSplitBvhs, true ); // (re)build
	}

	auto decision = impl::decideBVHUpdate( dynamicBvh, bodies, limen::physics::settings.bvhUpdatePolicy, limen::physics::settings.frameCounter );
	// leaf lags a quarter of its size, fine for falling but not a closing door: exact while moving
	if ( decision == pod::BVH::UpdatePolicy::Decision::NONE && kinematicMoving ) decision = pod::BVH::UpdatePolicy::Decision::REFIT;
	switch ( decision ) {
		case pod::BVH::UpdatePolicy::Decision::REBUILD: {
			limen::profile::count( "physics: dynamic bvh rebuilds" );
			impl::buildBroadphaseBVH( dynamicBvh, bodies, limen::physics::settings.broadphaseBvhCapacity, limen::physics::settings.useSplitBvhs, false ); // (re)build
		} break;
		case pod::BVH::UpdatePolicy::Decision::REFIT: {
			limen::profile::count( "physics: dynamic bvh refits" );
			impl::refitBVH( dynamicBvh, bodies ); // refit
		} break;
		case pod::BVH::UpdatePolicy::Decision::NONE:
		default: {
			// no-op
		} break;
	}
	// (both of the bodies there are now: one taken away made them dirty, and they were built again)
	staticBvh.removed = dynamicBvh.removed = world.bodiesRemoved;

	stage.next("physics: broadphase queries");

	// query for overlaps
	STATIC_THREAD_LOCAL(pod::BVH::pairs_t, pairs);
	impl::queryOverlaps( dynamicBvh, pairs );
	if ( limen::physics::settings.useSplitBvhs ) {
		impl::queryOverlaps( dynamicBvh, staticBvh, pairs );
	}

	stage.next("physics: islands");

	// build islands from overlaps
	static thread_local limen::stl::vector<pod::Island> islands;
	impl::buildIslands( pairs, bodies, constraints, islands );

	stage.next("physics: narrowphase & solvers");

	if ( limen::physics::settings.warmupSolver ) impl::prepareManifoldCache( limen::physics::settings.manifoldsCache, islands, bodies );

	// iterate islands
	//#pragma omp parallel for schedule(dynamic)
#if LIMEN_ENV_DREAMCAST
	bool multithread = false;
#else
	bool multithread = true;
#endif
	auto tasks = limen::thread::schedule(multithread, true);
	for ( auto& island : islands ) tasks.queue([&]{
		LIMEN_PROFILE_ZONE("physics: island task");
		auto& manifolds = island.manifolds;
		auto& constraints = island.constraints;
		auto& active = island.active;
		auto& events = island.events;
		manifolds.clear();
		active.clear();
		events.clear();

		// sleeping island, skip (asleep islands shouldn't ever be in here)
		if ( !island.awake ) return;

		// pairs of bodies that shouldn't ever collide: what a joint holds, unless it says they meet; one held so to the world (its anchor, a still body
		// that meets nothing) meets nothing still either, as Source's DisableCollisions with the world: a tic-tac-toe block on its post's axle
		limen::stl::unordered_set<size_t> ignorePairs;
		limen::stl::unordered_set<const pod::PhysicsBody*> offTheWorld;
		const auto anchor = []( const pod::PhysicsBody* x ) { return x->inverseMass == 0.0f && x->collider.category == pod::Collider::CATEGORY_NONE; };
		for ( auto& constraint : constraints ) {
			if ( constraint->collide ) continue;
			ignorePairs.insert( impl::makePairKey( *constraint->a, *constraint->b ) );
			if ( anchor( constraint->a ) && constraint->b->inverseMass != 0.0f ) offTheWorld.insert( constraint->b );
			if ( anchor( constraint->b ) && constraint->a->inverseMass != 0.0f ) offTheWorld.insert( constraint->a );
		}
		const auto stillWorld = []( const pod::PhysicsBody& x ) { return x.inverseMass == 0.0f && !x.activity.kinematic && !( x.collider.category & pod::Collider::CATEGORY_TRIGGER ); };

		// a body that comes inside something still (a map's prop put in another's solid) starts asleep where it was put, until something that moves
		// wakes it (not a character's, nor what a joint holds: they are placed to move); its contacts with what is still are not solved this step
		limen::stl::vector<const pod::PhysicsBody*> putToSleep;
		if ( limen::physics::settings.startAsleepInside > 0.0f ) for ( auto& [ ia, ib ] : island.pairs ) {
			auto& a = *bodies[ia];
			auto& b = *bodies[ib];
			auto still = []( const pod::PhysicsBody& x ) { return x.inverseMass == 0.0f && !x.activity.kinematic && !( x.collider.category & pod::Collider::CATEGORY_TRIGGER ); };
			auto fresh = []( const pod::PhysicsBody& x ) { return x.inverseMass != 0.0f && x.activity.awake && !x.activity.settled && x.activity.constraints == 0 && !( x.collider.category & pod::Collider::CATEGORY_CHARACTER ); };
			pod::PhysicsBody* placed = fresh( a ) && still( b ) ? &a : fresh( b ) && still( a ) ? &b : NULL;
			if ( !placed ) continue;
			pod::Manifold probe;
			if ( !impl::generateManifold( a, b, probe, dt ) ) continue;
			float deepest = 0.0f;
			for ( const auto& c : probe.points ) deepest = std::max( deepest, c.penetration );
			if ( deepest <= limen::physics::settings.startAsleepInside ) continue;
			// (one sent off moving, a launcher's ball in its barrel's world, goes on out of it, meeting it again once it is out)
			if ( limen::vector::norm( placed->velocity ) > pod::Activity::linearSleepEpsilon ) {
				if ( !placed->activity.emerging ) placed->activity.emerging = placed == &a ? &b : &a;
				continue;
			}
			impl::sleepBody( *placed );
			putToSleep.emplace_back( placed );
		}
		auto sleptHere = [&]( const pod::PhysicsBody& a, const pod::PhysicsBody& b ) {
			for ( const auto* x : putToSleep ) if ( ( x == &a && b.inverseMass == 0.0f ) || ( x == &b && a.inverseMass == 0.0f ) ) return true;
			return false;
		};

		// a body on ground: a contact under it that faces up (of this island's bodies only, islands run in parallel); what is still under it carries it,
		// and a character what moves that is no lighter than it (a carousel, a see-saw: not a stack of boxes, whose solve holds them)
		const auto carrier = []( const pod::PhysicsBody& on, const pod::PhysicsBody& under ) {
			return under.inverseMass == 0.0f || ( ( on.collider.category & pod::Collider::CATEGORY_CHARACTER ) && under.inverseMass <= on.inverseMass );
		};
		auto ground = [carrier]( pod::PhysicsBody& a, pod::PhysicsBody& b, const pod::Manifold& manifold, bool carries ) {
			for ( auto& c : manifold.points ) {
				if ( std::fabs(limen::vector::dot(c.normal, pod::Vector3f{0,1,0})) <= limen::physics::settings.groundedThreshold ) continue;
				const pod::Vector3f up = c.normal.y < 0.0f ? -c.normal : c.normal;
				// (its ground's slant: the steepest it stands on, so one walking up a ramp from the floor goes up it)
				const auto stands = [&]( pod::PhysicsBody& on ) {
					if ( !on.activity.grounded || up.y < on.activity.groundNormal.y ) on.activity.groundNormal = up;
					on.activity.grounded = true;
				};
				if ( a.inverseMass != 0.0f && c.point.y < impl::getPosition(a).y ) {
					stands( a );
					if ( carries && carrier( a, b ) ) a.activity.referenceFrame = &b;
				}
				if ( b.inverseMass != 0.0f && c.point.y < impl::getPosition(b).y ) {
					stands( b );
					if ( carries && carrier( b, a ) ) b.activity.referenceFrame = &a;
				}
			}
		};

		// iterate overlap pairs
		{
		LIMEN_PROFILE_ZONE("physics: manifolds");
		for ( auto& [ ia, ib ] : island.pairs ) {
			auto& a = *bodies[ia];
			auto& b = *bodies[ib];
			auto pairKey = impl::makePairKey( a, b );
			if ( !putToSleep.empty() && sleptHere( a, b ) ) continue;
			// what it was sent off inside of: not met while it is still in it
			if ( a.activity.emerging == &b || b.activity.emerging == &a ) {
				auto& out = a.activity.emerging == &b ? a : b;
				pod::Manifold inside;
				if ( impl::generateManifold( a, b, inside, dt ) && !inside.points.empty() ) continue;
				out.activity.emerging = NULL;
			}

			pod::Manifold manifold;
			// the contacts' buffer comes from last step's manifolds of this island and goes back if the pair isn't in contact, not allocated every step
			if ( !island.spareContacts.empty() ) { manifold.points = std::move( island.spareContacts.back() ); island.spareContacts.pop_back(); }
			struct Recycle {
				pod::Island& island; pod::Manifold& manifold;
				~Recycle() { if ( manifold.points.capacity() ) { manifold.points.clear(); island.spareContacts.emplace_back( std::move( manifold.points ) ); } }
			} recycle{ island, manifold };
			// marked as ignored
			if ( ignorePairs.find( pairKey ) != ignorePairs.end() ) continue;
			if ( !offTheWorld.empty() && ( ( offTheWorld.count( &a ) && stillWorld( b ) ) || ( offTheWorld.count( &b ) && stillWorld( a ) ) ) ) continue;
			// did not collide
			if ( !impl::generateManifold( a, b, manifold, dt ) ) continue;
			// what is behind an opening one of them is in is not there for it
			if ( !open.empty() && a.portal != b.portal ) {
				impl::portalFilter( open, manifold );
				if ( manifold.points.empty() ) continue;
			}

			// narrowphase normals point from A to B (checked per shape pair), no flipping needed
			impl::computeLocalManifold( manifold );
			// retrieve accumulated impulses
			if ( limen::physics::settings.warmupSolver ) {
				auto it = limen::physics::settings.manifoldsCache.find( pairKey );
				if ( it != limen::physics::settings.manifoldsCache.end() ) impl::retrieveManifold( manifold, it->second );
			}
			// merge similar contacts from a mesh to ensure continuity
			if ( a.collider.type == pod::ShapeType::MESH || b.collider.type == pod::ShapeType::MESH ) {
				impl::mergeManifold( manifold );
			}
			// keep four most important contacts
			impl::reduceManifold( manifold );
			// no points remained, skip
			if ( manifold.points.empty() ) continue;
			// wake up bodies
			if ( a.activity.awake && !b.activity.awake ) impl::wakeBody( b );
			if ( b.activity.awake && !a.activity.awake ) impl::wakeBody( a );
			// mark as grounded
			bool isTrigger = (a.collider.category & pod::Collider::CATEGORY_TRIGGER) || (b.collider.category & pod::Collider::CATEGORY_TRIGGER);
			if ( !isTrigger ) ground( a, b, manifold, true );

			// store manifold
			manifolds.emplace_back( std::move( manifold ) );
		}
		}
		// what is in an opening meets its lining, there only for it (no broadphase, no events, nothing kept between steps): solved with the rest
		const size_t paired = manifolds.size();
		limen::stl::vector<pod::PhysicsBody> lining;
		limen::stl::vector<pod::Transform<>> liningTransforms;
		// (a list per body: each list's places stay as later ones are added)
		struct StandIns { limen::stl::vector<pod::PhysicsBody> bodies; limen::stl::vector<pod::Transform<>> transforms; };
		std::deque<StandIns> farSide;
		if ( !open.empty() ) {
			size_t in = 0;
			for ( auto index : island.indices ) in += bodies[index]->portal != 0;
			if ( in ) {
				// (their places are the manifolds' bodies: never moved by a growing vector)
				lining.resize( in * impl::PORTAL_LINING );
				liningTransforms.resize( in * impl::PORTAL_LINING );
				size_t at = 0;
				for ( auto index : island.indices ) {
					auto& body = *bodies[index];
					if ( !body.portal ) continue;
					const impl::OpenPortal* portal = NULL;
					for ( const auto& p : open ) if ( p.self.id == body.portal ) portal = &p;
					if ( !portal ) continue;
					impl::portalLining( portal->self, &lining[at], &liningTransforms[at] );
					for ( size_t k = 0; k < impl::PORTAL_LINING; ++k ) {
						auto& wall = lining[at + k];
						if ( !impl::shouldCollide( body.collider, wall.collider ) ) continue;
						pod::Manifold manifold;
						if ( !impl::generateManifold( body, wall, manifold, dt ) ) continue;
						impl::computeLocalManifold( manifold );
						impl::reduceManifold( manifold );
						if ( manifold.points.empty() ) continue;
						ground( body, wall, manifold, false );
						manifolds.emplace_back( std::move( manifold ) );
					}
					at += impl::PORTAL_LINING;
				}
				// and what is still past its partner, brought into its frame, for the part of it past the plane (only that)
				static thread_local limen::stl::vector<uint32_t> beyond;
				for ( auto index : island.indices ) {
					auto& body = *bodies[index];
					if ( !body.portal ) continue;
					const impl::OpenPortal* portal = NULL;
					for ( const auto& p : open ) if ( p.self.id == body.portal ) portal = &p;
					if ( !portal || !portal->leads ) continue;
					impl::portalBeyond( world, *portal, body, beyond );
					if ( beyond.empty() ) continue;
					auto& standIns = farSide.emplace_back();
					standIns.bodies.resize( beyond.size() );
					standIns.transforms.resize( beyond.size() );
					for ( size_t k = 0; k < beyond.size(); ++k ) {
						auto& standIn = standIns.bodies[k];
						impl::portalStandIn( *portal, *bodies[beyond[k]], standIn, standIns.transforms[k] );
						pod::Manifold manifold;
						if ( !impl::generateManifold( body, standIn, manifold, dt ) ) continue;
						impl::portalPast( portal->self, manifold, &standIn );
						if ( manifold.points.empty() ) continue;
						impl::computeLocalManifold( manifold );
						impl::reduceManifold( manifold );
						ground( body, standIn, manifold, false );
						manifolds.emplace_back( std::move( manifold ) );
					}
				}
			}
		}
		for ( auto index : island.indices ) bodies[index]->activity.settled = true;
		// pass manifolds to solver
		{ LIMEN_PROFILE_ZONE("physics: velocity solver"); impl::solveIsland( manifolds, constraints, dt ); }
		// a joint that took more than it holds breaks (its owner is woken after the step: limen::physics::constraintOf)
		for ( auto* constraint : constraints ) {
			if ( constraint->breakForce <= 0.0f && constraint->breakTorque <= 0.0f ) continue;
			float force = 0.0f, torque = 0.0f;
			limen::physics::loadOf( *constraint, dt, force, torque );
			if ( ( constraint->breakForce > 0.0f && force > constraint->breakForce ) || ( constraint->breakTorque > 0.0f && torque > constraint->breakTorque ) ) constraint->broken = true;
		}
		// do position correction
		{ LIMEN_PROFILE_ZONE("physics: position solver"); impl::solvePositions( manifolds, dt ); }
		manifolds.resize( paired );
		// cache manifold positions
		{ LIMEN_PROFILE_ZONE("physics: manifold cache"); impl::updateManifoldCache( island, previousCollisions, limen::physics::settings.manifoldsCache ); }
	});
	limen::thread::execute( tasks );
	checkStage( "the contacts and the joints (narrowphase, the velocity and position solvers)", bodies );
	stage.next("physics: events");

	{
		activeCollisions.clear();
		size_t totalActive = 0;
		size_t totalEvents = 0;
		for ( const auto& island : islands ) {
			totalActive += island.active.size();
			totalEvents += island.events.size();
		}

		activeCollisions.clear();
		activeCollisions.reserve(totalActive);
		collisionEvents.reserve(collisionEvents.size() + totalEvents);

		// touching something wakes the entities (see limen::scene::registerSleeper), a pair carried at rest below does not: nothing about it changed,
		// and a script that reads it while it rests stays awake itself (waking them every step kept every entity resting on another awake)
		auto wake = []( const pod::CollisionEvent& event ) {
			if ( event.a && event.a->object ) event.a->object->wake();
			if ( event.b && event.b->object ) event.b->object->wake();
		};
		for ( auto& island : islands ) {
			activeCollisions.insert(activeCollisions.end(), island.active.begin(), island.active.end());
			collisionEvents.insert(collisionEvents.end(), island.events.begin(), island.events.end());
			for ( auto& event : island.events ) wake( event );
			for ( auto* constraint : island.constraints ) if ( constraint->broken && constraint->owner ) constraint->owner->wake();
		}

		std::sort(activeCollisions.begin(), activeCollisions.end());

		

		auto itPrev = previousCollisions.begin();
		auto itAct = activeCollisions.begin();
		STATIC_THREAD_LOCAL(limen::stl::vector<pod::PairState>, carried);

		while ( itPrev != previousCollisions.end() ) {
			// not found this step
			if ( itAct == activeCollisions.end() || itPrev->pairKey < itAct->pairKey ) {
				if ( resting( *itPrev->a ) && resting( *itPrev->b ) ) {
					// neither body simulated (asleep or on something static): the pair stays touching, scripts read events as touching now
					carried.emplace_back( *itPrev );
					collisionEvents.emplace_back(pod::CollisionEvent{
						.state = pod::CollisionState::SUSTAIN,
						.a = itPrev->a,
						.b = itPrev->b,
						.point = itPrev->point,
						.normal = itPrev->normal,
						.impulse = 0.0f,
						.featureA = itPrev->featureA,
						.featureB = itPrev->featureB,
					});
				} else {
					// exiting
					wake( collisionEvents.emplace_back(pod::CollisionEvent{
						.state = pod::CollisionState::EXIT,
						.a = itPrev->a,
						.b = itPrev->b,
					}) );

					if ( limen::physics::settings.warmupSolver ) limen::physics::settings.manifoldsCache.erase(itPrev->pairKey);
				}
				++itPrev;
			}
			// sustained collision
			else if ( itPrev->pairKey == itAct->pairKey ) {
				++itPrev;
				++itAct;
			}
			// new collision
			else {
				++itAct;
			}
		}
		if ( !carried.empty() ) {
			activeCollisions.insert( activeCollisions.end(), carried.begin(), carried.end() );
			std::sort( activeCollisions.begin(), activeCollisions.end() );
		}
		world.eventIndex.valid = false;
		//for ( auto& event : collisionEvents ) {
		//	LIMEN_MSG_DEBUG("event: state={}, a={}, b={}, point={}, normal={}, impulse={}", (int) event.state, limen::string::toString( *event.a->object ), limen::string::toString( *event.b->object ), limen::string::toString( event.point ), limen::string::toString( event.normal ), event.impulse );
		//}

	}


	stage.next("physics: snap & unflatten");
	// snap velocities of bodies
	for ( auto* b : bodies ) impl::snapVelocity( *b, dt );
	for ( auto* b : bodies ) ::moveEnded( *b );
	checkStage( "snapping the velocities", bodies );
	// one gone past its limits wakes its entity, which tells of it (OnOutOfWorld)
	for ( auto* b : bodies ) {
		if ( !b || b->inverseMass == 0.0f || ( b->limits.x <= 0.0f && b->limits.y <= 0.0f ) ) continue;
		const auto& p = b->sim.position; const auto& v = b->velocity;
		const auto past = []( const pod::Vector3f& at, float most ) { return most > 0.0f && ( std::fabs( at.x ) >= most || std::fabs( at.y ) >= most || std::fabs( at.z ) >= most ); };
		const bool outside = past( p, b->limits.x ) || past( v, b->limits.y );
		if ( outside && !b->activity.outside && b->object ) b->object->wake();
		b->activity.outside = outside;
	}

	stage.end();
}

void limen::physics::setMass( pod::PhysicsBody& body, float mass ) {
	body.inverseMass = 1.0f / mass;
	limen::physics::updateInertia( body );
}

void limen::physics::setColliderCategory( pod::PhysicsBody& body, uint32_t category ) {
	body.collider.category = category;
}
void limen::physics::setColliderCategory( pod::PhysicsBody& body, const limen::stl::string& category ) {
	auto c = limen::string::uppercase( category );
	if ( c == "NONE" ) return limen::physics::setColliderCategory( body, pod::Collider::CATEGORY_NONE );
	if ( c == "STATIC" ) return limen::physics::setColliderCategory( body, pod::Collider::CATEGORY_STATIC );
	if ( c == "DYNAMIC" ) return limen::physics::setColliderCategory( body, pod::Collider::CATEGORY_DYNAMIC );
	if ( c == "PLAYER" ) return limen::physics::setColliderCategory( body, pod::Collider::CATEGORY_PLAYER );
	if ( c == "NPC" ) return limen::physics::setColliderCategory( body, pod::Collider::CATEGORY_NPC );
	if ( c == "TRIGGER" ) return limen::physics::setColliderCategory( body, pod::Collider::CATEGORY_TRIGGER );
	if ( c == "PROJECTILE" ) return limen::physics::setColliderCategory( body, pod::Collider::CATEGORY_PROJECTILE );
	if ( c == "INTERACTABLE" ) return limen::physics::setColliderCategory( body, pod::Collider::CATEGORY_INTERACTABLE );
	if ( c == "CHARACTER" ) return limen::physics::setColliderCategory( body, pod::Collider::CATEGORY_CHARACTER );
	if ( c == "CLIP" ) return limen::physics::setColliderCategory( body, pod::Collider::CATEGORY_CLIP );
	if ( c == "LOOT" ) return limen::physics::setColliderCategory( body, pod::Collider::CATEGORY_LOOT );
	if ( c == "GRATE" ) return limen::physics::setColliderCategory( body, pod::Collider::CATEGORY_GRATE );
	if ( c == "ALL" ) return limen::physics::setColliderCategory( body, pod::Collider::CATEGORY_ALL );
}
void limen::physics::setColliderMask( pod::PhysicsBody& body, uint32_t mask ) {
	body.collider.mask = mask;
}
void limen::physics::setColliderGroup( pod::PhysicsBody& body, uint32_t group, uint32_t index, uint64_t ignores ) {
	body.collider.group = group;
	body.collider.groupIndex = index & 63;
	body.collider.groupIgnores = ignores;
}
void limen::physics::setColliderMask( pod::PhysicsBody& body, const limen::stl::string& mask ) {
	auto m = limen::string::uppercase( mask );
	if ( m == "NONE" ) return limen::physics::setColliderMask( body, pod::Collider::MASK_NONE );
	if ( m == "STATIC" ) return limen::physics::setColliderMask( body, pod::Collider::MASK_STATIC );
	if ( m == "DYNAMIC" ) return limen::physics::setColliderMask( body, pod::Collider::MASK_DYNAMIC );
	if ( m == "PLAYER" ) return limen::physics::setColliderMask( body, pod::Collider::MASK_PLAYER );
	if ( m == "NPC" ) return limen::physics::setColliderMask( body, pod::Collider::MASK_NPC );
	if ( m == "TRIGGER" ) return limen::physics::setColliderMask( body, pod::Collider::MASK_TRIGGER );
	if ( m == "PROJECTILE" ) return limen::physics::setColliderMask( body, pod::Collider::MASK_PROJECTILE );
	if ( m == "CHARACTER" ) return limen::physics::setColliderMask( body, pod::Collider::MASK_CHARACTER );
	if ( m == "CLIP" ) return limen::physics::setColliderMask( body, pod::Collider::MASK_CLIP );
	if ( m == "PHYSICAL" ) return limen::physics::setColliderMask( body, pod::Collider::MASK_PHYSICAL );
	if ( m == "SHOT" ) return limen::physics::setColliderMask( body, pod::Collider::MASK_SHOT );
	if ( m == "ALL" ) return limen::physics::setColliderMask( body, pod::Collider::MASK_ALL );
}
void limen::physics::setGravity( pod::PhysicsBody& body, const pod::Vector3f& gravity ) {
	const auto was = limen::physics::getGravity( body );
	body.gravity = gravity;
	// (one asleep that now falls another way has to move)
	if ( body.inverseMass != 0.0f && body.world && !( was == limen::physics::getGravity( body ) ) ) ::activate( body );
}
pod::Vector3f limen::physics::getGravity( pod::PhysicsBody& body ) {
	return limen::vector::isValid( body.gravity ) ? body.gravity : ( body.world ? body.world->gravity : pod::Vector3f{} );
}

void limen::physics::update( pod::PhysicsBody& body ) {
	body.bounds = impl::computeAABB( body );
	limen::physics::updateInertia( body );

	if ( !body.world ) return; // destroyed
	if ( body.inverseMass == 0.0f ) {
		body.world->staticBvh.dirty = true;
	} else {
		body.world->dynamicBvh.dirty = true;
	}
}
void limen::physics::updateInertia( pod::PhysicsBody& body ) {
	if ( body.inverseMass == 0.0f ) {
		body.inverseInertiaTensor = { 0.0f, 0.0f, 0.0f };
		return;
	}

	float mass = 1.0f / body.inverseMass;
	pod::Vector3f inertiaTensor = {};
	// of the shape as big as its scale makes it (pod::Collider)
	const auto scale = impl::getTransform( body ).scale;
	switch ( body.collider.type ) {
		case pod::ShapeType::AABB: {
			pod::Vector3f dims = (body.collider.aabb.max - body.collider.aabb.min) * limen::vector::abs( scale );
			pod::Vector3f dimsSq = dims * dims;
			inertiaTensor = pod::Vector3f{ dimsSq.y + dimsSq.z, dimsSq.x + dimsSq.z, dimsSq.x + dimsSq.y } * (mass / 12.0f);
			inertiaTensor = limen::vector::max( inertiaTensor, { EPS, EPS, EPS } );
			body.inverseInertiaTensor = 1.0f / inertiaTensor;
		} break;
		case pod::ShapeType::OBB: {
			pod::Vector3f dims = impl::scaledObb( body.collider.obb, scale ).extent * 2.0f;
			pod::Vector3f dimsSq = dims * dims;
			inertiaTensor = pod::Vector3f{ dimsSq.y + dimsSq.z, dimsSq.x + dimsSq.z, dimsSq.x + dimsSq.y } * (mass / 12.0f);
			inertiaTensor = limen::vector::max( inertiaTensor, { EPS, EPS, EPS } );
			body.inverseInertiaTensor = 1.0f / inertiaTensor;
		} break;
		case pod::ShapeType::SPHERE: {
			const float radius = impl::scaledRadius( body.collider.sphere.radius, scale );
			float I = 0.4f * mass * radius * radius;
			float invI = 1.0f / I;
			inertiaTensor = { I, I, I };
			body.inverseInertiaTensor = { invI, invI, invI };
		} break;
		case pod::ShapeType::CAPSULE: {
			float r = impl::scaledRadius( body.collider.capsule.radius, scale );
			float h = limen::vector::norm( body.collider.capsule.up * scale ) * 2.0f; // full cyl height

			float Ixx = 0.25f * mass * r * r + (1.0f/12.0f) * mass * h * h;
			float Iyy = 0.5f * mass * r * r;
			float Izz = Ixx;

			inertiaTensor = { Ixx, Iyy, Izz };
			body.inverseInertiaTensor = { 1.0f/Ixx, 1.0f/Iyy, 1.0f/Izz };
		} break;
		case pod::ShapeType::MESH:
		case pod::ShapeType::CONVEX_HULL: {
			const auto& bvh = *body.collider.mesh.bvh;

		#if 1
			// use local-space bounds (body.bounds is world-space and depends on the body's rotation), scaled as its points are (impl::apply)
			pod::Vector3f dims = (bvh.rootBounds.max - bvh.rootBounds.min) * limen::vector::abs( scale );
			pod::Vector3f dimsSq = dims * dims;
			inertiaTensor = pod::Vector3f{ dimsSq.y + dimsSq.z, dimsSq.x + dimsSq.z, dimsSq.x + dimsSq.y } * (mass / 12.0f);
			inertiaTensor = limen::vector::max( inertiaTensor, { EPS, EPS, EPS } );
			body.inverseInertiaTensor = 1.0f / inertiaTensor;
		#else
			pod::Matrix3f inertia = {};
			float totalVolume = 0.0f;

			// compute total volume
			for ( size_t i = 0; i < bvh.nodes.size(); ++i ) {
				if ( bvh.nodes[i].getCount() == 0 ) continue;
				const auto& box = bvh.bounds[i];

				auto extents = box.max - box.min;
				totalVolume += extents.x * extents.y * extents.z;
			}

			if ( totalVolume < EPS ) {
				inertiaTensor = { FLT_MAX, FLT_MAX, FLT_MAX };
				body.inverseInertiaTensor = { 0.0f, 0.0f, 0.0f };
			} else {
				// accumulate inertia
				for ( size_t i = 0; i < bvh.nodes.size(); ++i ) {
					if ( bvh.nodes[i].getCount() == 0 ) continue;
					const auto& box = bvh.bounds[i];

					auto extents = box.max - box.min;
					float mass = mass * extents.x * extents.y * extents.z / totalVolume;

					// inertia tensor of a box about its center
					float x2 = extents.x * extents.x;
					float y2 = extents.y * extents.y;
					float z2 = extents.z * extents.z;

					pod::Matrix3f Ibox;
					Ibox(0,0) = (1.0f/12.0f) * mass * (y2 + z2);
					Ibox(1,1) = (1.0f/12.0f) * mass * (x2 + z2);
					Ibox(2,2) = (1.0f/12.0f) * mass * (x2 + y2);

					// parallel axis theorem
					pod::Vector3f center = (box.min + box.max) * 0.5f;
					pod::Vector3f d = center; // relative to mesh COM (assume COM at origin for now)
					float dist2 = limen::vector::magnitude( d );

					pod::Matrix3f pat = limen::matrix::identityi<pod::Matrix3f>() * (mass * dist2);
					pat -= limen::matrix::outerProduct(d, d) * mass;

					inertia += Ibox + pat;
				}
				
				inertiaTensor = { inertia(0,0), inertia(1,1), inertia(2,2) };
				body.inverseInertiaTensor = 1.0f / inertiaTensor;
			}
		#endif
		} break;
		// to-do: add others
		default: {
		} break;
	}
}
void limen::physics::applyForce( pod::PhysicsBody& body, const pod::Vector3f& force ) {
	if ( body.inverseMass == 0.0f ) return;
	::activate( body );
	body.forceAccumulator += force;
}
void limen::physics::applyForceAtPoint( pod::PhysicsBody& body, const pod::Vector3f& force, const pod::Vector3f& point ) {
	if ( body.inverseMass == 0.0f ) return;
	::activate( body );
	// linear force
	body.forceAccumulator += force;
	// angular force
	pod::Vector3f r = point - impl::getPosition( body );
	body.torqueAccumulator += limen::vector::cross( r, force );
}
void limen::physics::applyImpulse( pod::PhysicsBody& body, const pod::Vector3f& impulse ) {
	if ( body.inverseMass == 0.0f ) return; ::activate( body );
	body.velocity += impulse * body.inverseMass;
}
void limen::physics::applyImpulseAtPoint( pod::PhysicsBody& body, const pod::Vector3f& impulse, const pod::Vector3f& point ) {
	if ( body.inverseMass == 0.0f ) return; ::activate( body );
	body.velocity += impulse * body.inverseMass;
	body.angularVelocity += limen::matrix::multiply( impl::computeWorldInverseInertia( body ), limen::vector::cross( point - impl::getPosition( body ), impulse ) );
}
void limen::physics::applyTorque( pod::PhysicsBody& body, const pod::Vector3f& torque ) {
	if ( body.inverseMass == 0.0f ) return; ::activate( body );
	body.torqueAccumulator += torque;
}
void limen::physics::driveTo( pod::PhysicsBody& body, const pod::Vector3f& position, const pod::Quaternion<>& orientation, float arrive, float speed, float turn ) {
	::activate( body );
	const uint32_t across = body.drive.active ? body.drive.across : 0, holderPasses = body.drive.holderPasses;
	body.drive = { .active = true, .position = position, .orientation = limen::quaternion::normalize( orientation ), .arrive = arrive, .speed = speed, .turn = turn, .across = across, .holderPasses = holderPasses };
}
void limen::physics::stopDriving( pod::PhysicsBody& body ) {
	body.drive.active = false;
	body.drive.across = 0;
}
void limen::physics::shift( pod::PhysicsBody& body, const pod::Vector3f& offset ) {
	auto& root = body.owner ? *body.owner : body;
	if ( !root.entityTransform ) return;
	auto& transform = *root.entityTransform;
	if ( transform.reference || !root.pose.valid ) { transform.position += offset; return; } // (adopted as a place set)
	auto& pose = root.pose;
	pose.prevPosition += offset; pose.currPosition += offset; pose.presentedPosition += offset;
	root.sim.position += offset;
	transform.position += offset;
	::activate( root );
}
void limen::physics::setVelocity( pod::PhysicsBody& body, const pod::Vector3f& v ) {
	::activate( body );
	body.velocity = v;
}
pod::Vector3f limen::physics::groundVelocity( const pod::PhysicsBody& body ) {
	// (what its last step found it on: a massless body, and that body's velocities, which are its own between steps)
	// (and what carries that: an elevator's floor its train; what moves carries it as well when it is no lighter than it: a carousel, a see-saw)
	const auto* ground = body.activity.referenceFrame;
	if ( !ground || !ground->transform || !body.transform ) return {};
	pod::Vector3f angular;
	return ::carriedAt( ground, body.transform->position, angular );
}
void limen::physics::sleep( pod::PhysicsBody& body ) {
	for ( pod::PhysicsBody* each = &body; each; each = each->next ) if ( each->inverseMass != 0.0f && !each->activity.frozen ) impl::sleepBody( *each );
}
void limen::physics::freeze( pod::PhysicsBody& body, bool frozen ) {
	for ( pod::PhysicsBody* each = &body; each; each = each->next ) {
		if ( frozen ) {
			if ( each->activity.frozen || each->inverseMass == 0.0f ) continue;
			// asleep is not enough: a body something falls on is pushed by the solver, which takes a sleeper as movable
			// a massless one is not, and is in the static BVH, both rebuilt (it leaves the dynamic one)
			each->activity.frozen = true;
			each->drive.active = false; // (where it is: nothing drives it on)
			each->activity.frozenInverseMass = each->inverseMass;
			each->inverseMass = 0.0f;
			// a massless body is awake or it is left out of what others stop against
			each->velocity = each->angularVelocity = each->forceAccumulator = each->torqueAccumulator = pod::Vector3f{};
			each->activity.awake = true;
			if ( each->world ) each->world->staticBvh.dirty = each->world->dynamicBvh.dirty = true;
		} else {
			if ( !each->activity.frozen ) continue;
			// what was done to it while frozen is only done by something that doesn't know it's frozen, so it isn't what it does otherwise
			each->activity.frozen = false;
			each->activity.settled = true; // (let move on purpose: not a body put inside something, which starts asleep where it is)
			each->inverseMass = each->activity.frozenInverseMass;
			each->velocity = each->angularVelocity = each->forceAccumulator = each->torqueAccumulator = pod::Vector3f{};
			impl::wakeBody( *each );
			// back in the dynamic BVH, or nothing static stops it (a refit only moves what it holds)
			if ( each->world ) each->world->staticBvh.dirty = each->world->dynamicBvh.dirty = true;
		}
	}
}
void limen::physics::applyVelocity( pod::PhysicsBody& body, const pod::Vector3f& v ) {
	::activate( body );
	body.velocity += v;
}
void limen::physics::setAngularVelocity( pod::PhysicsBody& body, const pod::Vector3f& v ) {
	::activate( body );
	body.angularVelocity = v;
}
void limen::physics::setAngularVelocity( pod::PhysicsBody& body, const pod::Quaternion<>& q, float dt ) {
	if ( !dt ) dt = limen::physics::time::delta;
	auto nq = limen::quaternion::normalize( q );
	// the short way around: -q is the same turn, its axis the other way (w < 0 would give an angle > PI)
	if ( nq.w < 0.0f ) nq = nq * -1.0f;
	float angle = 2.0f * std::acos( std::clamp( nq.w, 0.0f, 1.0f ) );
	float sinHalfAngle = std::sqrt( std::max( 0.0f, 1.0f - nq.w * nq.w ) );

	pod::Vector3f axis{ 0, 0, 0 };
	if ( sinHalfAngle > EPS ) {
		axis.x = nq.x / sinHalfAngle;
		axis.y = nq.y / sinHalfAngle;
		axis.z = nq.z / sinHalfAngle;
	}

	::activate( body );
	body.angularVelocity = axis * ( angle / dt );
}
void limen::physics::applyAngularVelocity( pod::PhysicsBody& body, const pod::Vector3f& v ) {
	::activate( body );
	body.angularVelocity += v;
}
void limen::physics::applyAngularVelocity( pod::PhysicsBody& body, const pod::Quaternion<>& q, float dt ) {
	if ( !dt ) dt = limen::physics::time::delta;
	auto nq = limen::quaternion::normalize( q );
	// the short way around: -q is the same turn, its axis the other way (w < 0 would give an angle > PI)
	if ( nq.w < 0.0f ) nq = nq * -1.0f;
	float angle = 2.0f * std::acos( std::clamp( nq.w, 0.0f, 1.0f ) );
	float sinHalfAngle = std::sqrt( std::max( 0.0f, 1.0f - nq.w * nq.w ) );

	pod::Vector3f axis{ 0, 0, 0 };
	if ( sinHalfAngle > EPS ) {
		axis.x = nq.x / sinHalfAngle;
		axis.y = nq.y / sinHalfAngle;
		axis.z = nq.z / sinHalfAngle;
	}

	::activate( body );
	body.angularVelocity += axis * ( angle / dt );
}
void limen::physics::applyRotation( pod::PhysicsBody& body, const pod::Quaternion<>& q ) {
	::activate( body );
	limen::transform::rotate( *body.transform, q );
	( body.owner ? body.owner : &body )->simTouched = true;
}
void limen::physics::applyRotation( pod::PhysicsBody& body, const pod::Vector3f& axis, float angle ) {
	limen::physics::applyRotation( body, limen::quaternion::axisAngle( axis, angle ) );
}
limen::physics::World& limen::physics::getWorld() {
	auto& scene = limen::scene::current();
	return scene.getComponent<limen::physics::World>();
}
const pod::CollisionEvent::events_t& limen::physics::getCollisionEvents( const limen::physics::World& world ) {
	return world.collisionEvents;
}
namespace {
	// entries of `body` in the world's event index, [first, last), valid while `index.mutex` is held
	template<typename F> void withEventsOf( const pod::PhysicsBody& body, F&& fun ) {
		const auto& world = *body.world;
		const auto& events = limen::physics::getCollisionEvents( world );
		auto& index = world.eventIndex;
		std::lock_guard<std::mutex> lock( index.mutex );
		if ( !index.valid || index.data != events.data() || index.size != events.size() ) {
			index.entries.clear();
			index.entries.reserve( events.size() * 2 );
			for ( uint32_t i = 0; i < events.size(); ++i ) {
				index.entries.emplace_back( events[i].a, i );
				if ( events[i].b != events[i].a ) index.entries.emplace_back( events[i].b, i );
			}
			std::sort( index.entries.begin(), index.entries.end() );
			index.data = events.data(); index.size = events.size(); index.valid = true;
		}
		const pod::PhysicsBody* key = &body;
		auto first = std::lower_bound( index.entries.begin(), index.entries.end(), key, []( const auto& entry, const pod::PhysicsBody* body ) { return entry.first < body; } );
		auto last = first;
		while ( last != index.entries.end() && last->first == key ) ++last;
		fun( events, first, last );
	}
}
bool limen::physics::hasCollisionEvents( const pod::PhysicsBody& body ) {
	if ( !body.world ) return false; // destroyed
	bool any = false;
	withEventsOf( body, [&]( const auto& events, auto first, auto last ) { any = first != last; } );
	return any;
}
pod::CollisionEvent::events_t limen::physics::getCollisionEvents( const pod::PhysicsBody& body ) {
	pod::CollisionEvent::events_t res;
	if ( !body.world ) return res; // destroyed
	withEventsOf( body, [&]( const auto& events, auto first, auto last ) {
		res.reserve( last - first );
		for ( ; first != last; ++first ) res.emplace_back( events[first->second] );
	});
	return res;
}
limen::stl::vector<size_t> limen::physics::getTouching( const pod::PhysicsBody& body ) {
	limen::stl::vector<size_t> res;
	if ( !body.world ) return res; // destroyed
	withEventsOf( body, [&]( const auto& events, auto first, auto last ) {
		res.reserve( last - first );
		for ( ; first != last; ++first ) {
			const auto& event = events[first->second];
			const pod::PhysicsBody* other = event.a == &body ? event.b : event.a;
			if ( other && other != &body && other->object ) res.emplace_back( other->object->uid() );
		}
	});
	return res;
}
limen::stl::string limen::physics::getCollisionMaterialName( const pod::CollisionEvent& event ) {
	// featureA belongs to body a and featureB to body b, use the one from the mesh body
	auto* mesh = event.a->collider.type == pod::ShapeType::MESH ? event.a : event.b;
	auto triID = ( mesh == event.a ) ? event.featureA : event.featureB;
	return impl::getMaterialName( *mesh, triID );
}

// body creation
pod::PhysicsBody& limen::physics::create( limen::physics::World& world, limen::Object& object, float mass, const pod::Vector3f& positionOffset, const pod::Quaternion<>& orientationOffset ) {
	auto& root = object.getComponent<pod::PhysicsBody>();
	auto isRoot = !root.world;
	auto& body = isRoot ? root : *(new pod::PhysicsBody);
	// initial initialization
	body.world = &world;
	body.object = &object;
	body.entityTransform = &object.getComponent<pod::Transform<>>();
	body.owner = isRoot ? &body : &root;
	body.transform = &root.sim;
	if ( isRoot ) { body.sim = limen::transform::flatten( *body.entityTransform ); body.sim.reference = NULL; }
	body.offsetPosition = positionOffset;
	body.offsetOrientation = orientationOffset;
	body.inverseMass = mass == 0.0f ? 0.0f : 1.0f / mass;
	body.collider.type = {};

	// append next in chain
	int children = 0;
	if ( !isRoot ) {
		auto* current = &root;
		while ( current->next ) {
			++children;
			current = current->next;
		}
		current->next = &body;
	}

	if ( body.inverseMass == 0.0f ) {
		limen::physics::setColliderCategory(body, "STATIC");
		limen::physics::setColliderMask(body, "STATIC");
		world.staticBvh.dirty = true; // mark as dirty
	} else {
		limen::physics::setColliderCategory(body, "DYNAMIC");
		limen::physics::setColliderMask(body, "DYNAMIC");
		world.dynamicBvh.dirty = true; // mark as dirty
	}

	// insert into world if not already inserted
	{
		std::unique_lock<std::mutex> lock( ::worldMutex, std::try_to_lock );
		if ( lock.owns_lock() ) {
			insertBody( world, body );
		} else {
			std::lock_guard<std::mutex> pendingLock( ::pendingMutex );
			pendingBodies.emplace_back( &world, &body );
		}
	}

	return body;
}

pod::PhysicsBody& limen::physics::create( limen::Object& object, float mass, const pod::Vector3f& positionOffset, const pod::Quaternion<>& orientationOffset ) {
	return create( getWorld(), object, mass, positionOffset, orientationOffset );
}

void limen::physics::destroy( limen::Object& object ) {
	if ( !object.hasComponent<pod::PhysicsBody>() ) return;
	std::lock_guard<std::mutex> lock( ::worldMutex );
	{
		std::lock_guard<std::mutex> pendingLock( ::pendingMutex );
		pendingReleases.erase( std::remove( pendingReleases.begin(), pendingReleases.end(), &object ), pendingReleases.end() );
	}
	destroyChain( object );
}
void limen::physics::destroy( pod::PhysicsBody& body ) {
	if ( !body.world ) return;
	std::lock_guard<std::mutex> lock( ::worldMutex );
	detach( body );
	freeCollider( body );
	body.world = NULL;
}
bool limen::physics::references( const limen::physics::World& world, const limen::Mesh& mesh, bool* unknown ) {
	std::unique_lock<std::mutex> lock( ::worldMutex, std::try_to_lock );
	if ( !lock.owns_lock() ) {
		if ( unknown ) *unknown = true;
		return true;
	}
	const auto uses = [&]( const pod::PhysicsBody* body ) {
		return body && ( body->collider.type == pod::ShapeType::MESH || body->collider.type == pod::ShapeType::CONVEX_HULL ) && body->collider.mesh.mesh == &mesh;
	};
	for ( auto* body : world.bodies ) if ( uses( body ) ) return true;
	std::lock_guard<std::mutex> pendingLock( ::pendingMutex );
	for ( auto& pair : pendingBodies ) if ( pair.first == &world && uses( pair.second ) ) return true;
	return false;
}
void limen::physics::queueDestroy( limen::Object& object ) {
	if ( !object.hasComponent<pod::PhysicsBody>() ) return;
	if ( !object.getComponent<pod::PhysicsBody>().world ) return;
	std::lock_guard<std::mutex> pendingLock( ::pendingMutex );
	if ( std::find( pendingReleases.begin(), pendingReleases.end(), &object ) == pendingReleases.end() ) pendingReleases.emplace_back( &object );
}

