// particles moved on the GPU drawn from their places (ext::vulkan::particles): each a quad turned to the eye that draws it (a portal view's too) or along
// its way, its colour and size by its life's share gone, its frame of its picture's sheet; base/sprite's fragment shader draws it
#include "../../common/macros.slangh"
#include "../../common/structs.slangh"
#include "../../common/particles.slangh"

[[vk::constant_id(0)]] const uint PASSES = 1;

struct VertexInput {
	[[vk::location(0)]] float3 inPos; // its corner (x, y: -1 or 1), its place (z)
};
struct VertexOutput {
	float4 position : SV_Position;
	[[vk::location(0)]] float2 outUv;
	[[vk::location(1)]] float4 outColor;
	[[vk::location(2)]] nointerpolation uint outFlags; // the portal view it is drawn by (bits 8 on)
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
[[vk::binding(4, 0)]] StructuredBuffer<float4> emitter;
[[vk::binding(5, 0)]] StructuredBuffer<float4> particles;

[shader("vertex")]
VertexOutput main( VertexInput input, uint viewIndex : SV_ViewID ) {
	VertexOutput output;
	const uint slot = uint( input.inPos.z + 0.5 );
	const float2 corner = input.inPos.xy;
	const float4 a = particles[slot * 2u], b = particles[slot * 2u + 1u];
	const uint portal = PushConstant.aux >= PORTAL_AUX && PushConstant.aux < GHOST_AUX ? PushConstant.aux - PORTAL_AUX + 1 : 0;
	output.outFlags = portal << 8;
	output.outUv = float2( 0 ); output.outColor = float4( 0 ); output.outWorld = float3( 0 );
	output.position = float4( 0, 0, 0, 1 );
	if ( b.w <= 0.0 || ( portal > 0 && portal > portals.count.x ) ) return output;

	const bool local = ( asuint( emitter[EMITTER_FLAGS].x ) & 2u ) != 0u;
	const float4x4 model = particleMatrix( emitter, EMITTER_MODEL );
	const float3 at = local ? mul( model, float4( a.xyz, 1.0 ) ).xyz : a.xyz;
	const float3 velocity = local ? mul( model, float4( b.xyz, 0.0 ) ).xyz : b.xyz;
	const float t = saturate( a.w / b.w );
	const float4 size = emitter[EMITTER_SIZE], sheet = emitter[EMITTER_SHEET];
	output.outColor = lerp( emitter[EMITTER_COLOR_START], emitter[EMITTER_COLOR_END], t );
	// its frame: round and round by its fps, else over its life, else (fps below 0) its own at random (by its place and its life, which it keeps);
	// the corner's place in that cell (its rows from the top) of its sheet's region
	const uint columns = max( uint( sheet.x ), 1u ), rows = max( uint( sheet.y ), 1u ), frames = columns * rows;
	const uint own = particleHash( slot * 0x9E3779B9u ^ asuint( b.w ) );
	const uint frame = sheet.z < 0.0 ? own % frames : sheet.z > 0.0 ? uint( a.w * sheet.z ) % frames : min( frames - 1u, uint( t * float( frames ) ) );
	const float2 cell = float2( float( frame % columns ), float( frame / columns ) );
	const float4 region = emitter[EMITTER_REGION];
	output.outUv = region.xy + ( cell + float2( corner.x * 0.5 + 0.5, 0.5 - corner.y * 0.5 ) ) / float2( float( columns ), float( rows ) ) * ( region.zw - region.xy );

	const float4x4 projection = camera.viewport[viewIndex].projection;
	const float4x4 view = portal > 0 ? portals.views[min( portal - 1, 7u )].view : camera.viewport[viewIndex].view;
	// the view's rows are its eye's axes in the world (base/sprite's)
	const float3 right = float3( view[0][0], view[0][1], view[0][2] ), up = float3( view[1][0], view[1][1], view[1][2] ), back = float3( view[2][0], view[2][1], view[2][2] );
	const float half = lerp( size.x, size.y, t ) * 0.5, across = half * sheet.w;
	float3 x = right * across, y = up * half;
	const float speed = sqrt( dot( velocity, velocity ) );
	if ( size.w > 1.5 ) {
		// lying level, facing up, turned about up at random
		const float turn = float( particleHash( own ) & 0xFFFFu ) / 65535.0 * 6.28318530718;
		x = float3( cos( turn ), 0, sin( turn ) ) * across;
		y = float3( -sin( turn ), 0, cos( turn ) ) * half;
	} else if ( size.w > 0.5 && speed > 1.0e-4 ) {
		// along its way, stretched by how fast it goes, its face to the eye
		const float3 eye = -( right * view[0][3] + up * view[1][3] + back * view[2][3] );
		const float3 axis = velocity / speed;
		const float3 side = cross( axis, eye - at );
		const float length = sqrt( dot( side, side ) );
		x = length > 1.0e-6 ? side / length * across : float3( 0 );
		y = axis * ( half + size.z * speed * 0.5 );
	}
	const float3 world = at + x * corner.x + y * corner.y;
	output.outWorld = world;
	output.position = mul( projection, mul( view, float4( world, 1.0 ) ) );
	return output;
}
