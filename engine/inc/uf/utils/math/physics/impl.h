#pragma once

#include <uf/config.h>
#include <uf/utils/time/time.h>
#include <uf/utils/math/quant.h>

#include "structs.h"
#include "narrowphase.h"
#include "constraints.h"

namespace uf {
	namespace physics {
		void UF_API initialize();
		void UF_API initialize( uf::Object& );
		void UF_API initialize( uf::physics::World& );
		
		// frame loop calls tick() at the start; with settings.async steps run between dispatch() and join()
		void UF_API tick();
		void UF_API tick( uf::Object& );
		void UF_API dispatch();
		void UF_API join();

		void UF_API tick( float );
		void UF_API tick( uf::Object&, float );
		void UF_API tick( uf::physics::World&, float );

		void UF_API terminate();
		void UF_API terminate( uf::Object& );
		void UF_API terminate( uf::physics::World& );

		void UF_API sync( uf::physics::World& );
		void UF_API present( uf::physics::World& );
		void UF_API step( uf::physics::World&, float dt );
		void UF_API substep( uf::physics::World&, float dt, int substeps );

		void UF_API setMass( pod::PhysicsBody& body, float mass = 0.0f );
		void UF_API setColliderCategory( pod::PhysicsBody&, uint32_t category = pod::Collider::CATEGORY_ALL );
		void UF_API setColliderCategory( pod::PhysicsBody&, const uf::stl::string& );
		void UF_API setColliderMask( pod::PhysicsBody&, uint32_t mask = pod::Collider::MASK_ALL );
		void UF_API setColliderMask( pod::PhysicsBody&, const uf::stl::string& );
		void UF_API setColliderGroup( pod::PhysicsBody&, uint32_t group, uint32_t index, uint64_t ignores = 0 );
		void UF_API setGravity( pod::PhysicsBody&, const pod::Vector3f& = { NAN, NAN, NAN } );
		pod::Vector3f UF_API getGravity( pod::PhysicsBody& );

		void UF_API update( pod::PhysicsBody& body );
		void UF_API updateInertia( pod::PhysicsBody& body );

		uint32_t UF_API addMedium( uf::physics::World&, const pod::Medium& );
		uint32_t UF_API addMedium( uf::Object&, pod::Medium );
		void UF_API removeMedium( uf::physics::World&, uint32_t id );
		void UF_API removeMedia( uf::physics::World&, const void* owner );
		void UF_API removeMedia( uf::Object& );
		// the nearest ladder a body could grab, by box distance under `reach` and feet from half a metre under to a metre and a half over, copied to `out`
		bool UF_API findLadder( const pod::PhysicsBody&, float reach, pod::Medium& out );
		// water a point is under (or over by less than `above`) copied into `out`, false in air
		bool UF_API waterAt( const uf::physics::World&, const pod::Vector3f& point, pod::Medium& out, float above = 0.0f );
		float UF_API volume( const pod::PhysicsBody& body );

		void UF_API applyForce( pod::PhysicsBody& body, const pod::Vector3f& force );
		void UF_API applyForceAtPoint( pod::PhysicsBody& body, const pod::Vector3f& force, const pod::Vector3f& point );
		void UF_API applyImpulse( pod::PhysicsBody& body, const pod::Vector3f& impulse );
		void UF_API applyTorque( pod::PhysicsBody& body, const pod::Vector3f& torque );

		// frozen body: not simulated, nothing wakes it, others stop against it
		void UF_API freeze( pod::PhysicsBody& body, bool frozen = true );

		// whether a body has this mesh for a collider; unknown while a step runs, it doesn't wait
		bool UF_API references( const uf::physics::World& world, const uf::Mesh& mesh, bool* unknown = NULL );

		void UF_API setVelocity( pod::PhysicsBody& body, const pod::Vector3f& velocity );
		void UF_API applyVelocity( pod::PhysicsBody& body, const pod::Vector3f& velocity );
		// the velocity of what it stands on where it stands (a massless body its velocities move: a lift, a train, a door), none on what is still: what a
		// controller that sets its own velocity goes on top of, so what it stands on carries it
		pod::Vector3f UF_API groundVelocity( const pod::PhysicsBody& body );

		void UF_API setAngularVelocity( pod::PhysicsBody& body, const pod::Vector3f& velocity );
		void UF_API setAngularVelocity( pod::PhysicsBody& body, const pod::Quaternion<>& q, float dt = 0 );
		void UF_API applyAngularVelocity( pod::PhysicsBody& body, const pod::Vector3f& velocity );
		void UF_API applyAngularVelocity( pod::PhysicsBody& body, const pod::Quaternion<>& q, float dt = 0 );

		void UF_API applyRotation( pod::PhysicsBody& body, const pod::Quaternion<>& q );
		void UF_API applyRotation( pod::PhysicsBody& body, const pod::Vector3f& axis, float angle );

		uf::physics::World& UF_API getWorld();
		const pod::CollisionEvent::events_t& UF_API getCollisionEvents( const uf::physics::World& world );
		pod::CollisionEvent::events_t UF_API getCollisionEvents( const pod::PhysicsBody& body );
		uf::stl::vector<size_t> UF_API getTouching( const pod::PhysicsBody& body );
		bool UF_API hasCollisionEvents( const pod::PhysicsBody& body );
		uf::stl::string UF_API getCollisionMaterialName( const pod::CollisionEvent& event );

		pod::PhysicsBody& UF_API create( uf::Object&, float mass = 0.0f, const pod::Vector3f& = {}, const pod::Quaternion<>& = {0,0,0,1} );
		pod::PhysicsBody& UF_API create( uf::physics::World&, uf::Object&, float mass = 0.0f, const pod::Vector3f& = {}, const pod::Quaternion<>& = {0,0,0,1} );
		void UF_API destroy( uf::Object& );
		void UF_API destroy( pod::PhysicsBody& );
		void UF_API queueDestroy( uf::Object& );
	}
}