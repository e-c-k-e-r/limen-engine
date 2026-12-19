#include "behavior.h"
#include <uf/engine/description/description.h>

#include <uf/engine/io/io.h>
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
#include <tuple>

UF_BEHAVIOR_REGISTER_CPP(ext::PathFollowerBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::PathFollowerBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using Metadata = ext::PathFollowerBehavior::Metadata;
	using Mode = ext::PathFollowerBehavior::Mode;
	using Facing = ext::PathFollowerBehavior::Facing;
	using Blend = ext::PathFollowerBehavior::Blend;
	using Waiting = ext::PathFollowerBehavior::Waiting;
	using Kind = uf::io::Kind;
	namespace Node = ext::PathNodeBehavior;
	constexpr float RAD = 3.14159265358979f / 180.0f;
	constexpr float THERE = 1.0e-4f; // (metres: at a node)
	constexpr float NEAR = 0.1f; // (metres: a lift at its node)

	pod::PhysicsBody* bodyOf( uf::Object& self ) {
		if ( !self.hasComponent<pod::PhysicsBody>() ) return nullptr;
		auto& body = self.getComponent<pod::PhysicsBody>();
		return body.world ? &body : nullptr;
	}
	double now( uf::Object& self ) { auto* state = uf::io::stateOf( self ); return state ? state->now() : uf::time::simulation::current; }
	Node::Metadata& of( uf::Object& node ) { return node.getComponent<Node::Metadata>(); }
	pod::Vector3f placeOf( uf::Object& node ) { return Node::placeOf( node ); }
	float smooth( float t ) { return t * t * ( 3.0f - 2.0f * t ); }
	int way( const Metadata& m ) { return m.run.dir < 0.0f ? -1 : 1; }
	bool going( const Metadata& m ) { return m.run.placed && ( m.run.to || !m.run.toRef.empty() ) && m.run.speed > 0.0f && m.run.waiting == Waiting::NONE; }

	// a node by what names it (a name, an ID), as its links would find it
	uf::Object* found( uf::Object& self, const uf::stl::string& target ) {
		if ( target.empty() ) return nullptr;
		auto* state = uf::io::stateOf( self );
		if ( !state ) return nullptr;
		for ( auto* e : uf::io::targets( *state, target, &self ) ) if ( e != &self && e->hasComponent<Node::Metadata>() ) return &e->as<uf::Object>();
		return nullptr;
	}
	// what names a node to it: "#key" in its own file, else its ID, else its name
	uf::stl::string refOf( uf::Object& self, uf::Object& node ) {
		const auto id = uf::io::idOf( node );
		const auto hash = id.find( '#' );
		if ( hash != uf::stl::string::npos ) {
			const auto mine = uf::io::idOf( self );
			return mine.compare( 0, hash + 1, id, 0, hash + 1 ) == 0 ? id.substr( hash ) : id;
		}
		return node.hasComponent<uf::io::Links>() ? node.getComponent<uf::io::Links>().name : "";
	}
	// the nodes it is between (found again by what named them, when they were made again)
	uf::Object* nodeOf( uf::Object& self, size_t& uid, const uf::stl::string& ref ) {
		if ( !uid && ref.empty() ) return nullptr;
		if ( uid ) if ( auto* e = uf::Entity::find( uid ); e && e->hasComponent<Node::Metadata>() ) return &e->as<uf::Object>();
		auto* node = ::found( self, ref );
		uid = node ? node->getUid() : 0;
		return node;
	}
	uf::Object* from( uf::Object& self, Metadata& m ) { return ::nodeOf( self, m.run.from, m.run.fromRef ); }
	uf::Object* to( uf::Object& self, Metadata& m ) { return ::nodeOf( self, m.run.to, m.run.toRef ); }
	void from( uf::Object& self, Metadata& m, uf::Object* node ) { m.run.from = node ? node->getUid() : 0; m.run.fromRef = node ? ::refOf( self, *node ) : ""; }
	void to( uf::Object& self, Metadata& m, uf::Object* node ) { m.run.to = node ? node->getUid() : 0; m.run.toRef = node ? ::refOf( self, *node ) : ""; }
	// the node on from one the way it goes, unless that is the end of the line
	uf::Object* onward( uf::Object& node, int way ) { auto* next = Node::nextOf( node, way ); return next && !::of( *next ).disabled ? next : nullptr; }

	// where its link of `target` points (a lift's next leg), and that link pointed at another (kept in its record, as links made while it runs are)
	uf::Object* targeted( uf::Object& self, Metadata& m ) {
		if ( m.target.empty() ) return nullptr;
		const auto links = uf::io::linksOf( self, m.target );
		return links.empty() ? nullptr : ::found( self, links.front()->target );
	}
	void repoint( uf::Object& self, Metadata& m, uf::Object* node ) {
		if ( m.target.empty() ) return;
		uf::io::removeLinks( self, m.target );
		if ( !node ) return;
		uf::io::Link link;
		link.relation = m.target;
		link.target = ::refOf( self, *node );
		uf::io::addLink( self, link );
	}

	// its transform where it is to be (in its parent's space)
	void put( uf::Object& self, Metadata& m ) {
		auto& transform = this->getComponent<pod::Transform<>>();
		const auto origin = m.run.at + m.offset;
		if ( transform.reference ) {
			const auto parent = uf::transform::flatten( *transform.reference );
			transform.position = uf::transform::applyInverse( parent, origin );
			transform.orientation = uf::vector::normalize( uf::quaternion::multiply( uf::quaternion::inverse( parent.orientation ), m.run.facing ) );
		} else {
			transform.position = origin;
			transform.orientation = m.run.facing;
		}
	}
	// its pose: its body brought where it is to be by its velocities over the physics' time still to come and a tick (what stands on it goes with it), else its
	// transform put there. Still, its body is brought there the same way, never put there (a move of its transform is a push of a step's velocity to what
	// rides it): as near as its steps take it, it stops
	void pose( uf::Object& self, Metadata& m, float dt ) {
		auto* body = ::bodyOf( self );
		if ( !body ) { ::put( self, m ); m.run.settled = true; return; }
		const bool moves = ::going( m ) || m.run.accelerating;
		if ( !moves && m.run.settled ) return;
		const auto& sim = *body->transform;
		const float over = std::max( 1.0e-4f, dt + ( uf::physics::settings.fixedStep ? std::max( 0.0f, body->world->timeAccumulator ) : 0.0f ) );
		const auto error = m.run.at + m.offset - sim.position;
		auto dq = uf::quaternion::multiply( m.run.facing, uf::quaternion::inverse( sim.orientation ) );
		if ( dq.w < 0.0f ) dq = dq * -1.0f; // (the same turn, the short way)
		const bool there = uf::vector::norm( error ) < 1.0e-3f && dq.w > 0.99999f;
		if ( moves ) m.run.settling = 0;
		if ( moves || ( !there && m.run.settling++ < 30 ) ) {
			uf::physics::setVelocity( *body, error / over );
			uf::physics::setAngularVelocity( *body, dq, over );
			m.run.settled = false;
			return;
		}
		uf::physics::setVelocity( *body, {} );
		uf::physics::setAngularVelocity( *body, pod::Vector3f{} );
		m.run.settled = true; m.run.settling = 0;
	}
	// there at once: its transform put there, its body there and still (what it is told in the same tick moves it from there)
	void snap( uf::Object& self, Metadata& m ) {
		::put( self, m );
		if ( auto* body = ::bodyOf( self ) ) {
			body->transform->position = m.run.at + m.offset;
			body->transform->orientation = m.run.facing;
			uf::physics::setVelocity( *body, {} );
			uf::physics::setAngularVelocity( *body, pod::Vector3f{} );
		}
		m.run.settled = true; m.run.settling = 0;
	}

	// its sounds as it starts and stops moving
	void sounded( uf::Object& self, Metadata& m ) {
		const bool moves = ::going( m );
		if ( moves == m.run.sounding ) return;
		m.run.sounding = moves;
		const auto once = [&]( const uf::stl::string& ref ) { if ( !ref.empty() ) uf::sound::play( self, ref, { .loop = false, .spatial = true, .unique = true } ); };
		if ( moves ) {
			once( m.sounds.start );
			if ( !m.sounds.move.empty() ) m.run.sound = uf::sound::play( self, m.sounds.move, { .loop = true, .spatial = true, .unique = true } );
		} else {
			if ( !m.run.sound.empty() ) uf::sound::stop( self, m.run.sound );
			m.run.sound.clear();
			once( m.sounds.stop );
		}
	}

	// the point `distance` on along its path the way it goes (past its end: straight on along its last stretch; the end of the line is not looked at)
	bool ahead( uf::Object& self, Metadata& m, float distance, pod::Vector3f& out ) {
		pod::Vector3f at = m.run.at;
		uf::Object* node = ::to( self, m );
		uf::Object* last = ::from( self, m );
		for ( int i = 0; i < 64 && node; ++i ) {
			const auto place = ::placeOf( *node );
			const auto d = place - at;
			const float length = uf::vector::norm( d );
			if ( length >= distance && length > 0.0f ) { out = at + d / length * distance; return true; }
			distance -= length;
			at = place;
			auto* after = Node::nextOf( *node, ::way( m ) );
			if ( !after ) {
				const auto back = last ? place - ::placeOf( *last ) : pod::Vector3f{};
				const float n = uf::vector::norm( back );
				if ( n <= 0.0f ) return false;
				out = at + back / n * distance;
				return true;
			}
			last = node;
			node = after;
		}
		return false;
	}
	// how far it is along from one node to the next (0 .. 1)
	float along( uf::Object& self, Metadata& m ) {
		auto* a = ::from( self, m );
		auto* b = ::to( self, m );
		if ( !a || !b ) return 1.0f;
		const float span = uf::vector::norm( ::placeOf( *b ) - ::placeOf( *a ) );
		return span > 0.0f ? std::min( 1.0f, uf::vector::norm( m.run.at - ::placeOf( *a ) ) / span ) : 1.0f;
	}
	// turned to face along its track (as Source does each tick: at once), leaning into a turn of more than 5 degrees a second up to `bank`
	void face( uf::Object& self, Metadata& m, float dt ) {
		if ( m.mode != Mode::TRACK || m.fixed || m.facing == Facing::NONE ) return;
		pod::Vector2f angles;
		if ( m.facing == Facing::BLEND || m.facing == Facing::EASED ) {
			auto* a = ::from( self, m );
			if ( !a ) return;
			auto* b = ::to( self, m );
			auto first = ext::PathFollowerBehavior::anglesOf( Node::wayOf( *a, ::way( m ) ) ), second = b ? ext::PathFollowerBehavior::anglesOf( Node::wayOf( *b, ::way( m ) ) ) : first;
			if ( !m.pitch ) first.x = second.x = 0.0f;
			float t = b ? ::along( self, m ) : 0.0f;
			if ( m.facing == Facing::EASED ) t = ::smooth( t );
			const auto q = uf::quaternion::slerp( ext::PathFollowerBehavior::turnOf( first.x, first.y ), ext::PathFollowerBehavior::turnOf( second.x, second.y ), t );
			angles = ext::PathFollowerBehavior::anglesOf( uf::quaternion::rotate( q, pod::Vector3f{ 0, 0, 1 } ) );
		} else {
			pod::Vector3f front;
			if ( !::ahead( self, m, m.wheels, front ) ) return;
			const auto way = ( front - m.run.at ) * m.run.dir;
			if ( way.x == 0.0f && way.z == 0.0f ) return;
			angles = ext::PathFollowerBehavior::anglesOf( way );
		}
		if ( !m.pitch ) angles.x = 0.0f;
		// (more than 5 degrees a second either way: toward `bank` that way at twice it a second; else upright four times as fast)
		if ( m.bank != 0.0f && dt > 0.0f && m.run.turned ) {
			const float turning = ( std::fmod( std::fmod( angles.y - m.run.lastYaw + 180.0f, 360.0f ) + 360.0f, 360.0f ) - 180.0f ) / dt;
			const auto toward = [&]( float target, float rate ) { return std::clamp( target - m.run.roll, -rate, rate ); };
			const float bank = std::abs( m.bank );
			if ( turning < -5.0f ) m.run.roll += toward( -m.bank, 2.0f * bank ) * dt;
			else if ( turning > 5.0f ) m.run.roll += toward( m.bank, 2.0f * bank ) * dt;
			else m.run.roll += 4.0f * toward( 0.0f, 4.0f * bank ) * dt;
		}
		m.run.lastYaw = angles.y; m.run.turned = true;
		m.run.facing = ext::PathFollowerBehavior::turnOf( angles.x, angles.y, m.run.roll );
	}
	// facing along its track from where it is put (a point `wheels` on), or as a node says
	void faceOn( uf::Object& self, Metadata& m, uf::Object& node, bool placed ) {
		if ( m.mode != Mode::TRACK || m.fixed ) return;
		pod::Vector2f angles;
		if ( placed ) {
			pod::Vector3f front;
			if ( !::ahead( self, m, m.wheels, front ) ) return;
			const auto way = ( front - m.run.at ) * m.run.dir;
			if ( way.x == 0.0f && way.z == 0.0f ) return;
			angles = ext::PathFollowerBehavior::anglesOf( way );
		} else angles = ext::PathFollowerBehavior::anglesOf( Node::wayOf( node, ::way( m ) ) );
		if ( !m.pitch ) angles.x = 0.0f;
		m.run.roll = 0.0f; m.run.turned = false;
		m.run.facing = ext::PathFollowerBehavior::turnOf( angles.x, angles.y, 0.0f );
	}

	// a lift's or a corner's leg from where it is: the speed of the node it leaves, else of the one before where it goes, else what it had
	float leg( uf::Object& self, Metadata& m ) {
		if ( auto* a = ::from( self, m ); a && ::of( *a ).speed > 0.0f ) return ::of( *a ).speed;
		if ( auto* b = ::to( self, m ) ) if ( auto* before = Node::previousOf( *b ); before && ::of( *before ).speed > 0.0f ) return ::of( *before ).speed;
		return m.run.speed > 0.0f ? m.run.speed : m.max;
	}
	// waiting at a node: until it is told to go on, or for a while (a Start it sends itself, with a generation: one made stale is dropped)
	void hold( uf::Object& self, Metadata& m, float seconds ) {
		++m.run.generation;
		m.run.until = -1.0;
		m.run.waiting = seconds > 0.0f ? Waiting::TIMED : Waiting::TOLD;
		if ( seconds <= 0.0f ) return;
		uf::io::Message back;
		back.input = "Start";
		back.parameter = uf::io::Parameter::of( (int32_t) m.run.generation );
		back.caller = self.getUid();
		m.run.until = ::now( self ) + seconds;
		uf::io::input( self, back, seconds );
	}

	// put on a node: its OnTeleport (the follower the activator)
	void teleported( uf::Object& self, Metadata& m, uf::Object& node ) {
		m.run.at = ::placeOf( node );
		::from( self, m, &node );
		::to( self, m, ::onward( node, ::way( m ) ) );
		::faceOn( self, m, node, false );
		::snap( self, m );
		uf::io::fire( node, "OnTeleport", {}, self.getUid() );
	}
	// at a node: its OnPass; then as the follower is (a train takes the node's speed where it is not driven, and the end of the line stops it; one that waits
	// at its corners waits there; a lift's next leg is pointed at). How deep it goes (teleports on teleports) is bounded
	void arrive( uf::Object& self, Metadata& m, uf::Object& node, int depth = 0 ) {
		auto& n = ::of( node );
		m.run.at = ::placeOf( node );
		::from( self, m, &node );
		uf::io::fire( node, "OnPass", {}, self.getUid() );
		if ( m.mode == Mode::TRACK ) {
			if ( n.stopControl && m.driven ) { m.driven = false; m.run.altered = true; }
			if ( !m.driven && n.speed > 0.0f ) ext::PathFollowerBehavior::setSpeed( self, n.speed );
			auto* next = Node::nextOf( node, ::way( m ) );
			if ( next && ::of( *next ).teleport && depth < 8 ) { ::teleported( self, m, *next ); next = ::to( self, m ); }
			if ( !next || ::of( *next ).disabled ) { ::to( self, m, nullptr ); m.run.old = m.run.speed; m.run.speed = 0.0f; m.run.accelerating = false; }
			else ::to( self, m, next );
			return;
		}
		auto* next = ::onward( node, 1 );
		::to( self, m, next );
		if ( m.mode == Mode::ELEVATOR && next ) ::repoint( self, m, next ); // (at the end of its path: still pointed where it is)
		if ( n.stop || n.wait < 0.0f || !next ) { ::hold( self, m, 0.0f ); return; }
		if ( n.wait > 0.0f ) { ::hold( self, m, n.wait ); return; }
		m.run.speed = ::leg( self, m );
		// (to a corner that is teleported to: there at once, and at it)
		if ( ::of( *next ).teleport && depth < 8 ) {
			m.run.at = ::placeOf( *next );
			::snap( self, m );
			uf::io::fire( *next, "OnTeleport", {}, self.getUid() );
			::arrive( self, m, *next, depth + 1 );
		}
	}

	// turned back: the nodes it is between swapped (at a node: on from it the other way)
	void reverse( uf::Object& self, Metadata& m ) {
		m.run.dir = -m.run.dir;
		m.run.turned = false;
		auto* a = ::from( self, m );
		auto* b = ::to( self, m );
		::from( self, m, b );
		::to( self, m, a );
		if ( a && uf::vector::norm( ::placeOf( *a ) - m.run.at ) < THERE ) { ::from( self, m, a ); ::to( self, m, ::onward( *a, ::way( m ) ) ); }
		else if ( !a && b && uf::vector::norm( ::placeOf( *b ) - m.run.at ) < THERE ) { ::from( self, m, b ); ::to( self, m, ::onward( *b, ::way( m ) ) ); }
		m.run.altered = true;
	}
	// to a speed in its time (accel, decel); none: at once
	void accelerate( uf::Object& self, Metadata& m, float desired ) {
		const float rate = desired > m.run.speed ? m.accel : m.decel;
		if ( rate <= 0.0f ) { ext::PathFollowerBehavior::setSpeed( self, desired ); return; }
		if ( m.run.speed == 0.0f && desired > 0.0f ) { ext::PathFollowerBehavior::setSpeed( self, std::min( desired, rate * uf::time::simulation::delta ) ); }
		m.run.unmodified = desired;
		m.run.desired = desired * ( m.run.dir > 0.0f ? m.run.modifier : 1.0f );
		m.run.accelerating = true;
		self.wake();
	}

	void changed( uf::Entity& entity, const uf::property::Property& ) { entity.wake(); }
	static uf::StaticInitialization followerProperties( []{ uf::property::bind<ext::PathFollowerBehavior::Metadata>( ::changed ); } );
}

