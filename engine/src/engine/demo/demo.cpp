#include <limen/engine/demo/demo.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/ext.h>
#include <limen/ext/ext.h>
#include <limen/utils/camera/camera.h>
#include <limen/utils/debug/profile.h>
#include <limen/utils/io/console.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/serialize/serializer.h>
#include <limen/utils/renderer/renderer.h>
#include <limen/utils/memory/unordered_map.h>
#include "../player/camera/behavior.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <sstream>
#if !LIMEN_ENV_DREAMCAST
#include <filesystem>
#include <fstream>
#endif

namespace {
	constexpr float DEGREES = 3.14159265358979f / 180.0f;

	// into (-180, 180]
	float wrapDegrees( float degrees ) {
		degrees = std::fmod( degrees + 180.0f, 360.0f );
		if ( degrees <= 0.0f ) degrees += 360.0f;
		return degrees - 180.0f;
	}
	// hermite curve through p1 and p2 with slopes m1 and m2 (per second) over h seconds, u in [0, 1]
	float hermite( float p1, float p2, float m1, float m2, float h, float u ) {
		const float u2 = u * u, u3 = u2 * u;
		return ( 2.0f * u3 - 3.0f * u2 + 1.0f ) * p1 + ( u3 - 2.0f * u2 + u ) * h * m1 + ( -2.0f * u3 + 3.0f * u2 ) * p2 + ( u3 - u2 ) * h * m2;
	}
	double rounded( float value, double scale ) { return std::round( double( value ) * scale ) / scale; }
	// `data://` goes through the virtual file system, host paths as they are, not the file layer cache (a fresh demo isn't in it)
	// what is recorded (and benchmarks' numbers) goes in user/; what is shipped is in data/
	limen::stl::string demosDirectory() { return "user://demos"; }
	limen::stl::string shippedDemosDirectory() { return limen::io::root + "demos"; }
	bool isUri( const limen::stl::string& path ) { return path.find( "://" ) != limen::stl::string::npos; }
	limen::stl::string parentOf( const limen::stl::string& path ) { auto slash = path.rfind( '/' ); return slash == limen::stl::string::npos ? limen::stl::string( "" ) : path.substr( 0, slash ); }
	bool fileExists( const limen::stl::string& path ) {
		if ( limen::vfs::exists( path ) ) return true;
	#if !LIMEN_ENV_DREAMCAST
		std::error_code code;
		return std::filesystem::is_regular_file( std::filesystem::path( path.c_str() ), code );
	#else
		return false;
	#endif
	}
	bool readText( const limen::stl::string& path, limen::stl::string& text ) {
		limen::stl::vector<uint8_t> buffer;
		if ( limen::vfs::read( path, buffer ) ) {
			text.assign( (const char*) buffer.data(), buffer.size() );
			return true;
		}
	#if !LIMEN_ENV_DREAMCAST
		std::ifstream file( path.c_str(), std::ios::binary );
		if ( !file ) return false;
		limen::stl::stringstream stream;
		stream << file.rdbuf();
		text = stream.str();
		return true;
	#else
		return false;
	#endif
	}
	bool writeText( const limen::stl::string& path, const limen::stl::string& text ) {
	#if !LIMEN_ENV_DREAMCAST
		if ( !isUri( path ) ) {
			std::error_code code;
			auto parent = std::filesystem::path( path.c_str() ).parent_path();
			if ( !parent.empty() ) std::filesystem::create_directories( parent, code );
			std::ofstream file( path.c_str(), std::ios::binary | std::ios::trunc );
			if ( !file ) return false;
			file << text.c_str();
			return !!file;
		}
	#endif
		limen::vfs::mkdir( parentOf( path ) );
		return limen::vfs::write( path, text.data(), text.size() ) == text.size();
	}
	limen::stl::string timestamp() {
		std::time_t t = std::time( nullptr );
		char buffer[32] = {};
		std::strftime( buffer, sizeof( buffer ), "%Y-%m-%d_%H-%M-%S", std::localtime( &t ) );
		return buffer;
	}
	bool fail( limen::stl::string* error, const limen::stl::string& what ) { if ( error ) *error = what; return false; }
	ext::json::Value emptyArray() {
		ext::json::Value value;
	#if defined(LIMEN_JSON_USE_NLOHMANN)
		static_cast<ext::json::base_value&>( value ) = ext::json::base_value::array();
	#else
		value = ext::json::array();
	#endif
		return value;
	}
	// the json decoder throws on non json, which aborts without exceptions, so check first
	bool validJson( const limen::stl::string& text ) {
	#if defined(LIMEN_JSON_USE_NLOHMANN)
		return nlohmann::json::accept( text.c_str(), true );
	#else
		return true;
	#endif
	}
}


float limen::demo::duration( const pod::Demo& demo ) {
	float end = demo.length;
	if ( !demo.camera.empty() ) end = std::max( end, demo.camera.back().t );
	if ( !demo.input.empty() ) end = std::max( end, demo.input.back().t );
	for ( auto& entity : demo.entities ) if ( !entity.samples.empty() ) end = std::max( end, entity.samples.back().t );
	return end;
}

