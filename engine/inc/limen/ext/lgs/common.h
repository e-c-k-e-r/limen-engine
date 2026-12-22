#pragma once
#if LIMEN_USE_LGS
#include <limen/config.h>
#include <limen/utils/mesh/mesh.h>
#include <limen/engine/graph/graph.h>

namespace impl {	
	// a dark engine unit is a foot; the art is scaled to that
	const float darkToMeters = 0.3048f;
	const float darkGravity = 32.0f * darkToMeters / 100.0f;
	typedef limen::Meshlet_T<limen::graph::mesh::Skinned, uint32_t> Meshlet;

	inline float findWrap( float x ) {
		return -64.0f * std::floor(x / 64.0f);
	};

	// light colour as the game computes it: portal_convert_hsb_to_rgb, ss2 branch
	inline pod::Vector3f hsbToRgb( float hue, float saturation ) {
		const float h = std::clamp( std::floor( ( hue + 1.0f / 48.0f ) * 24.0f ), 0.0f, 24.0f );
		float r, g, b;
		if ( h < 8.0f ) { r = 8.0f - h; g = h; b = 0.0f; }
		else if ( h < 16.0f ) { g = 16.0f - h; b = h - 8.0f; r = 0.0f; }
		else { b = 24.0f - h; r = h - 16.0f; g = 0.0f; }
		const float strongest = 1.0f / std::max( r, std::max( g, b ) );
		const float white = 1.0f - saturation;
		return { r * strongest * saturation + white, g * strongest * saturation + white, b * strongest * saturation + white };
	}

	inline pod::Vector3f convertPos_NewDark( const pod::Vector3f& v, float scale = impl::darkToMeters ) {
		return pod::Vector3f{ v.x, v.z, v.y } * scale;
	}
}
#endif