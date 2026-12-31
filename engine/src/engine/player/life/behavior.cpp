#include "behavior.h"
#include "../model/behavior.h"
#include "../input/behavior.h"
#include "../camera/behavior.h"
#include "../movement/behavior.h"
#include "../../volume/behavior.h"
#include <limen/engine/description/description.h>
#include <limen/engine/animation/animator.h>
#include <limen/engine/inventory/inventory.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/camera/camera.h>
#include <limen/utils/time/time.h>
#include <limen/utils/io/inputs.h>
#include <limen/utils/init/init.h>
#include <limen/engine/property/entity.h>
#include <limen/engine/gui/gui.h>
#include <algorithm>
#include <cmath>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::PlayerLifeBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::PlayerLifeBehavior, ticks = true, renders = false, thread = "")
LIMEN_BEHAVIOR_REGISTER_CPP(limen::PlayerRulesBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::PlayerRulesBehavior, ticks = true, renders = false, thread = "")
#define this (&self)
namespace {
	using State = limen::PlayerLifeBehavior::State;

	bool deadOf( limen::Object& self ) { return self.hasComponent<limen::HealthBehavior::State>() && self.getComponent<limen::HealthBehavior::State>().run.dead; }
	// its body: the child its PlayerModelBehavior is on
	limen::Object* bodyOf( limen::Object& self ) {
		for ( auto* child : self.getChildren() ) if ( child->hasComponent<limen::PlayerModelBehavior::State>() ) return &child->as<limen::Object>();
		return nullptr;
	}
	// what of its body is animated: it, or the child its model is on
	limen::Object* animatedOf( limen::Object& body ) {
		if ( limen::animator::of( body ) ) return &body;
		for ( auto* child : body.getChildren() ) if ( limen::animator::of( child->as<limen::Object>() ) ) return &child->as<limen::Object>();
		return nullptr;
	}
	// a hurt since its last tick flashes its view, more for more of its health; unhurt `heal.wait` seconds it heals at its rate, whole points
	void hurtAndHeal( limen::Object& self, State& m ) {
		if ( !self.hasComponent<limen::HealthBehavior::State>() ) return;
		auto& health = self.getComponent<limen::HealthBehavior::State>();
		const double now = limen::time::current;
		if ( m.run.health >= 0.0f && health.health < m.run.health ) {
			const float share = health.max > 0.0f ? ( m.run.health - health.health ) / health.max : 1.0f;
			const float cover = m.hurt.color.w * std::clamp( std::max( share, m.hurt.least ), 0.0f, 1.0f );
			if ( cover > 0.0f && m.hurt.seconds > 0.0f ) limen::gui::fade( { m.hurt.color.x, m.hurt.color.y, m.hurt.color.z, cover }, m.hurt.seconds, 0.0f, true, false );
			m.run.hurt = now;
			m.run.healed = 0.0f;
		}
		if ( m.heal.wait >= 0.0f && m.heal.rate > 0.0f && health.health > 0.0f && health.health < health.max && now - m.run.hurt >= m.heal.wait ) {
			m.run.healed += m.heal.rate * limen::time::delta;
			const float whole = std::floor( m.run.healed );
			if ( whole >= 1.0f ) { m.run.healed -= whole; limen::HealthBehavior::set( self, std::min( health.max, health.health + whole ), self.uid() ); }
		}
		m.run.health = health.health;
	}
	// the middle of a ragdoll's bodies; false: none
	bool centreOf( limen::Object& root, pod::Vector3f& at ) {
		pod::Vector3f sum = {};
		size_t n = 0;
		root.process( [&]( limen::Entity* e ) {
			if ( !e->hasComponent<pod::PhysicsBody>() ) return;
			sum += limen::transform::flatten( e->getComponent<pod::Transform<>>() ).position;
			++n;
		} );
		if ( !n ) return false;
		at = sum / (float) n;
		return true;
	}

