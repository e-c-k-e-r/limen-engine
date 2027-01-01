// demos: camera path through keyframes, its JSON, and benchmark numbers
#include <limen/engine/demo/demo.h>
#include <limen/ext/json/json.h>
#include <limen/utils/tests/tests.h>
#if !LIMEN_ENV_DREAMCAST
#include <filesystem>
#include <fstream>
#endif

namespace {
	pod::DemoPose pose( float t, float x, float y, float z, float yaw, float pitch ) { return pod::DemoPose{ t, { x, y, z }, yaw, pitch }; }
	float distance( const pod::Vector3f& a, const pod::Vector3f& b ) { return limen::vector::norm( a - b ); }
}

TEST(Demo_TheYawAndPitchOfAnOrientationAreTheOnesItWasBuiltFrom, {
	for ( float yaw = -175.0f; yaw <= 180.0f; yaw += 25.0f ) EXPECT_NEAR( limen::demo::yawOf( limen::demo::yawOrientation( yaw ) ), yaw, 1.0e-3f );
	for ( float pitch = -85.0f; pitch <= 85.0f; pitch += 17.0f ) EXPECT_NEAR( limen::demo::pitchOf( limen::demo::pitchOrientation( pitch ) ), pitch, 1.0e-3f );
	// yaw 0 looks at +z, 180 at -z, 90 at +x, positive pitch looks down
	auto forward = []( const pod::Quaternion<>& q ) { return limen::quaternion::rotate( q, pod::Vector3f{ 0, 0, 1 } ); };
	EXPECT_NEAR( forward( limen::demo::yawOrientation( 0.0f ) ).z, 1.0f, 1.0e-5f );
	EXPECT_NEAR( forward( limen::demo::yawOrientation( 180.0f ) ).z, -1.0f, 1.0e-5f );
	EXPECT_NEAR( forward( limen::demo::yawOrientation( 90.0f ) ).x, 1.0f, 1.0e-5f );
	EXPECT_LT( forward( limen::demo::pitchOrientation( 30.0f ) ).y, -0.4f );
})

TEST(Demo_AKeyframePathPassesThroughItsKeyframes, {
	pod::Demo demo;
	demo.camera = { pose( 0, 0, 1, 0, 0, 0 ), pose( 2, 4, 1, 0, 90, 10 ), pose( 3, 4, 1, 6, 180, -5 ), pose( 7, -2, 3, 6, 270, 0 ) };
	for ( bool smooth : { false, true } ) {
		demo.smooth = smooth;
		for ( auto& key : demo.camera ) {
			auto at = limen::demo::sample( demo, key.t );
			EXPECT_NEAR( distance( at.position, key.position ), 0.0f, 1.0e-4f );
			EXPECT_NEAR( std::fmod( at.yaw - key.yaw + 540.0f, 360.0f ) - 180.0f, 0.0f, 1.0e-3f ); // the same angle, whichever of its turns
			EXPECT_NEAR( at.pitch, key.pitch, 1.0e-3f );
		}
		EXPECT_NEAR( distance( limen::demo::sample( demo, -5.0f ).position, demo.camera.front().position ), 0.0f, 1.0e-5f );
		EXPECT_NEAR( distance( limen::demo::sample( demo, 100.0f ).position, demo.camera.back().position ), 0.0f, 1.0e-5f );
	}
	// on lines, the middle of a segment is the middle of its ends
	demo.smooth = false;
	EXPECT_NEAR( distance( limen::demo::sample( demo, 1.0f ).position, { 2, 1, 0 } ), 0.0f, 1.0e-4f );
	EXPECT_NEAR( limen::demo::sample( demo, 1.0f ).yaw, 45.0f, 1.0e-3f );
})

TEST(Demo_ASmoothPathHasNoCornersAndAStraightOneHasThem, {
	pod::Demo demo;
	demo.camera = { pose( 0, 0, 0, 0, 0, 0 ), pose( 2, 4, 0, 0, 0, 0 ), pose( 4, 4, 0, 6, 0, 0 ), pose( 6, 8, 0, 6, 0, 0 ) };
	// the velocity either side of the second keyframe (a corner of 90 degrees on lines)
	auto velocity = [&]( float t ) { const float h = 1.0e-3f; return ( limen::demo::sample( demo, t + h ).position - limen::demo::sample( demo, t - h ).position ) / ( 2.0f * h ); };
	for ( bool smooth : { false, true } ) {
		demo.smooth = smooth;
		const float jump = distance( velocity( 2.0f + 2.0e-3f ), velocity( 2.0f - 2.0e-3f ) );
		if ( smooth ) { EXPECT_LT( jump, 0.05f ); } else { EXPECT_GT( jump, 2.0f ); }
	}
})

