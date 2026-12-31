// portals (pod::Portal): openings in what is still that lead to their partners; the step lets what is in one through what is behind its plane,
// lines the opening so it is held to it, and moves out of the partner what passed (Portal 1's way, with a filter on contacts for its carving)
#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/broadphase/bvh.h>
#include <limen/engine/object/object.h>
#include <algorithm>
#include <cmath>

namespace {
	// how far about the opening its lining reaches, and where the contacts behind its plane are let go (m)
	constexpr float LINING_REACH = 1.0f;
	// a contact this little in front of the plane is on it (the face of what the portal is on)
	constexpr float ON_PLANE = 0.01f;
	// facing up: within 45 degrees (Portal 1's floors)
	constexpr float FACING_UP = 0.7071f;

	pod::Vector3f normalOf( const pod::Portal& portal ) { return limen::quaternion::rotate( portal.orientation, pod::Vector3f{ 0, 0, 1 } ); }
	pod::Vector3f localOf( const pod::Portal& portal, const pod::Vector3f& point ) { return limen::quaternion::rotate( limen::quaternion::inverse( portal.orientation ), point - portal.position ); }
	pod::Vector3f applied( const pod::Transform<>& t, const pod::Vector3f& point ) { return t.position + limen::quaternion::rotate( t.orientation, point ); }

