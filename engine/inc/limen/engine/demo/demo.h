#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/math/quaternion.h>
#include <limen/ext/json/json.h>

// demo: a recorded or handwritten `camera` track plus `input` and `entities`, played by the same code
// see `demo` console command for usage
namespace pod {
	struct DemoPose {
		float t = 0.0f;
		pod::Vector3f position = {};
		float yaw = 0.0f; // degrees
		float pitch = 0.0f; // degrees
		bool cut = false;
	};
	struct DemoMark {
		float t = 0.0f;
		limen::stl::string name;
		float settle = 0.0f;
	};
	// a recording's frame: its length (the frame's limen::time::delta, in whole microseconds, as the frame took it): a play takes each as long, so
	// what its frames did, its play's do the same
	struct DemoFrame {
		uint32_t micros = 0;
	};
	// where a recording went on in another scene (a level change, a load): from its frame on, from the save it made there
	struct DemoSegment {
		uint32_t frame = 0;
		float t = 0.0f;
		limen::stl::string scene;
		limen::stl::string save;
	};
	struct DemoInput {
		float t = 0.0f;
		pod::Vector2f movement = {};
		pod::Vector2f look = {};
		float magnitude = 1.0f;
		uint32_t keys = 0; // DEMO_KEY_*: held until the next sample
		uint32_t frame = ~0u; // the frame it was taken in (a recording's; none in a handwritten one, played by `t`)
	};
	// the binds as they changed: the actions held from then on (attack, reload: limen::inputs::action's), and the command lines presses ran (slot2)
	struct DemoActions {
		float t = 0.0f;
		limen::stl::vector<limen::stl::string> held, run;
		uint32_t frame = ~0u;
	};
	struct DemoEntityState {
		float t = 0.0f;
		pod::Vector3f position = {};
		pod::Quaternion<> orientation = { 0, 0, 0, 1 };
	};
	struct DemoEntity {
		size_t uid = 0;
		limen::stl::string name;
		limen::stl::string id; // its persistent ID (limen::description::idOf): what it is after a save's load, whose uids are new
		uint32_t segment = 0;
		limen::stl::vector<pod::DemoEntityState> samples;
	};
	struct Demo {
		limen::stl::string name;
		limen::stl::string scene;
		float step = 1.0f / 60.0f;
		float warmup = 0.0f;
		float length = 0.0f;
		bool smooth = true;
		limen::stl::vector<pod::DemoPose> camera;
		limen::stl::vector<pod::DemoMark> marks;
		limen::stl::vector<pod::DemoInput> input;
		limen::stl::vector<pod::DemoActions> actions;
		limen::stl::vector<pod::DemoEntity> entities;
		limen::stl::string save; // the save made as it began (limen::save's name): a play loads it first, so a recording plays from where it was made
		limen::stl::vector<pod::DemoFrame> frames; // a recording's, one a camera sample
		limen::stl::vector<pod::DemoSegment> segments; // after the first (`scene`, `save`, from frame 0)
		uint32_t seed = 0; // limen::random's as it began; a segment's is it and its index
	};
	struct DemoStatistics {
		size_t frames = 0;
		float average = 0.0f, median = 0.0f, p95 = 0.0f, p99 = 0.0f, worst = 0.0f; // milliseconds
	};
}

namespace limen {
	namespace demo {
		constexpr uint32_t KEY_JUMP = 1u << 0, KEY_CROUCH = 1u << 1, KEY_RUN = 1u << 2, KEY_WALK = 1u << 3, KEY_USE = 1u << 4, KEY_NOCLIP = 1u << 5, KEY_MENU = 1u << 6;

		// --- the data (no engine needed) ---
		float LIMEN_API duration( const pod::Demo& );
		pod::DemoPose LIMEN_API sample( const pod::Demo&, float t );
		pod::DemoEntityState LIMEN_API sample( const pod::DemoEntity&, float t );
		pod::Quaternion<> LIMEN_API yawOrientation( float degrees );
		pod::Quaternion<> LIMEN_API pitchOrientation( float degrees );
		float LIMEN_API yawOf( const pod::Quaternion<>& ); // ... and back
		float LIMEN_API pitchOf( const pod::Quaternion<>& );
		pod::DemoStatistics LIMEN_API statistics( limen::stl::vector<float> milliseconds );
		ext::json::Value LIMEN_API toJson( const pod::Demo& );
		bool LIMEN_API fromJson( pod::Demo&, const ext::json::Value&, limen::stl::string* error = NULL );
		bool LIMEN_API load( pod::Demo&, const limen::stl::string& path, limen::stl::string* error = NULL );
		bool LIMEN_API save( const pod::Demo&, const limen::stl::string& path );

		// --- the session (one at a time) ---
	#if LIMEN_ENV_DREAMCAST
		// demos are the PC's (demo.cpp is not on the disc): the session's hooks into the frame and the player are nothing
		inline bool recording() { return false; }
		inline bool playing() { return false; }
		inline bool overridesInput() { return false; }
		inline void tick() {}
		inline void recordInput( const pod::DemoInput& ) {}
		inline pod::DemoInput playInput() { return {}; }
	#else
		bool LIMEN_API recording();
		bool LIMEN_API playing();
		bool LIMEN_API overridesInput();
		void LIMEN_API tick();
		void LIMEN_API recordInput( const pod::DemoInput& );
		pod::DemoInput LIMEN_API playInput();
		limen::stl::string LIMEN_API command( const limen::stl::string& arguments );
	#endif
	}
}