pod::DemoPose limen::demo::sample( const pod::Demo& demo, float t ) {
	const auto& c = demo.camera;
	if ( c.empty() ) return {};
	if ( c.size() == 1 || t <= c.front().t ) return c.front();
	if ( t >= c.back().t ) return c.back();

	const size_t i = size_t( std::upper_bound( c.begin(), c.end(), t, []( float t, const pod::DemoPose& pose ){ return t < pose.t; } ) - c.begin() ) - 1;
	const auto& a = c[i];
	const auto& b = c[i + 1];
	if ( b.cut ) { auto held = a; held.t = t; return held; }
	const float h = std::max( b.t - a.t, 1.0e-6f );
	const float u = std::clamp( ( t - a.t ) / h, 0.0f, 1.0f );
	// angles go the short way round, 350 to 10 is 20
	auto channels = [&]( const pod::DemoPose& p ) -> std::array<float,5> { return { p.position.x, p.position.y, p.position.z, a.yaw + wrapDegrees( p.yaw - a.yaw ), a.pitch + wrapDegrees( p.pitch - a.pitch ) }; };
	const auto A = channels( a ), B = channels( b );
	std::array<float,5> out;
	if ( !demo.smooth || c.size() < 3 ) {
		for ( size_t k = 0; k < out.size(); ++k ) out[k] = A[k] + ( B[k] - A[k] ) * u;
	} else {
		// cardinal curve: slope at a keyframe is from the one before to the one after
		const bool before = i > 0 && !a.cut, after = i + 2 < c.size() && !c[i + 2].cut;
		const auto Z = before ? channels( c[i - 1] ) : A;
		const auto W = after ? channels( c[i + 2] ) : B;
		const float spanA = before ? std::max( b.t - c[i - 1].t, 1.0e-6f ) : h;
		const float spanB = after ? std::max( c[i + 2].t - a.t, 1.0e-6f ) : h;
		for ( size_t k = 0; k < out.size(); ++k ) out[k] = hermite( A[k], B[k], before ? ( B[k] - Z[k] ) / spanA : ( B[k] - A[k] ) / h, after ? ( W[k] - A[k] ) / spanB : ( B[k] - A[k] ) / h, h, u );
	}
	pod::DemoPose pose;
	pose.t = t;
	pose.position = { out[0], out[1], out[2] };
	pose.yaw = wrapDegrees( out[3] );
	pose.pitch = std::clamp( out[4], -90.0f, 90.0f );
	return pose;
}

pod::DemoEntityState limen::demo::sample( const pod::DemoEntity& entity, float t ) {
	const auto& s = entity.samples;
	if ( s.empty() ) return {};
	if ( s.size() == 1 || t <= s.front().t ) return s.front();
	if ( t >= s.back().t ) return s.back();
	const size_t i = size_t( std::upper_bound( s.begin(), s.end(), t, []( float t, const pod::DemoEntityState& state ){ return t < state.t; } ) - s.begin() ) - 1;
	const auto& a = s[i];
	const auto& b = s[i + 1];
	const float u = std::clamp( ( t - a.t ) / std::max( b.t - a.t, 1.0e-6f ), 0.0f, 1.0f );
	pod::DemoEntityState state;
	state.t = t;
	state.position = a.position + ( b.position - a.position ) * u;
	// shorter way round, q and -q are the same turn
	const float sign = limen::vector::dot( a.orientation, b.orientation ) < 0.0f ? -1.0f : 1.0f;
	pod::Quaternion<> q = a.orientation + ( b.orientation * sign - a.orientation ) * u;
	const float length = std::sqrt( limen::vector::dot( q, q ) );
	state.orientation = length > 1.0e-6f ? q / length : a.orientation;
	return state;
}

pod::Quaternion<> limen::demo::yawOrientation( float degrees ) { return limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, degrees * DEGREES ); }
pod::Quaternion<> limen::demo::pitchOrientation( float degrees ) { return limen::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, degrees * DEGREES ); }
float limen::demo::yawOf( const pod::Quaternion<>& q ) {
	auto forward = limen::quaternion::rotate( q, pod::Vector3f{ 0, 0, 1 } );
	return std::atan2( forward.x, forward.z ) / DEGREES;
}
float limen::demo::pitchOf( const pod::Quaternion<>& q ) {
	auto forward = limen::quaternion::rotate( q, pod::Vector3f{ 0, 0, 1 } );
	return std::atan2( -forward.y, forward.z ) / DEGREES;
}

pod::DemoStatistics limen::demo::statistics( limen::stl::vector<float> milliseconds ) {
	pod::DemoStatistics result;
	result.frames = milliseconds.size();
	if ( milliseconds.empty() ) return result;
	std::sort( milliseconds.begin(), milliseconds.end() );
	double sum = 0.0;
	for ( float ms : milliseconds ) sum += ms;
	auto at = [&]( double fraction ) { return milliseconds[ std::min( milliseconds.size() - 1, size_t( fraction * double( milliseconds.size() - 1 ) + 0.5 ) ) ]; };
	result.average = float( sum / double( milliseconds.size() ) );
	result.median = at( 0.5 );
	result.p95 = at( 0.95 );
	result.p99 = at( 0.99 );
	result.worst = milliseconds.back();
	return result;
}

