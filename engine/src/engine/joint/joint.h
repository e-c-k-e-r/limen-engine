#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>

namespace limen { namespace record { class Writer; class Reader; } namespace physics { class World; } }

// two bodies held together by a joint of the physics', each by name (none: the world, where the joint is), made where they are once both
// are in the world and again where it held them when either body is rebuilt; broken by too much load or by I/O, turned off and on, its motor
// set by I/O (Source's phys_ballsocket, phys_hinge, phys_slideconstraint, phys_constraint, phys_lengthconstraint, phys_spring,
// phys_ragdollconstraint, phys_motor). Ticks only as it is told something or a body of its changes
namespace limen {
	namespace JointBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		enum Type : uint8_t { BALL, HINGE, SLIDER, WELD, LENGTH, SPRING, RAGDOLL, MOTOR, APART };
		LIMEN_BEHAVIOR_DEFINE_STATE(
			uint8_t kind = BALL; // Type
			limen::stl::string a = "", b = ""; // a motor turns `a`
			// (places and axes in the space its own place is in: its parent's)
			pod::Vector3f axis = { 0, 1, 0 }; // a hinge's, a slider's, a motor's
			pod::Vector3f to = { NAN, NAN, NAN }; // a length's or a spring's end on b; unset: where the joint is
			float length = NAN; // a length's or a spring's: unset, as far apart as its ends are
			bool rigid = false; // a length: a rod, else it only pulls
			float min = NAN, max = NAN; // a slider's ends along its axis from the joint's place, metres (what it holds starts between); unset: none
			pod::Vector3f lower = {}, upper = {}; // a ragdoll's: radians about each axis
			float stiffness = 0.0f, damping = 0.0f; // a spring's
			float friction = 0.0f; // a hinge's or a slider's grip on its turn or slide, N m or N
			float speed = 0.0f; // its motor's: degrees/s, a slider's units/s (0: none, but a motor)
			float units = 1.0f; // a slider's metres per unit of speed
			float torque = 0.0f, spinup = 0.0f; // its motor's strength, N m or N; unset: reaches its speed in `spinup` seconds, else at once
			float breakForce = 0.0f, breakTorque = 0.0f; // N, N m; 0: never
			limen::stl::string breakSound = "";
			bool collide = true; // what it holds still meet
			bool on = true;
			bool broken = false;
			// runtime: its places in a's own space (a world joint's: the world), once it was made, so it is made again where it held them
			struct { bool framed = false; pod::Vector3f point = {}, axis = { 0, 1, 0 }, to = {}; uint32_t tries = 0; limen::physics::World* world = NULL; } run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		bool LIMEN_API made( limen::Object& ); // it holds them now
	}
}
