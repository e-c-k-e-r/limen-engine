#include <limen/engine/inventory/inventory.h>
#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/damage/damage.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/animation/animator.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/init/init.h>
#include <limen/utils/io/console.h>
#include <limen/utils/io/fmt.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/sound/sound.h>
#include <limen/engine/effect/effect.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/renderer/renderer.h>

#include <algorithm>
#include <limits>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::HealthBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::HealthBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::HealthBehavior::State;
	using Kind = limen::io::Kind;

	float share( const State& m ) { return m.max > 0.0f ? m.health / m.max : 0.0f; }

	// its death shown: its clip on its skin from the start, or at its end when `ended` (a record's), its body out of the way where it says;
	// false while what it needs is still to come (its instance, its animator, its body in a world)
	bool lie( limen::Object& self, State& m, bool ended ) {
		if ( !m.death.solid && self.hasComponent<pod::PhysicsBody>() ) {
			auto& body = self.getComponent<pod::PhysicsBody>();
			if ( !body.world ) return false;
			// out of the way; one that holds things still met by the eye's ray, to be searched (System Shock 2's bodies)
			if ( !m.run.category ) m.run.category = body.collider.category;
			limen::physics::setColliderCategory( body, (uint32_t) ( limen::inventory::items( self ).empty() ? pod::Collider::CATEGORY_NONE : pod::Collider::CATEGORY_LOOT ) );
			if ( body.inverseMass > 0.0f ) { limen::physics::freeze( body ); m.run.froze = true; }
		}
		// a ragdoll of its model, from its pose, moving as it moved
		if ( m.death.ragdoll ) {
			if ( !limen::animator::of( self ) || !limen::graph::instanceOf( std::as_const( self ) ) ) return false;
			const pod::Vector3f velocity = self.hasComponent<pod::PhysicsBody>() ? self.getComponent<pod::PhysicsBody>().velocity : pod::Vector3f{};
			limen::animator::ragdoll( self, true );
			self.process( [&]( limen::Entity* e ) { if ( e != &self && e->hasComponent<pod::PhysicsBody>() && e->getComponent<pod::PhysicsBody>().world ) limen::physics::setVelocity( e->getComponent<pod::PhysicsBody>(), velocity ); } );
			return true;
		}
		if ( m.death.animation.empty() ) return true;
		limen::Object* root = NULL;
		const auto* node = limen::graph::nodeOf( self, &root );
		if ( !node || !root || !limen::animator::of( *root ) ) return false;
		if ( node->skin >= 0 ) limen::animator::playOn( *root, node->skin, m.death.animation, false, ended ? std::numeric_limits<float>::max() : 0.0f );
		// a corpse once it is played (a record's at once, its pose a tick to come)
		if ( m.death.corpse ) self.queueHook( "health:Settle.%UID%", ended ? 0.1f : std::max( 0.1f, limen::animator::length( *root, m.death.animation ) ) );
		return true;
	}

	// its body a box of its bones where its death left them, in its own space, a limb's breadth about them: a prop again, falling, pushed, carried,
	// met by what is shot and by the eye (one that holds things is searched); turned by what it meets, as it was not standing
	void settle( limen::Object& self, State& m ) {
		if ( !m.run.dead || !self.hasComponent<pod::PhysicsBody>() ) return;
		limen::Object* root = NULL;
		const auto* node = limen::graph::nodeOf( self, &root );
		if ( !node || !root || node->skin < 0 ) return;
		const auto& model = limen::graph::modelOf( *root );
		if ( node->skin >= (int32_t) model.skins.size() ) return;
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( *root );
		const auto found = resources.skins.map.find( model.skins[node->skin] );
		if ( found == resources.skins.map.end() || found->second.joints.empty() ) return;
		auto& body = self.getComponent<pod::PhysicsBody>();
		const auto at = limen::transform::flatten( self.getComponent<pod::Transform<>>() );
		const auto inverse = limen::quaternion::inverse( at.orientation );
		pod::Vector3f lo = { 1.0e9f, 1.0e9f, 1.0e9f }, hi = { -1.0e9f, -1.0e9f, -1.0e9f };
		for ( const auto joint : found->second.joints ) {
			const auto world = limen::matrix::multiply( limen::animator::worldOf( *root, joint ), pod::Vector3f{ 0, 0, 0 } );
			const auto local = limen::vector::divide( limen::quaternion::rotate( inverse, world - at.position ), limen::vector::max( limen::vector::abs( at.scale ), pod::Vector3f{ 1.0e-4f, 1.0e-4f, 1.0e-4f } ) );
			lo = limen::vector::min( lo, local ); hi = limen::vector::max( hi, local );
		}
		if ( !( lo.x <= hi.x ) ) return;
		const float breadth = body.collider.type == pod::ShapeType::CAPSULE ? std::max( 0.1f, body.collider.capsule.radius * 0.5f ) : 0.15f;
		const pod::Vector3f extent = limen::vector::max( ( hi - lo ) * 0.5f + pod::Vector3f{ breadth, breadth, breadth }, pod::Vector3f{ 0.1f, 0.1f, 0.1f } );
		const float mass = body.inverseMass > 0.0f ? 1.0f / body.inverseMass : 0.0f;
		if ( m.run.froze ) { limen::physics::freeze( body, false ); m.run.froze = false; }
		body.offsetPosition = {};
		body.offsetOrientation = { 0, 0, 0, 1 };
		body.angularFactor = { 1, 1, 1 };
		limen::physics::initialize( body, pod::OBB{ .center = ( lo + hi ) * 0.5f, .extent = extent } );
		if ( mass > 0.0f ) limen::physics::setMass( body, mass );
		limen::physics::setColliderCategory( body, (uint32_t) pod::Collider::CATEGORY_DYNAMIC ); // (no longer a character; what it was is given back if it lives again)
		limen::physics::setVelocity( body, {} );
		self.wake();
	}

	void changed( limen::Entity& entity, const limen::property::Property& ) {}
	static limen::init::Registration healthProperties( []{ limen::property::bind<limen::HealthBehavior::State>( ::changed ); } );
}