TEST(Demo_ACutPutsTheCameraSomewhereElseAtOnceAndStartsANewCurve, {
	// two runs of keyframes, 40 metres apart: the second begins at a cut
	pod::Demo both, second;
	both.camera = { pose( 0, 0, 1, 0, 0, 0 ), pose( 1, 2, 1, 0, 30, 0 ), pose( 2, 4, 1, 1, 60, 5 ), pose( 2.5f, 40, 1, 0, 90, 0 ), pose( 3.5f, 42, 1, 2, 120, 0 ), pose( 4.5f, 44, 1, 3, 150, -5 ) };
	both.camera[3].cut = true;
	second.camera = { both.camera[3], both.camera[4], both.camera[5] };
	second.camera[0].cut = false;
	for ( float t = 2.55f; t <= 4.5f; t += 0.15f ) {
		auto a = limen::demo::sample( both, t ), b = limen::demo::sample( second, t );
		EXPECT_NEAR( distance( a.position, b.position ), 0.0f, 1.0e-4f ); EXPECT_NEAR( a.yaw, b.yaw, 1.0e-3f );
	}
	// before it the camera stays where the run ended, and is never on the way between the two
	for ( float t = 2.0f; t < 2.5f; t += 0.05f ) EXPECT_NEAR( distance( limen::demo::sample( both, t ).position, { 4, 1, 1 } ), 0.0f, 1.0e-4f );
	EXPECT_NEAR( distance( limen::demo::sample( both, 2.5f ).position, { 40, 1, 0 } ), 0.0f, 1.0e-4f );
	// and the run before it has no part of the one after it either
	pod::Demo first;
	first.camera = { both.camera[0], both.camera[1], both.camera[2] };
	for ( float t = 0.0f; t <= 2.0f; t += 0.1f ) EXPECT_NEAR( distance( limen::demo::sample( both, t ).position, limen::demo::sample( first, t ).position ), 0.0f, 1.0e-4f );
})

TEST(Demo_AnAngleGoesTheShortWayRound, {
	pod::Demo demo;
	demo.smooth = false;
	demo.camera = { pose( 0, 0, 0, 0, 350, 0 ), pose( 1, 0, 0, 0, 10, 0 ) };
	EXPECT_NEAR( limen::demo::sample( demo, 0.5f ).yaw, 0.0f, 1.0e-3f ); // and not 180
	EXPECT_NEAR( limen::demo::sample( demo, 0.25f ).yaw, -5.0f, 1.0e-3f );
	demo.smooth = true;
	demo.camera = { pose( 0, 0, 0, 0, 170, 0 ), pose( 1, 0, 0, 0, -170, 0 ), pose( 2, 0, 0, 0, 170, 0 ) };
	for ( float t = 0.0f; t <= 2.0f; t += 0.1f ) EXPECT_GT( std::fabs( limen::demo::sample( demo, t ).yaw ), 150.0f ); // it never swings through 0
})

TEST(Demo_ABodyIsMovedAlongItsSamplesTheShortWayRound, {
	pod::DemoEntity entity;
	entity.samples = {
		{ 0.0f, { 0, 0, 0 }, limen::demo::yawOrientation( 10.0f ) },
		{ 1.0f, { 2, 4, 0 }, limen::demo::yawOrientation( 30.0f ) },
	};
	auto b = limen::demo::yawOrientation( 30.0f );
	entity.samples[1].orientation = b * -1.0f; // the same turn as b, the other sign
	auto mid = limen::demo::sample( entity, 0.5f );
	EXPECT_NEAR( distance( mid.position, { 1, 2, 0 } ), 0.0f, 1.0e-5f );
	EXPECT_NEAR( limen::demo::yawOf( mid.orientation ), 20.0f, 1.0e-2f );
	EXPECT_NEAR( std::sqrt( limen::vector::dot( mid.orientation, mid.orientation ) ), 1.0f, 1.0e-4f );
})

