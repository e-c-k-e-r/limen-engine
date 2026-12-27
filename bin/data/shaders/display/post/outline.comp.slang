#define COMPUTE 1

#include "../../common/macros.slangh"
#include "../../common/structs.slangh"
#include "../../common/portals.slangh"

// a post pass (engine.ext.vulkan.post): the editor's line round what is selected, where its pixels meet what is not it
// a pixel's `id` is its triangle's and its instance's (each one on), the instance's object is what is matched
#define TILE 16
#define REACH 4 // the widest line, in pixels

[[vk::binding(0, 0)]] Texture2DArray<uint4> samplerId;
[[vk::binding(1, 0)]] [[vk::image_format("rgba16f")]] RWTexture2DArray<float4> imageColor;

struct UBO {
	float4 colour; // as it is seen: through the tonemap and the gamma of
	float exposure;
	float gamma;
	float width; // in pixels at a scale of 1, up to REACH
	float scale; // (the Gui's)
	uint count; // of `selected`
	uint padding0;
	uint padding1;
	uint padding2;
	uint4 selected[16]; // the objects
};
[[vk::binding(2, 0)]] ConstantBuffer<UBO> ubo;
[[vk::binding(3, 0)]] StructuredBuffer<Instance, Std140DataLayout> instances;

#define SIDE ( TILE + 2 * REACH )
groupshared uint chosen[SIDE * SIDE];

bool isChosen( int2 pixel, uint layer, int2 size ) {
	if ( any( pixel < 0 ) || any( pixel >= size ) ) return false;
	const uint instance = idInstance( samplerId.Load( int4( pixel, layer, 0 ) ).y ); // (its view through a portal in its top bits)
	if ( instance == 0 || instance > instances.getCount() ) return false;
	const uint object = instances[instance - 1].objectID;
	for ( uint i = 0; i < min( ubo.count, 64 ); ++i ) if ( ubo.selected[i / 4][i % 4] == object ) return true;
	return false;
}

[shader("compute")]
[numthreads(TILE, TILE, 1)]
void main( uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID ) {
	uint width, height, layers;
	imageColor.GetDimensions( width, height, layers );
	const int2 size = int2( width, height );
	const uint layer = group.z;
	// what is chosen over the tile and as far round it as a line reaches, each pixel's looked up once
	const int2 origin = int2( group.xy ) * TILE - REACH;
	for ( uint i = local.y * TILE + local.x; i < SIDE * SIDE; i += TILE * TILE ) chosen[i] = isChosen( origin + int2( i % SIDE, i / SIDE ), layer, size ) ? 1 : 0;
	GroupMemoryBarrierWithGroupSync();

	const int2 pixel = int2( group.xy ) * TILE + int2( local.xy );
	if ( any( pixel >= size ) ) return;
	const int2 at = int2( local.xy ) + REACH;
	if ( chosen[at.y * SIDE + at.x] != 0 ) return;
	const float reach = clamp( ubo.width * max( ubo.scale, 1.0 ), 1.0, float( REACH ) );
	const int r = int( ceil( reach ) );
	float nearest = 1.0e9;
	for ( int y = -r; y <= r; ++y ) for ( int x = -r; x <= r; ++x ) if ( chosen[( at.y + y ) * SIDE + at.x + x] != 0 ) nearest = min( nearest, float( x * x + y * y ) );
	if ( nearest > reach * reach ) return;
	// (its outer half pixel fades, the edge isn't stepped)
	const float alpha = ubo.colour.a * saturate( reach + 0.5 - sqrt( nearest ) );
	const float3 seen = pow( saturate( ubo.colour.rgb ), float3( max( ubo.gamma, 1.0e-3 ) ) );
	const float3 colour = -log( 1.0 - min( seen, 0.999 ) ) / max( ubo.exposure, 1.0e-3 );
	const float4 was = imageColor[uint3( pixel, layer )];
	imageColor[uint3( pixel, layer )] = float4( lerp( was.rgb, colour, alpha ), was.a );
}
