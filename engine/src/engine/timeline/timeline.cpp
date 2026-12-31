#include <limen/engine/timeline/timeline.h>
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/npc/npc.h>
#include <limen/engine/npc/behavior.h>
#include <limen/engine/animation/animated.h>
#include <limen/utils/string/ext.h>
#include <limen/engine/gui/gui.h>
#include <limen/engine/sound/sound.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/time/time.h>
#include <limen/utils/init/init.h>
#include <limen/utils/audio/audio.h>
#include <limen/utils/audio/emitter.h>
#include <limen/utils/math/transform.h>
#include <limen/engine/scene/scene.h>

#include <algorithm>
#include <cmath>
#include <mutex>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::TimelineBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::TimelineBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::TimelineBehavior::State;
	using Kind = limen::io::Kind;
	std::mutex sourcesMutex;
	limen::stl::vector<std::pair<limen::stl::string, limen::timeline::Source>> sources;

	double now( limen::Object& self ) { auto* state = limen::io::stateOf( self ); return state ? state->now() : limen::time::simulation::current; }
	// where it is in its timeline (a pause holds it)
	double at( limen::Object& self, const State& m ) { return ( m.run.paused ? m.run.paused_at : ::now( self ) ) - m.run.started; }

	// one by its name: an I/O target, its !targetN its entity's; none: NULL
	limen::Entity* named( limen::Object& self, limen::stl::string name ) {
		if ( name.size() >= 8 && limen::string::lowercase( name.substr( 0, 7 ) ) == "!target" ) {
			const int n = std::atoi( name.c_str() + 7 );
			const auto& targets = self.getComponent<State>().targets;
			if ( n < 1 || n > (int) targets.size() || targets[n - 1].empty() ) return nullptr;
			name = targets[n - 1];
		}
		auto* state = limen::io::stateOf( self );
		if ( name.empty() || !state ) return nullptr;
		const auto found = limen::io::targets( *state, name, &self );
		return found.empty() ? nullptr : found.front();
	}
	// an actor's part: a clip played once; a walk or run to a target, a turn to face one (an NPC's: a scene of it given it, over what it does)
	void act( limen::Object& self, const limen::timeline::Event& event ) {
		auto* actor = ::named( self, event.actor );
		if ( !actor ) return;
		auto& one = actor->as<limen::Object>();
		if ( event.kind == limen::timeline::Event::PLAY ) {
			// (a gesture, `number` 1: laid over what it plays)
			if ( event.number >= 1.0f && limen::npc::animatorOf( one ) ) limen::npc::gesture( one, event.what );
			else if ( one.hasComponent<limen::NpcBehavior::State>() ) limen::npc::play( one, limen::npc::clipFor( one, event.what ) );
			else if ( one.hasComponent<limen::AnimatedBehavior::State>() ) limen::AnimatedBehavior::play( one, event.what );
			return;
		}
		auto* to = ::named( self, event.what );
		// (a look: its head turned toward it as long as the look lasts, where it has a head to turn; else its aim)
		if ( event.kind == limen::timeline::Event::LOOK ) {
			if ( !to || !one.hasComponent<limen::NpcBehavior::State>() || !to->hasComponent<pod::Transform<>>() ) return;
			if ( !one.getComponent<limen::NpcBehavior::State>().look.node.empty() ) limen::npc::look( one, to->uid(), std::max( 1.0f, event.end - event.start ) );
			else limen::npc::aim( one, limen::npc::Aim::AT, limen::npc::eyeOf( to->as<limen::Object>() ) );
			return;
		}
		if ( !to || !one.hasComponent<limen::PerformBehavior::State>() ) return;
		const bool player = !limen::scene::scenes.empty() && to == &limen::scene::current().getPlayer();
		const auto target = player ? limen::stl::string( "!player" ) : limen::io::idOf( *to );
		if ( target.empty() ) return;
		limen::PerformBehavior::Scene scene;
		scene.name = "timeline"; scene.priority = 90.0f;
		limen::PerformBehavior::Step step;
		step.kind = event.kind == limen::timeline::Event::MOVE ? "goto" : "face";
		step.what = target; step.number = event.number;
		scene.steps = { step };
		limen::PerformBehavior::give( one, scene, self.uid() );
	}
	// a line: its sound on its actor (heard everywhere where its sound says none), its caption while it lasts
	void say( limen::Object& self, const limen::timeline::Event& event ) {
		limen::Entity* actor = &self;
		if ( !event.actor.empty() ) if ( auto* found = ::named( self, event.actor ) ) actor = found;
		if ( !event.what.empty() ) {
			limen::sound::Resolved resolved;
			const bool known = limen::sound::resolve( event.what, actor, resolved );
			const bool everywhere = !known || resolved.everywhere;
			// (heard everywhere: GLaDOS's lines, SNDLVL_NONE, from the listener where its actor sounds nothing of its own; else where the actor is)
			if ( actor->hasComponent<limen::AudioEmitter>() ) limen::sound::play( *actor, event.what, { .spatial = !everywhere, .mix = "voice" } );
			else if ( everywhere && !limen::scene::scenes.empty() ) limen::sound::play( limen::scene::current().getController(), event.what, { .spatial = false, .mix = "voice" } );
			else if ( actor->hasComponent<pod::Transform<>>() ) limen::sound::playAt( limen::transform::flatten( actor->getComponent<pod::Transform<>>() ).position, event.what, { .mix = "voice" } );
		}
		if ( !event.caption.empty() ) limen::gui::caption( event.caption, std::max( 1.5f, event.end - event.start ) );
	}
	// (its property table known to descriptions: `timeline.file`)
	static limen::init::Registration timelineProperties( []{ limen::property::bind<limen::TimelineBehavior::State>( []( limen::Entity&, const limen::property::Property& ) {} ); } );

	// what is due by now, in turn; at its end its completion
	void advance( limen::Object& self, State& m ) {
		auto& run = m.run;
		if ( !run.playing || run.paused || !run.timeline ) return;
		const double time = ::at( self, m );
		const auto& events = run.timeline->events;
		while ( run.next < events.size() && events[run.next].start <= time ) {
			const auto event = events[run.next++];
			if ( event.kind == limen::timeline::Event::SAY ) ::say( self, event );
			else if ( event.kind == limen::timeline::Event::FIRE ) limen::io::fire( self, "OnTrigger" + event.what, {}, self.uid() );
			else ::act( self, event );
			if ( !run.playing ) return; // (what it fired cancelled it)
		}
		if ( run.next >= events.size() && time >= run.timeline->length ) {
			run.playing = false;
			limen::io::fire( self, "OnCompletion", {}, self.uid() );
		}
	}
}

