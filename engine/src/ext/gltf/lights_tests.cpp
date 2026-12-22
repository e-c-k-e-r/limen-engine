// a glTF node's light (KHR_lights_punctual) as its description has it (`test Gltf`)
#include <limen/engine/description/description.h>
#include <limen/config.h>
#if LIMEN_USE_GLTF
#include <limen/ext/gltf/gltf.h>
#include <limen/engine/graph/graph.h>
#include <limen/utils/tests/tests.h>
#include <fstream>
#include "../../engine/light/behavior.h"

TEST(Gltf_APunctualLightIsAPointASpotWithItsConeInDegreesOrASunWithoutARange, {
	limen::graph::ImportContext import;
	const limen::stl::string path = FMT_FORMAT( "/tmp/uf_lights_test_{}.gltf", (int) ( (size_t) &import & 0xFFFFFF ) );
	// a point; a spot of 15 and 30 degrees facing down; a sun with a range, which glTF gives only points and spots
	std::ofstream( path.c_str() ) << R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0,1,2]}],"extensionsUsed":["KHR_lights_punctual"],
		"extensions":{"KHR_lights_punctual":{"lights":[
			{"name":"bulb","type":"point","color":[1,0.5,0.25],"intensity":20,"range":5},
			{"name":"torch","type":"spot","intensity":40,"range":8,"spot":{"innerConeAngle":0.2617993878,"outerConeAngle":0.5235987756}},
			{"name":"sun","type":"directional","intensity":3,"range":100}]}},
		"nodes":[{"name":"bulb","extensions":{"KHR_lights_punctual":{"light":0}}},
			{"name":"torch","rotation":[-0.7071068,0,0,0.7071068],"extensions":{"KHR_lights_punctual":{"light":1}}},
			{"name":"sun","extensions":{"KHR_lights_punctual":{"light":2}}}]})";
	ext::json::Value settings;
	settings["graph"]["exporter"]["enabled"] = false;
	import.layers = { limen::description::fromKeys( settings ) };
	ext::gltf::load( import, path );
	std::remove( path.c_str() );
	EXPECT_TRUE( import.model->nodes.size() == 3 );
	if ( import.model->nodes.size() == 3 ) {
		const auto lit = [&]( int32_t i, const char* name, auto& out ) { return limen::description::read( { import.model->nodes[i].description }, name, out ); };
		using limen::LightBehavior::POINT, limen::LightBehavior::SPOT, limen::LightBehavior::DIRECTIONAL;
		limen::LightBehavior::Type type = limen::LightBehavior::NONE;
		float range = 0.0f, power = 0.0f, outer = 0.0f, inner = 0.0f;
		pod::Vector3f color = {};
		// a point: its colour, power and range as given, no cone
		EXPECT_TRUE( lit( 0, "light.type", type ) && type == POINT );
		EXPECT_TRUE( lit( 0, "light.range", range ) && lit( 0, "light.power", power ) && lit( 0, "light.color", color ) );
		EXPECT_NEAR( range, 5.0f, 0.0f );
		EXPECT_NEAR( power, 20.0f, 0.0f );
		EXPECT_NEAR( color.y, 0.5f, 0.0f );
		EXPECT_FALSE( lit( 0, "light.cone.outer", outer ) );
		// a spot: its cone in degrees from its axis, facing where glTF turns its -z (the engine's lights face +z)
		EXPECT_TRUE( lit( 1, "light.type", type ) && type == SPOT );
		EXPECT_TRUE( lit( 1, "light.cone.outer", outer ) && lit( 1, "light.cone.inner", inner ) );
		EXPECT_NEAR( outer, 30.0f, 1.0e-4f );
		EXPECT_NEAR( inner, 15.0f, 1.0e-4f );
		EXPECT_TRUE( lit( 1, "light.range", range ) );
		EXPECT_NEAR( range, 8.0f, 0.0f );
		const auto down = limen::quaternion::rotate( limen::graph::localOf( import, 1 ).orientation, pod::Vector3f{ 0, 0, 1 } );
		EXPECT_NEAR( down.y, -1.0f, 1.0e-4f );
		// a sun: no range, no cone, shining down glTF's -z
		EXPECT_TRUE( lit( 2, "light.type", type ) && type == DIRECTIONAL );
		EXPECT_FALSE( lit( 2, "light.range", range ) );
		EXPECT_FALSE( lit( 2, "light.cone.outer", outer ) );
		const auto ahead = limen::quaternion::rotate( limen::graph::localOf( import, 2 ).orientation, pod::Vector3f{ 0, 0, 1 } );
		EXPECT_NEAR( ahead.z, -1.0f, 1.0e-4f );
	}
})
#endif
