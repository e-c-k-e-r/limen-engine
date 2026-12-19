#include "behavior.h"
#include <uf/engine/description/description.h>

#include <uf/engine/io/io.h>
#include <uf/engine/damage/damage.h>
#include <uf/engine/sound/sound.h>
#include <uf/engine/object/behavior.h>
#include <uf/engine/record/record.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/property/entity.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/time/time.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/singletons/pre_main.h>

#include <algorithm>
#include <cmath>
#include <tuple>

UF_BEHAVIOR_REGISTER_CPP(ext::MoverBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::MoverBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using Metadata = ext::MoverBehavior::Metadata;
	using State = ext::MoverBehavior::State;
	using Mode = ext::MoverBehavior::Mode;
	using Kind = uf::io::Kind;
	constexpr float RAD = 3.14159265358979f / 180.0f;
	enum Changes : uint32_t { PLACE = 1, SHAPE = 2 }; // where it is, the way it goes

	pod::PhysicsBody* bodyOf( uf::Object& self ) {
		if ( !self.hasComponent<pod::PhysicsBody>() ) return nullptr;
		auto& body = self.getComponent<pod::PhysicsBody>();
		return body.world ? &body : nullptr;
	}
	pod::Vector3f unit( const pod::Vector3f& v ) { const float n = uf::vector::norm( v ); return n > 1.0e-6f ? v / n : pod::Vector3f{ 0, 1, 0 }; }
	// a way in its parent's space as the world's (what its body is moved in)
	pod::Vector3f worldly( const pod::Transform<>& transform, const pod::Vector3f& v ) { return transform.reference ? uf::quaternion::rotate( uf::transform::flatten( *transform.reference ).orientation, v ) : v; }
	// how far it goes (metres, degrees), and as near as is there
	float span( const Metadata& m ) { return m.mode == Mode::ROTATE ? std::abs( m.angle ) : m.distance; }
	float near( const Metadata& m ) { return m.mode == Mode::ROTATE ? 0.05f : 0.002f; }
	bool moving( State s ) { return s == State::OPENING || s == State::CLOSING; }
	const char* nameOf( State s ) {
		switch ( s ) {
			case State::OPENING: return "Opening";
			case State::OPEN: return "Open";
			case State::CLOSING: return "Closing";
			case State::HELD: return "Halted";
			default: return "Closed";
		}
	}
	double now( uf::Object& self ) { auto* state = uf::io::stateOf( self ); return state ? state->now() : uf::time::simulation::current; }
	void fire( uf::Object& self, const char* output, size_t activator, const uf::io::Parameter& parameter = {} ) { uf::io::fire( self, output, parameter, activator ); }

	// its pose at 0, once it knows how far it goes (a distance not said is its body's size along its way less its lip)
	void based( uf::Object& self, Metadata& m ) {
		if ( m.run.based ) return;
		if ( m.mode == Mode::SLIDE && m.distance <= 0.0f ) {
			auto* body = bodyOf( self );
			const bool bodiless = self.hasComponent<uf::ObjectBehavior::Metadata>() && self.getComponent<uf::ObjectBehavior::Metadata>().physics.type == uf::ObjectBehavior::NONE;
			if ( !body && !bodiless ) return; // (its body is to come)
			if ( body ) {
				const auto d = ::unit( m.direction ), size = body->bounds.max - body->bounds.min;
				m.distance = std::max( 0.0f, std::abs( d.x * size.x ) + std::abs( d.y * size.y ) + std::abs( d.z * size.z ) - m.lip );
			}
		}
		if ( m.mode == Mode::SLIDE ) m.run.base = m.run.from - ::unit( m.direction ) * ( m.distance * m.run.began );
		else m.run.baseFacing = uf::quaternion::multiply( uf::quaternion::inverse( uf::quaternion::axisAngle( ::unit( m.axis ), m.angle * RAD * m.run.began * m.run.sign ) ), m.run.facing );
		m.run.based = true;
	}
	// its pose at a place
	void pose( uf::Object& self, Metadata& m, float at ) {
		auto& transform = self.getComponent<pod::Transform<>>();
		if ( m.mode == Mode::SLIDE ) {
			transform.position = m.run.base + ::unit( m.direction ) * ( m.distance * at );
			if ( auto* body = ::bodyOf( self ) ) uf::physics::setVelocity( *body, {} );
		} else {
			transform.orientation = uf::vector::normalize( uf::quaternion::multiply( uf::quaternion::axisAngle( ::unit( m.axis ), m.angle * RAD * at * m.run.sign ), m.run.baseFacing ) );
			m.run.turned = m.angle * at * m.run.sign;
		}
	}

	// a sound of it: one of a move goes on until another, one of an end that is the move's is that (a Dark door's one schema for its whole move)
	void sound( uf::Object& self, Metadata& m, const uf::stl::string& ref, const char* state, bool move ) {
		auto& run = m.run;
		if ( ref.empty() ) { if ( !move && m.loopSound ) { uf::sound::stop( self, run.sound ); run.sound.clear(); run.sounding.clear(); } return; }
		uf::sound::Resolved resolved;
		if ( !uf::sound::resolve( ext::MoverBehavior::said( ref, state, run.was ), &self, resolved ) ) return;
		if ( !move && !run.sounding.empty() && resolved.name == run.sounding ) return;
		uf::sound::stop( self, run.sound );
		run.sound.clear(); run.sounding.clear();
		const auto file = uf::sound::play( self, resolved, { .loop = move && m.loopSound, .spatial = true, .unique = true } );
		if ( move ) { run.sound = file; run.sounding = resolved.name; }
	}
	void once( uf::Object& self, const uf::stl::string& ref ) { if ( !ref.empty() ) uf::sound::play( self, ref, { .loop = false, .spatial = true, .unique = true } ); }

	// it is there: its end's outputs and sound, its wait's return sent to itself
	void arrive( uf::Object& self, Metadata& m ) {
		auto& run = m.run;
		::pose( self, m, run.goal );
		m.position = run.goal;
		run.last = -1.0f; run.stalled = 0.0f; run.blocked = false;
		run.was = ::nameOf( run.state );
		if ( run.goal >= 1.0f ) {
			run.state = State::OPEN;
			::sound( self, m, m.sounds.open, "Open", false );
			::fire( self, "OnFullyOpen", run.activator );
			if ( m.wait >= 0.0f ) {
				uf::io::Message back;
				back.input = "Close";
				back.parameter = uf::io::Parameter::of( (int32_t) run.generation );
				back.caller = self.getUid();
				back.activator = run.activator;
				run.returnAt = ::now( self ) + m.wait;
				uf::io::input( self, back, m.wait );
			}
		} else if ( run.goal <= 0.0f ) {
			run.state = State::SHUT;
			::sound( self, m, m.sounds.closed, "Closed", false );
			::fire( self, "OnFullyClosed", run.activator );
		} else {
			run.state = State::HELD;
			::sound( self, m, "", "Halted", false );
			::fire( self, "OnReachedPosition", run.activator );
		}
		::fire( self, "Position", run.activator, uf::io::Parameter::of( m.position ) );
		if ( run.arrived ) run.arrived( self, run.state );
	}

	// a player against it, when its touch opens it (or presses its Button)
	void touched( uf::Object& self, Metadata& m ) {
		const bool button = self.hasComponent<ext::ButtonBehavior::Metadata>() && self.getComponent<ext::ButtonBehavior::Metadata>().touch;
		if ( !m.touch && !button ) return;
		auto* body = ::bodyOf( self );
		if ( !body || !uf::physics::hasCollisionEvents( *body ) ) return;
		size_t by = 0;
		for ( const auto& event : uf::physics::getCollisionEvents( *body ) ) {
			auto* other = event.a == body ? event.b : event.a;
			if ( other && other->object && ( other->collider.category & pod::Collider::CATEGORY_PLAYER ) ) { by = other->object->getUid(); break; }
		}
		if ( !by ) return;
		// (a locked one says so once a second)
		const bool locked = button ? self.getComponent<ext::ButtonBehavior::Metadata>().locked : m.locked;
		if ( locked ) {
			const double at = ::now( self );
			if ( m.run.lockedAt >= 0.0 && at - m.run.lockedAt < 1.0 ) return;
			m.run.lockedAt = at;
		}
		if ( button ) { ext::ButtonBehavior::press( self, by ); return; }
		if ( m.run.state == State::OPENING || m.run.state == State::OPEN ) return;
		if ( m.locked ) { ::fire( self, "OnLockedUse", by ); ::once( self, m.sounds.locked ); return; }
		ext::MoverBehavior::toward( self, 1.0f, by );
	}

	void changed( uf::Entity& entity, const uf::property::Property& property ) {
		auto& self = entity.as<uf::Object>();
		auto& m = self.getComponent<Metadata>();
		if ( property.changes & SHAPE ) {
			// (made again from where it is now)
			auto& transform = self.getComponent<pod::Transform<>>();
			m.run.from = transform.position; m.run.facing = transform.orientation; m.run.began = m.position; m.run.based = false;
			::based( self, m );
		}
		if ( property.changes & PLACE ) ext::MoverBehavior::place( self, m.position );
		self.wake();
	}
	static uf::StaticInitialization moverProperties( []{ uf::property::bind<ext::MoverBehavior::Metadata>( ::changed ); } );
}

