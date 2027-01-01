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
#include <limen/ext/json/json.h>
#include <limen/utils/renderer/renderer.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/io/inputs.h>
#include <limen/engine/save/save.h>
#include <limen/utils/time/time.h>
#include <limen/utils/math/random.h>
#include <limen/engine/description/description.h>
#include "../player/camera/behavior.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <sstream>
#include <thread>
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
		value = ext::json::Value::array();
	#else
		value = ext::json::array();
	#endif
		return value;
	}
	// the json decoder throws on non json, which aborts without exceptions, so check first
	bool validJson( const limen::stl::string& text ) {
	#if defined(LIMEN_JSON_USE_NLOHMANN)
		return ext::json::Value::accept( text.c_str(), true );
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
	json["version"] = 2;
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
		// (as they were, not rounded: a play gives the very floats its recording took)
		row.emplace_back( double( i.movement.x ) ); row.emplace_back( double( i.movement.y ) );
		row.emplace_back( double( i.look.x ) ); row.emplace_back( double( i.look.y ) );
		row.emplace_back( double( i.magnitude ) );
		row.emplace_back( i.keys );
		if ( i.frame != ~0u ) row.emplace_back( i.frame );
		input.emplace_back( row );
	}
	json["input"] = input;

	ext::json::Value actions = emptyArray();
	for ( auto& a : demo.actions ) {
		ext::json::Value row;
		row["t"] = rounded( a.t, 1.0e4 );
		if ( a.frame != ~0u ) row["frame"] = a.frame;
		ext::json::Value held = emptyArray(), run = emptyArray();
		for ( auto& name : a.held ) held.emplace_back( name );
		for ( auto& line : a.run ) run.emplace_back( line );
		row["held"] = held;
		if ( !a.run.empty() ) row["run"] = run;
		actions.emplace_back( row );
	}
	json["actions"] = actions;
	if ( !demo.save.empty() ) json["save"] = demo.save;
	if ( !demo.frames.empty() ) {
		ext::json::Value frames = emptyArray();
		for ( auto& f : demo.frames ) frames.emplace_back( f.micros );
		json["frames"] = frames;
		json["seed"] = demo.seed;
	}
	if ( !demo.segments.empty() ) {
		ext::json::Value segments = emptyArray();
		for ( auto& s : demo.segments ) {
			ext::json::Value row;
			row["frame"] = s.frame; row["t"] = rounded( s.t, 1.0e4 ); row["scene"] = s.scene;
			if ( !s.save.empty() ) row["save"] = s.save;
			segments.emplace_back( row );
		}
		json["segments"] = segments;
	}

	ext::json::Value entities = emptyArray();
	for ( auto& e : demo.entities ) {
		ext::json::Value entity;
		entity["uid"] = e.uid;
		entity["name"] = e.name;
		if ( !e.id.empty() ) entity["id"] = e.id;
		if ( e.segment ) entity["segment"] = e.segment;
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
	if ( !( demo.step > 0.0f ) || !limen::math::isFinite( demo.step ) ) demo.step = 1.0f / 60.0f;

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
		if ( !limen::math::isFinite( pose.t ) || !limen::vector::isValid( pose.position ) || !limen::math::isFinite( pose.yaw ) || !limen::math::isFinite( pose.pitch ) ) return fail( error, FMT_FORMAT( "camera[{}]: not a number", i ) );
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
		if ( row.size() > 7 ) input.frame = row[7].as<uint32_t>( ~0u );
		demo.input.emplace_back( input );
	}
	if ( json["actions"].isArray() ) for ( size_t i = 0; i < json["actions"].size(); ++i ) {
		auto& row = json["actions"][i];
		if ( !row.isObject() ) return fail( error, FMT_FORMAT( "actions[{}]: a row is {{ \"t\", \"held\": [ actions ], \"run\": [ commands ] }}", i ) );
		pod::DemoActions actions;
		actions.t = row["t"].as<float>( 0.0f );
		actions.frame = row["frame"].as<uint32_t>( ~0u );
		if ( row["held"].isArray() ) for ( size_t j = 0; j < row["held"].size(); ++j ) actions.held.emplace_back( row["held"][j].as<limen::stl::string>( "" ) );
		if ( row["run"].isArray() ) for ( size_t j = 0; j < row["run"].size(); ++j ) actions.run.emplace_back( row["run"][j].as<limen::stl::string>( "" ) );
		demo.actions.emplace_back( std::move( actions ) );
	}
	demo.save = json["save"].as<limen::stl::string>( "" );
	if ( json["frames"].isArray() ) for ( size_t i = 0; i < json["frames"].size(); ++i ) demo.frames.emplace_back( pod::DemoFrame{ json["frames"][i].as<uint32_t>( 0 ) } );
	demo.seed = json["seed"].as<uint32_t>( 0 );
	if ( json["segments"].isArray() ) for ( size_t i = 0; i < json["segments"].size(); ++i ) {
		auto& row = json["segments"][i];
		if ( !row.isObject() ) return fail( error, FMT_FORMAT( "segments[{}]: a segment is {{ \"frame\", \"t\", \"scene\", \"save\" }}", i ) );
		demo.segments.emplace_back( pod::DemoSegment{ row["frame"].as<uint32_t>( 0 ), row["t"].as<float>( 0.0f ), row["scene"].as<limen::stl::string>( "" ), row["save"].as<limen::stl::string>( "" ) } );
		if ( demo.segments.back().frame > demo.frames.size() || ( i > 0 && demo.segments.back().frame < demo.segments[i - 1].frame ) ) return fail( error, FMT_FORMAT( "segments[{}]: its frame is out of order or past the frames", i ) );
	}
	if ( !demo.frames.empty() && demo.frames.size() != demo.camera.size() ) return fail( error, FMT_FORMAT( "a recording's frames are its camera samples: {} frames, {} samples", demo.frames.size(), demo.camera.size() ) );
	if ( json["entities"].isArray() ) for ( size_t i = 0; i < json["entities"].size(); ++i ) {
		auto& row = json["entities"][i];
		if ( !row.isObject() ) return fail( error, FMT_FORMAT( "entities[{}]: an entity is {{ \"uid\", \"name\", \"samples\" }}", i ) );
		pod::DemoEntity entity;
		entity.uid = row["uid"].as<size_t>( 0 );
		entity.name = row["name"].as<limen::stl::string>( "" );
		entity.id = row["id"].as<limen::stl::string>( "" );
		entity.segment = row["segment"].as<uint32_t>( 0 );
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
	ext::json::Value serializer = ext::json::decode( text );
	if ( !fromJson( demo, serializer, error ) ) { if ( error ) *error = found + ": " + *error; return false; }
	if ( demo.name.empty() ) {
		auto leaf = found.substr( found.rfind( '/' ) == limen::stl::string::npos ? 0 : found.rfind( '/' ) + 1 );
		demo.name = leaf.size() > 5 && leaf.substr( leaf.size() - 5 ) == ".json" ? leaf.substr( 0, leaf.size() - 5 ) : leaf;
	}
	return true;
}

