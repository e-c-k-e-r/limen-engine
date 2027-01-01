#pragma once

#include <limen/config.h>
#include <limen/utils/time/time.h>
#include <limen/utils/math/quant.h>

#include "structs.h"
#include "narrowphase.h"
#include "constraints.h"

namespace limen {
	namespace physics {
		void LIMEN_API initialize();
		void LIMEN_API initialize( limen::Object& );
		void LIMEN_API initialize( limen::physics::World& );
		
		// frame loop calls tick() at the start (the clocks), dispatch() after the entities' tick (the steps; with settings.async they run between it
		// and join())
		void LIMEN_API tick();
		void LIMEN_API tick( limen::Object& );
		void LIMEN_API dispatch();
		void LIMEN_API join();

		void LIMEN_API tick( float );
		void LIMEN_API tick( limen::Object&, float );
		void LIMEN_API tick( limen::physics::World&, float );

		void LIMEN_API terminate();
		void LIMEN_API terminate( limen::Object& );
		void LIMEN_API terminate( limen::physics::World& );

		void LIMEN_API sync( limen::physics::World& );
		// the world's queries made current without a step (a paused simulation takes none): pending bodies adopted and let go, and the BVHs bodies
		// joined or left rebuilt. A ray cast between a body's release and the next sync would test what it held (a released graph's mesh)
		void LIMEN_API refresh( limen::physics::World& );
		void LIMEN_API present( limen::physics::World& );
		void LIMEN_API step( limen::physics::World&, float dt );
		void LIMEN_API substep( limen::physics::World&, float dt, int substeps );

		void LIMEN_API setMass( pod::PhysicsBody& body, float mass = 0.0f );
		void LIMEN_API setColliderCategory( pod::PhysicsBody&, uint32_t category = pod::Collider::CATEGORY_ALL );
		void LIMEN_API setColliderCategory( pod::PhysicsBody&, const limen::stl::string& );
		void LIMEN_API setColliderMask( pod::PhysicsBody&, uint32_t mask = pod::Collider::MASK_ALL );
		void LIMEN_API setColliderMask( pod::PhysicsBody&, const limen::stl::string& );
		void LIMEN_API setColliderGroup( pod::PhysicsBody&, uint32_t group, uint32_t index, uint64_t ignores = 0 );
		void LIMEN_API setGravity( pod::PhysicsBody&, const pod::Vector3f& = { NAN, NAN, NAN } );
		pod::Vector3f LIMEN_API getGravity( pod::PhysicsBody& );

		void LIMEN_API update( pod::PhysicsBody& body );
		void LIMEN_API updateInertia( pod::PhysicsBody& body );

		uint32_t LIMEN_API addMedium( limen::physics::World&, const pod::Medium& );
		uint32_t LIMEN_API addMedium( limen::Object&, pod::Medium );
		void LIMEN_API removeMedium( limen::physics::World&, uint32_t id );
		void LIMEN_API removeMedia( limen::physics::World&, const void* owner );
		void LIMEN_API removeMedia( limen::Object& );
		// the nearest ladder a body could grab, by box distance under `reach` and feet from half a metre under to a metre and a half over, copied to `out`
		bool LIMEN_API findLadder( const pod::PhysicsBody&, float reach, pod::Medium& out );
		bool LIMEN_API mediumOf( const limen::physics::World&, uint32_t id, pod::Medium& out ); // the one of this id
		// water a point is under (or over by less than `above`) copied into `out`, false in air
		bool LIMEN_API waterAt( const limen::physics::World&, const pod::Vector3f& point, pod::Medium& out, float above = 0.0f );
		float LIMEN_API volume( const pod::PhysicsBody& body );

		// portals (pod::Portal): added for an id; set again by it (where it is, its partner); removed by it or by their owner
		uint32_t LIMEN_API addPortal( limen::physics::World&, const pod::Portal& );
		bool LIMEN_API setPortal( limen::physics::World&, const pod::Portal& ); // false: no portal of its id
		void LIMEN_API removePortal( limen::physics::World&, uint32_t id );
		void LIMEN_API removePortals( limen::physics::World&, const void* owner );
		bool LIMEN_API getPortal( const limen::physics::World&, uint32_t id, pod::Portal& out );
		limen::stl::vector<pod::Portal> LIMEN_API getPortals( const limen::physics::World& );
		// who passed portals since this was last asked (the steps keep them until then)
		limen::stl::vector<pod::PortalPass> LIMEN_API takePortalPasses( limen::physics::World& );
		// who is halfway through a portal (as of the last step): its uid, the opening it is in, the partner it leads to
		limen::stl::vector<pod::PortalPass> LIMEN_API getPortalOccupants( const limen::physics::World& );
		// where a body held from an eye is to be held (a gun's drive): `want` (a place) and `turn` as the eye wants them, carried through the portals the way
		// from the eye to `want` goes into, when the body is nearer there than here (it went through; Portal's held object on the far side), and held
		// across the portal its holder (if given) or it went through without the other, until one goes back (drive.across)
		void LIMEN_API heldThrough( pod::PhysicsBody& body, const pod::PhysicsBody* holder, const pod::Vector3f& eye, pod::Vector3f& want, pod::Quaternion<>& turn );
		// what passing `from` into `to` does to a place, a turn or a direction: from's frame undone, half a turn about its up, into to's
		pod::Transform<> LIMEN_API through( const pod::Portal& from, const pod::Portal& to );

