[[vk::binding(0, 0)]] Sampler2D samplerColor;

struct UBO {
	float curTime;
	float gamma;
	float exposure;
	uint flags; // display(): a frame or the Gui's, and the swapchain's encoding
	float white;
};
[[vk::binding(1, 0)]] ConstantBuffer<UBO> ubo;

#define TEXTURES 1

#include "../../common/macros.slangh"
#include "../../common/structs.slangh"
#include "../../common/functions.slangh"

struct FragmentInput {
	[[vk::location(0)]] float2 inUv;
	[[vk::location(1)]] nointerpolation uint inPass;
};

#define M_PI 3.1415926535897932384626433832795

static const float u_imgx = 0;
static const float u_imgy = 0;
static const float u_imgw = 1;
static const float u_imgh = 1;
static const float u_img_gain = 2;
static const float u_img_bias = 0;
static const float u_beam_bias = 0.185;
static const float u_beam_gain = 0.25;
static const float u_corner = 0.05;
static const float u_zoom = 1.0;
static const float u_shape = 2;
static const float u_round = -0.02;
static const float u_grain = 0.4;
static const float u_vpitch = 936.1;
static const float u_hpitch = 1024.6;
static const float u_top = 1;
static const float u_bot = 1;


[shader("fragment")]
float4 main( FragmentInput input ) : SV_Target0 {
	float4 outColor;
	uint colorWidth, colorHeight, colorLevels;
	samplerColor.GetDimensions(0, colorWidth, colorHeight, colorLevels);
	const float2 screenResolution = float2(colorWidth, colorHeight);
	const float u_lines = screenResolution.y * 0.75;

	float2 uv_orig = (input.inUv.xy * 2.0 - 1.0);
	float2 uv_mod = uv_orig * pow(1.0-abs(uv_orig),float2(u_round)) * (u_zoom + u_corner * pow( abs(uv_orig.yx), float2(u_shape)) );
	float2 uv = uv_mod / 2.0 + 0.5;

	if ( abs(uv_mod).x > 1.0 || abs(uv_mod.y) > 1.0 ) {
		return float4(0.0, 0.0, 0.0, 1.0);
	}

	float spacing = 1.0/u_lines;
	uv+=spacing*0.5;

	float line_top = ( ceil(uv.y*u_lines)) / u_lines;
	float line_bot = line_top - spacing;

	float2 scale = float2(u_imgw, u_imgh);
	float2 offset = float2(u_imgx, u_imgy);

	float2 uv_top = (float2(uv.x, line_top)+offset) * scale - (scale-1.0)*0.5 ;
	float2 uv_bot = (float2(uv.x, line_bot)+offset) * scale - (scale-1.0)*0.5 ;

	uv_top -= spacing * 0.5;
	uv_bot -= spacing * 0.5;

	float4 sampled_top = samplerColor.Sample(uv_top);
	float4 sampled_bot = samplerColor.Sample(uv_bot);

	float3 color_top = sampled_top.xyz * u_img_gain + u_img_bias;
	float3 color_bot = sampled_bot.xyz * u_img_gain + u_img_bias;

	float dist_top = pow(abs(uv.y - line_top), 1.0);
	float dist_bot = pow(abs(uv.y - line_bot), 1.0);

	float3 beam_top = 1.0 - (dist_top / (spacing * (color_top * u_beam_gain + u_beam_bias)));
	float3 beam_bot = 1.0 - (dist_bot / (spacing * (color_bot * u_beam_gain + u_beam_bias)));
	
	beam_top = clamp(beam_top, 0.0, 1.0) ;
	beam_bot = clamp(beam_bot, 0.0, 1.0) ;

	float3 color = (color_top*beam_top)*u_top + (color_bot*beam_bot)*u_bot;

	float2 dotPos;
	dotPos.y = floor(uv.y * u_vpitch) ;
	dotPos.x = uv.x;

	if (mod(dotPos.y, 2.0) > 0.5)
		dotPos.x += (4.5/3.0) / u_hpitch;

	dotPos.x = (floor(dotPos.x*u_hpitch)) ;

	int fil = int(mod(dotPos.x, 3.0));
	
	float3 out_color = color * (1.0-u_grain);
	
	float3 passthru = float3( 
		float(fil == 0), 
		float(fil == 1),
		float(fil == 2)
	) * (u_grain);

	out_color += color * passthru;

	outColor = float4(out_color, (sampled_top.a + sampled_bot.a) * 0.5 );

	outColor = display(outColor, ubo.flags, ubo.exposure, ubo.gamma, ubo.white);
	return outColor;
}

