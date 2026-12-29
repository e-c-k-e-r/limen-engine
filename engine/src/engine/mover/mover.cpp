#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/damage/damage.h>
#include <limen/engine/sound/sound.h>
#include <limen/engine/object/behavior.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/time/time.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/init/init.h>

#include <algorithm>
#include <cmath>
#include <tuple>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::MoverBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::MoverBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::MoverBehavior::State;
	using Phase = limen::MoverBehavior::Phase;
	using Mode = limen::MoverBehavior::Mode;
	using Kind = limen::io::Kind;
	constexpr float RAD = 3.14159265358979f / 180.0f;
	enum Changes : uint32_t { PLACE = 1, SHAPE = 2 }; // position, path

	pod::PhysicsBody* bodyOf( limen::Object& self ) {
		if ( !self.hasComponent<pod::PhysicsBody>() ) return nullptr;
		auto& body = self.getComponent<pod::PhysicsBody>();
		return body.world ? &body : nullptr;
	}
	pod::Vector3f unit( const pod::Vector3f& v ) { const float n = limen::vector::norm( v ); return n > 1.0e-6f ? v / n : pod::Vector3f{ 0, 1, 0 }; }
	// parent space to world space, which its body moves in
	pod::Vector3f worldly( const pod::Transform<>& transform, const pod::Vector3f& v ) { return transform.reference ? limen::quaternion::rotate( limen::transform::flatten( *transform.reference ).orientation, v ) : v; }
	// full travel in metres or degrees, and the arrival tolerance
	float span( const State& m ) { return m.mode == Mode::ROTATE ? std::abs( m.angle ) : m.distance; }
	float near( const State& m ) { return m.mode == Mode::ROTATE ? 0.05f : 0.002f; }
	bool moving( Phase s ) { return s == Phase::OPENING || s == Phase::CLOSING; }
	const char* nameOf( Phase s ) {
		switch ( s ) {
			case Phase::OPENING: return "Opening";
			case Phase::OPEN: return "Open";
			case Phase::CLOSING: return "Closing";
			case Phase::HELD: return "Halted";
			default: return "Closed";
		}
	}
	double now( limen::Object& self ) { auto* state = limen::io::stateOf( self ); return state ? state->now() : limen::time::simulation::current; }
	void fire( limen::Object& self, const char* output, size_t activator, const limen::io::Parameter& parameter = {} ) { limen::io::fire( self, output, parameter, activator ); }

	// the pose at 0, once the distance is known; an unset distance is its body's extent along the direction less the lip
	void based( limen::Object& self, State& m ) {
		if ( m.run.based ) return;
		if ( m.mode == Mode::SLIDE && m.distance <= 0.0f ) {
			auto* body = bodyOf( self );
			const bool bodiless = self.hasComponent<limen::ObjectBehavior::State>() && self.getComponent<limen::ObjectBehavior::State>().physics.type == limen::ObjectBehavior::NONE;
			if ( !body && !bodiless ) return; // body not created yet
			if ( body ) {
				const auto d = ::unit( m.direction ), size = body->bounds.max - body->bounds.min;
				m.distance = std::max( 0.0f, std::abs( d.x * size.x ) + std::abs( d.y * size.y ) + std::abs( d.z * size.z ) - m.lip );
			}
		}
		if ( m.mode == Mode::SLIDE ) m.run.base = m.run.from - ::unit( m.direction ) * ( m.distance * m.run.began );
		else m.run.baseFacing = limen::quaternion::multiply( limen::quaternion::inverse( limen::quaternion::axisAngle( ::unit( m.axis ), m.angle * RAD * m.run.began * m.run.sign ) ), m.run.facing );
		m.run.based = true;
	}
	void pose( limen::Object& self, State& m, float at ) {
		auto& transform = self.getComponent<pod::Transform<>>();
		if ( m.mode == Mode::SLIDE ) {
			transform.position = m.run.base + ::unit( m.direction ) * ( m.distance * at );
			if ( auto* body = ::bodyOf( self ) ) limen::physics::setVelocity( *body, {} );
		} else {
			transform.orientation = limen::vector::normalize( limen::quaternion::multiply( limen::quaternion::axisAngle( ::unit( m.axis ), m.angle * RAD * at * m.run.sign ), m.run.baseFacing ) );
			m.run.turned = m.angle * at * m.run.sign;
		}
	}

	// a move's sound plays until the next; an end sound resolving to the move's own is not restarted, as a Dark door's one schema for the whole move
	void sound( limen::Object& self, State& m, const limen::stl::string& ref, const char* state, bool move ) {
		auto& run = m.run;
		if ( ref.empty() ) { if ( !move && m.loopSound ) { limen::sound::stop( self, run.sound ); run.sound.clear(); run.sounding.clear(); } return; }
		limen::sound::Resolved resolved;
		if ( !limen::sound::resolve( limen::MoverBehavior::soundRef( ref, state, run.was ), &self, resolved ) ) return;
		if ( !move && !run.sounding.empty() && resolved.name == run.sounding ) return;
		limen::sound::stop( self, run.sound );
		run.sound.clear(); run.sounding.clear();
		const auto file = limen::sound::play( self, resolved, { .loop = move && m.loopSound, .spatial = true, .unique = true } );
		if ( move ) { run.sound = file; run.sounding = resolved.name; }
	}
	void once( limen::Object& self, const limen::stl::string& ref ) { if ( !ref.empty() ) limen::sound::play( self, ref, { .loop = false, .spatial = true, .unique = true } ); }

	// fires its end's outputs and sound, and sends itself the wait's return
	void arrive( limen::Object& self, State& m ) {
		auto& run = m.run;
		::pose( self, m, run.goal );
		m.position = run.goal;
		run.last = -1.0f; run.stalled = 0.0f; run.blocked = false;
		run.was = ::nameOf( run.state );
		if ( run.goal >= 1.0f ) {
			run.state = Phase::OPEN;
			::sound( self, m, m.sounds.open, "Open", false );
			::fire( self, "OnFullyOpen", run.activator );
			if ( m.wait >= 0.0f ) {
				limen::io::Message back;
				back.input = "Close";
				back.parameter = limen::io::Parameter::of( (int32_t) run.generation );
				back.caller = self.uid();
				back.activator = run.activator;
				run.returnAt = ::now( self ) + m.wait;
				limen::io::input( self, back, m.wait );
			}
		} else if ( run.goal <= 0.0f ) {
			run.state = Phase::SHUT;
			::sound( self, m, m.sounds.closed, "Closed", false );
			::fire( self, "OnFullyClosed", run.activator );
		} else {
			run.state = Phase::HELD;
			::sound( self, m, "", "Halted", false );
			::fire( self, "OnReachedPosition", run.activator );
		}
		::fire( self, "Position", run.activator, limen::io::Parameter::of( m.position ) );
		if ( run.arrived ) run.arrived( self, run.state );
	}

	// a player's touch opens it, or presses its Button
	void touched( limen::Object& self, State& m ) {
		const bool button = self.hasComponent<limen::ButtonBehavior::State>() && self.getComponent<limen::ButtonBehavior::State>().touch;
		if ( !m.touch && !button ) return;
		auto* body = ::bodyOf( self );
		if ( !body || !limen::physics::hasCollisionEvents( *body ) ) return;
		size_t by = 0;
		for ( const auto& event : limen::physics::getCollisionEvents( *body ) ) {
			auto* other = event.a == body ? event.b : event.a;
			if ( other && other->object && ( other->collider.category & pod::Collider::CATEGORY_PLAYER ) ) { by = other->object->uid(); break; }
		}
		if ( !by ) return;
		// a locked one reports once a second
		const bool locked = button ? self.getComponent<limen::ButtonBehavior::State>().locked : m.locked;
		if ( locked ) {
			const double at = ::now( self );
			if ( m.run.lockedAt >= 0.0 && at - m.run.lockedAt < 1.0 ) return;
			m.run.lockedAt = at;
		}
		if ( button ) { limen::ButtonBehavior::press( self, by ); return; }
		if ( m.run.state == Phase::OPENING || m.run.state == Phase::OPEN ) return;
		if ( m.locked ) { ::fire( self, "OnLockedUse", by ); ::once( self, m.sounds.locked ); return; }
		limen::MoverBehavior::toward( self, 1.0f, by );
	}

	void changed( limen::Entity& entity, const limen::property::Property& property ) {
		auto& self = entity.as<limen::Object>();
		auto& m = self.getComponent<State>();
		if ( property.changes & SHAPE ) {
			// rebased from its current pose
			auto& transform = self.getComponent<pod::Transform<>>();
			m.run.from = transform.position; m.run.facing = transform.orientation; m.run.began = m.position; m.run.based = false;
			::based( self, m );
		}
		if ( property.changes & PLACE ) limen::MoverBehavior::place( self, m.position );
		self.wake();
	}
	static limen::init::Registration moverProperties( []{ limen::property::bind<limen::MoverBehavior::State>( ::changed ); } );
}