TEST(Demo_AJsonOfADemoIsTheDemo, {
	pod::Demo demo;
	demo.name = "round trip"; demo.scene = "dctest"; demo.step = 0.02f; demo.warmup = 5.5f; demo.length = 12.0f; demo.smooth = false;
	demo.camera = { pose( 0, 1.5f, 2.25f, -3.125f, 90, 5 ), pose( 1.5f, 2, 3, 4, -45.5f, -10 ) };
	demo.marks = { { 0.0f, "corridor" }, { 6.0f, "yard" } };
	demo.input = { pod::DemoInput{ 0.25f, { 1, 0 }, { 0.5f, -0.25f }, 1.0f, limen::demo::KEY_JUMP | limen::demo::KEY_RUN }, pod::DemoInput{ 0.5f, { 0, -1 }, {}, 0.5f, 0 } };
	demo.actions = { pod::DemoActions{ 0.75f, { "attack", "use" }, { "slot2" } }, pod::DemoActions{ 1.0f, {}, {} } };
	demo.save = "demo_round trip";
	pod::DemoEntity entity;
	entity.uid = 206; entity.name = "prop";
	entity.samples = { { 0.0f, { 40.4f, 0.1f, -15.6f }, limen::demo::yawOrientation( 33.0f ) }, { 0.5f, { 40.5f, 0.0f, -15.5f }, limen::demo::yawOrientation( 60.0f ) } };
	demo.entities.emplace_back( entity );

	pod::Demo back;
	limen::stl::string error;
	ext::json::Value text = ext::json::decode( ext::json::encode( limen::demo::toJson( demo ) ) ); // through the text, as a file is
	EXPECT_TRUE( limen::demo::fromJson( back, text, &error ) );
	EXPECT_EQ( back.name, demo.name ); EXPECT_EQ( back.scene, demo.scene );
	EXPECT_NEAR( back.step, demo.step, 1.0e-6f ); EXPECT_NEAR( back.warmup, demo.warmup, 1.0e-4f ); EXPECT_NEAR( limen::demo::duration( back ), 12.0f, 1.0e-4f ); EXPECT_FALSE( back.smooth );
	{
		pod::Demo bare; bare.camera = { pose( 0, 0, 0, 0, 0, 0 ) };
		auto json = limen::demo::toJson( bare );
		EXPECT_TRUE( json["input"].isArray() && json["marks"].isArray() && json["entities"].isArray() );
	}
	EXPECT_EQ( back.camera.size(), demo.camera.size() );
	for ( size_t i = 0; i < std::min( back.camera.size(), demo.camera.size() ); ++i ) {
		EXPECT_NEAR( back.camera[i].t, demo.camera[i].t, 1.0e-4f ); EXPECT_NEAR( distance( back.camera[i].position, demo.camera[i].position ), 0.0f, 1.0e-4f );
		EXPECT_NEAR( back.camera[i].yaw, demo.camera[i].yaw, 1.0e-3f ); EXPECT_NEAR( back.camera[i].pitch, demo.camera[i].pitch, 1.0e-3f );
	}
	EXPECT_EQ( back.marks.size(), (size_t) 2 ); EXPECT_EQ( back.marks[1].name, limen::stl::string( "yard" ) ); EXPECT_NEAR( back.marks[1].t, 6.0f, 1.0e-4f );
	EXPECT_EQ( back.input.size(), (size_t) 2 );
	EXPECT_EQ( back.input[0].keys, limen::demo::KEY_JUMP | limen::demo::KEY_RUN ); EXPECT_NEAR( back.input[0].look.x, 0.5f, 1.0e-5f ); EXPECT_NEAR( back.input[0].look.y, -0.25f, 1.0e-5f ); EXPECT_NEAR( back.input[1].magnitude, 0.5f, 1.0e-3f );
	EXPECT_EQ( back.save, demo.save );
	EXPECT_EQ( back.actions.size(), (size_t) 2 );
	if ( back.actions.size() == 2 ) {
		EXPECT_NEAR( back.actions[0].t, 0.75f, 1.0e-4f ); EXPECT_TRUE( back.actions[0].held == demo.actions[0].held ); EXPECT_TRUE( back.actions[0].run == demo.actions[0].run );
		EXPECT_TRUE( back.actions[1].held.empty() && back.actions[1].run.empty() );
	}
	EXPECT_EQ( back.entities.size(), (size_t) 1 );
	if ( back.entities.size() == 1 ) {
		EXPECT_EQ( back.entities[0].uid, (size_t) 206 ); EXPECT_EQ( back.entities[0].name, limen::stl::string( "prop" ) ); EXPECT_EQ( back.entities[0].samples.size(), (size_t) 2 );
		if ( back.entities[0].samples.size() == 2 ) EXPECT_NEAR( limen::demo::yawOf( back.entities[0].samples[1].orientation ), 60.0f, 1.0e-2f );
	}
})