	// it dies: its own body held where it is, out of the way; its model left where it stood, shown, a ragdoll from its pose falling as it moved
	void die( limen::Object& self ) {
		auto& m = self.getComponent<State>();
		if ( m.run.dead ) return;
		m.run.dead = true;
		m.run.since = limen::time::current;
		m.run.down = true;
		auto& transform = self.getComponent<pod::Transform<>>();
		auto& camera = self.getComponent<pod::Camera>();
		m.run.eye = camera.transform;
		auto forward = limen::transform::axes( limen::transform::flatten( camera.transform ) ).forward;
		forward.y = 0.0f;
		m.run.look = limen::vector::norm( forward ) > 1.0e-4f ? limen::vector::normalize( forward ) : pod::Vector3f{ 0, 0, 1 };
	m.run.yaw = std::atan2( m.run.look.x, m.run.look.z );
	m.run.pitch = std::atan2( m.height, std::max( 1.0e-3f, m.distance ) );
		if ( !m.run.placed ) { m.run.spawn = limen::transform::flatten( transform ); m.run.placed = true; }
		// what it held in hand put away (its view gone)
		m.run.held = limen::inventory::heldIndex( self );
		limen::inventory::select( self, -1 );

		pod::Vector3f velocity = {};
		if ( self.hasComponent<pod::PhysicsBody>() ) {
			auto& body = self.getComponent<pod::PhysicsBody>();
			velocity = body.velocity;
			m.run.category = body.collider.category;
			limen::physics::setColliderCategory( body, (uint32_t) pod::Collider::CATEGORY_NONE );
			limen::physics::freeze( body );
		}
		m.run.body = 0;
		auto* body = ::bodyOf( self );
		auto* animated = body ? ::animatedOf( *body ) : nullptr;
		if ( animated ) {
			auto& model = body->getComponent<limen::PlayerModelBehavior::State>();
			auto& at = body->getComponent<pod::Transform<>>();
			m.run.bodyAt = at;
			const auto world = limen::transform::flatten( at );
			model.track = false;
			model.reference = NULL;
			at = world;
			at.reference = NULL;
			model.hide = false;
			model.set = false;
			limen::animator::ragdoll( *animated, true );
			animated->process( [&]( limen::Entity* e ) { if ( e->hasComponent<pod::PhysicsBody>() && e != &self ) limen::physics::setVelocity( e->getComponent<pod::PhysicsBody>(), velocity ); } );
			m.run.body = body->uid();
		}
		self.callHook( "player:Died.%UID%" );
	}

	// it comes back: whole, where it came in, its eye its own, its model its own again (hidden), what it started with if it holds nothing
	void comeBack( limen::Object& self ) {
		auto& m = self.getComponent<State>();
		limen::HealthBehavior::revive( self );
		auto& transform = self.getComponent<pod::Transform<>>();
		if ( self.hasComponent<pod::PhysicsBody>() ) {
			auto& body = self.getComponent<pod::PhysicsBody>();
			limen::physics::freeze( body, false );
			if ( m.run.category ) limen::physics::setColliderCategory( body, m.run.category );
			limen::physics::setVelocity( body, {} );
		}
		transform.position = m.run.spawn.position;
		transform.orientation = m.run.spawn.orientation;
		self.getComponent<pod::Camera>().transform = m.run.eye;
		if ( auto* e = m.run.body ? limen::Entity::find( m.run.body ) : nullptr ) {
			auto& body = e->as<limen::Object>();
			if ( auto* animated = ::animatedOf( body ) ) limen::animator::ragdoll( *animated, false );
			auto& model = body.getComponent<limen::PlayerModelBehavior::State>();
			body.getComponent<pod::Transform<>>() = m.run.bodyAt;
			model.track = true;
			model.hide = true;
			model.set = false;
		}
		m.run.body = 0;
		m.run.dead = false;
		// what it started with if it holds nothing (the one it starts with in hand), else what it held taken in hand again
		if ( !limen::inventory::restock( self ) && m.run.held >= 0 ) limen::inventory::select( self, m.run.held );
		self.callHook( "player:Respawned.%UID%" );
	}
}

