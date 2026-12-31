#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/gui/gui.h>
#include <limen/engine/sound/sound.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/init/init.h>
#include <limen/utils/time/time.h>

#include <algorithm>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::LogBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::LogBehavior, ticks = true, renders = false, thread = "")
LIMEN_BEHAVIOR_REGISTER_CPP(limen::LogBookBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::LogBookBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::LogBehavior::State;
	using Kind = limen::io::Kind;

	void changed( limen::Entity& entity, const limen::property::Property& ) {}
	static limen::init::Registration logProperties( []{ limen::property::bind<limen::LogBehavior::State>( ::changed ); limen::property::bind<limen::LogBookBehavior::State>( ::changed ); } );

	limen::stl::string bitOf( const State& m ) { return "log:" + m.id; }
	limen::Entity* player() { return limen::scene::scenes.empty() ? nullptr : &limen::scene::current().getPlayer(); }
	// a caption's time when the sound's is not known: a reader's, 15 characters a second, no less than 4 s
	float secondsOf( float seconds, const limen::stl::string& title, const limen::stl::string& text ) { return seconds > 0.0f ? seconds : std::max( 4.0f, (float) ( title.size() + text.size() ) / 15.0f ); }
	// the strings' line breaks as the caption's
	limen::stl::string captioned( const limen::stl::string& text ) {
		limen::stl::string out;
		for ( size_t i = 0; i < text.size(); ++i ) {
			if ( text[i] == '\n' ) { if ( !out.empty() && i + 1 < text.size() ) out += "<cr>"; }
			else out += text[i];
		}
		return out;
	}
	// heard from the player and shown as its caption: a log's sound and words
	void heard( const limen::stl::string& sound, const limen::stl::string& titled, const limen::stl::string& written, float seconds ) {
		// (a voice on its own channel: the last log or mail still playing is cut, as Shock's one at a time)
		limen::sound::Resolved resolved;
		if ( auto* listener = ::player(); listener && !sound.empty() && limen::sound::resolve( sound, listener, resolved ) ) {
			resolved.channel = "log";
			limen::sound::play( *listener, resolved, { .spatial = false, .unique = true, .mix = "voice" } );
		}
		const auto title = ::captioned( titled ), text = ::captioned( written );
		if ( !title.empty() || !text.empty() ) limen::gui::caption( title.empty() ? text : text.empty() ? title : title + "<cr>" + text, ::secondsOf( seconds, titled, written ) );
	}
}

bool limen::LogBehavior::played( limen::Object& self ) {
	const auto& m = this->getComponent<State>();
	if ( m.id.empty() ) return false;
	auto* io = limen::io::stateOf( self );
	return io && limen::io::quest( *io, ::bitOf( m ) ) != 0;
}
bool limen::LogBehavior::play( limen::Object& self, size_t activator ) {
	auto& m = this->getComponent<State>();
	if ( played( self ) ) return false;
	if ( !m.id.empty() ) if ( auto* io = limen::io::stateOf( self ) ) limen::io::quest( *io, ::bitOf( m ), 1 );
	::heard( m.sound, m.title, m.text, m.seconds );
	// (kept in the player's book, to be read again)
	if ( auto* listener = ::player(); listener && !m.id.empty() && listener->hasComponent<limen::LogBookBehavior::State>() ) limen::LogBookBehavior::add( listener->as<limen::Object>(), m );
	limen::io::fire( self, "OnPlay", {}, activator );
	if ( m.take ) self.queueDeletion();
	return true;
}

