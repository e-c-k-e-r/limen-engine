#include "behavior.h"
#include <limen/engine/portal/behavior.h>
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/object/behavior.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/camera/camera.h>
#include <limen/utils/time/time.h>
#include <limen/utils/init/init.h>

#include <algorithm>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::TriggerBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::TriggerBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::TriggerBehavior::State;
	using Signal = limen::TriggerBehavior::Signal;
	using Kind = limen::io::Kind;
	using Collider = pod::Collider;

	double now( limen::Object& self ) { auto* state = limen::io::stateOf( self ); return state ? state->now() : limen::time::simulation::current; }
	pod::PhysicsBody* bodyOf( limen::Object& self ) {
		if ( !self.hasComponent<pod::PhysicsBody>() ) return nullptr;
		auto& body = self.getComponent<pod::PhysicsBody>();
		return body.world ? &body : nullptr;
	}
	bool contains( const limen::stl::vector<size_t>& list, size_t uid ) { return std::find( list.begin(), list.end(), uid ) != list.end(); }
	// Dark's: on and off along its signal links
	bool signalling( limen::Object& self, const State& m ) {
		return ( m.enter != Signal::NONE || m.exit != Signal::NONE ) && self.hasComponent<limen::io::Links>() && !self.getComponent<limen::io::Links>().signals.empty();
	}

	// effect behaviors on its entity, told of arrivals and departures and run while occupied
	bool effects( limen::Object& self ) {
		return self.hasComponent<limen::HurtBehavior::State>() || self.hasComponent<limen::PushBehavior::State>() || self.hasComponent<limen::GravityBehavior::State>()
			|| self.hasComponent<limen::TeleportBehavior::State>() || self.hasComponent<limen::RemoveBehavior::State>() || self.hasComponent<limen::LevelChangeBehavior::State>();
	}
	void entered( limen::Object& self, size_t uid ) {
		if ( self.hasComponent<limen::GravityBehavior::State>() ) limen::GravityBehavior::entered( self, uid );
		if ( self.hasComponent<limen::TeleportBehavior::State>() ) limen::TeleportBehavior::entered( self, uid );
		if ( self.hasComponent<limen::RemoveBehavior::State>() ) limen::RemoveBehavior::entered( self, uid );
		if ( self.hasComponent<limen::CleanserBehavior::State>() ) limen::CleanserBehavior::entered( self, uid );
		if ( self.hasComponent<limen::LevelChangeBehavior::State>() ) limen::LevelChangeBehavior::entered( self, uid );
	}
	void left( limen::Object& self, size_t uid ) {
		if ( self.hasComponent<limen::HurtBehavior::State>() ) limen::HurtBehavior::left( self, uid );
		if ( self.hasComponent<limen::GravityBehavior::State>() ) limen::GravityBehavior::left( self, uid );
		if ( self.hasComponent<limen::LevelChangeBehavior::State>() ) limen::LevelChangeBehavior::left( self, uid );
	}
	void during( limen::Object& self ) {
		if ( self.hasComponent<limen::HurtBehavior::State>() ) limen::HurtBehavior::during( self );
		if ( self.hasComponent<limen::PushBehavior::State>() ) limen::PushBehavior::during( self );
	}

	// Dark's on and off along its signal links; once: spent by the first
	void tell( limen::Object& self, State& m, Signal signal, size_t activator ) {
		if ( signal == Signal::NONE ) return;
		limen::io::signal( self, ( signal == Signal::ON ) != m.invert, activator );
		if ( m.once && ::signalling( self, m ) ) m.run.spent = true;
	}
	// outputs unless quiet, then its effects are told
	void leave( limen::Object& self, State& m, size_t uid, bool quiet ) {
		if ( !quiet ) {
			limen::io::fire( self, "OnEndTouch", {}, uid );
			if ( m.run.touching.empty() ) limen::io::fire( self, "OnEndTouchAll", {}, uid );
			if ( !m.mono || m.run.touching.empty() ) ::tell( self, m, m.exit, uid );
		}
		::left( self, uid );
	}

	// by each pair's last event: what touches its body now, and what entered and left within the step's substeps
	void gather( limen::Object& self, pod::PhysicsBody& body, limen::stl::vector<size_t>& inside, limen::stl::vector<size_t>& through ) {
		struct Pair { const pod::PhysicsBody* other; size_t uid; bool in, seen; };
		limen::stl::vector<Pair> pairs;
		for ( const auto& event : limen::physics::getCollisionEvents( body ) ) {
			const auto* other = event.a == &body ? event.b : event.a;
			if ( !other || other == &body || !other->object || other->object == &self ) continue;
			const bool in = event.state != pod::CollisionState::EXIT;
			auto it = std::find_if( pairs.begin(), pairs.end(), [&]( const Pair& p ) { return p.other == other; } );
			if ( it == pairs.end() ) pairs.push_back( { other, other->object->uid(), in, in } );
			else { it->in = in; it->seen = it->seen || in; }
		}
		for ( const auto& pair : pairs ) if ( pair.in && !::contains( inside, pair.uid ) ) inside.emplace_back( pair.uid );
		for ( const auto& pair : pairs ) if ( pair.seen && !pair.in && !::contains( inside, pair.uid ) && !::contains( through, pair.uid ) ) through.emplace_back( pair.uid );
	}

	// whether the player in it looks at its look's target: the target's middle within the cone about where its eye looks
	bool looking( limen::Object& self, const State& m ) {
		if ( limen::scene::scenes.empty() ) return false;
		auto& scene = limen::scene::current();
		auto& player = scene.getController();
		if ( !::contains( m.run.touching, player.uid() ) ) return false;
		auto* state = limen::io::stateOf( self );
		if ( !state ) return false;
		const auto found = limen::io::targets( *state, m.look.target, &self );
		if ( found.empty() || !found.front()->hasComponent<pod::Transform<>>() ) return false;
		const auto eye = limen::transform::flatten( scene.getCamera( player ).transform );
		const auto there = limen::transform::flatten( found.front()->getComponent<pod::Transform<>>() ).position;
		const auto to = there - eye.position;
		const float length = limen::vector::norm( to );
		if ( length < 1.0e-4f ) return true;
		return limen::vector::dot( limen::transform::axes( eye ).forward, to / length ) > m.look.cone;
	}

	void changed( limen::Entity& entity, const limen::property::Property& ) { entity.wake(); }
	static limen::init::Registration triggerProperties( []{ limen::property::bind<limen::TriggerBehavior::State>( ::changed ); } );
}

