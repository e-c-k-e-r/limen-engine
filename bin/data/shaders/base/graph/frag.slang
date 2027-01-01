// the forward pass: what is blended over the shaded frame (a mesh with a BLEND or ADDITIVE material, all of its draws), lit as the deferred shading lights
// what is solid: its material by populateSurfaceMaterial, the GI's light (or the ambient and its object's probes), the lights that reach its wave (tileBuild)
#define FORWARD 1
#define FRAGMENT 1
#define PBR 1
#define GI 1
#define LIGHT_TILES 1
// the grid's reflection: 1 has it (where it has no probe, whose reflection is in its place, as the deferred pass), 0 the probe's alone; compiled in, used or not, its registers cost
// the pass ten times all the rest of its light
#define GI_REFLECTIONS 0

// set by the pipeline, same number as the layout's length
[[vk::constant_id(0)]] const uint TEXTURES = 1;
[[vk::constant_id(1)]] const uint CUBEMAPS = 128;

// a fragment is lit in the space of the eye it was drawn by: a portal's view through its opening, else the camera's (surfaceView)
#define VIEW_MATRIX surfaceView()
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

// the view's uniforms (the deferred pass's: its eyes and settings)
struct UBO { EyeMatrices eyes[2]; Settings settings; };
[[vk::binding(19, 0)]] ConstantBuffer<UBO> ubo;

#include "../../common/portals.slangh"
[[vk::binding(30, 0)]] ConstantBuffer<Portals> portals;
float4x4 surfaceView() { return surface.portal > 0u && surface.portal < GHOST_TAG ? portals.views[surface.portal - 1u].view : ubo.eyes[surface.pass].view; }

// the GI's, as the deferred shading reads them (display/deferred/comp/comp.slangh); empty: no grid, the ambient and the probes light it
[[vk::binding(20, 0)]] StructuredBuffer<uint> giPages;
[[vk::binding(21, 0)]] StructuredBuffer<uint> giVoxels;
[[vk::binding(22, 0)]] RWStructuredBuffer<uint2> giRadiance;
[[vk::binding(31, 0)]] RWStructuredBuffer<uint2> giRadianceMoving;
[[vk::binding(23, 0)]] RWStructuredBuffer<uint2> giLattice;
[[vk::binding(24, 0)]] StructuredBuffer<uint> giSurface;
[[vk::binding(25, 0)]] RWStructuredBuffer<uint2> giCascades;
[[vk::binding(26, 0)]] StructuredBuffer<uint> giDynDraws;
[[vk::binding(27, 0)]] RWStructuredBuffer<uint> giDynamic;
[[vk::binding(28, 0)]] RWStructuredBuffer<uint2> giDynRadiance;
[[vk::binding(29, 0)]] RWStructuredBuffer<uint> giLightMask;

#include "../../common/functions.slangh"
#include "../../common/lightmasks.slangh"
#include "../../common/light.slangh"
#include "../../common/shadows.slangh"
#include "../../common/gistatic.slangh"
#include "../../common/giradiance.slangh"
#include "../../common/ambient.slangh"
#include "../../common/reflection.slangh"

#include "../../common/portalclip.slangh"

