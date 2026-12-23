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
	struct DemoInput {
		float t = 0.0f;
		pod::Vector2f movement = {};
		pod::Vector2f look = {};
		float magnitude = 1.0f;
		uint32_t keys = 0; // DEMO_KEY_*: held until the next sample
	};
	struct DemoEntityState {
		float t = 0.0f;
		pod::Vector3f position = {};
		pod::Quaternion<> orientation = { 0, 0, 0, 1 };
	};
	struct DemoEntity {
		size_t uid = 0;
		limen::stl::string name;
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
		limen::stl::vector<pod::DemoEntity> entities;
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
