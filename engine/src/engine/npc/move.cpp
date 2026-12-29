#include <limen/engine/npc/behavior.h>
#include <limen/engine/motor/motor.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/narrowphase/ray.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/time/time.h>
#include "../nav/behavior.h"

#include <algorithm>
#include <cmath>

// an NPC going where it is sent: its way over the scene's navigation, its body simulated as the player's (limen::motor) or moved along the way,
// turned to where it goes, its activity played as it goes and stands
namespace {
	using State = limen::NpcBehavior::State;
	using Going = limen::npc::Going;
	constexpr double REPLAN = 1.0; // seconds a way is kept for a goal that moved a little
	constexpr double CHECK = 1.5; // seconds over which it is to get a quarter of its walk on, or it stalled
	double now() { return limen::time::simulation::current; }
	pod::Vector3f placeOf( limen::Object& self ) { return limen::transform::flatten( self.getComponent<pod::Transform<>>() ).position; }
	float across( const pod::Vector3f& v ) { return std::sqrt( v.x * v.x + v.z * v.z ); }
	// its body where the physics moves it (one with mass), else none
	pod::PhysicsBody* simulated( limen::Object& self ) {
		if ( !self.hasComponent<pod::PhysicsBody>() ) return nullptr;
		auto& body = self.getComponent<pod::PhysicsBody>();
		return body.world && body.inverseMass > 0.0f ? &body : nullptr;
	}
	// its way there: over the navigation where there is one (none reaching it: false), else straight on
	bool plan( limen::Object& self, State& m ) {
		auto& go = m.run.move;
		go.path = {};
		go.next = 0;
		go.planned = ::now();
		limen::nav::Path path;
		if ( limen::NavBehavior::available() ) {
			if ( !limen::NavBehavior::route( ::placeOf( self ), go.goal, path ) || path.steps.empty() ) return false;
			// (as near as the navigation goes: near enough where it ends within a step of the goal)
			if ( !path.complete && ::across( path.steps.back().at - go.goal ) > go.within + m.move.arrive ) return false;
		}
		if ( path.steps.empty() || ::across( path.steps.back().at - go.goal ) > 0.05f ) path.steps.emplace_back( limen::nav::Step{ go.goal } );
		go.path = std::move( path );
		return true;
	}
	// its front, world space: its model's forward turned by its aim's rest (a Dark model faces its +x)
	pod::Vector3f frontOf( limen::Object& self, const State& m ) {
		const auto& orientation = limen::transform::flatten( self.getComponent<pod::Transform<>>() ).orientation;
		return limen::quaternion::rotate( orientation, limen::NpcBehavior::directionOf( { m.aim.rest.x, 0.0f } ) );
	}
	// its body turned about the world's up toward `way`, at most `most` radians
	void turnToward( limen::Object& self, const State& m, const pod::Vector3f& way, float most ) {
		const auto front = ::frontOf( self, m );
		if ( ::across( front ) < 1.0e-4f || ::across( way ) < 1.0e-4f ) return;
		const float angle = std::atan2( front.z * way.x - front.x * way.z, front.x * way.x + front.z * way.z );
		const float by = std::clamp( angle, -most, most );
		if ( std::fabs( by ) < 1.0e-5f ) return;
		if ( auto* body = ::simulated( self ) ) limen::physics::applyRotation( *body, pod::Vector3f{ 0, 1, 0 }, by );
		else limen::transform::rotate( self.getComponent<pod::Transform<>>(), pod::Vector3f{ 0, 1, 0 }, by );
	}
	// a way past what is in its way (a prop on the way the navigation does not know of, a corner cut): its wish where its body swept that way
	// is clear for `reach` m (what it meets ground, or no higher than a step over its feet: it steps up onto it), else the nearest turn of it,
	// either side, that is. (Swept where it stands, not from a step up: a tall one would meet the lintel of a door it walks under)
	pod::Vector3f steer( const pod::PhysicsBody& body, const pod::Vector3f& wish, float reach, float step, float ground, uint32_t mask ) {
		if ( !body.world ) return wish;
		const float foot = body.bounds.min.y;
		const auto clear = [&]( const pod::Vector3f& way ) {
			const auto met = limen::physics::sweep( body, {}, way * reach, *body.world, mask, 0.01f );
			return !met.hit || met.contact.normal.y >= ground || met.contact.point.y <= foot + step;
		};
		if ( clear( wish ) ) return wish;
		for ( const float degrees : { 25.0f, 50.0f, 75.0f, 100.0f } ) for ( const float side : { 1.0f, -1.0f } ) {
			const float a = side * degrees * 0.0174532925f, c = std::cos( a ), s = std::sin( a );
			const pod::Vector3f way = { wish.x * c + wish.z * s, 0.0f, -wish.x * s + wish.z * c };
			if ( clear( way ) ) return way;
		}
		return wish;
	}
	// its feet on the floor under a place: the navigation's, else what a ray down meets
	bool floorUnder( limen::Object& self, const pod::Vector3f& at, float& y ) {
		if ( limen::NavBehavior::floorAt( at, 0.6f, 1.5f, y ) ) return true;
		const auto* body = self.hasComponent<pod::PhysicsBody>() ? &self.getComponent<pod::PhysicsBody>() : nullptr;
		pod::Ray ray; ray.origin = at + pod::Vector3f{ 0, 0.6f, 0 }; ray.direction = { 0, -1, 0 };
		const auto hit = limen::physics::rayCast( ray, limen::physics::getWorld(), body, 2.1f, (uint32_t) pod::Collider::CATEGORY_STATIC | (uint32_t) pod::Collider::CATEGORY_CLIP );
		if ( !hit.hit ) return false;
		y = ray.origin.y - hit.contact.penetration;
		return true;
	}
}

