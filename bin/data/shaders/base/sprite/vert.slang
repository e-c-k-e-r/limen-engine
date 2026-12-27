// pictures in the world (limen::effect's sprites, decals, tracers): each corner in the world or turned to the eye that draws it, its texture's uv and its colour
#include "../../common/macros.slangh"
#include "../../common/structs.slangh"

// slang can't size a uniform buffer array from a specialization constant, so it's always the max
[[vk::constant_id(0)]] const uint PASSES = 1;

struct VertexInput {
	[[vk::location(0)]] float3 inPos;
	[[vk::location(1)]] float2 inUv;
	[[vk::location(2)]] float4 inColor;
	[[vk::location(3)]] float3 inOffset; // its corner from its middle (inPos) along the eye's right and up (z 1), or across and along inAxis (z 2); z 0: inPos is it
	[[vk::location(4)]] float3 inAxis;
};

struct VertexOutput {
	float4 position : SV_Position;
	[[vk::location(0)]] float2 outUv;
	[[vk::location(1)]] float4 outColor;
	[[vk::location(2)]] nointerpolation uint outFlags; // the portal view it is drawn by (bits 8 on), not the portals' (bit 16: a view model's)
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
	output.outUv = input.inUv;
	output.outColor = input.inColor;
	const float4x4 projection = camera.viewport[viewIndex].projection;
	// (a portal's view: its eye's; one past what there are draws nothing)
	const uint portal = PushConstant.aux >= PORTAL_AUX && PushConstant.aux < GHOST_AUX ? PushConstant.aux - PORTAL_AUX + 1 : 0;
	const float4x4 view = portal > 0 ? portals.views[min( portal - 1, 7u )].view : camera.viewport[viewIndex].view;
	// the view's rows are its eye's axes in the world (limen::renderer::cornersOf)
	float3 world = input.inPos.xyz;
	if ( input.inOffset.z > 0.5 ) {
		const float3 right = float3( view[0][0], view[0][1], view[0][2] ), up = float3( view[1][0], view[1][1], view[1][2] ), back = float3( view[2][0], view[2][1], view[2][2] );
		float3 x = right, y = up;
		if ( input.inOffset.z > 1.5 ) {
			const float3 eye = -( right * view[0][3] + up * view[1][3] + back * view[2][3] );
			const float3 across = cross( input.inAxis, eye - input.inPos.xyz );
			const float length = sqrt( dot( across, across ) );
			x = length > 1.0e-6 ? across / length : float3( 0 ); y = input.inAxis;
		}
		world += x * input.inOffset.x + y * input.inOffset.y;
	}
	output.position = mul( projection, mul( view, float4( world, 1.0 ) ) );
	if ( portal > portals.count.x ) output.position = float4( 0, 0, 0, 1 );
	output.outFlags = ( portal << 8 ) | ( PushConstant.aux == 2 ? PORTAL_UNTESTED : 0u );
	output.outWorld = world;
	// one in a view model's band (its muzzle's glow): its depth as the view model's own, its near 0.01 m over its distance (graph/base's VIEW_NEAR),
	// so the gun hides it where it is in front of it (by the eye's near it was ten times nearer: over all of the gun)
	if ( PushConstant.aux == 2 && projection[2][2] == 0.0 ) output.position.z = 0.01;
	return output;
}