pod::Quaternion<> ext::PathFollowerBehavior::turnOf( float pitch, float yaw, float roll ) {
	return uf::quaternion::multiply( uf::quaternion::multiply( uf::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, -yaw * RAD ), uf::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, pitch * RAD ) ), uf::quaternion::axisAngle( pod::Vector3f{ 0, 0, 1 }, -roll * RAD ) );
}
pod::Vector2f ext::PathFollowerBehavior::anglesOf( const pod::Vector3f& face ) {
	return { std::atan2( -face.y, std::sqrt( face.x * face.x + face.z * face.z ) ) / RAD, std::atan2( -face.x, face.z ) / RAD };
}
bool ext::PathFollowerBehavior::moving( uf::Object& self ) { return ::going( this->getComponent<Metadata>() ); }

bool ext::PathFollowerBehavior::place( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	if ( m.run.placed ) return true;
	auto* first = ::found( self, m.first );
	if ( !first ) return false;
	m.run.placed = true;
	if ( m.mode == Mode::ELEVATOR ) {
		// (where it is: at its first node, or on its way to where its link points)
		m.run.at = uf::transform::flatten( this->getComponent<pod::Transform<>>() ).position - m.offset;
		::from( self, m, uf::vector::norm( ::placeOf( *first ) - m.run.at ) < NEAR ? first : nullptr );
		auto* next = ::targeted( self, m );
		::to( self, m, next ? next : ::onward( *first, 1 ) );
		if ( m.run.waiting == Waiting::NONE ) { m.run.waiting = Waiting::TOLD; go( self ); }
		return true;
	}
	// put on it (a train facing along its track), its center where it says
	m.run.at = ::placeOf( *first );
	::from( self, m, first );
	::to( self, m, ::onward( *first, m.mode == Mode::TRACK ? ::way( m ) : 1 ) );
	::faceOn( self, m, *first, true );
	::snap( self, m );
	m.run.altered = true;
	if ( m.mode == Mode::TRACK ) {
		// (as it comes to it: its OnPass, its speed where it is not driven)
		auto& n = ::of( *first );
		uf::io::fire( *first, "OnPass", {}, self.getUid() );
		if ( n.stopControl ) m.driven = false;
		if ( !m.driven && n.speed > 0.0f ) setSpeed( self, n.speed );
	} else if ( m.run.waiting == Waiting::NONE ) m.run.speed = ::leg( self, m );
	self.wake();
	return true;
}
void ext::PathFollowerBehavior::setSpeed( uf::Object& self, float speed ) {
	auto& m = this->getComponent<Metadata>();
	place( self );
	speed = std::abs( speed );
	m.run.accelerating = false;
	m.run.altered = true;
	if ( m.mode != Mode::TRACK ) { m.run.speed = speed; self.wake(); return; } // (a corner's or a lift's: its legs')
	const float was = m.run.speed;
	m.run.unmodified = speed;
	m.run.speed = speed * ( m.run.dir > 0.0f ? m.run.modifier : 1.0f );
	if ( was == 0.0f && m.run.speed > 0.0f ) {
		uf::io::fire( self, "OnStart", {}, self.getUid() );
		// (stopped at the end of the line: on from there, if the way on is open now)
		if ( !::to( self, m ) ) if ( auto* a = ::from( self, m ) ) ::to( self, m, ::onward( *a, ::way( m ) ) );
	} else if ( was > 0.0f && m.run.speed == 0.0f ) m.run.old = 0.0f; // (as Source's Stop after its speed is 0: a Resume then does nothing)
	self.wake();
}
void ext::PathFollowerBehavior::teleport( uf::Object& self, uf::Object& node ) {
	auto& m = this->getComponent<Metadata>();
	place( self );
	::teleported( self, m, node );
	m.run.altered = true;
	self.wake();
}
void ext::PathFollowerBehavior::go( uf::Object& self, size_t activator ) {
	auto& m = this->getComponent<Metadata>();
	if ( !place( self ) ) return;
	if ( m.mode == Mode::TRACK ) { if ( m.run.speed == 0.0f ) setSpeed( self, m.max ); return; }
	if ( m.run.waiting == Waiting::NONE && ::going( m ) ) return;
	// (a lift at its next node: the leg after it)
	if ( m.mode == Mode::ELEVATOR ) {
		auto* b = ::to( self, m );
		if ( b && uf::vector::norm( ::placeOf( *b ) - m.run.at ) < NEAR ) {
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
	uf::io::fire( self, "OnStart", {}, activator ? activator : self.getUid() );
	self.wake();
}
void ext::PathFollowerBehavior::advance( uf::Object& self, float dt ) {
	auto& m = this->getComponent<Metadata>();
	auto& run = m.run;
	if ( !run.placed ) return;
	// to the speed it was told to get to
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
		// its speed from its nodes' (blended from the last's to the next's, eased)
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
			if ( !b ) { run.old = run.speed; run.speed = 0.0f; break; } // (where it went is gone)
			const auto d = ::placeOf( *b ) - run.at;
			const float length = uf::vector::norm( d );
			if ( length > left ) { run.at += d / length * left; left = 0.0f; break; }
			left -= length;
			::arrive( self, m, *b );
		}
		::face( self, m, dt );
		run.altered = true;
		if ( auto* a = ::from( self, m ) ) uf::io::fire( self, "OnNextPoint", {}, a->getUid() );
	}
	::pose( self, m, dt );
	::sounded( self, m );
}

