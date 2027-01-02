#if LIMEN_USE_VALVE
#include <limen/ext/valve/texlight.h>
#include <cmath>

namespace {
	float dot( const pod::Vector3f& a, const pod::Vector3f& b ) { return a.x * b.x + a.y * b.y + a.z * b.z; }
	pod::Vector3f cross( const pod::Vector3f& a, const pod::Vector3f& b ) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
	// whether a point of the face's plane is within its outline, whichever way it winds (an edge's width of slack)
	bool within( const ext::valve::EmittingFace& face, const pod::Vector3f& point ) {
		bool ahead = false, behind = false;
		for ( size_t i = 0; i < face.points.size(); ++i ) {
			const auto& a = face.points[i];
			const auto& b = face.points[( i + 1 ) % face.points.size()];
			const pod::Vector3f edge = { b.x - a.x, b.y - a.y, b.z - a.z }, to = { point.x - a.x, point.y - a.y, point.z - a.z };
			const float side = dot( cross( edge, to ), face.normal ) / std::max( std::sqrt( dot( edge, edge ) ), 1.0e-6f );
			if ( side > 0.5f ) ahead = true;
			if ( side < -0.5f ) behind = true;
		}
		return face.points.size() >= 3 && !( ahead && behind );
	}
}

limen::stl::unordered_map<int32_t, pod::Vector3f> ext::valve::textureLights( const limen::stl::vector<EmittingFace>& faces, const limen::stl::vector<SurfaceEmitter>& emitters, size_t* unplaced ) {
	limen::stl::vector<pod::Vector3f> sent( faces.size(), pod::Vector3f{ 0, 0, 0 } );
	limen::stl::vector<bool> lit( faces.size(), false );
	size_t lost = 0;
	for ( const auto& emitter : emitters ) {
		bool placed = false;
		for ( size_t i = 0; i < faces.size() && !placed; ++i ) {
			const auto& face = faces[i];
			if ( face.points.empty() || dot( face.normal, emitter.normal ) < 0.99f ) continue;
			// (a patch's centre is on its face: VRAD's WindingCenter of the chopped winding)
			if ( std::abs( dot( face.normal, emitter.origin ) - dot( face.normal, face.points[0] ) ) > 1.0f || !::within( face, emitter.origin ) ) continue;
			sent[i] = { sent[i].x + emitter.intensity.x, sent[i].y + emitter.intensity.y, sent[i].z + emitter.intensity.z };
			lit[i] = placed = true;
		}
		if ( !placed ) ++lost;
	}
	if ( unplaced ) *unplaced = lost;
	// by key: what all its lit faces send over all their area
	limen::stl::unordered_map<int32_t, std::pair<pod::Vector3f, float>> sums;
	for ( size_t i = 0; i < faces.size(); ++i ) {
		if ( !lit[i] || !( faces[i].area > 0.0f ) ) continue;
		auto& sum = sums[faces[i].key];
		sum.first = { sum.first.x + sent[i].x, sum.first.y + sent[i].y, sum.first.z + sent[i].z };
		sum.second += faces[i].area;
	}
	limen::stl::unordered_map<int32_t, pod::Vector3f> radiance;
	constexpr float PI = 3.14159265f;
	for ( const auto& [key, sum] : sums ) radiance[key] = { PI * sum.first.x / sum.second, PI * sum.first.y / sum.second, PI * sum.first.z / sum.second };
	return radiance;
}

