#if LIMEN_USE_VALVE
#include <limen/ext/valve/falloff.h>
#include <algorithm>
#include <cmath>

ext::valve::LightFalloff ext::valve::lightFalloff( float constant, float linear, float quadratic, float fifty, float zero ) {
	LightFalloff out;
	if ( fifty > 0.0f ) {
		// VRAD SetLightFalloffParams: quadratic of 1 / falloff through 1, 2 at fifty, 256 at zero percent
		if ( zero < fifty ) zero = 2.0f * fifty;
		const float x1 = 0.0f, y1 = 1.0f, x2 = fifty, x3 = zero, y3 = 256.0f;
		float a = 0.0f, b = 1.0f, c = 0.0f;
		for ( float blend = 0.0f; blend <= 1.0f; blend += 0.05f ) {
			const float y2 = ( 1.0f - blend ) * 2.0f + blend * ( y1 + ( y3 - y1 ) * ( x2 - x1 ) / ( x3 - x1 ) );
			const float det = ( x1 - x2 ) * ( x1 - x3 ) * ( x2 - x3 );
			a = ( x3 * ( -y1 + y2 ) + x2 * ( y1 - y3 ) + x1 * ( -y2 + y3 ) ) / det;
			b = ( x3 * x3 * ( y1 - y2 ) + x1 * x1 * ( y2 - y3 ) + x2 * x2 * ( -y1 + y3 ) ) / det;
			c = ( x1 * x3 * ( -x1 + x3 ) * y2 + x2 * x2 * ( x3 * y1 - x1 * y3 ) + x2 * ( -( x3 * x3 * y1 ) + x1 * x1 * y3 ) ) / det;
			if ( 2.0f * a + b >= 0.0f ) break;
		}
		const float v50 = c + fifty * ( b + fifty * a );
		const float rescale = v50 != 0.0f ? 2.0f / v50 : 1.0f;
		out.quadratic = a * rescale; out.linear = b * rescale; out.constant = c * rescale;
		out.scale = 1.0f;
		out.keyed = true;
		return out;
	}
	constant = std::max( constant, 0.0f ); linear = std::max( linear, 0.0f ); quadratic = std::max( quadratic, 0.0f );
	// no attenuation keys is not given, the editor default is quadratic only
	if ( constant == 0.0f && linear == 0.0f && quadratic == 0.0f ) return out;
	if ( constant == 0.0f && linear == 0.0f && quadratic == 1.0f ) return out;
	out.constant = constant; out.linear = linear; out.quadratic = quadratic;
	out.scale = constant + 100.0f * linear + 10000.0f * quadratic;
	out.keyed = true;
	return out;
}

float ext::valve::lightRange( const LightFalloff& falloff, float cutoff, float limit ) {
	auto at = [&]( float d ) { d = std::max( d, 1.0f ); return 1.0f / ( falloff.constant + falloff.linear * d + falloff.quadratic * d * d ); };
	if ( at( limit ) > cutoff ) return limit;
	float low = 1.0f, high = limit;
	for ( int i = 0; i < 40; ++i ) { const float mid = 0.5f * ( low + high ); if ( at( mid ) > cutoff ) low = mid; else high = mid; }
	return high;
}
#endif