uf::stl::string ext::MoverBehavior::said( const uf::stl::string& ref, const char* state, const char* was ) {
	if ( ref.find( '{' ) == uf::stl::string::npos ) return ref;
	return uf::string::replace( uf::string::replace( ref, "{state}", state ), "{old}", was );
}
float ext::MoverBehavior::swingAway( const pod::Vector3f& axis, const pod::Vector3f& hinge, const pod::Vector3f& centre, const pod::Vector3f& at ) {
	// (a turn the right way about its axis moves its centre along axis x blade: away is the other way when that is toward it)
	const auto normal = uf::vector::cross( axis, centre - hinge );
	return uf::vector::dot( normal, at - centre ) > 0.0f ? -1.0f : 1.0f;
}
float ext::MoverBehavior::measured( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	if ( !m.run.based || span( m ) <= 0.0f ) return m.position;
	const auto& transform = this->getComponent<pod::Transform<>>();
	if ( m.mode == Mode::SLIDE ) return uf::vector::dot( transform.position - m.run.base, ::unit( m.direction ) ) / m.distance;
	auto dq = uf::quaternion::multiply( transform.orientation, uf::quaternion::inverse( m.run.baseFacing ) );
	if ( dq.w < 0.0f ) dq = dq * -1.0f;
	float turned = 2.0f * std::atan2( uf::vector::dot( pod::Vector3f{ dq.x, dq.y, dq.z }, ::unit( m.axis ) ), dq.w ) / RAD;
	turned += 360.0f * std::round( ( m.run.turned - turned ) / 360.0f ); // (past a half turn: the one nearest what it was)
	m.run.turned = turned;
	return turned / ( m.angle * m.run.sign );
}
void ext::MoverBehavior::toward( uf::Object& self, float goal, size_t activator ) {
	auto& m = this->getComponent<Metadata>();
	auto& run = m.run;
	goal = std::clamp( goal, 0.0f, 1.0f );
	++run.generation; run.returnAt = -1.0; // (a wait's return that is on its way is not this move's)
	if ( activator ) run.activator = activator;
	::based( self, m );
	const float at = run.based ? measured( self ) : m.position; // (not yet: its body is to come, it goes once it knows how far)
	const State was = run.state;
	run.goal = goal;
	run.stalled = 0.0f; run.last = -1.0f; run.blocked = false;
	if ( run.based && ( std::abs( goal - at ) * ::span( m ) <= ::near( m ) || ::span( m ) <= 0.0f ) ) {
		if ( ::moving( was ) || std::abs( goal - m.position ) > 1.0e-6f ) ::arrive( self, m ); // (there already)
		return;
	}
	if ( goal == at ) return;
	const bool opening = goal > at;
	// the way it turns, from shut: away from what opens it
	if ( opening && was == State::SHUT && m.mode == Mode::ROTATE && m.swing == Swing::AWAY && activator ) {
		auto* body = ::bodyOf( self );
		auto* by = uf::Entity::find( activator );
		if ( body && by && by->hasComponent<pod::Transform<>>() ) {
			const auto& transform = this->getComponent<pod::Transform<>>();
			const auto hinge = uf::transform::flatten( transform );
			const auto parent = transform.reference ? uf::transform::flatten( *transform.reference ).orientation : pod::Quaternion<>{ 0, 0, 0, 1 };
			const auto axis = uf::quaternion::rotate( parent, ::unit( m.axis ) );
			const float sign = swingAway( axis, hinge.position, ( body->bounds.min + body->bounds.max ) * 0.5f, uf::transform::flatten( by->getComponent<pod::Transform<>>() ).position ) * ( m.angle < 0.0f ? -1.0f : 1.0f );
			if ( sign != run.sign ) {
				// (its pose at 0 is the same whichever way it turns)
				run.sign = sign;
				run.turned = 0.0f;
			}
		}
	}
	const State next = opening ? State::OPENING : State::CLOSING;
	if ( next != was ) {
		run.was = ::nameOf( was );
		run.state = next;
		::sound( self, m, opening ? m.sounds.opening : m.sounds.closing, opening ? "Opening" : "Closing", true );
		if ( opening && goal >= 1.0f ) ::fire( self, "OnOpen", run.activator );
		if ( !opening && goal <= 0.0f ) ::fire( self, "OnClose", run.activator );
	}
	self.wake();
}
void ext::MoverBehavior::place( uf::Object& self, float position ) {
	auto& m = this->getComponent<Metadata>();
	position = std::clamp( position, 0.0f, 1.0f );
	++m.run.generation; m.run.returnAt = -1.0;
	::based( self, m );
	if ( !m.run.based ) { m.position = m.run.began = position; return; }
	m.run.goal = position;
	m.run.state = position >= 1.0f ? State::OPEN : position <= 0.0f ? State::SHUT : State::HELD;
	m.run.was = ::nameOf( m.run.state );
	::pose( self, m, position );
	m.position = position;
	self.wake();
}
void ext::MoverBehavior::advance( uf::Object& self, float dt ) {
	auto& m = this->getComponent<Metadata>();
	auto& run = m.run;
	auto* body = ::bodyOf( self );
	if ( !::moving( run.state ) ) return;
	::based( self, m );
	if ( !run.based ) return; // (its body is to come)
	const float at = measured( self ), span = ::span( m );
	m.position = std::clamp( at, 0.0f, 1.0f );
	const float remaining = ( run.goal - at ) * span; // (metres, degrees)
	if ( std::abs( remaining ) <= ::near( m ) || span <= 0.0f ) { ::arrive( self, m ); return; }
	if ( dt <= 0.0f ) return;
	const float most = m.mode == Mode::ROTATE ? m.turnSpeed : m.speed;
	// eased over the last of the way, so it does not go past
	const float asked = std::min( { most, std::abs( remaining ) * 15.0f, std::abs( remaining ) / dt } );
	// (it asked for `asked` a second and moved less than a tenth of that for half a second: something is in its way)
	if ( run.last >= 0.0f && asked > 1.0e-3f ) {
		const float moved = std::abs( at - run.last ) * span;
		if ( moved < 0.1f * asked * dt ) {
			run.stalled += dt;
			if ( m.blockDamage > 0.0f ) uf::damage::contacts( self, m.blockDamage * dt ); // (what is in its way)
		} else {
			run.stalled = 0.0f;
			if ( run.blocked ) { run.blocked = false; ::fire( self, run.state == State::OPENING ? "OnUnblockedOpening" : "OnUnblockedClosing", run.activator ); }
		}
	}
	run.last = at;
	if ( run.stalled > 0.5f && !run.blocked ) {
		run.blocked = true;
		run.stalled = 0.0f;
		::fire( self, run.state == State::OPENING ? "OnBlockedOpening" : "OnBlockedClosing", run.activator );
		// back the other way, unless it is to push on (forced shut, or it would never come back)
		if ( !m.forceClosed && m.wait >= 0.0f ) { toward( self, run.state == State::OPENING ? 0.0f : 1.0f, run.activator ); return; }
	}
	const float way = remaining > 0.0f ? 1.0f : -1.0f;
	const float step = asked * dt * way;
	auto& transform = this->getComponent<pod::Transform<>>();
	if ( m.mode == Mode::SLIDE ) {
		const auto d = ::unit( m.direction );
		if ( body ) uf::physics::setVelocity( *body, ::worldly( transform, d ) * ( asked * way ) );
		else transform.position += d * step;
	} else {
		const float angle = step * RAD * ( m.angle < 0.0f ? -1.0f : 1.0f ) * run.sign;
		if ( body ) uf::physics::applyRotation( *body, uf::quaternion::axisAngle( ::worldly( transform, ::unit( m.axis ) ), angle ) ); // (its body turns in the world)
		else uf::transform::rotate( transform, uf::quaternion::axisAngle( ::unit( m.axis ), angle ) );
	}
	::fire( self, "Position", run.activator, uf::io::Parameter::of( m.position ) );
}