ext::json::Value limen::demo::toJson( const pod::Demo& demo ) {
	ext::json::Value json;
	json["version"] = 1;
	json["name"] = demo.name;
	json["scene"] = demo.scene;
	json["step"] = rounded( demo.step, 1.0e6 );
	json["warmup"] = rounded( demo.warmup, 1.0e4 );
	json["length"] = rounded( limen::demo::duration( demo ), 1.0e4 );
	json["smooth"] = demo.smooth;

	ext::json::Value camera = emptyArray();
	for ( auto& p : demo.camera ) {
		ext::json::Value row = ext::json::array();
		row.emplace_back( rounded( p.t, 1.0e4 ) );
		row.emplace_back( rounded( p.position.x, 1.0e4 ) ); row.emplace_back( rounded( p.position.y, 1.0e4 ) ); row.emplace_back( rounded( p.position.z, 1.0e4 ) );
		row.emplace_back( rounded( p.yaw, 1.0e3 ) ); row.emplace_back( rounded( p.pitch, 1.0e3 ) );
		if ( p.cut ) row.emplace_back( 1 );
		camera.emplace_back( row );
	}
	json["camera"] = camera;

	ext::json::Value marks = emptyArray();
	for ( auto& m : demo.marks ) {
		ext::json::Value mark;
		mark["t"] = rounded( m.t, 1.0e4 );
		mark["name"] = m.name;
		if ( m.settle > 0.0f ) mark["settle"] = rounded( m.settle, 1.0e3 );
		marks.emplace_back( mark );
	}
	json["marks"] = marks;

	ext::json::Value input = emptyArray();
	for ( auto& i : demo.input ) {
		ext::json::Value row = ext::json::array();
		row.emplace_back( rounded( i.t, 1.0e4 ) );
		row.emplace_back( rounded( i.movement.x, 1.0e3 ) ); row.emplace_back( rounded( i.movement.y, 1.0e3 ) );
		row.emplace_back( rounded( i.look.x, 1.0e5 ) ); row.emplace_back( rounded( i.look.y, 1.0e5 ) );
		row.emplace_back( rounded( i.magnitude, 1.0e3 ) );
		row.emplace_back( i.keys );
		input.emplace_back( row );
	}
	json["input"] = input;

	ext::json::Value entities = emptyArray();
	for ( auto& e : demo.entities ) {
		ext::json::Value entity;
		entity["uid"] = e.uid;
		entity["name"] = e.name;
		ext::json::Value samples = emptyArray();
		for ( auto& s : e.samples ) {
			ext::json::Value row = ext::json::array();
			row.emplace_back( rounded( s.t, 1.0e4 ) );
			row.emplace_back( rounded( s.position.x, 1.0e4 ) ); row.emplace_back( rounded( s.position.y, 1.0e4 ) ); row.emplace_back( rounded( s.position.z, 1.0e4 ) );
			row.emplace_back( rounded( s.orientation.x, 1.0e5 ) ); row.emplace_back( rounded( s.orientation.y, 1.0e5 ) ); row.emplace_back( rounded( s.orientation.z, 1.0e5 ) ); row.emplace_back( rounded( s.orientation.w, 1.0e5 ) );
			samples.emplace_back( row );
		}
		entity["samples"] = samples;
		entities.emplace_back( entity );
	}
	json["entities"] = entities;
	return json;
}

bool limen::demo::fromJson( pod::Demo& demo, const ext::json::Value& source, limen::stl::string* error ) {
	if ( !source.isObject() ) return fail( error, "a demo is a JSON object" );
	ext::json::Value json = source;
	demo = {};
	demo.name = json["name"].as<limen::stl::string>( "" );
	demo.scene = json["scene"].as<limen::stl::string>( "" );
	demo.step = json["step"].as<float>( demo.step );
	demo.warmup = json["warmup"].as<float>( 0.0f );
	demo.length = json["length"].as<float>( 0.0f );
	demo.smooth = json["smooth"].as<bool>( true );
	if ( !( demo.step > 0.0f ) || !std::isfinite( demo.step ) ) demo.step = 1.0f / 60.0f;

	auto number = []( ext::json::Value& row, size_t i, float fallback = 0.0f ) { return i < row.size() ? row[i].as<float>( fallback ) : fallback; };

	if ( json["camera"].isArray() ) for ( size_t i = 0; i < json["camera"].size(); ++i ) {
		auto& row = json["camera"][i];
		pod::DemoPose pose;
		if ( row.isArray() ) { // [ t, x, y, z, yaw, pitch ]
			if ( row.size() < 4 ) return fail( error, FMT_FORMAT( "camera[{}]: a row is [ t, x, y, z, yaw, pitch ]", i ) );
			pose.t = number( row, 0 ); pose.position = { number( row, 1 ), number( row, 2 ), number( row, 3 ) }; pose.yaw = number( row, 4 ); pose.pitch = number( row, 5 ); pose.cut = number( row, 6 ) != 0.0f;
		} else if ( row.isObject() ) {
			auto& position = row["position"];
			if ( !position.isArray() || position.size() < 3 ) return fail( error, FMT_FORMAT( "camera[{}]: \"position\" is [ x, y, z ]", i ) );
			pose.t = row["t"].as<float>( 0.0f ); pose.position = { number( position, 0 ), number( position, 1 ), number( position, 2 ) }; pose.yaw = row["yaw"].as<float>( 0.0f ); pose.pitch = row["pitch"].as<float>( 0.0f ); pose.cut = row["cut"].as<bool>( false );
		} else return fail( error, FMT_FORMAT( "camera[{}]: a keyframe is an object or a row", i ) );
		if ( !std::isfinite( pose.t ) || !limen::vector::isValid( pose.position ) || !std::isfinite( pose.yaw ) || !std::isfinite( pose.pitch ) ) return fail( error, FMT_FORMAT( "camera[{}]: not a number", i ) );
		demo.camera.emplace_back( pose );
	}
	if ( json["marks"].isArray() ) for ( size_t i = 0; i < json["marks"].size(); ++i ) {
		auto& row = json["marks"][i];
		if ( !row.isObject() ) return fail( error, FMT_FORMAT( "marks[{}]: a mark is {{ \"t\": seconds, \"name\": \"...\" }}", i ) );
		demo.marks.emplace_back( pod::DemoMark{ row["t"].as<float>( 0.0f ), row["name"].as<limen::stl::string>( "" ), std::max( 0.0f, row["settle"].as<float>( 0.0f ) ) } );
	}
	if ( json["input"].isArray() ) for ( size_t i = 0; i < json["input"].size(); ++i ) {
		auto& row = json["input"][i];
		if ( !row.isArray() || row.size() < 7 ) return fail( error, FMT_FORMAT( "input[{}]: a row is [ t, moveX, moveY, lookX, lookY, magnitude, keys ]", i ) );
		pod::DemoInput input;
		input.t = number( row, 0 ); input.movement = { number( row, 1 ), number( row, 2 ) }; input.look = { number( row, 3 ), number( row, 4 ) }; input.magnitude = number( row, 5, 1.0f ); input.keys = row[6].as<uint32_t>( 0 );
		demo.input.emplace_back( input );
	}
	if ( json["entities"].isArray() ) for ( size_t i = 0; i < json["entities"].size(); ++i ) {
		auto& row = json["entities"][i];
		if ( !row.isObject() ) return fail( error, FMT_FORMAT( "entities[{}]: an entity is {{ \"uid\", \"name\", \"samples\" }}", i ) );
		pod::DemoEntity entity;
		entity.uid = row["uid"].as<size_t>( 0 );
		entity.name = row["name"].as<limen::stl::string>( "" );
		if ( row["samples"].isArray() ) for ( size_t j = 0; j < row["samples"].size(); ++j ) {
			auto& sample = row["samples"][j];
			if ( !sample.isArray() || sample.size() < 8 ) return fail( error, FMT_FORMAT( "entities[{}].samples[{}]: a row is [ t, x, y, z, qx, qy, qz, qw ]", i, j ) );
			pod::DemoEntityState state;
			state.t = number( sample, 0 ); state.position = { number( sample, 1 ), number( sample, 2 ), number( sample, 3 ) }; state.orientation = { number( sample, 4 ), number( sample, 5 ), number( sample, 6 ), number( sample, 7, 1.0f ) };
			entity.samples.emplace_back( state );
		}
		demo.entities.emplace_back( std::move( entity ) );
	}

	std::stable_sort( demo.camera.begin(), demo.camera.end(), []( const pod::DemoPose& a, const pod::DemoPose& b ){ return a.t < b.t; } );
	std::stable_sort( demo.marks.begin(), demo.marks.end(), []( const pod::DemoMark& a, const pod::DemoMark& b ){ return a.t < b.t; } );
	std::stable_sort( demo.input.begin(), demo.input.end(), []( const pod::DemoInput& a, const pod::DemoInput& b ){ return a.t < b.t; } );
	for ( auto& entity : demo.entities ) std::stable_sort( entity.samples.begin(), entity.samples.end(), []( const pod::DemoEntityState& a, const pod::DemoEntityState& b ){ return a.t < b.t; } );
	if ( demo.camera.empty() && demo.input.empty() && demo.entities.empty() ) return fail( error, "the demo has no tracks (\"camera\", \"input\" or \"entities\")" );
	return true;
}

