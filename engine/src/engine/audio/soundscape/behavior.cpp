#include <limen/engine/audio/soundscape.h>
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/engine/sound/sound.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/camera/camera.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/time/time.h>
#include <limen/utils/init/init.h>

#include <random>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::SoundscapeBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::SoundscapeBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::SoundscapeBehavior::State;
	using Current = limen::SoundscapeBehavior::Current;
	using Kind = limen::io::Kind;
	constexpr double CHECK = 0.5; // seconds between its looks at where the listener is
	constexpr double STEP = 0.1; // between a fade's steps
	constexpr float NEAR = 0.9f; // a sound near the listener at random: this far away, metres
	static limen::init::Registration soundscapeProperties( []{ limen::property::bind<limen::SoundscapeBehavior::State>(); } );
	std::mt19937& dice() { static std::mt19937 r( 0x53434150 ); return r; }
	float between( const pod::Vector2f& range ) { return range.x >= range.y ? range.x : std::uniform_real_distribution<float>( range.x, range.y )( ::dice() ); }
	double now() { return limen::time::simulation::current; }
	pod::Transform<> worldOf( limen::Object& e ) { return limen::transform::flatten( e.getComponent<pod::Transform<>>() ); }
	// the listener: the player's eye; false with none
	bool listener( pod::Vector3f& at ) {
		if ( limen::scene::scenes.empty() ) return false;
		auto& scene = limen::scene::current();
		auto& player = scene.getController();
		if ( (limen::Entity*) &player == (limen::Entity*) &scene ) return false;
		at = limen::transform::flatten( scene.getCamera( player ).transform ).position;
		return true;
	}
	Current& currentOf( limen::Object& self ) { return self.getRootParent<limen::Object>().getComponent<Current>(); }
	// where its places are now (Source's: as it begins)
	void place( limen::Object& self, State& m ) {
		m.run.points.assign( m.places.size(), ::worldOf( self ).position );
		auto* io = limen::io::stateOf( self );
		if ( !io ) return;
		for ( size_t i = 0; i < m.places.size(); ++i ) {
			if ( m.places[i].empty() ) continue;
			const auto found = limen::io::targets( *io, m.places[i], &self );
			if ( !found.empty() && found.front()->hasComponent<pod::Transform<>>() ) m.run.points[i] = ::worldOf( found.front()->as<limen::Object>() ).position;
		}
	}
	bool placed( const State& m, int32_t place ) { return place >= 0 && place < (int32_t) m.run.points.size(); }
	// its loops at its gain: started once heard, set louder or quieter, stopped once silent
	void sound( limen::Object& self, State& m ) {
		if ( m.run.gain <= 0.0f ) {
			for ( auto& p : m.run.playing ) if ( auto* e = p.on ? limen::Entity::find( p.on ) : nullptr ) {
				limen::sound::stop( *e, p.file );
				if ( e != &self ) e->queueDeletion(); // (a place's emitter)
			}
			m.run.playing.clear();
			return;
		}
		if ( m.run.playing.empty() ) {
			for ( const auto& loop : m.loops ) {
				// a placed loop is heard from its place, an emitter of its own there under the soundscape; else everywhere, from the soundscape
				limen::Entity* on = &self;
				if ( loop.place >= 0 ) {
					if ( !::placed( m, loop.place ) ) { m.run.playing.push_back( {} ); continue; } // (Source drops a sound whose place is not there)
					auto& emitter = self.createChild().as<limen::Object>();
					emitter.setName( "soundscape place" );
					emitter.getComponent<pod::Transform<>>().position = limen::transform::applyInverse( ::worldOf( self ), m.run.points[loop.place] );
					limen::instantiator::attach( "AudioEmitterBehavior", emitter );
					emitter.initialize();
					on = &emitter;
				}
				const limen::sound::Play how = { .loop = true, .spatial = loop.place >= 0, .volume = loop.volume * m.run.gain, .pitch = loop.pitch, .radius = loop.radius };
				m.run.playing.push_back( { on->uid(), limen::sound::play( *on, loop.sound, how ) } );
				LIMEN_MSG_DEBUG_IN( Audio, "soundscape {}: {} looped{}", self.name(), m.run.playing.back().file.empty() ? "nothing of " + loop.sound : m.run.playing.back().file, loop.place >= 0 ? " at its place" : "" );
			}
			return;
		}
		for ( size_t i = 0; i < m.run.playing.size() && i < m.loops.size(); ++i ) {
			const auto& p = m.run.playing[i];
			if ( auto* e = p.on ? limen::Entity::find( p.on ) : nullptr ) if ( !p.file.empty() ) limen::sound::adjust( *e, p.file, m.loops[i].volume * m.run.gain, m.loops[i].pitch );
		}
	}
	// a random sound due now, heard as its place says
	void once( limen::Object& self, State& m, const limen::SoundscapeBehavior::Random& r ) {
		if ( r.sounds.empty() ) return;
		const auto& wave = r.sounds[std::uniform_int_distribution<size_t>( 0, r.sounds.size() - 1 )( ::dice() )];
		limen::sound::Play how = { .spatial = r.place != -1, .volume = ::between( r.volume ) * m.run.gain, .pitch = ::between( r.pitch ), .radius = r.radius };
		if ( r.place == -1 ) { limen::sound::play( self, wave, how ); return; }
		pod::Vector3f at = {};
		if ( r.place == -2 ) {
			if ( !::listener( at ) ) return;
			const float angle = std::uniform_real_distribution<float>( -3.14159265f, 3.14159265f )( ::dice() );
			at += pod::Vector3f{ std::cos( angle ), 0.0f, std::sin( angle ) } * NEAR;
		} else if ( ::placed( m, r.place ) ) at = m.run.points[r.place];
		else return;
		limen::sound::playAt( at, wave, how );
	}
}

