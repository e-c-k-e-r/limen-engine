// a baker's settings from its file (`test Baking`)
#include "behavior.h"
#include <limen/utils/tests/tests.h>
#include <limen/engine/property/property.h>
#include <limen/engine/description/description.h>

namespace {
	ext::json::Value parsed( const char* text ) { ext::json::Value json; ext::json::decode( json, limen::stl::string( text ) ); return json; }
}

// a one-number resolution is a square page, at least one layer; unset fields are the renderer's own, and it writes back in the table's forms
// (`test Baking`)
TEST(Baking_ABakersFileIsReadAndWrittenInTheTablesForms, {
	limen::Object self;
	limen::BakingBehavior::State metadata;
	auto json = ::parsed( R"({ "baking": { "enabled": true, "resolution": 2048, "shadows": 8192, "layers": 0, "samples": 32, "rays": false,
		"trigger": { "mode": "rendered", "quits": false }, "output": "./lightmap.%i.png", "root": "/models/x/", "dilate": 4, "settle": 2 } })" );
	limen::description::read( json, metadata );
	limen::BakingBehavior::loaded( metadata );
	EXPECT_EQ( metadata.size.x, 2048u ); EXPECT_EQ( metadata.size.y, 2048u );
	EXPECT_EQ( metadata.max.shadows, size_t( 8192 ) ); EXPECT_EQ( metadata.max.layers, size_t( 1 ) );
	EXPECT_EQ( metadata.desc.samples, 32u ); EXPECT_EQ( metadata.desc.bounces, limen::renderer::BakeDesc{}.bounces ); EXPECT_FALSE( metadata.desc.rays );
	EXPECT_FALSE( metadata.trigger.quits ); EXPECT_EQ( metadata.trigger.mode, limen::stl::string( "rendered" ) );
	EXPECT_EQ( metadata.file, limen::stl::string( "./lightmap.%i.png" ) ); EXPECT_EQ( metadata.root, limen::stl::string( "/models/x/" ) );
	EXPECT_EQ( metadata.dilate, size_t( 4 ) );
	EXPECT_NEAR( metadata.start.settle, 2.0f, 1.0e-6f ); EXPECT_NEAR( metadata.start.wait, 30.0f, 1.0e-6f );

	ext::json::Value saved;
	limen::property::save( metadata, saved, true );
	EXPECT_EQ( saved["baking"]["resolution"].size(), size_t( 2 ) );
	EXPECT_FALSE( saved["baking"]["trigger"]["quits"].as<bool>( true ) );
	limen::BakingBehavior::State again;
	limen::description::read( saved, again );
	limen::BakingBehavior::loaded( again );
	for ( const auto& property : limen::BakingBehavior::State::properties().properties ) EXPECT_TRUE( property.codec->equal( property.in( &metadata ), property.in( &again ) ) );

	// an unset resolution stays 0, the renderer's
	limen::BakingBehavior::State unsized;
	auto unsizedJson = ::parsed( R"({ "baking": { "trigger": { "quits": true } } })" );
	limen::description::read( unsizedJson, unsized );
	limen::BakingBehavior::loaded( unsized );
	EXPECT_TRUE( unsized.trigger.quits ); EXPECT_EQ( unsized.size.x, 0u );
})