#if 0
static float iTime = 0;
float noise2(float2 p) {
	float s = (frac(sin(dot(p * sin( iTime * 0.5 ), float2(12.9898,78.233)*2.0)) * 43758.5453));
	s *= s;
	return s;
}

float onOff(float a, float b, float c) {
	return step(c, sin(iTime + a*cos(iTime*b)));
}

float ramp(float y, float start, float end) {
	float inside = step(start,y) - step(end,y);
	float fact = (y-start)/(end-start)*inside;
	return (1.-fact) * inside;
	
}

float stripes(float2 uv) {
	float noi = noise2(uv*float2(0.5,1.) + float2(1.,3.));
	return ramp(mod(uv.y*4. + iTime/2.+sin(iTime + sin(iTime*0.63)),1.),0.5,0.6)*noi;
}

float4 getVideo(float2 uv) {
	float2 look = uv;
	float window = 1./(1.+20.*(look.y-mod(iTime/4.,1.))*(look.y-mod(iTime/4.,1.)));
	look.x = look.x + sin(look.y*10. + iTime)/50.*onOff(4.,4.,.3)*(1.+cos(iTime*80.))*window;
	float vShift = 0.4*onOff(2.,3.,.9)*(sin(iTime)*sin(iTime*20.) + 
										 (0.5 + 0.1*sin(iTime*200.)*cos(iTime)));
	look.y = mod(look.y + vShift, 1.);
	return samplerColor.Sample(look);
}

float2 screenDistort(float2 uv) {
	uv -= float2(.5,.5);
	uv = uv*1.2*(1./1.2+2.*uv.x*uv.x*uv.y*uv.y);
	uv += float2(.5,.5);
	return uv;
}

[shader("fragment")]
float4 main( FragmentInput input ) : SV_Target0 {
	float4 outColor;
	float2 uv = input.inUv.xy; // fragCoord.xy / iResolution.xy;
	iTime = ubo.curTime;

	uv = screenDistort(uv);
	float4 video = getVideo(uv);
	float vigAmt = 3.+.3*sin(iTime + 5.*cos(iTime*5.));
	float vignette = (1.-vigAmt*(uv.y-.5)*(uv.y-.5))*(1.-vigAmt*(uv.x-.5)*(uv.x-.5));
	
	video.rgb += stripes(uv);
	video.rgb += noise2(uv*2.)/4.;
	video.rgb *= vignette;
	video.rgb *= (12.+mod(uv.y*30.+iTime,1.))/13.;
	
	outColor = video;
	outColor = display(outColor, ubo.flags, ubo.exposure, ubo.gamma, ubo.white);
	return outColor;
}
#endif
#if 0
float2 curveRemapUV(float2 uv, float2 curvature) {
	uv = uv * 2.0 - 1.0;
	float2 offset = abs(uv.yx) / float2(curvature.x, curvature.y);
	uv = uv + uv * offset * offset;
	uv = uv * 0.5 + 0.5;
	return uv;
}

float4 scanLineIntensity(float uv, float resolution, float opacity) {
	float intensity = sin(uv * resolution * PI * 2.0);
	intensity = ((0.5 * intensity) + 0.5) * 0.9 + 0.1;
	return float4(float3(pow(intensity, opacity)), 1.0);
}

float4 vignetteIntensity(float2 uv, float2 resolution, float opacity, float roundness) {
	float intensity = uv.x * uv.y * (1.0 - uv.x) * (1.0 - uv.y);
	return float4(float3(clamp(pow((resolution.x / roundness) * intensity, opacity), 0.0, 1.0)), 1.0);
}

