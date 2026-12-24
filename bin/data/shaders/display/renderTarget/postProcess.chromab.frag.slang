[[vk::binding(0, 0)]] Sampler2D samplerColor;

struct UBO {
	float curTime;
	float gamma;
	float exposure;
	uint flags; // display(): a frame or the Gui's, and the swapchain's encoding
	float white;
};
[[vk::binding(1, 0)]] ConstantBuffer<UBO> ubo;

#define TEXTURES 1

#include "../../common/macros.slangh"
#include "../../common/structs.slangh"
#include "../../common/functions.slangh"

struct FragmentInput {
	[[vk::location(0)]] float2 inUv;
	[[vk::location(1)]] nointerpolation uint inPass;
};

float2 barrelDistortion(float2 coord, float amt) {
	float2 cc = coord - 0.5;
	float dist = dot(cc, cc);
	return coord + cc * dist * amt;
}

float sat( float t ) {
	return clamp( t, 0.0, 1.0 );
}

float linterp( float t ) {
	return sat( 1.0 - abs( 2.0*t - 1.0 ) );
}

float remap( float t, float a, float b ) {
	return sat( (t - a) / (b - a) );
}

float4 spectrumOffset( float t ) {
	float4 ret;
	float lo = step(t,0.5);
	float hi = 1.0-lo;
	float w = linterp( remap( t, 1.0/6.0, 5.0/6.0 ) );
	ret = float4(lo,1.0,hi, 1.) * float4(1.0-w, w, 1.0-w, 1.);

	return pow( ret, float4(1.0/2.2) );
}

static const float MAX_DISTORT = 0.125;
static const int ITERATIONS = 32;
static const float ITERATIONS_RECIP = 1.0 / float(ITERATIONS);

[shader("fragment")]
float4 main( FragmentInput input ) : SV_Target0 {
	uint colorWidth, colorHeight, colorLevels;
	samplerColor.GetDimensions(0, colorWidth, colorHeight, colorLevels);
	const float2 screenResolution = float2(colorWidth, colorHeight);
	const float2 uv = (input.inUv.xy); // * 2.0 - 1.0);

	float4 colorSigma = float4(0.0);
	float4 wSigma = float4(0.0);	
	for ( uint i=0; i < ITERATIONS;++i ) {
		float t = float(i) * ITERATIONS_RECIP;
		float4 w = spectrumOffset( t );
		wSigma += w;
		colorSigma += w * samplerColor.Sample(barrelDistortion(uv, MAX_DISTORT * t * 0.6 ));
	}

	float4 outColor = colorSigma / wSigma;

	outColor = display(outColor, ubo.flags, ubo.exposure, ubo.gamma, ubo.white);
	return outColor;
}
