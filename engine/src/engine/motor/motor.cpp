#include <limen/engine/motor/motor.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/physics/narrowphase.h>

#include <cfloat>
#include <cmath>

namespace {
	constexpr float SKIN = 0.005f; // kept off what it sweeps against
	constexpr float LEAST = 0.002f; // a rise, a drop, a gain less than it is none (the ground's own: its round foot rides it)
	constexpr float RISING = 3.556f; // m/s up a walk's ground may carry it; faster, it has left it (Source's 140 units)
	float across( const pod::Vector3f& v ) { return std::sqrt( v.x * v.x + v.z * v.z ); }

	// how far up the ground faces where a sweep down met it: what is under the point a little in from it (its round foot meets a tread's edge
	// slanted; it stands on the tread), else the contact's own. `behind`, going away from the point: the more upward of that and what is a
	// little out from it the other way (an edge it goes down over, a stair's nosing or a ramp's crest: a box's flat foot is still on the tread
	// behind it, as Source's; one coming up onto an edge from under it is not on it yet); `either`, both ways whichever way it goes (stepped
	// up onto a stair's nosing: the tread past it holds a box's flat foot)
	float upOf( const pod::PhysicsBody& body, const pod::RayQuery& met, const pod::Vector3f& middle, uint32_t mask, bool behind = false, bool either = false ) {
		pod::Vector3f in = { middle.x - met.contact.point.x, 0.0f, middle.z - met.contact.point.z };
		const float d = limen::vector::norm( in );
		const pod::Vector3f off = d > 1.0e-4f ? in * ( std::min( d, 0.02f ) / d ) : pod::Vector3f{};
		const bool away = either || ( behind && in.x * body.velocity.x + in.z * body.velocity.z > 0.0f );
		float up = -FLT_MAX;
		for ( const float side : { 1.0f, -1.0f } ) {
			if ( side < 0.0f && !away ) break;
			pod::Ray ray;
			ray.origin = met.contact.point + off * side + pod::Vector3f{ 0, 0.02f, 0 };
			ray.direction = { 0, -1, 0 };
			const auto under = limen::physics::rayCast( ray, *body.world, &body, 0.06f, mask );
			if ( under.hit ) up = std::max( up, under.contact.normal.y );
		}
		return up > -FLT_MAX ? up : met.contact.normal.y;
	}
	// the top of what held it back where it met it, above its foot: a ray down a hair past the contact from a step over the foot (a riser's
	// tread, a ramp's front edge); NAN none found
	float topOf( const pod::PhysicsBody& body, const pod::Vector3f& held, const pod::Vector3f& way, float step, uint32_t mask ) {
		const float foot = body.bounds.min.y, length = ::across( way );
		pod::Ray ray;
		ray.origin = { held.x + way.x / length * 0.01f, foot + step + 0.02f, held.z + way.z / length * 0.01f };
		ray.direction = { 0, -1, 0 };
		const auto hit = limen::physics::rayCast( ray, *body.world, &body, step + 0.04f, mask );
		return hit.hit ? ray.origin.y - hit.contact.penetration - foot : NAN;
	}
	// a tread's edge it meets going `way` (its round foot on the edge, slanted as a walkable slope is: a kerb): past the contact, over its foot,
	// ground flatter than the contact faces. A ramp's is as slanted as its contact
	bool edgeOf( const pod::PhysicsBody& body, const pod::Vector3f& at, const pod::RayQuery& met, const pod::Vector3f& way, uint32_t mask ) {
		const float foot = body.bounds.min.y + at.y, length = ::across( way );
		if ( length < 1.0e-4f || met.contact.point.y <= foot + LEAST ) return false;
		pod::Ray ray;
		ray.origin = { met.contact.point.x + way.x / length * 0.01f, met.contact.point.y + 0.02f, met.contact.point.z + way.z / length * 0.01f };
		ray.direction = { 0, -1, 0 };
		const auto under = limen::physics::rayCast( ray, *body.world, &body, 0.04f, mask );
		return under.hit && under.contact.normal.y > met.contact.normal.y + 0.1f && ray.origin.y - under.contact.penetration > foot + LEAST;
	}
	// where a move along `way` from `start` ends, sliding along what it meets (Source's TryPlayerMove, four planes at most); `blocked`: something
	// it can't stand on held it back, or a tread's edge (it steps up onto it as Source's box does, not left to ride it: a kerb as high as a
	// third of its foot's round is as slanted as the steepest ground, and held it), not a ramp; `reach` how far across from its middle the
	// furthest of those was, `held` where the first was
	pod::Vector3f slide( const pod::PhysicsBody& body, const pod::Vector3f& start, const pod::Vector3f& way, float ground, uint32_t mask, bool& blocked, float& reach, pod::Vector3f& held ) {
		const pod::Vector3f middle = ( body.bounds.min + body.bounds.max ) * 0.5f;
		pod::Vector3f at = start, left = way;
		blocked = false;
		reach = 0.0f;
		for ( int bump = 0; bump < 4; ++bump ) {
			const float length = limen::vector::norm( left );
			if ( length < 1.0e-4f ) break;
			const auto met = limen::physics::sweep( body, at, left, *body.world, mask, SKIN );
			if ( !met.hit ) { at += left; break; }
			at += left * ( met.contact.penetration / length );
			left = left * ( 1.0f - met.contact.penetration / length );
			if ( met.contact.normal.y < ground || ::edgeOf( body, at, met, way, mask ) ) {
				if ( !blocked ) held = met.contact.point;
				blocked = true;
				reach = std::max( reach, ::across( met.contact.point - ( middle + at ) ) );
			}
			const float into = limen::vector::dot( left, met.contact.normal );
			if ( into < 0.0f ) left -= met.contact.normal * into;
		}
		return at;
	}
}