void limen::HealthBehavior::set( limen::Object& self, float health, size_t activator ) {
	auto& m = this->getComponent<State>();
	if ( m.run.dead ) return;
	health = std::max( 0.0f, m.max > 0.0f ? std::min( health, m.max ) : health );
	if ( health == m.health ) return;
	m.health = health;
	limen::io::fire( self, "OnHealthChanged", limen::io::Parameter::of( ::share( m ) ), activator );
	if ( m.health > 0.0f ) return;
	m.run.dead = true;
	limen::io::fire( self, "OnDeath", {}, activator );
	if ( !m.death.sound.empty() ) limen::sound::play( self, m.death.sound );
	if ( m.death.flash.w > 0.0f && self.hasComponent<pod::Transform<>>() ) {
		limen::effect::Sprite flash;
		flash.image = "effect://disk"; flash.at = limen::transform::flatten( self.getComponent<pod::Transform<>>() ).position; flash.size = 0.2f; flash.grow = 0.8f;
		flash.seconds = 0.4f; flash.color = m.death.flash; flash.blend = limen::renderer::WorldSprite::ADDITIVE;
		limen::effect::add( flash );
	}
	if ( m.run.died ) m.run.died( self, activator );
	self.callHook( "health:Died.%UID%" ); // (what it holds falls: its inventory hears it, frozen or not)
	if ( !( m.run.laid = ::lie( self, m, false ) ) ) self.queueHook( "health:Lie.%UID%", 0.1f );
	self.wake();
}
void limen::HealthBehavior::revive( limen::Object& self, float health ) {
	auto& m = this->getComponent<State>();
	if ( !m.run.dead ) return;
	m.run.dead = m.run.laid = false;
	if ( m.death.ragdoll && limen::animator::of( self ) ) limen::animator::ragdoll( self, false );
	m.health = health > 0.0f ? health : m.max > 0.0f ? m.max : 100.0f;
	if ( self.hasComponent<pod::PhysicsBody>() ) {
		auto& body = self.getComponent<pod::PhysicsBody>();
		if ( m.run.froze ) limen::physics::freeze( body, false );
		if ( m.run.category ) limen::physics::setColliderCategory( body, m.run.category );
	}
	m.run.category = 0;
	m.run.froze = false;
	limen::io::fire( self, "OnHealthChanged", limen::io::Parameter::of( ::share( m ) ), 0 );
	self.callHook( "health:Revived.%UID%" );
	self.wake();
}
bool limen::HealthBehavior::hurt( limen::Object& self, float amount, uint32_t kind, size_t inflictor, size_t attacker ) {
	auto& m = this->getComponent<State>();
	if ( m.run.dead || m.health <= 0.0f || amount == 0.0f ) return false; // dead, or nothing to take
	const size_t by = attacker ? attacker : inflictor;
	// what it takes of each of its kinds
	if ( amount > 0.0f && !m.takes.empty() ) for ( const auto& [ name, share ] : m.takes ) if ( kind & limen::damage::kindNamed( name ) ) amount *= share;
	if ( amount > 0.0f && amount < 1.0e-6f ) return true; // (none taken: immune)
	// armour takes 80% of it, a point of armour for a point of damage, as long as it lasts (Source's ARMOR_RATIO 0.2, ARMOR_BONUS 1, at least a point);
	// not a fall's
	if ( amount > 0.0f && m.armor > 0.0f && !( kind & limen::damage::FALL ) ) {
		float health = amount * 0.2f, armor = std::max( 1.0f, amount - health );
		if ( armor > m.armor ) { armor = m.armor; health = amount - armor; }
		m.armor -= armor;
		amount = std::max( 0.0f, health );
		limen::io::fire( self, "OnArmorChanged", limen::io::Parameter::of( m.armor ), by );
		if ( amount <= 0.0f ) return true;
	}
	if ( amount > 0.0f ) limen::io::fire( self, "OnDamaged", limen::io::Parameter::of( amount ), by );
	set( self, m.health - amount, by );
	return true;
}

