#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/property/property.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/math/quaternion.h>

namespace uf { namespace record { class Writer; class Reader; } }

// what goes along a path of nodes: trains, lifts, moving terrain (a Source map's func_tracktrain on its path_tracks, its func_train on its path_corners;
// a Dark mission's elevator between its TerrPts). Their importers say them as these; nothing after reads a game's keys
namespace ext {
	// a point of a path: the next one and an alternate (the targets of its links of these relations), what a follower does as it comes to it, and its
	// state (its way on, its alternate taken), which every follower on it shares. It does not tick
	namespace PathNodeBehavior {
		struct Found { uf::stl::string said; size_t uid = 0; }; // (what a link's target was found to be)
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			uf::stl::string next = "next"; // the relation of its link to the next
			uf::stl::string alternate = "alternate"; // the relation of its link to its alternate
			float speed = 0.0f; // metres a second from here on (0: unset)
			float wait = 0.0f; // seconds a follower that waits at its nodes waits here (less than 0: until it is told to go on)
			bool stop = false; // a follower stops here until it is told to go on
			bool disabled = false; // it is the end of the line
			bool alternateTaken = false; // its alternate is the way on
			bool reverseBranch = false; // its alternate is the way back, not on
			bool stopControl = false; // a train that passes it goes at its nodes' speeds from then on
			bool teleport = false; // a follower that comes to the node before it is put on it
			pod::Vector3f facing = {}; // the way a follower that faces its nodes faces here (none: along its path)

			// what it is doing (not properties)
			struct {
				bool disabled = false, alternateTaken = false; // (as it was created)
				Found next, alternate; // (what its links' targets were found to be)
			} run;

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		// the node on from it the way a follower goes (1 along its next, -1 back): its alternate where that is taken (on, or back where it reverses its
		// branch), else its next (or the one before it); none at the end
		uf::Object* nextOf( uf::Object&, int way );
		// the node before it: one whose next it is, else one whose alternate it is (not its own alternate)
		uf::Object* previousOf( uf::Object& );
		// where it is, in the world
		pod::Vector3f placeOf( uf::Object& );
		// the way a follower faces here going `way` (unit): its own facing, else toward its next that way, else from the one before (none: a node alone)
		pod::Vector3f wayOf( uf::Object&, int way );
	}

	// what goes along a path at a speed: a train on its track (facing along it, at its nodes' speeds where it is not driven), one that waits at each of its
	// corners, or a lift that goes a leg at a time (the leg its link of `target` points at, re-pointed as it goes). It is moved where it is to be, its body
	// by its velocities (what stands on it goes with it), and sleeps while it is still; what it is told wakes it
	namespace PathFollowerBehavior {
		enum class Mode : uint8_t { TRACK, CORNERS, ELEVATOR };
		enum class Facing : uint8_t { NONE, AHEAD, BLEND, EASED };
		enum class Blend : uint8_t { NONE, LINEAR, EASED };
		enum class Waiting : uint8_t { NONE, TOLD, TIMED };
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			Mode mode = Mode::TRACK;
			uf::stl::string first; // its first node (a target: a name, an ID)
			uf::stl::string target; // the relation of its link to where it goes next (a lift's: re-pointed as it goes; none: its nodes' next)
			float speed = 0.0f; // metres a second it goes at from the start (its sign the way; 0: still until it is told)
			float max = 2.54f; // the most it is asked for, metres a second
			pod::Vector3f offset = {}; // its origin from the point of its path it is at, metres, the world's axes
			float wheels = 2.54f; // how far ahead it looks to face along its track, metres
			Facing facing = Facing::AHEAD; // along its track ahead, its nodes' blended, eased; none: as it was put on its track
			bool pitch = true; // it faces up and down too
			bool fixed = false; // it never turns, not as it is put on its track either
			bool driven = true; // its speed is what it is told (else its nodes' as it passes them)
			Blend blend = Blend::NONE; // its nodes' speeds blended between them
			float bank = 0.0f; // degrees it leans into a turn
			float accel = 0.0f, decel = 0.0f; // metres a second each second, as it is told to (0: at once)
			float units = 1.0f; // metres per unit of SetSpeedReal's value
			struct { uf::stl::string move, start, stop; } sounds; // SoundRefs: as it moves (looped), as it starts, as it stops

			// what it is doing (not properties)
			struct {
				bool placed = false;
				size_t from = 0, to = 0; // the nodes it is between (uids)
				uf::stl::string fromRef, toRef; // (what names them: found again when they are recreated)
				pod::Vector3f at = {}; // the point of its path it is at, the world's
				pod::Quaternion<> facing = { 0, 0, 0, 1 }; // the way it faces, the world's
				float speed = 0.0f; // its speed now (0: still)
				float dir = 1.0f; // the way it goes
				float old = 0.0f; // what Resume goes back to
				float desired = 0.0f; bool accelerating = false; // (told to get to a speed in its time)
				float modifier = 1.0f, unmodified = 0.0f; // (SetSpeedForwardModifier: its speed forward is this share of what it is told)
				float roll = 0.0f, lastYaw = 0.0f; bool turned = false; // (its bank)
				Waiting waiting = Waiting::NONE; // (a corner's or a lift's: at a node until it is told, or for a while)
				uint32_t generation = 0; // (of its waits: a wait's end of another is dropped)
				double until = -1.0; // when its wait ends (the I/O clock)
				bool settled = true; uint8_t settling = 0; // its body is where it is to be (else the ticks it has been brought there still)
				bool altered = false; // (put on its path, moved or told something: kept in its record)
				bool sounding = false; uf::stl::string sound; // what plays as it moves
			} run;

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		// put on its first node (false: it is not there yet)
		bool place( uf::Object& );
		// its motion for a step of `dt` seconds: along its path, its events as it comes to its nodes, its pose (its body's velocities)
		void advance( uf::Object&, float dt );
		// a speed it is told (Source's SetSpeed: it starts, goes on or stops)
		void setSpeed( uf::Object&, float speed );
		// put on a node at once
		void teleport( uf::Object&, uf::Object& node );
		// a corner's or a lift's: on from where it waits (a lift at its node goes the next leg)
		void go( uf::Object&, size_t activator = 0 );
		// whether it is moving
		bool moving( uf::Object& );
		// a turn of Source's angles (degrees: pitch down, yaw from Source's x toward its y, roll) for a model built facing Source's x, the engine's axes
		pod::Quaternion<> turnOf( float pitch, float yaw, float roll = 0.0f );
		// the angles of a way: pitch, yaw (degrees)
		pod::Vector2f anglesOf( const pod::Vector3f& way );
	}
}