[shader("fragment")]
float4 main( FragmentInput input ) : SV_Target0 {
	float4 outColor;
	uint colorWidth, colorHeight, colorLevels;
	samplerColor.GetDimensions(0, colorWidth, colorHeight, colorLevels);
	const float2 screenResolution = float2(colorWidth, colorHeight);
	const float2 scanLineOpacity = float2(0.5);
	const float brightness = 2;
	const float vignetteOpacity = 0.5;
	const float vignetteRoundness = 0.5;
	const float2 curvature = float2(8);

	const float2 remappedUV = curveRemapUV(float2(input.inUv.x, input.inUv.y), curvature);
	float4 baseColor = samplerColor.Sample(remappedUV);

	baseColor *= vignetteIntensity(remappedUV, screenResolution, vignetteOpacity, vignetteRoundness);

	baseColor *= scanLineIntensity(remappedUV.x, screenResolution.y, scanLineOpacity.x);
	baseColor *= scanLineIntensity(remappedUV.y, screenResolution.x, scanLineOpacity.y);

	baseColor *= float4(float3(brightness), 1.0);

	if (remappedUV.x < 0.0 || remappedUV.y < 0.0 || remappedUV.x > 1.0 || remappedUV.y > 1.0){
		outColor = float4(0.0, 0.0, 0.0, 1.0);
	} else {
		outColor = baseColor;
	}

	outColor = display(outColor, ubo.flags, ubo.exposure, ubo.gamma, ubo.white);
	return outColor;
}
#endif
#if 0
static float2 fragCoord = float2(0,0);
static float2 iResolution = float2(640,480);

// Emulated input resolution.
#if 0
	// Fix resolution to set amount.
	#define res (float2(320.0/1.0,160.0/1.0))
#else
	// Optimize for resize.
	#define res (iResolution.xy/6.0)
#endif

// Hardness of scanline.
//	-8.0 = soft
// -16.0 = medium
static float hardScan=-8.0;

// Hardness of pixels in scanline.
// -2.0 = soft
// -4.0 = hard
static float hardPix=-3.0;

// Display warp.
// 0.0 = none
// 1.0/8.0 = extreme
static const float2 warp=float2(1.0/32.0,1.0/24.0); 

// Amount of shadow mask.
static float maskDark=0.5;
static float maskLight=1.5;

//------------------------------------------------------------------------

// sRGB to Linear.
// Assuing using sRGB typed textures this should not be needed.
float ToLinear1(float c){return(c<=0.04045)?c/12.92:pow((c+0.055)/1.055,2.4);}
float3 ToLinear(float3 c){return float3(ToLinear1(c.r),ToLinear1(c.g),ToLinear1(c.b));}

// Linear to sRGB.
// Assuing using sRGB typed textures this should not be needed.
float ToSrgb1(float c){return(c<0.0031308?c*12.92:1.055*pow(c,0.41666)-0.055);}
float3 ToSrgb(float3 c){return float3(ToSrgb1(c.r),ToSrgb1(c.g),ToSrgb1(c.b));}

// Nearest emulated sample given floating point position and texel offset.
// Also zero's off screen.
float3 Fetch(float2 pos,float2 off){
	pos=floor(pos*res+off)/res;
	if(max(abs(pos.x-0.5),abs(pos.y-0.5))>0.5)return float3(0.0,0.0,0.0);
	return ToLinear(samplerColor.SampleBias(pos.xy,-16.0).rgb);}

// Distance in emulated pixels to nearest texel.
float2 Dist(float2 pos){pos=pos*res;return -((pos-floor(pos))-float2(0.5));}
	
// 1D Gaussian.
float Gaus(float pos,float scale){return exp2(scale*pos*pos);}