bool limen::demo::load( pod::Demo& demo, const limen::stl::string& requested, limen::stl::string* error ) {
	const limen::stl::string name = limen::string::trim( requested );
	if ( name.empty() ) return fail( error, "no demo named" );
	const limen::stl::string candidates[] = { name, name + ".json", demosDirectory() + "/" + name, demosDirectory() + "/" + name + ".json", shippedDemosDirectory() + "/" + name, shippedDemosDirectory() + "/" + name + ".json" };
	limen::stl::string found;
	for ( auto& candidate : candidates ) if ( fileExists( candidate ) ) { found = candidate; break; }
	if ( found.empty() ) return fail( error, FMT_FORMAT( "no such demo: {} (looked for it as it is, and in {}/ and {}/)", name, demosDirectory(), shippedDemosDirectory() ) );
	limen::stl::string text;
	if ( !readText( found, text ) ) return fail( error, "cannot read " + found );
	if ( !validJson( text ) ) return fail( error, found + ": not valid JSON" );
	limen::Serializer serializer( text );
	if ( !fromJson( demo, serializer, error ) ) { if ( error ) *error = found + ": " + *error; return false; }
	if ( demo.name.empty() ) {
		auto leaf = found.substr( found.rfind( '/' ) == limen::stl::string::npos ? 0 : found.rfind( '/' ) + 1 );
		demo.name = leaf.size() > 5 && leaf.substr( leaf.size() - 5 ) == ".json" ? leaf.substr( 0, leaf.size() - 5 ) : leaf;
	}
	return true;
}

bool limen::demo::save( const pod::Demo& demo, const limen::stl::string& path ) {
	return writeText( path, limen::Serializer( limen::demo::toJson( demo ) ).serialize( ext::json::EncodingSettings{ .pretty = false } ) );
}

// the session

namespace {
	enum class Phase { Idle, Record, Play };
	enum class Mode { Camera, State, Input };

	struct Saved {
		bool valid = false;
		pod::Vector3f position = {};
		pod::Quaternion<> orientation = { 0, 0, 0, 1 };
		pod::Quaternion<> cameraOrientation = { 0, 0, 0, 1 };
		pod::Vector3f limit = {};
		// the player's body, taken out of the simulation by a demo that places the player (see detachPlayer)
		bool detached = false;
		uint32_t category = 0;
		pod::Vector3f gravity = {};
	};
	struct Segment {
		limen::stl::string name;
		float from = 0.0f, settle = 0.0f;
		pod::DemoStatistics stats;
		limen::stl::string profile;
	};
	struct Session {
		std::atomic<Phase> phase{ Phase::Idle };
		std::atomic<float> time{ 0.0f };
		pod::Demo demo;
		Mode mode = Mode::Camera;
		float step = 0.0f;
		bool loop = false, restore = true, first = true;
		std::chrono::steady_clock::time_point last;
		float wallMs = 0.0f;
		limen::stl::string path;
		limen::stl::string filter;
		limen::stl::string shots;
		size_t shotCount = 0;
		limen::stl::unordered_map<size_t, size_t> tracks;
		Saved saved;

		std::mutex mutex;
		size_t cursor = 0;
		pod::DemoInput held;
		pod::DemoInput lastRecorded;
		bool anyRecorded = false;

		// a benchmark
		bool bench = false, measuring = false, profileWasOn = false, keepLimiter = false;
		float limiter = 0.0f;
		int segment = -2;
		bool settling = false;
		limen::stl::vector<float> frames;
		limen::stl::vector<Segment> segments;
	} session;

	limen::Entity* controller() {
		if ( limen::scene::scenes.empty() ) return NULL;
		auto& entity = limen::scene::current().getPlayer();
		return entity.hasComponent<pod::Transform<>>() && entity.hasComponent<pod::Camera>() ? &entity : NULL;
	}

	// name the scene was loaded under (`game:Scene.Load`), not its entity's name
	limen::stl::string sceneName() {
		auto& scene = limen::scene::current();
		limen::stl::string name = scene.hasComponent<limen::SceneBehavior::State>() ? scene.getComponent<limen::SceneBehavior::State>().name : limen::stl::string( "" );
		return name.empty() ? scene.name() : name;
	}