void limen::LogBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	auto& links = limen::io::attach( self );
	const auto in = [&]( const char* name, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, Kind::NONE, description, handler } ); };
	const auto by = []( const limen::io::Message& msg ) { return msg.activator ? msg.activator : msg.caller; };
	in( "Play", "it is played to the player, unless it was", [=]( limen::Entity& e, const limen::io::Message& msg ) { play( e.as<limen::Object>(), by( msg ) ); } );
	if ( m.use ) in( "Use", "a use: it is played", [=]( limen::Entity& e, const limen::io::Message& msg ) { play( e.as<limen::Object>(), by( msg ) ); } );
	// Dark's link signals
	if ( !links.signals.empty() ) in( "TurnOn", "as Play", [=]( limen::Entity& e, const limen::io::Message& msg ) { play( e.as<limen::Object>(), by( msg ) ); } );
	limen::io::declare( self, limen::io::Output{ "OnPlay", Kind::NONE, "it is played" } );
}
// one played as the player comes into its body (its box in the world)
void limen::LogBehavior::tick( limen::Object& self ) {
	const auto& m = this->getComponent<State>();
	if ( !m.enter || !self.hasComponent<pod::PhysicsBody>() ) return;
	const auto& body = self.getComponent<pod::PhysicsBody>();
	auto* listener = ::player();
	if ( !body.world || !listener || !listener->hasComponent<pod::Transform<>>() ) return;
	const auto at = limen::transform::flatten( listener->getComponent<pod::Transform<>>() ).position;
	const auto& box = body.bounds;
	if ( at.x < box.min.x || at.y < box.min.y || at.z < box.min.z || at.x > box.max.x || at.y > box.max.y || at.z > box.max.z ) return;
	play( self, listener->uid() );
}
void limen::LogBehavior::render( limen::Object& self ) {}
void limen::LogBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::LogBehavior::State::properties() {
	using Self = limen::LogBehavior::State;
	static const auto table = limen::property::table<Self>( "log", {
		LIMEN_PROPERTY( id, "log.id", "played once by it (the scene's quest bit log:<id>); none: each time" ),
		LIMEN_PROPERTY( title, "log.title", "its title, shown over its text" ),
		LIMEN_PROPERTY( group, "log.group", "what the log book keeps it under (a deck)" ),
		LIMEN_PROPERTY( text, "log.text", "its text, shown as it plays" ),
		LIMEN_PROPERTY( sound, "log.sound", "what is heard (a sound reference)" ),
		LIMEN_PROPERTY( seconds, "log.seconds", "its caption's time, seconds; 0: by its words" ).min( 0 ),
		LIMEN_PROPERTY( enter, "log.enter", "the player coming into its body plays it" ),
		LIMEN_PROPERTY( use, "log.use", "a use plays it" ),
		LIMEN_PROPERTY( take, "log.take", "played, it is gone" ),
	} );
	return table;
}
// a record keeps nothing: whether it was played is the scene's quest bit
void limen::LogBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::LogBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}

bool limen::LogBookBehavior::add( limen::Object& self, const limen::LogBehavior::State& log ) {
	if ( !self.hasComponent<State>() ) return false;
	auto& m = self.getComponent<State>();
	if ( !log.id.empty() && std::any_of( m.entries.begin(), m.entries.end(), [&]( const Entry& e ) { return e.id == log.id; } ) ) return false;
	m.entries.push_back( { log.id, log.group, log.title, log.text, log.sound, log.seconds, limen::time::simulation::current } );
	return true;
}
bool limen::LogBookBehavior::replay( limen::Object& self, size_t index ) {
	if ( !self.hasComponent<State>() ) return false;
	const auto& m = self.getComponent<State>();
	if ( index >= m.entries.size() ) return false;
	const auto& e = m.entries[index];
	::heard( e.sound, "", "", e.seconds ); // (its words are its reader's: the panel shows them)
	return true;
}
#define this (&self)
void limen::LogBookBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
}
#undef this
void limen::LogBookBehavior::tick( limen::Object& self ) {}
void limen::LogBookBehavior::render( limen::Object& self ) {}
void limen::LogBookBehavior::destroy( limen::Object& self ) {}
const limen::property::Table& limen::LogBookBehavior::State::properties() {
	using Self = limen::LogBookBehavior::State;
	static const auto table = limen::property::table<Self>( "logBook", {} );
	return table;
}
// its entries, each its words and when it came
void limen::LogBookBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	writer.u8( 1 );
	writer.varint( entries.size() );
	for ( const auto& e : entries ) {
		writer.string( e.id ); writer.string( e.group ); writer.string( e.title ); writer.string( e.text ); writer.string( e.sound );
		writer.f32( e.seconds ); writer.f64( e.at );
	}
}
void limen::LogBookBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const uint64_t count = reader.varint();
	entries.clear();
	for ( uint64_t i = 0; i < count && reader.ok(); ++i ) {
		Entry e;
		e.id = reader.string(); e.group = reader.string(); e.title = reader.string(); e.text = reader.string(); e.sound = reader.string();
		e.seconds = reader.f32(); e.at = reader.f64();
		entries.emplace_back( std::move( e ) );
	}
}

// `logs`, for its panel: the book's entries, each { id, group, title, text, at }; one played again (from 1)
#include <limen/ext/lua/lua.h>
#include <limen/ext/lua/native.h>
namespace {
	namespace binds {
		sol::table entries( limen::Object& holder ) {
			sol::table out = ext::lua::createTable();
			if ( !holder.hasComponent<limen::LogBookBehavior::State>() ) return out;
			for ( const auto& e : holder.getComponent<limen::LogBookBehavior::State>().entries ) {
				sol::table row = ext::lua::createTable();
				row["id"] = e.id; row["group"] = e.group; row["title"] = e.title; row["text"] = e.text; row["at"] = e.at;
				out.add( row );
			}
			return out;
		}
		bool play( limen::Object& holder, size_t index ) { return index > 0 && limen::LogBookBehavior::replay( holder, index - 1 ); }
	}
	static limen::init::Registration logsLua( []{
		ext::lua::onInitialization( []{
			auto logs = ext::lua::state["logs"].get_or_create<sol::table>();
			ext::lua::native::set<&::binds::entries>( logs, "entries" );
			ext::lua::native::set<&::binds::play>( logs, "play" );
		} );
	} );
}
