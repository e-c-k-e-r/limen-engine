#include "behavior.h"
#include <uf/engine/description/description.h>

#include <uf/engine/record/entity.h>
#include <uf/engine/property/entity.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/singletons/pre_main.h>

#include <cstdlib>

UF_BEHAVIOR_REGISTER_CPP(ext::SongBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::SongBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using Metadata = ext::SongBehavior::Metadata;
	using Song = ext::SongBehavior::Song;
	using Section = ext::SongBehavior::Section;
	using Event = ext::SongBehavior::Event;
	constexpr float LOOK = 0.1f, WAIT = 0.5f; // seconds between its looks for the player, and while there is none
	constexpr int PAST = 16; // sections of no sample gone past in a row at most (a song whose end goes back to one is not followed round)

	const Song* songOf( const Metadata& m ) { const auto it = m.songs.find( m.song ); return it != m.songs.end() ? &it->second : nullptr; }
	const Section* sectionOf( const Song& song, int32_t index ) { return 0 <= index && index < (int32_t) song.sections.size() ? &song.sections[index] : nullptr; }
	// a section's sample (its first): songs/<sample>.wav of the game's sounds
	uf::stl::string sampleOf( const Section& section ) {
		if ( section.samples.empty() ) return "";
		auto file = "SND://songs/" + uf::string::lowercase( section.samples.front() );
		if ( !file.ends_with( ".wav" ) ) file += ".wav";
		return file;
	}
	// the first event of a section of exactly a name, else of its song's
	const Event* eventOf( const Song& song, int32_t index, const uf::stl::string& name, const uf::stl::string& also ) {
		const auto find = [&]( const uf::stl::vector<Event>& events ) -> const Event* {
			for ( const auto& event : events ) if ( event.event == name || event.event == also ) return &event;
			return nullptr;
		};
		if ( const auto* section = sectionOf( song, index ) ) if ( const auto* found = find( section->events ) ) return found;
		return find( song.events );
	}
	// what is likely to play after a section: itself again while its loops last, else the first place its end goes
	bool next( const Song& song, int32_t index, uint32_t loop, int32_t& out ) {
		const auto* section = sectionOf( song, index );
		if ( !section ) return false;
		if ( section->loops > 0 && loop < section->loops ) { out = index; return true; }
		const auto* end = ::eventOf( song, index, "", "" );
		if ( !end || end->gotos.empty() ) return false;
		out = end->gotos.front().section;
		return true;
	}
	void track( uf::Object& self, const char* hook, const uf::stl::string& file, bool loop ) {
		ext::json::Value payload;
		payload["filename"] = file;
		payload["layer"] = 1;
		if ( !loop ) payload["loop"] = false;
		self.callHook( hook, payload );
	}

	void event( uf::Object& self, Metadata& m, const Song& song, const uf::stl::string& name, int past = 0 );
	// a section played now (what is likely next queued after it), or queued after what plays; one of no sample is gone past as its end says
	void play( uf::Object& self, Metadata& m, const Song& song, int32_t index, bool queued, int past = 0 ) {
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
		const auto queue = then ? ::sampleOf( *then ) : uf::stl::string();
		if ( !queue.empty() ) ::track( self, "sound:QueueTrack.%UID%", queue, true );
	}
	// an event of what plays (its section's, else its song's): where it goes, by chance; a named one plays it now, a section's end queues it
	void event( uf::Object& self, Metadata& m, const Song& song, const uf::stl::string& name, int past ) {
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
	// where the player is: its begin once it is found, a theme as it comes into a marker's place (each again with its begin)
	void look( uf::Object& self ) {
		auto& m = self.getComponent<Metadata>();
		const auto* song = ::songOf( m );
		if ( !song ) return;
		auto* player = uf::scene::getCurrentScene().findByName( "Player" );
		if ( !player ) { self.queueHook( "song:Look.%UID%", WAIT ); return; }
		const auto at = player->getComponent<pod::Transform<>>().position;
		const bool first = !m.run.begun;
		if ( first ) { m.run.begun = true; ::event( self, m, *song, "begin" ); }
		m.run.inside.resize( m.markers.size(), 0 );
		for ( size_t i = 0; i < m.markers.size(); ++i ) {
			const auto& marker = m.markers[i];
			const bool in = uf::vector::distance( at, marker.position ) <= marker.radius;
			if ( in && ( !m.run.inside[i] || first ) ) { m.run.inside[i] = 1; ::event( self, m, *song, uf::string::lowercase( marker.theme ) ); }
			else if ( !in ) m.run.inside[i] = 0;
		}
		self.queueHook( "song:Look.%UID%", LOOK );
	}
	static uf::StaticInitialization songProperties( []{ uf::property::bind<ext::SongBehavior::Metadata>(); } );
}

void ext::SongBehavior::initialize( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	uf::description::load( self, m );
	uf::record::allow( TYPE_HASH( Metadata ) ); // (what it plays follows the player: it begins again where it is made again)
	if ( !::songOf( m ) ) return;
	// a section played to its end: again while its loops last, else where its end goes
	this->addHook( "sound:TrackEnded.%UID%", [&]( ext::json::Value& ){
		const auto* song = ::songOf( m );
		const auto* section = song ? ::sectionOf( *song, m.run.section ) : nullptr;
		if ( !section ) return;
		if ( section->loops == 0 || m.run.loop >= section->loops ) { m.run.loop = 0; ::event( self, m, *song, "" ); }
		else { ++m.run.loop; ::play( self, m, *song, m.run.section, true ); }
	});
	this->addHook( "song:Look.%UID%", [&](){ ::look( self ); } );
	this->queueHook( "song:Look.%UID%", 0.0f );
}
void ext::SongBehavior::tick( uf::Object& self ) {}
void ext::SongBehavior::render( uf::Object& self ) {}
void ext::SongBehavior::destroy( uf::Object& self ) {}
#undef this

const uf::property::Table& ext::SongBehavior::Goto::properties() {
	using Self = ext::SongBehavior::Goto;
	static const auto table = uf::property::table<Self>( "goto", {
		UF_PROPERTY( section, "section", "target section (index in the song)" ),
		UF_PROPERTY( probability, "probability", "chance, hundredths (summed per event)" ).range( 0, 100 ),
	} );
	return table;
}
const uf::property::Table& ext::SongBehavior::Event::properties() {
	using Self = ext::SongBehavior::Event;
	static const auto table = uf::property::table<Self>( "event", {
		UF_PROPERTY( event, "event", "none = section end, theme (theme <name>), or begin" ),
		UF_PROPERTY( flags, "flags", "the game's" ),
		UF_PROPERTY( gotos, "gotos", "targets, by chance" ),
	} );
	return table;
}
const uf::property::Table& ext::SongBehavior::Section::properties() {
	using Self = ext::SongBehavior::Section;
	static const auto table = uf::property::table<Self>( "section", {
		UF_PROPERTY( id, "id", "the game's" ),
		UF_PROPERTY( volume, "volume", "the game's (not applied)" ),
		UF_PROPERTY( loops, "loop_count", "repeats before it ends" ).was( "loopCount" ),
		UF_PROPERTY( samples, "samples", "samples (first played): songs/<sample>.wav" ),
		UF_PROPERTY( events, "events", "event handlers; else the song's" ),
	} );
	return table;
}
const uf::property::Table& ext::SongBehavior::Song::properties() {
	using Self = ext::SongBehavior::Song;
	static const auto table = uf::property::table<Self>( "song", {
		UF_PROPERTY( events, "events", "default event handlers" ),
		UF_PROPERTY( sections, "sections", "sections, played as events go" ),
	} );
	return table;
}
const uf::property::Table& ext::SongBehavior::Marker::properties() {
	using Self = ext::SongBehavior::Marker;
	static const auto table = uf::property::table<Self>( "marker", {
		UF_PROPERTY( position, "position", "position" ),
		UF_PROPERTY( radius, "radius", "radius, metres" ).min( 0 ),
		UF_PROPERTY( theme, "theme", "theme on player entry" ),
	} );
	return table;
}
const uf::property::Table& ext::SongBehavior::Metadata::properties() {
	using Self = ext::SongBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "music", {
		UF_PROPERTY( song, "music.song", "song to play" ),
		UF_PROPERTY( songs, "music.songs", "songs by name: sections and events" ),
		UF_PROPERTY( markers, "music.markers", "theme markers: position, radius, theme" ),
	} );
	return table;
}
