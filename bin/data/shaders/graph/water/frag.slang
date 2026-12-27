// water shader: forward pass, scrolled normal map, cubemap fresnel, fog tint
// replaced by `engine.ext.valve.water.shader` or a node's `graph.shaders.fragment`, same inputs and buffers (see THE BUFFERS)
// absorption.rgb is per metre, .w is metres of fog, colorBase is the tint
#define FORWARD 0
#define FRAGMENT 1
#define PBR 1

// set by the pipeline, same number as the layout's length
[[vk::constant_id(0)]] const uint TEXTURES = 1;
[[vk::constant_id(1)]] const uint CUBEMAPS = 128;

#include "../../common/macros.slangh"
#include "../../common/structs.slangh"

[[vk::binding(1, 1)]] Sampler2D samplerTextures[];
[[vk::binding(0, 1)]] SamplerCube samplerCubemaps[];
[[vk::binding(8, 0)]] Sampler3D samplerNoise;
#if RT
	[[vk::binding(10, 0)]] RaytracingAccelerationStructure tlas;
#endif
[[vk::binding(11, 0)]] StructuredBuffer<DrawCommand, Std140DataLayout> drawCommands;
[[vk::binding(12, 0)]] StructuredBuffer<Instance, Std140DataLayout> instances;
[[vk::binding(13, 0)]] StructuredBuffer<InstanceAddresses, Std140DataLayout> addresses;
[[vk::binding(14, 0)]] StructuredBuffer<Material, Std140DataLayout> materials;
[[vk::binding(15, 0)]] StructuredBuffer<Texture, Std140DataLayout> textures;
[[vk::binding(16, 0)]] StructuredBuffer<Light, Std140DataLayout> lights;
[[vk::binding(17, 0)]] StructuredBuffer<Object, Std140DataLayout> objects;

// must be the full camera struct, the buffer is found by struct size
struct Camera {
	Viewport viewport[6];
};
[[vk::binding(18, 0)]] ConstantBuffer<Camera> camera;
// what time it is: x the seconds, y how long the last frame was, z the frame
struct SceneTime {
	float4 time;
};
[[vk::binding(19, 0)]] ConstantBuffer<SceneTime> sceneTime;
// the view's uniforms (the deferred pass's: its eyes and settings), what the fog by distance is read from
struct UBO { EyeMatrices eyes[2]; Settings settings; };
[[vk::binding(20, 0)]] ConstantBuffer<UBO> ubo;

#include "../../common/functions.slangh"

#include "../../common/portals.slangh"
[[vk::binding(30, 0)]] ConstantBuffer<Portals> portals;
#include "../../common/portalclip.slangh"

struct FragmentInput {
	[[vk::location(0)]] nointerpolation uint4 inId;
	[[vk::location(1)]] nointerpolation float4 inPOS0;
	[[vk::location(2)]] float4 inPOS1;
	[[vk::location(3)]] float3 inPosition;
	[[vk::location(4)]] sample float2 inUv;
	[[vk::location(5)]] float4 inColor;
	[[vk::location(6)]] float2 inSt;
	[[vk::location(7)]] float3 inNormal;
	[[vk::location(8)]] float3 inTangent;
};

// water normal: two layers of its map (or noise) in surface space, +z faces out
float3 waterNormal( Material material, float3 position, float seconds ) {
	// map is laid over the world, not the faces, so waves match across seams (source `$scale`)
	const float2 p = position.xz;
	const float2 uvA = p * 0.35 + float2( 0.010, 0.012 ) * seconds;
	const float2 uvB = p * 0.83 + float2( -0.017, 0.011 ) * seconds + 0.37;
	float3 a, b;
	if ( validTextureIndex( material.indexNormal ) ) {
		a = sampleTexture( material.indexNormal, wrap( uvA ), ddx( uvA ), ddy( uvA ) ).xyz * 2.0 - float3( 1.0 );
		b = sampleTexture( material.indexNormal, wrap( uvB ), ddx( uvB ), ddy( uvB ) ).xyz * 2.0 - float3( 1.0 );
	} else {
		const float e = 0.05;
		const float3 q = float3( p * 0.7, seconds * 0.04 );
		const float h0 = samplerNoise.SampleLevel( q, 0.0 ).r;
		a = float3( ( samplerNoise.SampleLevel( q + float3( e, 0, 0 ), 0.0 ).r - h0 ) / e * 0.04, ( samplerNoise.SampleLevel( q + float3( 0, e, 0 ), 0.0 ).r - h0 ) / e * 0.04, 1.0 );
		b = float3( a.y * 0.6, -a.x * 0.6, 1.0 );
	}
	return normalize( float3( a.xy + b.xy, max( a.z + b.z, 0.2 ) ) );
}

