#include <limen/engine/portal/views.h>
#include <limen/engine/portal/behavior.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/engine/graph/graph.h>
#include <limen/utils/time/time.h>
#include <limen/engine/object/object.h>
#include <algorithm>

namespace {
	// an open portal: its partner and what passing it does
	struct Pair { pod::Portal from, to; pod::Transform<> through; };
	limen::stl::vector<Pair> pairsOf( const limen::stl::vector<pod::Portal>& portals ) {
		limen::stl::vector<Pair> pairs;
		for ( const auto& p : portals ) {
			if ( !p.partner || p.partner == p.id ) continue;
			for ( const auto& q : portals ) if ( q.id == p.partner ) { pairs.emplace_back( Pair{ p, q, limen::physics::through( p, q ) } ); break; }
		}
		return pairs;
	}
	pod::Vector3f along( const pod::Portal& p, const pod::Vector3f& axis ) { return limen::quaternion::rotate( p.orientation, axis ); }
	// its opening is in front of `eye` and not wholly past one side of what `clip` (projection * view) sees
	bool seen( const pod::Portal& p, const pod::Vector3f& eye, const pod::Matrix4f& clip ) {
		if ( limen::vector::dot( eye - p.position, ::along( p, { 0, 0, 1 } ) ) <= 0.0f ) return false;
		const auto right = ::along( p, { p.half.x, 0, 0 } ), up = ::along( p, { 0, p.half.y, 0 } );
		uint32_t outside[4] = {}, behind = 0;
		for ( const float x : { -1.0f, 1.0f } ) for ( const float y : { -1.0f, 1.0f } ) {
			const auto corner = p.position + right * x + up * y;
			const auto c = limen::matrix::multiply( clip, pod::Vector4f{ corner.x, corner.y, corner.z, 1.0f } );
			if ( c.w <= 0.0f ) { ++behind; continue; }
			outside[0] += c.x < -c.w; outside[1] += c.x > c.w; outside[2] += c.y < -c.w; outside[3] += c.y > c.w;
		}
		if ( behind == 4 ) return false;
		for ( const auto n : outside ) if ( n == 4 ) return false;
		return true;
	}
	pod::Matrix4f matrixOf( const pod::Transform<>& t ) { return limen::transform::model( t ); }
	pod::Vector3f applied( const pod::Transform<>& t, const pod::Vector3f& p ) { return t.position + limen::quaternion::rotate( t.orientation, p ); }

	// an entity's drawn objects: its own, its model's nodes'
	void objectsOf( limen::Object& entity, limen::stl::vector<limen::renderer::ObjectId>& objects ) {
		if ( const auto object = limen::graph::objectOf( &entity ) ) objects.emplace_back( object );
		if ( !limen::graph::instanceOf( entity ) ) return;
		const auto& model = limen::graph::modelOf( entity );
		for ( int32_t i = 0; i < (int32_t) model.nodes.size(); ++i ) {
			if ( model.nodes[i].mesh < 0 ) continue;
			const auto object = limen::graph::objectOf( entity, i );
			if ( object && std::find( objects.begin(), objects.end(), object ) == objects.end() ) objects.emplace_back( object );
		}
	}
	// each view's projection * view, by the openings it is seen through, this frame and the one before (what moved through it)
	limen::stl::unordered_map<uint64_t, pod::Matrix4f> before, now;
}

