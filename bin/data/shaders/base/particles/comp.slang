// particles moved on the GPU (ext::vulkan::particles): each of an emitter's places a thread. What its frame sends out lands where its spawn index falls
// (index % cap: the oldest put out where there is no room), starts as the CPU's would and is moved for what is left of the frame; the rest are moved by
// gravity, damping and the attractors, and go at the end of their life (limen::particles::Emitter::step's simulated way)
#define COMPUTE 1
#include "../../common/macros.slangh"
#include "../../common/particles.slangh"

[[vk::binding(0, 0)]] StructuredBuffer<float4> emitter;
[[vk::binding(1, 0)]] RWStructuredBuffer<float4> particles;

[shader("compute")]
[numthreads(64, 1, 1)]
void main( uint3 dispatchThreadID : SV_DispatchThreadID ) {
	const uint4 spawn = asuint( emitter[EMITTER_SPAWN] );
	const uint i = dispatchThreadID.x, cap = max( spawn.z, 1u );
	if ( i >= cap ) return;
	const uint flags = asuint( emitter[EMITTER_FLAGS].x );
	const float dt = emitter[EMITTER_TIME].x;
	float4 a = particles[i * 2u], b = particles[i * 2u + 1u];
	if ( ( flags & 4u ) != 0u ) { if ( b.w > 0.0 ) particles[i * 2u + 1u] = float4( b.xyz, 0.0 ); return; } // (its emitter gone: all gone)
	// the newest of this frame's that lands here
	float by = dt;
	if ( spawn.y > 0u ) {
		const uint last = spawn.x + spawn.y - 1u;
		if ( last >= i ) {
			const uint index = last - ( ( last - i ) % cap );
			if ( index >= spawn.x ) {
				float3 position, velocity;
				float life;
				particleStart( emitter, index, position, velocity, life );
				a = float4( position, 0.0 ); b = float4( velocity, life );
				by = dt * ( 1.0 - ( float( index - spawn.x ) + 0.5 ) / float( spawn.y ) );
			}
		}
	}
	if ( b.w <= 0.0 ) return;
	// its velocity's change first, then its place (the gravity in its space when it is local, the attractors' in the world's)
	const float4 gravity = emitter[EMITTER_GRAVITY];
	float3 accel = gravity.xyz - b.xyz * gravity.w;
	const bool local = ( flags & 2u ) != 0u;
	const float3 world = local ? mul( particleMatrix( emitter, EMITTER_MODEL ), float4( a.xyz, 1.0 ) ).xyz : a.xyz;
	const float3 pulled = particlePull( emitter, world );
	accel += local ? mul( particleMatrix( emitter, EMITTER_INVERSE ), float4( pulled, 0.0 ) ).xyz : pulled;
	b.xyz += accel * by;
	a.xyz += b.xyz * by;
	a.w += by;
	if ( a.w >= b.w ) b.w = 0.0;
	particles[i * 2u] = a;
	particles[i * 2u + 1u] = b;
}