limen::stl::string limen::MoverBehavior::soundRef( const limen::stl::string& ref, const char* state, const char* was ) {
	if ( ref.find( '{' ) == limen::stl::string::npos ) return ref;
	return limen::string::replace( limen::string::replace( ref, "{state}", state ), "{old}", was );
}
float limen::MoverBehavior::swingAway( const pod::Vector3f& axis, const pod::Vector3f& hinge, const pod::Vector3f& centre, const pod::Vector3f& at ) {
	// a positive turn moves the centre along axis x blade; away is the other way when that is toward `at`
	const auto normal = limen::vector::cross( axis, centre - hinge );
	return limen::vector::dot( normal, at - centre ) > 0.0f ? -1.0f : 1.0f;
}
float limen::MoverBehavior::measured( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	if ( !m.run.based || span( m ) <= 0.0f ) return m.position;
	const auto& transform = this->getComponent<pod::Transform<>>();
	if ( m.mode == Mode::SLIDE ) return limen::vector::dot( transform.position - m.run.base, ::unit( m.direction ) ) / m.distance;
	auto dq = limen::quaternion::multiply( transform.orientation, limen::quaternion::inverse( m.run.baseFacing ) );
	if ( dq.w < 0.0f ) dq = dq * -1.0f;
	float turned = 2.0f * std::atan2( limen::vector::dot( pod::Vector3f{ dq.x, dq.y, dq.z }, ::unit( m.axis ) ), dq.w ) / RAD;
	turned += 360.0f * std::round( ( m.run.turned - turned ) / 360.0f ); // past a half turn: the winding nearest the last
	m.run.turned = turned;
	return turned / ( m.angle * m.run.sign );
}
void limen::MoverBehavior::toward( limen::Object& self, float goal, size_t activator ) {
	auto& m = this->getComponent<State>();
	auto& run = m.run;
	goal = std::clamp( goal, 0.0f, 1.0f );
	++run.generation; run.returnAt = -1.0; // drops a pending wait's return
	if ( activator ) run.activator = activator;
	::based( self, m );
	const float at = run.based ? measured( self ) : m.position; // unbased: moves once its body gives the distance
	const Phase was = run.state;
	run.goal = goal;
	run.stalled = 0.0f; run.last = -1.0f; run.blocked = false;
	if ( run.based && ( std::abs( goal - at ) * ::span( m ) <= ::near( m ) || ::span( m ) <= 0.0f ) ) {
		if ( ::moving( was ) || std::abs( goal - m.position ) > 1.0e-6f ) ::arrive( self, m ); // already there
		return;
	}
	if ( goal == at ) return;
	const bool opening = goal > at;
	// from shut, a swing away turns away from who last used or touched it (Source's m_hActivator: its inputs name none, DoorGoUp's sign 1 then)
	if ( opening && was == Phase::SHUT && m.mode == Mode::ROTATE && m.swing == Swing::AWAY && run.activator ) {
		auto* body = ::bodyOf( self );
		auto* by = limen::Entity::find( run.activator );
		if ( body && by && by->hasComponent<pod::Transform<>>() ) {
			const auto& transform = this->getComponent<pod::Transform<>>();
			const auto hinge = limen::transform::flatten( transform );
			const auto parent = transform.reference ? limen::transform::flatten( *transform.reference ).orientation : pod::Quaternion<>{ 0, 0, 0, 1 };
			const auto axis = limen::quaternion::rotate( parent, ::unit( m.axis ) );
			const float sign = swingAway( axis, hinge.position, ( body->bounds.min + body->bounds.max ) * 0.5f, limen::transform::flatten( by->getComponent<pod::Transform<>>() ).position ) * ( m.angle < 0.0f ? -1.0f : 1.0f );
			if ( sign != run.sign ) {
				// the pose at 0 is the same either way
				run.sign = sign;
				run.turned = 0.0f;
			}
		}
	}
	const Phase next = opening ? Phase::OPENING : Phase::CLOSING;
	if ( next != was ) {
		run.was = ::nameOf( was );
		run.state = next;
		::sound( self, m, opening ? m.sounds.opening : m.sounds.closing, opening ? "Opening" : "Closing", true );
		if ( opening && goal >= 1.0f ) ::fire( self, "OnOpen", run.activator );
		if ( !opening && goal <= 0.0f ) ::fire( self, "OnClose", run.activator );
	}
	self.wake();
}
void limen::MoverBehavior::place( limen::Object& self, float position ) {
	auto& m = this->getComponent<State>();
	position = std::clamp( position, 0.0f, 1.0f );
	++m.run.generation; m.run.returnAt = -1.0;
	::based( self, m );
	if ( !m.run.based ) { m.position = m.run.began = position; return; }
	m.run.goal = position;
	m.run.state = position >= 1.0f ? Phase::OPEN : position <= 0.0f ? Phase::SHUT : Phase::HELD;
	m.run.was = ::nameOf( m.run.state );
	::pose( self, m, position );
	m.position = position;
	self.wake();
}
void limen::MoverBehavior::advance( limen::Object& self, float dt ) {
	auto& m = this->getComponent<State>();
	auto& run = m.run;
	auto* body = ::bodyOf( self );
	if ( !::moving( run.state ) ) return;
	::based( self, m );
	if ( !run.based ) return; // body not created yet
	const float at = measured( self ), span = ::span( m );
	m.position = std::clamp( at, 0.0f, 1.0f );
	const float remaining = ( run.goal - at ) * span; // metres or degrees
	if ( std::abs( remaining ) <= ::near( m ) || span <= 0.0f ) { ::arrive( self, m ); return; }
	if ( dt <= 0.0f ) return;
	const float most = m.mode == Mode::ROTATE ? m.turnSpeed : m.speed;
	// eased near the end so it does not overshoot
	const float asked = std::min( { most, std::abs( remaining ) * 15.0f, std::abs( remaining ) / dt } );
	// blocked: under a tenth of the asked speed for half a second
	if ( run.last >= 0.0f && asked > 1.0e-3f ) {
		const float moved = std::abs( at - run.last ) * span;
		if ( moved < 0.1f * asked * dt ) {
			run.stalled += dt;
			if ( m.blockDamage > 0.0f ) limen::damage::contacts( self, m.blockDamage * dt );
		} else {
			run.stalled = 0.0f;
			if ( run.blocked ) { run.blocked = false; ::fire( self, run.state == Phase::OPENING ? "OnUnblockedOpening" : "OnUnblockedClosing", run.activator ); }
		}
	}
	run.last = at;
	if ( run.stalled > 0.5f && !run.blocked ) {
		run.blocked = true;
		run.stalled = 0.0f;
		::fire( self, run.state == Phase::OPENING ? "OnBlockedOpening" : "OnBlockedClosing", run.activator );
		// reverses unless forced closed or it never returns
		if ( !m.forceClosed && m.wait >= 0.0f ) { toward( self, run.state == Phase::OPENING ? 0.0f : 1.0f, run.activator ); return; }
	}
	const float way = remaining > 0.0f ? 1.0f : -1.0f;
	const float step = asked * dt * way;
	auto& transform = this->getComponent<pod::Transform<>>();
	if ( m.mode == Mode::SLIDE ) {
		const auto d = ::unit( m.direction );
		if ( body ) limen::physics::setVelocity( *body, ::worldly( transform, d ) * ( asked * way ) );
		else transform.position += d * step;
	} else {
		const float angle = step * RAD * ( m.angle < 0.0f ? -1.0f : 1.0f ) * run.sign;
		if ( body ) limen::physics::applyRotation( *body, limen::quaternion::axisAngle( ::worldly( transform, ::unit( m.axis ) ), angle ) ); // world space
		else limen::transform::rotate( transform, limen::quaternion::axisAngle( ::unit( m.axis ), angle ) );
	}
	::fire( self, "Position", run.activator, limen::io::Parameter::of( m.position ) );
}