limen::stl::vector<ext::valve::LightRectangle> ext::valve::lightRectangles( const limen::stl::vector<EmittingFace>& faces, const limen::stl::unordered_map<int32_t, pod::Vector3f>& radiance ) {
	const auto scaled = []( const pod::Vector3f& v, float s ) { return pod::Vector3f{ v.x * s, v.y * s, v.z * s }; };
	const auto sum = []( const pod::Vector3f& a, const pod::Vector3f& b ) { return pod::Vector3f{ a.x + b.x, a.y + b.y, a.z + b.z }; };
	const auto length = []( const pod::Vector3f& v ) { return std::sqrt( ::dot( v, v ) ); };
	limen::stl::vector<LightRectangle> rectangles;
	for ( const auto& face : faces ) {
		const auto found = radiance.find( face.key );
		if ( found == radiance.end() || face.points.size() < 3 || !( face.area > 0.0f ) ) continue;
		// its longest edge's way and the one across it in its plane, its outline's extent along each
		pod::Vector3f u = { 1, 0, 0 };
		float longest = 0.0f;
		for ( size_t i = 0; i < face.points.size(); ++i ) {
			const auto& a = face.points[i];
			const auto& b = face.points[( i + 1 ) % face.points.size()];
			const pod::Vector3f edge = { b.x - a.x, b.y - a.y, b.z - a.z };
			const float l = length( edge );
			if ( l > longest ) { longest = l; u = scaled( edge, 1.0f / l ); }
		}
		const pod::Vector3f v = ::cross( face.normal, u );
		float lo[2] = { 1.0e30f, 1.0e30f }, hi[2] = { -1.0e30f, -1.0e30f };
		for ( const auto& p : face.points ) {
			const float a = ::dot( p, u ), b = ::dot( p, v );
			lo[0] = std::min( lo[0], a ); hi[0] = std::max( hi[0], a ); lo[1] = std::min( lo[1], b ); hi[1] = std::max( hi[1], b );
		}
		const float width = hi[0] - lo[0], height = hi[1] - lo[1];
		if ( !( width > 0.0f ) || !( height > 0.0f ) ) continue;
		LightRectangle r;
		const float depth = ::dot( face.points[0], face.normal );
		r.centre = sum( sum( scaled( u, ( lo[0] + hi[0] ) * 0.5f ), scaled( v, ( lo[1] + hi[1] ) * 0.5f ) ), scaled( face.normal, depth ) );
		r.normal = face.normal;
		r.across = scaled( u, width * 0.5f );
		r.along = scaled( v, height * 0.5f );
		r.radiance = scaled( found->second, std::min( face.area / ( width * height ), 1.0f ) );
		r.key = face.key;
		rectangles.emplace_back( r );
	}
	// two of one plane and radiance that share a whole side are one, until none do
	const auto near = []( float a, float b ) { return std::abs( a - b ) <= 0.1f; };
	for ( bool merged = true; merged; ) {
		merged = false;
		for ( size_t i = 0; i < rectangles.size() && !merged; ++i ) for ( size_t j = i + 1; j < rectangles.size() && !merged; ++j ) {
			auto& a = rectangles[i];
			const auto& b = rectangles[j];
			if ( ::dot( a.normal, b.normal ) < 0.999f || !near( ::dot( a.centre, a.normal ), ::dot( b.centre, a.normal ) ) ) continue;
			if ( std::abs( a.radiance.x - b.radiance.x ) + std::abs( a.radiance.y - b.radiance.y ) + std::abs( a.radiance.z - b.radiance.z ) > 1.0e-3f * ( a.radiance.x + a.radiance.y + a.radiance.z ) ) continue;
			// b's sides along a's axes, and where its middle is along them
			const pod::Vector3f ua = scaled( a.across, 1.0f / length( a.across ) ), va = scaled( a.along, 1.0f / length( a.along ) );
			if ( std::abs( ::dot( ua, b.across ) ) < 0.999f * length( b.across ) && std::abs( ::dot( ua, b.along ) ) < 0.999f * length( b.along ) ) continue;
			const bool turned = std::abs( ::dot( ua, b.across ) ) < 0.999f * length( b.across );
			const float bu = turned ? length( b.along ) : length( b.across ), bv = turned ? length( b.across ) : length( b.along );
			const float au = length( a.across ), av = length( a.along );
			const pod::Vector3f d = { b.centre.x - a.centre.x, b.centre.y - a.centre.y, b.centre.z - a.centre.z };
			const float du = ::dot( d, ua ), dv = ::dot( d, va );
			float nu = au, nv = av, cu = 0.0f, cv = 0.0f;
			if ( near( dv, 0.0f ) && near( av, bv ) && near( std::abs( du ), au + bu ) ) { nu = au + bu; cu = ( du > 0.0f ? -au + nu : au - nu ); }
			else if ( near( du, 0.0f ) && near( au, bu ) && near( std::abs( dv ), av + bv ) ) { nv = av + bv; cv = ( dv > 0.0f ? -av + nv : av - nv ); }
			else continue;
			a.centre = sum( sum( a.centre, scaled( ua, cu ) ), scaled( va, cv ) );
			a.across = scaled( ua, nu );
			a.along = scaled( va, nv );
			rectangles.erase( rectangles.begin() + j );
			merged = true;
		}
	}
	// `across` the longer
	for ( auto& r : rectangles ) if ( length( r.along ) > length( r.across ) ) std::swap( r.across, r.along );
	return rectangles;
}
#endif
