#include "behavior.h"
#include <uf/engine/description/description.h>

#include <uf/engine/io/io.h>
#include <uf/engine/object/behavior.h>
#include <uf/engine/record/record.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/property/entity.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/time/time.h>
#include <uf/utils/singletons/pre_main.h>

#include <algorithm>

UF_BEHAVIOR_REGISTER_CPP(ext::TriggerBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::TriggerBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using Metadata = ext::TriggerBehavior::Metadata;
	using Signal = ext::TriggerBehavior::Signal;
	using Kind = uf::io::Kind;
	using Collider = pod::Collider;

	double now( uf::Object& self ) { auto* state = uf::io::stateOf( self ); return state ? state->now() : uf::time::simulation::current; }
	pod::PhysicsBody* bodyOf( uf::Object& self ) {
		if ( !self.hasComponent<pod::PhysicsBody>() ) return nullptr;
		auto& body = self.getComponent<pod::PhysicsBody>();
		return body.world ? &body : nullptr;
	}
	bool contains( const uf::stl::vector<size_t>& list, size_t uid ) { return std::find( list.begin(), list.end(), uid ) != list.end(); }
	// Dark's: on and off along its signal links
	bool signalling( uf::Object& self, const Metadata& m ) {
		return ( m.enter != Signal::NONE || m.exit != Signal::NONE ) && self.hasComponent<uf::io::Links>() && !self.getComponent<uf::io::Links>().signals.empty();
	}

	// effect behaviors on its entity, told of arrivals and departures and run while occupied
	bool effects( uf::Object& self ) {
		return self.hasComponent<ext::HurtBehavior::Metadata>() || self.hasComponent<ext::PushBehavior::Metadata>() || self.hasComponent<ext::GravityBehavior::Metadata>()
			|| self.hasComponent<ext::TeleportBehavior::Metadata>() || self.hasComponent<ext::RemoveBehavior::Metadata>();
	}
	void entered( uf::Object& self, size_t uid ) {
		if ( self.hasComponent<ext::GravityBehavior::Metadata>() ) ext::GravityBehavior::entered( self, uid );
		if ( self.hasComponent<ext::TeleportBehavior::Metadata>() ) ext::TeleportBehavior::entered( self, uid );
		if ( self.hasComponent<ext::RemoveBehavior::Metadata>() ) ext::RemoveBehavior::entered( self, uid );
	}
	void left( uf::Object& self, size_t uid ) {
		if ( self.hasComponent<ext::HurtBehavior::Metadata>() ) ext::HurtBehavior::left( self, uid );
		if ( self.hasComponent<ext::GravityBehavior::Metadata>() ) ext::GravityBehavior::left( self, uid );
	}
	void during( uf::Object& self ) {
		if ( self.hasComponent<ext::HurtBehavior::Metadata>() ) ext::HurtBehavior::during( self );
		if ( self.hasComponent<ext::PushBehavior::Metadata>() ) ext::PushBehavior::during( self );
	}

	// Dark's on and off along its signal links; once: spent by the first
	void tell( uf::Object& self, Metadata& m, Signal signal, size_t activator ) {
		if ( signal == Signal::NONE ) return;
		uf::io::signal( self, ( signal == Signal::ON ) != m.invert, activator );
		if ( m.once && ::signalling( self, m ) ) m.run.spent = true;
	}
	// outputs unless quiet, then its effects are told
	void leave( uf::Object& self, Metadata& m, size_t uid, bool quiet ) {
		if ( !quiet ) {
			uf::io::fire( self, "OnEndTouch", {}, uid );
			if ( m.run.touching.empty() ) uf::io::fire( self, "OnEndTouchAll", {}, uid );
			if ( !m.mono || m.run.touching.empty() ) ::tell( self, m, m.exit, uid );
		}
		::left( self, uid );
	}

	// by each pair's last event: what touches its body now, and what entered and left within the step's substeps
	void gather( uf::Object& self, pod::PhysicsBody& body, uf::stl::vector<size_t>& inside, uf::stl::vector<size_t>& through ) {
		struct Pair { const pod::PhysicsBody* other; size_t uid; bool in, seen; };
		uf::stl::vector<Pair> pairs;
		for ( const auto& event : uf::physics::getCollisionEvents( body ) ) {
			const auto* other = event.a == &body ? event.b : event.a;
			if ( !other || other == &body || !other->object || other->object == &self ) continue;
			const bool in = event.state != pod::CollisionState::EXIT;
			auto it = std::find_if( pairs.begin(), pairs.end(), [&]( const Pair& p ) { return p.other == other; } );
			if ( it == pairs.end() ) pairs.push_back( { other, other->object->getUid(), in, in } );
			else { it->in = in; it->seen = it->seen || in; }
		}
		for ( const auto& pair : pairs ) if ( pair.in && !::contains( inside, pair.uid ) ) inside.emplace_back( pair.uid );
		for ( const auto& pair : pairs ) if ( pair.seen && !pair.in && !::contains( inside, pair.uid ) && !::contains( through, pair.uid ) ) through.emplace_back( pair.uid );
	}

	void changed( uf::Entity& entity, const uf::property::Property& ) { entity.wake(); }
	static uf::StaticInitialization triggerProperties( []{ uf::property::bind<ext::TriggerBehavior::Metadata>( ::changed ); } );
}