bool limen::SoundscapeBehavior::hears( limen::Object& self, const pod::Vector3f& listener, float& distance ) {
	const auto& m = this->getComponent<State>();
	const auto from = ::worldOf( self ).position;
	distance = limen::vector::norm( listener - from );
	if ( !m.on ) return false;
	if ( m.radius >= 0.0f && distance >= m.radius ) return false;
	// seen past what does not move
	if ( distance > 1.0e-3f && !limen::scene::scenes.empty() ) {
		const pod::Ray ray = { from, ( listener - from ) / distance };
		const auto hit = limen::physics::rayCast( ray, limen::physics::getWorld(), distance, pod::Collider::CATEGORY_STATIC );
		if ( hit.hit && hit.contact.penetration < distance - 0.05f ) return false;
	}
	return true;
}

void limen::SoundscapeBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	const auto in = [&]( const char* name, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, Kind::NONE, description, handler } ); };
	in( "Enable", "it may play", []( limen::Entity& e, const limen::io::Message& ) { limen::property::set( e, "soundscape.on", true ); e.wake(); } );
	in( "Disable", "it may not take over (one playing plays on until another does)", []( limen::Entity& e, const limen::io::Message& ) { limen::property::set( e, "soundscape.on", false ); e.wake(); } );
	in( "ToggleEnabled", "enabled if not, else not", []( limen::Entity& e, const limen::io::Message& ) { limen::property::set( e, "soundscape.on", !e.getComponent<State>().on ); e.wake(); } );
	limen::io::declare( self, limen::io::Output{ "OnPlay", Kind::NONE, "it began to play" } );
	m.run.next.assign( m.randoms.size(), 0.0 );
	self.wake();
}
void limen::SoundscapeBehavior::tick( limen::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& m = this->getComponent<State>();
	const double at = ::now();
	const float dt = m.run.last < 0.0 ? 0.0f : (float) std::max( 0.0, at - m.run.last );
	m.run.last = at;
	// whether it is the one: it takes over one gone, one that may no longer play, or one farther away
	auto& current = ::currentOf( self );
	pod::Vector3f listener;
	float distance = FLT_MAX;
	const bool hears = ::listener( listener ) && limen::SoundscapeBehavior::hears( self, listener, distance );
	if ( current.uid == self.uid() ) { current.valid = hears; current.distance = distance; }
	else if ( hears && ( !current.uid || !current.valid || !limen::Entity::find( current.uid ) || distance < current.distance ) ) {
		if ( auto* before = current.uid ? limen::Entity::find( current.uid ) : nullptr ) before->wake(); // (it fades out)
		current = { self.uid(), distance, true };
	}
	const bool playing = current.uid == self.uid();
	if ( playing && !m.run.current ) {
		::place( self, m );
		m.run.next.assign( m.randoms.size(), 0.0 );
		for ( size_t i = 0; i < m.randoms.size(); ++i ) m.run.next[i] = at + 0.5 * ::between( m.randoms[i].time ); // (the first sooner)
		LIMEN_MSG_DEBUG_IN( Audio, "soundscape {} plays: {} loops, {} sounds now and then", self.name(), m.loops.size(), m.randoms.size() );
		limen::io::fire( self, "OnPlay" );
	}
	m.run.current = playing;
	// louder or quieter toward playing or not, over its fade
	const float target = playing ? 1.0f : 0.0f, rate = m.fade > 0.0f ? dt / m.fade : 1.0f;
	if ( m.run.gain < target ) m.run.gain = std::min( target, m.run.gain + ( dt > 0.0f ? rate : 0.05f ) );
	else if ( m.run.gain > target ) m.run.gain = std::max( target, m.run.gain - rate );
	::sound( self, m );
	double wake = at + CHECK;
	if ( m.run.gain != target ) wake = at + STEP;
	if ( playing ) for ( size_t i = 0; i < m.randoms.size() && i < m.run.next.size(); ++i ) {
		if ( at >= m.run.next[i] ) { ::once( self, m, m.randoms[i] ); m.run.next[i] = at + std::max( 0.1f, ::between( m.randoms[i].time ) ); }
		wake = std::min( wake, m.run.next[i] );
	}
	this->sleepUntil( limen::scene::SLEEP_MOVER, token, std::max( wake, at + 1.0 / 60.0 ) );
}
static limen::init::Registration SoundscapeBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::SoundscapeBehavior::tick, limen::scene::SLEEP_MOVER ); } );
void limen::SoundscapeBehavior::render( limen::Object& self ) {}
void limen::SoundscapeBehavior::destroy( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	m.run.gain = 0.0f;
	::sound( self, m );
}
#undef this

