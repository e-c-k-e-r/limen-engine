#include "common.h"
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/init/init.h>

#include <cstdlib>
#include <limits>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::BusySpotBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::BusySpotBehavior, ticks = false, renders = false, thread = "")
LIMEN_BEHAVIOR_REGISTER_CPP(limen::BusyBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::BusyBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using Spot = limen::BusySpotBehavior::State;
	using State = limen::BusyBehavior::State;
	namespace common = limen::npc::common;
	limen::Object* byUid( size_t uid ) { auto* e = uid ? limen::Entity::find( uid ) : nullptr; return e ? &e->as<limen::Object>() : nullptr; }
	// a spot still held: its NPC alive and performing its scene
	bool held( const Spot& spot, size_t self ) {
		auto* npc = ::byUid( spot.run.taken );
		return npc && limen::PerformBehavior::cueOf( *npc ) == self;
	}
	// whether it can be busy at a spot: it has what the spot loops (Source's act busy takes hints whose animation its NPC has)
	bool fits( limen::Object& npc, const Spot& spot ) {
		for ( const auto& step : spot.scene.steps ) if ( step.kind == "loop" && limen::npc::clipFor( npc, step.what ).empty() ) return false;
		return true;
	}
	// the nearest free spot of its scene within `within` of where it is (0 anywhere) that it fits, none
	limen::Object* spotNear( limen::io::State& io, limen::Object& npc, float within ) {
		const auto at = common::placeOf( npc );
		limen::Object* best = nullptr;
		float nearest = within > 0.0f ? within : std::numeric_limits<float>::max();
		for ( auto* entity : limen::io::find( io, "", "", at, within > 0.0f ? within : -1.0f ) ) {
			if ( !entity || !entity->hasComponent<Spot>() || !entity->hasComponent<pod::Transform<>>() ) continue;
			auto& spot = entity->as<limen::Object>();
			if ( spot.getComponent<Spot>().exit || ::held( spot.getComponent<Spot>(), spot.uid() ) || !::fits( npc, spot.getComponent<Spot>() ) ) continue;
			const float d = limen::vector::norm( common::placeOf( spot ) - at );
			if ( d <= nearest ) { nearest = d; best = &spot; }
		}
		return best;
	}
	static limen::init::Registration busySetup( []{ limen::property::bind<limen::BusySpotBehavior::State>(); limen::property::bind<limen::BusyBehavior::State>(); } );
}