void ext::MoverBehavior::initialize( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	uf::description::load( self, m );
	UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( m );

	auto& transform = this->getComponent<pod::Transform<>>();
	m.position = std::clamp( m.position, 0.0f, 1.0f );
	m.run.from = transform.position; m.run.facing = transform.orientation;
	m.run.began = m.run.goal = m.position;
	m.run.state = m.position >= 1.0f ? State::OPEN : m.position <= 0.0f ? State::SHUT : State::HELD;
	m.run.was = ::nameOf( m.run.state );
	m.run.turned = m.angle * m.position;
	::based( self, m );

	// what it takes and gives (uf::io)
	const auto in = [&]( const char* name, Kind kind, const char* description, uf::io::Handler handler ) { uf::io::declare( self, uf::io::Input{ name, kind, description, handler } ); };
	const auto meta = []( uf::Entity& e ) -> Metadata& { return e.getComponent<Metadata>(); };
	const auto by = []( const uf::io::Message& msg ) { return msg.activator ? msg.activator : msg.caller; };
	in( "Open", Kind::NONE, "opens it (not while locked)", [=]( uf::Entity& e, const uf::io::Message& msg ) { if ( !meta( e ).locked ) toward( e.as<uf::Object>(), 1.0f, by( msg ) ); } );
	in( "Close", Kind::NONE, "shuts it", [=]( uf::Entity& e, const uf::io::Message& msg ) {
		auto& m = meta( e );
		// (its wait's return: one of a move since is dropped)
		if ( msg.caller == e.getUid() && msg.parameter.kind == Kind::INT ) { if ( (uint32_t) msg.parameter.integer == m.run.generation && m.run.state == State::OPEN ) toward( e.as<uf::Object>(), 0.0f, m.run.activator ); return; }
		toward( e.as<uf::Object>(), 0.0f, by( msg ) );
	} );
	const auto toggle = [=]( uf::Entity& e, const uf::io::Message& msg ) {
		auto& m = meta( e );
		if ( m.locked ) return;
		toward( e.as<uf::Object>(), m.run.state == State::SHUT || m.run.state == State::CLOSING ? 1.0f : 0.0f, by( msg ) );
	};
	in( "Toggle", Kind::NONE, "opens it if it is shut or shutting, else shuts it", toggle );
	in( "Use", Kind::NONE, "a use: as Toggle where a use opens it (locked: OnLockedUse); what it is linked to is told the way it goes", [=]( uf::Entity& e, const uf::io::Message& msg ) {
		auto& self = e.as<uf::Object>();
		auto& m = meta( e );
		const size_t user = by( msg );
		if ( m.locked ) { ::fire( self, "OnLockedUse", user ); ::once( self, m.sounds.locked ); return; }
		if ( !m.use ) { ::once( self, m.sounds.locked ); return; }
		const bool opening = m.run.state == State::SHUT || m.run.state == State::CLOSING;
		::fire( self, "OnUse", user );
		toward( self, opening ? 1.0f : 0.0f, user );
		uf::io::signal( self, opening, user );
	} );
	in( "Lock", Kind::NONE, "Open, Toggle and a use do nothing", [=]( uf::Entity& e, const uf::io::Message& ) { auto& m = meta( e ); m.locked = true; } );
	in( "Unlock", Kind::NONE, "undoes Lock", [=]( uf::Entity& e, const uf::io::Message& ) { auto& m = meta( e ); if ( m.locked ) ::once( e.as<uf::Object>(), m.sounds.unlocked ); m.locked = false; } );
	in( "SetPosition", Kind::FLOAT, "goes to a place and stays: 0 shut, 1 open", [=]( uf::Entity& e, const uf::io::Message& msg ) { toward( e.as<uf::Object>(), msg.parameter.number, by( msg ) ); } );
	in( "SetPositionImmediately", Kind::FLOAT, "is at a place at once: 0 shut, 1 open", [=]( uf::Entity& e, const uf::io::Message& msg ) { place( e.as<uf::Object>(), msg.parameter.number ); } );
	in( "SetSpeed", Kind::FLOAT, "how fast it slides (times its units) or turns (degrees a second)", [=]( uf::Entity& e, const uf::io::Message& msg ) {
		auto& m = meta( e );
		if ( m.mode == Mode::ROTATE ) m.turnSpeed = std::max( 0.0f, msg.parameter.number );
		else m.speed = std::max( 0.0f, msg.parameter.number * m.units );
	} );
	// (Dark's: what its links send it)
	if ( !uf::description::said( self, "io.signals" ).empty() ) {
		in( "TurnOn", Kind::NONE, "opens it (locked too: a switch's)", [=]( uf::Entity& e, const uf::io::Message& msg ) { toward( e.as<uf::Object>(), 1.0f, by( msg ) ); } );
		in( "TurnOff", Kind::NONE, "shuts it", [=]( uf::Entity& e, const uf::io::Message& msg ) { toward( e.as<uf::Object>(), 0.0f, by( msg ) ); } );
	}
	for ( const auto& [ name, kind, description ] : std::initializer_list<std::tuple<const char*, Kind, const char*>>{
		{ "OnOpen", Kind::NONE, "it starts to open" }, { "OnFullyOpen", Kind::NONE, "it is open" },
		{ "OnClose", Kind::NONE, "it starts to shut" }, { "OnFullyClosed", Kind::NONE, "it is shut" },
		{ "OnLockedUse", Kind::NONE, "it is used while locked" }, { "OnUse", Kind::NONE, "it is used and moves" },
		{ "OnBlockedOpening", Kind::NONE, "something is in its way as it opens" }, { "OnBlockedClosing", Kind::NONE, "something is in its way as it shuts" },
		{ "OnUnblockedOpening", Kind::NONE, "it opens again" }, { "OnUnblockedClosing", Kind::NONE, "it shuts again" },
		{ "OnReachedPosition", Kind::NONE, "it is where SetPosition sent it" }, { "Position", Kind::FLOAT, "where it is as it moves: 0 shut, 1 open" },
	} ) uf::io::declare( self, uf::io::Output{ name, kind, description } );
}
void ext::MoverBehavior::tick( uf::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& m = this->getComponent<Metadata>();
	::touched( self, m );
	advance( self, uf::time::simulation::delta );
	if ( !::moving( m.run.state ) ) this->sleepAt( uf::scene::SLEEP_MOVER, token ); // (asleep until it is told something, or touched)
}
static uf::StaticInitialization MoverBehaviorSleeper( []{ uf::scene::registerSleeper( &ext::MoverBehavior::tick, uf::scene::SLEEP_MOVER ); } );
void ext::MoverBehavior::render( uf::Object& self ) {}
void ext::MoverBehavior::destroy( uf::Object& self ) {}
#undef this