TEST(Demo_AHandwrittenDemoNeedNotBeInOrderOrHaveDecimals, {
	// what a person writes: whole numbers, keyframes as objects, few rows, no version, no step
	const char* source = R"({
		"name": "yard", "scene": "mcdonalds-mds", "warmup": 6,
		"camera": [
			{ "t": 10, "position": [30, 1, 8], "yaw": 180 },
			{ "t": 0, "position": [25, 1, 8], "yaw": 90, "pitch": 5 },
			[ 5, 27, 1, 9, 100, 0 ]
		],
		"marks": [ { "t": 5, "name": "yard" }, { "t": 0, "name": "corridor" } ]
	})";
	pod::Demo demo;
	limen::stl::string error;
	EXPECT_TRUE( limen::demo::fromJson( demo, ext::json::decode( limen::stl::string( source ) ), &error ) );
	EXPECT_EQ( demo.camera.size(), (size_t) 3 );
	if ( demo.camera.size() == 3 ) {
		EXPECT_NEAR( demo.camera[0].t, 0.0f, 1.0e-6f ); EXPECT_NEAR( demo.camera[0].position.x, 25.0f, 1.0e-6f ); EXPECT_NEAR( demo.camera[0].pitch, 5.0f, 1.0e-6f );
		EXPECT_NEAR( demo.camera[1].t, 5.0f, 1.0e-6f ); EXPECT_NEAR( demo.camera[1].yaw, 100.0f, 1.0e-6f );
		EXPECT_NEAR( demo.camera[2].position.x, 30.0f, 1.0e-6f ); EXPECT_NEAR( demo.camera[2].pitch, 0.0f, 1.0e-6f );
	}
	EXPECT_EQ( demo.marks[0].name, limen::stl::string( "corridor" ) );
	EXPECT_NEAR( demo.warmup, 6.0f, 1.0e-6f );
	EXPECT_TRUE( demo.smooth );
	EXPECT_NEAR( demo.step, 1.0f / 60.0f, 1.0e-6f );
	EXPECT_NEAR( limen::demo::duration( demo ), 10.0f, 1.0e-6f );
})

TEST(Demo_ACutAndASettleSurviveTheJson, {
	const char* source = R"({
		"camera": [ { "t": 0, "position": [0, 1, 0] }, { "t": 1, "position": [1, 1, 0] }, { "t": 2, "position": [50, 1, 0], "cut": true }, [ 3, 51, 1, 0, 0, 0, 1 ] ],
		"marks": [ { "t": 0, "name": "a" }, { "t": 2, "name": "b", "settle": 1.5 } ]
	})";
	pod::Demo demo, back;
	EXPECT_TRUE( limen::demo::fromJson( demo, ext::json::decode( limen::stl::string( source ) ) ) );
	EXPECT_EQ( demo.camera.size(), (size_t) 4 );
	if ( demo.camera.size() == 4 ) { EXPECT_FALSE( demo.camera[1].cut ); EXPECT_TRUE( demo.camera[2].cut ); EXPECT_TRUE( demo.camera[3].cut ); }
	EXPECT_NEAR( demo.marks[1].settle, 1.5f, 1.0e-6f ); EXPECT_NEAR( demo.marks[0].settle, 0.0f, 1.0e-6f );
	ext::json::Value text = ext::json::decode( ext::json::encode( limen::demo::toJson( demo ) ) );
	EXPECT_TRUE( limen::demo::fromJson( back, text ) );
	if ( back.camera.size() == 4 ) { EXPECT_FALSE( back.camera[1].cut ); EXPECT_TRUE( back.camera[2].cut ); EXPECT_TRUE( back.camera[3].cut ); }
	EXPECT_NEAR( back.marks[1].settle, 1.5f, 1.0e-3f );
})