// its probe's reflection (its material's cube map, else its object's nearest probe) where its mask lets it, in place of the grid's (GI_REFLECTIONS)
// (true: it reflects a probe, which is a metal's ambient)
bool forwardReflection() {
	if ( !reflectsProbe() ) return false;
	const float3 P = surface.position.world, N = surface.normal.world, V = normalize( surface.ray.origin - P );
	const float3 reflected = probeSpecular( P, N, V );
	surface.light.rgb += reflected;
	pbrSpecular += reflected;
	return true;
}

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
float4 main( FragmentInput input, float4 fragCoord : SV_Position, uint primitiveID : SV_PrimitiveID ) : SV_Target0 {
	// the `sample` interpolation of inUv needs this, Slang doesn't add it by itself
	spirv_asm { OpCapability SampleRateShading };

	// (drawn by a portal's view: only through its opening, and not where an opening shows another)
	if ( !portalKept( uint(input.inId.w), input.inPosition ) ) discard;
	surface = {}; // (a static is undefined until written)
	const uint instanceID = uint(input.inId.z);
	surface.pass = uint(input.inId.w) & 0xFFu; // (its eye's view; above it the portals' bits: graph/base/vert.slangh)
	{ const uint portal = ( uint(input.inId.w) >> 8 ) & 0xFFu; surface.portal = portal < GHOST_TAG && portal <= portals.count.x ? portal : 0u; } // (the portal view it was drawn by: surfaceView)
	surface.pixel = fragCoord.xy;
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
	surface.position.eye = mul(VIEW_MATRIX, float4(surface.position.world, 1.0)).xyz;
	surface.ray.origin = surface.portal > 0u ? portals.views[surface.portal - 1u].eye.xyz : ubo.eyes[surface.pass].eyePos.xyz;
	surface.ray.direction = normalize(surface.position.world - surface.ray.origin);

	surface.normal.world = normalize(input.inNormal);
	surface.tangent.world = normalize(input.inTangent);
	const float3 bitangent = cross(surface.normal.world, surface.tangent.world);
	// columns are (tangent, bitangent, normal)
	surface.tbn = transpose(float3x3(surface.tangent.world, bitangent, surface.normal.world));
	// its vertices' colour: what comes is times its object's, which populateSurfaceMaterial multiplies in itself
	const float4 objectColor = surface.object.color;
	surface.color = float4( objectColor.r > 0.0 ? input.inColor.r / objectColor.r : input.inColor.r, objectColor.g > 0.0 ? input.inColor.g / objectColor.g : input.inColor.g, objectColor.b > 0.0 ? input.inColor.b / objectColor.b : input.inColor.b, objectColor.a > 0.0 ? input.inColor.a / objectColor.a : input.inColor.a );

	populateSurfaceMaterial();
	// MASK, among a blended mesh's draws: cut as the geometry pass cuts it
	if ( material.modeAlpha == 2 ) {
		if ( surface.material.albedo.a < abs(material.factorAlphaCutoff) ) discard;
		surface.material.albedo.a = 1.0;
	}
	if ( surface.material.albedo.a < 0.0001 && dot(surface.light.rgb, float3(1.0)) < 0.0001 ) discard;

	// ADDITIVE: light added, as bright as it is (a lightmap's, by it)
	const bool additive = material.modeAlpha == 4;
	if ( additive ) {
		if ( !surface.material.lightmapped ) surface.light.rgb += surface.material.albedo.rgb * surface.material.occlusion;
		forwardReflection(); // (added with it, by its alpha, as Source adds its envmap)
	// lit as the deferred shading lights it (directLighting, indirectLighting), an unlit one as its colour
	} else if ( !surfaceUnlit ) {
		const bool sky = surface.object.flags.x == 1u;
		bool reflects = false; // the grid gives its reflection (GI_REFLECTIONS 1), else its probe
		if ( !sky && giStaticPresent() ) {
			giDynBegin();
			GIResult gi = giSum();
			GIResult field = giStaticGI();
			if ( reflectsProbe() ) field.specular = float3( 0 ); // (its probe's reflection is in place of the grid's)
			giAccumulate( gi, field );
			gi.specular *= surfaceReflects;
			reflects = GI_REFLECTIONS && gi.weight > 0.0 && surface.material.roughness < 1.0 && !reflectsProbe();
			pbrSpecular += gi.specular / max( gi.weight, 1.0 );
			giApply( gi );
		}
		if ( !reflects ) reflects = forwardReflection();
		ambientLighting( reflects ? 1.0 - surface.material.metallic : 1.0 ); // (as the deferred pass: a metal's ambient is its reflection)
		surface.light.rgb += surface.material.indirect.rgb;
		tileBuild( 0u, !sky, sky, !surface.material.lightmapped, surface.position.world, length( surface.position.world - surface.ray.origin ) );
		pbr();
	// an unlit one is its colour and its probe's reflection (Source's UnlitGeneric's envmap, Refract's)
	} else forwardReflection();

	float4 outFragColor = float4( surface.light.rgb, surface.material.albedo.a );
	// fogged by its distance as the deferred pass fogs what is behind it (a map's fog), but the sky's; what is added fades to nothing
	float fogged = 0.0;
	if ( ubo.settings.fog.distance.z > 0.0 && surface.object.flags.x != 1u ) {
		const float3 distance = ubo.settings.fog.distance;
		const uint packed = ubo.settings.fog.distanceColor;
		const float3 colour = additive ? float3( 0.0 ) : float3( packed & 255u, ( packed >> 8 ) & 255u, ( packed >> 16 ) & 255u ) / 255.0;
		fogged = saturate( ( length( surface.position.world - surface.ray.origin ) - distance.x ) / max( distance.y - distance.x, 0.0001 ) ) * distance.z;
		outFragColor.rgb = lerp( outFragColor.rgb, colour, fogged );
	}
	// the forward pass blends premultiplied (one, one minus the source's alpha): its colour times its alpha, over what its alpha leaves; ADDITIVE hides none of it
	// what it reflects (the lights' specular, its probe's) is not: a clear pane reflects as a frosted one does, only what comes through it is its alpha's
	const float3 reflected = additive ? float3( 0 ) : min( pbrSpecular * ( 1.0 - fogged ), outFragColor.rgb );
	outFragColor.rgb = ( outFragColor.rgb - reflected ) * outFragColor.a + reflected;
	if ( additive ) outFragColor.a = 0.0;
	return outFragColor;
}