void limen::timeline::sources( const limen::stl::string& key, Source source ) {
	std::lock_guard<std::mutex> lock( ::sourcesMutex );
	::sources.erase( std::remove_if( ::sources.begin(), ::sources.end(), [&]( const auto& entry ) { return entry.first == key; } ), ::sources.end() );
	if ( source ) ::sources.emplace_back( key, std::move( source ) );
}
bool limen::timeline::load( const limen::stl::string& name, Timeline& out ) {
	limen::stl::vector<Source> asked;
	{ std::lock_guard<std::mutex> lock( ::sourcesMutex ); for ( const auto& [ key, source ] : ::sources ) asked.emplace_back( source ); }
	for ( const auto& source : asked ) {
		out = {};
		if ( !source( name, out ) ) continue;
		std::stable_sort( out.events.begin(), out.events.end(), []( const Event& a, const Event& b ) { return a.start < b.start; } );
		for ( const auto& event : out.events ) out.length = std::max( { out.length, event.start, event.end } );
		return true;
	}
	return false;
}

bool limen::TimelineBehavior::start( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	if ( !m.run.timeline ) {
		auto loaded = std::make_shared<limen::timeline::Timeline>();
		if ( !limen::timeline::load( m.file, *loaded ) ) { LIMEN_MSG_WARNING( "timeline: {} has no timeline {}", self.name(), m.file ); return false; }
		m.run.timeline = loaded;
	}
	m.run.playing = true;
	m.run.paused = false;
	m.run.started = ::now( self );
	m.run.next = 0;
	limen::io::fire( self, "OnStart", {}, self.uid() );
	::advance( self, m );
	self.wake();
	return true;
}
void limen::TimelineBehavior::cancel( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	if ( !m.run.playing ) return;
	m.run.playing = false;
	limen::io::fire( self, "OnCanceled", {}, self.uid() );
}

