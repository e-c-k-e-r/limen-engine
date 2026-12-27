// pictures in the world: its texture times its colour, premultiplied as the forward pass blends: over what is behind by its alpha, added to it by its
// colour (no alpha left to cover it), or what is behind times twice its texel (Source's DecalModulate: its graphic blends by the colours' product,
// so grey, 0.5, leaves it; its alpha and colour's take it toward grey)
[[vk::constant_id(0)]] const uint BLEND = 0; // limen::renderer::WorldSprite::Blend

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

[shader("fragment")]
float4 main( FragmentInput input ) : SV_Target0 {
	// (drawn by a portal's view: only through its opening, and not where an opening shows another)
	if ( !portalKept( input.inFlags, input.inWorld ) ) discard;
	const float4 texel = samplerTexture.Sample( input.inUv );
	if ( BLEND == 2u ) {
		const float3 product = lerp( float3( 0.5, 0.5, 0.5 ), texel.rgb, texel.a * input.inColor.a );
		if ( all( abs( product - 0.5 ) < 0.002 ) ) discard;
		return float4( product, 1.0 );
	}
	const float alpha = texel.a * input.inColor.a;
	const float3 color = texel.rgb * input.inColor.rgb;
	// (added by its colour alone, as Source's additive sprites: a black ground adds nothing, and a one-bit alpha's edges would show)
	if ( BLEND == 1u ) {
		const float3 added = color * input.inColor.a;
		if ( !any( added > 0.004 ) ) discard;
		return float4( added, 0.0 );
	}
	if ( alpha < 0.004 ) discard;
	return float4( color * alpha, alpha );
}
