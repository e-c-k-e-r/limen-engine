#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/sound/sound.h>
#include <limen/engine/light/flash.h>
#include <limen/engine/effect/effect.h>
#include <limen/utils/renderer/backend.h>
#include <algorithm>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/time/time.h>
#include <limen/utils/init/init.h>

#include "../volume/behavior.h"

LIMEN_BEHAVIOR_REGISTER_CPP(limen::ExplosiveBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::ExplosiveBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::ExplosiveBehavior::State;
	using Kind = limen::io::Kind;

	// where it is: its body's middle, else its place
	pod::Vector3f middleOf( limen::Object& self ) {
		if ( self.hasComponent<pod::PhysicsBody>() ) {
			const auto& body = self.getComponent<pod::PhysicsBody>();
			if ( body.world && body.bounds.max.x >= body.bounds.min.x ) return ( body.bounds.min + body.bounds.max ) * 0.5f;
		}
		return limen::transform::flatten( self.getComponent<pod::Transform<>>() ).position;
	}
	// what is touched is a thing, not a volume (a trigger, a Dark room's box): what it is in sets nothing off
	limen::Entity* solid( size_t uid ) {
		auto* other = limen::Entity::find( uid );
		if ( !other || !other->hasComponent<pod::PhysicsBody>() ) return other;
		const auto category = other->getComponent<pod::PhysicsBody>().collider.category;
		return category == pod::Collider::CATEGORY_NONE || ( category & pod::Collider::CATEGORY_TRIGGER ) ? nullptr : other;
	}
	// something touches it but its owner
	bool touched( limen::Object& self, const State& m ) {
		if ( !self.hasComponent<pod::PhysicsBody>() ) return false;
		const auto& body = self.getComponent<pod::PhysicsBody>();
		if ( !body.world ) return false;
		for ( const size_t uid : limen::physics::getTouching( body ) ) if ( uid != m.run.attacker && uid != self.uid() && ::solid( uid ) ) return true;
		return false;
	}

	// what it touches newly: struck once each if it has health, else a bounce heard
	void strike( limen::Object& self, State& m ) {
		if ( !self.hasComponent<pod::PhysicsBody>() ) return;
		const auto& body = self.getComponent<pod::PhysicsBody>();
		if ( !body.world ) return;
		auto touching = limen::physics::getTouching( body );
		for ( const size_t uid : touching ) {
			if ( uid == m.run.attacker || uid == self.uid() || std::find( m.run.touching.begin(), m.run.touching.end(), uid ) != m.run.touching.end() ) continue;
			auto* other = ::solid( uid );
			if ( !other ) continue;
			const bool hurtable = other && other->hasComponent<limen::HealthBehavior::State>() && !other->getComponent<limen::HealthBehavior::State>().run.dead;
			if ( hurtable && std::find( m.run.struck.begin(), m.run.struck.end(), uid ) == m.run.struck.end() ) {
				m.run.struck.emplace_back( uid );
				limen::damage::apply( *other, m.strike.damage, m.strike.kind, self.uid(), m.run.attacker ? m.run.attacker : self.uid() );
				other->wake();
				if ( !m.strike.sound.empty() ) limen::sound::playAt( ::middleOf( self ), m.strike.sound );
			} else if ( !hurtable && !m.strike.bounce.empty() ) limen::sound::playAt( ::middleOf( self ), m.strike.bounce );
		}
		m.run.touching = std::move( touching );
	}

	void changed( limen::Entity& entity, const limen::property::Property& ) { entity.wake(); }
	static limen::init::Registration explosiveProperties( []{ limen::property::bind<limen::ExplosiveBehavior::State>( ::changed ); } );
}

bool limen::ExplosiveBehavior::explode( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	if ( m.run.exploded ) return false;
	m.run.exploded = true;
	const auto at = ::middleOf( self );
	if ( !m.sound.empty() ) limen::sound::playAt( at, m.sound );
	if ( m.flash > 0.0f ) limen::light::flash( at, { 1.0f, 0.75f, 0.4f }, m.flash, std::max( m.radius * 1.5f, 2.0f ), 0.2f );
	if ( !m.sprite.image.empty() ) {
		limen::effect::Sprite fire;
		fire.image = m.sprite.image; fire.at = at + pod::Vector3f{ 0, m.sprite.size * 0.3f, 0 }; fire.size = m.sprite.size > 0.0f ? m.sprite.size : m.radius * 0.6f;
		fire.seconds = m.sprite.seconds; fire.blend = limen::renderer::WorldSprite::ADDITIVE; fire.color = m.sprite.color;
		limen::effect::add( fire );
	}
	for ( const auto& each : m.rings ) {
		if ( each.image.empty() || each.size <= 0.0f || each.seconds <= 0.0f ) continue;
		limen::effect::Sprite ring;
		ring.image = each.image; ring.at = at; ring.size = 0.2f; ring.grow = each.size; // (turned to the eye: Source's beam ring)
		ring.seconds = each.seconds; ring.color = { 1, 1, 1, each.alpha }; ring.blend = limen::renderer::WorldSprite::ADDITIVE;
		limen::effect::add( ring );
	}
	limen::damage::radius( at, m.radius, m.damage, m.kind, self.uid(), m.run.attacker ? m.run.attacker : self.uid(), &self );
	limen::io::fire( self, "OnExplode", {}, m.run.attacker );
	if ( m.gone ) self.queueDeletion();
	return true;
}
void limen::ExplosiveBehavior::own( limen::Object& self, size_t attacker ) {
	if ( !this->hasComponent<State>() ) return;
	this->getComponent<State>().run.attacker = attacker;
}

