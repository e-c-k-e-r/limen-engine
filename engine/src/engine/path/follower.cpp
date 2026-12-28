#include <limen/engine/path/behavior.h>
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/sound/sound.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/time/time.h>
#include <limen/utils/init/init.h>

#include <algorithm>
#include <cmath>
#include <tuple>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::PathFollowerBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::PathFollowerBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::PathFollowerBehavior::State;
	using Mode = limen::PathFollowerBehavior::Mode;
	using Facing = limen::PathFollowerBehavior::Facing;
	using Blend = limen::PathFollowerBehavior::Blend;
	using Waiting = limen::PathFollowerBehavior::Waiting;
	using Kind = limen::io::Kind;
	namespace Node = limen::PathNodeBehavior;
	constexpr float RAD = 3.14159265358979f / 180.0f;
	constexpr float THERE = 1.0e-4f; // metres: at a node
	constexpr float NEAR = 0.1f; // metres: a lift at its node

	pod::PhysicsBody* bodyOf( limen::Object& self ) {
		if ( !self.hasComponent<pod::PhysicsBody>() ) return nullptr;
		auto& body = self.getComponent<pod::PhysicsBody>();
		return body.world ? &body : nullptr;
	}
	double now( limen::Object& self ) { auto* state = limen::io::stateOf( self ); return state ? state->now() : limen::time::simulation::current; }
	Node::State& of( limen::Object& node ) { return node.getComponent<Node::State>(); }
	pod::Vector3f placeOf( limen::Object& node ) { return Node::placeOf( node ); }
	float smooth( float t ) { return t * t * ( 3.0f - 2.0f * t ); }
	int way( const State& m ) { return m.run.dir < 0.0f ? -1 : 1; }
	bool going( const State& m ) { return m.run.placed && ( m.run.to || !m.run.toRef.empty() ) && m.run.speed > 0.0f && m.run.waiting == Waiting::NONE; }

	// a node by name or ID, as its links resolve it
	limen::Object* found( limen::Object& self, const limen::stl::string& target ) {
		if ( target.empty() ) return nullptr;
		auto* state = limen::io::stateOf( self );
		if ( !state ) return nullptr;
		for ( auto* e : limen::io::targets( *state, target, &self ) ) if ( e != &self && e->hasComponent<Node::State>() ) return &e->as<limen::Object>();
		return nullptr;
	}
	// "#key" within its own file, else its ID, else its name
	limen::stl::string refOf( limen::Object& self, limen::Object& node ) {
		const auto id = limen::io::idOf( node );
		const auto hash = id.find( '#' );
		if ( hash != limen::stl::string::npos ) {
			const auto mine = limen::io::idOf( self );
			return mine.compare( 0, hash + 1, id, 0, hash + 1 ) == 0 ? id.substr( hash ) : id;
		}
		return node.hasComponent<limen::io::Links>() ? node.getComponent<limen::io::Links>().name : "";
	}
	// by uid, else resolved again by ref when the node was recreated
	limen::Object* nodeOf( limen::Object& self, size_t& uid, const limen::stl::string& ref ) {
		if ( !uid && ref.empty() ) return nullptr;
		if ( uid ) if ( auto* e = limen::Entity::find( uid ); e && e->hasComponent<Node::State>() ) return &e->as<limen::Object>();
		auto* node = ::found( self, ref );
		uid = node ? node->uid() : 0;
		return node;
	}
	limen::Object* from( limen::Object& self, State& m ) { return ::nodeOf( self, m.run.from, m.run.fromRef ); }
	limen::Object* to( limen::Object& self, State& m ) { return ::nodeOf( self, m.run.to, m.run.toRef ); }
	void from( limen::Object& self, State& m, limen::Object* node ) { m.run.from = node ? node->uid() : 0; m.run.fromRef = node ? ::refOf( self, *node ) : ""; }
	void to( limen::Object& self, State& m, limen::Object* node ) { m.run.to = node ? node->uid() : 0; m.run.toRef = node ? ::refOf( self, *node ) : ""; }
	// null at the end of the line
	limen::Object* onward( limen::Object& node, int way ) { auto* next = Node::nextOf( node, way ); return next && !::of( *next ).disabled ? next : nullptr; }

	// a lift's next leg is its `target` link; repointing it is recorded, as all runtime links are
	limen::Object* targeted( limen::Object& self, State& m ) {
		if ( m.target.empty() ) return nullptr;
		const auto links = limen::io::linksOf( self, m.target );
		return links.empty() ? nullptr : ::found( self, links.front()->target );
	}
	void repoint( limen::Object& self, State& m, limen::Object* node ) {
		if ( m.target.empty() ) return;
		limen::io::removeLinks( self, m.target );
		if ( !node ) return;
		limen::io::Link link;
		link.relation = m.target;
		link.target = ::refOf( self, *node );
		limen::io::addLink( self, link );
	}

	// transform to its target pose, in parent space
	void put( limen::Object& self, State& m ) {
		auto& transform = this->getComponent<pod::Transform<>>();
		const auto origin = m.run.at + m.offset;
		if ( transform.reference ) {
			const auto parent = limen::transform::flatten( *transform.reference );
			transform.position = limen::transform::applyInverse( parent, origin );
			transform.orientation = limen::vector::normalize( limen::quaternion::multiply( limen::quaternion::inverse( parent.orientation ), m.run.facing ) );
		} else {
			transform.position = origin;
			transform.orientation = m.run.facing;
		}
	}
	// a body reaches its target by velocity over the pending physics time plus a tick so riders come along; without a body the transform is set
	// a still body settles the same way, never snapped: moving its transform would push riders with a step's velocity
	void pose( limen::Object& self, State& m, float dt ) {
		auto* body = ::bodyOf( self );
		if ( !body ) { ::put( self, m ); m.run.settled = true; return; }
		const bool moves = ::going( m ) || m.run.accelerating;
		if ( !moves && m.run.settled ) return;
		const auto& sim = *body->transform;
		const float over = std::max( 1.0e-4f, dt + ( limen::physics::settings.fixedStep ? std::max( 0.0f, body->world->timeAccumulator ) : 0.0f ) );
		const auto error = m.run.at + m.offset - sim.position;
		auto dq = limen::quaternion::multiply( m.run.facing, limen::quaternion::inverse( sim.orientation ) );
		if ( dq.w < 0.0f ) dq = dq * -1.0f; // the short way
		const bool there = limen::vector::norm( error ) < 1.0e-3f && dq.w > 0.99999f;
		if ( moves ) m.run.settling = 0;
		if ( moves || ( !there && m.run.settling++ < 30 ) ) {
			limen::physics::setVelocity( *body, error / over );
			limen::physics::setAngularVelocity( *body, dq, over );
			m.run.settled = false;
			return;
		}
		limen::physics::setVelocity( *body, {} );
		limen::physics::setAngularVelocity( *body, pod::Vector3f{} );
		m.run.settled = true; m.run.settling = 0;
	}
	// transform and body at once, the body still; input in the same tick moves it from there
	void snap( limen::Object& self, State& m ) {
		::put( self, m );
		if ( auto* body = ::bodyOf( self ) ) {
			body->transform->position = m.run.at + m.offset;
			body->transform->orientation = m.run.facing;
			limen::physics::setVelocity( *body, {} );
			limen::physics::setAngularVelocity( *body, pod::Vector3f{} );
		}
		m.run.settled = true; m.run.settling = 0;
	}

	void sounded( limen::Object& self, State& m ) {
		const bool moves = ::going( m );
		if ( moves == m.run.sounding ) return;
		m.run.sounding = moves;
		const auto once = [&]( const limen::stl::string& ref ) { if ( !ref.empty() ) limen::sound::play( self, ref, { .loop = false, .spatial = true, .unique = true } ); };
		if ( moves ) {
			once( m.sounds.start );
			if ( !m.sounds.move.empty() ) m.run.sound = limen::sound::play( self, m.sounds.move, { .loop = true, .spatial = true, .unique = true } );
		} else {
			if ( !m.run.sound.empty() ) limen::sound::stop( self, m.run.sound );
			m.run.sound.clear();
			once( m.sounds.stop );
		}
	}

	// the path point `distance` ahead; past the path's end it extends the last stretch, ignoring the end of the line
	bool ahead( limen::Object& self, State& m, float distance, pod::Vector3f& out ) {
		pod::Vector3f at = m.run.at;
		limen::Object* node = ::to( self, m );
		limen::Object* last = ::from( self, m );
		for ( int i = 0; i < 64 && node; ++i ) {
			const auto place = ::placeOf( *node );
			const auto d = place - at;
			const float length = limen::vector::norm( d );
			if ( length >= distance && length > 0.0f ) { out = at + d / length * distance; return true; }
			distance -= length;
			at = place;
			auto* after = Node::nextOf( *node, ::way( m ) );
			if ( !after ) {
				const auto back = last ? place - ::placeOf( *last ) : pod::Vector3f{};
				const float n = limen::vector::norm( back );
				if ( n <= 0.0f ) return false;
				out = at + back / n * distance;
				return true;
			}
			last = node;
			node = after;
		}
		return false;
	}
	// 0 .. 1 between its nodes
	float along( limen::Object& self, State& m ) {
		auto* a = ::from( self, m );
		auto* b = ::to( self, m );
		if ( !a || !b ) return 1.0f;
		const float span = limen::vector::norm( ::placeOf( *b ) - ::placeOf( *a ) );
		return span > 0.0f ? std::min( 1.0f, limen::vector::norm( m.run.at - ::placeOf( *a ) ) / span ) : 1.0f;
	}
	// faces along its track at once each tick, as Source; banks up to `bank` into turns over 5 degrees a second
	void face( limen::Object& self, State& m, float dt ) {
		if ( m.mode != Mode::TRACK || m.fixed || m.facing == Facing::NONE ) return;
		pod::Vector2f angles;
		if ( m.facing == Facing::BLEND || m.facing == Facing::EASED ) {
			auto* a = ::from( self, m );
			if ( !a ) return;
			auto* b = ::to( self, m );
			auto first = limen::PathFollowerBehavior::anglesOf( Node::wayOf( *a, ::way( m ) ) ), second = b ? limen::PathFollowerBehavior::anglesOf( Node::wayOf( *b, ::way( m ) ) ) : first;
			if ( !m.pitch ) first.x = second.x = 0.0f;
			float t = b ? ::along( self, m ) : 0.0f;
			if ( m.facing == Facing::EASED ) t = ::smooth( t );
			const auto q = limen::quaternion::slerp( limen::PathFollowerBehavior::turnOf( first.x, first.y ), limen::PathFollowerBehavior::turnOf( second.x, second.y ), t );
			angles = limen::PathFollowerBehavior::anglesOf( limen::quaternion::rotate( q, pod::Vector3f{ 0, 0, 1 } ) );
		} else {
			pod::Vector3f front;
			if ( !::ahead( self, m, m.wheels, front ) ) return;
			const auto way = ( front - m.run.at ) * m.run.dir;
			if ( way.x == 0.0f && way.z == 0.0f ) return;
			angles = limen::PathFollowerBehavior::anglesOf( way );
		}
		if ( !m.pitch ) angles.x = 0.0f;
		// over 5 degrees a second: toward `bank` at twice it a second; else upright four times as fast
		if ( m.bank != 0.0f && dt > 0.0f && m.run.turned ) {
			const float turning = ( std::fmod( std::fmod( angles.y - m.run.lastYaw + 180.0f, 360.0f ) + 360.0f, 360.0f ) - 180.0f ) / dt;
			const auto toward = [&]( float target, float rate ) { return std::clamp( target - m.run.roll, -rate, rate ); };
			const float bank = std::abs( m.bank );
			if ( turning < -5.0f ) m.run.roll += toward( -m.bank, 2.0f * bank ) * dt;
			else if ( turning > 5.0f ) m.run.roll += toward( m.bank, 2.0f * bank ) * dt;
			else m.run.roll += 4.0f * toward( 0.0f, 4.0f * bank ) * dt;
		}
		m.run.lastYaw = angles.y; m.run.turned = true;
		m.run.facing = limen::PathFollowerBehavior::turnOf( angles.x, angles.y, m.run.roll );
	}
	// placed: toward the point `wheels` ahead; else the node's way
	void faceOn( limen::Object& self, State& m, limen::Object& node, bool placed ) {
		if ( m.mode != Mode::TRACK || m.fixed ) return;
		pod::Vector2f angles;
		if ( placed ) {
			pod::Vector3f front;
			if ( !::ahead( self, m, m.wheels, front ) ) return;
			const auto way = ( front - m.run.at ) * m.run.dir;
			if ( way.x == 0.0f && way.z == 0.0f ) return;
			angles = limen::PathFollowerBehavior::anglesOf( way );
		} else angles = limen::PathFollowerBehavior::anglesOf( Node::wayOf( node, ::way( m ) ) );
		if ( !m.pitch ) angles.x = 0.0f;
		m.run.roll = 0.0f; m.run.turned = false;
		m.run.facing = limen::PathFollowerBehavior::turnOf( angles.x, angles.y, 0.0f );
	}

	// a lift's or corner follower's leg speed: the departed node's, else the one before its destination's, else its current, else max
	float leg( limen::Object& self, State& m ) {
		if ( auto* a = ::from( self, m ); a && ::of( *a ).speed > 0.0f ) return ::of( *a ).speed;
		if ( auto* b = ::to( self, m ) ) if ( auto* before = Node::previousOf( *b ); before && ::of( *before ).speed > 0.0f ) return ::of( *before ).speed;
		return m.run.speed > 0.0f ? m.run.speed : m.max;
	}
	// waits until told, or for `seconds` by a Start sent to itself; the generation drops a stale one
	void hold( limen::Object& self, State& m, float seconds ) {
		++m.run.generation;
		m.run.until = -1.0;
		m.run.waiting = seconds > 0.0f ? Waiting::TIMED : Waiting::TOLD;
		if ( seconds <= 0.0f ) return;
		limen::io::Message back;
		back.input = "Start";
		back.parameter = limen::io::Parameter::of( (int32_t) m.run.generation );
		back.caller = self.uid();
		m.run.until = ::now( self ) + seconds;
		limen::io::input( self, back, seconds );
	}

	// the node fires OnTeleport with the follower as activator
	void teleported( limen::Object& self, State& m, limen::Object& node ) {
		m.run.at = ::placeOf( node );
		::from( self, m, &node );
		::to( self, m, ::onward( node, ::way( m ) ) );
		::faceOn( self, m, node, false );
		::snap( self, m );
		limen::io::fire( node, "OnTeleport", {}, self.uid() );
	}
	// OnPass, then by mode: an undriven train takes the node's speed and stops at the end of the line; a corner follower waits; a lift repoints its next leg
	// chained teleports are bounded by depth
	void arrive( limen::Object& self, State& m, limen::Object& node, int depth = 0 ) {
		auto& n = ::of( node );
		m.run.at = ::placeOf( node );
		::from( self, m, &node );
		limen::io::fire( node, "OnPass", {}, self.uid() );
		if ( m.mode == Mode::TRACK ) {
			if ( n.stopControl && m.driven ) { m.driven = false; m.run.altered = true; }
			if ( !m.driven && n.speed > 0.0f ) limen::PathFollowerBehavior::setSpeed( self, n.speed );
			auto* next = Node::nextOf( node, ::way( m ) );
			if ( next && ::of( *next ).teleport && depth < 8 ) { ::teleported( self, m, *next ); next = ::to( self, m ); }
			if ( !next || ::of( *next ).disabled ) { ::to( self, m, nullptr ); m.run.old = m.run.speed; m.run.speed = 0.0f; m.run.accelerating = false; }
			else ::to( self, m, next );
			return;
		}
		auto* next = ::onward( node, 1 );
		::to( self, m, next );
		if ( m.mode == Mode::ELEVATOR && next ) ::repoint( self, m, next ); // at the path's end it stays pointed here
		if ( n.stop || n.wait < 0.0f || !next ) { ::hold( self, m, 0.0f ); return; }
		if ( n.wait > 0.0f ) { ::hold( self, m, n.wait ); return; }
		m.run.speed = ::leg( self, m );
		// a teleport corner: arrives there at once
		if ( ::of( *next ).teleport && depth < 8 ) {
			m.run.at = ::placeOf( *next );
			::snap( self, m );
			limen::io::fire( *next, "OnTeleport", {}, self.uid() );
			::arrive( self, m, *next, depth + 1 );
		}
	}

	// swaps its nodes; at a node, continues from it the other way
	void reverse( limen::Object& self, State& m ) {
		m.run.dir = -m.run.dir;
		m.run.turned = false;
		auto* a = ::from( self, m );
		auto* b = ::to( self, m );
		::from( self, m, b );
		::to( self, m, a );
		if ( a && limen::vector::norm( ::placeOf( *a ) - m.run.at ) < THERE ) { ::from( self, m, a ); ::to( self, m, ::onward( *a, ::way( m ) ) ); }
		else if ( !a && b && limen::vector::norm( ::placeOf( *b ) - m.run.at ) < THERE ) { ::from( self, m, b ); ::to( self, m, ::onward( *b, ::way( m ) ) ); }
		m.run.altered = true;
	}
	// ramps by accel or decel; at once without one
	void accelerate( limen::Object& self, State& m, float desired ) {
		const float rate = desired > m.run.speed ? m.accel : m.decel;
		if ( rate <= 0.0f ) { limen::PathFollowerBehavior::setSpeed( self, desired ); return; }
		if ( m.run.speed == 0.0f && desired > 0.0f ) { limen::PathFollowerBehavior::setSpeed( self, std::min( desired, rate * limen::time::simulation::delta ) ); }
		m.run.unmodified = desired;
		m.run.desired = desired * ( m.run.dir > 0.0f ? m.run.modifier : 1.0f );
		m.run.accelerating = true;
		self.wake();
	}

	void changed( limen::Entity& entity, const limen::property::Property& ) { entity.wake(); }
	static limen::init::Registration followerProperties( []{ limen::property::bind<limen::PathFollowerBehavior::State>( ::changed ); } );
}

