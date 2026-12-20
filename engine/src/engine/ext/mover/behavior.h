#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/property/property.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/math/quaternion.h>

#include <functional>

namespace uf { namespace record { class Writer; class Reader; } }

// what moves between two poses, turns, is pressed or is turned off and on: doors, lifts, buttons, fans, walls that come and go (a Source map's func_door,
// a Dark mission's RotDoor, a town's). Their importers say them as these; nothing after reads a game's keys
namespace ext {
	// a brush or a model between two poses, sliding along `direction` or turning about `axis` (in its parent's space, its origin the hinge): `position` is
	// where it is, 0 shut and 1 open, the pose at 0 is the one it is created at less its position's share of the way. It ticks while it moves (its body by
	// its velocity or by applyRotation, as it measures where it is) and sleeps at rest; what it is told wakes it. Its wait's return is an input it sends
	// itself (Close, with a generation: one gone stale by another move is dropped)
	namespace MoverBehavior {
		enum class Mode : uint8_t { SLIDE, ROTATE };
		enum class Swing : uint8_t { FIXED, AWAY };
		enum class State : uint8_t { SHUT, OPENING, OPEN, CLOSING, HELD };
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			Mode mode = Mode::SLIDE;
			pod::Vector3f direction = { 0, 1, 0 };
			float distance = 0.0f; // metres (0: its body's size along `direction` less `lip`, once it has one)
			float lip = 0.0f;
			pod::Vector3f axis = { 0, 1, 0 };
			float angle = 90.0f; // degrees (less than 0: the other way)
			float speed = 2.5f; // metres a second
			float turnSpeed = 90.0f; // degrees a second
			float position = 0.0f; // where it starts, and where it is
			float wait = -1.0f; // seconds open before it goes back (less than 0: it stays)
			bool use = false; // a use toggles it
			bool touch = false; // the player's touch opens it
			bool npcs = true; // nav agents open it
			Swing swing = Swing::FIXED;
			bool locked = false;
			float blockDamage = 0.0f; // health a second, to what is in its way
			bool forceClosed = false; // in the way: it keeps going
			float units = 1.0f; // metres per unit of SetSpeed's value
			struct { uf::stl::string opening, open, closing, closed, locked, unlocked; } sounds; // SoundRefs; `{state}` and `{old}` are the states' names
			bool loopSound = false;

			// what it is doing (not properties)
			struct {
				State state = State::SHUT;
				float goal = 0.0f; // where it goes
				float sign = 1.0f; // which way it turns this time (a swing away)
				float turned = 0.0f; // the angle it has, degrees (what it measures is unwrapped by it)
				pod::Vector3f from = {}; pod::Quaternion<> facing = { 0, 0, 0, 1 }; // its pose as it was created
				float began = 0.0f; // its position then
				pod::Vector3f base = {}; pod::Quaternion<> baseFacing = { 0, 0, 0, 1 }; // its pose at 0
				bool based = false;
				uint32_t generation = 0; // (of its moves: a wait's return of another is dropped)
				double returnAt = -1.0; // when its wait ends (the I/O clock)
				float stalled = 0.0f, last = -1.0f; // how long it has moved less than it asked, where it was
				bool blocked = false;
				double lockedAt = -1.0; // (a locked touch is told once a second)
				size_t activator = 0;
				uf::stl::string sound, sounding; // the file of what plays as it moves, what that resolved to
				const char* was = "Closed"; // the state it was in (Dark's OldOpenState)
				std::function<void( uf::Object&, State )> arrived; // told when it is at an end or held there (a Button of it)
			} run;

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		// its motion for a step of `dt` seconds: where it is measured, a step toward its goal asked of its body (or its transform)
		void advance( uf::Object&, float dt );
		// toward a place (0 shut .. 1 open), by `activator`: Open and Close are 1 and 0
		void toward( uf::Object&, float goal, size_t activator = 0 );
		// there at once
		void place( uf::Object&, float position );
		// where it is (0 .. 1), measured from its pose
		float measured( uf::Object& );
		// which way a turn about `axis` takes its centre away from `at` (+1 or -1), the hinge at `hinge`
		float swingAway( const pod::Vector3f& axis, const pod::Vector3f& hinge, const pod::Vector3f& centre, const pod::Vector3f& at );
		// a SoundRef with its states' names filled in
		uf::stl::string said( const uf::stl::string& ref, const char* state, const char* was );
	}

	// a pressed thing: by a use, a touch (through its Mover) or an input. Momentary: back out after `wait`; toggle: in until pressed again. Its motion is a
	// Mover of its entity (Open in, Close out), or none (in and out at once). It signals on at a press (toggle: off at the second)
	namespace ButtonBehavior {
		enum class Mode : uint8_t { MOMENTARY, TOGGLE };
		enum class State : uint8_t { OUT, PRESSING, IN, RETURNING };
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			Mode mode = Mode::MOMENTARY;
			float wait = 1.0f; // seconds in before it comes out (less than 0: it stays)
			bool use = true;
			bool touch = false;
			bool damage = false;
			bool locked = false;
			struct { uf::stl::string press, locked, unlocked; } sounds;

			struct {
				State state = State::OUT;
				uint32_t generation = 0;
				double returnAt = -1.0;
				size_t activator = 0;
			} run;

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		// what a press does (the inputs', a use's, a touch's)
		void press( uf::Object&, size_t activator = 0 );
		void pressIn( uf::Object&, size_t activator = 0 );
		void pressOut( uf::Object&, size_t activator = 0 );
	}

	// a brush that spins about its origin: its share of `speed` goes toward its target (1 on, 0 off) over `spinUp` seconds; it sleeps at 0
	namespace RotatorBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			pod::Vector3f axis = { 0, 1, 0 };
			float speed = 100.0f; // degrees a second, the most
			bool on = false;
			bool reverse = false;
			float spinUp = 0.0f; // seconds to its speed and back
			float blockDamage = 0.0f;
			uf::stl::string sound; // a SoundRef, looped while it turns

			struct {
				float share = 0.0f, target = 0.0f, way = 1.0f;
				uf::stl::string sound;
				bool started = false;
			} run;

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		void advance( uf::Object&, float dt );
	}

	// a brush that is turned off and on: off is not drawn and not solid (solidity: never is never solid, always is solid while off too)
	namespace BrushBehavior {
		enum class Solidity : uint8_t { NORMAL, NEVER, ALWAYS };
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			bool enabled = true;
			Solidity solidity = Solidity::NORMAL;

			struct {
				int8_t shown = -1, solid = -1; // what is applied (-1: nothing yet)
				uint32_t category = 0; // its body's own
			} run;

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
	}
}
