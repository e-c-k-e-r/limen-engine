// pictures in the world (limen::effect's sprites, decals, tracers): corners already in the world, its texture's uv and its colour
#include "../../common/macros.slangh"
#include "../../common/structs.slangh"

// slang can't size a uniform buffer array from a specialization constant, so it's always the max
[[vk::constant_id(0)]] const uint PASSES = 1;

struct VertexInput {
	[[vk::location(0)]] float3 inPos;
	[[vk::location(1)]] float2 inUv;
	[[vk::location(2)]] float4 inColor;
};

struct VertexOutput {
	float4 position : SV_Position;
	[[vk::location(0)]] float2 outUv;
	[[vk::location(1)]] float4 outColor;
};

struct PushBlock {
	uint pass;
	uint draw;
	uint aux;
};
[[vk::push_constant]] ConstantBuffer<PushBlock> PushConstant;

struct Camera {
	Viewport viewport[6];
};
[[vk::binding(0, 0)]] ConstantBuffer<Camera> camera;

[shader("vertex")]
VertexOutput main( VertexInput input, uint viewIndex : SV_ViewID ) {
	VertexOutput output;
	output.outUv = input.inUv;
	output.outColor = input.inColor;
	const float4x4 projection = camera.viewport[viewIndex].projection;
	output.position = mul( projection, mul( camera.viewport[viewIndex].view, float4( input.inPos.xyz, 1.0 ) ) );
	// one in a view model's band (its muzzle's glow): its depth as the view model's own, its near 0.01 m over its distance (graph/base's VIEW_NEAR),
	// so the gun hides it where it is in front of it (by the eye's near it was ten times nearer: over all of the gun)
	if ( PushConstant.aux == 2 && projection[2][2] == 0.0 ) output.position.z = 0.01;
	return output;
}
