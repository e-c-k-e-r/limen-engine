#include <limen/utils/mesh/lighting.h>
#include <limen/engine/graph/graph.h>
#include <limen/utils/math/matrix.h>
#include <limen/engine/light/behavior.h>
#include <algorithm>
#include <cmath>

uint8_t limen::mesh::lighting::displayedTable[1024];
namespace {
	struct Displayed {
		Displayed() {
			for ( int i = 0; i < 1024; ++i ) {
				const float root = i / limen::mesh::lighting::DISPLAYED_STEPS, light = root * root;
				limen::mesh::lighting::displayedTable[i] = (uint8_t) ( std::pow( light / ( 1.0f + light ), 1.0f / 2.2f ) * 255.0f + 0.5f );
			}
			limen::mesh::lighting::displayedTable[1023] = 255; // (the last: all that is brighter, to its limit)
		}
	} const displayed;

	// the light's falloff at a squared distance (the world's), and its window to nothing at its radius
	float falloff( const float a[3], float d2 ) {
		if ( a[0] + a[1] + a[2] <= 0.0f ) return 1.0f / ( 1.0f + d2 );
		const float d = std::max( std::sqrt( d2 ), 0.01f );
		return 1.0f / ( a[0] + a[1] * d + a[2] * d * d );
	}
	float windowed( float radius2, float d2 ) {
		if ( radius2 <= 0.0f ) return 1.0f;
		const float x = d2 / radius2;
		const float w = std::max( 0.0f, 1.0f - x * x );
		return w * w;
	}
}

namespace {
	// an area light as a point at its middle that sends as a lit surface does (the cosine from its axis, over its front), of its power times its area,
	// and as far as a disc of its area would light what is before it at its middle (1 / (area / pi + d^2)): what the shaders' exact sum over its
	// edges comes to past a few of its sizes; any other light as it is
	pod::Light asPoint( const pod::Light& l ) {
		if ( std::abs( l.type ) != limen::LightBehavior::AREA ) return l;
		pod::Light point = l;
		const float area = 4.0f * limen::vector::norm( l.across ) * limen::vector::norm( l.along );
		point.type = l.type < 0 ? -limen::LightBehavior::SPOT : limen::LightBehavior::SPOT;
		point.intensity = l.intensity * area;
		point.cosOuter = 0.0f; point.cosInner = 0.0f; point.exponent = 1.0f; point.lobe = 1.0f;
		point.attenuation[0] = area / 3.14159265358979f; point.attenuation[1] = 0.0f; point.attenuation[2] = 1.0f;
		point.range = l.range > 0.0f ? l.range + limen::vector::norm( l.across ) + limen::vector::norm( l.along ) : 0.0f;
		return point;
	}
	// what a light gives a draw within `radius` of `center`, the strongest of its colour's channels: 0, it does not reach it (an empty entry, off, past its range)
	float weightOf( const pod::Light& area, const pod::Vector3f& center, float radius ) {
		const pod::Light l = ::asPoint( area );
		if ( !( l.intensity > 0.0f ) ) return 0.0f;
		float weight = std::max( { l.color.x, l.color.y, l.color.z } ) * l.intensity;
		if ( std::abs( l.type ) == limen::LightBehavior::DIRECTIONAL ) return weight;
		const pod::Vector3f to = l.position - center;
		const float gap = std::max( std::sqrt( limen::mesh::lighting::dot( to, to ) ) - radius, 0.0f );
		if ( l.range > 0.0f && gap >= l.range ) return 0.0f;
		return weight * ::falloff( l.attenuation, gap * gap ) * ::windowed( l.range * l.range, gap * gap );
	}
}

int limen::mesh::Lighting::strongest( const pod::Light* all, size_t count, const pod::Vector3f& center, float radius, bool casting ) {
	int best = -1;
	float most = 0.0f;
	for ( size_t i = 0; i < count; ++i ) {
		if ( std::abs( all[i].type ) == 4 && all[i].cascadeNear > 0.0f ) continue;
		if ( casting && all[i].indexMap < 0 && all[i].indexMap != pod::Light::CASTS ) continue;
		const float weight = ::weightOf( all[i], center, radius );
		if ( weight > most ) { most = weight; best = (int) i; }
	}
	return best;
}