	pod::DemoPose poseOf( limen::Entity& player ) {
		pod::DemoPose pose;
		auto& transform = player.getComponent<pod::Transform<>>();
		pose.position = transform.position;
		pose.yaw = limen::demo::yawOf( transform.orientation );
		pose.pitch = limen::demo::pitchOf( player.getComponent<pod::Camera>().transform.orientation );
		return pose;
	}
	void place( limen::Entity& player, const pod::DemoPose& pose ) {
		auto& transform = player.getComponent<pod::Transform<>>();
		transform.position = pose.position;
		transform.orientation = limen::demo::yawOrientation( pose.yaw );
		player.getComponent<pod::Camera>().transform.orientation = limen::demo::pitchOrientation( pose.pitch );
		if ( player.hasComponent<pod::PhysicsBody>() ) {
			auto& body = player.getComponent<pod::PhysicsBody>();
			if ( body.world ) { body.velocity = {}; body.angularVelocity = {}; }
		}
	}
	void savePlayer( limen::Entity& player ) {
		auto& transform = player.getComponent<pod::Transform<>>();
		session.saved.valid = true;
		session.saved.position = transform.position;
		session.saved.orientation = transform.orientation;
		session.saved.cameraOrientation = player.getComponent<pod::Camera>().transform.orientation;
		if ( player.hasComponent<limen::PlayerCameraBehavior::State>() ) session.saved.limit = player.getComponent<limen::PlayerCameraBehavior::State>().limit.current;
	}
	// demo puts the player each frame: body collides with nothing and has no gravity, else physics jitters the camera
	void detachPlayer( limen::Entity& player ) {
		if ( !player.hasComponent<pod::PhysicsBody>() ) return;
		auto& body = player.getComponent<pod::PhysicsBody>();
		if ( !session.saved.detached ) { session.saved.detached = true; session.saved.category = body.collider.category; session.saved.gravity = body.gravity; }
		body.collider.category = pod::Collider::CATEGORY_NONE;
		body.gravity = { 0, 0, 0 };
		body.velocity = {}; body.angularVelocity = {};
	}
	void attachPlayer( limen::Entity& player ) {
		if ( !session.saved.detached ) return;
		session.saved.detached = false;
		if ( !player.hasComponent<pod::PhysicsBody>() ) return;
		auto& body = player.getComponent<pod::PhysicsBody>();
		body.collider.category = session.saved.category;
		body.gravity = session.saved.gravity;
		body.velocity = {}; body.angularVelocity = {};
	}
	void restorePlayer( limen::Entity& player ) {
		if ( !session.saved.valid ) return;
		auto& transform = player.getComponent<pod::Transform<>>();
		transform.position = session.saved.position;
		transform.orientation = session.saved.orientation;
		player.getComponent<pod::Camera>().transform.orientation = session.saved.cameraOrientation;
		if ( player.hasComponent<limen::PlayerCameraBehavior::State>() ) player.getComponent<limen::PlayerCameraBehavior::State>().limit.current = session.saved.limit;
		if ( player.hasComponent<pod::PhysicsBody>() ) {
			auto& body = player.getComponent<pod::PhysicsBody>();
			if ( body.world ) { body.velocity = {}; body.angularVelocity = {}; }
		}
		session.saved.valid = false;
	}

	// which bodies a recording follows: dynamic, all with a body, none, or names containing a word
	bool followed( limen::Entity& entity, limen::Entity* player ) {
		if ( &entity == player || !entity.hasComponent<pod::PhysicsBody>() || !entity.hasComponent<pod::Transform<>>() ) return false;
		auto& body = entity.getComponent<pod::PhysicsBody>();
		if ( !body.world ) return false;
		const auto& filter = session.filter;
		if ( filter == "none" ) return false;
		if ( filter == "all" ) return true;
		if ( filter.empty() || filter == "dynamic" ) return body.inverseMass != 0.0f;
		size_t from = 0;
		while ( from <= filter.size() ) {
			size_t to = filter.find( ',', from );
			if ( to == limen::stl::string::npos ) to = filter.size();
			auto word = limen::string::trim( filter.substr( from, to - from ) );
			if ( !word.empty() && entity.name().find( word ) != limen::stl::string::npos ) return true;
			from = to + 1;
		}
		return false;
	}

	float wallStep() {
		auto now = std::chrono::steady_clock::now();
		float elapsed = std::chrono::duration<float>( now - session.last ).count();
		session.last = now;
		session.wallMs = elapsed * 1000.0f;
		return std::clamp( elapsed, 0.0f, 0.1f );
	}

	limen::stl::string fileFor( const limen::stl::string& requested ) {
		if ( requested.empty() ) return demosDirectory() + "/" + timestamp() + ".json";
		const bool bare = requested.find( '/' ) == limen::stl::string::npos && requested.find( '\\' ) == limen::stl::string::npos;
		limen::stl::string path = bare ? demosDirectory() + "/" + requested : requested;
		if ( path.size() < 5 || path.substr( path.size() - 5 ) != ".json" ) path += ".json";
		return path;
	}

	void recordFrame( float dt ) {
		auto* player = controller();
		if ( !player ) return;
		if ( session.demo.camera.empty() ) session.time = 0.0f; else session.time = session.time + dt;
		const float t = session.time;

		auto pose = poseOf( *player );
		pose.t = t;
		session.demo.camera.emplace_back( pose );

		if ( session.filter == "none" ) return;
		for ( auto* entity : limen::scene::current().getGraph() ) {
			if ( !entity || !followed( *entity, player ) ) continue;
			auto& transform = entity->getComponent<pod::Transform<>>();
			pod::DemoEntityState state;
			state.t = t; state.position = transform.position; state.orientation = transform.orientation;
			auto it = session.tracks.find( entity->uid() );
			if ( it == session.tracks.end() ) {
				it = session.tracks.emplace( entity->uid(), session.demo.entities.size() ).first;
				session.demo.entities.emplace_back( pod::DemoEntity{ entity->uid(), entity->name(), {} } );
			}
			auto& samples = session.demo.entities[it->second].samples;
			if ( !samples.empty() && limen::vector::equals( samples.back().position, state.position ) && limen::vector::equals( samples.back().orientation, state.orientation ) ) continue;
			samples.emplace_back( state );
		}
	}

