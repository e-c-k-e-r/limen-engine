#define FRAGMENT 1
#define MAX_TEXTURES textures.getCount()

// set by the pipeline, same number as the layout's length
[[vk::constant_id(0)]] const uint TEXTURES = 1;

#include "../../common/macros.slangh"
#include "../../common/structs.slangh"

[[vk::binding(1, 1)]] Sampler2D samplerTextures[];
[[vk::binding(7, 0)]] StructuredBuffer<DrawCommand, Std140DataLayout> drawCommands;
[[vk::binding(8, 0)]] StructuredBuffer<Instance, Std140DataLayout> instances;
[[vk::binding(9, 0)]] StructuredBuffer<InstanceAddresses, Std140DataLayout> addresses;
[[vk::binding(10, 0)]] StructuredBuffer<Material, Std140DataLayout> materials;
[[vk::binding(11, 0)]] StructuredBuffer<Texture, Std140DataLayout> textures;
[[vk::binding(12, 0)]] StructuredBuffer<Light, Std140DataLayout> lights;

#include "../../common/functions.slangh"

struct FragmentInput {
	[[vk::location(0)]] nointerpolation uint4 inId;
	[[vk::location(1)]] nointerpolation float4 inPOS0;
	[[vk::location(2)]] float4 inPOS1;
	[[vk::location(3)]] float3 inPosition;
	[[vk::location(4)]] float2 inUv;
	[[vk::location(5)]] float4 inColor;
	[[vk::location(6)]] float2 inSt;
	[[vk::location(7)]] float3 inNormal;
	[[vk::location(8)]] float3 inTangent;
};

[shader("fragment")]
void main( FragmentInput input ) {
	const uint triangleID = uint(input.inId.x); // gl_PrimitiveID
	const uint drawID = uint(input.inId.y);
	const uint instanceID = uint(input.inId.z);
	
	const DrawCommand drawCommand = drawCommands[drawID];
	const Instance instance = instances[instanceID];
	// the map's lights are hidden by what VRAD hides them by, the still world (brushes, static props): a prop, a mover or a brush entity casts
	// none (Source's models never shadow its lights; VRAD never saw a lift's body about its lamp, which lit the shaft and its pillars)
	// and what is marked to cast none (a lamp's fixture about its bulb: its map saw only that, and every prop in its reach was black)
	if ( ( instance.flags & 1u ) == 0u || ( instance.flags & 2u ) != 0u ) discard;
	const Material material = materials[instance.materialID];

	surface.uv.xy = wrap(input.inUv.xy);
	surface.dUvDx = ddx(input.inUv);
	surface.dUvDy = ddy(input.inUv);
	surface.uv.z = mipLevel(surface.dUvDx, surface.dUvDy);

	float4 A = input.inColor * material.colorBase;	
	// sample albedo
	if ( validTextureIndex( material.indexAlbedo ) ) {
		A = sampleTexture( material.indexAlbedo );
	}
	// alpha mode OPAQUE
	if ( material.modeAlpha == 0 ) {
		A.a = 1;
	// alpha mode BLEND: casts as the GI's grid stops light (limen::renderer::stopsLight): translucent lets light through, only an untextured
	// mostly opaque one casts (glass, its white texel's alpha 1 taking the place of its colour's, cast whole shadows: a vault's panes blacked
	// out the doors and props its lamps lit)
	} else if ( material.modeAlpha == 1 ) {
		if ( validTextureIndex( material.indexAlbedo ) || material.colorBase.a < 0.5 || material.factorTransmission > 0.0 ) discard;
		A.a = 1;
	// alpha mode MASK
	} else if ( material.modeAlpha == 2 ) {
		if ( A.a < abs(material.factorAlphaCutoff) ) discard;
		A.a = 1;
	// alpha mode ADDITIVE: casts nothing
	} else if ( material.modeAlpha == 4 ) {
		discard;
	}
	if ( A.a < 1 ) discard;
}