pod::Quaternion<> limen::PathFollowerBehavior::turnOf( float pitch, float yaw, float roll ) {
	return limen::quaternion::multiply( limen::quaternion::multiply( limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, -yaw * RAD ), limen::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, pitch * RAD ) ), limen::quaternion::axisAngle( pod::Vector3f{ 0, 0, 1 }, -roll * RAD ) );
}
pod::Vector2f limen::PathFollowerBehavior::anglesOf( const pod::Vector3f& face ) {
	return { std::atan2( -face.y, std::sqrt( face.x * face.x + face.z * face.z ) ) / RAD, std::atan2( -face.x, face.z ) / RAD };
}
bool limen::PathFollowerBehavior::moving( limen::Object& self ) { return ::going( this->getComponent<State>() ); }

bool limen::PathFollowerBehavior::place( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	if ( m.run.placed ) return true;
	auto* first = ::found( self, m.first );
	if ( !first ) return false;
	m.run.placed = true;
	if ( m.mode == Mode::ELEVATOR ) {
		// stays where it is: at its first node, or on the way to its link's target
		m.run.at = limen::transform::flatten( this->getComponent<pod::Transform<>>() ).position - m.offset;
		::from( self, m, limen::vector::norm( ::placeOf( *first ) - m.run.at ) < NEAR ? first : nullptr );
		auto* next = ::targeted( self, m );
		::to( self, m, next ? next : ::onward( *first, 1 ) );
		if ( m.run.waiting == Waiting::NONE ) { m.run.waiting = Waiting::TOLD; go( self ); }
		return true;
	}
	// centred on the node, a train facing along its track
	m.run.at = ::placeOf( *first );
	::from( self, m, first );
	::to( self, m, ::onward( *first, m.mode == Mode::TRACK ? ::way( m ) : 1 ) );
	::faceOn( self, m, *first, true );
	::snap( self, m );
	m.run.altered = true;
	if ( m.mode == Mode::TRACK ) {
		// as an arrival: OnPass, and the node's speed when undriven
		auto& n = ::of( *first );
		limen::io::fire( *first, "OnPass", {}, self.uid() );
		if ( n.stopControl ) m.driven = false;
		if ( !m.driven && n.speed > 0.0f ) setSpeed( self, n.speed );
	} else if ( m.run.waiting == Waiting::NONE ) m.run.speed = ::leg( self, m );
	self.wake();
	return true;
}
void limen::PathFollowerBehavior::setSpeed( limen::Object& self, float speed ) {
	auto& m = this->getComponent<State>();
	place( self );
	speed = std::abs( speed );
	m.run.accelerating = false;
	m.run.altered = true;
	if ( m.mode != Mode::TRACK ) { m.run.speed = speed; self.wake(); return; } // leg speed
	const float was = m.run.speed;
	m.run.unmodified = speed;
	m.run.speed = speed * ( m.run.dir > 0.0f ? m.run.modifier : 1.0f );
	// at the end of the line (stopped there, or placed at a node whose way on was shut, a speed of its own kept): on if the way is open now
	if ( m.run.speed > 0.0f && !::to( self, m ) ) if ( auto* a = ::from( self, m ) ) ::to( self, m, ::onward( *a, ::way( m ) ) );
	if ( was == 0.0f && m.run.speed > 0.0f ) limen::io::fire( self, "OnStart", {}, self.uid() );
	else if ( was > 0.0f && m.run.speed == 0.0f ) m.run.old = 0.0f; // as Source's Stop at speed 0: a later Resume does nothing
	self.wake();
}
void limen::PathFollowerBehavior::teleport( limen::Object& self, limen::Object& node ) {
	auto& m = this->getComponent<State>();
	place( self );
	::teleported( self, m, node );
	m.run.altered = true;
	self.wake();
}
void limen::PathFollowerBehavior::go( limen::Object& self, size_t activator ) {
	auto& m = this->getComponent<State>();
	if ( !place( self ) ) return;
	if ( m.mode == Mode::TRACK ) { if ( m.run.speed == 0.0f ) setSpeed( self, m.max ); return; }
	if ( m.run.waiting == Waiting::NONE && ::going( m ) ) return;
	// a lift at its next node takes the leg after it
	if ( m.mode == Mode::ELEVATOR ) {
		auto* b = ::to( self, m );
		if ( b && limen::vector::norm( ::placeOf( *b ) - m.run.at ) < NEAR ) {
			::from( self, m, b );
			b = ::onward( *b, 1 );
			::to( self, m, b );
			::repoint( self, m, b );
		}
	}
	if ( !::to( self, m ) ) return;
	++m.run.generation;
	m.run.until = -1.0;
	m.run.waiting = Waiting::NONE;
	m.run.speed = ::leg( self, m );
	m.run.altered = true;
	limen::io::fire( self, "OnStart", {}, activator ? activator : self.uid() );
	self.wake();
}
void limen::PathFollowerBehavior::advance( limen::Object& self, float dt ) {
	auto& m = this->getComponent<State>();
	auto& run = m.run;
	if ( !run.placed ) return;
	if ( run.accelerating && dt > 0.0f ) {
		const float rate = run.desired > run.speed ? m.accel : m.decel;
		const float step = rate * dt;
		const float speed = run.desired > run.speed ? std::min( run.desired, run.speed + step ) : std::max( run.desired, run.speed - step );
		if ( speed == run.desired ) run.accelerating = false;
		if ( speed == 0.0f ) { run.speed = 0.0f; run.old = 0.0f; }
		else {
			if ( run.speed == 0.0f && !::to( self, m ) ) if ( auto* a = ::from( self, m ) ) ::to( self, m, ::onward( *a, ::way( m ) ) );
			run.speed = speed;
		}
	}
	if ( ::going( m ) ) {
		// speed blended from the last node's to the next's
		if ( m.mode == Mode::TRACK && m.blend != Blend::NONE && !run.accelerating ) {
			auto* a = ::from( self, m );
			auto* b = ::to( self, m );
			if ( a && b ) {
				const float first = ::of( *a ).speed > 0.0f ? ::of( *a ).speed : run.speed, second = ::of( *b ).speed > 0.0f ? ::of( *b ).speed : first;
				float t = ::along( self, m );
				if ( m.blend == Blend::EASED ) t = ::smooth( t );
				run.speed = first * ( 1.0f - t ) + second * t;
			}
		}
		float left = run.speed * dt;
		for ( int i = 0; i < 64 && left > 0.0f && ::going( m ); ++i ) {
			auto* b = ::to( self, m );
			if ( !b ) { run.old = run.speed; run.speed = 0.0f; break; } // destination gone
			const auto d = ::placeOf( *b ) - run.at;
			const float length = limen::vector::norm( d );
			if ( length > left ) { run.at += d / length * left; left = 0.0f; break; }
			left -= length;
			::arrive( self, m, *b );
		}
		::face( self, m, dt );
		run.altered = true;
		if ( auto* a = ::from( self, m ) ) limen::io::fire( self, "OnNextPoint", {}, a->uid() );
	}
	::pose( self, m, dt );
	::sounded( self, m );
}