const limen::property::Table& limen::SoundscapeBehavior::Loop::properties() {
	using Self = limen::SoundscapeBehavior::Loop;
	static const auto table = limen::property::table<Self>( "soundscape loop", {
		LIMEN_PROPERTY( sound, "sound", "a sound ref, looped" ),
		LIMEN_PROPERTY( volume, "volume", "how loud, 0 to 1" ).min( 0 ),
		LIMEN_PROPERTY( pitch, "pitch", "its pitch, 1 as it is" ).min( 0 ),
		LIMEN_PROPERTY( place, "place", "heard from its place of this index; -1 everywhere" ),
		LIMEN_PROPERTY( radius, "radius", "heard this far, metres; unset: the sound's" ),
	} );
	return table;
}
const limen::property::Table& limen::SoundscapeBehavior::Random::properties() {
	using Self = limen::SoundscapeBehavior::Random;
	static const auto table = limen::property::table<Self>( "soundscape random", {
		LIMEN_PROPERTY( sounds, "sounds", "one of these each time" ),
		LIMEN_PROPERTY( volume, "volume", "how loud, between" ),
		LIMEN_PROPERTY( pitch, "pitch", "its pitch, between" ),
		LIMEN_PROPERTY( time, "time", "seconds until the next, between" ),
		LIMEN_PROPERTY( place, "place", "heard from its place of this index; -1 everywhere, -2 near the listener at random" ),
		LIMEN_PROPERTY( radius, "radius", "heard this far, metres; unset: the sound's" ),
	} );
	return table;
}
const limen::property::Table& limen::SoundscapeBehavior::State::properties() {
	using Self = limen::SoundscapeBehavior::State;
	static const auto table = limen::property::table<Self>( "soundscape", {
		LIMEN_PROPERTY( loops, "soundscape.loops", "sounds it loops while it plays" ),
		LIMEN_PROPERTY( randoms, "soundscape.randoms", "sounds it plays now and then" ),
		LIMEN_PROPERTY( places, "soundscape.places", "where its placed sounds are heard from: entities by name" ),
		LIMEN_PROPERTY( radius, "soundscape.radius", "heard within this of it, metres; -1: anywhere it sees" ),
		LIMEN_PROPERTY( on, "soundscape.on", "it may take over" ),
		LIMEN_PROPERTY( fade, "soundscape.fade", "seconds a change of soundscape takes" ).min( 0 ),
	} );
	return table;
}
void limen::SoundscapeBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::SoundscapeBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
