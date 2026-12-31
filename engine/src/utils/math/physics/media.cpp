#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <algorithm>
#include <cmath>

uint32_t limen::physics::addMedium( limen::physics::World& world, const pod::Medium& medium ) {
	std::lock_guard<std::mutex> lock( world.media.mutex );
	pod::Medium added = medium;
	added.id = world.media.next++;
	world.media.list.emplace_back( added );
	return added.id;
}
uint32_t limen::physics::addMedium( limen::Object& object, pod::Medium medium ) {
	medium.owner = &object;
	return limen::physics::addMedium( limen::physics::getWorld(), medium );
}
void limen::physics::removeMedium( limen::physics::World& world, uint32_t id ) {
	std::lock_guard<std::mutex> lock( world.media.mutex );
	auto& list = world.media.list;
	list.erase( std::remove_if( list.begin(), list.end(), [&]( const pod::Medium& m ) { return m.id == id; } ), list.end() );
}
void limen::physics::removeMedia( limen::physics::World& world, const void* owner ) {
	std::lock_guard<std::mutex> lock( world.media.mutex );
	auto& list = world.media.list;
	list.erase( std::remove_if( list.begin(), list.end(), [&]( const pod::Medium& m ) { return m.owner == owner; } ), list.end() );
}
void limen::physics::removeMedia( limen::Object& object ) {
	limen::physics::removeMedia( limen::physics::getWorld(), &object );
}
bool limen::physics::findLadder( const pod::PhysicsBody& body, float reach, pod::Medium& out ) {
	if ( !body.world ) return false;
	std::lock_guard<std::mutex> lock( body.world->media.mutex );
	const auto& b = body.bounds;
	float best = reach;
	bool found = false;
	for ( const auto& m : body.world->media.list ) {
		if ( m.kind != pod::Medium::CLIMB ) continue;
		if ( b.min.y < m.min.y - 0.5f || b.min.y > m.max.y + 1.5f ) continue;
		const float dx = std::max( { m.min.x - b.max.x, b.min.x - m.max.x, 0.0f } ), dz = std::max( { m.min.z - b.max.z, b.min.z - m.max.z, 0.0f } );
		const float distance = std::sqrt( dx * dx + dz * dz );
		if ( distance > best ) continue;
		best = distance; out = m; found = true;
	}
	return found;
}
bool limen::physics::mediumOf( const limen::physics::World& world, uint32_t id, pod::Medium& out ) {
	std::lock_guard<std::mutex> lock( const_cast<limen::physics::World&>( world ).media.mutex );
	for ( const auto& m : world.media.list ) if ( m.id == id ) { out = m; return true; }
	return false;
}
bool limen::physics::waterAt( const limen::physics::World& world, const pod::Vector3f& point, pod::Medium& out, float above ) {
	std::lock_guard<std::mutex> lock( const_cast<limen::physics::World&>( world ).media.mutex );
	bool found = false;
	for ( const auto& m : world.media.list ) {
		if ( m.kind != pod::Medium::WATER ) continue;
		if ( point.x < m.min.x || point.x > m.max.x || point.z < m.min.z || point.z > m.max.z || point.y < m.min.y || point.y >= std::min( m.surface, m.max.y ) + above ) continue;
		out = m; found = true;
		break;
	}
	return found;
}

float limen::physics::volume( const pod::PhysicsBody& body ) {
	const auto& c = body.collider;
	// of the shape as big as its scale makes it (pod::Collider)
	const auto scale = impl::getTransform( body ).scale;
	switch ( c.type ) {
		case pod::ShapeType::AABB: {
			const auto d = ( c.aabb.max - c.aabb.min ) * scale;
			return std::abs( d.x * d.y * d.z );
		}
		case pod::ShapeType::OBB: {
			const auto e = impl::scaledObb( c.obb, scale ).extent;
			return std::abs( 8.0f * e.x * e.y * e.z );
		}
		case pod::ShapeType::SPHERE: {
			const float r = impl::scaledRadius( c.sphere.radius, scale );
			return 4.0f / 3.0f * float( M_PI ) * r * r * r;
		}
		case pod::ShapeType::CAPSULE: {
			const float r = impl::scaledRadius( c.capsule.radius, scale ), length = 2.0f * limen::vector::norm( c.capsule.up * scale );
			return float( M_PI ) * r * r * length + 4.0f / 3.0f * float( M_PI ) * r * r * r;
		}
		case pod::ShapeType::CONVEX_HULL: if ( c.convexHull.mesh ) {
			// its pieces' own (each closed: the tetrahedra its triangles make with one of its points sum to it), not its box's: a tipped turret's
			// box held twenty times its volume, and goo threw it thirty metres up
			float total = 0.0f;
			for ( const auto& view : c.convexHull.mesh->buffer_views ) {
				if ( view.vertex.count < 4 ) continue;
				const auto& indices = view["index"];
				const auto& positions = view["position"];
				const auto apex = limen::mesh::fetchVertex( view, positions, 0 );
				float piece = 0.0f;
				for ( size_t i = 0, slots = limen::mesh::triangleSlots( view ); i < slots; ++i ) {
					if ( !limen::mesh::isTriangle( view, indices, i ) ) continue;
					const auto tri = limen::mesh::fetchTriangle( view, indices, positions, i );
					piece += limen::vector::dot( tri.points[0] - apex, limen::vector::cross( tri.points[1] - apex, tri.points[2] - apex ) ) / 6.0f;
				}
				total += std::abs( piece );
			}
			if ( total > 0.0f ) return total * std::abs( scale.x * scale.y * scale.z );
		} [[fallthrough]];
		default: {
			const auto d = body.bounds.max - body.bounds.min;
			return 0.5f * std::abs( d.x * d.y * d.z );
		}
	}
}