	void applyEntities( float t ) {
		for ( auto& track : session.demo.entities ) {
			auto* entity = limen::Entity::globalFindByUid( track.uid );
			if ( !entity || entity->name() != track.name || !entity->hasComponent<pod::Transform<>>() ) continue;
			auto state = limen::demo::sample( track, t );
			auto& transform = entity->getComponent<pod::Transform<>>();
			transform.position = state.position;
			transform.orientation = state.orientation;
			if ( entity->hasComponent<pod::PhysicsBody>() ) {
				auto& body = entity->getComponent<pod::PhysicsBody>();
				if ( body.world ) { body.velocity = {}; body.angularVelocity = {}; }
			}
		}
	}

	// ---- the benchmark ----
	int segmentAt( float t ) {
		int index = -1;
		for ( size_t i = 0; i < session.demo.marks.size(); ++i ) if ( session.demo.marks[i].t <= t ) index = int( i ); else break;
		return index;
	}
	limen::stl::string segmentName( int index ) { return index < 0 ? "start" : session.demo.marks[index].name; }

	float settleOf( int segment ) { return segment < 0 ? 0.0f : session.demo.marks[segment].settle; }
	float startOf( int segment ) { return segment < 0 ? 0.0f : session.demo.marks[segment].t; }

	void closeSegment() {
		if ( session.segment == -2 || session.frames.empty() ) { session.frames.clear(); return; }
		Segment segment;
		segment.name = segmentName( session.segment );
		segment.from = startOf( session.segment ); segment.settle = settleOf( session.segment );
		segment.stats = limen::demo::statistics( session.frames );
		segment.profile = limen::profile::command( "summary" ).c_str();
		session.segments.emplace_back( std::move( segment ) );
		session.frames.clear();
		limen::profile::command( "reset" );
	}

	void benchFrame( float t, float wallMs ) {
		if ( t < session.demo.warmup ) return;
		if ( !session.measuring ) {
			session.measuring = true;
			limen::profile::command( "reset" );
			limen::profile::command( "start" );
			session.segment = segmentAt( t );
			session.settling = settleOf( session.segment ) > 0.0f;
			session.frames.clear();
			return;
		}
		const int segment = segmentAt( t );
		if ( segment != session.segment ) { closeSegment(); session.segment = segment; session.settling = settleOf( segment ) > 0.0f; }
		if ( session.settling ) {
			if ( t - startOf( segment ) < settleOf( segment ) ) return;
			session.settling = false;
			limen::profile::command( "reset" );
		}
		session.frames.emplace_back( wallMs );
	}

	limen::stl::string benchReport() {
		closeSegment();
		limen::profile::command( session.profileWasOn ? "start" : "stop" );
		if ( !session.keepLimiter ) limen::frameLimiter = session.limiter;

		ext::json::Value json;
		json["demo"] = session.demo.name;
		json["scene"] = session.demo.scene;
		json["when"] = timestamp();
		json["step"] = rounded( session.step, 1.0e6 );
		json["warmup"] = rounded( session.demo.warmup, 1.0e4 );
		json["resolution"] = FMT_FORMAT( "{}x{}", limen::renderer::settings::width, limen::renderer::settings::height );
		ext::json::Value segments = ext::json::array();
		limen::stl::string text = FMT_FORMAT( "bench {}: {}x{}, step {:.5f} s, {:.1f} s not measured\n", session.demo.name, limen::renderer::settings::width, limen::renderer::settings::height, session.step, session.demo.warmup );
		for ( auto& s : session.segments ) {
			ext::json::Value row;
			row["name"] = s.name; row["from"] = rounded( s.from, 1.0e4 ); row["settle"] = rounded( s.settle, 1.0e3 );
			row["frames"] = s.stats.frames;
			row["average_ms"] = rounded( s.stats.average, 1.0e3 ); row["median_ms"] = rounded( s.stats.median, 1.0e3 ); row["p95_ms"] = rounded( s.stats.p95, 1.0e3 ); row["p99_ms"] = rounded( s.stats.p99, 1.0e3 ); row["worst_ms"] = rounded( s.stats.worst, 1.0e3 );
			row["fps"] = rounded( s.stats.average > 0.0f ? 1000.0f / s.stats.average : 0.0f, 1.0e1 );
			row["profile"] = s.profile;
			segments.emplace_back( row );
			text += FMT_FORMAT( "  {:<16} {:>6} frames  avg {:>7.3f} ms ({:>6.1f} fps)  median {:>7.3f}  p95 {:>7.3f}  p99 {:>7.3f}  worst {:>7.3f}\n", s.name, s.stats.frames, s.stats.average, s.stats.average > 0.0f ? 1000.0f / s.stats.average : 0.0f, s.stats.median, s.stats.p95, s.stats.p99, s.stats.worst );
		}
		json["segments"] = segments;
		const limen::stl::string path = demosDirectory() + "/bench_" + session.demo.name + "_" + timestamp() + ".json";
		text += writeText( path, limen::Serializer( json ).serialize( ext::json::EncodingSettings{ .pretty = true } ) ) ? "written to " + path : "could not write " + path;
		return text;
	}

	void finish( const char* why ) {
		limen::stl::string report;
		if ( session.bench ) report = benchReport();
		if ( auto* player = controller() ) { attachPlayer( *player ); if ( session.restore ) restorePlayer( *player ); }
		session.phase = Phase::Idle;
		session.bench = false; session.measuring = false;
		LIMEN_MSG_INFO( "Demo: {} {}{}{}", session.demo.name, why, report.empty() ? "" : "\n", report );
	}