void limen::TimelineBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	const auto meta = []( limen::Entity& e ) -> State& { return e.getComponent<State>(); };
	const auto in = [&]( const char* name, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, Kind::NONE, description, handler } ); };
	in( "Start", "it plays from its start", []( limen::Entity& e, const limen::io::Message& ) { start( e.as<limen::Object>() ); } );
	in( "Cancel", "it stops", []( limen::Entity& e, const limen::io::Message& ) { cancel( e.as<limen::Object>() ); } );
	in( "Pause", "it holds where it is", [=]( limen::Entity& e, const limen::io::Message& ) {
		auto& m = meta( e );
		if ( !m.run.playing || m.run.paused ) return;
		m.run.paused = true;
		m.run.paused_at = ::now( e.as<limen::Object>() );
	} );
	in( "Resume", "it plays on from where it was held", [=]( limen::Entity& e, const limen::io::Message& ) {
		auto& m = meta( e );
		if ( !m.run.playing || !m.run.paused ) return;
		m.run.started += ::now( e.as<limen::Object>() ) - m.run.paused_at;
		m.run.paused = false;
		e.wake();
	} );
	limen::io::declare( self, limen::io::Output{ "OnStart", Kind::NONE, "it began" } );
	limen::io::declare( self, limen::io::Output{ "OnCompletion", Kind::NONE, "it came to its end" } );
	limen::io::declare( self, limen::io::Output{ "OnCanceled", Kind::NONE, "it was stopped" } );
	for ( int i = 1; i <= 16; ++i ) limen::io::declare( self, limen::io::Output{ FMT_FORMAT( "OnTrigger{}", i ), Kind::NONE, "its trigger of that number came" } );
}
void limen::TimelineBehavior::tick( limen::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& m = this->getComponent<State>();
	::advance( self, m );
	if ( !m.run.playing || m.run.paused || !m.run.timeline ) { this->sleepAt( limen::scene::SLEEP_MOVER, token ); return; }
	// asleep until what is next: an event, or its end
	const auto& events = m.run.timeline->events;
	const double next = m.run.next < events.size() ? events[m.run.next].start : m.run.timeline->length;
	this->sleepUntil( limen::scene::SLEEP_MOVER, token, limen::time::simulation::current + std::max( 0.0, next - ::at( self, m ) ) );
}
static limen::init::Registration TimelineBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::TimelineBehavior::tick, limen::scene::SLEEP_MOVER ); } );
void limen::TimelineBehavior::render( limen::Object& self ) {}
void limen::TimelineBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::TimelineBehavior::State::properties() {
	using Self = limen::TimelineBehavior::State;
	static const auto table = limen::property::table<Self>( "timeline", {
		LIMEN_PROPERTY( file, "timeline.file", "its timeline, by name (an importer's: Source's scenes/*.vcd)" ),
		LIMEN_PROPERTY( targets, "timeline.targets", "what its names !target1..!target8 are" ),
	} );
	return table;
}
// nothing of its own: a timeline playing does not survive a save
void limen::TimelineBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::TimelineBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
