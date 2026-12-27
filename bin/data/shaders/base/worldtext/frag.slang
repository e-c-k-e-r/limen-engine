[[vk::binding(1, 0)]] Sampler2D samplerTexture;

#include "../../common/portals.slangh"
[[vk::binding(3, 0)]] ConstantBuffer<Portals> portals;
#include "../../common/portalclip.slangh"

struct FragmentInput {
	[[vk::location(0)]] float2 inUv;
	[[vk::location(1)]] float4 inColor;
	[[vk::location(2)]] nointerpolation uint inFlags;
	[[vk::location(3)]] float3 inWorld;
};

// signed distance glyphs, 0.5 at the outline, the edge is below that out to EDGE
static const float EDGE = 0.30;

// how much of the pixel is past `edge`: four samples (text far away has many texels to a pixel)
float coverage( float2 uv, float edge ) {
	const float2 dx = ddx( uv ) * 0.354, dy = ddy( uv ) * 0.354;
	const float soft = max( 0.7 * fwidth( samplerTexture.Sample( uv ).r ), 0.01 );
	float sum = 0.0;
	sum += smoothstep( edge - soft, edge + soft, samplerTexture.Sample( uv + dx + dy ).r );
	sum += smoothstep( edge - soft, edge + soft, samplerTexture.Sample( uv + dx - dy ).r );
	sum += smoothstep( edge - soft, edge + soft, samplerTexture.Sample( uv - dx + dy ).r );
	sum += smoothstep( edge - soft, edge + soft, samplerTexture.Sample( uv - dx - dy ).r );
	return sum * 0.25;
}

[shader("fragment")]
float4 main( FragmentInput input ) : SV_Target0 {
	// (drawn by a portal's view: only through its opening, and not where an opening shows another)
	if ( !portalKept( input.inFlags, input.inWorld ) ) discard;
	// a negative alpha is a glyph's edge, drawn under every fill
	const bool edge = input.inColor.a < 0.0;
	const float alpha = edge ? -input.inColor.a * coverage( input.inUv, EDGE ) : input.inColor.a * coverage( input.inUv, 0.5 );
	if ( alpha < 0.004 ) discard;
	return float4( ( edge ? float3( 0, 0, 0 ) : input.inColor.rgb ) * alpha, alpha ); // (the forward pass blends premultiplied)
}