void limen::PathFollowerBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );

	auto& run = m.run;
	run.facing = limen::transform::flatten( this->getComponent<pod::Transform<>>() ).orientation;
	run.at = limen::transform::flatten( this->getComponent<pod::Transform<>>() ).position - m.offset;
	run.dir = m.speed < 0.0f ? -1.0f : 1.0f;
	run.speed = run.unmodified = std::abs( m.speed );
	// a corner follower or lift waits to be told unless it has a start speed
	if ( m.mode != Mode::TRACK ) {
		run.waiting = run.speed > 0.0f ? Waiting::NONE : Waiting::TOLD;
		if ( run.speed <= 0.0f ) run.speed = m.max;
	}

	// its first node is resolved at scene start, once every entity exists
	const auto in = [&]( const char* name, Kind kind, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, kind, description, handler } ); };
	const auto meta = []( limen::Entity& e ) -> State& { return e.getComponent<State>(); };
	const auto by = []( const limen::io::Message& msg ) { return msg.activator ? msg.activator : msg.caller; };
	const auto stop = [=]( limen::Entity& e ) {
		auto& self = e.as<limen::Object>();
		auto& m = meta( e );
		place( self );
		if ( m.mode == Mode::TRACK ) { m.run.old = m.run.speed; m.run.speed = 0.0f; m.run.accelerating = false; }
		else ::hold( self, m, 0.0f );
		m.run.altered = true;
		::sounded( self, m );
		e.wake();
	};
	const auto start = [=]( limen::Entity& e, const limen::io::Message& msg ) {
		auto& m = meta( e );
		// its own wait's end; stale after another wait
		if ( msg.caller == e.uid() && msg.parameter.kind == Kind::INT ) { if ( (uint32_t) msg.parameter.integer == m.run.generation && m.run.waiting == Waiting::TIMED ) go( e.as<limen::Object>() ); return; }
		if ( m.mode == Mode::TRACK ) setSpeed( e.as<limen::Object>(), m.max );
		else if ( m.run.waiting == Waiting::TOLD ) go( e.as<limen::Object>(), by( msg ) ); // not during a timed corner wait, as Source
	};
	in( "Start", Kind::NONE, "it goes (a train at its most; one that waits at a node, on from it)", start );
	in( "Stop", Kind::NONE, "it stops where it is", [=]( limen::Entity& e, const limen::io::Message& ) { stop( e ); } );
	in( "Toggle", Kind::NONE, "it stops if it goes, else goes", [=]( limen::Entity& e, const limen::io::Message& msg ) {
		auto& m = meta( e );
		place( e.as<limen::Object>() );
		if ( m.mode == Mode::TRACK ) setSpeed( e.as<limen::Object>(), m.run.speed == 0.0f ? m.max : 0.0f );
		else if ( m.run.waiting == Waiting::TOLD ) go( e.as<limen::Object>(), by( msg ) ); else stop( e );
	} );
	if ( m.mode == Mode::TRACK ) {
		const auto told = [=]( limen::Entity& e, float value, bool accelerated ) {
			auto& self = e.as<limen::Object>();
			auto& m = meta( e );
			place( self );
			if ( ( value >= 0.0f ) != ( m.run.dir > 0.0f ) ) ::reverse( self, m );
			const float speed = std::clamp( std::abs( value ), 0.0f, 1.0f ) * m.max;
			if ( accelerated ) ::accelerate( self, m, speed ); else setSpeed( self, speed );
		};
		in( "Resume", Kind::NONE, "it goes on at the speed it was stopped at", [=]( limen::Entity& e, const limen::io::Message& ) { auto& m = meta( e ); place( e.as<limen::Object>() ); if ( m.run.old > 0.0f ) setSpeed( e.as<limen::Object>(), m.run.old ); } );
		in( "Reverse", Kind::NONE, "it goes the other way", [=]( limen::Entity& e, const limen::io::Message& ) { auto& self = e.as<limen::Object>(); auto& m = meta( e ); place( self ); ::reverse( self, m ); setSpeed( self, m.run.speed > 0.0f ? m.run.unmodified : 0.0f ); } );
		in( "StartForward", Kind::NONE, "it goes along its path at its most", [=]( limen::Entity& e, const limen::io::Message& ) { told( e, 1.0f, false ); } );
		in( "StartBackward", Kind::NONE, "it goes back along its path at its most", [=]( limen::Entity& e, const limen::io::Message& ) { told( e, -1.0f, false ); } );
		in( "SetSpeed", Kind::FLOAT, "its speed, a share of its most", [=]( limen::Entity& e, const limen::io::Message& msg ) { setSpeed( e.as<limen::Object>(), std::clamp( msg.parameter.number, 0.0f, 1.0f ) * meta( e ).max ); } );
		in( "SetSpeedReal", Kind::FLOAT, "its speed, in its units a second (its most at most)", [=]( limen::Entity& e, const limen::io::Message& msg ) { auto& m = meta( e ); setSpeed( e.as<limen::Object>(), std::clamp( msg.parameter.number * m.units, 0.0f, m.max ) ); } );
		in( "SetSpeedDir", Kind::FLOAT, "its speed, a share of its most (less than 0: back along its path)", [=]( limen::Entity& e, const limen::io::Message& msg ) { told( e, msg.parameter.number, false ); } );
		in( "SetSpeedDirAccel", Kind::FLOAT, "as SetSpeedDir, getting there at its accel or decel", [=]( limen::Entity& e, const limen::io::Message& msg ) { told( e, msg.parameter.number, true ); } );
		in( "SetSpeedForwardModifier", Kind::FLOAT, "its speed forward is this share of what it is told", [=]( limen::Entity& e, const limen::io::Message& msg ) {
			auto& self = e.as<limen::Object>();
			auto& m = meta( e );
			m.run.modifier = std::clamp( std::abs( msg.parameter.number ), 0.0f, 1.0f );
			::accelerate( self, m, m.run.unmodified );
		} );
		in( "TeleportToPathTrack", Kind::STRING, "it is put on the node this names", [=]( limen::Entity& e, const limen::io::Message& msg ) { if ( auto* node = ::found( e.as<limen::Object>(), msg.parameter.text ) ) teleport( e.as<limen::Object>(), *node ); } );
	}
	// dark's link signals: a lift goes its next leg
	if ( limen::description::sets( self, "io.signals" ) ) {
		in( "TurnOn", Kind::NONE, "it goes (a lift: its next leg)", [=]( limen::Entity& e, const limen::io::Message& msg ) { go( e.as<limen::Object>(), by( msg ) ); } );
		in( "TurnOff", Kind::NONE, "a lift goes its next leg; else it stops", [=]( limen::Entity& e, const limen::io::Message& msg ) { if ( meta( e ).mode == Mode::ELEVATOR ) go( e.as<limen::Object>(), by( msg ) ); else stop( e ); } );
	}
	for ( const auto& [ name, description ] : std::initializer_list<std::pair<const char*, const char*>>{
		{ "OnStart", "it starts to move" }, { "OnNextPoint", "it moves (each tick it does; the node it last passed is the activator)" },
	} ) limen::io::declare( self, limen::io::Output{ name, Kind::NONE, description } );
	if ( !m.run.placed ) limen::io::atStart( self, []( limen::Entity& e ) { place( e.as<limen::Object>() ); } );
}
void limen::PathFollowerBehavior::tick( limen::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& m = this->getComponent<State>();
	advance( self, limen::time::simulation::delta );
	if ( !::going( m ) && !m.run.accelerating && m.run.settled ) this->sleepAt( limen::scene::SLEEP_MOVER, token ); // until an input; an entity is never also a Mover
}
static limen::init::Registration PathFollowerBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::PathFollowerBehavior::tick, limen::scene::SLEEP_MOVER ); } );
void limen::PathFollowerBehavior::render( limen::Object& self ) {}
void limen::PathFollowerBehavior::destroy( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	if ( !m.run.sound.empty() ) limen::sound::stop( self, m.run.sound );
}
#undef this

