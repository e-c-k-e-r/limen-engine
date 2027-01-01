#include <limen/engine/audio/music/behavior.h>
#include "../emitter/behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/init/init.h>
#include <limen/utils/math/random.h>

#include <algorithm>
#include <cstdlib>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::MusicBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::MusicBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::MusicBehavior::State;
	using Song = limen::MusicBehavior::Song;
	using Section = limen::MusicBehavior::Section;
	using Event = limen::MusicBehavior::Event;
	constexpr float LOOK = 0.1f, WAIT = 0.5f; // seconds between polls for the player, and while there is none
	constexpr int PAST = 16; // max soundless sections passed in a row: a song looping back to one is not followed round

	const Song* songOf( const State& m ) { const auto it = m.songs.find( m.song ); return it != m.songs.end() ? &it->second : nullptr; }
	const Section* sectionOf( const Song& song, int32_t index ) { return 0 <= index && index < (int32_t) song.sections.size() ? &song.sections[index] : nullptr; }
	// the last begun section's event of exactly the name, else its song's, picks what follows it by chance; a roll past the gotos' sum keeps it
	void event( State& m, const Song& song, const limen::stl::string& name ) {
		const auto find = [&]( const limen::stl::vector<Event>& events ) -> const Event* {
			for ( const auto& event : events ) if ( event.event == name ) return &event;
			return nullptr;
		};
		const Event* found = nullptr;
		if ( const auto* section = ::sectionOf( song, m.run.section ) ) found = find( section->events );
		if ( !found ) found = find( song.events );
		if ( !found ) return;
		const int32_t roll = (int32_t) limen::random::sound.below( 100 );
		int32_t total = 0;
		for ( const auto& go : found->gotos ) if ( roll < ( total += go.probability ) ) { m.run.next = go.section; return; }
	}
	// the listener takes on a theme (lowercased), which chooses what follows what plays
	void theme( State& m, const Song& song, const limen::stl::string& theme ) {
		m.run.theme = limen::string::lowercase( theme );
		::event( m, song, "theme " + m.run.theme );
	}
	void track( limen::Object& self, const char* hook, const limen::stl::string& file ) {
		limen::AudioEmitterBehavior::Track track;
		track.filename = file;
		track.loop = 0;
		self.callHook( hook, track );
	}
	// a section begins: the one after it follows unless its events choose another; its sound played now or queued after what plays
	// a soundless one passes straight to what follows it
	void begin( limen::Object& self, State& m, const Song& song, int32_t index, bool now ) {
		for ( int past = 0; past < PAST; ++past ) {
			const auto* section = ::sectionOf( song, index );
			if ( !section ) return;
			m.run.section = index;
			m.run.next = index + 1;
			m.run.plays = std::max<uint32_t>( section->plays, 1 );
			::event( m, song, "begin" );
			if ( !m.run.theme.empty() ) ::event( m, song, "theme " + m.run.theme );
			if ( !section->sound.empty() ) { ::track( self, now ? "sound:PlayTrack.%UID%" : "sound:QueueTrack.%UID%", section->sound ); return; }
			index = m.run.next;
		}
	}
	// where the player hears from: its camera, else itself
	pod::Vector3f headOf( limen::Entity& player ) {
		pod::Transform<> transform = player.hasComponent<pod::Camera>() ? player.getComponent<pod::Camera>().transform : player.getComponent<pod::Transform<>>();
		return limen::transform::flatten( transform ).position;
	}
	// polls the player: the song starts once it is found; a zone it was not the last one in gives its theme as its head comes within it
	void look( limen::Object& self ) {
		auto& m = self.getComponent<State>();
		const auto* song = ::songOf( m );
		if ( !song ) return;
		auto* player = limen::scene::current().findByName( "Player" );
		if ( !player ) { self.queueHook( "music:Look.%UID%", WAIT ); return; }
		if ( m.run.section < 0 ) {
			if ( m.run.theme.empty() && !m.theme.empty() ) m.run.theme = limen::string::lowercase( m.theme ); // its first section already chooses by it
			::begin( self, m, *song, 0, true );
		}
		const auto at = ::headOf( *player );
		for ( int32_t i = 0; i < (int32_t) m.zones.size(); ++i ) {
			const auto& zone = m.zones[i];
			const auto offset = at - zone.position;
			if ( i == m.run.zone || limen::vector::dot( offset, offset ) >= zone.radius * zone.radius ) continue;
			m.run.zone = i;
			::theme( m, *song, zone.theme );
		}
		self.queueHook( "music:Look.%UID%", LOOK );
	}
	static limen::init::Registration musicProperties( []{ limen::property::bind<limen::MusicBehavior::State>(); } );
}

