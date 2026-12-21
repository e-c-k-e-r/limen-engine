// a baker's settings from its file (`test Baking`)
#include "behavior.h"
#include <uf/utils/tests/tests.h>
#include <uf/engine/property/property.h>
#include <uf/engine/description/description.h>

namespace {
	uf::Serializer parsed( const char* text ) { uf::Serializer json; json.deserialize( uf::stl::string( text ) ); return json; }
}

// a one-number resolution is a square page, `trigger.quit` is `quits` in a model's older file, at least one layer; unset fields are the
// renderer's own, and it writes back in the table's forms (`test Baking`)
TEST(Baking_ABakersFileIsReadAndWrittenInTheTablesForms, {
	uf::Object self;
	ext::BakingBehavior::Metadata metadata;
	auto json = ::parsed( R"({ "baking": { "enabled": true, "resolution": 2048, "shadows": 8192, "layers": 0, "samples": 32, "rays": false,
		"trigger": { "mode": "rendered", "quit": false }, "output": "./lightmap.%i.png", "root": "/models/x/", "dilate": 4, "settle": 2 } })" );
	uf::description::read( json, metadata );
	metadata.loaded();
	EXPECT_EQ( metadata.size.x, 2048u ); EXPECT_EQ( metadata.size.y, 2048u );
	EXPECT_EQ( metadata.max.shadows, size_t( 8192 ) ); EXPECT_EQ( metadata.max.layers, size_t( 1 ) );
	EXPECT_EQ( metadata.desc.samples, 32u ); EXPECT_EQ( metadata.desc.bounces, uf::renderer::BakeDesc{}.bounces ); EXPECT_FALSE( metadata.desc.rays );
	EXPECT_FALSE( metadata.trigger.quits ); EXPECT_EQ( metadata.trigger.mode, uf::stl::string( "rendered" ) );
	EXPECT_EQ( metadata.file, uf::stl::string( "./lightmap.%i.png" ) ); EXPECT_EQ( metadata.root, uf::stl::string( "/models/x/" ) );
	EXPECT_EQ( metadata.dilate, size_t( 4 ) );
	EXPECT_NEAR( metadata.start.settle, 2.0f, 1.0e-6f ); EXPECT_NEAR( metadata.start.wait, 30.0f, 1.0e-6f );

	uf::Serializer saved;
	uf::property::save( metadata, saved, true );
	EXPECT_EQ( saved["baking"]["resolution"].size(), size_t( 2 ) );
	EXPECT_FALSE( saved["baking"]["trigger"]["quits"].as<bool>( true ) );
	ext::BakingBehavior::Metadata again;
	uf::description::read( saved, again );
	again.loaded();
	for ( const auto& property : ext::BakingBehavior::Metadata::properties().properties ) EXPECT_TRUE( property.codec->equal( property.in( &metadata ), property.in( &again ) ) );

	// `quits` wins over `quit`; an unset resolution stays 0, the renderer's
	ext::BakingBehavior::Metadata both;
	auto bothJson = ::parsed( R"({ "baking": { "trigger": { "quit": false, "quits": true } } })" );
	uf::description::read( bothJson, both );
	both.loaded();
	EXPECT_TRUE( both.trigger.quits ); EXPECT_EQ( both.size.x, 0u );
})
