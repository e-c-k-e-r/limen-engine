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
	output.position = mul( camera.viewport[viewIndex].projection, mul( camera.viewport[viewIndex].view, float4( input.inPos.xyz, 1.0 ) ) );
	return output;
}
