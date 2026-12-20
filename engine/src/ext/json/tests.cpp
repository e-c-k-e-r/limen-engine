#include <uf/utils/serialize/serializer.h>
#include <uf/ext/json/json.h>
#include <uf/utils/tests/tests.h>

// input that is not its encoding reads as nothing and is logged, not an abort (the engine is built without exceptions: one thrown could not be caught)
TEST(Json_WhatIsNotJsonIsReadAsNothing, {
	ext::json::Value json;
	ext::json::decode( json, uf::stl::string( R"({ "a": 1, )" ) );
	EXPECT_TRUE( ext::json::isNull( json ) );
	const uf::stl::string binary( "glTF\x02\x00\x00\x00\xff\xfe", 10 );
	ext::json::decode( json, binary );
	EXPECT_TRUE( ext::json::isNull( json ) );
	ext::json::DecodingSettings packed;
	packed.encoding = "msgpack";
	ext::json::decode( json, uf::stl::string( "\xc1", 1 ), packed ); // (a byte msgpack never uses)
	EXPECT_TRUE( ext::json::isNull( json ) );
	ext::json::decode( json, uf::stl::string( R"({ "a": 1 })" ) );
	EXPECT_EQ( json["a"].as<int>( 0 ), 1 );
})