void limen::PlayerLifeBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	this->addHook( "health:Died.%UID%", [&]() { ::die( self ); } );
}
void limen::PlayerLifeBehavior::tick( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	if ( ::deadOf( self ) && !m.run.dead ) ::die( self );
	if ( !m.run.dead ) ::hurtAndHeal( self, m );
	if ( !m.run.dead ) {
		// where it came in: where it first stands (a map puts it there as it loads)
		if ( !m.run.placed && this->hasComponent<limen::PlayerMovementBehavior::State>() && this->getComponent<limen::PlayerMovementBehavior::State>().floored && this->hasComponent<pod::PhysicsBody>() && this->getComponent<pod::PhysicsBody>().world ) {
			m.run.spawn = limen::transform::flatten( this->getComponent<pod::Transform<>>() );
			m.run.placed = true;
		}
		return;
	}
	// the eye: behind its body and above, looking at it; with none, at the floor where it fell (Half-Life 2's)
	auto& camera = this->getComponent<pod::Camera>();
	pod::Vector3f at;
	auto* body = m.run.body ? limen::Entity::find( m.run.body ) : nullptr;
	const bool controls = !this->hasComponent<limen::PlayerInputBehavior::State>() || this->getComponent<limen::PlayerInputBehavior::State>().control;
	if ( body && ::centreOf( body->as<limen::Object>(), at ) ) {
		// turned about it by the mouse as the eye is (its sensitivity's), never under it nor over its top
		if ( controls ) {
		#if LIMEN_INPUT_USE_ENUM_MOUSE
			pod::Vector2f sensitivity = { 1, 1 };
			if ( this->hasComponent<limen::PlayerCameraBehavior::State>() ) sensitivity = this->getComponent<limen::PlayerCameraBehavior::State>().mouse.sensitivity;
			const auto& mouse = limen::inputs::kbm::states::Mouse;
			m.run.yaw += mouse.x / 60.0f * sensitivity.x;
			m.run.pitch = std::clamp( m.run.pitch + mouse.y / 60.0f * sensitivity.y, -0.2f, 1.4f );
		#endif
		}
		// (turned about up to face it, then down at it: +z ahead, a pitch about +x looks down)
		const float reach = std::sqrt( m.distance * m.distance + m.height * m.height );
		const pod::Vector3f way = { std::sin( m.run.yaw ) * std::cos( m.run.pitch ), -std::sin( m.run.pitch ), std::cos( m.run.yaw ) * std::cos( m.run.pitch ) };
		pod::Vector3f from = at - way * reach;
		// short of the world in the way (a wall behind it), a hand's width off it
		if ( this->hasComponent<pod::PhysicsBody>() ) {
			const auto toward = from - at;
			const float length = limen::vector::norm( toward );
			const auto hit = length > 1.0e-4f ? limen::physics::rayCast( pod::Ray{ at, toward / length }, this->getComponent<pod::PhysicsBody>(), length, (uint32_t) pod::Collider::CATEGORY_STATIC ) : pod::RayQuery{};
			if ( hit.hit ) from = at + toward / length * std::max( 0.0f, hit.contact.penetration - 0.1f );
		}
		const auto ahead = limen::vector::normalize( at - from );
		const float yaw = std::atan2( ahead.x, ahead.z ), pitch = -std::asin( std::clamp( ahead.y, -1.0f, 1.0f ) );
		camera.transform.reference = NULL;
		camera.transform.position = from;
		camera.transform.orientation = limen::quaternion::multiply( limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, yaw ), limen::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, pitch ) );
	} else if ( this->hasComponent<pod::PhysicsBody>() ) {
		const auto& bounds = this->getComponent<pod::PhysicsBody>().bounds;
		const float t = std::min( 1.0f, (float) ( limen::time::current - m.run.since ) / 0.5f );
		const float floor = bounds.min.y + 0.25f - limen::transform::flatten( this->getComponent<pod::Transform<>>() ).position.y; // (in its own space, as the eye is)
		camera.transform.position.y = m.run.eye.position.y + ( floor - m.run.eye.position.y ) * t;
	}
	// back: an attack or a jump pressed once it may, in control
	const bool down = limen::inputs::action( "attack" ) || limen::inputs::action( "jump" );
	const bool pressed = down && !m.run.down;
	m.run.down = down;
	if ( m.respawn && pressed && controls && limen::time::current - m.run.since >= m.delay ) ::comeBack( self );
}
void limen::PlayerLifeBehavior::render( limen::Object& self ) {}
void limen::PlayerLifeBehavior::destroy( limen::Object& self ) {}
#undef this

