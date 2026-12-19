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

struct Camera {
	Viewport viewport[2];
};
[[vk::binding(18, 0)]] ConstantBuffer<Camera> camera;

// the view's uniforms (the deferred pass's: its eyes and settings), what the fog by distance is read from
struct UBO { EyeMatrices eyes[2]; Settings settings; };
[[vk::binding(19, 0)]] ConstantBuffer<UBO> ubo;

#include "../../common/functions.slangh"
//#include "../../common/light.slangh"
//#include "../../common/shadows.slangh"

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

[shader("fragment")]
float4 main( FragmentInput input, uint primitiveID : SV_PrimitiveID ) : SV_Target0 {
	// the `sample` interpolation of inUv needs this, Slang doesn't add it by itself
	spirv_asm { OpCapability SampleRateShading };

	float4 outFragColor;

	const uint triangleID = primitiveID;
	const uint drawID = uint(input.inId.y);
	const uint instanceID = uint(input.inId.z);

#if 0

#if CAN_DISCARD
	const DrawCommand drawCommand = drawCommands[drawID];
	const Instance instance = instances[instanceID];
	const Material material = materials[instance.materialID];

	surface.uv.xy = wrap(input.inUv.xy);
	surface.uv.z = mipLevel(ddx(input.inUv), ddy(input.inUv));

	surface.st.xy = wrap(input.inSt.xy);
	surface.st.z = mipLevel(ddx(input.inSt), ddy(input.inSt));

	float4 A = input.inColor * material.colorBase;  
	// sample albedo
	if ( validTextureIndex( material.indexAlbedo ) ) {
		A = sampleTexture( material.indexAlbedo );
	}
	if ( A.a < 0.0001 ) discard;
#endif

	outFragColor.rgb = A.rgb;
	outFragColor.a = A.a;
#else
	const DrawCommand drawCommand = drawCommands[drawID];
	surface.instance = instances[instanceID];
	surface.object = objects[surface.instance.objectID];
	const Material material = materials[surface.instance.materialID];

	surface.uv.xy = wrap(input.inUv.xy);
	surface.st.xy = wrap(input.inSt.xy);	
	
	surface.dUvDx = ddx(input.inUv);
	surface.dUvDy = ddy(input.inUv);

	surface.dStDx = ddx(input.inSt);
	surface.dStDy = ddy(input.inSt);

	surface.uv.z = mipLevel(surface.dUvDx, surface.dUvDy);
	surface.st.z = mipLevel(surface.dStDx, surface.dStDy);

	surface.position.world = input.inPosition;
	surface.position.eye = mul(inverse( surface.object.model ), float4(surface.position.world, 1.0)).xyz;

	surface.normal.world = normalize(input.inNormal);
	surface.tangent.world = normalize(input.inTangent);
	float3 bitangent = cross(surface.normal.world, surface.tangent.world);
	// columns are (tangent, bitangent, normal)
	surface.tbn = transpose(float3x3(surface.tangent.world, bitangent, surface.normal.world));

	// 
	surface.material.albedo = material.colorBase;
	surface.material.metallic = material.factorMetallic;
	surface.material.roughness = material.factorRoughness;
	surface.material.occlusion = material.factorOcclusion;
	surface.material.lightmapped = false;
	surface.material.f0 = 0.04;
	surface.light = material.colorEmissive;

	if ( validTextureIndex( material.indexAlbedo ) ) {
		surface.material.albedo *= sampleTexture( material.indexAlbedo );
	}
	const float4 sampled = surface.material.albedo;
	// toward its blend textures where its vertices are painted (their alpha: what is in, over its object's), as far as its blend mask says
	float blend = 0.0;
	if ( validTextureIndex( material.indexBlendAlbedo ) || validTextureIndex( material.indexBlendNormal ) ) blend = saturate( ( surface.object.color.a > 0.0 ? input.inColor.a / surface.object.color.a : input.inColor.a ) * maskOf( material, material.maskBlend, sampled ) );
	if ( blend > 0.0 && validTextureIndex( material.indexBlendAlbedo ) ) surface.material.albedo = lerp( surface.material.albedo, material.colorBase * sampleTexture( material.indexBlendAlbedo ), blend );
	// (its object's colour and its vertices' tint it where its tint mask says, as the deferred pass does: their product; its alpha its object's)
	surface.material.albedo *= float4( lerp( float3( 1 ), input.inColor.rgb, maskOf( material, material.maskTint, sampled ) ), surface.object.color.a );
	// OPAQUE
	if ( material.modeAlpha == 0 ) {
		surface.material.albedo.a = 1;
	// BLEND
	} else if ( material.modeAlpha == 1 ) {

	// MASK
	} else if ( material.modeAlpha == 2 ) {

	// EMISSIVE
	} else if ( material.modeAlpha == 3 ) {
		surface.light.rgb *= surface.material.albedo.rgb * surface.material.albedo.a;
		surface.material.albedo.a = 1.0;
	}

	// Emissive mapping, where its glow mask says
	if ( validTextureIndex( material.indexEmissive ) ) {
		surface.light *= sampleTexture( material.indexEmissive );
	}
	surface.light.rgb *= maskOf( material, material.maskGlow, sampled );
	if ( validTextureIndex( material.indexMetallicRoughness ) ) {
		float4 samp = sampleTexture( material.indexMetallicRoughness );

		surface.material.metallic *= samp.b;
		surface.material.roughness *= samp.g;

		if ( material.indexOcclusion == material.indexMetallicRoughness ) {
			surface.material.occlusion = lerp(1.0, samp.r, material.factorOcclusion);
		}
	}
	// Occlusion mapping
	if ( validTextureIndex( material.indexOcclusion ) && material.indexOcclusion != material.indexMetallicRoughness ) {
		float occ = sampleTexture( material.indexOcclusion ).r;
		surface.material.occlusion = lerp(1.0, occ, material.factorOcclusion);
	}
	// Normal mapping
	const bool blendsNormal = blend > 0.0 && validTextureIndex( material.indexBlendNormal );
	if ( ( validTextureIndex( material.indexNormal ) || blendsNormal ) && any(surface.tangent.world != float3(0)) ) {
		float3 tangential = validTextureIndex( material.indexNormal ) ? sampleTexture( material.indexNormal ).xyz * 2.0 - float3(1.0) : float3( 0, 0, 1 );
		if ( blendsNormal ) tangential = lerp( tangential, sampleTexture( material.indexBlendNormal ).xyz * 2.0 - float3(1.0), blend );
		surface.normal.world = mul(surface.tbn, normalize( tangential ));
	}
	{
		surface.normal.eye = normalize(mul(inverse( surface.object.model ), float4(surface.normal.world, 0.0)).xyz);
	}

	// Light mapping
	if ( /*( bool(ubo.settings.lighting.useLightmaps)) &&*/ validTextureIndex( surface.instance.lightmapID ) ) {
		surface.material.lightmapped = true; // light.a > 0.001;
		float4 light = decodeRGBE( sampleTexture( surface.instance.lightmapID, surface.st.xy, 0.0 ) );

		const float3 F0 = lerp(float3(0.04), surface.material.albedo.rgb, surface.material.metallic);
		const float3 Lo = normalize(-surface.position.eye);
		const float cosLo = max(0.0, dot(surface.normal.eye, Lo));
		const float3 F = F0 + (max(float3(1.0 - surface.material.roughness), F0) - F0) * pow(clamp(1.0 - cosLo, 0.0, 1.0), 5.0);
		const float3 kD = (float3(1.0) - F) * (1.0 - surface.material.metallic);

		surface.light.rgb += (kD * surface.material.albedo.rgb * light.rgb) * surface.material.occlusion;
	}

	if ( surface.material.albedo.a < 0.0001 && dot(surface.light.rgb, float3(1.0)) < 0.0001 ) discard;

	surface.fragment = float4(0.0);
	// (a lightmap is all of its light, as the deferred pass has it; else it is as bright as it is)
	if ( !surface.material.lightmapped ) surface.light.rgb += surface.material.albedo.rgb /* ubo.settings.lighting.ambient.rgb*/ * surface.material.occlusion;

/*	
#if PBR
	pbr();
#elif LAMBERT
	lambert();
#endif
*/	
	outFragColor.rgb = surface.fragment.rgb + surface.light.rgb;
	outFragColor.a = surface.material.albedo.a;
	// ADDITIVE: added to what is behind it, hiding none of it
	const bool additive = material.modeAlpha == 4;
	// fogged by its distance as the deferred pass fogs what is behind it (a map's fog), but the sky's; what is added fades to nothing
	if ( ubo.settings.fog.distance.z > 0.0 && surface.object.flags.x == 0 ) {
		const float3 distance = ubo.settings.fog.distance;
		const uint packed = ubo.settings.fog.distanceColor;
		const float3 colour = additive ? float3( 0.0 ) : float3( packed & 255u, ( packed >> 8 ) & 255u, ( packed >> 16 ) & 255u ) / 255.0;
		const float fogged = saturate( ( length( surface.position.world - ubo.eyes[0].eyePos.xyz ) - distance.x ) / max( distance.y - distance.x, 0.0001 ) ) * distance.z;
		outFragColor.rgb = lerp( outFragColor.rgb, colour, fogged );
	}
	// the forward pass blends premultiplied (one, one minus the source's alpha): its colour times its alpha, over what its alpha leaves
	outFragColor.rgb *= outFragColor.a;
	if ( additive ) outFragColor.a = 0.0;
#endif
	return outFragColor;
}