void impl::applyMedia( pod::PhysicsBody& body, float dt ) {
	body.water = {};
	body.ladder = {};
	if ( !body.world ) return;
	const auto& list = body.world->media.list;
	if ( list.empty() ) return;

	const auto& b = body.bounds;
	const pod::Vector3f centre = ( b.min + b.max ) * 0.5f;
	const float height = std::max( b.max.y - b.min.y, 1.0e-3f );
	const pod::Medium* water = NULL;
	for ( const auto& m : list ) {
		if ( m.kind == pod::Medium::WATER ) {
			// in a medium by where its centre is across and how much of its height is under the surface
			if ( centre.x < m.min.x || centre.x > m.max.x || centre.z < m.min.z || centre.z > m.max.z ) continue;
			const float top = std::min( m.surface, m.max.y ), bottom = std::max( b.min.y, m.min.y );
			if ( b.min.y >= top || b.max.y <= m.min.y ) continue;
			const float submerged = std::clamp( ( std::min( top, b.max.y ) - bottom ) / height, 0.0f, 1.0f );
			if ( submerged <= body.water.submerged ) continue;
			water = &m;
			body.water.kind = pod::Medium::WATER;
			body.water.submerged = submerged;
			body.water.depth = top - centre.y;
			body.water.surface = top;
			body.water.flow = m.flow;
			body.water.id = m.id;
		} else if ( m.kind == pod::Medium::CLIMB ) {
			if ( b.max.x < m.min.x || b.min.x > m.max.x || b.max.y < m.min.y || b.min.y > m.max.y || b.max.z < m.min.z || b.min.z > m.max.z ) continue;
			const float inside = std::clamp( ( std::min( b.max.y, m.max.y ) - std::max( b.min.y, m.min.y ) ) / height, 0.0f, 1.0f );
			if ( body.ladder.kind == pod::Medium::CLIMB && inside <= body.ladder.submerged ) continue;
			body.ladder.kind = pod::Medium::CLIMB;
			body.ladder.submerged = inside;
			body.ladder.normal = m.normal;
			body.ladder.centre = ( m.min + m.max ) * 0.5f;
			body.ladder.id = m.id;
		}
	}
	if ( !water || body.inverseMass == 0.0f ) return;

	// buoyancy: the weight of the displaced water, up, at the middle of the submerged part
	// a character floats lighter (0.85, head and shoulders are out): none while wading under 0.4 in, its weight at 0.85, up to 1.3 past that
	const pod::Vector3f g = limen::physics::getGravity( body );
	if ( !limen::vector::isValid( g ) ) return;
	const float s = body.water.submerged;
	const float mass = 1.0f / body.inverseMass;
	const bool character = ( body.collider.category & pod::Collider::CATEGORY_CHARACTER ) != 0;
	const pod::Vector3f force = character ? g * ( -mass * std::clamp( ( s - 0.4f ) / 0.45f, 0.0f, 1.3f ) ) : g * ( -water->density * limen::physics::volume( body ) * s );
	const float top = body.water.surface, bottom = std::max( b.min.y, water->min.y );
	const pod::Vector3f at = { centre.x, 0.5f * ( std::min( top, b.max.y ) + bottom ), centre.z };
	body.forceAccumulator += force;
	body.torqueAccumulator += limen::vector::cross( at - impl::getPosition( body, true ), force );
	(void) dt;
}

void impl::dampInMedia( pod::PhysicsBody& body, float dt ) {
	if ( body.water.kind != pod::Medium::WATER || !body.world ) return;
	const pod::Medium* water = NULL;
	for ( const auto& m : body.world->media.list ) if ( m.id == body.water.id ) { water = &m; break; }
	if ( !water ) return;
	const float s = body.water.submerged;
	const float k = 1.0f - std::exp( -water->drag * s * dt );
	body.velocity -= ( body.velocity - water->flow ) * k;
	body.angularVelocity *= std::exp( -water->angularDrag * s * dt );
}
