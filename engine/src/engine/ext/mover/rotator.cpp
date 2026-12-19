#include "behavior.h"
#include <uf/engine/description/description.h>

#include <uf/engine/io/io.h>
#include <uf/engine/damage/damage.h>
#include <uf/engine/sound/sound.h>
#include <uf/engine/record/record.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/property/entity.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/time/time.h>
#include <uf/utils/singletons/pre_main.h>

#include <algorithm>
#include <cmath>

UF_BEHAVIOR_REGISTER_CPP(ext::RotatorBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::RotatorBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using Metadata = ext::RotatorBehavior::Metadata;
	using Kind = uf::io::Kind;
	constexpr float RAD = 3.14159265358979f / 180.0f;

	pod::Vector3f unit( const pod::Vector3f& v ) { const float n = uf::vector::norm( v ); return n > 1.0e-6f ? v / n : pod::Vector3f{ 0, 1, 0 }; }
	// toward a share of its speed (it wakes to get there)
	void target( uf::Object& self, Metadata& m, float share ) {
		m.run.target = std::clamp( share, 0.0f, 1.0f );
		self.wake();
	}

	void changed( uf::Entity& entity, const uf::property::Property& property ) {
		auto& self = entity.as<uf::Object>();
		auto& m = self.getComponent<Metadata>();
		if ( property.name == "rotator.on" ) ::target( self, m, m.on ? 1.0f : 0.0f );
		if ( property.name == "rotator.reverse" ) m.run.way = m.reverse ? -1.0f : 1.0f;
		self.wake();
	}
	static uf::StaticInitialization rotatorProperties( []{ uf::property::bind<ext::RotatorBehavior::Metadata>( ::changed ); } );
}

void ext::RotatorBehavior::advance( uf::Object& self, float dt ) {
	auto& m = this->getComponent<Metadata>();
	auto& run = m.run;
	if ( dt <= 0.0f || ( run.share == 0.0f && run.target == 0.0f ) ) return;
	// its share goes to its target over its spin up (none: at once)
	if ( m.spinUp > 0.0f ) {
		const float step = dt / m.spinUp;
		run.share = run.share < run.target ? std::min( run.target, run.share + step ) : std::max( run.target, run.share - step );
	} else run.share = run.target;
	// (a sound that loops while it turns)
	if ( run.share > 0.0f && !run.started ) {
		run.started = true;
		if ( !m.sound.empty() ) run.sound = uf::sound::play( self, m.sound, { .loop = true, .spatial = true, .unique = true } );
	} else if ( run.share == 0.0f && run.started ) {
		run.started = false;
		uf::sound::stop( self, run.sound );
		run.sound.clear();
	}
	if ( run.share == 0.0f ) return;
	if ( m.blockDamage > 0.0f ) uf::damage::contacts( self, m.blockDamage * dt ); // (what it meets as it turns)
	const float angle = m.speed * run.share * run.way * dt * RAD;
	auto& transform = this->getComponent<pod::Transform<>>();
	if ( self.hasComponent<pod::PhysicsBody>() && self.getComponent<pod::PhysicsBody>().world ) {
		// (its body turns in the world: its axis is its parent's)
		const auto axis = transform.reference ? uf::quaternion::rotate( uf::transform::flatten( *transform.reference ).orientation, ::unit( m.axis ) ) : ::unit( m.axis );
		uf::physics::applyRotation( self.getComponent<pod::PhysicsBody>(), uf::quaternion::axisAngle( axis, angle ) );
	} else uf::transform::rotate( transform, uf::quaternion::axisAngle( ::unit( m.axis ), angle ) );
}

