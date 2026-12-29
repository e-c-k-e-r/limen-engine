#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/math/quaternion.h>

#include <functional>

namespace limen { namespace record { class Writer; class Reader; } }

// doors, lifts, buttons, fans, toggled brushes; Source's func_door, Dark's RotDoor, the town's
// importers map game keys onto these; nothing reads a game's keys afterwards
namespace limen {
	// a brush or model between two poses, sliding along `direction` or turning about `axis`, both in parent space with the origin as hinge
	// position: 0 shut, 1 open; the pose at 0 is the creation pose less its position's share of the way
	// ticks while moving, sleeps at rest, woken by input; the wait's return is a Close sent to itself, tagged with a generation so a stale one is dropped
	namespace MoverBehavior {
		enum class Mode : uint8_t { SLIDE, ROTATE };
		enum class Swing : uint8_t { FIXED, AWAY };
		enum class Phase : uint8_t { SHUT, OPENING, OPEN, CLOSING, HELD };
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			Mode mode = Mode::SLIDE;
			pod::Vector3f direction = { 0, 1, 0 };
			float distance = 0.0f; // metres; 0: its body's extent along `direction` less `lip`
			float lip = 0.0f;
			pod::Vector3f axis = { 0, 1, 0 };
			float angle = 90.0f; // degrees, negative turns the other way
			float speed = 2.5f; // metres a second
			float turnSpeed = 90.0f; // degrees a second
			float position = 0.0f; // initial and current
			float wait = -1.0f; // seconds open before returning, < 0: stays
			bool use = false; // a use toggles it
			bool touch = false; // the player's touch opens it
			bool npcs = true; // nav agents open it
			Swing swing = Swing::FIXED;
			bool locked = false;
			float blockDamage = 0.0f; // health a second, to what is in its way
			bool forceClosed = false; // in the way: it keeps going
			float units = 1.0f; // metres per unit of SetSpeed's value
			struct { limen::stl::string opening, open, closing, closed, locked, unlocked; } sounds; // SoundRefs; `{state}` and `{old}` are the states' names
			bool loopSound = false;

			// runtime state, not properties
			struct {
				Phase state = Phase::SHUT;
				float goal = 0.0f;
				float sign = 1.0f; // this turn's direction, for a swing away
				float turned = 0.0f; // degrees, unwraps the measured angle
				pod::Vector3f from = {}; pod::Quaternion<> facing = { 0, 0, 0, 1 }; // creation pose
				float began = 0.0f; // position at creation
				pod::Vector3f base = {}; pod::Quaternion<> baseFacing = { 0, 0, 0, 1 }; // pose at 0
				bool based = false;
				uint32_t generation = 0; // of its moves: another move's wait return is dropped
				double returnAt = -1.0; // I/O clock
				float stalled = 0.0f, last = -1.0f; // seconds moving less than asked, last position
				bool blocked = false;
				double lockedAt = -1.0; // a locked touch is reported once a second
				size_t activator = 0;
				limen::stl::string sound, sounding; // moving sound's ref and its resolved file
				const char* was = "Closed"; // previous state, Dark's OldOpenState
				std::function<void( limen::Object&, Phase )> arrived; // at an end or held; its Button listens
			} run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// measures its position, then asks its body, or else its transform, for a step toward the goal
		void advance( limen::Object&, float dt );
		// goal: 0 shut .. 1 open; Open and Close are 1 and 0. `activator`: who uses or touches it (a swing away turns from the last), 0 none new
		void toward( limen::Object&, float goal, size_t activator = 0 );
		void place( limen::Object&, float position );
		// 0 .. 1, from its pose
		float measured( limen::Object& );
		// +1 or -1: the turn about `axis` through `hinge` that takes `centre` away from `at`
		float swingAway( const pod::Vector3f& axis, const pod::Vector3f& hinge, const pod::Vector3f& centre, const pod::Vector3f& at );
		// fills a SoundRef's {state} and {old}
		limen::stl::string soundRef( const limen::stl::string& ref, const char* state, const char* was );
	}

	// pressed by a use, a touch through its Mover, or an input; momentary returns after `wait`, toggle stays in until pressed again
	// moves by its entity's Mover, Open in and Close out, or instantly without one; signals on at a press, a toggle off at the second
	namespace ButtonBehavior {
		enum class Mode : uint8_t { MOMENTARY, TOGGLE };
		enum class Phase : uint8_t { OUT, PRESSING, IN, RETURNING };
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			Mode mode = Mode::MOMENTARY;
			float wait = 1.0f; // seconds in before returning, < 0: stays
			bool use = true;
			bool touch = false;
			bool damage = false;
			bool locked = false;
			struct { limen::stl::string press, locked, unlocked; } sounds;

			struct {
				Phase state = Phase::OUT;
				uint32_t generation = 0;
				double returnAt = -1.0;
				size_t activator = 0;
			} run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// shared by inputs, use and touch
		void press( limen::Object&, size_t activator = 0 );
		void pressIn( limen::Object&, size_t activator = 0 );
		void pressOut( limen::Object&, size_t activator = 0 );
	}

	// a brush spinning about its origin; its share of `speed` ramps toward 1 on or 0 off over `spinUp` seconds; sleeps at 0
	namespace RotatorBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			pod::Vector3f axis = { 0, 1, 0 };
			float speed = 100.0f; // degrees a second, at full
			bool on = false;
			bool reverse = false;
			float spinUp = 0.0f; // seconds to full speed and back
			float blockDamage = 0.0f;
			limen::stl::string sound; // SoundRef, looped while turning

			struct {
				float share = 0.0f, target = 0.0f, way = 1.0f;
				limen::stl::string sound;
				bool started = false;
			} run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		void advance( limen::Object&, float dt );
	}

	// a brush toggled off and on: off is hidden and not solid; solidity never: never solid, always: solid while off too
	namespace BrushBehavior {
		enum class Solidity : uint8_t { NORMAL, NEVER, ALWAYS };
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			bool enabled = true;
			Solidity solidity = Solidity::NORMAL;

			struct {
				int8_t shown = -1, solid = -1; // applied state, -1: none yet
				uint32_t category = 0; // its body's original collider category
			} run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
	}
}