namespace {
	// a queue's spots, its front first (none found: NULL in its place)
	limen::stl::vector<limen::Object*> queueOf( limen::Object& self, const State& m ) {
		limen::stl::vector<limen::Object*> spots;
		auto* io = limen::io::stateOf( self );
		for ( const auto& name : m.queue ) {
			limen::Object* spot = nullptr;
			if ( io ) for ( auto* e : limen::io::targets( *io, name, &self ) ) if ( e && e->hasComponent<Spot>() ) { spot = &e->as<limen::Object>(); break; }
			spots.emplace_back( spot );
		}
		return spots;
	}
	float between( const pod::Vector2f& range ) { const float lo = std::max( 0.0f, range.x ), hi = std::max( lo, range.y ); return lo + ( hi - lo ) * ( (float) std::rand() / (float) RAND_MAX ); }
	limen::PerformBehavior::Step step( const char* kind, const limen::stl::string& what, const limen::stl::string& value = "" ) { limen::PerformBehavior::Step s; s.kind = kind; s.what = what; s.value = value; return s; }
	// one set at a spot by a goal: its scene given it, its loop held for the spot's time (then what follows it, and it tells the spot it is
	// done), the spot held
	void seat( limen::Object& self, State& m, limen::Object& npc, limen::Object& spot ) {
		auto& s = spot.getComponent<Spot>();
		s.run.taken = npc.uid(); s.run.goal = self.uid();
		auto scene = s.scene;
		if ( s.time.y > 0.0f && m.queue.empty() ) for ( auto& one : scene.steps ) if ( one.kind == "loop" ) {
			one.number = std::max( 0.01f, ::between( s.time ) );
			scene.steps.emplace_back( ::step( "use", "!cue", "Finished" ) );
			break;
		}
		limen::PerformBehavior::give( npc, scene, spot.uid() );
		std::erase_if( m.run.busy, [&]( const auto& b ) { return b.first == npc.uid(); } );
		m.run.busy.emplace_back( npc.uid(), spot.uid() );
	}
	// its next move up by itself, on the I/O clock (a generation drops one sent before)
	void schedule( limen::Object& self, State& m ) {
		if ( m.queue.empty() || m.every.y <= 0.0f || !m.run.on ) return;
		limen::io::Message step;
		step.input = "QueueStep";
		step.parameter = limen::io::Parameter::of( (int32_t) ++m.run.generation );
		step.caller = self.uid();
		const float lo = std::max( 0.0f, m.every.x ), hi = std::max( lo, m.every.y );
		limen::io::input( self, step, lo + ( hi - lo ) * ( (float) std::rand() / (float) RAND_MAX ) );
	}
}
bool limen::BusyBehavior::moveUp( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	const auto spots = ::queueOf( self, m );
	if ( spots.empty() || !spots.front() ) return false;
	auto& front = spots.front()->getComponent<Spot>();
	auto* leaving = ::held( front, spots.front()->uid() ) ? ::byUid( front.run.taken ) : nullptr;
	if ( !leaving ) return false;
	// (the front one off to the exit: its scene its goal's, its cue steps this one's outputs)
	front.run.taken = 0;
	std::erase_if( m.run.busy, [&]( const auto& b ) { return b.first == leaving->uid(); } );
	limen::PerformBehavior::Scene away;
	away.name = "queue exit"; away.priority = front.scene.priority;
	limen::PerformBehavior::Step go; go.kind = "goto"; go.what = m.exit;
	limen::PerformBehavior::Step left; left.kind = "cue"; left.what = "OnNPCLeftQueue";
	if ( !m.exit.empty() ) away.steps.emplace_back( go );
	away.steps.emplace_back( left );
	limen::PerformBehavior::give( *leaving, away, self.uid() );
	limen::io::fire( self, "OnNPCStartedLeavingQueue", {}, leaving->uid() );
	// (the rest each a spot up)
	for ( size_t i = 1; i < spots.size(); ++i ) {
		if ( !spots[i] || !spots[i - 1] ) continue;
		auto& spot = spots[i]->getComponent<Spot>();
		auto* npc = ::held( spot, spots[i]->uid() ) ? ::byUid( spot.run.taken ) : nullptr;
		if ( !npc || ::held( spots[i - 1]->getComponent<Spot>(), spots[i - 1]->uid() ) ) continue;
		spot.run.taken = 0;
		::seat( self, m, *npc, *spots[i - 1] );
	}
	limen::io::fire( self, "OnQueueMoved", {}, self.uid() );
	return true;
}
size_t limen::BusyBehavior::activate( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	const bool was = m.run.on;
	m.run.on = true;
	if ( !was ) ::schedule( self, m );
	auto* io = limen::io::stateOf( self );
	if ( !io || m.who.empty() ) return 0;
	auto found = limen::io::find( *io, m.who, "" );
	if ( found.empty() ) found = limen::io::find( *io, "", m.who );
	size_t set = 0;
	for ( auto* entity : found ) {
		if ( !entity || !entity->hasComponent<limen::PerformBehavior::State>() || !entity->hasComponent<pod::Transform<>>() ) continue;
		auto& npc = entity->as<limen::Object>();
		if ( npc.hasComponent<limen::NpcBehavior::State>() && npc.getComponent<limen::NpcBehavior::State>().run.dead ) continue;
		if ( std::any_of( m.run.busy.begin(), m.run.busy.end(), [&]( const std::pair<size_t, size_t>& b ) { limen::Object* spot = ::byUid( b.second ); return b.first == npc.uid() && spot && ::held( spot->getComponent<Spot>(), spot->uid() ); } ) ) continue;
		limen::Object* spot = nullptr;
		// (a queue's: its front-most free spot it fits; else the nearest)
		if ( !m.queue.empty() ) { for ( auto* one : ::queueOf( self, m ) ) if ( one && !::held( one->getComponent<Spot>(), one->uid() ) && ::fits( npc, one->getComponent<Spot>() ) ) { spot = one; break; } }
		else spot = ::spotNear( *io, npc, m.within );
		if ( !spot ) continue;
		::seat( self, m, npc, *spot );
		++set;
	}
	return set;
}
bool limen::BusyBehavior::force( limen::Object& self, limen::Object& npc ) {
	auto& m = this->getComponent<State>();
	auto* io = limen::io::stateOf( self );
	if ( !io || !npc.hasComponent<limen::PerformBehavior::State>() || std::find( m.run.leaving.begin(), m.run.leaving.end(), npc.uid() ) != m.run.leaving.end() ) return false;
	if ( npc.hasComponent<limen::NpcBehavior::State>() && npc.getComponent<limen::NpcBehavior::State>().run.dead ) return false;
	auto* spot = ::spotNear( *io, npc, m.within );
	if ( !spot ) return false;
	::seat( self, m, npc, *spot );
	return true;
}
bool limen::BusyBehavior::leave( limen::Object& self, limen::Object& npc ) {
	auto& m = this->getComponent<State>();
	auto* io = limen::io::stateOf( self );
	if ( !io || !npc.hasComponent<limen::PerformBehavior::State>() ) return false;
	// (a way out within its reach, any of them: Source's random exit hint)
	limen::stl::vector<limen::Object*> exits;
	for ( auto* entity : limen::io::find( *io, "", "", common::placeOf( npc ), m.within > 0.0f ? m.within : -1.0f ) ) if ( entity && entity->hasComponent<Spot>() && entity->getComponent<Spot>().exit ) exits.emplace_back( &entity->as<limen::Object>() );
	if ( exits.empty() ) return false;
	auto& exit = *exits[(size_t) std::rand() % exits.size()];
	limen::PerformBehavior::Scene away;
	away.name = "leave"; away.priority = 40.0f;
	// (its way out of the busy it is at first: what follows its spot's loop)
	for ( const auto& [ one, at ] : m.run.busy ) if ( one == npc.uid() ) if ( auto* spot = ::byUid( at ); spot && spot->hasComponent<Spot>() && ::held( spot->getComponent<Spot>(), at ) ) {
		const auto& steps = spot->getComponent<Spot>().scene.steps;
		bool after = false;
		for ( const auto& part : steps ) { if ( after && part.kind == "play" ) away.steps.emplace_back( part ); after = after || part.kind == "loop"; }
		spot->getComponent<Spot>().run.taken = 0;
	}
	std::erase_if( m.run.busy, [&]( const auto& b ) { return b.first == npc.uid(); } );
	away.steps.emplace_back( ::step( "goto", "!cue" ) );
	away.steps.emplace_back( ::step( "use", "!cue", "Left" ) );
	away.steps.emplace_back( ::step( "use", "!self", "Kill" ) );
	exit.getComponent<Spot>().run.sent.emplace_back( npc.uid(), self.uid() );
	if ( std::find( m.run.leaving.begin(), m.run.leaving.end(), npc.uid() ) == m.run.leaving.end() ) m.run.leaving.emplace_back( npc.uid() );
	limen::PerformBehavior::give( npc, away, exit.uid() );
	return true;
}
void limen::BusyBehavior::deactivate( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	m.run.on = false;
	++m.run.generation;
	for ( const auto& [ npc, spot ] : m.run.busy ) {
		if ( auto* one = ::byUid( npc ) ) limen::PerformBehavior::cancel( *one, spot );
		if ( auto* place = ::byUid( spot ); place && place->hasComponent<Spot>() && place->getComponent<Spot>().run.taken == npc ) place->getComponent<Spot>().run.taken = 0;
	}
	m.run.busy.clear();
}