void ext::PathFollowerBehavior::initialize( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	uf::description::load( self, m );
	UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( m );
	uf::io::attach( self );

	auto& run = m.run;
	run.facing = uf::transform::flatten( this->getComponent<pod::Transform<>>() ).orientation;
	run.at = uf::transform::flatten( this->getComponent<pod::Transform<>>() ).position - m.offset;
	run.dir = m.speed < 0.0f ? -1.0f : 1.0f;
	run.speed = run.unmodified = std::abs( m.speed );
	// (a corner's or a lift's: still until it is told, unless it goes from the start)
	if ( m.mode != Mode::TRACK ) {
		run.waiting = run.speed > 0.0f ? Waiting::NONE : Waiting::TOLD;
		if ( run.speed <= 0.0f ) run.speed = m.max;
	}

	// what it takes and gives (uf::io); its first node is found at its scene's start, when all of it is there
	const auto in = [&]( const char* name, Kind kind, const char* description, uf::io::Handler handler ) { uf::io::declare( self, uf::io::Input{ name, kind, description, handler } ); };
	const auto meta = []( uf::Entity& e ) -> Metadata& { return e.getComponent<Metadata>(); };
	const auto by = []( const uf::io::Message& msg ) { return msg.activator ? msg.activator : msg.caller; };
	const auto stop = [=]( uf::Entity& e ) {
		auto& self = e.as<uf::Object>();
		auto& m = meta( e );
		place( self );
		if ( m.mode == Mode::TRACK ) { m.run.old = m.run.speed; m.run.speed = 0.0f; m.run.accelerating = false; }
		else ::hold( self, m, 0.0f );
		m.run.altered = true;
		::sounded( self, m );
		e.wake();
	};
	const auto start = [=]( uf::Entity& e, const uf::io::Message& msg ) {
		auto& m = meta( e );
		// (its wait's end: one of a wait since is dropped)
		if ( msg.caller == e.getUid() && msg.parameter.kind == Kind::INT ) { if ( (uint32_t) msg.parameter.integer == m.run.generation && m.run.waiting == Waiting::TIMED ) go( e.as<uf::Object>() ); return; }
		if ( m.mode == Mode::TRACK ) setSpeed( e.as<uf::Object>(), m.max );
		else if ( m.run.waiting == Waiting::TOLD ) go( e.as<uf::Object>(), by( msg ) ); // (not during a wait at a corner, as Source's)
	};
	in( "Start", Kind::NONE, "it goes (a train at its most; one that waits at a node, on from it)", start );
	in( "Stop", Kind::NONE, "it stops where it is", [=]( uf::Entity& e, const uf::io::Message& ) { stop( e ); } );
	in( "Toggle", Kind::NONE, "it stops if it goes, else goes", [=]( uf::Entity& e, const uf::io::Message& msg ) {
		auto& m = meta( e );
		place( e.as<uf::Object>() );
		if ( m.mode == Mode::TRACK ) setSpeed( e.as<uf::Object>(), m.run.speed == 0.0f ? m.max : 0.0f );
		else if ( m.run.waiting == Waiting::TOLD ) go( e.as<uf::Object>(), by( msg ) ); else stop( e );
	} );
	if ( m.mode == Mode::TRACK ) {
		const auto told = [=]( uf::Entity& e, float value, bool accelerated ) {
			auto& self = e.as<uf::Object>();
			auto& m = meta( e );
			place( self );
			if ( ( value >= 0.0f ) != ( m.run.dir > 0.0f ) ) ::reverse( self, m );
			const float speed = std::clamp( std::abs( value ), 0.0f, 1.0f ) * m.max;
			if ( accelerated ) ::accelerate( self, m, speed ); else setSpeed( self, speed );
		};
		in( "Resume", Kind::NONE, "it goes on at the speed it was stopped at", [=]( uf::Entity& e, const uf::io::Message& ) { auto& m = meta( e ); place( e.as<uf::Object>() ); if ( m.run.old > 0.0f ) setSpeed( e.as<uf::Object>(), m.run.old ); } );
		in( "Reverse", Kind::NONE, "it goes the other way", [=]( uf::Entity& e, const uf::io::Message& ) { auto& self = e.as<uf::Object>(); auto& m = meta( e ); place( self ); ::reverse( self, m ); setSpeed( self, m.run.speed > 0.0f ? m.run.unmodified : 0.0f ); } );
		in( "StartForward", Kind::NONE, "it goes along its path at its most", [=]( uf::Entity& e, const uf::io::Message& ) { told( e, 1.0f, false ); } );
		in( "StartBackward", Kind::NONE, "it goes back along its path at its most", [=]( uf::Entity& e, const uf::io::Message& ) { told( e, -1.0f, false ); } );
		in( "SetSpeed", Kind::FLOAT, "its speed, a share of its most", [=]( uf::Entity& e, const uf::io::Message& msg ) { setSpeed( e.as<uf::Object>(), std::clamp( msg.parameter.number, 0.0f, 1.0f ) * meta( e ).max ); } );
		in( "SetSpeedReal", Kind::FLOAT, "its speed, in its units a second (its most at most)", [=]( uf::Entity& e, const uf::io::Message& msg ) { auto& m = meta( e ); setSpeed( e.as<uf::Object>(), std::clamp( msg.parameter.number * m.units, 0.0f, m.max ) ); } );
		in( "SetSpeedDir", Kind::FLOAT, "its speed, a share of its most (less than 0: back along its path)", [=]( uf::Entity& e, const uf::io::Message& msg ) { told( e, msg.parameter.number, false ); } );
		in( "SetSpeedDirAccel", Kind::FLOAT, "as SetSpeedDir, getting there at its accel or decel", [=]( uf::Entity& e, const uf::io::Message& msg ) { told( e, msg.parameter.number, true ); } );
		in( "SetSpeedForwardModifier", Kind::FLOAT, "its speed forward is this share of what it is told", [=]( uf::Entity& e, const uf::io::Message& msg ) {
			auto& self = e.as<uf::Object>();
			auto& m = meta( e );
			m.run.modifier = std::clamp( std::abs( msg.parameter.number ), 0.0f, 1.0f );
			::accelerate( self, m, m.run.unmodified );
		} );
		in( "TeleportToPathTrack", Kind::STRING, "it is put on the node this names", [=]( uf::Entity& e, const uf::io::Message& msg ) { if ( auto* node = ::found( e.as<uf::Object>(), msg.parameter.text ) ) teleport( e.as<uf::Object>(), *node ); } );
	}
	// (Dark's: what its links send it; a lift goes its next leg)
	if ( !uf::description::said( self, "io.signals" ).empty() ) {
		in( "TurnOn", Kind::NONE, "it goes (a lift: its next leg)", [=]( uf::Entity& e, const uf::io::Message& msg ) { go( e.as<uf::Object>(), by( msg ) ); } );
		in( "TurnOff", Kind::NONE, "a lift goes its next leg; else it stops", [=]( uf::Entity& e, const uf::io::Message& msg ) { if ( meta( e ).mode == Mode::ELEVATOR ) go( e.as<uf::Object>(), by( msg ) ); else stop( e ); } );
	}
	for ( const auto& [ name, description ] : std::initializer_list<std::pair<const char*, const char*>>{
		{ "OnStart", "it starts to move" }, { "OnNextPoint", "it moves (each tick it does; the node it last passed is the activator)" },
	} ) uf::io::declare( self, uf::io::Output{ name, Kind::NONE, description } );
	if ( !m.run.placed ) uf::io::atStart( self, []( uf::Entity& e ) { place( e.as<uf::Object>() ); } );
}
void ext::PathFollowerBehavior::tick( uf::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& m = this->getComponent<Metadata>();
	advance( self, uf::time::simulation::delta );
	if ( !::going( m ) && !m.run.accelerating && m.run.settled ) this->sleepAt( uf::scene::SLEEP_MOVER, token ); // (asleep until it is told something; an entity is not a Mover too)
}
static uf::StaticInitialization PathFollowerBehaviorSleeper( []{ uf::scene::registerSleeper( &ext::PathFollowerBehavior::tick, uf::scene::SLEEP_MOVER ); } );
void ext::PathFollowerBehavior::render( uf::Object& self ) {}
void ext::PathFollowerBehavior::destroy( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	if ( !m.run.sound.empty() ) uf::sound::stop( self, m.run.sound );
}
#undef this

