#include <limen/ext/valve/envmap.h>
#include <cstdio>
#include <cstring>
#include <algorithm>

float ext::valve::envmapTint( const limen::stl::string& value ) {
	if ( value.empty() ) return 1.0f;
	const bool bytes = value.find( '{' ) != limen::stl::string::npos; // {64 64 64}: of 255
	float sum = 0.0f; int count = 0;
	const char* at = value.c_str();
	while ( *at ) {
		if ( ( *at >= '0' && *at <= '9' ) || *at == '.' || *at == '-' ) {
			char* end = NULL;
			const float v = std::strtof( at, &end );
			if ( end == at ) { ++at; continue; }
			sum += v; ++count; at = end;
		} else ++at;
	}
	if ( count == 0 ) return 1.0f;
	return std::clamp( sum / float( count ) / ( bytes ? 255.0f : 1.0f ), 0.0f, 1.0f );
}

ext::valve::EnvmapMaterial ext::valve::envmapMaterial( float tint, float roughness, float metallicPerTint, float currentRoughness, float currentMetallic ) {
	EnvmapMaterial material;
	material.roughness = std::min( currentRoughness, roughness );
	material.metallic = std::max( currentMetallic, std::clamp( tint * metallicPerTint, 0.0f, 1.0f ) );
	return material;
}
