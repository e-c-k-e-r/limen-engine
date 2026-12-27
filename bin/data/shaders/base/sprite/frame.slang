// a portal's frame (limen::renderer::WorldSprite with a ramp; Portal's PortalRefract, stage 2: the fire round the rim of its opening): a noise picture
// scrolled two ways, each read through the other, put through a row of colours; flames from a little outside the opening's oval (its 1.075, seen
// toward its quad's corners only: the quad is the opening, as Portal's) to a third of the way in, thicker below; an unpaired portal's hole filled with
// them (its static). Drawn over what is behind by its alpha, premultiplied

[[vk::binding(1, 0)]] Sampler2D samplerTexture; // the noise
[[vk::binding(4, 0)]] Sampler2D samplerRamp; // the colours, dark to bright

#include "../../common/portals.slangh"
[[vk::binding(3, 0)]] ConstantBuffer<Portals> portals;
#include "../../common/portalclip.slangh"

struct FragmentInput {
	[[vk::location(0)]] float2 inUv; // 0 to 1 over its quad, v down
	[[vk::location(1)]] float4 inColor; // x how bright, y how open, z its static, w the time
	[[vk::location(2)]] nointerpolation uint inFlags;
	[[vk::location(3)]] float3 inWorld;
};

float linearstep( float lo, float hi, float x ) { return saturate( ( x - lo ) / ( hi - lo ) ); }

[shader("fragment")]
float4 main( FragmentInput input ) : SV_Target0 {
	if ( !portalKept( input.inFlags, input.inWorld ) ) discard;
	// (a view drawn through an opening does not show the frame of the portal it comes out of: that is the opening it is seen through)
	const uint portal = ( input.inFlags >> 8 ) & 0xFFu;
	if ( portals.count.x > 0 && portal > 0 && portal < GHOST_TAG ) {
		const PortalView v = portals.views[portal - 1];
		const float3 x = mul( v.back, float4( input.inWorld, 1.0 ) ).xyz - v.centre.xyz;
		const float u = dot( x, v.right.xyz ) / dot( v.right.xyz, v.right.xyz ), w = dot( x, v.up.xyz ) / dot( v.up.xyz, v.up.xyz );
		if ( abs( dot( x, v.normal.xyz ) ) < 0.05 && u * u + w * w < 1.3 ) discard;
	}

	const float OUTER = 0.075, INNER = OUTER * 4.0;
	const float2 base = input.inUv;
	const float2 uv = base; // (the opening's oval at 1)
	const float open = smoothstep( 0.0, 1.0, saturate( input.inColor.y ) ), hole = open * open;
	const float2 stretched = uv * 2.0 - 1.0;
	const float distance = length( stretched );
	const float cutout = step( distance, hole );

	const float outerMask = ( 1.0 - linearstep( hole, hole + OUTER, distance ) ) * ( 1.0 - cutout );
	const float innerMask = linearstep( hole - INNER, hole, distance ) * cutout;
	const float active = saturate( 1.0 - input.inColor.z );
	float mask = ( innerMask + outerMask ) * max( saturate( open * 2.5 ), 1.0 - active );

	// the noise, scrolled one way and the other (as Portal's vertex shader: a third of its size, 0.0275 a second)
	const float scroll = input.inColor.w * 0.0275;
	const float2 noiseUv = ( ( base - 0.5 ) / max( saturate( input.inColor.y ) + 0.001, 0.001 ) + 0.5 ) * 0.3;
	const float4 one = samplerTexture.Sample( noiseUv + float2( scroll, 0.0 ) );
	const float4 two = samplerTexture.Sample( ( noiseUv - float2( scroll, 0.0 ) ).yx - one.rg * 0.02 );
	const float4 again = samplerTexture.Sample( noiseUv + float2( scroll, 0.0 ) - two.rg * 0.02 );
	float noise = ( again.g + two.g ) * 0.5;
	const float activeWithNoise = smoothstep( 0.0, noise, active );

	const float SOFTNESS = 0.875;
	const float border = 1.0 - smoothstep( mask - SOFTNESS, mask + SOFTNESS, noise );
	noise = border;
	mask *= border;
	const float alpha = saturate( mask + cutout * ( 1.0 - activeWithNoise ) ) * 1.5;
	// brighter below (Portal's: v down)
	const float shift = pow( uv.y, 1.5 ) * 0.8 + 0.2;
	// (its colours as Source reads them: sRGB made linear; kept off the row's far end, which a repeating sampler would wrap onto its dark start)
	const float3 ramp = samplerRamp.Sample( float2( clamp( pow( noise, 0.5 ) * shift * alpha, 0.01, 0.99 ), 0.5 ) ).rgb;
	const float3 flame = pow( ramp, float3( 2.2 ) ) * input.inColor.x;
	const float covered = saturate( alpha );
	if ( covered < 0.004 ) discard;
	return float4( flame * covered, covered );
}