namespace {
	// one a goal set busy came away, its time up: set busy again a while on, while the goal is active and has not sent it off (Source's
	// ai_actbusy_search_time)
	void finished( limen::Object& goal, size_t npc ) {
		auto& m = goal.getComponent<State>();
		std::erase_if( m.run.busy, [&]( const auto& b ) { return b.first == npc; } );
		limen::io::fire( goal, "OnNPCFinishedBusy", {}, npc );
		if ( !m.run.on || std::find( m.run.leaving.begin(), m.run.leaving.end(), npc ) != m.run.leaving.end() ) return;
		limen::io::Message again;
		again.input = "BusyAgain"; again.caller = goal.uid(); again.activator = npc;
		limen::io::input( goal, again, ::between( { 10.0f, 20.0f } ) );
	}
}
void limen::BusySpotBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<Spot>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	using Kind = limen::io::Kind;
	// (what its NPC's scene tells it: its time up; at a way out, there)
	limen::io::declare( self, limen::io::Input{ "Finished", Kind::NONE, "(its NPC's busy is up: the activator)", []( limen::Entity& e, const limen::io::Message& msg ) {
		auto& s = e.getComponent<Spot>();
		if ( !msg.activator || msg.activator != s.run.taken ) return;
		s.run.taken = 0;
		if ( auto* goal = ::byUid( s.run.goal ); goal && goal->hasComponent<limen::BusyBehavior::State>() ) ::finished( *goal, msg.activator );
	} } );
	limen::io::declare( self, limen::io::Input{ "Left", Kind::NONE, "(one sent off is at this way out: the activator)", []( limen::Entity& e, const limen::io::Message& msg ) {
		auto& s = e.getComponent<Spot>();
		for ( auto it = s.run.sent.begin(); it != s.run.sent.end(); ++it ) if ( it->first == msg.activator ) {
			const size_t by = it->second;
			s.run.sent.erase( it );
			if ( auto* goal = ::byUid( by ); goal && goal->hasComponent<limen::BusyBehavior::State>() ) {
				std::erase( goal->getComponent<limen::BusyBehavior::State>().run.leaving, msg.activator );
				limen::io::fire( *goal, "OnNPCLeft", {}, msg.activator );
			}
			return;
		}
	} } );
}
void limen::BusySpotBehavior::tick( limen::Object& self ) {}
void limen::BusySpotBehavior::render( limen::Object& self ) {}
void limen::BusySpotBehavior::destroy( limen::Object& self ) {}

