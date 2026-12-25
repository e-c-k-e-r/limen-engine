#include <limen/engine/description/description.h>
#include <limen/engine/audio/music/behavior.h>
#include "../emitter/behavior.h"

#include <limen/utils/tests/tests.h>
#include <limen/engine/object/object.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/utils/math/transform.h>

// a song plays its sections in turn from the first: each its plays, what follows chosen as one begins by its events, begin then the listener's
// theme, and queued as what plays ends; a zone's theme chooses as the player's head comes into it, heard once what plays ends (`test Music`)
TEST_WHEN(Music_ASongsSectionsPlayInTurnAsTheirEventsAndTheListenersThemeChoose, !limen::scene::scenes.empty() && !limen::scene::current().findByName( "Player" ), {
	auto& scene = limen::scene::current();
	auto* player = new limen::Object;
	scene.addChild( *player );
	player->setName( "Player" );
	auto* song = new limen::Object;
	scene.addChild( *song );
	song->setName( "zz music test" );
	ext::json::Value description;
	ext::json::decode( description, limen::stl::string( R"({ "music": { "song": "s", "songs": { "s": {
		"events": [ { "event": "theme danger", "gotos": [ { "section": 2, "probability": 100 } ] } ],
		"sections": [
			{ "sound": "SND://songs/empty.wav", "events": [ { "event": "begin", "gotos": [ { "section": 0, "probability": 100 } ] }, { "event": "theme calm", "gotos": [ { "section": 1, "probability": 100 } ] } ] },
			{ "sound": "SND://songs/calm.wav", "plays": 2, "events": [ { "event": "begin", "gotos": [ { "section": 0, "probability": 100 } ] } ] },
			{ "events": [ { "event": "theme danger", "gotos": [ { "section": 3, "probability": 100 } ] } ] },
			{ "sound": "SND://songs/danger.wav" }
		] } }, "zones": [ { "position": [ 10, 0, 0 ], "radius": 2, "theme": "CALM" }, { "position": [ 20, 0, 0 ], "radius": 2, "theme": "danger" } ] } })" ) );
	limen::description::describe( *song, description );
	limen::instantiator::attach( "MusicBehavior", *song );
	song->initialize();
	limen::stl::vector<limen::stl::string> played, queued; // its emitter's requests, hooks named by its uid, set once initialized
	song->addHook( "sound:PlayTrack.%UID%", [&]( limen::AudioEmitterBehavior::Track& track ){ played.emplace_back( track.filename ); } );
	song->addHook( "sound:QueueTrack.%UID%", [&]( limen::AudioEmitterBehavior::Track& track ){ queued.emplace_back( track.filename ); } );
	const auto ended = [&]{ song->callHook( "sound:TrackEnded.%UID%", limen::AudioEmitterBehavior::Track{} ); };
	const auto last = [&]{ return queued.empty() ? limen::stl::string() : queued.back(); };

	song->callHook( "music:Look.%UID%" ); // found: its first section
	EXPECT_EQ( played.size(), (size_t) 1 );
	if ( played.size() == 1 ) EXPECT_EQ( played[0], limen::stl::string( "SND://songs/empty.wav" ) );
	ended(); // begin: itself again
	EXPECT_EQ( last(), limen::stl::string( "SND://songs/empty.wav" ) );
	player->getComponent<pod::Transform<>>().position = { 9, 0, 0 };
	song->callHook( "music:Look.%UID%" ); // its theme chooses, nothing cut
	song->callHook( "music:Look.%UID%" ); // still the last zone: not again
	EXPECT_EQ( played.size(), (size_t) 1 );
	EXPECT_EQ( queued.size(), (size_t) 1 );
	ended(); // calm, twice
	ended();
	EXPECT_EQ( queued.size(), (size_t) 3 );
	if ( queued.size() == 3 ) { EXPECT_EQ( queued[1], limen::stl::string( "SND://songs/calm.wav" ) ); EXPECT_EQ( queued[2], queued[1] ); }
	ended(); // begin: the first again, whose theme event chooses calm again as it begins
	EXPECT_EQ( last(), limen::stl::string( "SND://songs/empty.wav" ) );
	ended();
	EXPECT_EQ( last(), limen::stl::string( "SND://songs/calm.wav" ) );
	player->getComponent<pod::Transform<>>().position = { 20, 0, 0 };
	song->callHook( "music:Look.%UID%" ); // the song's event of its theme: after calm's plays, the soundless one, passed through to danger
	ended();
	ended();
	EXPECT_EQ( last(), limen::stl::string( "SND://songs/danger.wav" ) );
	ended(); // none of its own: the song's, through the soundless one again
	EXPECT_EQ( last(), limen::stl::string( "SND://songs/danger.wav" ) );
	EXPECT_EQ( played.size(), (size_t) 1 );

	song->queueDeletion();
	player->queueDeletion();
})

// a theme from the start (`music.theme`): the first section's own choice by it, the music under way from the spawn without a zone (`test Music`)
TEST_WHEN(Music_AStartingThemeChoosesFromTheFirstSectionOn, !limen::scene::scenes.empty() && !limen::scene::current().findByName( "Player" ), {
	auto& scene = limen::scene::current();
	auto* player = new limen::Object;
	scene.addChild( *player );
	player->setName( "Player" );
	auto* music = new limen::Object;
	scene.addChild( *music );
	music->setName( "zz music theme test" );
	ext::json::Value description;
	ext::json::decode( description, limen::stl::string( R"({ "music": { "song": "s", "theme": "Calm", "songs": { "s": { "sections": [
		{ "sound": "SND://songs/empty.wav", "events": [ { "event": "begin", "gotos": [ { "section": 0, "probability": 100 } ] }, { "event": "theme calm", "gotos": [ { "section": 1, "probability": 100 } ] } ] },
		{ "sound": "SND://songs/calm.wav" }
	] } } } })" ) );
	limen::description::describe( *music, description );
	limen::instantiator::attach( "MusicBehavior", *music );
	music->initialize();
	limen::stl::vector<limen::stl::string> queued;
	music->addHook( "sound:QueueTrack.%UID%", [&]( limen::AudioEmitterBehavior::Track& track ){ queued.emplace_back( track.filename ); } );
	music->callHook( "music:Look.%UID%" ); // its first section, the theme already the listener's
	music->callHook( "sound:TrackEnded.%UID%", limen::AudioEmitterBehavior::Track{} );
	EXPECT_EQ( queued.size(), (size_t) 1 );
	if ( queued.size() == 1 ) EXPECT_EQ( queued[0], limen::stl::string( "SND://songs/calm.wav" ) );

	music->queueDeletion();
	player->queueDeletion();
})