	void playFrame( float dt ) {
		auto* player = controller();
		if ( !player ) return;
		// what the tick before drew, from the pose it put the player at, so a locked play is the same every run
		if ( !session.shots.empty() && !session.first ) limen::console::execute( FMT_FORMAT( "screenshot {}/{:05}.png", session.shots, session.shotCount++ ) );
		const float end = limen::demo::duration( session.demo );
		float t = session.time;
		if ( session.first ) session.first = false; else t += session.step > 0.0f ? session.step : dt;
		if ( t > end ) {
			if ( session.loop && end > 0.0f && !session.bench ) {
				t = std::fmod( t, end );
				std::lock_guard<std::mutex> lock( session.mutex );
				session.cursor = 0; session.held = {};
			} else { session.time = end; finish( "finished" ); return; }
		}
		session.time = t;
		if ( session.bench ) benchFrame( t, session.wallMs );

		if ( session.mode == Mode::Input ) {
			if ( t == 0.0f && !session.demo.camera.empty() ) place( *player, session.demo.camera.front() );
			return;
		}
		if ( !session.demo.camera.empty() ) place( *player, limen::demo::sample( session.demo, t ) );
		if ( session.mode == Mode::State ) applyEntities( t );
	}

	limen::stl::vector<limen::stl::string> words( const limen::stl::string& arguments ) {
		limen::stl::vector<limen::stl::string> result;
		static constexpr const char* SPACE = " \t\r\n\v\f";
		for ( size_t at = arguments.find_first_not_of( SPACE ); at != limen::stl::string::npos; ) {
			const size_t end = arguments.find_first_of( SPACE, at );
			result.emplace_back( arguments.substr( at, end == limen::stl::string::npos ? limen::stl::string::npos : end - at ) );
			at = end == limen::stl::string::npos ? end : arguments.find_first_not_of( SPACE, end );
		}
		return result;
	}
	bool keyValue( const limen::stl::string& word, limen::stl::string& key, limen::stl::string& value ) {
		auto equals = word.find( '=' );
		if ( equals == limen::stl::string::npos || equals == 0 ) return false;
		key = word.substr( 0, equals ); value = word.substr( equals + 1 );
		return true;
	}
	bool truthy( const limen::stl::string& value ) { return value == "1" || value == "true" || value == "on" || value == "yes"; }
}

bool limen::demo::recording() { return session.phase.load() == Phase::Record; }
bool limen::demo::playing() { return session.phase.load() == Phase::Play; }
bool limen::demo::overridesInput() { return playing(); }

void limen::demo::tick() {
	const Phase phase = session.phase.load();
	if ( phase == Phase::Idle ) return;
	const float dt = wallStep();
	if ( phase == Phase::Record ) recordFrame( dt ); else playFrame( dt );
}

void limen::demo::recordInput( const pod::DemoInput& input ) {
	if ( !recording() ) return;
	std::lock_guard<std::mutex> lock( session.mutex );
	const auto& last = session.lastRecorded;
	const bool moved = input.look.x != 0.0f || input.look.y != 0.0f;
	const bool changed = !session.anyRecorded || input.keys != last.keys || !limen::vector::equals( input.movement, last.movement ) || input.magnitude != last.magnitude;
	if ( !moved && !changed ) return;
	pod::DemoInput recorded = input;
	recorded.t = session.time;
	session.demo.input.emplace_back( recorded );
	session.lastRecorded = recorded;
	session.anyRecorded = true;
}

pod::DemoInput limen::demo::playInput() {
	pod::DemoInput input;
	if ( !playing() || session.mode != Mode::Input ) return input;
	std::lock_guard<std::mutex> lock( session.mutex );
	const float t = session.time;
	while ( session.cursor < session.demo.input.size() && session.demo.input[session.cursor].t <= t ) {
		const auto& event = session.demo.input[session.cursor++];
		session.held.movement = event.movement; session.held.magnitude = event.magnitude; session.held.keys = event.keys;
		input.look = input.look + event.look;
	}
	input.movement = session.held.movement;
	input.magnitude = session.held.magnitude;
	input.keys = session.held.keys;
	input.t = t;
	return input;
}

