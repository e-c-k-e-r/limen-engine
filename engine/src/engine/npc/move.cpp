#include <limen/engine/npc/behavior.h>
#include <limen/engine/object/behavior.h>
#include <limen/engine/animation/animator.h>
#include <limen/engine/motor/motor.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/narrowphase/ray.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/math/quaternion.h>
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
	constexpr float SCAN = 9.75f; // metres along its way it looks for a step it walks to straight (Source's SimplifyPathForward: 32 feet)
	constexpr size_t SAMPLES = 4; // steps it tries (Source's: 4 points)
	constexpr float DIRECT = 30.0f; // metres off a goal it tries to walk straight to, past its scan (its local route)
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
			// (a body kept its width and a little off the corners it goes by: a game's own cells, Dark's, reach the walls)
			const auto* body = m.move.motor == "path" ? nullptr : ::simulated( self );
			// (a flyer's way is the floor's under it; where the floor goes nowhere near, it flies straight there: over a chasm)
			const bool way = limen::NavBehavior::route( ::placeOf( self ) - pod::Vector3f{ 0, m.move.above + m.move.feet, 0 }, go.goal, path, body ? impl::radiusOf( *body ) + 0.05f : 0.0f, body ) && !path.steps.empty();
			// (as near as the navigation goes: near enough where it ends within a step of the goal)
			const bool near = way && ( path.complete || ::across( path.steps.back().at - go.goal ) <= go.within + m.move.arrive );
			if ( !near && m.move.above <= 0.0f ) {
				LIMEN_MSG_DEBUG_IN( Scene, "npc {}: no way from {} {} {} to {} {} {} ({})", self.uid(), ::placeOf( self ).x, ::placeOf( self ).y, ::placeOf( self ).z, go.goal.x, go.goal.y, go.goal.z, !way ? ( path.from < 0 ? "its start is off the navigation" : "its goal is off the navigation" ) : "the navigation goes only part of the way" );
				return false;
			}
			if ( !near ) path = {};
		}
		if ( path.steps.empty() || ::across( path.steps.back().at - go.goal ) > 0.05f ) path.steps.emplace_back( limen::nav::Step{ go.goal } );
		// (a way planned again as it goes starts at the step it is nearest, which may be behind it: one it is past, nearer the next than that
		// step is, is passed by, or it would turn round to it)
		const auto here = ::placeOf( self );
		while ( path.steps.size() >= 2 && ::across( path.steps[1].at - here ) <= ::across( path.steps[1].at - path.steps[0].at ) ) path.steps.erase( path.steps.begin() );
		// (one that walks: straight to the goal where it walks there straight, else to the furthest step within its scan it does, Source's local
		// route and its way simplified forward; not by the node graph's nodes, some behind it, a way planned again as it chases started from)
		if ( const auto* body = m.move.motor == "path" ? nullptr : ::simulated( self ); body && path.steps.size() >= 2 ) {
			const auto feet = here - pod::Vector3f{ 0, m.move.above + m.move.feet, 0 };
			// (the furthest it may go to straight: none past a ladder's foot, none past its scan along the way)
			size_t reach = path.steps.size() - 1;
			const bool ladder = std::any_of( path.steps.begin(), path.steps.end(), []( const limen::nav::Step& step ) { return step.kind != limen::nav::WALK; } );
			float along = ::across( path.steps[0].at - feet );
			for ( size_t i = 1; i < path.steps.size(); ++i ) {
				along += ::across( path.steps[i].at - path.steps[i - 1].at );
				if ( path.steps[i].kind != limen::nav::WALK || along > SCAN ) { reach = i - 1; break; }
			}
			size_t first = 0;
			if ( !ladder && reach + 1 < path.steps.size() && ::across( path.steps.back().at - feet ) <= DIRECT && limen::NavBehavior::walks( *body, feet, path.steps.back().at, m.move.step ) ) first = path.steps.size() - 1;
			for ( size_t i = reach, tries = 0; first == 0 && i >= 1 && tries < SAMPLES; --i, ++tries ) if ( limen::NavBehavior::walks( *body, feet, path.steps[i].at, m.move.step ) ) first = i;
			if ( first > 0 ) path.steps.erase( path.steps.begin(), path.steps.begin() + first );
		}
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
	// one who walks (an NPC, the player) ahead of its body within `reach`, the way it goes; none: NULL
	const pod::PhysicsBody* walkerAhead( const pod::PhysicsBody& body, const pod::Vector3f& way, float reach = 0.3f ) {
		if ( !body.world || limen::vector::norm( way ) < 1.0e-4f ) return nullptr;
		const auto met = limen::physics::sweep( body, {}, limen::vector::normalize( way ) * reach, *body.world, (uint32_t) body.collider.mask, 0.01f );
		return met.hit && met.body && ( (uint32_t) met.body->collider.category & ( (uint32_t) pod::Collider::CATEGORY_NPC | (uint32_t) pod::Collider::CATEGORY_PLAYER ) ) != 0 ? met.body : nullptr;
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
	// (a way planned again to the same goal that finds none now, from between a node graph's nodes: the way it had kept, tried again later)
	auto had = go.status == Going::GOING && same && go.next < go.path.steps.size() ? go.path : limen::nav::Path{};
	const size_t next = go.next;
	if ( !::plan( npc, m ) ) {
		if ( had.steps.empty() ) { go.status = Going::NO_WAY; return go.status; }
		go.path = std::move( had ); go.next = next;
		return go.status;
	}
	if ( go.status != Going::GOING || !same ) { go.reached = go.path.from; go.reroutes = 0; }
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
	if ( m.frozen ) return; // (held where it is)
	auto& transform = self.getComponent<pod::Transform<>>();
	// a clip it plays that moves it (a scene's walk): as far as the clip has moved since the last, in its own way, turned as it turns
	pod::Vector3f carried = {};
	if ( auto& clip = m.run.carried; !clip.clip.empty() ) {
		const float t = (float) ( ::now() - clip.since );
		pod::Vector4f at = {};
		auto* root = limen::npc::animatorOf( self );
		if ( m.run.dead || !root || !limen::animator::motionOf( *root, clip.clip, t, at ) ) clip = {};
		else {
			const pod::Vector4f by = at - clip.at;
			clip.at = at;
			carried = limen::quaternion::rotate( limen::transform::flatten( transform ).orientation, pod::Vector3f{ by.x, by.y, by.z } );
			if ( by.w != 0.0f ) transform.orientation = limen::quaternion::multiply( limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, by.w ), transform.orientation );
			if ( t >= clip.length ) clip = {};
		}
	}
	// (one that goes nowhere, or was never sent anywhere: nothing of it)
	if ( m.move.motor == "none" ) { transform.position += carried; return; }
	if ( go.status == Going::STILL && go.playing.empty() && m.move.above <= 0.0f && m.run.carried.clip.empty() && carried == pod::Vector3f{} ) return;
	auto* body = m.move.motor == "path" ? nullptr : ::simulated( self );
	const auto here = ::placeOf( self );
	pod::Vector3f wish = {};
	float speed = 0.0f, left = 0.0f;
	// the doors in its way, looked for four times a second as it goes (each told again no sooner than the nav agents' 5 s)
	if ( go.status == Going::GOING && m.move.doors > 0.0f && ::now() - go.doorsLooked >= 0.25 ) { go.doorsLooked = ::now(); limen::nav::openDoors( self, here, m.move.doors, 5.0f, go.opened ); }
	if ( go.status == Going::GOING ) {
		// past the steps it has reached; the last one within its `within`
		while ( go.next < go.path.steps.size() ) {
			const bool last = go.next + 1 == go.path.steps.size();
			if ( ::across( go.path.steps[go.next].at - here ) > ( last ? go.within : m.move.arrive ) ) break;
			if ( go.path.steps[go.next].area >= 0 ) go.reached = go.path.steps[go.next].area;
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
			else {
				// (held by the world, not by one who walks: the link it was on, from the area it last reached into the next its way goes into, is
				// not taken again a while, and the way goes round, Source's MarkCurWaypointFailedLink: a rail the game's node graph links across.
				// Round it, a stall it was not: so as far as six times to a goal, a rail after a rail; none round it, the way it had, the link let be)
				int32_t into = -1;
				for ( size_t i = go.next; i < go.path.steps.size() && into < 0; ++i ) if ( go.path.steps[i].area >= 0 && go.path.steps[i].area != go.reached ) into = go.path.steps[i].area;
				const bool world = body && into >= 0 && go.reached >= 0 && go.reroutes < 6 && !::walkerAhead( *body, wish );
				if ( world ) limen::NavBehavior::block( go.reached, into, 10.0f );
				auto had = go.path;
				const size_t next = go.next;
				const bool planned = ::plan( self, m );
				if ( !planned ) {
					if ( world ) limen::NavBehavior::block( go.reached, into, 0.0f );
					go.path = std::move( had ); go.next = next;
				}
				if ( world && planned ) ++go.reroutes;
				else if ( ++go.stalls >= 2 ) { go.status = Going::STUCK; LIMEN_MSG_DEBUG_IN( Scene, "npc {}: stuck at {} {} {} going to {} {} {} ({} m in {} s, twice)", self.uid(), here.x, here.y, here.z, go.goal.x, go.goal.y, go.goal.z, got, CHECK ); }
			}
		}
		if ( go.status != Going::GOING ) { wish = {}; speed = 0.0f; go.path = {}; }
	}
	// its body: simulated (round what is in its way, its velocity toward its walk, over steps by limen::motor), else along its way with its feet
	// on the floor
	// one who stands in its way asked to make way, twice a second (Source's companions: a standing ally within a hull and a half of it,
	// OnObstructionPreSteer); what it may not, it goes round
	if ( body && speed > 0.0f && ::now() - go.asked >= 0.5 ) {
		go.asked = ::now();
		const auto* ahead = ::walkerAhead( *body, wish, 0.6f );
		if ( ahead && ahead->object && ahead->object != &self ) limen::MakeWayBehavior::ask( *ahead->object, self, wish );
	}
	if ( body && speed > 0.0f ) wish = ::steer( *body, wish, 0.6f, m.move.step, limen::physics::settings.groundedThreshold, (uint32_t) body->collider.mask & ~(uint32_t) pod::Collider::CATEGORY_TRIGGER );
	// (the player still in its way, at hand, no way round: it waits, as Source's are blocked by the player, not shoving them; held long, its stall
	// check gives up the way)
	if ( body && speed > 0.0f ) if ( const auto* ahead = ::walkerAhead( *body, wish, 0.1f ); ahead && ( (uint32_t) ahead->collider.category & (uint32_t) pod::Collider::CATEGORY_PLAYER ) ) { speed = 0.0f; wish = {}; }
	if ( body ) {
		// (its feet drag on nothing as it walks, held to its way by its own walk: a stair's nosings its round foot rides held it to a crawl, Source's
		// NPCs step and are not slid; standing, its own friction holds it on a slope)
		if ( self.hasComponent<limen::ObjectBehavior::State>() ) {
			const auto& physics = self.getComponent<limen::ObjectBehavior::State>().physics;
			body->material.staticFriction = speed > 0.0f ? 0.0f : physics.friction;
			body->material.dynamicFriction = speed > 0.0f ? 0.0f : physics.dynamicFriction;
			body->material.frictionCombine = speed > 0.0f ? pod::CombineMode::MIN : (pod::CombineMode) physics.frictionCombine;
		}
		pod::Vector3f v = body->velocity;
		const pod::Vector3f want = wish * speed, change = { want.x - v.x, 0.0f, want.z - v.z };
		// (on its feet: on the ground, or not falling, as between a stair's step up and its tread; one thrown or falling has little of its walk)
		const bool footing = body->activity.grounded || go.stood || std::fabs( v.y ) < 0.5f;
		const float most = m.move.accel * dt * ( footing ? 1.0f : 0.1f ), size = limen::vector::norm( change );
		v += size > most && size > 0.0f ? change * ( most / size ) : change;
		body->velocity = v;
		limen::motor::Walk walk;
		walk.way = ( speed > 0.0f ? wish * ( speed * dt + 0.02f ) : pod::Vector3f{} ) + pod::Vector3f{ carried.x, 0.0f, carried.z };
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
		// (a flyer flies at its goal on its last leg, rising or sinking to it: Dark's go straight at their target, AI_MoveZOffset is how high
		// they cruise; else it keeps its height over the floor)
		if ( m.move.above > 0.0f && go.next + 1 == go.path.steps.size() ) at.y = here.y + std::clamp( go.goal.y - here.y, -speed * dt, speed * dt );
		else if ( ::floorUnder( self, at - pod::Vector3f{ 0, m.move.above + m.move.feet, 0 }, y ) ) at.y = y + m.move.above + m.move.feet;
		transform.position += at - here; // (its own place moved as its world one is: one under a parent moves by as much)
	} else if ( carried != pod::Vector3f{} ) {
		// (carried by its clip: over the floor as it goes, a flyer as high as it keeps)
		auto at = here + carried;
		float y = 0.0f;
		if ( ::floorUnder( self, at - pod::Vector3f{ 0, m.move.above + m.move.feet, 0 }, y ) ) at.y = y + m.move.above + m.move.feet;
		transform.position += at - here;
	} else if ( m.move.above > 0.0f && dt > 0.0f ) {
		// (a flyer standing keeps its height, rising to it at its walk: one let out of its egg)
		float y = 0.0f;
		if ( ::floorUnder( self, here - pod::Vector3f{ 0, m.move.above + m.move.feet, 0 }, y ) || ::floorUnder( self, here, y ) ) {
			const float off = y + m.move.above + m.move.feet - here.y;
			transform.position.y += std::clamp( off, -m.move.walk * dt, m.move.walk * dt );
		}
	}
	// turned to where it goes, else to what it aims at (its bones reach only so far off its front)
	if ( m.move.turn > 0.0f && dt > 0.0f ) {
		const float most = m.move.turn * dt * 0.0174532925f;
		if ( ::across( wish ) > 0.0f ) ::turnToward( self, m, wish, most );
		else if ( m.run.aiming == limen::npc::Aim::AT ) ::turnToward( self, m, m.run.aimAt - here, most );
		else if ( m.run.aiming == limen::npc::Aim::ENEMY ) for ( const auto& k : m.run.known ) if ( k.uid == m.run.enemy ) ::turnToward( self, m, ( k.visible ? k.aim : k.at ) - here, most );
	}
	// its activity: going or standing, as it changes, or as what it holds changes it (what a task plays while it stands is its own)
	const bool wary = ( m.run.enemy || m.run.alert >= 2 ) && !limen::npc::clipFor( self, m.move.wary ).empty();
	const auto& activity = speed > 0.0f ? ( go.running ? m.move.running : m.move.walking ) : wary ? m.move.wary : m.move.standing;
	if ( const auto playing = limen::npc::activityOf( self, activity ); playing != go.playing ) {
		go.playing = playing;
		if ( const auto* loop = limen::npc::taskOf( "loop" ) ) ( *loop )( self, limen::npc::Task{ "loop", activity }, true, 0.0f );
	}
}