limen::npc::Going limen::npc::moveTo( limen::Object& npc, const pod::Vector3f& at, bool run, float within ) {
	if ( !npc.hasComponent<State>() || npc.getComponent<State>().move.motor == "none" ) return Going::NO_WAY;
	auto& m = npc.getComponent<State>();
	auto& go = m.run.move;
	go.running = run;
	go.within = std::max( within, m.move.arrive );
	const auto here = ::placeOf( npc );
	if ( ::across( at - here ) <= go.within && std::fabs( at.y - here.y ) < 2.0f ) {
		go.status = Going::ARRIVED;
		go.path = {};
		return go.status;
	}
	const bool same = ::across( at - go.goal ) < std::max( 0.5f, 0.1f * ::across( at - here ) );
	// (one it got stuck on or found no way to stays so, until it is sent elsewhere)
	if ( same && ( go.status == Going::STUCK || go.status == Going::NO_WAY ) ) return go.status;
	// a goal near the one it goes to (one it chases, moving a little): its way kept a while, its end moved
	if ( go.status == Going::GOING && same && ::now() - go.planned < REPLAN ) {
		go.goal = at;
		if ( !go.path.steps.empty() ) go.path.steps.back().at = at;
		return go.status;
	}
	go.goal = at;
	if ( !::plan( npc, m ) ) { go.status = Going::NO_WAY; return go.status; }
	if ( go.status != Going::GOING ) { go.checked = ::now(); go.checkedAt = here; go.stalls = 0; }
	go.status = Going::GOING;
	npc.wake();
	return go.status;
}
void limen::npc::halt( limen::Object& npc ) {
	if ( !npc.hasComponent<State>() ) return;
	auto& go = npc.getComponent<State>().run.move;
	// (stood still, what it failed at may be tried again)
	if ( go.status != Going::ARRIVED ) go.status = Going::STILL;
	go.path = {};
	npc.wake();
}
limen::npc::Going limen::npc::going( limen::Object& npc ) { return npc.hasComponent<State>() ? npc.getComponent<State>().run.move.status : Going::STILL; }

