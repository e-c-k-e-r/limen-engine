#include "behavior.h"
#include "../emitter/behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/singletons/pre_main.h>

#include <cstdlib>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::SongBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::SongBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::SongBehavior::State;
	using Song = limen::SongBehavior::Song;
	using Section = limen::SongBehavior::Section;
	using Event = limen::SongBehavior::Event;
	constexpr float LOOK = 0.1f, WAIT = 0.5f; // seconds between polls for the player, and while there is none
	constexpr int PAST = 16; // max sampleless sections skipped in a row: a song looping back to one is not followed round

	const Song* songOf( const State& m ) { const auto it = m.songs.find( m.song ); return it != m.songs.end() ? &it->second : nullptr; }
	const Section* sectionOf( const Song& song, int32_t index ) { return 0 <= index && index < (int32_t) song.sections.size() ? &song.sections[index] : nullptr; }
	// a section's first sample: songs/<sample>.wav of the game's sounds
	limen::stl::string sampleOf( const Section& section ) {
		if ( section.samples.empty() ) return "";
		auto file = "SND://songs/" + limen::string::lowercase( section.samples.front() );
		if ( !file.ends_with( ".wav" ) ) file += ".wav";
		return file;
	}
	// a section's first event of exactly a name, else its song's
	const Event* eventOf( const Song& song, int32_t index, const limen::stl::string& name, const limen::stl::string& also ) {
		const auto find = [&]( const limen::stl::vector<Event>& events ) -> const Event* {
			for ( const auto& event : events ) if ( event.event == name || event.event == also ) return &event;
			return nullptr;
		};
		if ( const auto* section = sectionOf( song, index ) ) if ( const auto* found = find( section->events ) ) return found;
		return find( song.events );
	}
	// the likely next section: itself while its loops last, else its end event's first goto
	bool next( const Song& song, int32_t index, uint32_t loop, int32_t& out ) {
		const auto* section = sectionOf( song, index );
		if ( !section ) return false;
		if ( section->loops > 0 && loop < section->loops ) { out = index; return true; }
		const auto* end = ::eventOf( song, index, "", "" );
		if ( !end || end->gotos.empty() ) return false;
		out = end->gotos.front().section;
		return true;
	}
	void track( limen::Object& self, const char* hook, const limen::stl::string& file, bool loop ) {
		limen::AudioEmitterBehavior::Track track;
		track.filename = file;
		if ( !loop ) track.loop = 0;
		self.callHook( hook, track );
	}

	void event( limen::Object& self, State& m, const Song& song, const limen::stl::string& name, int past = 0 );
	// a section played now with the likely next queued, or queued after what plays; a sampleless one is skipped via its end event
	void play( limen::Object& self, State& m, const Song& song, int32_t index, bool queued, int past = 0 ) {
		const auto* section = ::sectionOf( song, index );
		if ( !section ) return;
		m.run.section = index;
		const auto file = ::sampleOf( *section );
		if ( file.empty() ) { if ( past < PAST ) ::event( self, m, song, "", past + 1 ); return; }
		if ( queued ) { ::track( self, "sound:QueueTrack.%UID%", file, true ); return; }
		::track( self, "sound:PlayTrack.%UID%", file, false );
		int32_t after = 0;
		if ( !::next( song, index, m.run.loop, after ) ) return;
		const auto* then = ::sectionOf( song, after );
		const auto queue = then ? ::sampleOf( *then ) : limen::stl::string();
		if ( !queue.empty() ) ::track( self, "sound:QueueTrack.%UID%", queue, true );
	}
	// an event of the playing section, else its song, picks a goto by chance; a named event plays it now, a section end queues it
	void event( limen::Object& self, State& m, const Song& song, const limen::stl::string& name, int past ) {
		const auto* found = ::eventOf( song, m.run.section, name, "theme " + name );
		if ( !found || found->gotos.empty() ) return;
		const int32_t roll = std::rand() % 100;
		int32_t total = 0, target = found->gotos.front().section;
		for ( const auto& go : found->gotos ) {
			total += go.probability;
			if ( roll < total ) { target = go.section; break; }
		}
		if ( !name.empty() ) { m.run.loop = 0; ::play( self, m, song, target, false, past ); }
		else ::play( self, m, song, target, true, past );
	}
	// polls the player: "begin" once found, a theme on entering a marker; markers it starts inside fire with the begin
	void look( limen::Object& self ) {
		auto& m = self.getComponent<State>();
		const auto* song = ::songOf( m );
		if ( !song ) return;
		auto* player = limen::scene::current().findByName( "Player" );
		if ( !player ) { self.queueHook( "song:Look.%UID%", WAIT ); return; }
		const auto at = player->getComponent<pod::Transform<>>().position;
		const bool first = !m.run.begun;
		if ( first ) { m.run.begun = true; ::event( self, m, *song, "begin" ); }
		m.run.inside.resize( m.markers.size(), 0 );
		for ( size_t i = 0; i < m.markers.size(); ++i ) {
			const auto& marker = m.markers[i];
			const bool in = limen::vector::distance( at, marker.position ) <= marker.radius;
			if ( in && ( !m.run.inside[i] || first ) ) { m.run.inside[i] = 1; ::event( self, m, *song, limen::string::lowercase( marker.theme ) ); }
			else if ( !in ) m.run.inside[i] = 0;
		}
		self.queueHook( "song:Look.%UID%", LOOK );
	}
	static limen::StaticInitialization songProperties( []{ limen::property::bind<limen::SongBehavior::State>(); } );
}