	const impl::OpenPortal* openOf( const limen::stl::vector<impl::OpenPortal>& open, uint32_t id ) {
		for ( const auto& portal : open ) if ( portal.self.id == id ) return &portal;
		return NULL;
	}
	// the box `bounds` in the portal's frame: its middle and its half extents along its axes
	void boxIn( const pod::Portal& portal, const pod::AABB& bounds, pod::Vector3f& middle, pod::Vector3f& half ) {
		const auto centre = ( bounds.min + bounds.max ) * 0.5f, extent = ( bounds.max - bounds.min ) * 0.5f;
		middle = localOf( portal, centre );
		const auto inverse = limen::quaternion::inverse( portal.orientation );
		const pod::Vector3f axes[3] = { limen::quaternion::rotate( inverse, pod::Vector3f{ 1, 0, 0 } ), limen::quaternion::rotate( inverse, pod::Vector3f{ 0, 1, 0 } ), limen::quaternion::rotate( inverse, pod::Vector3f{ 0, 0, 1 } ) };
		half = {};
		for ( int i = 0; i < 3; ++i ) half += pod::Vector3f{ std::fabs( axes[i].x ), std::fabs( axes[i].y ), std::fabs( axes[i].z ) } * extent[i];
	}
	pod::AABB boundsOf( const pod::PhysicsBody& body ) {
		pod::AABB bounds = body.bounds;
		for ( auto* each = body.next; each; each = each->next ) {
			bounds.min = limen::vector::min( bounds.min, each->bounds.min );
			bounds.max = limen::vector::max( bounds.max, each->bounds.max );
		}
		return bounds;
	}
	// what may pass: a body with mass of its own, not a trigger, not held by joints, not frozen (a driven one does: its drive goes with it)
	bool passes( const pod::PhysicsBody& body ) {
		if ( body.inverseMass == 0.0f || body.activity.frozen || body.activity.constraints > 0 ) return false;
		if ( body.owner && body.owner != &body ) return false;
		return !( body.collider.category & pod::Collider::CATEGORY_TRIGGER );
	}
	// a body that does not tilt (a character): only turned about up, by the way its front (or, facing along up, its right) is turned
	pod::Quaternion<> upright( const pod::Quaternion<>& turned ) {
		const auto ahead = limen::quaternion::rotate( turned, pod::Vector3f{ 0, 0, 1 } ), across = limen::quaternion::rotate( turned, pod::Vector3f{ 1, 0, 0 } );
		const float yaw = std::fabs( ahead.y ) < 0.866f ? std::atan2( ahead.x, ahead.z ) : std::atan2( -across.z, across.x );
		return limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, yaw );
	}

	// out of `to` what went into `from`: its place, its turn and its velocities through them; Portal 1's rise out of a floor and its fastest
	void pass( limen::physics::World& world, pod::PhysicsBody& body, const impl::OpenPortal& from ) {
		const auto& to = from.partner;
		const auto& t = from.through;
		auto& sim = *body.transform;
		const bool keepsUp = ( body.angularFactor.x == 0.0f && body.angularFactor.z == 0.0f ) || ( body.inverseInertiaTensor.x == 0.0f && body.inverseInertiaTensor.z == 0.0f ); // (locked, or no inertia: the player's)
		const auto middle = impl::getTransform( body ).position;

		const auto turned = limen::quaternion::multiply( t.orientation, sim.orientation );
		const auto orientation = keepsUp ? upright( turned ) : turned;
		auto there = applied( t, middle );
		sim.orientation = orientation;
		sim.position = applied( t, sim.position );
		if ( keepsUp ) {
			// its middle where it went, within the opening as far as it fits: what does not turn with it is not as it was in the other
			for ( auto* each = &body; each; each = each->next ) each->bounds = impl::computeAABB( *each );
			pod::Vector3f local, half;
			::boxIn( to, ::boundsOf( body ), local, half );
			auto at = localOf( to, there );
			at.x = std::clamp( at.x, -std::max( 0.0f, to.half.x - half.x ), std::max( 0.0f, to.half.x - half.x ) );
			at.y = std::clamp( at.y, -std::max( 0.0f, to.half.y - half.y ), std::max( 0.0f, to.half.y - half.y ) );
			there = applied( { .position = to.position, .orientation = to.orientation }, at );
			sim.position += there - impl::getTransform( body ).position;
			// what it does not show of the turn, for what looks out of it
			body.portalTurn = limen::quaternion::multiply( limen::quaternion::multiply( limen::quaternion::inverse( orientation ), turned ), body.portalTurn );
		}

		const auto out = normalOf( to ), in = normalOf( from.self );
		const bool character = body.collider.category & pod::Collider::CATEGORY_CHARACTER;
		for ( auto* each = &body; each; each = each->next ) {
			auto velocity = limen::quaternion::rotate( t.orientation, each->velocity );
			if ( out.y > FACING_UP ) {
				const float rise = character ? to.riseCharacter : in.y > FACING_UP ? to.riseBetweenFloors : to.rise;
				if ( velocity.y < rise ) velocity.y = rise;
			}
			const float speed = limen::vector::norm( velocity );
			if ( to.fastest > 0.0f && speed > to.fastest ) velocity *= to.fastest / speed;
			each->velocity = velocity;
			each->angularVelocity = limen::quaternion::rotate( t.orientation, each->angularVelocity );
			each->bounds = impl::computeAABB( *each );
		}
		// a driven one is driven to where it was to go, carried through (until its holder says again: heldThrough); held across the one it went
		// into from its holder's side, or back to it
		if ( body.drive.active ) {
			body.drive.position = applied( t, body.drive.position );
			body.drive.orientation = limen::quaternion::multiply( t.orientation, body.drive.orientation );
			body.drive.across = body.drive.across ? 0 : from.self.id;
		}
		body.portalFrom = from.self.id;
		body.portalTo = to.id;
		body.activity.grounded = false;
		body.activity.referenceFrame = NULL;
		body.portal = to.id;
		++body.portalPasses;
		{
			std::lock_guard<std::mutex> lock( world.portals.mutex );
			world.portals.passes.emplace_back( pod::PortalPass{ body.object ? body.object->uid() : 0, from.self.id, to.id } );
		}
		body.portalCut = true;
		impl::wakeBody( body );
		if ( body.object ) body.object->wake();
		world.dynamicBvh.dirty = true;
	}
}

