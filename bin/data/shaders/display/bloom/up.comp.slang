#define COMPUTE 1

// bloom upsample: levels added coarsest to finest through a tent filter, one level per dispatch

[[vk::constant_id(0)]] const uint MIPS = 6;

struct PushBlock {
	uint pass;
	uint draw;
	uint aux;
};
[[vk::push_constant]] ConstantBuffer<PushBlock> PushConstant;

static const uint FINAL = 255;
static const uint DOWN = 128;

[[vk::binding(0, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> imageColor;
[[vk::binding(1, 0)]] Sampler2D samplerBloom;
[[vk::binding(3, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> outImage[MIPS];

struct UBO {
	float threshold;
	float smoothness;
	uint size;
	float scale; // how strong (the final add's)

	float weights[32];
};
[[vk::binding(2, 0)]] ConstantBuffer<UBO> ubo;

float3 softKnee(float3 color) {
	const float luminance = dot(color, float3(0.2126, 0.7152, 0.0722));
	float rq = clamp(luminance - ubo.threshold + ubo.smoothness, 0.0, 2.0 * ubo.smoothness);
	rq = (rq * rq) / (4.0 * ubo.smoothness + 0.0001);
	const float value = max(rq, luminance - ubo.threshold);
	return color * (value / (max(luminance, 0.0001)));
}

// 3x3 tent filter, half a texel from the edge so the wrapping sampler does not take the other side
float3 tent(float2 uv, uint level) {
	uint width, height, levels;
	samplerBloom.GetDimensions(int(level), width, height, levels);
	const float2 texel = 1.0 / float2(width, height);
	const float2 edge = 0.5 * texel;
	float3 sum = float3(0.0);
	[unroll] for ( int y = -1; y <= 1; ++y ) {
		[unroll] for ( int x = -1; x <= 1; ++x ) {
			sum += samplerBloom.SampleLevel(clamp(uv + float2(x, y) * texel, edge, 1.0 - edge), float(level)).rgb * float((2 - abs(x)) * (2 - abs(y)));
		}
	}
	return sum * (1.0 / 16.0);
}

// level above, not nearer the edge than half a texel
float3 tapDown(float2 uv, uint level) {
	uint width, height, levels;
	samplerBloom.GetDimensions(int(level), width, height, levels);
	const float2 edge = 0.5 / float2(width, height);
	return samplerBloom.SampleLevel(clamp(uv, edge, 1.0 - edge), float(level)).rgb;
}

[shader("compute")]
[numthreads(16, 16, 1)]
void main( uint3 dispatchThreadID : SV_DispatchThreadID ) {
	const int2 texel = int2(dispatchThreadID.xy);
	const uint level = PushConstant.aux;
	const uint levels = min(MIPS, ubo.size);
	uint imageWidth, imageHeight;
	imageColor.GetDimensions(imageWidth, imageHeight);
	const int2 frame = int2(imageWidth, imageHeight);

	if ( level != FINAL && level >= DOWN ) {
		// dual kawase upsample from the level above
		const uint made = level - DOWN;
		const int2 size = max(frame >> made, int2(1));
		if ( texel.x >= size.x || texel.y >= size.y || made < 2 || made >= levels ) return;
		uint width, height, mips;
		samplerBloom.GetDimensions(int(made - 1), width, height, mips);
		const float2 step = 1.0 / float2(width, height);
		const float2 uv = (float2(texel) + 0.5) / float2(size);
		float3 sum = tapDown(uv, made - 1) * 4.0;
		sum += tapDown(uv + float2(-step.x, -step.y), made - 1);
		sum += tapDown(uv + float2( step.x, -step.y), made - 1);
		sum += tapDown(uv + float2(-step.x,  step.y), made - 1);
		sum += tapDown(uv + float2( step.x,  step.y), made - 1);
		outImage[made][texel] = float4(sum * 0.125, 1.0);
		return;
	}

	if ( level != FINAL ) {
		// a level of the chain: its weight of it, and what the levels under it have made
		const int2 size = max(frame >> level, int2(1));
		if ( texel.x >= size.x || texel.y >= size.y || level == 0 || level >= levels ) return;
		float3 sum = outImage[level][texel].rgb * ubo.weights[level];
		if ( level + 1 < levels ) sum += tent((float2(texel) + 0.5) / float2(size), level + 1);
		outImage[level][texel] = float4(sum, 1.0);
		return;
	}

	if ( texel.x >= frame.x || texel.y >= frame.y ) return;
	const float2 uv = (float2(texel) + 0.5) / float2(frame);
	const float3 base = imageColor[texel].rgb;
	float3 bloom = softKnee(base) * ubo.weights[0];
	float weightSum = ubo.weights[0];
	for ( uint i = 1; i < levels; ++i ) weightSum += ubo.weights[i];
	if ( levels > 1 ) bloom += tent(uv, 1);
	if ( weightSum > 0.0 ) bloom /= weightSum;
	imageColor[texel] = float4(base + bloom * ubo.scale, 1.0);
}