void limen::MusicBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	limen::record::allow( TYPE_HASH( State ) ); // it follows the player: a recreated one starts over
	if ( !::songOf( m ) ) return;
	// what plays is about to end: again while it has plays left, else what follows it
	this->addHook( "sound:TrackEnded.%UID%", [&]( limen::AudioEmitterBehavior::Track& ){
		const auto* song = ::songOf( m );
		const auto* section = song ? ::sectionOf( *song, m.run.section ) : nullptr;
		if ( !section ) return;
		if ( m.run.plays > 1 ) { --m.run.plays; ::track( self, "sound:QueueTrack.%UID%", section->sound ); }
		else ::begin( self, m, *song, m.run.next, false );
	});
	this->addHook( "music:Look.%UID%", [&](){ ::look( self ); } );
	this->queueHook( "music:Look.%UID%", 0.0f );

	// a map's or a script's say in what follows
	limen::io::attach( self );
	const auto in = [&]( const char* name, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, limen::io::Kind::STRING, description, handler } ); };
	in( "Event", "an event of the song chooses what follows what plays", []( limen::Entity& e, const limen::io::Message& msg ) {
		auto& m = e.getComponent<State>();
		if ( const auto* song = ::songOf( m ) ) ::event( m, *song, msg.parameter.text );
	} );
	in( "Theme", "the listener takes on the theme, which chooses what follows what plays", []( limen::Entity& e, const limen::io::Message& msg ) {
		auto& m = e.getComponent<State>();
		m.run.zone = -1;
		if ( const auto* song = ::songOf( m ) ) ::theme( m, *song, msg.parameter.text );
	} );
}
void limen::MusicBehavior::tick( limen::Object& self ) {}
void limen::MusicBehavior::render( limen::Object& self ) {}
void limen::MusicBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::MusicBehavior::Goto::properties() {
	using Self = limen::MusicBehavior::Goto;
	static const auto table = limen::property::table<Self>( "goto", {
		LIMEN_PROPERTY( section, "section", "target section (index in the song)" ),
		LIMEN_PROPERTY( probability, "probability", "chance, hundredths (summed per event)" ).range( 0, 100 ),
	} );
	return table;
}
const limen::property::Table& limen::MusicBehavior::Event::properties() {
	using Self = limen::MusicBehavior::Event;
	static const auto table = limen::property::table<Self>( "event", {
		LIMEN_PROPERTY( event, "event", "begin = a section begins, theme <name> = it begins or the listener takes on the theme, else an Event input's" ),
		LIMEN_PROPERTY( gotos, "gotos", "targets, by chance" ),
	} );
	return table;
}
const limen::property::Table& limen::MusicBehavior::Section::properties() {
	using Self = limen::MusicBehavior::Section;
	static const auto table = limen::property::table<Self>( "section", {
		LIMEN_PROPERTY( sound, "sound", "what it plays, a sound ref; none: it passes on" ).file(),
		LIMEN_PROPERTY( plays, "plays", "times its sound plays (none: once)" ),
		LIMEN_PROPERTY( events, "events", "what follows it, by event; else the song's" ),
	} );
	return table;
}
const limen::property::Table& limen::MusicBehavior::Song::properties() {
	using Self = limen::MusicBehavior::Song;
	static const auto table = limen::property::table<Self>( "song", {
		LIMEN_PROPERTY( events, "events", "what follows a section without the event" ),
		LIMEN_PROPERTY( sections, "sections", "sections, the first played first" ),
	} );
	return table;
}
const limen::property::Table& limen::MusicBehavior::Zone::properties() {
	using Self = limen::MusicBehavior::Zone;
	static const auto table = limen::property::table<Self>( "zone", {
		LIMEN_PROPERTY( position, "position", "position" ),
		LIMEN_PROPERTY( radius, "radius", "radius, metres" ).min( 0 ),
		LIMEN_PROPERTY( theme, "theme", "the listener's theme once within it" ),
	} );
	return table;
}
const limen::property::Table& limen::MusicBehavior::State::properties() {
	using Self = limen::MusicBehavior::State;
	static const auto table = limen::property::table<Self>( "music", {
		LIMEN_PROPERTY( song, "music.song", "song to play" ),
		LIMEN_PROPERTY( songs, "music.songs", "songs by name: sections and events" ),
		LIMEN_PROPERTY( zones, "music.zones", "theme zones: position, radius, theme" ),
		LIMEN_PROPERTY( theme, "music.theme", "the listener's theme from the start (e.g. begin); none: from the first zone or Theme input" ),
	} );
	return table;
}