limen::stl::string limen::demo::command( const limen::stl::string& arguments ) {
	auto args = words( arguments );
	if ( args.empty() ) return "demo record [path] [entities=dynamic|all|none|name,name] | stop | mark <name> | play <path> [mode=camera|state|input] [step=s] [loop=1] [restore=0] [shots=dir] | bench <path> [step=s] [warmup=s] [limiter=keep] | status | list";
	const limen::stl::string verb = args[0];
	limen::stl::vector<limen::stl::string> positional;
	limen::stl::unordered_map<limen::stl::string, limen::stl::string> options;
	for ( size_t i = 1; i < args.size(); ++i ) { limen::stl::string key, value; if ( keyValue( args[i], key, value ) ) options[key] = value; else positional.emplace_back( args[i] ); }

	if ( verb == "status" ) {
		switch ( session.phase.load() ) {
			case Phase::Idle: return "idle";
			case Phase::Record: return FMT_FORMAT( "recording {:.2f} s: {} camera samples, {} input events, {} bodies", session.time.load(), session.demo.camera.size(), session.demo.input.size(), session.demo.entities.size() );
			case Phase::Play: return FMT_FORMAT( "{} {} at {:.2f} of {:.2f} s ({})", session.bench ? "benchmarking" : "playing", session.demo.name, session.time.load(), limen::demo::duration( session.demo ), session.mode == Mode::Camera ? "camera" : session.mode == Mode::State ? "state" : "input" );
		}
		return "idle";
	}
	if ( verb == "list" ) {
		limen::stl::string result;
		for ( const auto& directory : { demosDirectory(), shippedDemosDirectory() } ) for ( auto& name : limen::vfs::list( directory, ".json" ) ) result += ( result.empty() ? "" : "\n" ) + name;
		return result.empty() ? "no demos in " + demosDirectory() + " or " + shippedDemosDirectory() : result;
	}
	if ( verb == "mark" ) {
		if ( !limen::demo::recording() ) return "error: not recording";
		if ( positional.empty() ) return "error: demo mark <name>";
		session.demo.marks.emplace_back( pod::DemoMark{ session.time.load(), positional[0] } );
		return FMT_FORMAT( "marked {:.2f} s: {}", session.time.load(), positional[0] );
	}
	if ( verb == "stop" ) {
		if ( limen::demo::playing() ) { finish( "stopped" ); return "stopped"; }
		if ( !limen::demo::recording() ) return "error: nothing to stop";
		session.phase = Phase::Idle;
		session.demo.length = session.time.load();
		session.demo.smooth = false;
		{
			std::lock_guard<std::mutex> lock( session.mutex );
			if ( !limen::demo::save( session.demo, session.path ) ) return "error: could not write " + session.path;
		}
		return FMT_FORMAT( "recorded {:.2f} s ({} camera samples, {} input events, {} bodies) to {}", session.demo.length, session.demo.camera.size(), session.demo.input.size(), session.demo.entities.size(), session.path );
	}

	if ( limen::demo::recording() || limen::demo::playing() ) return "error: a demo is " + limen::stl::string( limen::demo::recording() ? "being recorded" : "playing" ) + " (demo stop)";
	if ( limen::scene::scenes.empty() || !controller() ) return "error: no scene with a player is up";

	if ( verb == "record" ) {
		{
			std::lock_guard<std::mutex> lock( session.mutex );
			session.demo = {};
			session.tracks.clear();
			session.anyRecorded = false;
			session.lastRecorded = {};
		}
		session.demo.scene = sceneName();
		session.path = fileFor( positional.empty() ? "" : positional[0] );
		{
			auto leaf = session.path.substr( session.path.rfind( '/' ) == limen::stl::string::npos ? 0 : session.path.rfind( '/' ) + 1 );
			session.demo.name = leaf.size() > 5 ? leaf.substr( 0, leaf.size() - 5 ) : leaf;
		}
		session.filter = options.count( "entities" ) ? options["entities"] : "dynamic";
		session.time = 0.0f;
		session.last = std::chrono::steady_clock::now();
		session.phase = Phase::Record;
		return "recording to " + session.path + " (entities=" + session.filter + "); demo stop writes it";
	}

	if ( verb == "play" || verb == "bench" ) {
		if ( positional.empty() ) return "error: demo " + verb + " <path>";
		pod::Demo demo;
		limen::stl::string error;
		if ( !limen::demo::load( demo, positional[0], &error ) ) return "error: " + error;
		const bool bench = verb == "bench";
		Mode mode = Mode::Camera;
		if ( options.count( "mode" ) ) {
			auto& m = options["mode"];
			if ( m == "camera" ) mode = Mode::Camera; else if ( m == "state" ) mode = Mode::State; else if ( m == "input" ) mode = Mode::Input; else return "error: mode is camera, state or input";
			if ( bench && mode != Mode::Camera ) return "error: a benchmark plays the camera track";
		}
		if ( mode == Mode::Camera && demo.camera.empty() ) return "error: the demo has no camera track (mode=state or input?)";
		if ( mode == Mode::State && demo.entities.empty() && demo.camera.empty() ) return "error: the demo has no tracks to play as a state";
		if ( mode == Mode::Input && demo.input.empty() ) return "error: the demo has no input track";
		if ( bench && demo.camera.size() < 2 ) return "error: a benchmark needs a camera track of two keyframes or more";

		{
			std::lock_guard<std::mutex> lock( session.mutex );
			session.demo = std::move( demo );
			session.cursor = 0; session.held = {};
		}
		session.mode = mode;
		session.loop = options.count( "loop" ) && truthy( options["loop"] );
		session.restore = !options.count( "restore" ) || truthy( options["restore"] );
		session.step = bench ? session.demo.step : 0.0f;
		if ( options.count( "step" ) ) session.step = std::max( 0.0f, float( std::atof( options["step"].c_str() ) ) );
		if ( bench && options.count( "warmup" ) ) session.demo.warmup = std::max( 0.0f, float( std::atof( options["warmup"].c_str() ) ) );
		session.shots = options.count( "shots" ) ? options["shots"] : limen::stl::string();
		session.shotCount = 0;
	#if !LIMEN_ENV_DREAMCAST
		if ( !session.shots.empty() && !bench ) { std::error_code ignored; std::filesystem::create_directories( session.shots.c_str(), ignored ); }
		else session.shots.clear();
	#else
		session.shots.clear();
	#endif
		session.first = true;
		session.time = 0.0f;
		session.last = std::chrono::steady_clock::now();
		session.bench = bench; session.measuring = false; session.segment = -2; session.settling = false;
		session.frames.clear(); session.segments.clear();
		session.keepLimiter = options.count( "limiter" ) && options["limiter"] == "keep";
		if ( bench ) {
			session.limiter = limen::frameLimiter;
			if ( !session.keepLimiter ) limen::frameLimiter = 0.0f;
			session.profileWasOn = limen::profile::enabled;
		}
		savePlayer( *controller() );
		if ( mode != Mode::Input ) detachPlayer( *controller() );
		const auto current = sceneName();
		limen::stl::string note;
		if ( !session.demo.scene.empty() && session.demo.scene != current ) note = FMT_FORMAT( " (it was made in `{}`, this is `{}`)", session.demo.scene, current );
		session.phase = Phase::Play;
		return FMT_FORMAT( "{} {}: {:.1f} s{}{}", bench ? "benchmarking" : "playing", session.demo.name, limen::demo::duration( session.demo ), session.step > 0.0f ? FMT_FORMAT( ", {:.5f} s a frame", session.step ) : ", in real time", note );
	}
	return "error: unknown demo command `" + verb + "` (demo with no arguments says what there is)";
}
