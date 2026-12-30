#include <limen/ext/valve/water.h>
#include <cstdlib>
#include <cmath>
#include <algorithm>

bool ext::valve::isWater( const limen::stl::string& shader, int compileWater, bool hasAboveWater ) {
	return shader == "water" || compileWater != 0 || hasAboveWater;
}

bool ext::valve::colorOf( const limen::stl::string& value, float out[3], float most ) {
	const bool bytes = value.find( '{' ) != limen::stl::string::npos; // {25 25 15}: of 255
	int count = 0;
	const char* at = value.c_str();
	while ( *at && count < 3 ) {
		if ( ( *at >= '0' && *at <= '9' ) || *at == '.' || *at == '-' ) {
			char* end = NULL;
			const float v = std::strtof( at, &end );
			if ( end == at ) { ++at; continue; }
			out[count++] = std::clamp( v / ( bytes ? 255.0f : 1.0f ), 0.0f, most );
			at = end;
		} else ++at;
	}
	return count == 3;
}

ext::valve::Water ext::valve::water( const limen::stl::string& color, const limen::stl::string& fogColor, float fogEnd, bool above ) {
	Water result;
	result.above = above;
	float c[3];
	if ( colorOf( color, c ) ) for ( int i = 0; i < 3; ++i ) result.tint[i] = c[i];
	if ( colorOf( fogColor, c ) ) for ( int i = 0; i < 3; ++i ) result.fogColor[i] = c[i];
	result.fogEnd = ( fogEnd > 0.0f ? fogEnd : 150.0f ) * 0.0254f;
	for ( int i = 0; i < 3; ++i ) result.absorption[i] = -std::log( std::max( result.fogColor[i], 1.0e-3f ) ) / result.fogEnd;
	return result;
}
