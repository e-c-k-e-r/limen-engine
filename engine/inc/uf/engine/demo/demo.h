#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/math/quaternion.h>
#include <uf/ext/json/json.h>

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
		uf::stl::string name;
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
		uf::stl::string name;
		uf::stl::vector<pod::DemoEntityState> samples;
	};
	struct Demo {
		uf::stl::string name;
		uf::stl::string scene;
		float step = 1.0f / 60.0f;
		float warmup = 0.0f;
		float length = 0.0f;
		bool smooth = true;
		uf::stl::vector<pod::DemoPose> camera;
		uf::stl::vector<pod::DemoMark> marks;
		uf::stl::vector<pod::DemoInput> input;
		uf::stl::vector<pod::DemoEntity> entities;
	};
	struct DemoStatistics {
		size_t frames = 0;
		float average = 0.0f, median = 0.0f, p95 = 0.0f, p99 = 0.0f, worst = 0.0f; // milliseconds
	};
}

namespace uf {
	namespace demo {
		constexpr uint32_t KEY_JUMP = 1u << 0, KEY_CROUCH = 1u << 1, KEY_RUN = 1u << 2, KEY_WALK = 1u << 3, KEY_USE = 1u << 4, KEY_NOCLIP = 1u << 5, KEY_MENU = 1u << 6;

		// --- the data (no engine needed) ---
		float UF_API duration( const pod::Demo& );
		pod::DemoPose UF_API sample( const pod::Demo&, float t );
		pod::DemoEntityState UF_API sample( const pod::DemoEntity&, float t );
		pod::Quaternion<> UF_API yawOrientation( float degrees );
		pod::Quaternion<> UF_API pitchOrientation( float degrees );
		float UF_API yawOf( const pod::Quaternion<>& ); // ... and back
		float UF_API pitchOf( const pod::Quaternion<>& );
		pod::DemoStatistics UF_API statistics( uf::stl::vector<float> milliseconds );
		ext::json::Value UF_API toJson( const pod::Demo& );
		bool UF_API fromJson( pod::Demo&, const ext::json::Value&, uf::stl::string* error = NULL );
		bool UF_API load( pod::Demo&, const uf::stl::string& path, uf::stl::string* error = NULL );
		bool UF_API save( const pod::Demo&, const uf::stl::string& path );

		// --- the session (one at a time) ---
		bool UF_API recording();
		bool UF_API playing();
		bool UF_API overridesInput();
		void UF_API tick();
		void UF_API recordInput( const pod::DemoInput& );
		pod::DemoInput UF_API playInput();
		uf::stl::string UF_API command( const uf::stl::string& arguments );
	}
}