// a recording's frames (their lengths), its segments (where it went on after a level change), its seed, the frame each input and bind was taken
// in and its bodies' persistent IDs come back from its JSON as they were; frames that are not its camera samples, or segments out of order, do not
TEST(Demo_ARecordingsFramesAndSegmentsSurviveTheJson, {
	pod::Demo demo;
	demo.name = "chambers"; demo.scene = "testchmb_a_00"; demo.save = "demo_chambers"; demo.seed = 0xC0FFEEu;
	demo.camera = { pose( 0, 0, 0, 0, 0, 0 ), pose( 0.016667f, 0, 0, 0.1f, 0, 0 ), pose( 0.023611f, 5, 0, 0, 90, 0 ) };
	demo.frames = { { 16667 }, { 6944 }, { 33333 } };
	demo.segments = { pod::DemoSegment{ 2, 0.023611f, "testchmb_a_01", "demo_chambers_1" } };
	demo.input = { pod::DemoInput{ 0.0f, { 0, 1 }, { 0.0123457f, -0.0000371f }, 1.0f, 0, 1 } };
	demo.actions = { pod::DemoActions{ 0.016667f, { "attack" }, {}, 2 } };
	pod::DemoEntity entity;
	entity.uid = 9; entity.name = "cube"; entity.id = "maps/testchmb_a_01.bsp#412"; entity.segment = 1;
	entity.samples = { { 0.023611f, { 1, 2, 3 }, { 0, 0, 0, 1 } } };
	demo.entities.emplace_back( entity );

	pod::Demo back;
	limen::stl::string error;
	EXPECT_TRUE( limen::demo::fromJson( back, ext::json::decode( ext::json::encode( limen::demo::toJson( demo ) ) ), &error ) );
	EXPECT_EQ( back.frames.size(), (size_t) 3 );
	if ( back.frames.size() == 3 ) { EXPECT_EQ( back.frames[0].micros, 16667u ); EXPECT_EQ( back.frames[1].micros, 6944u ); }
	EXPECT_EQ( back.seed, 0xC0FFEEu );
	EXPECT_EQ( back.segments.size(), (size_t) 1 );
	if ( back.segments.size() == 1 ) {
		EXPECT_EQ( back.segments[0].frame, 2u ); EXPECT_EQ( back.segments[0].scene, limen::stl::string( "testchmb_a_01" ) ); EXPECT_EQ( back.segments[0].save, limen::stl::string( "demo_chambers_1" ) );
		EXPECT_NEAR( back.segments[0].t, 0.023611f, 1.0e-4f );
	}
	EXPECT_EQ( back.input.size(), (size_t) 1 );
	if ( back.input.size() == 1 ) { EXPECT_EQ( back.input[0].frame, 1u ); EXPECT_TRUE( back.input[0].look.x == 0.0123457f ); EXPECT_TRUE( back.input[0].look.y == -0.0000371f ); } // (the very floats)
	EXPECT_EQ( back.actions.size(), (size_t) 1 );
	if ( back.actions.size() == 1 ) EXPECT_EQ( back.actions[0].frame, 2u );
	EXPECT_EQ( back.entities.size(), (size_t) 1 );
	if ( back.entities.size() == 1 ) { EXPECT_EQ( back.entities[0].id, entity.id ); EXPECT_EQ( back.entities[0].segment, 1u ); }

	// a handwritten input has no frame (it plays by its time)
	EXPECT_TRUE( limen::demo::fromJson( back, ext::json::decode( limen::stl::string( R"({ "input": [ [ 0, 1, 0, 0, 0, 1, 0 ] ] })" ) ), &error ) );
	EXPECT_EQ( back.input.size() == 1 ? back.input[0].frame : 0u, ~0u );
	// frames that are not one a camera sample, a segment past its frames
	EXPECT_FALSE( limen::demo::fromJson( back, ext::json::decode( limen::stl::string( R"({ "camera": [ [ 0, 0, 0, 0 ] ], "frames": [ 16667, 16667 ] })" ) ), &error ) );
	EXPECT_TRUE( error.find( "frames" ) != limen::stl::string::npos );
	EXPECT_FALSE( limen::demo::fromJson( back, ext::json::decode( limen::stl::string( R"({ "camera": [ [ 0, 0, 0, 0 ] ], "frames": [ 16667 ], "segments": [ { "frame": 5, "scene": "x" } ] })" ) ), &error ) );
	EXPECT_TRUE( error.find( "segments[0]" ) != limen::stl::string::npos );
})