const limen::property::Table& limen::PathFollowerBehavior::State::properties() {
	using Self = limen::PathFollowerBehavior::State;
	static const auto table = limen::property::table<Self>( "follower", {
		LIMEN_PROPERTY( mode, "follower.mode", "track, corners (waits there), elevator (leg by leg)" ).named( { { "track", 0 }, { "corners", 1 }, { "elevator", 2 } } ),
		LIMEN_PROPERTY( first, "follower.first", "first node (name or ID)" ),
		LIMEN_PROPERTY( target, "follower.target", "link relation to the next stop" ),
		LIMEN_PROPERTY( speed, "follower.speed", "start speed, m/s (sign = way; 0 = still)" ),
		LIMEN_PROPERTY( max, "follower.max", "max speed, m/s" ).min( 0 ),
		LIMEN_PROPERTY( offset, "follower.offset", "offset from the path, metres, world axes" ),
		LIMEN_PROPERTY( wheels, "follower.wheels", "look-ahead for facing, metres" ).min( 0 ),
		LIMEN_PROPERTY( facing, "follower.facing", "facing: ahead, blend, eased; none = as placed" ).named( { { "none", 0 }, { "ahead", 1 }, { "blend", 2 }, { "eased", 3 } } ),
		LIMEN_PROPERTY( pitch, "follower.pitch", "pitch too" ),
		LIMEN_PROPERTY( fixed, "follower.fixed", "never turns" ),
		LIMEN_PROPERTY( driven, "follower.driven", "speed by input (else nodes')" ),
		LIMEN_PROPERTY( blend, "follower.blend", "node speed blending" ).named( { { "none", 0 }, { "linear", 1 }, { "eased", 2 } } ),
		LIMEN_PROPERTY( bank, "follower.bank", "bank in turns, degrees" ),
		LIMEN_PROPERTY( accel, "follower.accel", "acceleration, m/s^2; 0 = instant" ).min( 0 ),
		LIMEN_PROPERTY( decel, "follower.decel", "deceleration, m/s^2; 0 = instant" ).min( 0 ),
		LIMEN_PROPERTY( units, "follower.units", "metres per SetSpeedReal unit" ).min( 0 ),
		LIMEN_PROPERTY( sounds.move, "follower.sounds.move", "looped move sound (file, script:, schema:, tags:)" ).file(),
		LIMEN_PROPERTY( sounds.start, "follower.sounds.start", "start sound" ).file(),
		LIMEN_PROPERTY( sounds.stop, "follower.sounds.stop", "stop sound" ).file(),
	} );
	return table;
}
// nothing recorded until placed or told something; else node refs, path point, facing, speeds, wait and driven; the transform is the entity's
void limen::PathFollowerBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	if ( !run.placed || !run.altered ) return;
	writer.u8( 1 );
	writer.u8( ( run.accelerating ? 1 : 0 ) | ( driven ? 2 : 0 ) );
	writer.string( run.fromRef );
	writer.string( run.toRef );
	writer.vec3( run.at );
	writer.quat( run.facing );
	writer.f32( run.speed ); writer.f32( run.dir ); writer.f32( run.old );
	writer.f32( run.desired ); writer.f32( run.modifier ); writer.f32( run.unmodified ); writer.f32( run.roll );
	writer.u8( (uint8_t) run.waiting );
	writer.f32( run.until < 0.0 ? -1.0f : (float) std::max( 0.0, run.until - ::now( self ) ) );
}
void limen::PathFollowerBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const uint8_t flags = reader.u8();
	const auto a = reader.string(), b = reader.string();
	const auto at = reader.vec3();
	const auto facing = reader.quat();
	const float speed = reader.f32(), dir = reader.f32(), old = reader.f32();
	const float desired = reader.f32(), modifier = reader.f32(), unmodified = reader.f32(), roll = reader.f32();
	const auto waiting = (Waiting) reader.u8();
	const float left = reader.f32();
	if ( !reader.ok() ) return;
	run.placed = true; run.altered = true;
	run.accelerating = flags & 1;
	driven = flags & 2;
	// nodes resolved lazily by ref: they may be created after it
	run.from = run.to = 0;
	run.fromRef = a; run.toRef = b;
	run.at = at; run.facing = facing;
	run.speed = speed; run.dir = dir < 0.0f ? -1.0f : 1.0f; run.old = old;
	run.desired = desired; run.modifier = modifier; run.unmodified = unmodified; run.roll = roll; run.turned = false;
	run.waiting = waiting;
	++run.generation;
	run.until = -1.0;
	if ( waiting == Waiting::TIMED ) {
		if ( left >= 0.0f ) ::hold( self, *this, std::max( left, 1.0e-3f ) );
		else run.waiting = Waiting::TOLD;
	}
	run.settled = false;
	self.wake();
}