void limen::MoverBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );

	auto& transform = this->getComponent<pod::Transform<>>();
	m.position = std::clamp( m.position, 0.0f, 1.0f );
	m.run.from = transform.position; m.run.facing = transform.orientation;
	m.run.began = m.run.goal = m.position;
	m.run.state = m.position >= 1.0f ? Phase::OPEN : m.position <= 0.0f ? Phase::SHUT : Phase::HELD;
	m.run.was = ::nameOf( m.run.state );
	m.run.turned = m.angle * m.position;
	::based( self, m );

	const auto in = [&]( const char* name, Kind kind, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, kind, description, handler } ); };
	const auto meta = []( limen::Entity& e ) -> State& { return e.getComponent<State>(); };
	// a use names its user; the other inputs name no one (who it last swung away from stays: Source's InputOpen leaves m_hActivator)
	const auto by = []( const limen::io::Message& msg ) { return msg.activator ? msg.activator : msg.caller; };
	in( "Open", Kind::NONE, "opens it (not while locked)", [=]( limen::Entity& e, const limen::io::Message& msg ) { if ( !meta( e ).locked ) toward( e.as<limen::Object>(), 1.0f ); } );
	in( "Close", Kind::NONE, "shuts it", [=]( limen::Entity& e, const limen::io::Message& msg ) {
		auto& m = meta( e );
		// its own wait's return; stale after another move
		if ( msg.caller == e.uid() && msg.parameter.kind == Kind::INT ) { if ( (uint32_t) msg.parameter.integer == m.run.generation && m.run.state == Phase::OPEN ) toward( e.as<limen::Object>(), 0.0f, m.run.activator ); return; }
		toward( e.as<limen::Object>(), 0.0f );
	} );
	const auto toggle = [=]( limen::Entity& e, const limen::io::Message& ) {
		auto& m = meta( e );
		if ( m.locked ) return;
		toward( e.as<limen::Object>(), m.run.state == Phase::SHUT || m.run.state == Phase::CLOSING ? 1.0f : 0.0f );
	};
	in( "Toggle", Kind::NONE, "opens it if it is shut or shutting, else shuts it", toggle );
	in( "Use", Kind::NONE, "a use: as Toggle where a use opens it (locked: OnLockedUse); what it is linked to is told the way it goes", [=]( limen::Entity& e, const limen::io::Message& msg ) {
		auto& self = e.as<limen::Object>();
		auto& m = meta( e );
		const size_t user = by( msg );
		if ( m.locked ) { ::fire( self, "OnLockedUse", user ); ::once( self, m.sounds.locked ); return; }
		if ( !m.use ) { ::once( self, m.sounds.locked ); return; }
		const bool opening = m.run.state == Phase::SHUT || m.run.state == Phase::CLOSING;
		::fire( self, "OnUse", user );
		toward( self, opening ? 1.0f : 0.0f, user );
		limen::io::signal( self, opening, user );
	} );
	in( "Lock", Kind::NONE, "Open, Toggle and a use do nothing", [=]( limen::Entity& e, const limen::io::Message& ) { auto& m = meta( e ); m.locked = true; } );
	in( "Unlock", Kind::NONE, "undoes Lock", [=]( limen::Entity& e, const limen::io::Message& ) { auto& m = meta( e ); if ( m.locked ) ::once( e.as<limen::Object>(), m.sounds.unlocked ); m.locked = false; } );
	in( "SetPosition", Kind::FLOAT, "goes to a place and stays: 0 shut, 1 open", [=]( limen::Entity& e, const limen::io::Message& msg ) { toward( e.as<limen::Object>(), msg.parameter.number ); } );
	in( "SetPositionImmediately", Kind::FLOAT, "is at a place at once: 0 shut, 1 open", [=]( limen::Entity& e, const limen::io::Message& msg ) { place( e.as<limen::Object>(), msg.parameter.number ); } );
	in( "SetSpeed", Kind::FLOAT, "how fast it slides (times its units) or turns (degrees a second)", [=]( limen::Entity& e, const limen::io::Message& msg ) {
		auto& m = meta( e );
		if ( m.mode == Mode::ROTATE ) m.turnSpeed = std::max( 0.0f, msg.parameter.number );
		else m.speed = std::max( 0.0f, msg.parameter.number * m.units );
	} );
	// dark's link signals
	if ( limen::description::sets( self, "io.signals" ) ) {
		in( "TurnOn", Kind::NONE, "opens it (locked too: a switch's)", [=]( limen::Entity& e, const limen::io::Message& ) { toward( e.as<limen::Object>(), 1.0f ); } );
		in( "TurnOff", Kind::NONE, "shuts it", [=]( limen::Entity& e, const limen::io::Message& ) { toward( e.as<limen::Object>(), 0.0f ); } );
	}
	for ( const auto& [ name, kind, description ] : std::initializer_list<std::tuple<const char*, Kind, const char*>>{
		{ "OnOpen", Kind::NONE, "it starts to open" }, { "OnFullyOpen", Kind::NONE, "it is open" },
		{ "OnClose", Kind::NONE, "it starts to shut" }, { "OnFullyClosed", Kind::NONE, "it is shut" },
		{ "OnLockedUse", Kind::NONE, "it is used while locked" }, { "OnUse", Kind::NONE, "it is used and moves" },
		{ "OnBlockedOpening", Kind::NONE, "something is in its way as it opens" }, { "OnBlockedClosing", Kind::NONE, "something is in its way as it shuts" },
		{ "OnUnblockedOpening", Kind::NONE, "it opens again" }, { "OnUnblockedClosing", Kind::NONE, "it shuts again" },
		{ "OnReachedPosition", Kind::NONE, "it is where SetPosition sent it" }, { "Position", Kind::FLOAT, "where it is as it moves: 0 shut, 1 open" },
	} ) limen::io::declare( self, limen::io::Output{ name, kind, description } );
}
void limen::MoverBehavior::tick( limen::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& m = this->getComponent<State>();
	::touched( self, m );
	advance( self, limen::time::simulation::delta );
	if ( !::moving( m.run.state ) ) this->sleepAt( limen::scene::SLEEP_MOVER, token ); // until an input or a touch
}
static limen::init::Registration MoverBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::MoverBehavior::tick, limen::scene::SLEEP_MOVER ); } );
void limen::MoverBehavior::render( limen::Object& self ) {}
void limen::MoverBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::MoverBehavior::State::properties() {
	using Self = limen::MoverBehavior::State;
	static const auto table = limen::property::table<Self>( "mover", {
		LIMEN_PROPERTY( mode, "mover.mode", "slide or turn" ).named( { { "slide", 0 }, { "rotate", 1 } } ).effects( SHAPE ),
		LIMEN_PROPERTY( direction, "mover.direction", "slide direction, parent space" ).effects( SHAPE ),
		LIMEN_PROPERTY( distance, "mover.distance", "slide distance, metres; 0 = size minus lip" ).min( 0 ).effects( SHAPE ).derive(),
		LIMEN_PROPERTY( lip, "mover.lip", "lip left showing, metres" ).effects( SHAPE ),
		LIMEN_PROPERTY( axis, "mover.axis", "turn axis, parent space (hinge at origin)" ).effects( SHAPE ),
		LIMEN_PROPERTY( angle, "mover.angle", "turn angle, degrees; negative = reverse" ).effects( SHAPE ),
		LIMEN_PROPERTY( speed, "mover.speed", "slide speed, m/s" ).min( 0 ),
		LIMEN_PROPERTY( turnSpeed, "mover.turnSpeed", "turn speed, degrees/s" ).min( 0 ),
		LIMEN_PROPERTY( position, "mover.position", "position: 0 shut, 1 open (start)" ).range( 0, 1 ).effects( PLACE ),
		LIMEN_PROPERTY( wait, "mover.wait", "seconds before closing; < 0 = stays open" ),
		LIMEN_PROPERTY( use, "mover.use", "use toggles it" ),
		LIMEN_PROPERTY( touch, "mover.touch", "player touch opens it" ),
		LIMEN_PROPERTY( npcs, "mover.npcs", "nav agents open it" ),
		LIMEN_PROPERTY( swing, "mover.swing", "swing: by angle, or away from the opener" ).named( { { "fixed", 0 }, { "away", 1 } } ),
		LIMEN_PROPERTY( locked, "mover.locked", "locked (Open, Toggle, use ignored)" ),
		LIMEN_PROPERTY( blockDamage, "mover.blockDamage", "damage/s to blockers" ).min( 0 ),
		LIMEN_PROPERTY( forceClosed, "mover.forceClosed", "blockers do not reverse it" ),
		LIMEN_PROPERTY( units, "mover.units", "metres per SetSpeed unit" ).min( 0 ),
		LIMEN_PROPERTY( sounds.opening, "mover.sounds.opening", "opening sound (file, script:, schema:, tags:)" ).file(),
		LIMEN_PROPERTY( sounds.open, "mover.sounds.open", "opened sound" ).file(),
		LIMEN_PROPERTY( sounds.closing, "mover.sounds.closing", "closing sound" ).file(),
		LIMEN_PROPERTY( sounds.closed, "mover.sounds.closed", "closed sound" ).file(),
		LIMEN_PROPERTY( sounds.locked, "mover.sounds.locked", "locked sound" ).file(),
		LIMEN_PROPERTY( sounds.unlocked, "mover.sounds.unlocked", "unlocked sound" ).file(),
		LIMEN_PROPERTY( loopSound, "mover.loopSound", "loop move sound until stopped" ),
	} );
	return table;
}
// runtime state beyond properties: nothing at rest where it began, else state, goal, swing sign and wait left
void limen::MoverBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	if ( !::moving( run.state ) && std::abs( position - run.began ) < 1.0e-4f && run.returnAt < 0.0 ) return;
	writer.u8( 2 );
	writer.u8( (uint8_t) run.state );
	writer.f32( run.goal );
	writer.f32( run.sign );
	writer.f32( run.returnAt < 0.0 ? -1.0f : (float) std::max( 0.0, run.returnAt - ::now( self ) ) );
}
void limen::MoverBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	const uint8_t version = reader.u8(); // 1 also held position, locked and speed
	if ( version != 1 && version != 2 ) return;
	const Phase state = (Phase) reader.u8();
	const float at = version == 1 ? reader.f32() : position;
	const float goal = reader.f32(), sign = reader.f32();
	const bool lock = version == 1 ? reader.u8() != 0 : locked;
	const float moves = version == 1 ? reader.f32() : speed, turns = version == 1 ? reader.f32() : turnSpeed;
	const float back = reader.f32();
	if ( !reader.ok() ) return;
	locked = lock;
	speed = moves; turnSpeed = turns;
	run.sign = sign;
	run.turned = angle * at * sign;
	position = at;
	run.goal = goal;
	run.state = state;
	run.was = ::nameOf( state );
	++run.generation;
	if ( state == Phase::OPEN && back >= 0.0f && wait >= 0.0f ) {
		limen::io::Message message;
		message.input = "Close";
		message.parameter = limen::io::Parameter::of( (int32_t) run.generation );
		message.caller = self.uid();
		message.activator = run.activator;
		run.returnAt = ::now( self ) + back;
		limen::io::input( self, message, back );
	}
	self.wake();
}
