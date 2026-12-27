#define COMPUTE 1
#define SPD 1

#include "../../common/macros.slangh"
#include "../../common/structs.slangh"
#include "../../common/functions.slangh"

[[vk::constant_id(0)]] const uint MIPS = 6;

struct PushBlock {
	uint mips;
	uint numWorkGroups;
	uint workGroupOffset;
};
[[vk::push_constant]] ConstantBuffer<PushBlock> PushConstant_;


[[vk::binding(0, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> imageColor;
[[vk::binding(1, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> imageBright; // yucky, needed for making things happy
[[vk::binding(2, 0)]] [[vk::image_format("rgba16f")]] globallycoherent RWTexture2D<float4> outImage[MIPS];

struct UBO {
	float threshold;
	float smoothness;
	uint size;
	float scale; // how strong (the final add's)

	float weights[32];
};
[[vk::binding(3, 0)]] ConstantBuffer<UBO> ubo;

float3 applySoftKnee(float3 color, float luminance) {
	float rq = clamp(luminance - ubo.threshold + ubo.smoothness, 0.0, 2.0 * ubo.smoothness);
	rq = (rq * rq) / (4.0 * ubo.smoothness + 0.0001);

	float value = max(rq, luminance - ubo.threshold);

	return color * (value / (max(luminance, 0.0001)));
}

// first level: mean of four Karis averages per texel
groupshared float4 tile[33 * 33];

[shader("compute")]
[numthreads(16, 16, 1)]
void main( uint3 groupID : SV_GroupID, uint3 local : SV_GroupThreadID ) {
	if ( PushConstant_.mips < 2 ) return;
	const int2 size = imageSizeXY(imageColor);
	const int2 origin = int2(groupID.xy) * 32;
	const uint index = local.y * 16 + local.x;

	for ( uint i = index; i < 33 * 33; i += 256 ) {
		const int2 q = origin + int2(i % 33, i / 33);
		// sample color if in bound, else black
		const float3 color = q.x < size.x && q.y < size.y ? imageColor[q].rgb : float3(0.0);
		const float b = luma(color);
		tile[i] = float4(applySoftKnee(color, b), b);
	}
	GroupMemoryBarrierWithGroupSync();

	const int2 texel = int2(groupID.xy) * 16 + int2(local.xy);
	const int2 first = max(size >> 1, int2(1));
	if ( texel.x >= first.x || texel.y >= first.y ) return;

	float3 c[3][3];
	float b[3][3];
	[unroll] for ( int y = 0; y < 3; ++y ) {
		[unroll] for ( int x = 0; x < 3; ++x ) {
			const float4 v = tile[(local.y * 2 + y) * 33 + local.x * 2 + x];
			c[y][x] = v.rgb;
			b[y][x] = v.a;
		}
	}

	// mip 0 not stored, the upsample reads it from the frame (was 40 MB of writes)

	// karis luma weighted average of each block, and their mean
	float3 sum = float3(0.0);
	[unroll] for ( int y = 0; y < 2; ++y ) {
		[unroll] for ( int x = 0; x < 2; ++x ) {
			const float w0 = 1.0 / (b[y][x] + 1.0);
			const float w1 = 1.0 / (b[y][x + 1] + 1.0);
			const float w2 = 1.0 / (b[y + 1][x] + 1.0);
			const float w3 = 1.0 / (b[y + 1][x + 1] + 1.0);
			const float inv_wsum = 1.0 / (w0 + w1 + w2 + w3);
			sum += (c[y][x] * w0 + c[y][x + 1] * w1 + c[y + 1][x] * w2 + c[y + 1][x + 1] * w3) * inv_wsum;
		}
	}
	outImage[1][texel] = float4(sum * 0.25, 1.0);
}