[shader("fragment")]
float4 main( FragmentInput input, uint primitiveID : SV_PrimitiveID ) : SV_Target0 {
	// the `sample` interpolation of inUv needs this, Slang doesn't add it by itself
	spirv_asm { OpCapability SampleRateShading };

	// (drawn by a portal's view: only through its opening, and not where an opening shows another)
	if ( !portalKept( uint(input.inId.w), input.inPosition ) ) discard;
	const uint instanceID = uint(input.inId.z);
	const Instance instance = instances[instanceID];
	const Material material = materials[instance.materialID];

	const float seconds = sceneTime.time.x;
	const float3 position = input.inPosition;
	const float4x4 iView = inverse( camera.viewport[0].view );
	const float3 eye = float3( iView[0][3], iView[1][3], iView[2][3] );
	const float3 V = normalize( eye - position );

	// the surface's own frame: the normal and the tangent of the face, and the waves in it
	float3 N = normalize( input.inNormal );
	if ( N.y < 0.0 ) N = -N;
	float3 T = normalize( input.inTangent );
	if ( !all( isfinite( T ) ) || length( T ) < 0.5 ) T = normalize( cross( N, float3( 0, 0, 1 ) ) );
	const float3 B = cross( N, T );
	const float3 w = waterNormal( material, position, seconds );
	float3 waved = normalize( T * w.x + B * w.y + N * w.z );
	const bool below = dot( N, V ) < 0.0;
	if ( below ) { N = -N; waved = -waved; }

	const float cosV = saturate( dot( waved, V ) );
	const float eta = below ? 1.333 : 1.0 / 1.333;
	// fresnel: the index of the water
	const float f0 = pow( ( 1.333 - 1.0 ) / ( 1.333 + 1.0 ), 2.0 );
	float fresnel = f0 + ( 1.0 - f0 ) * pow( 1.0 - cosV, 5.0 );
	// from beneath, past 49 degrees it is all reflected
	if ( below && length( refract( -V, waved, eta ) ) < 0.5 ) fresnel = 1.0;

	// what is reflected: the cubemap of the place, or the sky's colour where there is none
	const float3 R = reflect( -V, waved );
	float3 reflection = below ? float3( 0.02, 0.1, 0.12 ) : float3( 0.35, 0.45, 0.6 );
	// the material's own cubemap first, the place's is the fallback
	if ( validTextureIndex( material.indexCubemap ) && !below ) reflection = samplerCubemaps[NONUNIFORM(textures[material.indexCubemap].index)].SampleLevel( R, 0 ).rgb;
	else if ( validTextureIndex( instance.cubemapID ) && !below ) reflection = samplerCubemaps[NONUNIFORM(textures[instance.cubemapID].index)].SampleLevel( R, 0 ).rgb;

	// what is seen through it: fog colour by the tint, brighter looking straight down
	const float fogEnd = max( material.factorAbsorption.w, 0.01 );
	const float3 fog = exp( -material.factorAbsorption.rgb * fogEnd );
	const float3 body = fog * material.colorBase.rgb * ( 1.2 + 0.8 * cosV );

	float4 result;
	result.rgb = lerp( body, reflection, fresnel );
	result.a = saturate( lerp( material.colorBase.a, 1.0, fresnel ) );
	if ( below ) {
		// from beneath the view is seen through the water, as deferred does under the surface
		result.rgb = fog * 1.5;
		result.a = saturate( max( fresnel, 0.1 ) );
	}
	// buffers bind by position and the compiler drops unread ones: read them all (keep this)
	const float touch = float( drawCommands[uint(input.inId.y)].indices ) + lights[0].power + objects[instance.objectID].model[0][0] + float( addresses[instanceID].drawID );
	result.a *= 1.0 + touch * 0.0;
	// fogged by its distance as what is around it is (a map's fog), seen from above
	if ( !below && ubo.settings.fog.distance.z > 0.0 ) {
		const float3 distance = ubo.settings.fog.distance;
		const uint packed = ubo.settings.fog.distanceColor;
		const float3 colour = float3( packed & 255u, ( packed >> 8 ) & 255u, ( packed >> 16 ) & 255u ) / 255.0;
		result.rgb = lerp( result.rgb, colour, saturate( ( length( position - eye ) - distance.x ) / max( distance.y - distance.x, 0.0001 ) ) * distance.z );
	}
	// (the forward pass blends premultiplied)
	result.rgb *= result.a;
	return result;
}