uint32_t ext::TriggerBehavior::maskOf( uint32_t who ) {
	uint32_t mask = 0;
	if ( who & PLAYERS ) mask |= Collider::CATEGORY_PLAYER;
	if ( who & NPCS ) mask |= Collider::CATEGORY_NPC;
	if ( who & PHYSICS ) mask |= Collider::CATEGORY_DYNAMIC | Collider::CATEGORY_RAGDOLL;
	if ( who & ALL ) mask |= Collider::CATEGORY_PLAYER | Collider::CATEGORY_NPC | Collider::CATEGORY_DYNAMIC | Collider::CATEGORY_RAGDOLL | Collider::CATEGORY_PROJECTILE | Collider::CATEGORY_INTERACTABLE;
	return mask;
}
bool ext::TriggerBehavior::takes( uf::Object& self, uf::Entity& other ) {
	auto& m = this->getComponent<Metadata>();
	if ( &other == &self || !other.hasComponent<pod::PhysicsBody>() ) return false;
	const auto& body = other.getComponent<pod::PhysicsBody>();
	const uint32_t category = body.collider.category;
	uint32_t is = 0;
	if ( category & Collider::CATEGORY_PLAYER ) is |= PLAYERS;
	if ( category & Collider::CATEGORY_NPC ) is |= NPCS;
	if ( ( category & ( Collider::CATEGORY_DYNAMIC | Collider::CATEGORY_RAGDOLL ) ) && body.inverseMass != 0.0f ) is |= PHYSICS;
	if ( ( category & ~( Collider::CATEGORY_STATIC | Collider::CATEGORY_TRIGGER ) ) || body.inverseMass != 0.0f ) is |= ALL;
	if ( !( m.who & is ) ) return false;
	return m.filter.empty() || ext::FilterBehavior::passes( self, m.filter, other );
}
const uf::stl::vector<size_t>& ext::TriggerBehavior::touching( uf::Object& self ) {
	static const uf::stl::vector<size_t> none;
	return this->hasComponent<Metadata>() ? this->getComponent<Metadata>().run.touching : none;
}
void ext::TriggerBehavior::empty( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	const bool quiet = m.run.spent;
	while ( !m.run.touching.empty() ) {
		const size_t uid = m.run.touching.back();
		m.run.touching.pop_back();
		::leave( self, m, uid, quiet );
	}
}
void ext::TriggerBehavior::update( uf::Object& self, const uf::stl::vector<size_t>& inside, const uf::stl::vector<size_t>& through ) {
	auto& m = this->getComponent<Metadata>();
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
	uf::stl::vector<size_t> passed;
	const auto come = [&]( size_t uid ) {
		if ( ::contains( run.touching, uid ) || ::contains( before, uid ) ) return false;
		auto* other = uf::Entity::find( uid );
		if ( !other || !takes( self, *other ) ) return false;
		run.touching.emplace_back( uid );
		if ( !first ) first = uid;
		if ( !run.spent ) {
			uf::io::fire( self, "OnStartTouch", {}, uid );
			if ( run.touching.size() == 1 ) uf::io::fire( self, "OnStartTouchAll", {}, uid );
			if ( !m.mono || run.touching.size() == 1 ) ::tell( self, m, m.enter, uid );
		}
		::entered( self, uid );
		return true;
	};
	for ( size_t uid : inside ) come( uid );
	for ( size_t uid : through ) if ( come( uid ) ) passed.emplace_back( uid );
	// OnTrigger when due, again every `wait` while occupied; once: spent by it, or by the first signal when it signals
	if ( !run.spent && !run.touching.empty() && ::now( self ) >= run.next ) {
		uf::io::fire( self, "OnTrigger", {}, first ? first : run.touching.front() );
		run.next = ::now( self ) + std::max( 0.0f, m.wait );
		if ( m.once && !::signalling( self, m ) ) run.spent = true;
	}
	// those that entered and left within the step leave now
	for ( size_t uid : passed ) {
		run.touching.erase( std::remove( run.touching.begin(), run.touching.end(), uid ), run.touching.end() );
		::leave( self, m, uid, run.spent );
	}
}