#define this (&self)
void limen::PlayerRulesBehavior::initialize( limen::Object& self ) { self.wake(); } // (a map's entity starts asleep)
void limen::PlayerRulesBehavior::tick( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	if ( limen::scene::scenes.empty() ) return;
	auto& scene = limen::scene::current();
	auto& player = scene.getPlayer();
	if ( &player == &scene || player.uid() == m.run.given ) return;
	// (only what its own description says: the player's other settings stay)
	auto& to = player.as<limen::Object>();
	if ( to.hasComponent<limen::PlayerLifeBehavior::State>() ) limen::description::load( self, limen::PlayerLifeBehavior::State::properties(), &to.getComponent<limen::PlayerLifeBehavior::State>() );
	if ( to.hasComponent<limen::HealthBehavior::State>() ) limen::description::load( self, limen::HealthBehavior::State::properties(), &to.getComponent<limen::HealthBehavior::State>() );
	// how its game moves (movement.*), bobs its head (camera.bob.*), and falls
	if ( to.hasComponent<limen::PlayerMovementBehavior::State>() ) limen::description::load( self, limen::PlayerMovementBehavior::State::properties(), &to.getComponent<limen::PlayerMovementBehavior::State>() );
	if ( to.hasComponent<limen::PlayerCameraBehavior::State>() ) limen::description::load( self, limen::PlayerCameraBehavior::State::properties(), &to.getComponent<limen::PlayerCameraBehavior::State>() );
	if ( limen::description::sets( self, "physics.gravity" ) ) limen::property::set( to, "physics.gravity", limen::description::jsonOf( self, "physics.gravity" ) );
	m.run.given = player.uid();
}
void limen::PlayerRulesBehavior::render( limen::Object& self ) {}
void limen::PlayerRulesBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::PlayerLifeBehavior::State::properties() {
	using Self = limen::PlayerLifeBehavior::State;
	static const auto table = limen::property::table<Self>( "player life", {
		LIMEN_PROPERTY( respawn, "life.respawn", "an attack or a jump brings it back after its death" ),
		LIMEN_PROPERTY( delay, "life.delay", "seconds dead before it may come back" ).min( 0 ),
		LIMEN_PROPERTY( distance, "life.distance", "how far behind its body the eye follows it, metres" ).min( 0 ),
		LIMEN_PROPERTY( height, "life.height", "how far above its body the eye follows it, metres" ),
		LIMEN_PROPERTY( hurt.color, "life.hurt.color", "a hurt's flash: its colour, and how much it covers for a hurt of its whole health" ),
		LIMEN_PROPERTY( hurt.least, "life.hurt.least", "the least share of that a hurt covers" ).min( 0 ),
		LIMEN_PROPERTY( hurt.seconds, "life.hurt.seconds", "seconds a hurt's flash takes to clear; 0 none" ).min( 0 ),
		LIMEN_PROPERTY( heal.wait, "life.heal.wait", "seconds unhurt before it heals; below 0 never" ),
		LIMEN_PROPERTY( heal.rate, "life.heal.rate", "health a second it heals" ).min( 0 ),
	} );
	return table;
}
namespace {
	void changed( limen::Entity&, const limen::property::Property& ) {}
	static limen::init::Registration playerLifeProperties( []{ limen::property::bind<limen::PlayerLifeBehavior::State>( ::changed ); } );
}