void limen::BusyBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	using Kind = limen::io::Kind;
	limen::io::declare( self, limen::io::Input{ "Activate", Kind::NONE, "its NPCs to the busy spots near them", []( limen::Entity& e, const limen::io::Message& ) { activate( e.as<limen::Object>() ); } } );
	limen::io::declare( self, limen::io::Input{ "Deactivate", Kind::NONE, "its NPCs let go of their spots", []( limen::Entity& e, const limen::io::Message& ) { deactivate( e.as<limen::Object>() ); } } );
	limen::io::declare( self, limen::io::Input{ "MoveQueueUp", Kind::NONE, "its queue's front one leaves, the rest move up", []( limen::Entity& e, const limen::io::Message& ) { moveUp( e.as<limen::Object>() ); } } );
	limen::io::declare( self, limen::io::Input{ "QueueStep", Kind::INT, "(its next move up by itself)", []( limen::Entity& e, const limen::io::Message& msg ) {
		auto& m = e.getComponent<State>();
		if ( msg.caller != e.uid() || (uint32_t) msg.parameter.integer != m.run.generation || !m.run.on ) return;
		moveUp( e.as<limen::Object>() );
		::schedule( e.as<limen::Object>(), m );
	} } );
	// (the NPC told of: the activator, else the one the parameter names; Source's are handed the NPC its maker made)
	const auto told = []( limen::Entity& e, const limen::io::Message& msg ) -> limen::Object* {
		if ( !msg.parameter.string().empty() ) if ( auto* io = limen::io::stateOf( e ) ) for ( auto* one : limen::io::targets( *io, msg.parameter.string(), &e ) ) if ( one ) return &one->as<limen::Object>();
		return ::byUid( msg.activator );
	};
	limen::io::declare( self, limen::io::Input{ "ForceThisNPCToActBusy", Kind::STRING, "the NPC told of to the nearest free busy spot", [=]( limen::Entity& e, const limen::io::Message& msg ) { if ( auto* npc = told( e, msg ) ) force( e.as<limen::Object>(), *npc ); } } );
	limen::io::declare( self, limen::io::Input{ "ForceThisNPCToLeave", Kind::STRING, "the NPC told of off to a way out, to leave the world there", [=]( limen::Entity& e, const limen::io::Message& msg ) { if ( auto* npc = told( e, msg ) ) leave( e.as<limen::Object>(), *npc ); } } );
	limen::io::declare( self, limen::io::Input{ "BusyAgain", Kind::NONE, "(one come away set busy again)", []( limen::Entity& e, const limen::io::Message& msg ) {
		auto& m = e.getComponent<State>();
		if ( msg.caller != e.uid() || !m.run.on ) return;
		if ( auto* npc = ::byUid( msg.activator ); npc && limen::PerformBehavior::cueOf( *npc ) == 0 ) force( e.as<limen::Object>(), *npc );
	} } );
	limen::io::declare( self, limen::io::Output{ "OnNPCFinishedBusy", Kind::NONE, "one's busy is up (it the activator)" } );
	limen::io::declare( self, limen::io::Output{ "OnNPCLeft", Kind::NONE, "one sent off is at its way out, leaving the world (it the activator)" } );
	limen::io::declare( self, limen::io::Output{ "OnNPCStartedLeavingQueue", Kind::NONE, "its front one leaves (it the activator)" } );
	limen::io::declare( self, limen::io::Output{ "OnNPCLeftQueue", Kind::NONE, "its front one is at its exit (it the activator)" } );
	limen::io::declare( self, limen::io::Output{ "OnQueueMoved", Kind::NONE, "its queue moved up" } );
	if ( m.start ) limen::io::atStart( self, []( limen::Entity& e ) { activate( e.as<limen::Object>() ); } );
}
void limen::BusyBehavior::tick( limen::Object& self ) {}
void limen::BusyBehavior::render( limen::Object& self ) {}
void limen::BusyBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::BusySpotBehavior::State::properties() {
	using Self = limen::BusySpotBehavior::State;
	static const auto table = limen::property::table<Self>( "busy spot", {
		LIMEN_PROPERTY( scene, "busySpot.scene", "what an NPC performs there: its way there, its busy clips (its names !cue this)" ),
		LIMEN_PROPERTY( time, "busySpot.time", "seconds its loop is held, a time between the two; 0 until let go" ),
		LIMEN_PROPERTY( exit, "busySpot.exit", "a way out: one sent off comes here to leave the world" ),
	} );
	return table;
}
void limen::BusySpotBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::BusySpotBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
const limen::property::Table& limen::BusyBehavior::State::properties() {
	using Self = limen::BusyBehavior::State;
	static const auto table = limen::property::table<Self>( "busy", {
		LIMEN_PROPERTY( who, "busy.who", "the NPCs it sets busy: a name, else a kind" ),
		LIMEN_PROPERTY( within, "busy.within", "metres from each it looks for a spot in; 0 anywhere" ).min( 0 ),
		LIMEN_PROPERTY( start, "busy.start", "activated as its scene starts" ),
		LIMEN_PROPERTY( queue, "busy.queue", "its spots in line, by name, its front first (a queue)" ),
		LIMEN_PROPERTY( exit, "busy.exit", "where its queue's front one goes as it leaves, by name" ),
		LIMEN_PROPERTY( every, "busy.every", "seconds between its queue moving up by itself, a time between the two; 0 not" ),
	} );
	return table;
}
// whether it is on (its NPCs set busy again as it is read back: their scenes are theirs, given again by the spots' cue)
void limen::BusyBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) { writer.u8( 1 ); writer.u8( run.on ? 1 : 0 ); }
void limen::BusyBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const bool on = reader.u8() != 0;
	if ( !reader.ok() ) return;
	run.on = on;
	if ( on ) limen::io::atStart( self, []( limen::Entity& e ) { activate( e.as<limen::Object>() ); } );
}