void limen::mesh::Lighting::choose( const pod::Light* all, size_t count, const pod::Matrix4f& model, const pod::Vector3f& center, float radius, bool moving, size_t most ) {
	size_t chosen[MOST];
	const size_t n = select( all, count, center, radius, moving, most, chosen );
	choose( all, chosen, n, model, center, radius );
}
size_t limen::mesh::Lighting::select( const pod::Light* all, size_t count, const pod::Vector3f& center, float radius, bool moving, size_t most, size_t out[MOST] ) {
	// the strongest at the draw, kept in order
	most = std::min( most, MOST );
	struct Chosen { size_t index; float weight; } chosen[MOST];
	size_t n = 0;
	for ( size_t i = 0; i < count; ++i ) {
		const auto& l = all[i];
		if ( moving && l.type >= 0 ) continue;
		if ( std::abs( l.type ) == limen::LightBehavior::DIRECTIONAL && l.cascadeNear > 0.0f ) continue;
		const float weight = ::weightOf( l, center, radius );
		if ( !( weight > 0.0f ) ) continue;
		size_t at = n < most ? n++ : most;
		while ( at > 0 && chosen[at - 1].weight < weight ) { if ( at < most ) chosen[at] = chosen[at - 1]; --at; }
		if ( at < most ) chosen[at] = { i, weight };
	}
	for ( size_t k = 0; k < n; ++k ) out[k] = chosen[k].index;
	return n;
}
void limen::mesh::Lighting::choose( const pod::Light* all, const size_t* chosen, size_t n, const pod::Matrix4f& model, const pod::Vector3f& center, float radius ) {
	lights.clear();
	shadowed = -1;
	cubed = false;
	for ( auto& face : cube ) face = {};
	const float sx = std::sqrt( model[0] * model[0] + model[1] * model[1] + model[2] * model[2] );
	scale = sx > 0.0f ? sx : 1.0f;
	scale2 = scale * scale;
	this->radius = radius;
	this->center = center; // (moved into its object's space below, when a light is chosen)
	if ( n == 0 ) return;
	const pod::Matrix4f inverse = limen::matrix::inverse( model );
	this->center = limen::matrix::multiply( inverse, center );
	lights.reserve( n );
	for ( size_t k = 0; k < n; ++k ) {
		const pod::Light l = ::asPoint( all[chosen[k]] );
		Light light;
		light.directional = std::abs( l.type ) == 4;
		light.position = limen::matrix::multiply( inverse, l.position );
		light.direction = limen::vector::normalize( limen::matrix::multiply( inverse, light.directional ? l.direction * -1.0f : l.direction, 0.0f ) );
		light.color = l.color * l.intensity;
		light.inverseRadius2 = l.range > 0.0f ? 1.0f / ( l.range * l.range ) : 0.0f;
		light.cosOuter = l.cosOuter; light.cosInner = l.cosInner; light.exponent = l.exponent; light.lobe = l.lobe > 0.0f;
		light.falloff = l.attenuation[0] + l.attenuation[1] + l.attenuation[2] > 0.0f;
		for ( int a = 0; a < 3; ++a ) light.attenuation[a] = l.attenuation[a];
		light.source = (int32_t) chosen[k];
		lights.emplace_back( light );
	}
}

