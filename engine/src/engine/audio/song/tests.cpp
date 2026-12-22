#include <limen/engine/description/description.h>
#include "behavior.h"
#include "../emitter/behavior.h"

#include <limen/utils/tests/tests.h>
#include <limen/engine/object/object.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/utils/math/transform.h>

// a song plays its sections in turn as its events go: "begin" once the player is found, the likely next queued, a section repeated its loop count,
// its end event queued after it, a theme's event as the player enters a marker (`test Song`)
TEST_WHEN(Song_ItsSectionsPlayAsItsEventsGoAndAsThePlayerComesIntoAPlace, !limen::scene::scenes.empty() && !limen::scene::current().findByName( "Player" ), {
	auto& scene = limen::scene::current();
	auto* player = new limen::Object;
	scene.addChild( *player );
	player->setName( "Player" );
	auto* song = new limen::Object;
	scene.addChild( *song );
	song->setName( "zz song test" );
	ext::json::Value description;
	ext::json::decode( description, limen::stl::string( R"({ "music": { "song": "s", "songs": { "s": {
		"events": [ { "event": "begin", "gotos": [ { "section": 0, "probability": 100 } ] }, { "event": "theme danger", "gotos": [ { "section": 2, "probability": 100 } ] } ],
		"sections": [
			{ "samples": [ "Intro" ], "loop_count": 1, "events": [ { "event": "", "gotos": [ { "section": 1, "probability": 100 } ] } ] },
			{ "samples": [ "calm.wav" ], "events": [ { "event": "", "gotos": [ { "section": 1, "probability": 100 } ] } ] },
			{ "samples": [ "Danger" ] }
		] } }, "markers": [ { "position": [ 10, 0, 0 ], "radius": 2, "theme": "DANGER" } ] } })" ) );
	limen::description::describe( *song, description );
	limen::instantiator::attach( "SongBehavior", *song );
	song->initialize();
	limen::stl::vector<limen::stl::string> played, queued; // its emitter's requests, hooks named by its uid, set once initialized
	song->addHook( "sound:PlayTrack.%UID%", [&]( limen::AudioEmitterBehavior::Track& track ){ played.emplace_back( track.filename ); } );
	song->addHook( "sound:QueueTrack.%UID%", [&]( limen::AudioEmitterBehavior::Track& track ){ queued.emplace_back( track.filename ); } );

	song->callHook( "song:Look.%UID%" ); // found: "begin"
	EXPECT_EQ( played.size(), (size_t) 1 );
	EXPECT_EQ( queued.size(), (size_t) 1 );
	if ( played.size() == 1 ) EXPECT_EQ( played[0], limen::stl::string( "SND://songs/intro.wav" ) );
	if ( queued.size() == 1 ) EXPECT_EQ( queued[0], limen::stl::string( "SND://songs/intro.wav" ) ); // its loop
	song->callHook( "sound:TrackEnded.%UID%", limen::AudioEmitterBehavior::Track{} ); // repeated
	song->callHook( "sound:TrackEnded.%UID%", limen::AudioEmitterBehavior::Track{} ); // its end: the next
	EXPECT_EQ( queued.size(), (size_t) 3 );
	if ( queued.size() == 3 ) { EXPECT_EQ( queued[1], limen::stl::string( "SND://songs/intro.wav" ) ); EXPECT_EQ( queued[2], limen::stl::string( "SND://songs/calm.wav" ) ); }
	song->callHook( "song:Look.%UID%" ); // outside the marker: nothing
	EXPECT_EQ( played.size(), (size_t) 1 );
	player->getComponent<pod::Transform<>>().position = { 9, 0, 0 };
	song->callHook( "song:Look.%UID%" ); // entering: its theme, now
	EXPECT_EQ( played.size(), (size_t) 2 );
	if ( played.size() == 2 ) EXPECT_EQ( played[1], limen::stl::string( "SND://songs/danger.wav" ) );
	song->callHook( "song:Look.%UID%" ); // still inside: not again
	EXPECT_EQ( played.size(), (size_t) 2 );
	EXPECT_EQ( queued.size(), (size_t) 3 ); // danger has no end event

	song->queueDeletion();
	player->queueDeletion();
})