		void LIMEN_API applyForce( pod::PhysicsBody& body, const pod::Vector3f& force );
		void LIMEN_API applyForceAtPoint( pod::PhysicsBody& body, const pod::Vector3f& force, const pod::Vector3f& point );
		void LIMEN_API applyImpulse( pod::PhysicsBody& body, const pod::Vector3f& impulse );
		void LIMEN_API applyImpulseAtPoint( pod::PhysicsBody& body, const pod::Vector3f& impulse, const pod::Vector3f& point ); // turns it too, about its centre of mass
		void LIMEN_API applyTorque( pod::PhysicsBody& body, const pod::Vector3f& torque );

		// frozen body: not simulated, nothing wakes it, others stop against it
		void LIMEN_API freeze( pod::PhysicsBody& body, bool frozen = true );
		// asleep where it is, still, until something that moves touches it or it is pushed (Source's Start Asleep: a painting on a wall)
		void LIMEN_API sleep( pod::PhysicsBody& body );

		// whether a body has this mesh for a collider; unknown while a step runs, it doesn't wait
		bool LIMEN_API references( const limen::physics::World& world, const limen::Mesh& mesh, bool* unknown = NULL );

		// moved by `offset` (the world's) with what its steps and its presentation had of it, so where it is shown goes on from there without a
		// teleport's frame still (a demo's play putting its player back); one under another (a parent's) is set where it is instead
		void LIMEN_API shift( pod::PhysicsBody& body, const pod::Vector3f& offset );
		void LIMEN_API setVelocity( pod::PhysicsBody& body, const pod::Vector3f& velocity );
		void LIMEN_API applyVelocity( pod::PhysicsBody& body, const pod::Vector3f& velocity );
		// the velocity of what it stands on where it stands (a massless body its velocities move: a lift, a train, a door, and what carries that; what moves
		// and is no lighter than it: a carousel), none on what is still: what a controller that sets its own velocity goes on top of, so what it stands on carries it
		pod::Vector3f LIMEN_API groundVelocity( const pod::PhysicsBody& body );

		void LIMEN_API setAngularVelocity( pod::PhysicsBody& body, const pod::Vector3f& velocity );
		void LIMEN_API setAngularVelocity( pod::PhysicsBody& body, const pod::Quaternion<>& q, float dt = 0 );
		void LIMEN_API applyAngularVelocity( pod::PhysicsBody& body, const pod::Vector3f& velocity );
		void LIMEN_API applyAngularVelocity( pod::PhysicsBody& body, const pod::Quaternion<>& q, float dt = 0 );

		// driven to a pose (its transform's, world space) from the next step on: see pod::PhysicsBody::Drive; given again each frame as what holds it moves
		void LIMEN_API driveTo( pod::PhysicsBody& body, const pod::Vector3f& position, const pod::Quaternion<>& orientation, float arrive = 0.0f, float speed = 0.0f, float turn = 0.0f );
		// let go: it moves as it would from where it is, with the velocities the drive left it
		void LIMEN_API stopDriving( pod::PhysicsBody& body );

		void LIMEN_API applyRotation( pod::PhysicsBody& body, const pod::Quaternion<>& q );
		void LIMEN_API applyRotation( pod::PhysicsBody& body, const pod::Vector3f& axis, float angle );

		limen::physics::World& LIMEN_API getWorld();
		const pod::CollisionEvent::events_t& LIMEN_API getCollisionEvents( const limen::physics::World& world );
		pod::CollisionEvent::events_t LIMEN_API getCollisionEvents( const pod::PhysicsBody& body );
		limen::stl::vector<size_t> LIMEN_API getTouching( const pod::PhysicsBody& body );
		bool LIMEN_API hasCollisionEvents( const pod::PhysicsBody& body );
		limen::stl::string LIMEN_API getCollisionMaterialName( const pod::CollisionEvent& event );

		pod::PhysicsBody& LIMEN_API create( limen::Object&, float mass = 0.0f, const pod::Vector3f& = {}, const pod::Quaternion<>& = {0,0,0,1} );
		pod::PhysicsBody& LIMEN_API create( limen::physics::World&, limen::Object&, float mass = 0.0f, const pod::Vector3f& = {}, const pod::Quaternion<>& = {0,0,0,1} );
		void LIMEN_API destroy( limen::Object& );
		void LIMEN_API destroy( pod::PhysicsBody& );
		void LIMEN_API queueDestroy( limen::Object& );
	}
}