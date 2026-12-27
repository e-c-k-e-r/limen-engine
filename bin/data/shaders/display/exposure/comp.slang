#define COMPUTE 1

// a frame's exposure found from how bright it is (Source's auto exposure; limen::renderer::ViewSettings' adaptation). aux 0, one group: the frame's
// middle (90% by 85%, Source's) measured into a histogram of its light, and the exposure moved toward what shows its brightest share at the target,
// or its middle at the floor where that is brighter, within min to max. aux 1: the frame scaled by it (before the bloom, which sees it exposed)

struct PushBlock {
	uint pass;
	uint draw;
	uint aux;
};
[[vk::push_constant]] ConstantBuffer<PushBlock> PushConstant;

[[vk::binding(0, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> imageColor;
struct UBO {
	uint enabled;
	float min;
	float max;
	float rate; // (0: at once)

	float bright; // the brightest share of the frame...
	float target; // ...shown this bright
	float floor; // unless its middle would show darker than this
	float hold; // an exposure held instead (below 0: none)

	float dt;
	float padding0;
	float padding1;
	float padding2;
};
[[vk::binding(1, 0)]] ConstantBuffer<UBO> ubo;
[[vk::binding(2, 0)]] RWStructuredBuffer<float4> exposure; // [0]: x the exposure now (0: none yet), y the bright share's light, z the middle's, w where it is going

static const uint BINS = 64;
static const float LOW = -14.0, HIGH = 8.0; // the bins' light, log2
static const uint2 SAMPLES = uint2( 64, 48 ); // over the measured part, 4 by 3 a thread
groupshared uint bins[BINS];

float lightOfBin( float at ) { return exp2( LOW + ( HIGH - LOW ) * at / float( BINS ) ); }
// the light above which `share` of the samples are (counted from the brightest bin down, placed within its bin by its count)
float lightAbove( float share, uint total ) {
	const float wanted = share * float( total );
	float counted = 0.0;
	for ( int b = int( BINS ) - 1; b >= 0; --b ) {
		const float here = float( bins[b] );
		if ( here > 0.0 && counted + here >= wanted ) return lightOfBin( float( b ) + 1.0 - ( wanted - counted ) / here );
		counted += here;
	}
	return lightOfBin( 0.0 );
}

[shader("compute")]
[numthreads(16, 16, 1)]
void main( uint3 id : SV_DispatchThreadID, uint3 groupThreadID : SV_GroupThreadID ) {
	if ( PushConstant.aux == 1 ) {
		if ( ubo.enabled == 0 ) return;
		uint width, height;
		imageColor.GetDimensions( width, height );
		if ( id.x >= width || id.y >= height ) return;
		const float scale = exposure[0].x;
		if ( scale <= 0.0 || scale == 1.0 ) return;
		const float4 color = imageColor[id.xy];
		imageColor[id.xy] = float4( color.rgb * scale, color.a );
		return;
	}

	const uint thread = groupThreadID.x + groupThreadID.y * 16;
	if ( thread < BINS ) bins[thread] = 0;
	GroupMemoryBarrierWithGroupSync();
	if ( ubo.enabled == 0 ) {
		if ( thread == 0 ) exposure[0] = float4( 1.0, 0.0, 0.0, 1.0 );
		return;
	}

	uint width, height;
	imageColor.GetDimensions( width, height );
	const float2 from = float2( width, height ) * float2( 0.05, 0.075 ), span = float2( width, height ) * float2( 0.9, 0.85 );
	for ( uint j = 0; j < 3; ++j ) for ( uint i = 0; i < 4; ++i ) {
		const uint2 sample = uint2( groupThreadID.x * 4 + i, groupThreadID.y * 3 + j );
		const uint2 at = uint2( from + ( float2( sample ) + 0.5 ) / float2( SAMPLES ) * span );
		const float3 color = imageColor[min( at, uint2( width, height ) - 1 )].rgb;
		const float light = dot( max( color, float3( 0 ) ), float3( 0.2126, 0.7152, 0.0722 ) );
		const float place = light > 0.0 ? ( log2( light ) - LOW ) / ( HIGH - LOW ) * float( BINS ) : 0.0;
		InterlockedAdd( bins[uint( clamp( place, 0.0, float( BINS - 1 ) ) )], 1u );
	}
	GroupMemoryBarrierWithGroupSync();
	if ( thread != 0 ) return;

	const uint total = SAMPLES.x * SAMPLES.y;
	const float bright = max( lightAbove( clamp( ubo.bright, 0.001, 0.5 ), total ), 1.0e-6 ), middle = max( lightAbove( 0.5, total ), 1.0e-6 );
	const float lo = max( ubo.min, 1.0e-3 ), hi = max( ubo.max, lo );
	const float before = exposure[0].x;
	float now = before > 0.0 ? before : clamp( 1.0, lo, hi );
	// where it goes: its bright share at the target, or its middle at the floor where that is brighter; kept where it is while the bright share shows
	// within a tenth of the target (Source's bins: the histogram's own steps are not chased)
	float goal = max( ubo.target / bright, ubo.floor / middle );
	if ( ubo.floor / middle <= ubo.target / bright && abs( bright * now / ubo.target - 1.0 ) < 0.1 ) goal = now;
	goal = clamp( goal, lo, hi );
	if ( ubo.hold >= 0.0 ) now = ubo.hold;
	else if ( before <= 0.0 || ubo.rate <= 0.0 ) now = goal;
	else {
		// Source's: twice the rate, up to 3 times that going down from too bright, and at most what 60 frames a second would take (a 64th a frame)
		float rate = ubo.rate * 2.0;
		if ( goal < now ) rate = min( 3.0 * rate, lerp( rate, 3.0 * rate, saturate( ( now - goal ) / 1.5 ) ) );
		now = lerp( now, goal, saturate( min( rate, 60.0 / 64.0 ) * ubo.dt ) );
	}
	exposure[0] = float4( now, bright, middle, goal );
}
