#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/math/quaternion.h>

namespace limen { namespace record { class Writer; class Reader; } }

// path followers: trains, lifts, moving terrain; Source's func_tracktrain on path_tracks and func_train on path_corners, Dark's elevator between TerrPts
// importers map game keys onto these; nothing reads a game's keys afterwards
namespace limen {
	// a path point: links to the next and an alternate, what a follower does on arrival, and state shared by every follower on it; does not tick
	namespace PathNodeBehavior {
		struct Found { limen::stl::string ref; size_t uid = 0; }; // a link target and the node it resolved to
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string next = "next"; // link relation to the next node
			limen::stl::string alternate = "alternate"; // link relation to the alternate
			float speed = 0.0f; // metres a second from here on, 0: unset
			float wait = 0.0f; // seconds a waiting follower waits here, < 0: until told to go on
			bool stop = false; // a follower stops here until told to go on
			bool disabled = false; // end of the line
			bool alternateTaken = false; // the alternate is the way on
			bool reverseBranch = false; // the alternate is the way back, not on
			bool stopControl = false; // a passing train takes its nodes' speeds from then on
			bool teleport = false; // a follower reaching the node before it is placed on it
			pod::Vector3f facing = {}; // a node-facing follower's facing here, none: along the path

			// runtime state, not properties
			struct {
				bool disabled = false, alternateTaken = false; // at creation
				Found next, alternate;
			} run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// way 1: along next, -1: back; the alternate when taken in that direction, else next or previous; null at the end
		limen::Object* nextOf( limen::Object&, int way );
		// a node whose next is this one, else one whose alternate is, other than its own alternate
		limen::Object* previousOf( limen::Object& );
		// world space
		pod::Vector3f placeOf( limen::Object& );
		// unit facing for a follower going `way`: its own facing, else toward the next that way, else from the previous; zero for a lone node
		pod::Vector3f wayOf( limen::Object&, int way );
	}

	// follows a path at a speed: a train on its track, at its nodes' speeds when not driven; a follower waiting at each corner; or a lift moving a leg at
	// a time to its `target` link, repointed as it goes. Bodies move by velocity so riders come along; sleeps while still, woken by input
	namespace PathFollowerBehavior {
		enum class Mode : uint8_t { TRACK, CORNERS, ELEVATOR };
		enum class Facing : uint8_t { NONE, AHEAD, BLEND, EASED };
		enum class Blend : uint8_t { NONE, LINEAR, EASED };
		enum class Waiting : uint8_t { NONE, TOLD, TIMED };
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			Mode mode = Mode::TRACK;
			limen::stl::string first; // first node: a name or an ID
			limen::stl::string target; // link relation to its next stop, repointed as a lift goes; none: its nodes' next
			float speed = 0.0f; // initial metres a second, signed; 0: still until told
			float max = 2.54f; // metres a second
			pod::Vector3f offset = {}; // origin from its path point, metres, world axes
			float wheels = 2.54f; // metres ahead it looks to face along its track
			Facing facing = Facing::AHEAD; // ahead along the track, nodes' blended or eased; none: as placed
			bool pitch = true; // faces up and down too
			bool fixed = false; // never turns, not even when placed
			bool driven = true; // speed is what it is told, else its nodes' as it passes them
			Blend blend = Blend::NONE; // nodes' speeds blended between them
			float bank = 0.0f; // degrees leaned into a turn
			float accel = 0.0f, decel = 0.0f; // metres a second per second toward a told speed, 0: at once
			float units = 1.0f; // metres per SetSpeedReal unit
			struct { limen::stl::string move, start, stop; } sounds; // SoundRefs; move loops

			// runtime state, not properties
			struct {
				bool placed = false;
				size_t from = 0, to = 0; // uids of the nodes it is between
				limen::stl::string fromRef, toRef; // their refs, resolved again when they are recreated
				pod::Vector3f at = {}; // its path point, world space
				pod::Quaternion<> facing = { 0, 0, 0, 1 }; // world space
				float speed = 0.0f; // 0: still
				float dir = 1.0f;
				float old = 0.0f; // what Resume restores
				float desired = 0.0f; bool accelerating = false; // ramping to a told speed
				float modifier = 1.0f, unmodified = 0.0f; // SetSpeedForwardModifier: forward speed is this share of the told one
				float roll = 0.0f, lastYaw = 0.0f; bool turned = false; // banking
				Waiting waiting = Waiting::NONE; // a corner's or lift's wait at a node: until told, or timed
				uint32_t generation = 0; // of its waits: another wait's end is dropped
				double until = -1.0; // I/O clock
				bool settled = true; uint8_t settling = 0; // body at its target pose, else ticks spent settling
				bool altered = false; // placed, moved or told something: recorded
				bool sounding = false; limen::stl::string sound; // the move sound playing
			} run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// onto its first node; false: the node does not exist yet
		bool place( limen::Object& );
		// moves along its path, fires node events on arrival, poses it by its body's velocities
		void LIMEN_API advance( limen::Object&, float dt );
		// Source's SetSpeed: starts, continues or stops
		void setSpeed( limen::Object&, float speed );
		void teleport( limen::Object&, limen::Object& node );
		// a waiting corner follower or lift goes on; a lift at its node takes the next leg
		void go( limen::Object&, size_t activator = 0 );
		bool LIMEN_API moving( limen::Object& );
		// Source's angles in degrees, pitch down and yaw from Source's x toward y, for a model built facing Source's x, in engine axes
		pod::Quaternion<> turnOf( float pitch, float yaw, float roll = 0.0f );
		// pitch, yaw in degrees
		pod::Vector2f anglesOf( const pod::Vector3f& way );
	}
}