uint32_t limen::TriggerBehavior::maskOf( uint32_t who ) {
	uint32_t mask = 0;
	if ( who & PLAYERS ) mask |= Collider::CATEGORY_PLAYER;
	if ( who & NPCS ) mask |= Collider::CATEGORY_NPC;
	if ( who & PHYSICS ) mask |= Collider::CATEGORY_DYNAMIC | Collider::CATEGORY_RAGDOLL;
	if ( who & ALL ) mask |= Collider::CATEGORY_PLAYER | Collider::CATEGORY_NPC | Collider::CATEGORY_DYNAMIC | Collider::CATEGORY_RAGDOLL | Collider::CATEGORY_PROJECTILE | Collider::CATEGORY_INTERACTABLE;
	return mask;
}
bool limen::TriggerBehavior::takes( limen::Object& self, limen::Entity& other ) {
	auto& m = this->getComponent<State>();
	if ( &other == &self || !other.hasComponent<pod::PhysicsBody>() ) return false;
	const auto& body = other.getComponent<pod::PhysicsBody>();
	const uint32_t category = body.collider.category;
	uint32_t is = 0;
	if ( category & Collider::CATEGORY_PLAYER ) is |= PLAYERS;
	if ( category & Collider::CATEGORY_NPC ) is |= NPCS;
	if ( ( category & ( Collider::CATEGORY_DYNAMIC | Collider::CATEGORY_RAGDOLL ) ) && body.inverseMass != 0.0f ) is |= PHYSICS;
	if ( ( category & ~( Collider::CATEGORY_STATIC | Collider::CATEGORY_TRIGGER ) ) || body.inverseMass != 0.0f ) is |= ALL;
	if ( !( m.who & is ) ) return false;
	return m.filter.empty() || limen::FilterBehavior::passes( self, m.filter, other );
}
const limen::stl::vector<size_t>& limen::TriggerBehavior::touching( limen::Object& self ) {
	static const limen::stl::vector<size_t> none;
	return this->hasComponent<State>() ? this->getComponent<State>().run.touching : none;
}
void limen::TriggerBehavior::empty( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	const bool quiet = m.run.spent;
	while ( !m.run.touching.empty() ) {
		const size_t uid = m.run.touching.back();
		m.run.touching.pop_back();
		::leave( self, m, uid, quiet );
	}
}
void limen::TriggerBehavior::update( limen::Object& self, const limen::stl::vector<size_t>& inside, const limen::stl::vector<size_t>& through ) {
	auto& m = this->getComponent<State>();
	auto& run = m.run;
	if ( !m.enabled ) { empty( self ); return; }
	const auto before = run.touching;
	// departures, destroyed entities included
	for ( size_t i = 0; i < run.touching.size(); ) {
		const size_t uid = run.touching[i];
		if ( ::contains( inside, uid ) ) { ++i; continue; }
		run.touching.erase( run.touching.begin() + i );
		::leave( self, m, uid, run.spent );
	}
	// arrivals: OnStartTouch, OnStartTouchAll for the first, the enter signal, the first's only when mono
	size_t first = 0;
	limen::stl::vector<size_t> passed;
	const auto come = [&]( size_t uid ) {
		if ( ::contains( run.touching, uid ) || ::contains( before, uid ) ) return false;
		auto* other = limen::Entity::find( uid );
		if ( !other || !takes( self, *other ) ) return false;
		run.touching.emplace_back( uid );
		if ( !first ) first = uid;
		if ( !run.spent ) {
			limen::io::fire( self, "OnStartTouch", {}, uid );
			if ( run.touching.size() == 1 ) limen::io::fire( self, "OnStartTouchAll", {}, uid );
			if ( !m.mono || run.touching.size() == 1 ) ::tell( self, m, m.enter, uid );
		}
		::entered( self, uid );
		return true;
	};
	for ( size_t uid : inside ) come( uid );
	for ( size_t uid : through ) if ( come( uid ) ) passed.emplace_back( uid );
	// set off by a look: OnTrigger when looked at long enough, OnTimeout when not by then; else OnTrigger when due, again every `wait` while occupied;
	// once: spent by it, or by the first signal when it signals
	if ( !m.look.target.empty() ) {
		const double at = ::now( self );
		if ( run.touching.empty() ) run.look = {};
		else if ( !run.spent && !run.look.timedOut ) {
			if ( run.look.since < 0.0 ) run.look.since = at;
			if ( ::looking( self, m ) ) { if ( run.look.looking < 0.0 ) run.look.looking = at; }
			else run.look.looking = -1.0;
			if ( run.look.looking >= 0.0 && at - run.look.looking >= m.look.time && at >= run.next ) {
				limen::io::fire( self, "OnTrigger", {}, run.touching.front() );
				run.look.looking = -1.0;
				run.next = at + std::max( 0.0f, m.wait );
				if ( m.once ) run.spent = true;
			} else if ( m.look.timeout > 0.0f && at - run.look.since >= m.look.timeout ) {
				run.look.timedOut = true;
				limen::io::fire( self, "OnTimeout", {}, run.touching.front() );
				if ( m.once ) run.spent = true;
			}
		}
	} else if ( !run.spent && !run.touching.empty() && ::now( self ) >= run.next ) {
		limen::io::fire( self, "OnTrigger", {}, first ? first : run.touching.front() );
		run.next = ::now( self ) + std::max( 0.0f, m.wait );
		if ( m.once && !::signalling( self, m ) ) run.spent = true;
	}
	// those that entered and left within the step leave now
	for ( size_t uid : passed ) {
		run.touching.erase( std::remove( run.touching.begin(), run.touching.end(), uid ), run.touching.end() );
		::leave( self, m, uid, run.spent );
	}
}

