#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/damage/damage.h>
#include <limen/engine/sound/sound.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/camera/camera.h>
#include <limen/utils/time/time.h>
#include <limen/utils/init/init.h>
#include "../player/input/behavior.h"
#include <limen/engine/inventory/inventory.h>
#include <limen/engine/inventory/weapon.h>

#include <algorithm>
#include <cmath>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::ChargerBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::ChargerBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::ChargerBehavior::State;
	using Kind = limen::io::Kind;

	// what of it a user can take now: its health short of its most, its armour short of its most
	bool wants( const State& m, limen::Entity& user ) {
		if ( !user.hasComponent<limen::HealthBehavior::State>() ) return false;
		const auto& health = user.getComponent<limen::HealthBehavior::State>();
		if ( health.run.dead ) return false;
		return ( m.health >= 1.0f && health.health < health.max ) || ( m.armor >= 1.0f && health.armor < health.armorMax );
	}
	// still using it: its use held, near, its eye on it
	bool using_( limen::Object& self, const State& m, limen::Entity& user ) {
		if ( !user.hasComponent<limen::PlayerInputBehavior::State>() || !user.getComponent<limen::PlayerInputBehavior::State>().use ) return false;
		if ( !user.hasComponent<pod::Camera>() || !user.hasComponent<pod::PhysicsBody>() ) return false;
		const auto eye = limen::transform::flatten( user.getComponent<pod::Camera>().transform );
		pod::Ray ray; ray.origin = eye.position; ray.direction = limen::transform::axes( eye ).forward;
		const auto query = limen::physics::rayCast( ray, limen::physics::getWorld(), &user.getComponent<pod::PhysicsBody>(), m.reach );
		return query.hit && query.body && query.body->object == &self;
	}
	void quiet( limen::Object& self, State& m ) {
		if ( !m.run.playing.empty() ) limen::sound::stop( self, m.run.playing );
		m.run.playing.clear();
		m.run.user = 0;
		m.run.owed = 0.0f;
	}
	void changed( limen::Entity& entity, const limen::property::Property& ) { entity.wake(); }
	static limen::init::Registration chargerProperties( []{ limen::property::bind<limen::ChargerBehavior::State>( ::changed ); } );
}

void limen::ChargerBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	if ( m.run.most <= 0.0f ) m.run.most = m.health + m.armor;
	limen::io::attach( self );
	limen::io::declare( self, limen::io::Input{ "Use", Kind::NONE, "who uses it is given what it has, while the use is held", []( limen::Entity& e, const limen::io::Message& msg ) {
		auto& self = e.as<limen::Object>();
		auto& m = e.getComponent<State>();
		auto* user = limen::Entity::find( msg.activator );
		// its user's charged weapons, filled at once
		if ( m.weapons ) {
			bool filled = false;
			if ( user ) for ( auto* item : limen::inventory::items( user->as<limen::Object>() ) ) filled = limen::weapon::charge( *item, 1.0f ) || filled;
			const auto& sound = filled ? m.sounds.start : m.sounds.deny;
			if ( !sound.empty() ) limen::sound::play( self, sound );
			if ( filled || m.health + m.armor < 1.0f ) return; // (one that also gives health goes on to it)
		}
		if ( m.run.user ) return;
		if ( !user || !::wants( m, *user ) ) { if ( !m.sounds.deny.empty() ) limen::sound::play( self, m.sounds.deny ); return; }
		m.run.user = user->uid();
		if ( !m.sounds.start.empty() ) limen::sound::play( self, m.sounds.start );
		if ( !m.sounds.loop.empty() ) m.run.playing = limen::sound::play( self, m.sounds.loop, { .loop = true } );
		self.wake();
	} } );
	limen::io::declare( self, limen::io::Output{ "OutRemaining", Kind::FLOAT, "what it has left, a share of what it started with" } );
	limen::io::declare( self, limen::io::Output{ "OnEmpty", Kind::NONE, "it has nothing left to give" } );
}
void limen::ChargerBehavior::tick( limen::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& m = this->getComponent<State>();
	auto* user = m.run.user ? limen::Entity::find( m.run.user ) : nullptr;
	if ( !user ) { if ( m.run.user ) ::quiet( self, m ); this->sleepAt( limen::scene::SLEEP_MOVER, token ); return; }
	if ( !::using_( self, m, *user ) || !::wants( m, *user ) ) { ::quiet( self, m ); this->sleepAt( limen::scene::SLEEP_MOVER, token ); return; }
	// a point at a time, health before armour
	m.run.owed += m.rate * limen::time::delta;
	auto& health = user->getComponent<limen::HealthBehavior::State>();
	bool gave = false;
	while ( m.run.owed >= 1.0f ) {
		m.run.owed -= 1.0f;
		if ( m.health >= 1.0f && health.health < health.max ) { m.health -= 1.0f; limen::damage::apply( *user, -1.0f, limen::damage::GENERIC, self.uid(), self.uid() ); gave = true; }
		else if ( m.armor >= 1.0f && health.armor < health.armorMax ) { m.armor -= 1.0f; health.armor = std::min( health.armorMax, health.armor + 1.0f ); gave = true; }
		else break;
	}
	if ( gave ) limen::io::fire( self, "OutRemaining", limen::io::Parameter::of( m.run.most > 0.0f ? ( m.health + m.armor ) / m.run.most : 0.0f ), m.run.user );
	if ( m.health < 1.0f && m.armor < 1.0f ) { limen::io::fire( self, "OnEmpty", {}, m.run.user ); ::quiet( self, m ); }
}
static limen::init::Registration ChargerBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::ChargerBehavior::tick, limen::scene::SLEEP_MOVER ); } );
void limen::ChargerBehavior::render( limen::Object& self ) {}
void limen::ChargerBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::ChargerBehavior::State::properties() {
	using Self = limen::ChargerBehavior::State;
	static const auto table = limen::property::table<Self>( "charger", {
		LIMEN_PROPERTY( health, "charger.health", "health it has left to give" ).min( 0 ),
		LIMEN_PROPERTY( armor, "charger.armor", "armour it has left to give" ).min( 0 ),
		LIMEN_PROPERTY( rate, "charger.rate", "points a second" ).min( 0 ),
		LIMEN_PROPERTY( reach, "charger.reach", "metres from the user's eye, still using it" ).min( 0 ),
		LIMEN_PROPERTY( weapons, "charger.weapons", "a use fills its user's charged weapons (an energy gun's charge) at once" ),
		LIMEN_PROPERTY( sounds.start, "charger.sounds.start", "as a use starts it" ).file(),
		LIMEN_PROPERTY( sounds.loop, "charger.sounds.loop", "while it gives, looped" ).file(),
		LIMEN_PROPERTY( sounds.deny, "charger.sounds.deny", "a use it has nothing for" ).file(),
	} );
	return table;
}
// what it has left
void limen::ChargerBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	writer.u8( 1 );
	writer.f32( health );
	writer.f32( armor );
	writer.f32( run.most );
}
void limen::ChargerBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const float h = reader.f32(), a = reader.f32(), most = reader.f32();
	if ( !reader.ok() ) return;
	health = h; armor = a; run.most = most;
}
