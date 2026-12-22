#include <limen/engine/gizmo/gizmo.h>
#include <limen/engine/gui/gui.h>

#include <algorithm>
#include <cmath>

namespace {
	using Mode = limen::gizmo::Mode;
	using Space = limen::gizmo::Space;
	constexpr float PI = 3.14159265358979f;
	const pod::Vector3f AXES[3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
	const pod::Vector4f COLOURS[3] = { { 0.92f, 0.28f, 0.28f, 1 }, { 0.42f, 0.85f, 0.3f, 1 }, { 0.3f, 0.52f, 1.0f, 1 } };
	const pod::Vector4f LIT = { 1.0f, 0.85f, 0.2f, 1 };

	pod::Vector2f flat( const pod::Vector3f& v ) { return { v.x, v.y }; }
	float wrap( float angle ) { while ( angle > PI ) angle -= 2.0f * PI; while ( angle < -PI ) angle += 2.0f * PI; return angle; }

	// an axis of the handles: the world's, or the transform's own (sizing is always its own)
	pod::Vector3f axisOf( const limen::gizmo::Gizmo& gizmo, const pod::Transform<>& world, int i ) {
		const bool own = gizmo.mode == Mode::SIZE || gizmo.space == Space::LOCAL;
		return own ? limen::vector::normalize( limen::quaternion::rotate( world.orientation, AXES[i] ) ) : AXES[i];
	}
	float toSegment( const pod::Vector2f& p, const pod::Vector2f& a, const pod::Vector2f& b ) {
		const pod::Vector2f ab = b - a;
		const float span = limen::vector::dot( ab, ab );
		const float t = span > 1.0e-6f ? std::clamp( limen::vector::dot( p - a, ab ) / span, 0.0f, 1.0f ) : 0.0f;
		return limen::vector::norm( p - ( a + ab * t ) );
	}
	bool inside( const pod::Vector2f& p, const pod::Vector2f ( &q )[4] ) {
		int sign = 0;
		for ( int k = 0; k < 4; ++k ) {
			const auto a = q[k], b = q[( k + 1 ) % 4];
			const float cross = ( b.x - a.x ) * ( p.y - a.y ) - ( b.y - a.y ) * ( p.x - a.x );
			const int s = cross > 0 ? 1 : cross < 0 ? -1 : 0;
			if ( s == 0 ) continue;
			if ( sign == 0 ) sign = s; else if ( s != sign ) return false;
		}
		return true;
	}
	// how far along the line (`at`, `axis`) is nearest the ray
	bool alongLine( const pod::Ray& ray, const pod::Vector3f& at, const pod::Vector3f& axis, float& t ) {
		const pod::Vector3f w = at - ray.origin;
		const float b = limen::vector::dot( axis, ray.direction );
		const float denominator = 1.0f - b * b;
		if ( std::fabs( denominator ) < 1.0e-5f ) return false; // looked at along it
		t = ( b * limen::vector::dot( ray.direction, w ) - limen::vector::dot( axis, w ) ) / denominator;
		return true;
	}
	bool onPlane( const pod::Ray& ray, const pod::Vector3f& at, const pod::Vector3f& normal, pod::Vector3f& hit ) {
		const float denominator = limen::vector::dot( normal, ray.direction );
		if ( std::fabs( denominator ) < 1.0e-5f ) return false;
		const float s = limen::vector::dot( normal, at - ray.origin ) / denominator;
		if ( s < 0.0f ) return false;
		hit = ray.origin + ray.direction * s;
		return true;
	}
	// the square in the plane across axis i: between a third and a half of an arm along the other two
	void square( const limen::gizmo::Gizmo& gizmo, const pod::Transform<>& world, int i, float length, pod::Vector3f ( &out )[4] ) {
		const auto a = axisOf( gizmo, world, ( i + 1 ) % 3 ) * length, b = axisOf( gizmo, world, ( i + 2 ) % 3 ) * length;
		const auto& o = world.position;
		out[0] = o + a * 0.3f + b * 0.3f; out[1] = o + a * 0.5f + b * 0.3f; out[2] = o + a * 0.5f + b * 0.5f; out[3] = o + a * 0.3f + b * 0.5f;
	}
	// a ring about axis i, as `count` points around it
	template<typename F> void ring( const limen::gizmo::Gizmo& gizmo, const pod::Transform<>& world, int i, float radius, int count, F each ) {
		const auto u = axisOf( gizmo, world, ( i + 1 ) % 3 ), v = axisOf( gizmo, world, ( i + 2 ) % 3 );
		for ( int k = 0; k <= count; ++k ) {
			const float angle = 2.0f * PI * k / count;
			each( k, world.position + ( u * std::cos( angle ) + v * std::sin( angle ) ) * radius );
		}
	}
}

pod::Ray limen::gizmo::View::ray( const pod::Vector2f& pixel ) const {
	const auto axes = limen::transform::axes( eye );
	const float x = 2.0f * pixel.x / size.x - 1.0f, y = 1.0f - 2.0f * pixel.y / size.y;
	// (an orthographic one's: all one way, each from where its pixel is, as far behind the eye as it sees)
	if ( height > 0 ) return pod::Ray{ eye.position + axes.right * ( x * height * 0.5f * aspect ) + axes.up * ( y * height * 0.5f ) - axes.forward * behind, axes.forward };
	const float tanY = std::tan( fov * 0.5f ), tanX = tanY * aspect;
	return pod::Ray{ eye.position, limen::vector::normalize( axes.forward + axes.right * ( x * tanX ) + axes.up * ( y * tanY ) ) };
}
pod::Vector3f limen::gizmo::View::project( const pod::Vector3f& point ) const {
	const auto axes = limen::transform::axes( eye );
	const pod::Vector3f v = point - eye.position;
	const float depth = limen::vector::dot( v, axes.forward ) + ( height > 0 ? behind : 0.0f );
	if ( depth <= 1.0e-5f ) return { 0, 0, depth };
	float x, y;
	if ( height > 0 ) { x = limen::vector::dot( v, axes.right ) / ( height * 0.5f * aspect ); y = limen::vector::dot( v, axes.up ) / ( height * 0.5f ); }
	else {
		const float tanY = std::tan( fov * 0.5f ), tanX = tanY * aspect;
		x = limen::vector::dot( v, axes.right ) / ( depth * tanX ); y = limen::vector::dot( v, axes.up ) / ( depth * tanY );
	}
	return { ( x + 1.0f ) * 0.5f * size.x, ( 1.0f - y ) * 0.5f * size.y, depth };
}
float limen::gizmo::View::pixel( const pod::Vector3f& point ) const {
	if ( height > 0 ) return height / size.y; // (an orthographic one's: as long anywhere)
	const float depth = std::max( limen::vector::dot( point - eye.position, limen::transform::axes( eye ).forward ), 1.0e-3f );
	return 2.0f * depth * std::tan( fov * 0.5f ) / size.y;
}

int limen::gizmo::hover( Gizmo& gizmo, const View& view, const pod::Transform<>& world, const pod::Vector2f& mouse ) {
	gizmo.hovered = NONE;
	const auto& o = world.position;
	const auto c = view.project( o );
	if ( c.z <= 0.0f ) return NONE;
	const float length = gizmo.length * view.pixel( o );
	const pod::Vector2f centre = flat( c );
	// the middle first: the arms start under it
	if ( gizmo.mode != Mode::TURN && limen::vector::norm( mouse - centre ) <= gizmo.reach * 1.5f ) return ( gizmo.hovered = CENTRE );
	int best = NONE;
	float nearest = gizmo.reach;
	for ( int i = 0; i < 3; ++i ) {
		if ( gizmo.mode == Mode::TURN ) {
			pod::Vector3f before = {};
			ring( gizmo, world, i, length, 48, [&]( int k, const pod::Vector3f& point ) {
				const auto q = view.project( point );
				if ( k > 0 && q.z > 0.0f && before.z > 0.0f ) { const float d = toSegment( mouse, flat( before ), flat( q ) ); if ( d < nearest ) { nearest = d; best = i; } }
				before = q;
			});
			continue;
		}
		const auto tip = view.project( o + axisOf( gizmo, world, i ) * length );
		if ( tip.z > 0.0f ) { const float d = toSegment( mouse, centre, flat( tip ) ); if ( d < nearest ) { nearest = d; best = i; } }
		if ( gizmo.mode == Mode::MOVE ) {
			pod::Vector3f corners[4];
			::square( gizmo, world, i, length, corners );
			pod::Vector2f q[4];
			bool front = true;
			for ( int k = 0; k < 4; ++k ) { const auto p = view.project( corners[k] ); front = front && p.z > 0.0f; q[k] = flat( p ); }
			// (one seen edge on, its plane through the eye, is a line over the arms: not one to take; an axis's view, an orthographic one's always, has two)
			float area = 0.0f;
			for ( int k = 0; k < 4; ++k ) area += q[k].x * q[( k + 1 ) % 4].y - q[( k + 1 ) % 4].x * q[k].y;
			const float side = limen::vector::norm( corners[1] - corners[0] ) / view.pixel( o );
			if ( front && std::fabs( area ) * 0.5f >= 0.1f * side * side && inside( mouse, q ) ) { nearest = 0.0f; best = YZ + i; }
		}
	}
	return ( gizmo.hovered = best );
}

bool limen::gizmo::begin( Gizmo& gizmo, const View& view, const pod::Transform<>& world, const pod::Vector2f& mouse ) {
	if ( hover( gizmo, view, world, mouse ) == NONE ) return false;
	gizmo.active = gizmo.hovered;
	gizmo.start = world;
	gizmo.pressed = mouse;
	gizmo.grabbed = {};
	const auto ray = view.ray( mouse );
	const auto& o = world.position;
	if ( gizmo.mode == Mode::MOVE || ( gizmo.mode == Mode::SIZE && gizmo.active < 3 ) ) {
		if ( gizmo.active < 3 ) { float t = 0.0f; ::alongLine( ray, o, axisOf( gizmo, world, gizmo.active ), t ); gizmo.grabbed = { t, 0, 0 }; }
		else {
			const auto normal = gizmo.active == CENTRE ? limen::transform::axes( view.eye ).forward : axisOf( gizmo, world, gizmo.active - YZ );
			pod::Vector3f hit = o;
			::onPlane( ray, o, normal, hit );
			gizmo.grabbed = hit - o;
		}
	} else if ( gizmo.mode == Mode::TURN ) {
		const auto axis = axisOf( gizmo, world, gizmo.active );
		const auto c = view.project( o );
		gizmo.turned = 0.0f;
		pod::Vector3f hit;
		gizmo.planar = std::fabs( limen::vector::dot( axis, ray.direction ) ) > 0.25f && ::onPlane( ray, o, axis, hit );
		gizmo.last = gizmo.planar ? hit - o : pod::Vector3f{ std::atan2( mouse.y - c.y, mouse.x - c.x ), 0, 0 };
	}
	return true;
}

pod::Transform<> limen::gizmo::drag( Gizmo& gizmo, const View& view, const pod::Vector2f& mouse, bool snapping ) {
	auto out = gizmo.start;
	if ( gizmo.active == NONE ) return out;
	auto snap = [&]( float v, float step ) { return snapping && step > 0.0f ? std::round( v / step ) * step : v; };
	const auto ray = view.ray( mouse );
	const auto& o = gizmo.start.position;
	const auto c = view.project( o );
	switch ( gizmo.mode ) {
		case Mode::MOVE: {
			if ( gizmo.active < 3 ) {
				const auto axis = axisOf( gizmo, gizmo.start, gizmo.active );
				float t = 0.0f;
				if ( ::alongLine( ray, o, axis, t ) ) out.position = o + axis * snap( t - gizmo.grabbed.x, gizmo.snaps[0] );
			} else {
				const auto normal = gizmo.active == CENTRE ? limen::transform::axes( view.eye ).forward : axisOf( gizmo, gizmo.start, gizmo.active - YZ );
				pod::Vector3f hit;
				if ( ::onPlane( ray, o, normal, hit ) ) {
					pod::Vector3f delta = hit - o - gizmo.grabbed;
					if ( snapping ) for ( int i = 0; i < 3; ++i ) { const auto axis = axisOf( gizmo, gizmo.start, i ); const float along = limen::vector::dot( delta, axis ); delta += axis * ( snap( along, gizmo.snaps[0] ) - along ); }
					out.position = o + delta;
				}
			}
		} break;
		case Mode::TURN: {
			// the point of the ring that was taken follows the mouse on the ring's plane; seen edge on, by the screen's angle about the middle the way the ring's points go round
			const auto axis = axisOf( gizmo, gizmo.start, gizmo.active );
			pod::Vector3f hit;
			if ( gizmo.planar ) {
				if ( ::onPlane( ray, o, axis, hit ) ) {
					const auto now = hit - o;
					gizmo.turned += std::atan2( limen::vector::dot( axis, limen::vector::cross( gizmo.last, now ) ), limen::vector::dot( gizmo.last, now ) );
					gizmo.last = now;
				}
			} else {
				const float now = std::atan2( mouse.y - c.y, mouse.x - c.x );
				const float facing = limen::vector::dot( axis, limen::transform::axes( view.eye ).forward ) > 0.0f ? -1.0f : 1.0f;
				gizmo.turned += wrap( now - gizmo.last.x ) * facing;
				gizmo.last.x = now;
			}
			const float angle = snap( gizmo.turned, gizmo.snaps[1] );
			out.orientation = limen::quaternion::normalize( limen::quaternion::multiply( limen::quaternion::axisAngle( axis, angle ), gizmo.start.orientation ) );
		} break;
		case Mode::SIZE: {
			const pod::Vector2f centre = flat( c );
			if ( gizmo.active == CENTRE ) {
				const float factor = snap( limen::vector::norm( mouse - centre ) / std::max( limen::vector::norm( gizmo.pressed - centre ), 1.0f ), gizmo.snaps[2] );
				out.scale = gizmo.start.scale * std::max( factor, 0.01f );
			} else {
				// as far out along its axis as the mouse is, over where it was taken: twice as far is twice the size
				float t = 0.0f;
				if ( std::fabs( gizmo.grabbed.x ) > 1.0e-5f && ::alongLine( ray, o, axisOf( gizmo, gizmo.start, gizmo.active ), t ) ) {
					const float factor = snap( t / gizmo.grabbed.x, gizmo.snaps[2] );
					out.scale[gizmo.active] = gizmo.start.scale[gizmo.active] * std::max( factor, 0.01f );
				}
			}
		} break;
	}
	return out;
}

void limen::gizmo::end( Gizmo& gizmo ) { gizmo.active = NONE; }

void limen::gizmo::draw( const Gizmo& gizmo, const View& view, const pod::Transform<>& world, float toGui ) {
	const auto& o = world.position;
	const auto c = view.project( o );
	if ( c.z <= 0.0f ) return;
	const float length = gizmo.length * view.pixel( o );
	auto at = [&]( const pod::Vector3f& p ) { const auto q = view.project( p ); return pod::Vector2f{ q.x * toGui, q.y * toGui }; };
	auto lit = [&]( int handle ) { return gizmo.active == handle || ( gizmo.active == NONE && gizmo.hovered == handle ); };
	auto colour = [&]( int handle, int axis ) { return lit( handle ) ? LIT : COLOURS[axis]; };
	const pod::Vector2f centre = at( o );
	const float width = 2.5f;

	// the far ones first, the near ones over them
	int order[3] = { 0, 1, 2 };
	float depth[3];
	for ( int i = 0; i < 3; ++i ) depth[i] = view.project( o + axisOf( gizmo, world, i ) * length ).z;
	std::sort( order, order + 3, [&]( int a, int b ) { return depth[a] > depth[b]; } );

	for ( int i : order ) {
		const auto axis = axisOf( gizmo, world, i );
		if ( gizmo.mode == Mode::TURN ) {
			pod::Vector2f before = {};
			float beforeDepth = 0.0f;
			ring( gizmo, world, i, length, 64, [&]( int k, const pod::Vector3f& point ) {
				const auto q = view.project( point );
				const pod::Vector2f p = { q.x * toGui, q.y * toGui };
				if ( k > 0 && q.z > 0.0f && beforeDepth > 0.0f ) {
					auto tint = colour( i, i );
					if ( ( q.z + beforeDepth ) * 0.5f > c.z ) tint.w = 0.3f; // its far half
					limen::gui::line( before, p, width, tint );
				}
				before = p; beforeDepth = q.z;
			});
			continue;
		}
		const auto tip = at( o + axis * length );
		limen::gui::line( centre, tip, width, colour( i, i ) );
		if ( gizmo.mode == Mode::MOVE ) {
			// its head
			const auto base = at( o + axis * ( length * 0.82f ) );
			pod::Vector2f along = tip - base;
			const float size = limen::vector::norm( along );
			if ( size > 1.0e-3f ) {
				const pod::Vector2f side = pod::Vector2f{ -along.y, along.x } * ( 5.0f / size );
				limen::gui::quad( tip, base + side, base - side, base - side, colour( i, i ) );
			}
			// the square of the plane across it
			pod::Vector3f corners[4];
			::square( gizmo, world, i, length, corners );
			auto fill = colour( YZ + i, i );
			fill.w = lit( YZ + i ) ? 0.6f : 0.3f;
			limen::gui::quad( at( corners[0] ), at( corners[1] ), at( corners[2] ), at( corners[3] ), fill );
		} else {
			const float box = 4.5f;
			limen::gui::rect( { tip.x - box, tip.y - box, box * 2.0f, box * 2.0f }, colour( i, i ) );
		}
	}
	if ( gizmo.mode != Mode::TURN ) {
		const float box = 4.0f;
		const pod::Vector4f white = lit( CENTRE ) ? LIT : pod::Vector4f{ 0.9f, 0.9f, 0.9f, 0.9f };
		limen::gui::rect( { centre.x - box, centre.y - box, box * 2.0f, box * 2.0f }, white );
	}
}
