#define FRAGMENT 1
#define CAN_DISCARD 1

#define MAX_TEXTURES textures.getCount()

// set by the pipeline, same number as the layout's length
[[vk::constant_id(0)]] const uint TEXTURES = 1;

#include "../../common/macros.slangh"
#include "../../common/structs.slangh"

#if BARYCENTRIC && !BARYCENTRIC_CALCULATE
	// AMD has a specific extension with a helpful intrinsic, but it's not necessary
	#if AMD
		#define BARYCENTRIC_STABILIZE 1
	#else
		#define BARYCENTRIC_STABILIZE 0
	#endif
#endif
#ifndef BARYCENTRIC_STABILIZE
	#define BARYCENTRIC_STABILIZE 0
#endif

[[vk::binding(1, 1)]] Sampler2D samplerTextures[];
[[vk::binding(7, 0)]] StructuredBuffer<DrawCommand, Std140DataLayout> drawCommands;
[[vk::binding(8, 0)]] StructuredBuffer<Instance, Std140DataLayout> instances;
[[vk::binding(9, 0)]] StructuredBuffer<InstanceAddresses, Std140DataLayout> addresses;
[[vk::binding(10, 0)]] StructuredBuffer<Material, Std140DataLayout> materials;
[[vk::binding(11, 0)]] StructuredBuffer<Texture, Std140DataLayout> textures;
[[vk::binding(12, 0)]] StructuredBuffer<Light, Std140DataLayout> lights;

#include "../../common/functions.slangh"

#include "../../common/portals.slangh"
[[vk::binding(13, 0)]] ConstantBuffer<Portals> portals;

#include "../../common/portalclip.slangh"

struct FragmentInput {
	[[vk::location(0)]] nointerpolation uint4 inId;
	[[vk::location(1)]] nointerpolation float4 inPOS0;
	// with AMD's stabilization the vertices' original values are fetched through GetAttributeAtVertex
#if BARYCENTRIC_STABILIZE
	[[vk::location(2)]] nointerpolation float4 inPOS1;
#else
	[[vk::location(2)]] float4 inPOS1;
#endif
	[[vk::location(3)]] float3 inPosition;
	[[vk::location(4)]] float2 inUv;
	[[vk::location(5)]] float4 inColor;
	[[vk::location(6)]] float2 inSt;
	[[vk::location(7)]] float3 inNormal;
	[[vk::location(8)]] float3 inTangent;
};

struct FragmentOutput {
	uint2 outId : SV_Target0;
#if BARYCENTRIC
	float2 outBary : SV_Target1;
#else
	float4 outUv : SV_Target1;
	float4 outNormal : SV_Target2;
#endif
};