uint32_t limen::physics::addPortal( limen::physics::World& world, const pod::Portal& portal ) {
	std::lock_guard<std::mutex> lock( world.portals.mutex );
	pod::Portal added = portal;
	added.id = world.portals.next++;
	world.portals.list.emplace_back( added );
	world.portals.count = (uint32_t) world.portals.list.size();
	return added.id;
}
bool limen::physics::setPortal( limen::physics::World& world, const pod::Portal& portal ) {
	std::lock_guard<std::mutex> lock( world.portals.mutex );
	for ( auto& p : world.portals.list ) if ( p.id == portal.id ) { p = portal; return true; }
	return false;
}
void limen::physics::removePortal( limen::physics::World& world, uint32_t id ) {
	std::lock_guard<std::mutex> lock( world.portals.mutex );
	auto& list = world.portals.list;
	list.erase( std::remove_if( list.begin(), list.end(), [&]( const pod::Portal& p ) { return p.id == id; } ), list.end() );
	world.portals.count = (uint32_t) list.size();
}
void limen::physics::removePortals( limen::physics::World& world, const void* owner ) {
	std::lock_guard<std::mutex> lock( world.portals.mutex );
	auto& list = world.portals.list;
	list.erase( std::remove_if( list.begin(), list.end(), [&]( const pod::Portal& p ) { return p.owner == owner; } ), list.end() );
	world.portals.count = (uint32_t) list.size();
}
bool limen::physics::getPortal( const limen::physics::World& world, uint32_t id, pod::Portal& out ) {
	auto& portals = const_cast<limen::physics::World&>( world ).portals;
	std::lock_guard<std::mutex> lock( portals.mutex );
	for ( const auto& p : portals.list ) if ( p.id == id ) { out = p; return true; }
	return false;
}
limen::stl::vector<pod::Portal> limen::physics::getPortals( const limen::physics::World& world ) {
	auto& portals = const_cast<limen::physics::World&>( world ).portals;
	std::lock_guard<std::mutex> lock( portals.mutex );
	return portals.list;
}
limen::stl::vector<pod::PortalPass> limen::physics::getPortalOccupants( const limen::physics::World& world ) {
	auto& portals = const_cast<limen::physics::World&>( world ).portals;
	std::lock_guard<std::mutex> lock( portals.mutex );
	return portals.inside;
}
limen::stl::vector<pod::PortalPass> limen::physics::takePortalPasses( limen::physics::World& world ) {
	std::lock_guard<std::mutex> lock( world.portals.mutex );
	limen::stl::vector<pod::PortalPass> taken;
	taken.swap( world.portals.passes );
	return taken;
}
void limen::physics::heldThrough( pod::PhysicsBody& body, const pod::PhysicsBody* holder, const pod::Vector3f& eye, pod::Vector3f& want, pod::Quaternion<>& turn ) {
	auto& drive = body.drive;
	// its holder went through one since: held across the one it came out of, or back on its side (Portal's ToggleHeldObjectOnOppositeSideOfPortal)
	if ( holder ) {
		if ( drive.holderPasses != holder->portalPasses && drive.active ) drive.across = drive.across ? 0 : holder->portalTo;
		drive.holderPasses = holder->portalPasses;
	}
	if ( !body.world || !body.world->portals.count.load() ) { drive.across = 0; return; }
	limen::stl::vector<impl::OpenPortal> open;
	impl::openPortals( *body.world, open );
	const float distance = limen::vector::norm( want - eye );
	if ( open.empty() || distance <= 1.0e-4f ) { drive.across = 0; return; }
	pod::Ray ray; ray.origin = eye; ray.direction = ( want - eye ) / distance;
	// across one: what the eye wants, through it; not looking into it and farther from it than it is held out, pulled into its partner, to come
	// out of it (Portal's grab controller); it closed or leads nowhere, held as any
	if ( drive.across ) {
		const impl::OpenPortal* portal = NULL;
		for ( const auto& p : open ) if ( p.self.id == drive.across && p.leads ) portal = &p;
		if ( portal ) {
			float at = 0.0f;
			const bool looking = impl::portalEntered( { *portal }, ray, 1.0e4f, at ) != NULL;
			if ( !looking && limen::vector::norm( eye - portal->self.position ) > distance ) {
				const auto& partner = portal->partner;
				want = partner.position - limen::quaternion::rotate( partner.orientation, pod::Vector3f{ 0, 0, 1 } ) * 0.05f;
			} else want = applied( portal->through, want );
			turn = limen::quaternion::multiply( portal->through.orientation, turn );
			return;
		}
		drive.across = 0;
	}
	float left = distance;
	pod::Transform<> total;
	uint32_t first = 0;
	for ( int passed = 0; passed < 4; ++passed ) {
		float at = 0.0f;
		const auto* portal = impl::portalEntered( open, ray, left, at );
		if ( !portal ) break;
		if ( !first ) first = portal->self.id;
		total.position = applied( portal->through, total.position );
		total.orientation = limen::quaternion::multiply( portal->through.orientation, total.orientation );
		ray.origin = applied( portal->through, ray.origin + ray.direction * at );
		ray.direction = limen::quaternion::rotate( portal->through.orientation, ray.direction );
		left -= at;
	}
	if ( !first ) return;
	const auto carried = applied( total, want );
	// (on the side its last hold was, which a pass carries through: not the nearer of the two, which in a room with both portals of a pair may be either)
	const auto& at = drive.active ? drive.position : body.transform ? body.transform->position : body.sim.position;
	if ( limen::vector::norm( at - carried ) >= limen::vector::norm( at - want ) ) return;
	want = carried;
	turn = limen::quaternion::multiply( total.orientation, turn );
	// (held across the first it looks into, from now: its holder or it going through toggles it)
	if ( drive.active ) drive.across = first;
}
pod::Transform<> limen::physics::through( const pod::Portal& from, const pod::Portal& to ) {
	static const pod::Quaternion<> halfTurn = { 0, 1, 0, 0 }; // (about +y)
	pod::Transform<> t;
	t.orientation = limen::quaternion::multiply( limen::quaternion::multiply( to.orientation, halfTurn ), limen::quaternion::inverse( from.orientation ) );
	t.position = to.position - limen::quaternion::rotate( t.orientation, from.position );
	return t;
}

