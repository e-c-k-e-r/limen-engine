#pragma once
#if UF_USE_LGS
#include <uf/config.h>
#include <uf/utils/mesh/mesh.h>
#include <uf/engine/graph/graph.h>

namespace impl {	
	// a dark engine unit is a foot; the art is scaled to that
	const float darkToMeters = 0.3048f;
	const float darkGravity = 32.0f * darkToMeters / 100.0f;
	typedef uf::Meshlet_T<uf::graph::mesh::Skinned, uint32_t> Meshlet;

	inline float findWrap( float x ) {
		return -64.0f * std::floor(x / 64.0f);
	};

	inline pod::Vector3f hsvToRgb(float h, float s, float v) {
		if (s <= 0.0f) return {v, v, v};

		h = std::fmod(h, 1.0f) * 6.0f;
		int i = (int)std::floor(h);
		float f = h - (float)i;

		float p = v * (1.0f - s);
		float q = v * (1.0f - s * f);
		float t = v * (1.0f - s * (1.0f - f));

		switch (i) {
			case 0: return {v, t, p};
			case 1: return {q, v, p};
			case 2: return {p, v, t};
			case 3: return {p, q, v};
			case 4: return {t, p, v};
			default: return {v, p, q};
		}
	}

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