limen::motor::Step limen::motor::walk( pod::PhysicsBody& body, pod::Transform<>& transform, const Walk& w ) {
	Step out;
	out.grounded = body.activity.grounded;
	if ( !body.world ) return out;
	const auto& world = *body.world;
	const pod::Vector3f middle = ( body.bounds.min + body.bounds.max ) * 0.5f;
	const float meant = ::across( w.way );
	// up, from the ground: held back by what it can't stand on; from a step over it, further, and ground there no higher than the step (Source's
	// StepMove: up, across, down)
	if ( meant > 1.0e-4f && ( w.stood || body.activity.grounded ) ) {
		bool blocked = false, again = false;
		float reach = 0.0f, unused = 0.0f;
		pod::Vector3f held = {}, ignored = {};
		const float plain = ::across( ::slide( body, {}, w.way, w.ground, w.mask, blocked, reach, held ) );
		// (what held it back no higher than a step: Source's box steps by the edge it clears, not by where its round foot comes to rest)
		const float top = blocked ? ::topOf( body, held, w.way, w.step, w.mask ) : NAN;
		if ( blocked && plain < meant - LEAST && !( top > w.step ) ) {
			const auto above = limen::physics::sweep( body, {}, { 0, w.step, 0 }, world, w.mask, SKIN );
			const pod::Vector3f up = { 0, above.hit ? above.contact.penetration : w.step, 0 };
			// on as far again as its foot's middle is from what held it back (its round foot is then over that edge, as a box's flat foot is), else
			// as far as it means to
			// (and further than the same move along the ground goes: Source's StepMove weighs its step against its flat move; along a wall a longer
			// move from a step up only slid further along it, and stepped onto the trim at its foot every other tick)
			for ( const float further : { meant + reach, meant } ) {
				const auto raised = up.y > LEAST ? ::slide( body, up, w.way * ( further / meant ), w.ground, w.mask, again, unused, ignored ) : pod::Vector3f{};
				if ( !( up.y > LEAST ) ) continue;
				const float flat = further == meant ? plain : ::across( ::slide( body, {}, w.way * ( further / meant ), w.ground, w.mask, again, unused, ignored ) );
				if ( !( ::across( raised ) > flat + LEAST ) ) continue;
				const auto down = limen::physics::sweep( body, raised, { 0, -raised.y, 0 }, world, w.mask, SKIN );
				if ( !down.hit || ::upOf( body, down, middle + raised, w.mask, false, true ) < w.ground ) continue;
				// up to where it comes to rest there, at least over the edge, no more than the room over it
				const float rest = raised.y - down.contact.penetration;
				const float lift = std::isnan( top ) ? rest : std::min( up.y, std::max( top + SKIN, std::min( rest, w.step ) ) );
				if ( !( lift > LEAST && lift <= w.step + SKIN ) ) continue;
				transform.position.y += lift;
				if ( body.velocity.y < 0.0f ) body.velocity.y = 0.0f;
				body.activity.grounded = true;
				out.rose = lift;
				out.grounded = true;
				return out;
			}
		}
	}
	// landing, as Source's box does: falling, its foot as a square as wide as its round one (the box's flat foot), any of it over ground it can stand
	// on within this tick's fall under it: down on it there, stood. Else its round foot meets a ledge's edge past its middle and slides off it, the
	// box would have been on it: a crouch-jump onto a cube landed beside it and shoved it. On it, its step down keeps it on the edge as a box's foot
	if ( w.fall > 0.0f && !w.stood && !body.activity.grounded && body.velocity.y <= 0.0f ) {
		const float foot = body.bounds.min.y, half = std::min( body.bounds.max.x - body.bounds.min.x, body.bounds.max.z - body.bounds.min.z ) * 0.5f;
		// (ground under its middle it lands on of itself, heard: only an edge its round foot would miss)
		float top = -FLT_MAX;
		bool under = false;
		for ( const float x : { 0.0f, -1.0f, 1.0f } ) for ( const float z : { 0.0f, -1.0f, 1.0f } ) {
			pod::Ray ray;
			ray.origin = { middle.x + x * half * 0.98f, foot + 0.02f, middle.z + z * half * 0.98f };
			ray.direction = { 0, -1, 0 };
			const auto hit = limen::physics::rayCast( ray, *body.world, &body, w.fall + 0.02f + SKIN, w.mask );
			if ( !hit.hit || hit.contact.normal.y < w.ground ) continue;
			if ( x == 0.0f && z == 0.0f ) { under = true; break; }
			top = std::max( top, ray.origin.y - hit.contact.penetration );
		}
		if ( !under && top > -FLT_MAX ) {
			const float by = top + SKIN - foot;
			transform.position.y += by;
			body.velocity.y = 0.0f;
			body.activity.grounded = true;
			out.rose = by > LEAST ? by : 0.0f;
			out.grounded = true;
			return out;
		}
	}
	// down: off the ground since last tick, rising no faster than a walk lifts it (a ramp's crest; Source's NON_JUMP_VELOCITY, 140 units a second:
	// a jump goes up faster), onto ground within a step under it
	if ( w.stood && !body.activity.grounded && body.velocity.y <= ::RISING ) {
		const auto under = limen::physics::sweep( body, {}, { 0, -w.step, 0 }, world, w.mask, SKIN );
		if ( under.hit && ::upOf( body, under, middle - pod::Vector3f{ 0, under.contact.penetration, 0 }, w.mask, true ) >= w.ground ) {
			// (there already, or as good as: its rise is what kept carrying it, not a jump's)
			if ( under.contact.penetration > LEAST ) {
				transform.position.y -= under.contact.penetration;
				out.rose = -under.contact.penetration;
			}
			body.velocity.y = 0.0f;
			body.activity.grounded = true;
			out.grounded = true;
		}
	}
	return out;
}
