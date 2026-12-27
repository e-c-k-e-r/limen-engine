#include "../../common/macros.slangh"
#include "../../common/structs.slangh"

// slang can't size a uniform buffer array from a specialization constant, so it's always the max
[[vk::constant_id(0)]] const uint PASSES = 1;
// 0: offsets in world metres along camera right/up, 1: screen space (-1 to 1), constant size
[[vk::constant_id(1)]] const uint SCREEN = 0;

struct VertexInput {
	[[vk::location(0)]] float3 inPos;
	[[vk::location(1)]] float2 inUv;
	[[vk::location(2)]] float4 inColor;
	[[vk::location(3)]] float2 inOffset;
};

struct VertexOutput {
	float4 position : SV_Position;
	[[vk::location(0)]] float2 outUv;
	[[vk::location(1)]] float4 outColor;
	[[vk::location(2)]] nointerpolation uint outFlags; // the portal view it is drawn by (bits 8 on), not the portals' (bit 16: the sky's)
	[[vk::location(3)]] float3 outWorld;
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

#include "../../common/portals.slangh"
[[vk::binding(2, 0)]] ConstantBuffer<Portals> portals;

[shader("vertex")]
VertexOutput main( VertexInput input, uint viewIndex : SV_ViewID ) {
	VertexOutput output;

	uint viewportIndex = viewIndex;
	if ( PushConstant.aux == 1 ) viewportIndex += 2;

	output.outUv = input.inUv;
	output.outColor = input.inColor;

	// (a portal's view: its eye's; one past what there are draws nothing)
	const uint portal = PushConstant.aux >= PORTAL_AUX && PushConstant.aux < GHOST_AUX ? PushConstant.aux - PORTAL_AUX + 1 : 0;
	const float4x4 view = portal > 0 ? portals.views[min( portal - 1, 7u )].view : camera.viewport[viewportIndex].view;
	const float4x4 projection = camera.viewport[viewportIndex].projection;
	output.outFlags = ( portal << 8 ) | ( PushConstant.aux == 1 ? PORTAL_UNTESTED : 0u );
	output.outWorld = input.inPos.xyz;
	if ( SCREEN == 0 ) {
		// view rows are the camera's axes in the world, glyph y is down
		const float3 right = float3( view[0][0], view[0][1], view[0][2] );
		const float3 up = float3( view[1][0], view[1][1], view[1][2] );
		const float3 world = input.inPos.xyz + right * input.inOffset.x - up * input.inOffset.y;
		output.position = mul( projection, mul( view, float4( world, 1.0 ) ) );
	} else {
		float4 clipPos = mul( projection, mul( view, float4( input.inPos.xyz, 1.0 ) ) );
		clipPos.xy += input.inOffset * clipPos.w;
		output.position = clipPos;
	}
	if ( portal > portals.count.x ) output.position = float4( 0, 0, 0, 1 );
	return output;
}