void ext::TriggerBehavior::initialize( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	uf::description::load( self, m );
	UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( m );
	uf::io::attach( self );

	const auto in = [&]( const char* name, const char* description, uf::io::Handler handler ) { uf::io::declare( self, uf::io::Input{ name, Kind::NONE, description, handler } ); };
	const auto meta = []( uf::Entity& e ) -> Metadata& { return e.getComponent<Metadata>(); };
	const auto enable = [=]( uf::Entity& e, bool on ) {
		auto& m = meta( e );
		m.enabled = on;
		if ( !on ) empty( e.as<uf::Object>() );
		e.wake();
	};
	in( "Enable", "it is touched", [=]( uf::Entity& e, const uf::io::Message& ) { enable( e, true ); } );
	in( "Disable", "nothing touches it (what is in it leaves)", [=]( uf::Entity& e, const uf::io::Message& ) { enable( e, false ); } );
	in( "DisableAndEndTouch", "as Disable", [=]( uf::Entity& e, const uf::io::Message& ) { enable( e, false ); } );
	in( "Toggle", "enabled if it is not, else disabled", [=]( uf::Entity& e, const uf::io::Message& ) { enable( e, !meta( e ).enabled ); } );
	in( "TouchTest", "OnTouching if anything is in it, else OnNotTouching", [=]( uf::Entity& e, const uf::io::Message& ) {
		auto& m = meta( e );
		if ( m.enabled ) uf::io::fire( e, m.run.touching.empty() ? "OnNotTouching" : "OnTouching", {}, e.getUid() );
	} );
	for ( const auto& [ name, description ] : std::initializer_list<std::pair<const char*, const char*>>{
		{ "OnStartTouch", "something comes into it" }, { "OnStartTouchAll", "the first comes into it" },
		{ "OnEndTouch", "something leaves it" }, { "OnEndTouchAll", "the last leaves it" },
		{ "OnTrigger", "something is in it (again each wait while it is)" },
		{ "OnTouching", "TouchTest: something is in it" }, { "OnNotTouching", "TouchTest: nothing is in it" },
	} ) uf::io::declare( self, uf::io::Output{ name, Kind::NONE, description } );
}
void ext::TriggerBehavior::tick( uf::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& m = this->getComponent<Metadata>();
	auto* body = ::bodyOf( self );
	// masked to `who`; nothing while disabled, or spent without effects
	if ( body ) {
		const uint32_t mask = m.enabled && ( !m.run.spent || ::effects( self ) ) ? maskOf( m.who ) : 0;
		if ( body->collider.mask != mask ) uf::physics::setColliderMask( *body, mask );
	}
	if ( !m.enabled ) { if ( !m.run.touching.empty() ) empty( self ); }
	else if ( body ) {
		uf::stl::vector<size_t> inside, through;
		::gather( self, *body, inside, through );
		update( self, inside, through );
		if ( !m.run.touching.empty() ) ::during( self );
	}
	// asleep while empty once its body exists, woken by a touch or input; shares the movers' channel, an entity is never both
	const bool bodiless = this->hasComponent<uf::ObjectBehavior::Metadata>() && this->getComponent<uf::ObjectBehavior::Metadata>().physics.type == uf::ObjectBehavior::NONE;
	if ( m.run.touching.empty() && ( body || bodiless ) ) this->sleepAt( uf::scene::SLEEP_MOVER, token );
}
static uf::StaticInitialization TriggerBehaviorSleeper( []{ uf::scene::registerSleeper( &ext::TriggerBehavior::tick, uf::scene::SLEEP_MOVER ); } );
void ext::TriggerBehavior::render( uf::Object& self ) {}
void ext::TriggerBehavior::destroy( uf::Object& self ) {}
#undef this

const uf::property::Table& ext::TriggerBehavior::Metadata::properties() {
	using Self = ext::TriggerBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "trigger", {
		UF_PROPERTY( enabled, "trigger.enabled", "enabled" ),
		UF_PROPERTY( who, "trigger.who", "flags: players 1, npcs 2, physics 8, all 64" ),
		UF_PROPERTY( filter, "trigger.filter", "Filter name" ),
		UF_PROPERTY( wait, "trigger.wait", "seconds between OnTriggers" ).min( 0 ),
		UF_PROPERTY( once, "trigger.once", "fire once" ),
		UF_PROPERTY( enter, "trigger.enter", "signal on enter" ).named( { { "on", 0 }, { "off", 1 }, { "none", 2 } } ),
		UF_PROPERTY( exit, "trigger.exit", "signal on exit" ).named( { { "on", 0 }, { "off", 1 }, { "none", 2 } } ),
		UF_PROPERTY( mono, "trigger.mono", "signal only on first in and last out" ),
		UF_PROPERTY( invert, "trigger.invert", "swap on and off" ),
	} );
	return table;
}
// runtime state: spent, and seconds until OnTrigger may fire again; occupants are seen again
void ext::TriggerBehavior::Metadata::pack( uf::Object& self, uf::record::Writer& writer ) {
	const float left = run.next < 0.0 ? 0.0f : (float) std::max( 0.0, run.next - ::now( self ) );
	if ( !run.spent && left <= 0.0f ) return;
	writer.u8( 2 );
	writer.u8( run.spent ? 2 : 0 );
	writer.f32( left );
}
void ext::TriggerBehavior::Metadata::unpack( uf::Object& self, uf::record::Reader& reader ) {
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