void limen::NpcBehavior::locomote( limen::Object& self, float dt ) {
	auto& m = self.getComponent<State>();
	auto& go = m.run.move;
	// (one that goes nowhere, or was never sent anywhere: nothing of it)
	if ( m.move.motor == "none" || ( go.status == Going::STILL && go.playing.empty() ) ) return;
	auto& transform = self.getComponent<pod::Transform<>>();
	auto* body = m.move.motor == "path" ? nullptr : ::simulated( self );
	const auto here = ::placeOf( self );
	pod::Vector3f wish = {};
	float speed = 0.0f, left = 0.0f;
	if ( go.status == Going::GOING ) {
		// past the steps it has reached; the last one within its `within`
		while ( go.next < go.path.steps.size() ) {
			const bool last = go.next + 1 == go.path.steps.size();
			if ( ::across( go.path.steps[go.next].at - here ) > ( last ? go.within : m.move.arrive ) ) break;
			++go.next;
		}
		if ( go.next >= go.path.steps.size() ) go.status = Going::ARRIVED;
		else {
			pod::Vector3f to = go.path.steps[go.next].at - here; to.y = 0.0f;
			left = limen::vector::norm( to );
			wish = to / left;
			speed = go.running ? m.move.run : m.move.walk;
			// (into its last step no faster than it can stop in)
			if ( go.next + 1 == go.path.steps.size() && m.move.accel > 0.0f ) speed = std::min( speed, std::sqrt( 2.0f * m.move.accel * std::max( 0.0f, left - go.within * 0.5f ) ) + 0.2f );
		}
		// stalled: under a quarter of its walk got over a while; its way planned again, then it gives up
		if ( go.status == Going::GOING && ::now() - go.checked >= CHECK ) {
			const float got = ::across( here - go.checkedAt );
			go.checked = ::now(); go.checkedAt = here;
			if ( got >= 0.25f * m.move.walk * (float) CHECK ) go.stalls = 0;
			else if ( ++go.stalls >= 2 ) go.status = Going::STUCK;
			else if ( !::plan( self, m ) ) go.status = Going::NO_WAY;
		}
		if ( go.status != Going::GOING ) { wish = {}; speed = 0.0f; go.path = {}; }
	}
	// its body: simulated (round what is in its way, its velocity toward its walk, over steps by limen::motor), else along its way with its feet
	// on the floor
	if ( body && speed > 0.0f ) wish = ::steer( *body, wish, 0.6f, m.move.step, limen::physics::settings.groundedThreshold, (uint32_t) body->collider.mask & ~(uint32_t) pod::Collider::CATEGORY_TRIGGER );
	if ( body ) {
		pod::Vector3f v = body->velocity;
		const pod::Vector3f want = wish * speed, change = { want.x - v.x, 0.0f, want.z - v.z };
		const float most = m.move.accel * dt * ( body->activity.grounded || go.stood ? 1.0f : 0.1f ), size = limen::vector::norm( change );
		v += size > most && size > 0.0f ? change * ( most / size ) : change;
		body->velocity = v;
		limen::motor::Walk walk;
		walk.way = speed > 0.0f ? wish * ( speed * dt + 0.02f ) : pod::Vector3f{};
		walk.stood = go.stood;
		walk.step = m.move.step;
		walk.ground = limen::physics::settings.groundedThreshold;
		// (it steps onto the world alone: a loose prop is pushed or gone round, not climbed)
		walk.mask = (uint32_t) body->collider.mask & ( (uint32_t) pod::Collider::CATEGORY_STATIC | (uint32_t) pod::Collider::CATEGORY_CLIP );
		limen::motor::walk( *body, transform, walk );
		go.stood = body->activity.grounded;
		limen::physics::setVelocity( *body, body->velocity );
	} else if ( speed > 0.0f && dt > 0.0f ) {
		auto at = here + wish * std::min( speed * dt, left );
		float y = 0.0f;
		if ( ::floorUnder( self, at, y ) ) at.y = y;
		transform.position += at - here; // (its own place moved as its world one is: one under a parent moves by as much)
	}
	// turned to where it goes, else to what it aims at (its bones reach only so far off its front)
	if ( m.move.turn > 0.0f && dt > 0.0f ) {
		const float most = m.move.turn * dt * 0.0174532925f;
		if ( ::across( wish ) > 0.0f ) ::turnToward( self, m, wish, most );
		else if ( m.run.aiming == limen::npc::Aim::AT ) ::turnToward( self, m, m.run.aimAt - here, most );
		else if ( m.run.aiming == limen::npc::Aim::ENEMY ) for ( const auto& k : m.run.known ) if ( k.uid == m.run.enemy ) ::turnToward( self, m, ( k.visible ? k.aim : k.at ) - here, most );
	}
	// its activity: going or standing, as it changes (what a task plays while it stands is its own)
	const bool wary = ( m.run.enemy || m.run.alert >= 2 ) && !limen::npc::clipFor( self, m.move.wary ).empty();
	const auto& activity = speed > 0.0f ? ( go.running ? m.move.running : m.move.walking ) : wary ? m.move.wary : m.move.standing;
	if ( activity != go.playing ) {
		go.playing = activity;
		if ( const auto* loop = limen::npc::taskOf( "loop" ) ) ( *loop )( self, limen::npc::Task{ "loop", activity }, true, 0.0f );
	}
}