void impl::openPortals( const limen::physics::World& world, limen::stl::vector<impl::OpenPortal>& open ) {
	open.clear();
	if ( !world.portals.count.load() ) return;
	auto& portals = const_cast<limen::physics::World&>( world ).portals;
	std::lock_guard<std::mutex> lock( portals.mutex );
	for ( const auto& p : portals.list ) {
		if ( !p.partner || p.partner == p.id ) continue;
		for ( const auto& q : portals.list ) if ( q.id == p.partner ) { open.emplace_back( impl::OpenPortal{ p, q, limen::physics::through( p, q ) } ); break; }
	}
	// the way out of one that leads, leading nowhere itself
	const size_t leading = open.size();
	for ( size_t i = 0; i < leading; ++i ) {
		const auto exit = open[i].partner;
		bool listed = false;
		for ( const auto& o : open ) listed |= o.self.id == exit.id;
		if ( !listed ) open.emplace_back( impl::OpenPortal{ exit, exit, {}, false } );
	}
}
void impl::portalStep( limen::physics::World& world, const limen::stl::vector<impl::OpenPortal>& open, float dt ) {
	// (a body of several shapes is in it whole: its first decides, the rest of its chain follow, set after all were cleared)
	static thread_local limen::stl::vector<std::pair<pod::PhysicsBody*, uint32_t>> was;
	was.clear();
	for ( auto* body : world.bodies ) { if ( body->portal ) was.emplace_back( body, body->portal ); body->portal = 0; }
	if ( open.empty() ) { std::lock_guard<std::mutex> lock( world.portals.mutex ); world.portals.inside.clear(); return; }
	static thread_local limen::stl::vector<pod::PortalPass> inside;
	inside.clear();
	auto before = [&]( const pod::PhysicsBody* body ) -> uint32_t { for ( const auto& [ b, id ] : was ) if ( b == body ) return id; return 0; };
	for ( auto* pointer : world.bodies ) {
		auto& body = *pointer;
		if ( !::passes( body ) ) continue;
		const uint32_t had = before( &body );
		const auto bounds = ::boundsOf( body );
		uint32_t in = 0;
		for ( const auto& portal : open ) {
			const auto& p = portal.self;
			// (one that leads nowhere holds only what is coming out of it)
			if ( !portal.leads && had != p.id ) continue;
			pod::Vector3f middle, half;
			::boxIn( p, bounds, middle, half );
			// over the opening, reaching its plane (or reaching it this step: what would be met there ahead of it, a bounce off what is behind the plane
			// before it gets there, is not), not wholly past its depth
			if ( std::fabs( middle.x ) > p.half.x + half.x || std::fabs( middle.y ) > p.half.y + half.y ) continue;
			const float closing = std::max( 0.0f, -limen::vector::dot( body.velocity, normalOf( p ) ) ) * dt;
			if ( middle.z - half.z > ON_PLANE + closing || middle.z + half.z < -p.depth ) continue;
			// its middle is past the plane: only what came in from in front (in it last step, or past it within this one) is in it; out of the partner
			// if it is within the opening, else still in it (tipped into its edge, held by the lining). Its middle is the point pass() carries through
			// (its body's place), not its box's: a tilted turret's box, turned a quarter through a floor portal into a wall's, came out behind the
			// wall's plane and went back, to and fro each step
			const auto centre = localOf( p, impl::getTransform( body ).position );
			if ( centre.z < 0.0f ) {
				const float into = -limen::vector::dot( body.velocity, normalOf( p ) ) * dt;
				if ( had != p.id && -centre.z > into + ON_PLANE ) continue;
				if ( portal.leads && std::fabs( centre.x ) <= p.half.x && std::fabs( centre.y ) <= p.half.y ) { ::pass( world, body, portal ); in = body.portal; break; }
			}
			in = p.id;
			break;
		}
		for ( auto* each = &body; each; each = each->next ) each->portal = in;
		// (one at rest that an opening comes under, a portal put beneath a cube in a pit, falls in)
		if ( in && !had && !body.activity.awake ) { impl::wakeBody( body ); if ( body.object ) body.object->wake(); }
		if ( !in || !body.object ) continue;
		for ( const auto& portal : open ) if ( portal.self.id == in && portal.leads ) inside.emplace_back( pod::PortalPass{ body.object->uid(), in, portal.partner.id } );
	}
	std::lock_guard<std::mutex> lock( world.portals.mutex );
	world.portals.inside = inside;
}
void impl::portalFilter( const limen::stl::vector<impl::OpenPortal>& open, pod::Manifold& manifold ) {
	auto& a = *manifold.a;
	auto& b = *manifold.b;
	if ( a.portal == b.portal ) return;
	for ( const auto* in : { &a, &b } ) {
		if ( !in->portal ) continue;
		const auto* portal = ::openOf( open, in->portal );
		if ( !portal ) continue;
		const auto& p = portal->self;
		auto& points = manifold.points;
		points.erase( std::remove_if( points.begin(), points.end(), [&]( const pod::Contact& c ) { return impl::portalCarved( p, c.point ); } ), points.end() );
	}
}
bool impl::portalCarved( const pod::Portal& p, const pod::Vector3f& point ) {
	const auto local = localOf( p, point );
	return local.z < ON_PLANE && local.z > -p.depth - LINING_REACH && std::fabs( local.x ) < p.half.x + LINING_REACH && std::fabs( local.y ) < p.half.y + LINING_REACH;
}
void impl::portalLining( const pod::Portal& portal, pod::PhysicsBody* bodies, pod::Transform<>* transforms ) {
	// above, below, right and left of the opening, from its plane back to its depth
	const float hx = portal.half.x, hy = portal.half.y, r = LINING_REACH, d = portal.depth;
	const pod::Vector3f middles[impl::PORTAL_LINING] = { { 0, hy + r * 0.5f, -d * 0.5f }, { 0, -hy - r * 0.5f, -d * 0.5f }, { hx + r * 0.5f, 0, -d * 0.5f }, { -hx - r * 0.5f, 0, -d * 0.5f } };
	const pod::Vector3f extents[impl::PORTAL_LINING] = { { hx + r, r * 0.5f, d * 0.5f }, { hx + r, r * 0.5f, d * 0.5f }, { r * 0.5f, hy, d * 0.5f }, { r * 0.5f, hy, d * 0.5f } };
	for ( size_t i = 0; i < impl::PORTAL_LINING; ++i ) {
		auto& transform = transforms[i];
		transform = {};
		transform.position = portal.position + limen::quaternion::rotate( portal.orientation, middles[i] );
		transform.orientation = portal.orientation;
		auto& body = bodies[i];
		body = pod::PhysicsBody{};
		body.transform = &transform;
		body.owner = &body;
		body.collider.type = pod::ShapeType::OBB;
		body.collider.obb.center = {};
		body.collider.obb.extent = extents[i];
		body.collider.category = pod::Collider::CATEGORY_STATIC;
		body.collider.mask = pod::Collider::MASK_STATIC;
		body.bounds = impl::computeAABB( body );
	}
}
void impl::portalBeyond( const limen::physics::World& world, const impl::OpenPortal& portal, const pod::PhysicsBody& body, limen::stl::vector<uint32_t>& out ) {
	out.clear();
	if ( !portal.leads ) return;
	// its bounds carried through, and what is still there
	const auto bounds = ::boundsOf( body );
	pod::AABB there = { { FLT_MAX, FLT_MAX, FLT_MAX }, { -FLT_MAX, -FLT_MAX, -FLT_MAX } };
	for ( int i = 0; i < 8; ++i ) {
		const pod::Vector3f corner = { ( i & 1 ) ? bounds.max.x : bounds.min.x, ( i & 2 ) ? bounds.max.y : bounds.min.y, ( i & 4 ) ? bounds.max.z : bounds.min.z };
		const auto p = applied( portal.through, corner );
		there.min = limen::vector::min( there.min, p );
		there.max = limen::vector::max( there.max, p );
	}
	static thread_local limen::stl::vector<pod::BVH::index_t> found;
	found.clear();
	impl::queryBVH( world.staticBvh, there, found );
	if ( !limen::physics::settings.useSplitBvhs ) impl::queryBVH( world.dynamicBvh, there, found );
	for ( auto index : found ) {
		const auto& other = *world.bodies[index];
		if ( &other == &body || other.inverseMass != 0.0f || other.activity.kinematic || ( other.collider.category & pod::Collider::CATEGORY_TRIGGER ) ) continue;
		if ( !impl::shouldCollide( body.collider, other.collider ) ) continue;
		out.emplace_back( (uint32_t) index );
	}
}
void impl::portalStandIn( const impl::OpenPortal& portal, const pod::PhysicsBody& other, pod::PhysicsBody& standIn, pod::Transform<>& transform ) {
	// where it is in the world, brought back through the pair: the near side's frame
	const auto back = limen::transform::inverse( portal.through );
	const auto placed = impl::getTransform( other );
	transform = {};
	transform.position = applied( back, placed.position );
	transform.orientation = limen::quaternion::multiply( back.orientation, placed.orientation );
	transform.scale = placed.scale;
	standIn = other;
	standIn.transform = &transform;
	standIn.offsetPosition = {};
	standIn.offsetOrientation = { 0, 0, 0, 1 };
	standIn.solving.valid = false;
	standIn.bounds = impl::computeAABB( standIn );
}
void impl::portalPast( const pod::Portal& portal, pod::Manifold& manifold, const pod::PhysicsBody* standIn ) {
	auto& points = manifold.points;
	const auto inverse = limen::quaternion::inverse( portal.orientation );
	// a triangle of the stand-in lying in its plane: the surface its partner is on, met at whatever part of it (an edge of a strip of it under
	// the opening, met by a capsule's round end as it walks in, pushed it back out)
	const limen::Mesh* mesh = standIn && standIn->collider.type == pod::ShapeType::MESH ? standIn->collider.mesh.mesh : NULL;
	const auto partnersOwn = [&]( const pod::Contact& c ) {
		for ( const uint32_t feature : { c.featureA, c.featureB } ) {
			if ( feature == (uint32_t) -1 ) continue;
			// (one of its triangles: the other's feature may be a hull's piece)
			const auto [ view, slot ] = pod::BVH::unpackID( feature );
			if ( view >= mesh->buffer_views.size() || slot >= limen::mesh::triangleSlots( mesh->buffer_views[view] ) ) continue;
			const auto triangle = impl::fetchTriangle( *mesh, feature, *standIn );
			bool flat = std::fabs( limen::quaternion::rotate( inverse, triangle.normal ).z ) > 0.99f;
			for ( const auto& corner : triangle.points ) flat = flat && std::fabs( localOf( portal, corner ).z ) < 2.0f * ON_PLANE;
			if ( flat ) return true;
		}
		return false;
	};
	points.erase( std::remove_if( points.begin(), points.end(), [&]( const pod::Contact& c ) {
		const auto local = localOf( portal, c.point );
		if ( local.z > -ON_PLANE ) return true;
		if ( mesh && partnersOwn( c ) ) return true;
		// the surface its partner is on, brought back, is its plane: within the opening that is the hole in it, not a wall (a contact midway in a
		// body's reach into it, pushing along the way it faces: what walks in was held at the plane)
		const auto normal = limen::quaternion::rotate( inverse, c.normal );
		return std::fabs( normal.z ) > 0.7f && std::fabs( local.x ) < portal.half.x && std::fabs( local.y ) < portal.half.y && local.z + c.penetration * 0.5f + ON_PLANE >= 0.0f;
	} ), points.end() );
}
const impl::OpenPortal* impl::portalEntered( const limen::stl::vector<impl::OpenPortal>& open, const pod::Ray& ray, float distance, float& at ) {
	const impl::OpenPortal* nearest = NULL;
	for ( const auto& portal : open ) {
		if ( !portal.leads ) continue;
		const auto& p = portal.self;
		const auto n = normalOf( p );
		const float towards = limen::vector::dot( ray.direction, n ), from = limen::vector::dot( ray.origin - p.position, n );
		// into it, from in front of it
		if ( towards >= 0.0f || from < -ON_PLANE ) continue;
		const float t = std::max( 0.0f, -from / towards );
		if ( t > distance || ( nearest && t >= at ) ) continue;
		const auto local = localOf( p, ray.origin + ray.direction * t );
		if ( std::fabs( local.x ) > p.half.x || std::fabs( local.y ) > p.half.y ) continue;
		nearest = &portal;
		at = t;
	}
	return nearest;
}