void limen::HealthBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	if ( m.max <= 0.0f ) m.max = m.health;
	limen::io::attach( self );

	const auto in = [&]( const char* name, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, Kind::FLOAT, description, handler } ); };
	in( "SetHealth", "it has this much (at 0 it dies)", []( limen::Entity& e, const limen::io::Message& msg ) { set( e.as<limen::Object>(), msg.parameter.number, msg.activator ); } );
	in( "AddHealth", "it is given this much, up to its most", []( limen::Entity& e, const limen::io::Message& msg ) { auto& m = e.getComponent<State>(); set( e.as<limen::Object>(), m.health + std::max( 0.0f, msg.parameter.number ), msg.activator ); } );
	in( "RemoveHealth", "this much is taken, as damage", []( limen::Entity& e, const limen::io::Message& msg ) { limen::damage::apply( e, std::max( 0.0f, msg.parameter.number ), limen::damage::GENERIC, msg.caller, msg.activator ); } );
	limen::io::declare( self, limen::io::Output{ "OnDamaged", Kind::FLOAT, "it is hurt (how much)" } );
	limen::io::declare( self, limen::io::Output{ "OnHealthChanged", Kind::FLOAT, "its health changes (its share of its most)" } );
	limen::io::declare( self, limen::io::Output{ "OnDeath", Kind::NONE, "it has none left" } );
	limen::io::declare( self, limen::io::Output{ "OnArmorChanged", Kind::FLOAT, "its armour took some of a hurt (what is left)" } );
	// dead and not yet shown (its instance to come, or a record's): again until it is
	this->addHook( "health:Settle.%UID%", [&]() { ::settle( self, this->getComponent<State>() ); } );
	this->addHook( "health:Lie.%UID%", [&]() {
		auto& m = this->getComponent<State>();
		if ( !m.run.dead || m.run.laid ) return;
		if ( !( m.run.laid = ::lie( self, m, true ) ) ) self.queueHook( "health:Lie.%UID%", 0.25f );
	} );
}
void limen::HealthBehavior::tick( limen::Object& self ) {}
void limen::HealthBehavior::render( limen::Object& self ) {}
void limen::HealthBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::HealthBehavior::State::properties() {
	using Self = limen::HealthBehavior::State;
	static const auto table = limen::property::table<Self>( "health", {
		LIMEN_PROPERTY( health, "health.health", "health; 0 at start = invulnerable" ).min( 0 ),
		LIMEN_PROPERTY( max, "health.max", "max health; 0 = starting health" ).min( 0 ).derive(),
		LIMEN_PROPERTY( armor, "health.armor", "armour: takes 80% of a hurt, point for point, while it lasts" ).min( 0 ),
		LIMEN_PROPERTY( armorMax, "health.armorMax", "the most armour it holds; 0 none" ).min( 0 ),
		LIMEN_PROPERTY( takes, "health.takes", "how much of each kind of damage it takes, by kind (bullet, blast, emp, pierce...); unlisted whole" ),
		LIMEN_PROPERTY( blood, "health.blood", "a hit on it shows a puff and a splat of this colour; none (alpha 0) it does not bleed" ),
		LIMEN_PROPERTY( death.animation, "health.death.animation", "a clip played once on its skin as it dies, held at its end" ),
		LIMEN_PROPERTY( death.solid, "health.death.solid", "its body stays in the way once it is dead; not: nothing hits it and it stays where it fell" ),
		LIMEN_PROPERTY( death.ragdoll, "health.death.ragdoll", "its model falls as a ragdoll from where it stood as it dies" ),
		LIMEN_PROPERTY( death.corpse, "health.death.corpse", "its death played, its body is a box of its bones where they lie, a prop: pushed, carried, shot" ),
		LIMEN_PROPERTY( death.sound, "health.death.sound", "what it sounds as it dies, on it" ),
		LIMEN_PROPERTY( death.flash, "health.death.flash", "a flash of this colour where it is as it dies; none (alpha 0) none" ),
	} );
	return table;
}
// runtime state beyond health: whether it died
void limen::HealthBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	if ( !run.dead ) return;
	writer.u8( 2 );
}
void limen::HealthBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	const uint8_t version = reader.u8();
	if ( version == 2 ) { run.dead = true; run.laid = false; self.queueHook( "health:Lie.%UID%", 0.0f ); return; }
	if ( version != 1 ) return; // 1 also held health
	const float had = reader.f32();
	const bool dead = reader.u8() != 0;
	if ( !reader.ok() ) return;
	health = had;
	run.dead = dead;
	if ( dead ) self.queueHook( "health:Lie.%UID%", 0.0f );
}
// Source's `kill`: the player (or an entity by uid) dies, as a hurt of all it has would kill it
static limen::init::Registration healthCommands( []{
	limen::console::registerCommand( "kill", "the player (or uid) dies: kill [uid]", []( const limen::stl::vector<limen::stl::string>& a ) -> limen::stl::string {
		limen::Entity* who = nullptr;
		if ( !a.empty() && !a[0].empty() ) who = limen::Entity::find( (size_t) std::strtoull( a[0].c_str(), NULL, 10 ) );
		else if ( !limen::scene::scenes.empty() ) { auto& scene = limen::scene::current(); auto& player = scene.getPlayer(); if ( player.uid() != scene.uid() ) who = &player; }
		if ( !who || !who->hasComponent<limen::HealthBehavior::State>() ) return "error: no one with health";
		limen::HealthBehavior::set( who->as<limen::Object>(), 0.0f );
		return FMT_FORMAT( "{} killed", who->name() );
	} );
} );
