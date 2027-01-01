#include <limen/ext/valve/envmap.h>
#include <limen/ext/valve/water.h>
#include <algorithm>
#include <cmath>

ext::valve::Envmap ext::valve::envmapOf( const limen::stl::string& shader, const limen::stl::string& tint, float contrast ) {
	Envmap envmap;
	float read[3];
	if ( ext::valve::colorOf( tint, read ) ) {
		// (Source's SetEnvMapTintPixelShaderDynamicStateGammaToLinear: VertexLitGeneric and UnlitGeneric, and Refract's own)
		const bool srgb = shader == "vertexlitgeneric" || shader == "unlitgeneric" || shader == "refract";
		for ( int i = 0; i < 3; ++i ) envmap.tint[i] = srgb ? std::pow( read[i], 2.2f ) : read[i];
	}
	envmap.contrast = std::clamp( contrast, 0.0f, 1.0f );
	return envmap;
}