limen::renderer::ViewPortals limen::portal::views( const pod::Matrix4f& view, const pod::Matrix4f& projection, const pod::Vector3f& eye, uint32_t depth ) {
	limen::renderer::ViewPortals out;
	const auto pairs = ::pairsOf( limen::physics::getPortals( limen::physics::getWorld() ) );
	now.clear();
	// the camera's, then each view's in turn: what it sees through the portals in front of it
	struct Seer { uint32_t index; pod::Matrix4f view; pod::Vector3f eye; uint64_t key; uint32_t level; };
	limen::stl::vector<Seer> seers = { Seer{ 0, view, eye, 0x9E3779B97F4A7C15ull, 0 } };
	for ( size_t at = 0; at < seers.size() && out.count < limen::renderer::ViewPortals::MAX; ++at ) {
		const auto seer = seers[at];
		const auto clip = projection * seer.view;
		for ( const auto& pair : pairs ) {
			if ( out.count >= limen::renderer::ViewPortals::MAX ) break;
			if ( !::seen( pair.from, seer.eye, clip ) ) continue;
			const auto back = ::matrixOf( limen::transform::inverse( pair.through ) );
			const auto there = ::applied( pair.through, seer.eye );
			auto& v = out.views[out.count];
			v.view = seer.view * back;
			v.back = back;
			v.eye = { there.x, there.y, there.z, (float) seer.index };
			v.parentEye = { seer.eye.x, seer.eye.y, seer.eye.z, 0.0f };
			const auto& p = pair.from;
			// (as wide as it has opened out: the view grows with its frame, both portals' least)
			const auto openOf = []( const pod::Portal& x ) { return x.owner ? limen::portal::openness( *(const limen::Object*) x.owner ) : 1.0f; };
			const float open = std::max( 0.02f, std::min( openOf( p ), openOf( pair.to ) ) );
			const auto right = ::along( p, { p.half.x * open, 0, 0 } ), up = ::along( p, { 0, p.half.y * open, 0 } ), normal = ::along( p, { 0, 0, 1 } );
			v.centre = { p.position.x, p.position.y, p.position.z, p.rectangle ? 1.0f : 0.0f }; // (w: its shape)
			v.right = { right.x, right.y, right.z, 0.0f };
			v.up = { up.x, up.y, up.z, 0.0f };
			v.normal = { normal.x, normal.y, normal.z, 0.0f };
			const uint64_t key = ( seer.key ^ ( uint64_t( p.id ) * 0x100000001B3ull ) ) * 0x9E3779B97F4A7C15ull;
			const auto seenNow = projection * v.view;
			const auto it = before.find( key );
			v.previous = it != before.end() ? it->second : seenNow;
			now[key] = seenNow;
			++out.count;
			if ( seer.level + 1 < depth ) seers.emplace_back( Seer{ out.count, v.view, there, key, seer.level + 1 } );
		}
	}
	before.swap( now );
	out.eye = { eye.x, eye.y, eye.z, 1.0f };
	// what is halfway through a portal, drawn again where it comes out
	for ( const auto& in : limen::physics::getPortalOccupants( limen::physics::getWorld() ) ) {
		auto* entity = in.uid ? limen::Entity::find( in.uid ) : nullptr;
		if ( !entity ) continue;
		const Pair* pair = NULL;
		for ( const auto& p : pairs ) if ( p.from.id == in.from ) pair = &p;
		if ( !pair ) continue;
		limen::stl::vector<limen::renderer::ObjectId> objects;
		::objectsOf( entity->as<limen::Object>(), objects );
		const auto& p = pair->from;
		const auto right = ::along( p, { p.half.x, 0, 0 } ), up = ::along( p, { 0, p.half.y, 0 } ), normal = ::along( p, { 0, 0, 1 } );
		const auto exit = ::along( pair->to, { 0, 0, 1 } );
		for ( const auto object : objects ) {
			if ( out.ghosts >= limen::renderer::ViewPortals::GHOSTS ) break;
			auto& g = out.ghost[out.ghosts++];
			g.through = ::matrixOf( pair->through );
			g.centre = { p.position.x, p.position.y, p.position.z, 0.0f };
			g.right = { right.x, right.y, right.z, 0.0f };
			g.up = { up.x, up.y, up.z, 0.0f };
			g.normal = { normal.x, normal.y, normal.z, 0.0f };
			g.exit = { exit.x, exit.y, exit.z, limen::vector::dot( exit, pair->to.position ) };
			g.object = object;
		}
	}
	return out;
}
bool limen::portal::through( const pod::Vector3f& eye, uint32_t in, pod::Matrix4f& back, pod::Vector3f& moved ) {
	if ( !in ) return false;
	for ( const auto& pair : ::pairsOf( limen::physics::getPortals( limen::physics::getWorld() ) ) ) {
		const auto& p = pair.from;
		if ( p.id != in ) continue;
		const auto local = limen::quaternion::rotate( limen::quaternion::inverse( p.orientation ), eye - p.position );
		if ( local.z >= 0.0f || local.z < -p.depth || std::fabs( local.x ) > p.half.x || std::fabs( local.y ) > p.half.y ) return false;
		back = ::matrixOf( limen::transform::inverse( pair.through ) );
		moved = ::applied( pair.through, eye );
		return true;
	}
	return false;
}