void ext::RotatorBehavior::initialize( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	uf::description::load( self, m );
	UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( m );
	m.run.share = m.run.target = m.on ? 1.0f : 0.0f;
	m.run.way = m.reverse ? -1.0f : 1.0f;

	const auto in = [&]( const char* name, Kind kind, const char* description, uf::io::Handler handler ) { uf::io::declare( self, uf::io::Input{ name, kind, description, handler } ); };
	const auto meta = []( uf::Entity& e ) -> Metadata& { return e.getComponent<Metadata>(); };
	in( "Start", Kind::NONE, "it turns", [=]( uf::Entity& e, const uf::io::Message& ) { ::target( e.as<uf::Object>(), meta( e ), 1.0f ); } );
	in( "Stop", Kind::NONE, "it stops", [=]( uf::Entity& e, const uf::io::Message& ) { ::target( e.as<uf::Object>(), meta( e ), 0.0f ); } );
	in( "Toggle", Kind::NONE, "it stops if it turns, else turns", [=]( uf::Entity& e, const uf::io::Message& ) { auto& m = meta( e ); ::target( e.as<uf::Object>(), m, m.run.target > 0.0f ? 0.0f : 1.0f ); } );
	in( "Reverse", Kind::NONE, "it turns the other way", [=]( uf::Entity& e, const uf::io::Message& ) { auto& m = meta( e ); m.run.way = -m.run.way; e.wake(); } );
	in( "StartForward", Kind::NONE, "it turns its own way", [=]( uf::Entity& e, const uf::io::Message& ) { auto& m = meta( e ); m.run.way = m.reverse ? -1.0f : 1.0f; ::target( e.as<uf::Object>(), m, 1.0f ); } );
	in( "StartBackward", Kind::NONE, "it turns the other way", [=]( uf::Entity& e, const uf::io::Message& ) { auto& m = meta( e ); m.run.way = m.reverse ? 1.0f : -1.0f; ::target( e.as<uf::Object>(), m, 1.0f ); } );
	in( "SetSpeed", Kind::FLOAT, "a share of its speed: 0 to 1", [=]( uf::Entity& e, const uf::io::Message& msg ) { ::target( e.as<uf::Object>(), meta( e ), msg.parameter.number ); } );
}
void ext::RotatorBehavior::tick( uf::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& m = this->getComponent<Metadata>();
	advance( self, uf::time::simulation::delta );
	if ( m.run.share == 0.0f && m.run.target == 0.0f ) this->sleepAt( uf::scene::SLEEP_MOVER, token ); // (still: asleep until it is told)
}
static uf::StaticInitialization RotatorBehaviorSleeper( []{ uf::scene::registerSleeper( &ext::RotatorBehavior::tick, uf::scene::SLEEP_MOVER ); } );
void ext::RotatorBehavior::render( uf::Object& self ) {}
void ext::RotatorBehavior::destroy( uf::Object& self ) {}
#undef this

const uf::property::Table& ext::RotatorBehavior::Metadata::properties() {
	using Self = ext::RotatorBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "rotator", {
		UF_PROPERTY( axis, "rotator.axis", "rotation axis, parent space" ),
		UF_PROPERTY( speed, "rotator.speed", "max speed, degrees/s" ).min( 0 ),
		UF_PROPERTY( on, "rotator.on", "turning" ),
		UF_PROPERTY( reverse, "rotator.reverse", "reverse direction" ),
		UF_PROPERTY( spinUp, "rotator.spinUp", "spin up/down time, seconds" ).min( 0 ),
		UF_PROPERTY( blockDamage, "rotator.blockDamage", "damage/s to blockers" ).min( 0 ),
		UF_PROPERTY( sound, "rotator.sound", "turning sound (file, script:, schema:, tags:)" ),
	} );
	return table;
}
// what a record keeps: nothing while it is as it was made; else its share, its target and its way
void ext::RotatorBehavior::Metadata::pack( uf::Object& self, uf::record::Writer& writer ) {
	const float made = on ? 1.0f : 0.0f;
	if ( run.share == made && run.target == made && run.way == ( reverse ? -1.0f : 1.0f ) ) return;
	writer.u8( 1 );
	writer.f32( run.share );
	writer.f32( run.target );
	writer.f32( run.way );
}
void ext::RotatorBehavior::Metadata::unpack( uf::Object& self, uf::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const float share = reader.f32(), target = reader.f32(), way = reader.f32();
	if ( !reader.ok() ) return;
	run.share = std::clamp( share, 0.0f, 1.0f ); run.target = std::clamp( target, 0.0f, 1.0f ); run.way = way < 0.0f ? -1.0f : 1.0f;
	run.started = false;
	self.wake();
}