[shader("fragment")]
FragmentOutput main(
	FragmentInput input,
	uint primitiveID : SV_PrimitiveID
#if BARYCENTRIC && !BARYCENTRIC_CALCULATE
	, float3 baryCoord : SV_Barycentrics
#endif
) {
	FragmentOutput output;

	const uint triangleID = primitiveID; // uint(input.inId.x);
	const uint drawID = uint(input.inId.y);
	const uint instanceID = uint(input.inId.z);

#if CAN_DISCARD
	const DrawCommand drawCommand = drawCommands[drawID];
	const Instance instance = instances[instanceID];
	const Material material = materials[instance.materialID];

	surface.uv.xy = wrap(input.inUv.xy);
	// explicit gradients: unset they are undefined (random alpha texels on Nvidia), take before any discard
	surface.dUvDx = ddx(input.inUv);
	surface.dUvDy = ddy(input.inUv);
	surface.uv.z = mipLevel(surface.dUvDx, surface.dUvDy);
	
	surface.st.xy = wrap(input.inSt.xy);
	surface.st.z = mipLevel(ddx(input.inSt), ddy(input.inSt));

	float4 A = input.inColor * material.colorBase;	
	// sample albedo
	if ( validTextureIndex( material.indexAlbedo ) ) {
		A = sampleTexture( material.indexAlbedo );
	}
	// alpha mode OPAQUE
	if ( material.modeAlpha == 0 ) {
		A.a = 1;
	// alpha mode BLEND
	} else if ( material.modeAlpha == 1 ) {

	// alpha mode MASK
	} else if ( material.modeAlpha == 2 ) {
		if ( A.a < abs(material.factorAlphaCutoff) ) discard;
		A.a = 1;
	// alpha mode EMISSIVE
	} else if ( material.modeAlpha == 3 ) {
		A.a = 1;
	// alpha mode ADDITIVE: only the forward pass adds (a graph drawn here, the sky's, leaves it out)
	} else if ( material.modeAlpha == 4 ) {
		discard;
	}
	if ( A.a < 0.0001 ) discard;

#if !BARYCENTRIC
	output.outUv = float4(surface.uv.xy, surface.st.xy);
	output.outNormal = float4( encodeNormals(input.inNormal), encodeNormals(input.inTangent) );
#endif

#endif

	// kept to its portal view's opening, and not where an opening it sees leads to another view
	const uint portal = ( uint(input.inId.w) >> 8 ) & 0xFFu;
	if ( portals.count.x + portals.count.y > 0 && ( uint(input.inId.w) & PORTAL_UNTESTED ) == 0 ) {
		const float3 x = input.inPosition;
		if ( ( uint(input.inId.w) & PORTAL_SKY ) != 0 ) {
			// the sky's room: as where its camera sees it in the world
			const float3 w = portalSkyWorld( portals.sky, x );
			if ( portal > 0 && !portalSeen( portal - 1, w ) ) discard;
			if ( portalHidden( portal, w ) ) discard;
		} else if ( portal >= GHOST_TAG ) {
			// a ghost: what of it has come out of the partner
			const PortalGhost g = portals.ghosts[portal - GHOST_TAG];
			if ( dot( g.exit.xyz, x ) - g.exit.w <= 0.0 ) discard;
			if ( portalHidden( 0, x ) ) discard;
		} else {
			if ( portal > 0 && !portalSeen( portal - 1, x ) ) discard;
			// what is halfway through: its part past the opening only as seen through it (its ghost is the rest), and then not hidden by it
			bool through = false;
			const uint object = instances[instanceID].objectID;
			for ( uint i = 0; i < portals.count.y; ++i ) {
				const PortalGhost g = portals.ghosts[i];
				if ( g.object.x != object || dot( x - g.centre.xyz, g.normal.xyz ) >= 0.0 ) continue;
				const float3 eye = portal > 0 ? portals.views[portal - 1].eye.xyz : portals.eye.xyz;
				if ( !portalThrough( g.centre.xyz, g.right.xyz, g.up.xyz, g.normal.xyz, eye, x ) ) discard;
				through = true;
				break;
			}
			if ( !through && portalHidden( portal, x ) ) discard;
		}
	}
	output.outId = uint2(triangleID + 1, ( instanceID + 1 ) | ( portal << PORTAL_SHIFT ));

#if BARYCENTRIC && !BARYCENTRIC_CALCULATE
	float3 bary = float3(baryCoord.xy, 1 - baryCoord.x - baryCoord.y);
	// AMD's barycentric emits a different order for coords
	#if AMD
		bary = bary.yzx;
	#endif
	#if BARYCENTRIC_STABILIZE
		float4 v0 = GetAttributeAtVertex(input.inPOS1, 0);
		float4 v1 = GetAttributeAtVertex(input.inPOS1, 1);
		float4 v2 = GetAttributeAtVertex(input.inPOS1, 2);
		if (all(v0 == input.inPOS0)) output.outBary = encodeBarycentrics(bary.yzx);
		else if (all(v1 == input.inPOS0)) output.outBary = encodeBarycentrics(bary.zxy);
		else if (all(v2 == input.inPOS0)) output.outBary = encodeBarycentrics(bary.xyz);
	#else
		output.outBary = encodeBarycentrics(bary.xyz);
	#endif
#endif
	return output;
}
