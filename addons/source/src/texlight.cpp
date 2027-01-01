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
#endif
