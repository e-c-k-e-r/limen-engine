#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/damage/damage.h>
#include <limen/engine/sound/sound.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/time/time.h>
#include <limen/utils/singletons/pre_main.h>

#include <algorithm>
#include <cmath>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::RotatorBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::RotatorBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::RotatorBehavior::State;
	using Kind = limen::io::Kind;
	constexpr float RAD = 3.14159265358979f / 180.0f;

	pod::Vector3f unit( const pod::Vector3f& v ) { const float n = limen::vector::norm( v ); return n > 1.0e-6f ? v / n : pod::Vector3f{ 0, 1, 0 }; }
	void target( limen::Object& self, State& m, float share ) {
		m.run.target = std::clamp( share, 0.0f, 1.0f );
		self.wake();
	}

	void changed( limen::Entity& entity, const limen::property::Property& property ) {
		auto& self = entity.as<limen::Object>();
		auto& m = self.getComponent<State>();
		if ( property.name == "rotator.on" ) ::target( self, m, m.on ? 1.0f : 0.0f );
		if ( property.name == "rotator.reverse" ) m.run.way = m.reverse ? -1.0f : 1.0f;
		self.wake();
	}
	static limen::StaticInitialization rotatorProperties( []{ limen::property::bind<limen::RotatorBehavior::State>( ::changed ); } );
}

void limen::RotatorBehavior::advance( limen::Object& self, float dt ) {
	auto& m = this->getComponent<State>();
	auto& run = m.run;
	if ( dt <= 0.0f || ( run.share == 0.0f && run.target == 0.0f ) ) return;
	// ramps over spinUp, at once without one
	if ( m.spinUp > 0.0f ) {
		const float step = dt / m.spinUp;
		run.share = run.share < run.target ? std::min( run.target, run.share + step ) : std::max( run.target, run.share - step );
	} else run.share = run.target;
	if ( run.share > 0.0f && !run.started ) {
		run.started = true;
		if ( !m.sound.empty() ) run.sound = limen::sound::play( self, m.sound, { .loop = true, .spatial = true, .unique = true } );
	} else if ( run.share == 0.0f && run.started ) {
		run.started = false;
		limen::sound::stop( self, run.sound );
		run.sound.clear();
	}
	if ( run.share == 0.0f ) return;
	if ( m.blockDamage > 0.0f ) limen::damage::contacts( self, m.blockDamage * dt );
	const float angle = m.speed * run.share * run.way * dt * RAD;
	auto& transform = this->getComponent<pod::Transform<>>();
	if ( self.hasComponent<pod::PhysicsBody>() && self.getComponent<pod::PhysicsBody>().world ) {
		// bodies turn in world space; the axis is in parent space
		const auto axis = transform.reference ? limen::quaternion::rotate( limen::transform::flatten( *transform.reference ).orientation, ::unit( m.axis ) ) : ::unit( m.axis );
		limen::physics::applyRotation( self.getComponent<pod::PhysicsBody>(), limen::quaternion::axisAngle( axis, angle ) );
	} else limen::transform::rotate( transform, limen::quaternion::axisAngle( ::unit( m.axis ), angle ) );
}

void limen::RotatorBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	m.run.share = m.run.target = m.on ? 1.0f : 0.0f;
	m.run.way = m.reverse ? -1.0f : 1.0f;

	const auto in = [&]( const char* name, Kind kind, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, kind, description, handler } ); };
	const auto meta = []( limen::Entity& e ) -> State& { return e.getComponent<State>(); };
	in( "Start", Kind::NONE, "it turns", [=]( limen::Entity& e, const limen::io::Message& ) { ::target( e.as<limen::Object>(), meta( e ), 1.0f ); } );
	in( "Stop", Kind::NONE, "it stops", [=]( limen::Entity& e, const limen::io::Message& ) { ::target( e.as<limen::Object>(), meta( e ), 0.0f ); } );
	in( "Toggle", Kind::NONE, "it stops if it turns, else turns", [=]( limen::Entity& e, const limen::io::Message& ) { auto& m = meta( e ); ::target( e.as<limen::Object>(), m, m.run.target > 0.0f ? 0.0f : 1.0f ); } );
	in( "Reverse", Kind::NONE, "it turns the other way", [=]( limen::Entity& e, const limen::io::Message& ) { auto& m = meta( e ); m.run.way = -m.run.way; e.wake(); } );
	in( "StartForward", Kind::NONE, "it turns its own way", [=]( limen::Entity& e, const limen::io::Message& ) { auto& m = meta( e ); m.run.way = m.reverse ? -1.0f : 1.0f; ::target( e.as<limen::Object>(), m, 1.0f ); } );
	in( "StartBackward", Kind::NONE, "it turns the other way", [=]( limen::Entity& e, const limen::io::Message& ) { auto& m = meta( e ); m.run.way = m.reverse ? 1.0f : -1.0f; ::target( e.as<limen::Object>(), m, 1.0f ); } );
	in( "SetSpeed", Kind::FLOAT, "a share of its speed: 0 to 1", [=]( limen::Entity& e, const limen::io::Message& msg ) { ::target( e.as<limen::Object>(), meta( e ), msg.parameter.number ); } );
}
void limen::RotatorBehavior::tick( limen::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& m = this->getComponent<State>();
	advance( self, limen::time::simulation::delta );
	if ( m.run.share == 0.0f && m.run.target == 0.0f ) this->sleepAt( limen::scene::SLEEP_MOVER, token ); // still: asleep until an input
}
static limen::StaticInitialization RotatorBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::RotatorBehavior::tick, limen::scene::SLEEP_MOVER ); } );
void limen::RotatorBehavior::render( limen::Object& self ) {}
void limen::RotatorBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::RotatorBehavior::State::properties() {
	using Self = limen::RotatorBehavior::State;
	static const auto table = limen::property::table<Self>( "rotator", {
		LIMEN_PROPERTY( axis, "rotator.axis", "rotation axis, parent space" ),
		LIMEN_PROPERTY( speed, "rotator.speed", "max speed, degrees/s" ).min( 0 ),
		LIMEN_PROPERTY( on, "rotator.on", "turning" ),
		LIMEN_PROPERTY( reverse, "rotator.reverse", "reverse direction" ),
		LIMEN_PROPERTY( spinUp, "rotator.spinUp", "spin up/down time, seconds" ).min( 0 ),
		LIMEN_PROPERTY( blockDamage, "rotator.blockDamage", "damage/s to blockers" ).min( 0 ),
		LIMEN_PROPERTY( sound, "rotator.sound", "turning sound (file, script:, schema:, tags:)" ).file(),
	} );
	return table;
}
// nothing recorded while as its properties set it; else share, target and way
void limen::RotatorBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	const float initial = on ? 1.0f : 0.0f;
	if ( run.share == initial && run.target == initial && run.way == ( reverse ? -1.0f : 1.0f ) ) return;
	writer.u8( 1 );
	writer.f32( run.share );
	writer.f32( run.target );
	writer.f32( run.way );
}
void limen::RotatorBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const float share = reader.f32(), target = reader.f32(), way = reader.f32();
	if ( !reader.ok() ) return;
	run.share = std::clamp( share, 0.0f, 1.0f ); run.target = std::clamp( target, 0.0f, 1.0f ); run.way = way < 0.0f ? -1.0f : 1.0f;
	run.started = false;
	self.wake();
}