void limen::ExplosiveBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	if ( m.run.since < 0.0 ) m.run.since = limen::time::current;
	limen::io::attach( self );
	limen::io::declare( self, limen::io::Input{ "Explode", Kind::NONE, "it explodes now", []( limen::Entity& e, const limen::io::Message& ) { explode( e.as<limen::Object>() ); } } );
	limen::io::declare( self, limen::io::Output{ "OnExplode", Kind::NONE, "it exploded (its owner the activator)" } );
}
void limen::ExplosiveBehavior::tick( limen::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& m = this->getComponent<State>();
	if ( m.run.exploded ) { this->sleepAt( limen::scene::SLEEP_MOVER, token ); return; }
	const bool dead = this->hasComponent<limen::HealthBehavior::State>() && this->getComponent<limen::HealthBehavior::State>().run.dead;
	const bool burnt = m.fuse > 0.0f && limen::time::current - m.run.since >= m.fuse;
	if ( dead || burnt || ( m.contact && ::touched( self, m ) ) ) { explode( self ); return; }
	if ( m.strike.damage > 0.0f ) ::strike( self, m );
	// its speed held: what it bounces off turns it, not slows it
	if ( m.speed > 0.0f && this->hasComponent<pod::PhysicsBody>() ) {
		auto& body = this->getComponent<pod::PhysicsBody>();
		const float now = limen::vector::norm( body.velocity );
		if ( body.world && now > 1.0e-3f && std::abs( now - m.speed ) > 1.0e-3f ) limen::physics::setVelocity( body, body.velocity * ( m.speed / now ) );
	}
	// nothing to wait on: it sleeps until it dies (its health wakes it) or is told
	if ( m.fuse <= 0.0f && !m.contact && m.strike.damage <= 0.0f && m.speed <= 0.0f ) this->sleepAt( limen::scene::SLEEP_MOVER, token );
}
static limen::init::Registration ExplosiveBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::ExplosiveBehavior::tick, limen::scene::SLEEP_MOVER ); } );
void limen::ExplosiveBehavior::render( limen::Object& self ) {}
void limen::ExplosiveBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::ExplosiveBehavior::State::properties() {
	using Self = limen::ExplosiveBehavior::State;
	static const auto table = limen::property::table<Self>( "explosive", {
		LIMEN_PROPERTY( damage, "explosive.damage", "damage at its middle, less to none at its radius" ),
		LIMEN_PROPERTY( radius, "explosive.radius", "metres its damage reaches" ).min( 0 ),
		LIMEN_PROPERTY( kind, "explosive.kind", "its damage's kinds (limen::damage bits)" ),
		LIMEN_PROPERTY( fuse, "explosive.fuse", "seconds from its start until it explodes; 0 none" ).min( 0 ),
		LIMEN_PROPERTY( contact, "explosive.contact", "it explodes as it touches something" ),
		LIMEN_PROPERTY( gone, "explosive.gone", "removed as it explodes" ),
		LIMEN_PROPERTY( sound, "explosive.sound", "its bang, a sound ref" ).file(),
		LIMEN_PROPERTY( flash, "explosive.flash", "its light as it goes off, its power; 0 none" ).min( 0 ),
		LIMEN_PROPERTY( sprite.image, "explosive.sprite.image", "its fire, a picture (a sprite's frames), added to what is behind" ).file(),
		LIMEN_PROPERTY( sprite.size, "explosive.sprite.size", "its fire's size, metres across; 0 from its radius" ).min( 0 ),
		LIMEN_PROPERTY( sprite.seconds, "explosive.sprite.seconds", "how long its fire shows" ).min( 0 ),
		LIMEN_PROPERTY( sprite.color, "explosive.sprite.color", "its fire's tint (a cloud of gas's colour)" ),
		LIMEN_PROPERTY( rings, "explosive.rings", "its shock rings, each a picture turned to the eye, spreading as it fades: image, size (metres across), seconds, alpha" ),
		LIMEN_PROPERTY( speed, "explosive.speed", "its speed held as it bounces, m/s; 0 its own" ).min( 0 ),
		LIMEN_PROPERTY( strike.damage, "explosive.strike.damage", "until it goes off: damage to each thing with health it touches, once; 0 none" ).min( 0 ),
		LIMEN_PROPERTY( strike.kind, "explosive.strike.kind", "its strike's damage's kinds (limen::damage bits)" ),
		LIMEN_PROPERTY( strike.sound, "explosive.strike.sound", "heard where it strikes something" ).file(),
		LIMEN_PROPERTY( strike.bounce, "explosive.strike.bounce", "heard as it touches anything it does not strike" ).file(),
	} );
	return table;
}
const limen::property::Table& limen::ExplosiveBehavior::State::Ring::properties() {
	using Self = limen::ExplosiveBehavior::State::Ring;
	static const auto table = limen::property::table<Self>( "explosive ring", {
		LIMEN_PROPERTY( image, "image", "a picture, added to what is behind" ).file(),
		LIMEN_PROPERTY( size, "size", "how far it spreads, metres across" ).min( 0 ),
		LIMEN_PROPERTY( seconds, "seconds", "how long it spreads and fades" ).min( 0 ),
		LIMEN_PROPERTY( alpha, "alpha", "how bright" ).min( 0 ),
	} );
	return table;
}
// how long its fuse has burnt, whether it went off, whose it is
void limen::ExplosiveBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	writer.u8( 1 );
	writer.f32( (float) ( limen::time::current - run.since ) );
	writer.u8( run.exploded ? 1 : 0 );
	writer.entity( run.attacker );
}
void limen::ExplosiveBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const float burnt = reader.f32();
	const bool exploded = reader.u8() != 0;
	const size_t attacker = reader.entity();
	if ( !reader.ok() ) return;
	run.since = limen::time::current - burnt;
	run.exploded = exploded;
	run.attacker = attacker;
	self.wake();
}