void limen::SongBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	limen::record::allow( TYPE_HASH( State ) ); // it follows the player: a recreated song starts over
	if ( !::songOf( m ) ) return;
	// a section ended: again while its loops last, else its end event
	this->addHook( "sound:TrackEnded.%UID%", [&]( limen::AudioEmitterBehavior::Track& ){
		const auto* song = ::songOf( m );
		const auto* section = song ? ::sectionOf( *song, m.run.section ) : nullptr;
		if ( !section ) return;
		if ( section->loops == 0 || m.run.loop >= section->loops ) { m.run.loop = 0; ::event( self, m, *song, "" ); }
		else { ++m.run.loop; ::play( self, m, *song, m.run.section, true ); }
	});
	this->addHook( "song:Look.%UID%", [&](){ ::look( self ); } );
	this->queueHook( "song:Look.%UID%", 0.0f );
}
void limen::SongBehavior::tick( limen::Object& self ) {}
void limen::SongBehavior::render( limen::Object& self ) {}
void limen::SongBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::SongBehavior::Goto::properties() {
	using Self = limen::SongBehavior::Goto;
	static const auto table = limen::property::table<Self>( "goto", {
		LIMEN_PROPERTY( section, "section", "target section (index in the song)" ),
		LIMEN_PROPERTY( probability, "probability", "chance, hundredths (summed per event)" ).range( 0, 100 ),
	} );
	return table;
}
const limen::property::Table& limen::SongBehavior::Event::properties() {
	using Self = limen::SongBehavior::Event;
	static const auto table = limen::property::table<Self>( "event", {
		LIMEN_PROPERTY( event, "event", "none = section end, theme (theme <name>), or begin" ),
		LIMEN_PROPERTY( flags, "flags", "the game's" ),
		LIMEN_PROPERTY( gotos, "gotos", "targets, by chance" ),
	} );
	return table;
}
const limen::property::Table& limen::SongBehavior::Section::properties() {
	using Self = limen::SongBehavior::Section;
	static const auto table = limen::property::table<Self>( "section", {
		LIMEN_PROPERTY( id, "id", "the game's" ),
		LIMEN_PROPERTY( volume, "volume", "the game's (not applied)" ),
		LIMEN_PROPERTY( loops, "loop_count", "repeats before it ends" ),
		LIMEN_PROPERTY( samples, "samples", "samples (first played): songs/<sample>.wav" ),
		LIMEN_PROPERTY( events, "events", "event handlers; else the song's" ),
	} );
	return table;
}
const limen::property::Table& limen::SongBehavior::Song::properties() {
	using Self = limen::SongBehavior::Song;
	static const auto table = limen::property::table<Self>( "song", {
		LIMEN_PROPERTY( events, "events", "default event handlers" ),
		LIMEN_PROPERTY( sections, "sections", "sections, played as events go" ),
	} );
	return table;
}
const limen::property::Table& limen::SongBehavior::Marker::properties() {
	using Self = limen::SongBehavior::Marker;
	static const auto table = limen::property::table<Self>( "marker", {
		LIMEN_PROPERTY( position, "position", "position" ),
		LIMEN_PROPERTY( radius, "radius", "radius, metres" ).min( 0 ),
		LIMEN_PROPERTY( theme, "theme", "theme on player entry" ),
	} );
	return table;
}
const limen::property::Table& limen::SongBehavior::State::properties() {
	using Self = limen::SongBehavior::State;
	static const auto table = limen::property::table<Self>( "music", {
		LIMEN_PROPERTY( song, "music.song", "song to play" ),
		LIMEN_PROPERTY( songs, "music.songs", "songs by name: sections and events" ),
		LIMEN_PROPERTY( markers, "music.markers", "theme markers: position, radius, theme" ),
	} );
	return table;
}
