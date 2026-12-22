// a nav mesh character's settings from its file (`test Agent`)
#include "behavior.h"
#include <limen/engine/description/description.h>
#include <limen/utils/tests/tests.h>
#include <limen/engine/property/property.h>

// a routine stop is a place name or { place, from, to }, a pause [ min, max ], a start "home", a personality traits or "random";
// each is written back in the form it was read, and a list at its own length (`test Agent`)
TEST(Agent_ACharactersFileIsWrittenBackInTheFormItWasRead, {
	limen::Object self;
	limen::NavAgentBehavior::State metadata;
	limen::Serializer json; json.deserialize( limen::stl::string( R"({ "agent": { "speed": 1.2, "idles": [ "a", "b" ], "start": "home", "home": "House 1",
		"wander": { "enabled": true, "pause": [ 3, 9 ], "places": [ "Plaza" ], "routine": [ "@home", { "place": "Shop", "from": 9, "to": 17 }, { "place": "Bar", "to": 2 } ] },
		"personality": { "sociable": 1.5, "persona": "grumpy" } } })" ) );
	limen::description::read( json, metadata );
	limen::NavAgentBehavior::loaded( metadata );
	const auto& settings = metadata.settings;
	EXPECT_NEAR( settings.speed, 1.2f, 1.0e-6f ); EXPECT_NEAR( settings.turn, 6.0f, 1.0e-6f );
	EXPECT_EQ( settings.idles.size(), size_t( 2 ) );
	EXPECT_EQ( settings.start, limen::stl::string( "home" ) );
	EXPECT_TRUE( settings.wander.enabled );
	EXPECT_NEAR( settings.wander.pause.x, 3.0f, 1.0e-6f ); EXPECT_NEAR( settings.wander.pause.y, 9.0f, 1.0e-6f );
	EXPECT_EQ( settings.wander.places.size(), size_t( 1 ) );
	const auto& routine = settings.wander.routine;
	EXPECT_EQ( routine.size(), size_t( 3 ) );
	if ( routine.size() == 3 ) {
		EXPECT_EQ( routine[0].place, limen::stl::string( "@home" ) ); EXPECT_FALSE( routine[0].timed );
		EXPECT_EQ( routine[1].place, limen::stl::string( "Shop" ) ); EXPECT_TRUE( routine[1].timed );
		EXPECT_NEAR( routine[1].from, 9.0f, 1.0e-6f ); EXPECT_NEAR( routine[1].to, 17.0f, 1.0e-6f );
		EXPECT_TRUE( routine[2].timed ); EXPECT_NEAR( routine[2].from, 0.0f, 1.0e-6f ); EXPECT_NEAR( routine[2].to, 2.0f, 1.0e-6f );
	}
	EXPECT_TRUE( settings.brain.traits ); EXPECT_FALSE( settings.brain.randomTraits );
	EXPECT_NEAR( settings.brain.character.sociable, 1.5f, 1.0e-6f ); EXPECT_NEAR( settings.brain.character.hardy, 1.0f, 1.0e-6f );
	EXPECT_EQ( settings.brain.character.persona, limen::stl::string( "grumpy" ) );

	ext::json::Value saved;
	limen::property::save( metadata, saved, true );
	EXPECT_EQ( saved["agent"]["start"].as<limen::stl::string>( "" ), limen::stl::string( "home" ) );
	EXPECT_TRUE( saved["agent"]["wander"]["routine"][0].is_string() );
	EXPECT_TRUE( saved["agent"]["wander"]["routine"][1].is_object() );
	EXPECT_EQ( saved["agent"]["wander"]["places"].size(), size_t( 1 ) );
	EXPECT_EQ( saved["agent"]["personality"]["persona"].as<limen::stl::string>( "" ), limen::stl::string( "grumpy" ) );
	limen::NavAgentBehavior::State again;
	limen::Serializer back; (ext::json::Value&) back = saved;
	limen::description::read( back, again );
	limen::NavAgentBehavior::loaded( again );
	for ( const auto& property : limen::NavAgentBehavior::State::properties().properties ) EXPECT_TRUE( property.codec->equal( property.in( &metadata ), property.in( &again ) ) );

	// a shorter list written over a longer one replaces it whole
	limen::NavAgentBehavior::State fewer;
	fewer.settings.idles = { "c" };
	limen::property::save( fewer, saved, true );
	EXPECT_EQ( saved["agent"]["idles"].size(), size_t( 1 ) );
	EXPECT_EQ( saved["agent"]["wander"]["routine"].size(), size_t( 0 ) );

	// "random": rolled from its name when it first thinks
	limen::NavAgentBehavior::State random;
	limen::Serializer randomJson; randomJson.deserialize( limen::stl::string( R"({ "agent": { "personality": "random" } })" ) );
	limen::description::read( randomJson, random );
	limen::NavAgentBehavior::loaded( random );
	EXPECT_TRUE( random.settings.brain.traits ); EXPECT_TRUE( random.settings.brain.randomTraits );
	ext::json::Value written;
	limen::property::save( random, written );
	EXPECT_EQ( written["agent"]["personality"].as<limen::stl::string>( "" ), limen::stl::string( "random" ) );
	EXPECT_FALSE( written["agent"].contains( "speed" ) ); // default
})

// a character's personality is set by property name, rebuilding its character on its next think (`test Agent`)
TEST(Agent_ACharactersPersonalityIsSetByItsPropertysName, {
	limen::Object self;
	auto& metadata = self.getComponent<limen::NavAgentBehavior::State>();
	metadata.characterSet = true;
	EXPECT_EQ( limen::property::set( self, "agent.personality", ext::json::Value( "random" ) ), limen::stl::string( "" ) );
	EXPECT_TRUE( metadata.settings.brain.randomTraits ); EXPECT_FALSE( metadata.characterSet );
	EXPECT_EQ( limen::property::set( self, "agent.start", ext::json::Value( "home" ) ), limen::stl::string( "" ) );
	EXPECT_FALSE( limen::property::set( self, "agent.start", ext::json::Value( "bed" ) ).empty() );
	EXPECT_EQ( limen::property::get( self, "agent.wander.pause" ).size(), size_t( 2 ) );
})
