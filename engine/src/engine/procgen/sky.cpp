#include <limen/engine/procgen/sky.h>

#include <algorithm>
#include <cmath>

namespace {
	float smooth( float a, float b, float x ) {
		const float t = std::clamp( ( x - a ) / ( b - a ), 0.0f, 1.0f );
		return t * t * ( 3.0f - 2.0f * t );
	}
	uint32_t scatter( uint32_t x ) { x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return x; }
}

pod::Vector3f limen::procgen::skyDirection( size_t layer, float s, float t ) {
	switch ( layer ) {
		case 0: return { 1.0f, -t, -s };
		case 1: return { -1.0f, -t, s };
		case 2: return { s, 1.0f, t };
		case 3: return { s, -1.0f, -t };
		case 4: return { s, -t, 1.0f };
		default: return { -s, -t, -1.0f };
	}
}

limen::procgen::Sky limen::procgen::skyAt( float hour ) {
	Sky sky;
	const float angle = ( hour - 6.0f ) / 12.0f * 3.14159265f;
	pod::Vector3f sun = { std::cos( angle ), std::sin( angle ), 0.3f * std::sin( angle ) };
	const float length = limen::vector::norm( sun );
	sun = { sun.x / length, sun.y / length, sun.z / length };
	sky.sun = sun; sky.moon = { -sun.x, -sun.y, -sun.z };

	const float day = smooth( -0.15f, 0.3f, sun.y );
	const float glow = std::exp( -( sun.y / 0.22f ) * ( sun.y / 0.22f ) ); // the sun at the horizon
	sky.top = limen::vector::mix( pod::Vector3f{ 0.01f, 0.02f, 0.07f }, { 0.20f, 0.45f, 0.95f }, day );
	sky.top = limen::vector::mix( sky.top, { 0.30f, 0.30f, 0.55f }, glow * 0.5f );
	sky.bottom = limen::vector::mix( pod::Vector3f{ 0.03f, 0.04f, 0.11f }, { 0.75f, 0.90f, 1.00f }, day );
	sky.bottom = limen::vector::mix( sky.bottom, { 1.00f, 0.55f, 0.30f }, glow * 0.7f );
	sky.ambient = limen::vector::mix( pod::Vector3f{ 0.09f, 0.10f, 0.19f }, { 0.55f, 0.55f, 0.60f }, day );
	sky.ambient = limen::vector::mix( sky.ambient, { 0.45f, 0.35f, 0.32f }, glow * 0.4f );

	sky.sunColour = limen::vector::mix( pod::Vector3f{ 1.0f, 0.55f, 0.30f }, { 1.0f, 0.96f, 0.88f }, smooth( 0.0f, 0.45f, sun.y ) );
	sky.sunPower = 0.9f * smooth( -0.05f, 0.25f, sun.y );
	sky.moonColour = { 0.60f, 0.70f, 1.00f };
	sky.moonPower = 0.12f * smooth( -0.05f, 0.25f, sky.moon.y );
	return sky;
}

void limen::procgen::paintSky( uint32_t size, const Sky& sky, limen::stl::vector<uint8_t>& pixels ) {
	pixels.assign( (size_t) size * size * 6 * 4, 255 );
	const float sunCos = std::cos( 4.0f * 3.14159265f / 180.0f ), moonCos = std::cos( 3.0f * 3.14159265f / 180.0f );
	const float night = 1.0f - smooth( -0.15f, 0.1f, sky.sun.y );
	const float flat = std::sqrt( sky.sun.x * sky.sun.x + sky.sun.z * sky.sun.z );
	for ( size_t layer = 0; layer < 6; ++layer ) for ( uint32_t j = 0; j < size; ++j ) for ( uint32_t i = 0; i < size; ++i ) {
		auto d = skyDirection( layer, 2.0f * ( (float) i + 0.5f ) / (float) size - 1.0f, 2.0f * ( (float) j + 0.5f ) / (float) size - 1.0f );
		const float length = limen::vector::norm( d );
		d = { d.x / length, d.y / length, d.z / length };
		const float up = std::clamp( d.y, 0.0f, 1.0f );
		pod::Vector3f c = limen::vector::mix( sky.bottom, sky.top, std::pow( up, 0.6f ) );
		const float across = flat > 0.0001f ? std::max( 0.0f, ( d.x * sky.sun.x + d.z * sky.sun.z ) / ( flat * std::max( std::sqrt( d.x * d.x + d.z * d.z ), 0.0001f ) ) ) : 0.0f;
		const float low = std::exp( -( d.y / 0.25f ) * ( d.y / 0.25f ) ) * std::pow( across, 3.0f ) * std::exp( -( sky.sun.y / 0.3f ) * ( sky.sun.y / 0.3f ) );
		c = limen::vector::mix( c, { 1.0f, 0.7f, 0.4f }, std::min( low, 1.0f ) * 0.6f );
		if ( night > 0.0f && d.y > 0.05f && ( scatter( (uint32_t) ( ( layer * size + j ) * size + i ) ) & 0x1ff ) == 0 ) c = limen::vector::mix( c, { 1.0f, 1.0f, 0.9f }, night * 0.8f );
		if ( limen::vector::dot( d, sky.sun ) >= sunCos ) c = sky.sunColour;
		else if ( limen::vector::dot( d, sky.moon ) >= moonCos ) c = limen::vector::mix( c, sky.moonColour, 0.9f * night );
		uint8_t* out = &pixels[( ( layer * size + j ) * size + i ) * 4];
		out[0] = (uint8_t) std::clamp( c.x * 255.0f + 0.5f, 0.0f, 255.0f );
		out[1] = (uint8_t) std::clamp( c.y * 255.0f + 0.5f, 0.0f, 255.0f );
		out[2] = (uint8_t) std::clamp( c.z * 255.0f + 0.5f, 0.0f, 255.0f );
	}
}