bool limen::mesh::Lighting::same( const Lighting& other ) const {
	if ( lights.size() != other.lights.size() || shadowed != other.shadowed || scale != other.scale || scale2 != other.scale2 || cubed != other.cubed ) return false;
	for ( int f = 0; cubed && f < 6; ++f ) if ( cube[f] != other.cube[f] ) return false;
	for ( size_t k = 0; k < lights.size(); ++k ) {
		const auto& a = lights[k];
		const auto& b = other.lights[k];
		if ( a.position != b.position || a.direction != b.direction || a.color != b.color || a.inverseRadius2 != b.inverseRadius2 ) return false;
		if ( a.cosOuter != b.cosOuter || a.cosInner != b.cosInner || a.exponent != b.exponent || a.lobe != b.lobe || a.directional != b.directional || a.falloff != b.falloff ) return false;
		for ( int c = 0; c < 3; ++c ) if ( a.attenuation[c] != b.attenuation[c] ) return false;
	}
	return true;
}

namespace {
	// a world-axes cube read along a direction, as at() reads one by a normal
	pod::Vector3f readCube( const pod::Vector3f cube[6], const pod::Vector3f& d ) {
		const float wx = d.x * d.x, wy = d.y * d.y, wz = d.z * d.z;
		return cube[d.x >= 0.0f ? 0 : 1] * wx + cube[d.y >= 0.0f ? 2 : 3] * wy + cube[d.z >= 0.0f ? 4 : 5] * wz;
	}
}

void limen::mesh::Lighting::ambient( const pod::Vector3f world[6], const pod::Matrix4f& model ) {
	// (its object's axes in the world, each way: the world's cube read along them)
	for ( int axis = 0; axis < 3; ++axis ) {
		pod::Vector3f d = { model[axis * 4 + 0], model[axis * 4 + 1], model[axis * 4 + 2] };
		d = limen::vector::normalize( d );
		cube[axis * 2 + 0] += ::readCube( world, d );
		cube[axis * 2 + 1] += ::readCube( world, d * -1.0f );
	}
	cubed = true;
}
void limen::mesh::Lighting::ambient( const pod::Vector3f& color ) {
	for ( auto& face : cube ) face += color;
	cubed = true;
}

void limen::mesh::Lighting::simplify( Mode mode ) {
	if ( mode == Mode::VERTEX ) return;
	for ( auto& l : lights ) {
		if ( l.directional ) continue;
		const pod::Vector3f to = l.position - center;
		const float o2 = limen::mesh::lighting::dot( to, to );
		const float d2 = o2 * scale2;
		if ( mode == Mode::DIRECTIONAL && d2 < 4.0f * radius * radius ) continue; // (near: its light changes across the draw)
		// what it gives the centre, from where it is
		float k = 1.0f;
		if ( l.inverseRadius2 > 0.0f ) { const float x = d2 * l.inverseRadius2; const float w = std::max( 0.0f, 1.0f - x * x ); k *= w * w; }
		k *= l.falloff ? ::falloff( l.attenuation, d2 ) : 1.0f / ( 1.0f + d2 );
		const float inv = o2 > 0.0f ? 1.0f / std::sqrt( o2 ) : 0.0f;
		if ( l.cosOuter > -1.0f ) {
			const float cosAngle = -limen::mesh::lighting::dot( to, l.direction ) * inv;
			if ( cosAngle <= l.cosOuter ) k = 0.0f;
			else {
				if ( l.lobe ) k *= cosAngle;
				if ( cosAngle < l.cosInner ) k *= std::pow( ( cosAngle - l.cosOuter ) / ( l.cosInner - l.cosOuter ), l.exponent );
			}
		}
		l.color = l.color * k;
		l.direction = o2 > 0.0f ? to * inv : pod::Vector3f{ 0, 1, 0 };
		l.directional = true;
		l.inverseRadius2 = 0.0f; l.cosOuter = -1.0f; l.falloff = false;
	}
	if ( mode != Mode::AMBIENT ) return;
	// folded: a direction's light on the faces it looks at, by how far it looks along each
	for ( const auto& l : lights ) {
		const float* d = &l.direction.x;
		for ( int axis = 0; axis < 3; ++axis ) cube[axis * 2 + ( d[axis] >= 0.0f ? 0 : 1 )] += l.color * std::fabs( d[axis] );
	}
	if ( !lights.empty() ) cubed = true;
	lights.clear();
	shadowed = -1;
}