TEST(Demo_ADemoThatCannotBePlayedReportsWhy, {
	pod::Demo demo;
	limen::stl::string error;
	EXPECT_FALSE( limen::demo::fromJson( demo, ext::json::decode( limen::stl::string( "[1, 2]" ) ), &error ) );
	EXPECT_FALSE( limen::demo::fromJson( demo, ext::json::decode( limen::stl::string( R"({ "name": "nothing" })" ) ), &error ) );
	EXPECT_TRUE( error.find( "no tracks" ) != limen::stl::string::npos );
	EXPECT_FALSE( limen::demo::fromJson( demo, ext::json::decode( limen::stl::string( R"({ "camera": [ { "t": 0, "yaw": 1 } ] })" ) ), &error ) );
	EXPECT_TRUE( error.find( "camera[0]" ) != limen::stl::string::npos ); // which keyframe
	EXPECT_FALSE( limen::demo::fromJson( demo, ext::json::decode( limen::stl::string( R"({ "camera": [ [ 0, 1 ] ] })" ) ), &error ) );
	EXPECT_FALSE( limen::demo::fromJson( demo, ext::json::decode( limen::stl::string( R"({ "input": [ [ 0, 1 ] ] })" ) ), &error ) );
	EXPECT_FALSE( limen::demo::load( demo, "/nonexistent/for/sure.json", &error ) );
})

#if !LIMEN_ENV_DREAMCAST
TEST(Demo_AFileIsWrittenAndReadBack, {
	pod::Demo demo;
	demo.name = "file"; demo.smooth = false;
	demo.camera = { pose( 0, 1, 2, 3, 40, 5 ), pose( 1, 2, 3, 4, 50, 6 ) };
	const auto path = ( std::filesystem::temp_directory_path() / "uf_demo_test" / "file.json" ).string();
	EXPECT_TRUE( limen::demo::save( demo, path.c_str() ) ); // the directory is created
	pod::Demo back;
	limen::stl::string error;
	EXPECT_TRUE( limen::demo::load( back, path.c_str(), &error ) );
	EXPECT_EQ( back.camera.size(), (size_t) 2 );
	if ( back.camera.size() == 2 ) EXPECT_NEAR( back.camera[1].yaw, 50.0f, 1.0e-3f );
	const auto broken = ( std::filesystem::temp_directory_path() / "uf_demo_test" / "broken.json" ).string();
	{ std::ofstream file( broken.c_str() ); file << "{ not json"; }
	EXPECT_FALSE( limen::demo::load( back, broken.c_str(), &error ) );
	EXPECT_TRUE( error.find( "not valid JSON" ) != limen::stl::string::npos );
	std::error_code code;
	std::filesystem::remove_all( std::filesystem::temp_directory_path() / "uf_demo_test", code );
})
#endif

TEST(Demo_TheStatisticsOfAFramesAreItsPercentiles, {
	limen::stl::vector<float> frames;
	for ( int i = 1; i <= 100; ++i ) frames.emplace_back( float( 101 - i ) ); // out of order: 100 down to 1 ms
	auto s = limen::demo::statistics( frames );
	EXPECT_EQ( s.frames, (size_t) 100 );
	EXPECT_NEAR( s.average, 50.5f, 1.0e-3f ); EXPECT_NEAR( s.median, 50.0f, 1.0f ); EXPECT_NEAR( s.p95, 95.0f, 1.0f ); EXPECT_NEAR( s.p99, 99.0f, 1.0f ); EXPECT_NEAR( s.worst, 100.0f, 1.0e-6f );
	auto none = limen::demo::statistics( {} );
	EXPECT_EQ( none.frames, (size_t) 0 ); EXPECT_NEAR( none.average, 0.0f, 1.0e-9f );
})