void limen::TriggerBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );

	const auto in = [&]( const char* name, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, Kind::NONE, description, handler } ); };
	const auto meta = []( limen::Entity& e ) -> State& { return e.getComponent<State>(); };
	const auto enable = [=]( limen::Entity& e, bool on ) {
		auto& m = meta( e );
		m.enabled = on;
		if ( !on ) empty( e.as<limen::Object>() );
		e.wake();
	};
	in( "Enable", "it is touched", [=]( limen::Entity& e, const limen::io::Message& ) { enable( e, true ); } );
	in( "Disable", "nothing touches it (what is in it leaves)", [=]( limen::Entity& e, const limen::io::Message& ) { enable( e, false ); } );
	in( "DisableAndEndTouch", "as Disable", [=]( limen::Entity& e, const limen::io::Message& ) { enable( e, false ); } );
	in( "Toggle", "enabled if it is not, else disabled", [=]( limen::Entity& e, const limen::io::Message& ) { enable( e, !meta( e ).enabled ); } );
	in( "TouchTest", "OnTouching if anything is in it, else OnNotTouching", [=]( limen::Entity& e, const limen::io::Message& ) {
		auto& m = meta( e );
		if ( m.enabled ) limen::io::fire( e, m.run.touching.empty() ? "OnNotTouching" : "OnTouching", {}, e.uid() );
	} );
	for ( const auto& [ name, description ] : std::initializer_list<std::pair<const char*, const char*>>{
		{ "OnStartTouch", "something comes into it" }, { "OnStartTouchAll", "the first comes into it" },
		{ "OnEndTouch", "something leaves it" }, { "OnEndTouchAll", "the last leaves it" },
		{ "OnTrigger", "something is in it (again each wait while it is)" },
		{ "OnTouching", "TouchTest: something is in it" }, { "OnNotTouching", "TouchTest: nothing is in it" },
		{ "OnTimeout", "set off by a look: not looked at in time" },
	} ) limen::io::declare( self, limen::io::Output{ name, Kind::NONE, description } );
}
void limen::TriggerBehavior::tick( limen::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& m = this->getComponent<State>();
	auto* body = ::bodyOf( self );
	// masked to `who`; nothing while disabled, or spent without effects
	if ( body ) {
		const uint32_t mask = m.enabled && ( !m.run.spent || ::effects( self ) ) ? maskOf( m.who ) : 0;
		if ( body->collider.mask != mask ) limen::physics::setColliderMask( *body, mask );
	}
	if ( !m.enabled ) { if ( !m.run.touching.empty() ) empty( self ); }
	else if ( body ) {
		limen::stl::vector<size_t> inside, through;
		::gather( self, *body, inside, through );
		update( self, inside, through );
		if ( !m.run.touching.empty() ) ::during( self );
	}
	// asleep while empty once its body exists, woken by a touch or input; shares the movers' channel, an entity is never both
	const bool bodiless = this->hasComponent<limen::ObjectBehavior::State>() && this->getComponent<limen::ObjectBehavior::State>().physics.type == limen::ObjectBehavior::NONE;
	if ( m.run.touching.empty() && ( body || bodiless ) ) this->sleepAt( limen::scene::SLEEP_MOVER, token );
}
static limen::init::Registration TriggerBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::TriggerBehavior::tick, limen::scene::SLEEP_MOVER ); } );
void limen::TriggerBehavior::render( limen::Object& self ) {}
void limen::TriggerBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::TriggerBehavior::State::properties() {
	using Self = limen::TriggerBehavior::State;
	static const auto table = limen::property::table<Self>( "trigger", {
		LIMEN_PROPERTY( enabled, "trigger.enabled", "enabled" ),
		LIMEN_PROPERTY( who, "trigger.who", "flags: players 1, npcs 2, physics 8, all 64" ),
		LIMEN_PROPERTY( filter, "trigger.filter", "Filter name" ),
		LIMEN_PROPERTY( look.target, "trigger.look.target", "set off by a look at this (a target); none: by a touch" ),
		LIMEN_PROPERTY( look.cone, "trigger.look.cone", "how near the look: the cosine of the angle from it" ).range( -1, 1 ),
		LIMEN_PROPERTY( look.time, "trigger.look.time", "seconds looked at, on end" ).min( 0 ),
		LIMEN_PROPERTY( look.timeout, "trigger.look.timeout", "OnTimeout this long after one came in without looking; 0 never" ).min( 0 ),
		LIMEN_PROPERTY( wait, "trigger.wait", "seconds between OnTriggers" ).min( 0 ),
		LIMEN_PROPERTY( once, "trigger.once", "fire once" ),
		LIMEN_PROPERTY( enter, "trigger.enter", "signal on enter" ).named( { { "on", 0 }, { "off", 1 }, { "none", 2 } } ),
		LIMEN_PROPERTY( exit, "trigger.exit", "signal on exit" ).named( { { "on", 0 }, { "off", 1 }, { "none", 2 } } ),
		LIMEN_PROPERTY( mono, "trigger.mono", "signal only on first in and last out" ),
		LIMEN_PROPERTY( invert, "trigger.invert", "swap on and off" ),
	} );
	return table;
}
// runtime state: spent, and seconds until OnTrigger may fire again; occupants are seen again
void limen::TriggerBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	const float left = run.next < 0.0 ? 0.0f : (float) std::max( 0.0, run.next - ::now( self ) );
	if ( !run.spent && left <= 0.0f ) return;
	writer.u8( 2 );
	writer.u8( run.spent ? 2 : 0 );
	writer.f32( left );
}
void limen::TriggerBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	const uint8_t version = reader.u8(); // 1 also held enabled
	if ( version != 1 && version != 2 ) return;
	const uint8_t flags = reader.u8();
	const float left = reader.f32();
	if ( !reader.ok() ) return;
	if ( version == 1 ) enabled = flags & 1;
	run.spent = flags & 2;
	run.next = left > 0.0f ? ::now( self ) + left : -1.0;
	self.wake();
}