const uf::property::Table& ext::PathFollowerBehavior::Metadata::properties() {
	using Self = ext::PathFollowerBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "follower", {
		UF_PROPERTY( mode, "follower.mode", "track, corners (waits there), elevator (leg by leg)" ).named( { { "track", 0 }, { "corners", 1 }, { "elevator", 2 } } ),
		UF_PROPERTY( first, "follower.first", "first node (name or ID)" ),
		UF_PROPERTY( target, "follower.target", "link relation to the next stop" ),
		UF_PROPERTY( speed, "follower.speed", "start speed, m/s (sign = way; 0 = still)" ),
		UF_PROPERTY( max, "follower.max", "max speed, m/s" ).min( 0 ),
		UF_PROPERTY( offset, "follower.offset", "offset from the path, metres, world axes" ),
		UF_PROPERTY( wheels, "follower.wheels", "look-ahead for facing, metres" ).min( 0 ),
		UF_PROPERTY( facing, "follower.facing", "facing: ahead, blend, eased; none = as placed" ).named( { { "none", 0 }, { "ahead", 1 }, { "blend", 2 }, { "eased", 3 } } ),
		UF_PROPERTY( pitch, "follower.pitch", "pitch too" ),
		UF_PROPERTY( fixed, "follower.fixed", "never turns" ),
		UF_PROPERTY( driven, "follower.driven", "speed by input (else nodes')" ),
		UF_PROPERTY( blend, "follower.blend", "node speed blending" ).named( { { "none", 0 }, { "linear", 1 }, { "eased", 2 } } ),
		UF_PROPERTY( bank, "follower.bank", "bank in turns, degrees" ),
		UF_PROPERTY( accel, "follower.accel", "acceleration, m/s^2; 0 = instant" ).min( 0 ),
		UF_PROPERTY( decel, "follower.decel", "deceleration, m/s^2; 0 = instant" ).min( 0 ),
		UF_PROPERTY( units, "follower.units", "metres per SetSpeedReal unit" ).min( 0 ),
		UF_PROPERTY( sounds.move, "follower.sounds.move", "looped move sound (file, script:, schema:, tags:)" ),
		UF_PROPERTY( sounds.start, "follower.sounds.start", "start sound" ),
		UF_PROPERTY( sounds.stop, "follower.sounds.stop", "stop sound" ),
	} );
	return table;
}
// what a record keeps (uf/engine/record/entity.h): nothing until it is put on its path or told something; else the nodes it is between (by what names
// them), the point it is at, the way it faces, its speeds, what it waits for and how long, whether it is driven (where it is is its entity's)
void ext::PathFollowerBehavior::Metadata::pack( uf::Object& self, uf::record::Writer& writer ) {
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
void ext::PathFollowerBehavior::Metadata::unpack( uf::Object& self, uf::record::Reader& reader ) {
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
	// (its nodes found by what named them, when they are wanted: they may be made after it)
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
