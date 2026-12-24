[[vk::binding(0, 0)]] Sampler2D samplerColor;

struct UBO {
	float curTime;
	float gamma;
	float exposure;
	uint flags; // display(): a frame or the Gui's, and the swapchain's encoding
	float white;
};
[[vk::binding(1, 0)]] ConstantBuffer<UBO> ubo;

[[vk::constant_id(0)]] const int FORCE_OPAQUE = 0;

#define TEXTURES 1

#include "../../common/macros.slangh"
#include "../../common/structs.slangh"
#include "../../common/functions.slangh"

struct FragmentInput {
	[[vk::location(0)]] float2 inUv;
	[[vk::location(1)]] nointerpolation uint inPass;
};

[shader("fragment")]
float4 main( FragmentInput input ) : SV_Target0 {
	float4 outColor = samplerColor.Sample( input.inUv );
	if ( FORCE_OPAQUE == 1 ) outColor.a = 1;
	outColor = display(outColor, ubo.flags, ubo.exposure, ubo.gamma, ubo.white);
	return outColor;
}