const uf::property::Table& ext::MoverBehavior::Metadata::properties() {
	using Self = ext::MoverBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "mover", {
		UF_PROPERTY( mode, "mover.mode", "slide or turn" ).named( { { "slide", 0 }, { "rotate", 1 } } ).effects( SHAPE ),
		UF_PROPERTY( direction, "mover.direction", "slide direction, parent space" ).effects( SHAPE ),
		UF_PROPERTY( distance, "mover.distance", "slide distance, metres; 0 = size minus lip" ).min( 0 ).effects( SHAPE ).derive(),
		UF_PROPERTY( lip, "mover.lip", "lip left showing, metres" ).effects( SHAPE ),
		UF_PROPERTY( axis, "mover.axis", "turn axis, parent space (hinge at origin)" ).effects( SHAPE ),
		UF_PROPERTY( angle, "mover.angle", "turn angle, degrees; negative = reverse" ).effects( SHAPE ),
		UF_PROPERTY( speed, "mover.speed", "slide speed, m/s" ).min( 0 ),
		UF_PROPERTY( turnSpeed, "mover.turnSpeed", "turn speed, degrees/s" ).min( 0 ),
		UF_PROPERTY( position, "mover.position", "position: 0 shut, 1 open (start)" ).range( 0, 1 ).effects( PLACE ),
		UF_PROPERTY( wait, "mover.wait", "seconds before closing; < 0 = stays open" ),
		UF_PROPERTY( use, "mover.use", "use toggles it" ),
		UF_PROPERTY( touch, "mover.touch", "player touch opens it" ),
		UF_PROPERTY( npcs, "mover.npcs", "nav agents open it" ),
		UF_PROPERTY( swing, "mover.swing", "swing: by angle, or away from the opener" ).named( { { "fixed", 0 }, { "away", 1 } } ),
		UF_PROPERTY( locked, "mover.locked", "locked (Open, Toggle, use ignored)" ),
		UF_PROPERTY( blockDamage, "mover.blockDamage", "damage/s to blockers" ).min( 0 ),
		UF_PROPERTY( forceClosed, "mover.forceClosed", "blockers do not reverse it" ),
		UF_PROPERTY( units, "mover.units", "metres per SetSpeed unit" ).min( 0 ),
		UF_PROPERTY( sounds.opening, "mover.sounds.opening", "opening sound (file, script:, schema:, tags:)" ),
		UF_PROPERTY( sounds.open, "mover.sounds.open", "opened sound" ),
		UF_PROPERTY( sounds.closing, "mover.sounds.closing", "closing sound" ),
		UF_PROPERTY( sounds.closed, "mover.sounds.closed", "closed sound" ),
		UF_PROPERTY( sounds.locked, "mover.sounds.locked", "locked sound" ),
		UF_PROPERTY( sounds.unlocked, "mover.sounds.unlocked", "unlocked sound" ),
		UF_PROPERTY( loopSound, "mover.loopSound", "loop move sound until stopped" ),
	} );
	return table;
}
// what a record keeps of it besides its properties (where it is, locked, how fast): nothing at rest where it began; else what it is doing, which way, its wait's rest
void ext::MoverBehavior::Metadata::pack( uf::Object& self, uf::record::Writer& writer ) {
	// (where it is, whether it is locked, how fast: its record's properties)
	if ( !::moving( run.state ) && std::abs( position - run.began ) < 1.0e-4f && run.returnAt < 0.0 ) return;
	writer.u8( 2 );
	writer.u8( (uint8_t) run.state );
	writer.f32( run.goal );
	writer.f32( run.sign );
	writer.f32( run.returnAt < 0.0 ? -1.0f : (float) std::max( 0.0, run.returnAt - ::now( self ) ) );
}
void ext::MoverBehavior::Metadata::unpack( uf::Object& self, uf::record::Reader& reader ) {
	const uint8_t version = reader.u8(); // (1: where it was, whether it was locked and how fast, with the rest)
	if ( version != 1 && version != 2 ) return;
	const State state = (State) reader.u8();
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
	if ( state == State::OPEN && back >= 0.0f && wait >= 0.0f ) {
		uf::io::Message message;
		message.input = "Close";
		message.parameter = uf::io::Parameter::of( (int32_t) run.generation );
		message.caller = self.getUid();
		message.activator = run.activator;
		run.returnAt = ::now( self ) + back;
		uf::io::input( self, message, back );
	}
	self.wake();
}