bool limen::demo::save( const pod::Demo& demo, const limen::stl::string& path ) {
	return writeText( path, ext::json::encode( limen::demo::toJson( demo ), ext::json::EncodingSettings{ .pretty = false } ) );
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
		float until = 0.0f; // the recording's time the play stops at, the player left there (0: its end)
		bool kept = false; // stopped at `until`: the player stays where its recording had it, its body let go of by the physics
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
		size_t actionCursor = 0; limen::stl::vector<limen::stl::string> heldActions; // (what the binds hold, played back and recorded)
		bool loading = false; size_t loadingFrom = 0; double loadingSince = 0.0; // its save being loaded before it plays, from the scene it was asked in
		pod::DemoInput held;
		pod::DemoInput lastRecorded;
		bool anyRecorded = false;

		// a recording's frames: the one being taken (what its input and binds are of), the scene they are of, or between scenes
		std::atomic<uint32_t> frame{ 0 };
		// its start: its save written and loaded first (Write, then Loading), so it and its play begin from the same load
		enum class Begin { Now, Write, Loading } begin = Begin::Now;
		size_t sceneUid = 0;
		std::atomic<bool> between{ false };
		// a play of them
		struct Replay {
			bool framed = false; // an input play of a recording's frames, a frame each
			bool correct = true; // the player put back where it was when it is apart
			limen::stl::string trace; // where each frame's player is written, beside its recording's (`trace=`)
			size_t segment = 0, next = 0; // the one played, the one a load starts
			uint32_t end = 0; // its frames are up to this
			float from = 0.0f, to = 0.0f; // a camera or state play's (a segment's times)
			std::atomic<bool> waiting{ false }; double waitingSince = 0.0; // its frames done or its scene gone, for the next segment's scene
			size_t sceneUid = 0;
			// what it found
			uint32_t corrections = 0, loads = 0;
			float worst = 0.0f, worstAt = 0.0f, firstAt = -1.0f;
			limen::stl::unordered_map<limen::stl::string, size_t> ids; // a followed body's persistent ID -> its uid here
			double idsAt = -1.0;
			limen::stl::unordered_map<limen::stl::string, float> apart; // a body's ID (its name if none) -> when it was first apart from its recording
			limen::stl::string firstApart; float firstApartAt = 0.0f;
		} replay;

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

	// where a segment is: its scene's map, or the scene's name for one with none
	limen::stl::string placeName() {
		auto& scene = limen::scene::current();
		if ( scene.hasComponent<limen::SceneBehavior::State>() && !scene.getComponent<limen::SceneBehavior::State>().map.empty() ) return scene.getComponent<limen::SceneBehavior::State>().map;
		return sceneName();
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

	// ---- a recording's frames, and their play ----
	constexpr float APART = 0.02f; // metres the player may be from where it was before a play puts it back
	constexpr float TURNED = 0.25f; // ... degrees it may be turned from how it looked
	constexpr float BODY_APART = 0.10f; // metres a followed body may be from where it was before a play says so (it is left where it is)
	constexpr double LEVEL_WAIT = 10.0; // seconds a play waits for the level change its recording made before it loads the save made after it

	size_t segmentCount() { return 1 + session.demo.segments.size(); }
	uint32_t segmentStart( size_t s ) { return s == 0 || s > session.demo.segments.size() ? 0 : session.demo.segments[s - 1].frame; }
	uint32_t segmentEnd( size_t s ) { return s + 1 < segmentCount() ? segmentStart( s + 1 ) : (uint32_t) session.demo.frames.size(); }
	float segmentTime( size_t s ) { return s == 0 || s > session.demo.segments.size() ? 0.0f : session.demo.segments[s - 1].t; }
	const limen::stl::string& segmentSave( size_t s ) { return s == 0 || s > session.demo.segments.size() ? session.demo.save : session.demo.segments[s - 1].save; }

	// this frame as long as `seconds`: its clocks, the simulation's too while it runs, as physics::tick set them from the wall's
	void driveClocks( float seconds ) {
		limen::time::current = limen::time::previous + seconds;
		limen::time::delta = seconds;
		if ( !limen::time::simulation::paused ) {
			limen::time::simulation::current = limen::time::simulation::previous + seconds;
			limen::time::simulation::delta = seconds;
		}
	}
	// a play no quicker than its recording: the frame not begun before its recorded one would have ended
	void pace( float seconds ) {
		const double due = limen::time::previous + seconds, now = (double) limen::time::clock.elapsed();
		if ( due > now ) std::this_thread::sleep_for( std::chrono::microseconds( (int64_t) ( ( due - now ) * 1.0e6 ) ) );
	}
	// a segment begins as its recording began it: the random streams from its seed, what the steps had left over let go (a fixed step falls on the
	// same frames), the steps' count from 0 (the broadphase is built again every so many: on the same steps)
	void beginSegment( size_t index ) {
		limen::random::seed( ( (uint64_t) session.demo.seed << 16 ) ^ index );
		if ( limen::scene::scenes.empty() ) return;
		limen::physics::join();
		limen::physics::getWorld().timeAccumulator = 0.0f;
		limen::physics::settings.frameCounter = 0;
	}

	// a followed body as it is now: by its persistent ID (a save's load makes its entities again with new uids), else its uid and name
	limen::Entity* entityOf( const pod::DemoEntity& track ) {
		if ( track.id.empty() ) {
			auto* entity = limen::Entity::globalFindByUid( track.uid );
			return entity && entity->name() == track.name ? entity : NULL;
		}
		auto& ids = session.replay.ids;
		auto found = ids.find( track.id );
		// (what streams in later is found by a walk at most a second apart)
		if ( found == ids.end() && ( session.replay.idsAt < 0.0 || limen::time::current - session.replay.idsAt > 1.0 ) && !limen::scene::scenes.empty() ) {
			session.replay.idsAt = limen::time::current;
			ids.clear();
			for ( auto* entity : limen::scene::current().getGraph() ) if ( entity && entity->hasComponent<pod::PhysicsBody>() && entity->hasComponent<pod::Transform<>>() ) {
				auto id = limen::description::idOf( *entity );
				if ( !id.empty() ) ids[id] = entity->uid();
			}
			found = ids.find( track.id );
		}
		return found == ids.end() ? NULL : limen::Entity::globalFindByUid( found->second );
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

	void recordFrame( float ) {
		auto* player = controller();
		const size_t scene = limen::scene::scenes.empty() ? 0 : limen::scene::current().uid();
		// its save, loaded before its first frame: what a load gives is what its play's load will give (a save keeps less than the scene had)
		if ( session.begin == Session::Begin::Write ) {
			const auto report = limen::save::write( session.demo.save );
			const auto why = report.why.empty() ? limen::save::load( session.demo.save ) : report.why;
			if ( why.empty() ) { session.begin = Session::Begin::Loading; session.loadingFrom = scene; session.loadingSince = limen::time::current; return; }
			LIMEN_MSG_WARNING( "Demo: {}: its save {} was not loaded ({}): recorded from where it is", session.demo.name, session.demo.save, why );
			session.begin = Session::Begin::Now; session.sceneUid = scene; session.between = false;
		}
		if ( session.begin == Session::Begin::Loading ) {
			if ( limen::time::current - session.loadingSince > 120.0 ) { LIMEN_MSG_WARNING( "Demo: {}: its save {} is still loading", session.demo.name, session.demo.save ); session.loadingSince = limen::time::current; }
			if ( !player || limen::save::holding() || scene == session.loadingFrom ) return;
			session.begin = Session::Begin::Now; session.sceneUid = scene; session.between = false;
		}
		// a level change or a load: its frames stop with the scene they were of, and go on as a segment of their own once the next is in and given,
		// from a save made there
		if ( !session.between && scene != session.sceneUid ) session.between = true;
		if ( session.between ) {
			if ( !player || limen::save::holding() ) return;
			pod::DemoSegment segment;
			segment.frame = (uint32_t) session.demo.frames.size(); segment.t = session.time; segment.scene = placeName();
			segment.save = FMT_FORMAT( "demo_{}_{}", session.demo.name, session.demo.segments.size() + 1 );
			limen::save::request( segment.save );
			{
				std::lock_guard<std::mutex> lock( session.mutex );
				session.demo.segments.emplace_back( segment );
				session.tracks.clear();
			}
			session.sceneUid = scene;
			beginSegment( session.demo.segments.size() );
			session.between = false;
		} else if ( session.demo.frames.empty() ) beginSegment( 0 );
		if ( !player ) return;

		// the frame as long as a whole number of microseconds, what a play gives it
		const uint32_t micros = (uint32_t) std::lround( std::clamp( limen::time::delta, 0.0f, 60.0f ) * 1.0e6f );
		const float dt = (float) micros * 1.0e-6f;
		driveClocks( dt );
		const float t = session.time;

		auto pose = poseOf( *player );
		pose.t = t;
		{
			std::lock_guard<std::mutex> lock( session.mutex );
			session.frame = (uint32_t) session.demo.frames.size();
			session.demo.camera.emplace_back( pose );
			session.demo.frames.emplace_back( pod::DemoFrame{ micros } );
		}
		session.time = t + dt;

		if ( session.filter == "none" ) return;
		for ( auto* entity : limen::scene::current().getGraph() ) {
			if ( !entity || !followed( *entity, player ) ) continue;
			auto& transform = entity->getComponent<pod::Transform<>>();
			pod::DemoEntityState state;
			state.t = t; state.position = transform.position; state.orientation = transform.orientation;
			auto it = session.tracks.find( entity->uid() );
			if ( it == session.tracks.end() ) {
				it = session.tracks.emplace( entity->uid(), session.demo.entities.size() ).first;
				session.demo.entities.emplace_back( pod::DemoEntity{ entity->uid(), entity->name(), limen::description::idOf( *entity ), (uint32_t) session.demo.segments.size(), {} } );
			}
			auto& samples = session.demo.entities[it->second].samples;
			if ( !samples.empty() && limen::vector::equals( samples.back().position, state.position ) && limen::vector::equals( samples.back().orientation, state.orientation ) ) continue;
			samples.emplace_back( state );
		}
	}

	void applyEntities( float t ) {
		for ( auto& track : session.demo.entities ) {
			if ( track.segment != session.replay.segment ) continue;
			auto* entity = entityOf( track );
			if ( !entity || !entity->hasComponent<pod::Transform<>>() ) continue;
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
		text += writeText( path, ext::json::encode( json, ext::json::EncodingSettings{ .pretty = true } ) ) ? "written to " + path : "could not write " + path;
		return text;
	}

	limen::stl::string replayReport() {
		auto& r = session.replay;
		limen::stl::string text = r.worst < 1.0e-3f ? limen::stl::string( "the player was where its recording had it in every frame" ) : FMT_FORMAT( "the player was {} m from its recording at most ({:.2f} s)", rounded( r.worst, 1.0e3 ), r.worstAt );
		if ( r.corrections ) text += FMT_FORMAT( ", apart {} frames from {:.2f} s{}", r.corrections, r.firstAt, r.correct ? " (put back)" : "" );
		if ( !r.apart.empty() ) text += FMT_FORMAT( "; {} of its bodies went apart, {} first at {:.2f} s", r.apart.size(), r.firstApart, r.firstApartAt );
		if ( r.loads ) text += FMT_FORMAT( "; {} segments loaded from their saves, as the play did not get to their scenes", r.loads );
		return text;
	}
	void finish( const char* why ) {
		limen::stl::string report;
		if ( session.bench ) report = benchReport();
		if ( session.replay.framed && session.mode == Mode::Input ) report = replayReport();
		session.replay.waiting = false;
		// (a play stopped at its time keeps the player as it was then: given back to the physics it slid on by what its body carried, by as much
		// as the frames' lengths made it, a third of a metre)
		if ( auto* player = controller() ) { if ( !session.kept ) attachPlayer( *player ); if ( session.restore ) restorePlayer( *player ); }
		session.kept = false;
		session.phase = Phase::Idle;
		session.bench = false; session.measuring = false;
		LIMEN_MSG_INFO( "Demo: {} {}{}{}", session.demo.name, why, report.empty() ? "" : "\n", report );
	}

	// the binds of a frame: recorded as they change; played back in place of the keys' while an input play runs (limen::inputs::framed)
	bool framedBinds( limen::inputs::BindsFrame& frame ) {
		const Phase phase = session.phase.load();
		if ( phase == Phase::Record ) {
			std::lock_guard<std::mutex> lock( session.mutex );
			if ( session.between || ( frame.held == session.heldActions && frame.run.empty() ) ) return false;
			session.demo.actions.emplace_back( pod::DemoActions{ session.time.load(), frame.held, frame.run, session.frame.load() } );
			session.heldActions = frame.held;
			return false;
		}
		if ( phase != Phase::Play || session.mode != Mode::Input ) return false;
		// a recording's frames: what was held and pressed in the frame played (none while it loads or waits for its next scene)
		if ( session.replay.framed && ( session.loading || session.replay.waiting ) ) { frame.held.clear(); frame.run.clear(); return true; }
		if ( session.loading ) return false;
		std::lock_guard<std::mutex> lock( session.mutex );
		const auto& actions = session.demo.actions;
		frame.run.clear();
		const bool framed = session.replay.framed;
		while ( session.actionCursor < actions.size() && ( framed ? actions[session.actionCursor].frame <= session.frame.load() : actions[session.actionCursor].t <= session.time.load() ) ) {
			const auto& at = actions[session.actionCursor++];
			session.heldActions = at.held;
			frame.run.insert( frame.run.end(), at.run.begin(), at.run.end() );
		}
		frame.held = session.heldActions;
		return true;
	}

	// ---- an input play of a recording's frames ----
	// the player as it was at frame `i` (its start): put back when it is apart, moving as it then moved
	void correct( limen::Entity& player, uint32_t i ) {
		auto& r = session.replay;
		const auto& camera = session.demo.camera;
		const auto& want = camera[i];
		auto& transform = player.getComponent<pod::Transform<>>();
		auto& eyes = player.getComponent<pod::Camera>().transform;
		const float apart = limen::vector::distance( transform.position, want.position );
		const float yawOff = std::fabs( wrapDegrees( limen::demo::yawOf( transform.orientation ) - want.yaw ) );
		const float pitchOff = std::fabs( wrapDegrees( limen::demo::pitchOf( eyes.orientation ) - want.pitch ) );
		if ( apart > r.worst ) { r.worst = apart; r.worstAt = want.t; }
		if ( apart <= APART && yawOff <= TURNED && pitchOff <= TURNED ) return;
		if ( r.firstAt < 0.0f ) r.firstAt = want.t;
		++r.corrections;
		if ( r.corrections <= 8 ) LIMEN_MSG_INFO( "Demo: {} at {:.2f} s (frame {}): the player is {:.3f} m, {:.2f} and {:.2f} degrees from where it was{}", session.demo.name, want.t, i, apart, yawOff, pitchOff, r.correct ? ", put back" : "" );
		if ( !r.correct ) return;
		// (its body moved with what it was shown between, so the frame goes on from there; else its place set)
		auto* body = player.hasComponent<pod::PhysicsBody>() && player.getComponent<pod::PhysicsBody>().world ? &player.getComponent<pod::PhysicsBody>() : NULL;
		if ( apart > 0.0f ) { if ( body ) limen::physics::shift( *body, want.position - transform.position ); else transform.position = want.position; }
		if ( yawOff > TURNED ) transform.orientation = limen::demo::yawOrientation( want.yaw );
		if ( pitchOff > TURNED ) eyes.orientation = limen::demo::pitchOrientation( want.pitch );
		const float dt = (float) session.demo.frames[i].micros * 1.0e-6f;
		if ( body && dt > 0.0f && i + 1 < segmentEnd( r.segment ) ) limen::physics::setVelocity( *body, ( camera[i + 1].position - want.position ) / dt );
	}
	// the followed bodies against where they were (said, not moved: what plays out is the play's)
	void compareBodies( float t ) {
		auto& r = session.replay;
		for ( auto& track : session.demo.entities ) {
			if ( track.segment != r.segment || track.samples.empty() || t < track.samples.front().t ) continue;
			const auto& key = track.id.empty() ? track.name : track.id;
			if ( r.apart.count( key ) ) continue;
			auto* entity = entityOf( track );
			if ( !entity ) continue;
			const auto want = limen::demo::sample( track, t );
			const auto& at = entity->getComponent<pod::Transform<>>().position;
			if ( limen::vector::distance( at, want.position ) <= BODY_APART ) continue;
			r.apart[key] = t;
			if ( r.apart.size() <= 8 ) LIMEN_MSG_INFO( "Demo: {} at {:.2f} s: {} ({}) is {:.3f} m from where it was ({:.3f} {:.3f} {:.3f}, was {:.3f} {:.3f} {:.3f})", session.demo.name, t, track.name, key, limen::vector::distance( at, want.position ), at.x, at.y, at.z, want.position.x, want.position.y, want.position.z );
			if ( r.firstApart.empty() ) { r.firstApart = track.name; r.firstApartAt = t; }
		}
	}
	// a segment's frames from their first: its inputs and binds as they were held then
	void startSegment( size_t s ) {
		auto& r = session.replay;
		r.segment = s; r.waiting = false;
		r.sceneUid = limen::scene::current().uid();
		r.ids.clear(); r.idsAt = -1.0;
		const uint32_t from = segmentStart( s );
		r.end = segmentEnd( s );
		{
			std::lock_guard<std::mutex> lock( session.mutex );
			const auto& input = session.demo.input;
			session.cursor = 0; session.held = {};
			while ( session.cursor < input.size() && input[session.cursor].frame < from ) {
				const auto& event = input[session.cursor++];
				session.held.movement = event.movement; session.held.magnitude = event.magnitude; session.held.keys = event.keys;
			}
			const auto& actions = session.demo.actions;
			session.actionCursor = 0; session.heldActions.clear();
			while ( session.actionCursor < actions.size() && actions[session.actionCursor].frame < from ) session.heldActions = actions[session.actionCursor++].held;
			session.frame = from;
		}
		session.time = from < session.demo.camera.size() ? session.demo.camera[from].t : segmentTime( s );
		session.first = true;
		beginSegment( s );
		if ( s > 0 ) LIMEN_MSG_INFO( "Demo: {} plays its segment {} in {}", session.demo.name, s, placeName() );
	}
	void playFrames() {
		auto& r = session.replay;
		auto* player = controller();
		const size_t scene = limen::scene::scenes.empty() ? 0 : limen::scene::current().uid();
		const double now = (double) limen::time::clock.elapsed();
		// a level change (or a load) before its frames ran out: the rest are another scene's
		if ( !r.waiting && scene != r.sceneUid ) { r.waiting = true; r.waitingSince = now; }
		if ( r.waiting ) {
			if ( r.segment + 1 >= segmentCount() ) { finish( "finished" ); return; }
			if ( scene != r.sceneUid ) {
				if ( player && !limen::save::holding() ) startSegment( r.segment + 1 );
				else if ( now - r.waitingSince > 120.0 ) { finish( "stopped: the next scene never came in" ); return; }
				else return;
			} else if ( now - r.waitingSince > LEVEL_WAIT ) {
				// its recording went on to another scene and this play did not: the save made there
				const auto& save = segmentSave( r.segment + 1 );
				const auto why = save.empty() ? limen::stl::string( "no save" ) : limen::save::load( save );
				if ( !why.empty() ) { finish( ( "stopped: it did not get to its next scene, and its save " + save + ": " + why ).c_str() ); return; }
				++r.loads; r.next = r.segment + 1;
				session.loading = true; session.loadingFrom = scene; session.loadingSince = limen::time::current;
				LIMEN_MSG_INFO( "Demo: {} did not get to its segment {}'s scene in {} s: its save {} loaded", session.demo.name, r.segment + 1, LEVEL_WAIT, save );
				return;
			} else return;
		}
		if ( !player ) return;
		uint32_t i = session.frame;
		if ( session.first ) session.first = false; else ++i;
		if ( i >= r.end ) { r.waiting = true; r.waitingSince = now; return; }
		// (still, where its recording had it then: what it carried on by after is not the same each play)
		if ( session.until > 0.0f && i < session.demo.camera.size() && session.demo.camera[i].t >= session.until ) { detachPlayer( *player ); place( *player, session.demo.camera[i] ); session.restore = false; session.kept = true; finish( "stopped at its time, the player kept there" ); return; }
		session.frame = i;
		const float dt = (float) session.demo.frames[i].micros * 1.0e-6f;
		pace( dt );
		driveClocks( dt );
		session.time = session.demo.camera[i].t;
	#if !LIMEN_ENV_DREAMCAST
		if ( !r.trace.empty() ) {
			const auto now = poseOf( *player ); const auto& was = session.demo.camera[i];
			std::ofstream( r.trace.c_str(), std::ios::app ) << FMT_FORMAT( "{} {:.4f} {:.5f} {:.5f} {:.5f} {:.4f} {:.4f} | {:.5f} {:.5f} {:.5f} {:.4f} {:.4f}\n", i, was.t, now.position.x, now.position.y, now.position.z, now.yaw, now.pitch, was.position.x, was.position.y, was.position.z, was.yaw, was.pitch );
		}
	#endif
		correct( *player, i );
		compareBodies( session.time );
	}

	void playFrame( float dt ) {
		// its save first: played once that is in and given (a new scene, the player let go), its clock from then
		if ( session.loading ) {
			if ( limen::time::current - session.loadingSince > 120.0 ) { session.loading = false; session.restore = false; finish( "stopped: its save never came in" ); return; }
			if ( limen::scene::scenes.empty() || limen::save::holding() || limen::scene::current().uid() == session.loadingFrom || !controller() ) return;
			session.loading = false;
			if ( session.replay.framed ) startSegment( session.replay.next );
			else {
				session.first = true; session.time = session.replay.from;
				{
					std::lock_guard<std::mutex> lock( session.mutex );
					session.cursor = 0; session.held = {}; session.actionCursor = 0; session.heldActions.clear();
				}
				savePlayer( *controller() );
				if ( session.mode != Mode::Input ) detachPlayer( *controller() );
			}
		}
		if ( session.replay.framed ) { playFrames(); return; }
		auto* player = controller();
		if ( !player ) return;
		// what the tick before drew, from the pose it put the player at, so a locked play is the same every run
		if ( !session.shots.empty() && !session.first ) limen::console::execute( FMT_FORMAT( "screenshot {}/{:05}.png", session.shots, session.shotCount++ ) );
		const float from = session.replay.from, end = session.replay.to > from ? session.replay.to : limen::demo::duration( session.demo );
		float t = session.time;
		if ( session.first ) session.first = false; else t += session.step > 0.0f ? session.step : dt;
		if ( session.until > 0.0f && t >= session.until ) { detachPlayer( *player ); if ( !session.demo.camera.empty() ) place( *player, limen::demo::sample( session.demo, session.until ) ); session.restore = false; session.kept = true; finish( "stopped at its time, the player kept there" ); return; }
		if ( t > end ) {
			if ( session.loop && end > from && !session.bench ) {
				t = from + std::fmod( t - from, end - from );
				std::lock_guard<std::mutex> lock( session.mutex );
				session.cursor = 0; session.held = {}; session.actionCursor = 0; session.heldActions.clear();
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
	if ( !recording() || session.between ) return;
	std::lock_guard<std::mutex> lock( session.mutex );
	const auto& last = session.lastRecorded;
	const bool moved = input.look.x != 0.0f || input.look.y != 0.0f;
	const bool changed = !session.anyRecorded || input.keys != last.keys || !limen::vector::equals( input.movement, last.movement ) || input.magnitude != last.magnitude;
	if ( !moved && !changed ) return;
	pod::DemoInput recorded = input;
	recorded.t = session.time;
	recorded.frame = session.frame;
	session.demo.input.emplace_back( recorded );
	session.lastRecorded = recorded;
	session.anyRecorded = true;
}

pod::DemoInput limen::demo::playInput() {
	pod::DemoInput input;
	if ( !playing() || session.mode != Mode::Input ) return input;
	// a recording's frames: the inputs of the frame played (none while it loads or waits for its next scene)
	const bool framed = session.replay.framed;
	if ( framed && ( session.loading || session.replay.waiting ) ) return input;
	std::lock_guard<std::mutex> lock( session.mutex );
	const float t = session.time;
	const uint32_t frame = session.frame;
	while ( session.cursor < session.demo.input.size() && ( framed ? session.demo.input[session.cursor].frame <= frame : session.demo.input[session.cursor].t <= t ) ) {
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
	if ( args.empty() ) return "demo record [path] [entities=dynamic|all|none|name,name] [load=0: not begun from its save loaded] (a save of where it begins too, and where each level change or load goes on) | stop | mark <name> | play <path> [mode=camera|state|input: a recording's input unless said] [segment=n: from its nth level change's save] [load=0: not its save first] [correct=0: the player not put back, only said] [trace=file: each frame's player, played and recorded] [step=s] [until=s: it stops at that time of the recording, the player kept there, out of the physics until the next play: a frame the same each play] [loop=1] [restore=0|1: the player put back after (not after a save's play)] [shots=dir] | bench <path> [step=s] [warmup=s] [limiter=keep] | status | list";
	const limen::stl::string verb = args[0];
	limen::stl::vector<limen::stl::string> positional;
	limen::stl::unordered_map<limen::stl::string, limen::stl::string> options;
	for ( size_t i = 1; i < args.size(); ++i ) { limen::stl::string key, value; if ( keyValue( args[i], key, value ) ) options[key] = value; else positional.emplace_back( args[i] ); }

	if ( verb == "status" ) {
		switch ( session.phase.load() ) {
			case Phase::Idle: return "idle";
			case Phase::Record: return FMT_FORMAT( "recording {:.2f} s: {} frames in {} segments, {} input events, {} bind changes, {} bodies{}", session.time.load(), session.demo.frames.size(), segmentCount(), session.demo.input.size(), session.demo.actions.size(), session.demo.entities.size(), session.begin != Session::Begin::Now ? " (its save loading first)" : session.between ? " (between scenes)" : "" );
			case Phase::Play: return FMT_FORMAT( "{} {} at {:.2f} of {:.2f} s ({}){}", session.bench ? "benchmarking" : "playing", session.demo.name, session.time.load(), limen::demo::duration( session.demo ), session.mode == Mode::Camera ? "camera" : session.mode == Mode::State ? "state" : "input",
				session.replay.framed ? FMT_FORMAT( ", frame {} of segment {}{}: {}", session.frame.load(), session.replay.segment, session.replay.waiting ? " (waiting for its next scene)" : "", replayReport() ) : limen::stl::string() );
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
		if ( limen::demo::playing() ) { if ( session.loading ) session.restore = false; session.loading = false; finish( "stopped" ); return "stopped"; }
		if ( !limen::demo::recording() ) return "error: nothing to stop";
		session.phase = Phase::Idle;
		if ( session.demo.camera.empty() ) return "stopped before its first frame (its save was still loading): nothing written";
		session.demo.length = session.time.load();
		session.demo.smooth = false;
		{
			std::lock_guard<std::mutex> lock( session.mutex );
			if ( !limen::demo::save( session.demo, session.path ) ) return "error: could not write " + session.path;
		}
		return FMT_FORMAT( "recorded {:.2f} s ({} frames in {} segments, {} input events, {} bodies) to {}", session.demo.length, session.demo.camera.size(), segmentCount(), session.demo.input.size(), session.demo.entities.size(), session.path );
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
		session.demo.seed = (uint32_t) std::chrono::steady_clock::now().time_since_epoch().count();
		session.sceneUid = limen::scene::current().uid();
		session.between = false;
		session.frame = 0;
		// where it begins: a save a play loads first, written and loaded at once (so it begins from that load as its play will), or (load=0) saved at
		// the end of this frame (limen::save::request) and begun from here
		session.demo.save = "demo_" + session.demo.name;
		const bool reload = !options.count( "load" ) || truthy( options["load"] );
		if ( reload ) { session.begin = Session::Begin::Write; session.between = true; }
		else { session.begin = Session::Begin::Now; limen::save::request( session.demo.save ); }
		{
			std::lock_guard<std::mutex> lock( session.mutex );
			session.heldActions.clear();
		}
		limen::inputs::framed = &::framedBinds;
		session.time = 0.0f;
		session.last = std::chrono::steady_clock::now();
		session.phase = Phase::Record;
		return "recording to " + session.path + " (entities=" + session.filter + ", from the save " + session.demo.save + ( reload ? ", loaded first" : "" ) + "); demo stop writes it";
	}

	if ( verb == "play" || verb == "bench" ) {
		if ( positional.empty() ) return "error: demo " + verb + " <path>";
		pod::Demo demo;
		limen::stl::string error;
		if ( !limen::demo::load( demo, positional[0], &error ) ) return "error: " + error;
		const bool bench = verb == "bench";
		// (a recording's, its input: what was played, played again; a path's or a benchmark's, its camera)
		Mode mode = !bench && !demo.frames.empty() ? Mode::Input : Mode::Camera;
		if ( options.count( "mode" ) ) {
			auto& m = options["mode"];
			if ( m == "camera" ) mode = Mode::Camera; else if ( m == "state" ) mode = Mode::State; else if ( m == "input" ) mode = Mode::Input; else return "error: mode is camera, state or input";
			if ( bench && mode != Mode::Camera ) return "error: a benchmark plays the camera track";
		}
		if ( mode == Mode::Camera && demo.camera.empty() ) return "error: the demo has no camera track (mode=state or input?)";
		if ( mode == Mode::State && demo.entities.empty() && demo.camera.empty() ) return "error: the demo has no tracks to play as a state";
		if ( mode == Mode::Input && demo.input.empty() && demo.frames.empty() ) return "error: the demo has no input track";
		const size_t segment = options.count( "segment" ) ? (size_t) std::max( 0, std::atoi( options["segment"].c_str() ) ) : 0;
		if ( segment > demo.segments.size() ) return FMT_FORMAT( "error: it has {} segments (0 to {})", demo.segments.size() + 1, demo.segments.size() );
		if ( bench && segment ) return "error: a benchmark plays it whole";
		if ( bench && demo.camera.size() < 2 ) return "error: a benchmark needs a camera track of two keyframes or more";

		{
			std::lock_guard<std::mutex> lock( session.mutex );
			session.demo = std::move( demo );
			session.cursor = 0; session.held = {}; session.actionCursor = 0; session.heldActions.clear();
		}
		limen::inputs::framed = &::framedBinds;
		session.mode = mode;
		{
			auto& r = session.replay;
			r.framed = mode == Mode::Input && !session.demo.frames.empty();
			r.correct = !options.count( "correct" ) || truthy( options["correct"] );
			r.trace = options.count( "trace" ) ? options["trace"] : limen::stl::string();
		#if !LIMEN_ENV_DREAMCAST
			if ( !r.trace.empty() ) std::ofstream( r.trace.c_str(), std::ios::trunc ) << "# frame t | played x y z yaw pitch | recorded x y z yaw pitch\n";
		#endif
			r.segment = r.next = segment; r.end = 0; r.waiting = false; r.sceneUid = 0;
			r.from = segmentTime( segment ); r.to = segment + 1 < segmentCount() ? segmentTime( segment + 1 ) : 0.0f;
			r.corrections = r.loads = 0; r.worst = r.worstAt = 0.0f; r.firstAt = -1.0f;
			r.ids.clear(); r.idsAt = -1.0; r.apart.clear(); r.firstApart.clear(); r.firstApartAt = 0.0f;
		}
		session.frame = 0;
		session.loop = options.count( "loop" ) && truthy( options["loop"] );
		session.restore = !options.count( "restore" ) || truthy( options["restore"] );
		session.step = bench ? session.demo.step : 0.0f;
		if ( options.count( "step" ) ) session.step = std::max( 0.0f, float( std::atof( options["step"].c_str() ) ) );
		session.until = options.count( "until" ) ? std::max( 0.0f, float( std::atof( options["until"].c_str() ) ) ) : 0.0f;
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
		session.time = session.replay.from;
		session.last = std::chrono::steady_clock::now();
		session.bench = bench; session.measuring = false; session.segment = -2; session.settling = false;
		session.frames.clear(); session.segments.clear();
		session.keepLimiter = options.count( "limiter" ) && options["limiter"] == "keep";
		if ( bench ) {
			session.limiter = limen::frameLimiter;
			if ( !session.keepLimiter ) limen::frameLimiter = 0.0f;
			session.profileWasOn = limen::profile::enabled;
		}
		// its save first (not a benchmark's camera, nor when asked not to): the player taken once it is in
		session.loading = false;
		limen::stl::string note;
		const auto& save = segmentSave( segment );
		if ( !bench && !save.empty() && !( options.count( "load" ) && !truthy( options["load"] ) ) ) {
			const auto from = limen::scene::current().uid();
			const auto why = limen::save::load( save );
			if ( !why.empty() ) return "error: its save " + save + ": " + why + " (load=0 plays it where this is)";
			session.loading = true; session.loadingFrom = from; session.loadingSince = limen::time::current;
			if ( !options.count( "restore" ) ) session.restore = false; // (where it ends is where its play left things: nothing to go back to)
			note = FMT_FORMAT( " once its save {} is in", save );
		} else {
			savePlayer( *controller() );
			if ( session.replay.framed ) startSegment( segment );
			else if ( mode != Mode::Input ) detachPlayer( *controller() );
			const auto current = sceneName();
			if ( !session.demo.scene.empty() && session.demo.scene != current ) note = FMT_FORMAT( " (it was made in `{}`, this is `{}`)", session.demo.scene, current );
		}
		session.phase = Phase::Play;
		return FMT_FORMAT( "{} {}: {:.1f} s{}{}{}", bench ? "benchmarking" : "playing", session.demo.name, limen::demo::duration( session.demo ), segment ? FMT_FORMAT( " from its segment {} ({:.1f} s in)", segment, session.replay.from ) : "", session.step > 0.0f ? FMT_FORMAT( ", {:.5f} s a frame", session.step ) : session.replay.framed ? ", its frames as long as they were" : ", in real time", note );
	}
	return "error: unknown demo command `" + verb + "` (demo with no arguments says what there is)";
}