// 3-tap Gaussian filter along horz line.
float3 Horz3(float2 pos,float off){
	float3 b=Fetch(pos,float2(-1.0,off));
	float3 c=Fetch(pos,float2( 0.0,off));
	float3 d=Fetch(pos,float2( 1.0,off));
	float dst=Dist(pos).x;
	// Convert distance to weight.
	float scale=hardPix;
	float wb=Gaus(dst-1.0,scale);
	float wc=Gaus(dst+0.0,scale);
	float wd=Gaus(dst+1.0,scale);
	// Return filtered sample.
	return (b*wb+c*wc+d*wd)/(wb+wc+wd);}

// 5-tap Gaussian filter along horz line.
float3 Horz5(float2 pos,float off){
	float3 a=Fetch(pos,float2(-2.0,off));
	float3 b=Fetch(pos,float2(-1.0,off));
	float3 c=Fetch(pos,float2( 0.0,off));
	float3 d=Fetch(pos,float2( 1.0,off));
	float3 e=Fetch(pos,float2( 2.0,off));
	float dst=Dist(pos).x;
	// Convert distance to weight.
	float scale=hardPix;
	float wa=Gaus(dst-2.0,scale);
	float wb=Gaus(dst-1.0,scale);
	float wc=Gaus(dst+0.0,scale);
	float wd=Gaus(dst+1.0,scale);
	float we=Gaus(dst+2.0,scale);
	// Return filtered sample.
	return (a*wa+b*wb+c*wc+d*wd+e*we)/(wa+wb+wc+wd+we);}

// Return scanline weight.
float Scan(float2 pos,float off){
	float dst=Dist(pos).y;
	return Gaus(dst+off,hardScan);}

// Allow nearest three lines to effect pixel.
float3 Tri(float2 pos){
	float3 a=Horz3(pos,-1.0);
	float3 b=Horz5(pos, 0.0);
	float3 c=Horz3(pos, 1.0);
	float wa=Scan(pos,-1.0);
	float wb=Scan(pos, 0.0);
	float wc=Scan(pos, 1.0);
	return a*wa+b*wb+c*wc;}

// Distortion of scanlines, and end of screen alpha.
float2 Warp(float2 pos){
	pos=pos*2.0-1.0;		
	pos*=float2(1.0+(pos.y*pos.y)*warp.x,1.0+(pos.x*pos.x)*warp.y);
	return pos*0.5+0.5;}

// Shadow mask.
float3 Mask(float2 pos){
	pos.x+=pos.y*3.0;
	float3 mask=float3(maskDark,maskDark,maskDark);
	pos.x=frac(pos.x/6.0);
	if(pos.x<0.333)mask.r=maskLight;
	else if(pos.x<0.666)mask.g=maskLight;
	else mask.b=maskLight;
	return mask;}		

[shader("fragment")]
float4 main( FragmentInput input ) : SV_Target0 {
	float4 outColor;
	uint colorWidth, colorHeight, colorLevels;
	samplerColor.GetDimensions(0, colorWidth, colorHeight, colorLevels);
	iResolution = float2(colorWidth, colorHeight);
	fragCoord = input.inUv * iResolution;

	float2 pos = Warp(fragCoord.xy / iResolution.xy);
	
		hardScan = -12.0;
		maskDark = maskLight = 1.0;

	outColor.rgb = Tri(pos) * Mask(fragCoord.xy);
	outColor.rgb = ToSrgb(outColor.rgb);
	outColor.a = 1.0;

	outColor = display(outColor, ubo.flags, ubo.exposure, ubo.gamma, ubo.white);
	return outColor;
}
#endif
#if 0
[shader("fragment")]
float4 main( FragmentInput input ) : SV_Target0 {
	float4 outColor;
	const float2 uv = 0.025 * sin( ubo.curTime ) * input.inUv.xy;
	const float mdf = 0.5;
	const float noise = (frac(sin(dot(uv, float2(12.9898,78.233)*2.0)) * 43758.5453));
	const float4 sampled = samplerColor.Sample( input.inUv );
	
	outColor = sampled - noise * mdf;

	outColor = display(outColor, ubo.flags, ubo.exposure, ubo.gamma, ubo.white);
	return outColor;
}
#endif
