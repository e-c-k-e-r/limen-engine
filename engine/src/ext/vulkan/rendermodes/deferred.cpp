#if LIMEN_USE_VULKAN

#include <limen/engine/property/property.h>
#include <limen/ext/vulkan/configuration.h>
#include <limen/engine/scene/settings.h>
#include <thread>
#include <limen/ext/vulkan/vulkan.h>
#include <limen/ext/vulkan/async.h>
#include <limen/ext/vulkan/rendermodes/deferred.h>
#include "../backend.h"
#include <limen/ext/vulkan/rendermodes/rendertarget.h>
#include <limen/ext/vulkan/initializers.h>
#include <limen/utils/window/window.h>
#include <limen/utils/graphic/graphic.h>
#include <limen/ext/vulkan/graphic.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/camera/camera.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/io/console.h>
#include <limen/utils/string/ext.h>
#include <cctype>
#include <cstdlib>
#include <cstring>

#include <limen/engine/graph/graph.h>
#include <limen/engine/gi/static.h>
#include <limen/engine/ext.h>
#include <limen/ext/ffx/fsr.h>
#include <limen/ext/openvr/openvr.h>

#include <limen/ext/vulkan/rendermodes/deferred_defines.h>
#define BARYCENTRIC LIMEN_DEFERRED_BARYCENTRIC
#if BARYCENTRIC
	// 0 keeps a buffer for barycentric coordinates, 1 reconstructs in the deferred pass
	// currently has issues with weird texture offsetting from movement; skinned meshes are reconstructed against their skinned triangles
	#define BARYCENTRIC_CALCULATE LIMEN_DEFERRED_BARYCENTRIC_CALCULATE
#endif

namespace {
	namespace postprocesses {
		// levels the bloom and dof upsamples go through, the coarsest isn't stepped
		constexpr uint32_t BLOOM_LEVELS = 16, DOF_LEVELS = 8, UP_FINAL = 255, UP_DOWN = 128;
	}
	
	struct AtomicCounter {
		uint32_t counter;
	};
	struct PushConstants {
		uint32_t mips;
		uint32_t numWorkGroups;
		uint32_t workGroupOffset;
	};

	void computeBarrier( VkCommandBuffer commandBuffer ) {
		VkMemoryBarrier barrier = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
		barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
		barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
		vkCmdPipelineBarrier( commandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr );
	}

	void destroyImageView( ext::vulkan::Device& device, VkImageView view ) {
		ext::vulkan::mutex.lock();
		auto& texture = device.transient.textures.emplace_back();
		ext::vulkan::mutex.unlock();

		texture.device = &device;
		texture.view = view;
	/*
		vkDestroyImageView(device.logicalDevice, view, nullptr);
		VK_UNREGISTER_HANDLE(view);
	*/
	}

	void buildMippedViews( ext::vulkan::Shader& shader, ext::vulkan::Texture2D& source, limen::stl::vector<VkImageView>& views, size_t mips ) {
		auto& device = *shader.device;

		for ( auto& view : views ) ::destroyImageView( device, view );
		views.clear();
		views.resize( mips );

		shader.textures.clear();

		for ( auto i = 0; i < mips; ++i ) {
			auto& view = views[i];

			VkImageViewCreateInfo viewCreateInfo = {};
			viewCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
			viewCreateInfo.pNext = NULL;
			viewCreateInfo.components = { VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A };
			viewCreateInfo.subresourceRange.baseMipLevel = i;
			viewCreateInfo.subresourceRange.layerCount = 1;
			viewCreateInfo.subresourceRange.levelCount = 1;
			viewCreateInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
			viewCreateInfo.viewType = source.viewType;
			viewCreateInfo.format = source.format;
			viewCreateInfo.image = source.image;

			VK_CHECK_RESULT(vkCreateImageView(device.logicalDevice, &viewCreateInfo, nullptr, &view));
			VK_REGISTER_HANDLE(view);

			auto& texture = shader.addTexture( "outImage" );
			texture.aliasTexture( source );
			texture.view = view;
			texture.layout = VK_IMAGE_LAYOUT_GENERAL;
			texture.updateDescriptors();
		}
	}
}

#include "./transition.inl"

namespace {
	// the graph's buffer a post pass's variable names
	ext::vulkan::Buffer* graphBufferOf( limen::renderer::SceneId scene, const limen::stl::string& name ) {
		using A = limen::renderer::SceneArray;
		static const struct { const char* name; A array; } known[] = {
			{ "camera", A::CAMERA }, { "sceneTime", A::TIME },
			{ "drawCommands", A::DRAW_COMMANDS }, { "instances", A::INSTANCES }, { "addresses", A::ADDRESSES }, { "objects", A::OBJECTS },
			{ "materials", A::MATERIALS }, { "textures", A::TEXTURES }, { "lights", A::LIGHTS }, { "joints", A::JOINTS }, { "jointsPrevious", A::JOINTS_PREVIOUS },
			{ "vertexLights", A::VERTEX_LIGHTS },
		};
		for ( const auto& k : known ) if ( name == k.name ) return &ext::vulkan::sceneArray( scene, k.array );
		return NULL;
	}
	// what its passes' shaders read of the frame's scene and of its own, by the names they read them by: its scene's arrays, the GI's and the path tracer's, its
	// own frame-sized ones (a shader is given what it declares of them)
	void aliasArrays( ext::vulkan::Shader& shader, ext::vulkan::DeferredRenderMode& mode ) {
		using A = limen::renderer::SceneArray;
		struct Array { const char* name; A array; ext::vulkan::Buffer* own; };
		const Array arrays[] = {
			{ "camera", A::CAMERA, NULL }, { "drawCommands", A::DRAW_COMMANDS, NULL }, { "instances", A::INSTANCES, NULL }, { "addresses", A::ADDRESSES, NULL }, { "objects", A::OBJECTS, NULL },
			{ "materials", A::MATERIALS, NULL }, { "textures", A::TEXTURES, NULL }, { "lights", A::LIGHTS, NULL }, { "joints", A::JOINTS, NULL }, { "jointsPrevious", A::JOINTS_PREVIOUS, NULL },
			{ "vertexLights", A::VERTEX_LIGHTS, NULL },
			{ "giPages", A::GI_PAGES, NULL }, { "giVoxels", A::GI_VOXELS, NULL }, { "giRadiance", A::GI_RADIANCE, NULL }, { "giRadianceMoving", A::GI_RADIANCE_MOVING, NULL }, { "giLattice", A::GI_LATTICE, NULL }, { "giSurface", A::GI_SURFACE, NULL },
			{ "giCascades", A::GI_CASCADES, NULL }, { "giDynDraws", A::GI_DYN_DRAWS, NULL }, { "giDynamic", A::GI_DYNAMIC, NULL }, { "giDynRadiance", A::GI_DYN_RADIANCE, NULL },
			{ "giScreen", A::COUNT, &mode.gi.screen }, { "giHistory", A::COUNT, &mode.gi.history }, { "giLightMask", A::GI_LIGHT_MASK, NULL },
			{ "ptHistory", A::COUNT, &mode.pt.history }, { "ptTemporal", A::COUNT, &mode.pt.temporal }, { "ptAux", A::COUNT, &mode.pt.aux }, { "ptEmitters", A::PT_EMITTERS, NULL },
			{ "ptSparse", A::COUNT, &mode.pt.sparse }, { "ptSpecular", A::COUNT, &mode.pt.specular }, { "portals", A::PORTALS, NULL },
		};
		shader.metadata.aliases.buffers.clear();
		for ( const auto& a : arrays ) {
			// (a feed's eyes are its own)
			if ( a.array == A::CAMERA && mode.hasBuffer( "camera" ) ) { shader.aliasBuffer( a.name, mode.getBuffer( "camera" ) ); continue; }
			shader.aliasBuffer( a.name, a.own ? *a.own : ext::vulkan::sceneArray( mode.scene, a.array ) );
		}
	}
	// a shader's bindings of the first set, with the names of their variables (and a uniform's block's, what its own buffer is known by)
	struct Binding { VkDescriptorType type; limen::stl::string name; limen::stl::string block; };
	limen::stl::vector<Binding> bindingsOf( const ext::vulkan::Shader& shader ) {
		limen::stl::vector<Binding> bindings;
		auto it = shader.descriptorSetLayoutBindings.find( 0 );
		if ( it == shader.descriptorSetLayoutBindings.end() ) return bindings;
		for ( const auto& layout : it->second ) {
			auto& binding = bindings.emplace_back( Binding{ layout.descriptorType, "", "" } );
			for ( const auto* definitions : { &shader.metadata.definitions.textures, &shader.metadata.definitions.uniforms, &shader.metadata.definitions.storage } ) {
				for ( const auto& [ name, definition ] : *definitions ) if ( definition.set == 0 && definition.binding == layout.binding ) { binding.name = definition.variable; binding.block = name; break; }
				if ( !binding.name.empty() ) break;
			}
		}
		return bindings;
	}
	// a post pass's params into its uniform's bytes, by member name
	void pack( const ext::vulkan::Shader::Metadata::Definition& definition, const limen::renderer::PostParams& params, limen::stl::vector<uint8_t>& bytes ) {
		for ( const auto& member : definition.members ) {
			if ( !member.kind ) continue;
			const auto found = params.find( member.name );
			if ( found == params.end() ) continue;
			const auto& values = found->second;
			for ( size_t i = 0; i < values.size() && i < size_t( member.count ) * member.components; ++i ) {
				const size_t at = member.offset + ( i / member.components ) * member.stride + ( i % member.components ) * 4;
				if ( at + 4 > bytes.size() ) break;
				const float f = (float) values[i]; const int32_t s = (int32_t) values[i]; const uint32_t u = (uint32_t) values[i];
				std::memcpy( &bytes[at], member.kind == 'f' ? (const void*) &f : member.kind == 'i' ? (const void*) &s : (const void*) &u, 4 );
			}
		}
	}
}

const limen::stl::string ext::vulkan::DeferredRenderMode::getType() const {
	return "Deferred";
}

ext::vulkan::RenderTarget& ext::vulkan::DeferredRenderMode::getRenderTarget( size_t i ) {
	return i == 1 ? forwardRenderTarget : renderTarget;
}

namespace {
	// the forward pass's colour blends premultiplied: what its shaders give is already times its alpha, over what that alpha leaves of what is behind,
	// so one with an alpha of 0 is added (a material's ADDITIVE) and the rest blend as before
	void premultiplied( ext::vulkan::RenderTarget& target, size_t attachment ) {
		auto& blend = target.attachments[attachment].blendState;
		blend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
		blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
		blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
		blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
	}
	// what a pipeline of the shading's header reads of the frame (display/deferred/comp/comp.slangh): its IDs and what the modes say, its depth, its colour,
	// bright, motion (and the resolved depth, multisampled), in the shading's layouts
	void aliasShadingAttachments( ext::vulkan::Shader& shader, ext::vulkan::DeferredRenderMode& mode, size_t msaa ) {
		shader.aliasAttachment("id", &mode);
	#if BARYCENTRIC
		#if !BARYCENTRIC_CALCULATE
			shader.aliasAttachment("bary", &mode);
		#endif
	#else
		shader.aliasAttachment("uv", &mode);
		shader.aliasAttachment("normal", &mode);
	#endif
		shader.aliasAttachment("depth", &mode, VK_IMAGE_LAYOUT_GENERAL);
		shader.aliasAttachment("color", &mode, VK_IMAGE_LAYOUT_GENERAL);
		shader.aliasAttachment("scratch", &mode, VK_IMAGE_LAYOUT_GENERAL, VK_FILTER_NEAREST, "imageBright");
		shader.aliasAttachment("motion", &mode, VK_IMAGE_LAYOUT_GENERAL);
		if ( msaa > 1 ) shader.aliasAttachment("depth_resolved", &mode, VK_IMAGE_LAYOUT_GENERAL);
	}
}
void ext::vulkan::DeferredRenderMode::initialize( Device& device ) {
	ext::vulkan::RenderMode::initialize( device );
	// a feed's eyes, which its scene's draws read in its passes in place of the scene's (descriptor sets take a render mode's buffer by name first)
	if ( metadata.offscreen && !this->hasBuffer( "camera" ) ) this->metadata.buffers["camera"] = this->initializeBuffer( (const void*) nullptr, sizeof(pod::Camera::Viewports), ext::vulkan::enums::Buffer::UNIFORM );
	{
		// its frame-sized buffers: nothing until the frame's size asks for them (a few zeros: what reads them reads none)
		static const uint32_t nothing[32] = {};
		for ( auto* buffer : { &this->gi.screen, &this->gi.history, &this->pt.history, &this->pt.temporal, &this->pt.filter, &this->pt.aux, &this->pt.sparse, &this->pt.specular } ) {
			if ( !buffer->buffer ) buffer->initialize( (const void*) nothing, sizeof( nothing ), ext::vulkan::enums::Buffer::STORAGE );
		}
	}
	
	uint32_t width = this->width > 0 ? this->width : (ext::vulkan::settings::width * this->scale);
	uint32_t height = this->height > 0 ? this->height : (ext::vulkan::settings::height * this->scale);
	uint32_t mips = limen::vector::mips( pod::Vector2ui{ width, height } );

	renderTarget.device = &device;
	renderTarget.views = metadata.eyes;
	size_t msaa = ext::vulkan::settings::msaa;

	struct {
		size_t id, bary, depth, depth_resolved, uv, normal;
		size_t color, scratch, motion, output, outputRightEye;
	} attachments = {};

	bool blend = true; // !ext::vulkan::settings::invariant::deferredSampling;

	// input g-buffers
	attachments.id = renderTarget.attach(RenderTarget::Attachment::Descriptor{
		/*.format = */VK_FORMAT_R32G32_UINT,
		/*.layout = */VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
		/*.usage = */VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT,
		/*.blend = */false,
		/*.samples = */msaa,
	});

#if BARYCENTRIC
	#if !BARYCENTRIC_CALCULATE
		attachments.bary = renderTarget.attach(RenderTarget::Attachment::Descriptor{
			/*.format = */VK_FORMAT_R16G16_SFLOAT,
			/*.layout = */ VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
			/*.usage = */VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT,
			/*.blend = */false,
			/*.samples = */msaa,
		});
	#endif
#else
	attachments.uv = renderTarget.attach(RenderTarget::Attachment::Descriptor{
		/*.format = */VK_FORMAT_R16G16B16A16_SFLOAT,
		/*.layout = */ VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
		/*.usage = */VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT,
		/*.blend = */false,
		/*.samples = */msaa,
	});
	attachments.normal = renderTarget.attach(RenderTarget::Attachment::Descriptor{
		/*.format = */VK_FORMAT_R16G16B16A16_SFLOAT,
		/*.layout = */ VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
		/*.usage = */VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT,
		/*.blend = */false,
		/*.samples = */msaa,
	});
#endif
	attachments.depth = renderTarget.attach(RenderTarget::Attachment::Descriptor{
		/*.format = */ext::vulkan::settings::formats::depth,
		/*.layout = */VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
		/*.usage = */VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
		/*.blend = */false,
		/*.samples = */msaa,
		/*.mips = */1,
	});
	// output buffers
	attachments.color = renderTarget.attach(RenderTarget::Attachment::Descriptor{
		/*.format =*/ ext::vulkan::settings::pipelines::hdr ? enums::Format::HDR : enums::Format::SDR,
		/*.layout = */ VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
		/*.usage =*/ VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
		/*.blend =*/ true,
		/*.samples =*/ 1,
	});
	attachments.scratch = renderTarget.attach(RenderTarget::Attachment::Descriptor{
		/*.format =*/ ext::vulkan::settings::pipelines::hdr ? enums::Format::HDR : enums::Format::SDR,
		/*.layout = */ VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
		/*.usage =*/ VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
		/*.blend =*/ false,
		/*.samples =*/ 1,
		/*.mips =*/ mips,
	});
	attachments.motion = renderTarget.attach(RenderTarget::Attachment::Descriptor{
	//	/*.format = */VK_FORMAT_R32G32B32A32_SFLOAT,
		/*.format = */VK_FORMAT_R16G16_SFLOAT,
		/*.layout = */ VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
		/*.usage = */VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
		/*.blend = */false,
		/*.samples = */1,
	});

	if ( msaa > 1 ) {
		attachments.depth_resolved = renderTarget.attach(RenderTarget::Attachment::Descriptor{
			.format = ext::vulkan::settings::formats::depth,
			.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
			.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
			.blend = false,
			.samples = 1,
			.mips = 1,
		});
	} else {
		attachments.depth_resolved = attachments.depth;
	}
	

	metadata.attachments["id"] = attachments.id;

#if BARYCENTRIC
	#if !BARYCENTRIC_CALCULATE
		metadata.attachments["bary"] = attachments.bary;
	#endif
#else
	metadata.attachments["uv"] = attachments.uv;
	metadata.attachments["normal"] = attachments.normal;
#endif
	
	metadata.attachments["depth"] = attachments.depth;
	metadata.attachments["depth_resolved"] = attachments.depth_resolved;
	metadata.attachments["color"] = attachments.color;
	metadata.attachments["scratch"] = attachments.scratch;
	metadata.attachments["motion"] = attachments.motion;

	metadata.attachments["output"] = attachments.color;

	if ( metadata.eyes == 2 ) {
		metadata.attachments["left"] = metadata.attachments["output"];
		metadata.attachments["right"] = metadata.attachments["scratch"];
	}

	// First pass: fill the G-Buffer
	renderTarget.addPass(
		/*.*/ VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
	#if BARYCENTRIC
		#if !BARYCENTRIC_CALCULATE
			/*.colors =*/ { attachments.id, attachments.bary },
		#else
			/*.colors =*/ { attachments.id },
		#endif
	#else
		/*.colors =*/ { attachments.id, attachments.uv, attachments.normal },
	#endif
		/*.inputs =*/ {},
		/*.resolve =*/{},
		/*.depth = */ attachments.depth,
		/*.layer = */0,
		/*.autoBuildPipeline =*/ true
	);

	// metadata.outputs.emplace_back(metadata.attachments["output"]);
	renderTarget.initialize( device );

	// initialize forward+ renderTarget
	{
		forwardRenderTarget.device = &device;
		forwardRenderTarget.views = metadata.eyes;
		forwardRenderTarget.width = renderTarget.width;
		forwardRenderTarget.height = renderTarget.height;
		forwardRenderTarget.scale = renderTarget.scale;

		size_t msaa = ext::vulkan::settings::msaa;

		struct {
			size_t color, depth;
		} attachmentsPlus = {};

		attachmentsPlus.color = forwardRenderTarget.aliasAttachment(this->getAttachment("color"));
		attachmentsPlus.depth = forwardRenderTarget.aliasAttachment(this->getAttachment("depth_resolved"));
		::premultiplied( forwardRenderTarget, attachmentsPlus.color );

		metadata.attachments["color+"] = attachmentsPlus.color;
		metadata.attachments["depth+"] = attachmentsPlus.depth;

		forwardRenderTarget.addPass(
			VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT  | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
			{ attachmentsPlus.color },
			{},
			{},
			attachmentsPlus.depth,
			0,
			true
		);

		forwardRenderTarget.initialize( device );
	}

	{
		limen::Mesh mesh;
		mesh.vertex.count = 3;

		blitter.descriptor.renderMode = "Swapchain";
		blitter.descriptor.subpass = 0;
		blitter.descriptor.depth.test = false;
		blitter.descriptor.depth.write = false;
		blitter.descriptor.blend.enabled = false;

		blitter.initialize( "Swapchain" );
		blitter.initializeMesh( mesh );
		// scene TLAS is the blitter's: empty so shading has one before the scene has anything
		if ( settings::pipelines::rt && ( blitter.accelerationStructures.tops.empty() || blitter.accelerationStructures.tops[0].handle == VK_NULL_HANDLE ) ) blitter.initializeTopAccelerationStructure( 16384 );

		{
			limen::stl::string vertexShaderFilename = limen::io::root+"/shaders/display/renderTarget/vert.spv";
			limen::stl::string fragmentShaderFilename = limen::io::root+"/shaders/display/renderTarget/frag.spv";

			const limen::stl::string postProcess = "postProcess.frag";
			{
				std::pair<bool, limen::stl::string> settings[] = {
					{ settings::pipelines::postProcess /*&& !settings::pipelines::rt*/, postProcess },
				//	{ msaa > 1, "msaa.frag" },
				};
				FOR_ARRAY( settings ) if ( settings[i].first ) fragmentShaderFilename = limen::string::replace( fragmentShaderFilename, "frag", settings[i].second );
			}
			blitter.material.initializeShaders({
				{limen::io::resolveURI(vertexShaderFilename), ext::vulkan::enums::Shader::VERTEX},
				{limen::io::resolveURI(fragmentShaderFilename), ext::vulkan::enums::Shader::FRAGMENT}
			});

			auto& shader = blitter.material.getShader("fragment");
		#if LIMEN_USE_FFX_FSR || LIMEN_USE_FFX_SDK
			if ( !settings::pipelines::fsr || !ext::fsr::frameUpscale )
		#endif
			{
				shader.aliasAttachment("output", this, VK_IMAGE_LAYOUT_UNDEFINED, VK_FILTER_NEAREST, "samplerColor");
			}
		}

		if ( settings::pipelines::deferred ) {
			const auto shadingFile = [&]( bool gi ) {
				limen::stl::string filename = "comp.spv";
				std::pair<bool, limen::stl::string> settings[] = {
					{ gi, "gi.comp" },
					{ ext::vulkan::settings::pipelines::rt, "rt.comp" },
					{ msaa > 1, "msaa.comp" },
				};
				FOR_ARRAY( settings ) if ( settings[i].first ) filename = limen::string::replace( filename, "comp", settings[i].second );
				return limen::io::root+"/shaders/display/deferred/comp/" + filename;
			};
			limen::stl::string computeShaderFilename = shadingFile( false );
			blitter.material.attachShader(limen::io::resolveURI(computeShaderFilename), ext::vulkan::enums::Shader::COMPUTE, "deferred");
			LIMEN_MSG_DEBUG_IN(Render, "Using deferred shader: {}", computeShaderFilename);

			auto& shader = blitter.material.getShader("compute", "deferred");

			const size_t maxTextures2D = limen::scene::settings.max.textures2D;
			const size_t maxTexturesCube = limen::scene::settings.max.texturesCube;

			shader.setSpecializationConstants({
				{ "TEXTURES", maxTextures2D },
				{ "CUBEMAPS", maxTexturesCube },
			});

			// the shader is built for the deferred_defines.h modes as they were: one built for the other reads other attachments as garbage with no API error
			// what it has is told by the names it declares them by
			{
				constexpr bool expectsBary = BARYCENTRIC && !BARYCENTRIC_CALCULATE;
				constexpr bool expectsUv = !BARYCENTRIC;
				constexpr bool expectsNormal = !BARYCENTRIC;
				if ( shader.hasTexture( "samplerBary" ) != expectsBary || shader.hasTexture( "samplerUv" ) != expectsUv || shader.hasTexture( "samplerNormal" ) != expectsNormal ) {
					LIMEN_MSG_ERROR("{} was built for other deferred modes than the renderer (LIMEN_DEFERRED_BARYCENTRIC {}, LIMEN_DEFERRED_BARYCENTRIC_CALCULATE {}, in limen/ext/vulkan/rendermodes/deferred_defines.h): rebuild the shaders (make shaders)", shader.filename, LIMEN_DEFERRED_BARYCENTRIC, LIMEN_DEFERRED_BARYCENTRIC_CALCULATE);
				}
			}

			::aliasShadingAttachments( shader, *this, msaa );

			// the GI passes are a shader of their own, not the shading shader with a push constant
			if ( limen::scene::settings.gi.enabled ) {
			const struct { const char* name; limen::stl::string filename; } giShaders[] = {
				{ "deferred-gi", shadingFile( true ) },
				{ "gi", limen::io::root+"/shaders/display/gi/comp.spv" }, // the passes that make the field
			};
			for ( const auto& entry : giShaders ) {
				blitter.material.attachShader( limen::io::resolveURI( entry.filename ), ext::vulkan::enums::Shader::COMPUTE, entry.name );
				auto& giShader = blitter.material.getShader("compute", entry.name);

				giShader.setSpecializationConstants({
					{ "TEXTURES", maxTextures2D },
					{ "CUBEMAPS", maxTexturesCube },
				});

				::aliasShadingAttachments( giShader, *this, msaa );
			}
			}
		}
		
		// paths for one pixel in `rt.sparse` by `rt.sparse` (ptPathsPass, display/pt/paths.comp.slang) before the shading, which gathers them
		// a shader of its own like the GI's passes, same header
		if ( settings::pipelines::rt && msaa <= 1 && metadata.eyes == 1 && limen::scene::settings.rt.temporal > 0 && limen::scene::settings.rt.sparse > 1 ) {
			const bool giPaths = limen::scene::settings.gi.enabled;
			blitter.material.attachShader(limen::io::resolveURI(limen::io::root+( giPaths ? "/shaders/display/pt/paths.gi.comp.spv" : "/shaders/display/pt/paths.comp.spv" )), ext::vulkan::enums::Shader::COMPUTE, "pt-paths");
			auto& shader = blitter.material.getShader("compute", "pt-paths");
			const size_t maxTextures2D = limen::scene::settings.max.textures2D;
			const size_t maxTexturesCube = limen::scene::settings.max.texturesCube;
			shader.setSpecializationConstants({
				{ "TEXTURES", maxTextures2D },
				{ "CUBEMAPS", maxTexturesCube },
			});
			::aliasShadingAttachments( shader, *this, 1 );
		}

		if ( settings::pipelines::rt && msaa <= 1 && limen::scene::settings.rt.temporal > 0 && limen::scene::settings.rt.filter > 0 ) {
			blitter.material.attachShader(limen::io::resolveURI(limen::io::root+"/shaders/display/pt/filter.comp.spv"), ext::vulkan::enums::Shader::COMPUTE, "pt-filter");
			auto& shader = blitter.material.getShader("compute", "pt-filter");
			shader.aliasAttachment("color", this, VK_IMAGE_LAYOUT_GENERAL);
		}

		if ( settings::pipelines::bloom ) {
			limen::stl::string computeShaderFilename = limen::io::resolveURI(limen::io::root+"/shaders/display/bloom/down.comp.spv");
			blitter.material.attachShader(computeShaderFilename, ext::vulkan::enums::Shader::COMPUTE, "bloom-down");

			auto& shader = blitter.material.getShader("compute", "bloom-down");

			shader.aliasAttachment("color", this, VK_IMAGE_LAYOUT_GENERAL);
			shader.aliasAttachment("scratch", this, VK_IMAGE_LAYOUT_GENERAL, VK_FILTER_NEAREST, "imageBright");

		}

		if ( settings::pipelines::bloom ) {
			limen::stl::string computeShaderFilename = limen::io::resolveURI(limen::io::root+"/shaders/display/bloom/up.comp.spv");
			blitter.material.metadata.autoInitializeUniformBuffers = false;
			blitter.material.attachShader(computeShaderFilename, ext::vulkan::enums::Shader::COMPUTE, "bloom-up");
			blitter.material.metadata.autoInitializeUniformBuffers = true;

			auto& shader = blitter.material.getShader("compute", "bloom-up");

			shader.aliasAttachment("color", this, VK_IMAGE_LAYOUT_GENERAL);
			shader.aliasAttachment("scratch", this, VK_IMAGE_LAYOUT_GENERAL, VK_FILTER_LINEAR, "samplerBloom");

			{
				auto& shaderDown = blitter.material.getShader("compute", "bloom-down");
				auto& ubo = shaderDown.getUniformBuffer("UBO");

				shader.aliasBuffer("ubo", ubo);
			}
		}

		if ( settings::pipelines::dof ) {
			limen::stl::string computeShaderFilename = limen::io::resolveURI(limen::io::root+"/shaders/display/dof/down.comp.spv");
			blitter.material.attachShader(computeShaderFilename, ext::vulkan::enums::Shader::COMPUTE, "dof-down");

			auto& shader = blitter.material.getShader("compute", "dof-down");

			shader.aliasAttachment("color", this, VK_IMAGE_LAYOUT_GENERAL);
			shader.aliasAttachment("depth_resolved", this, VK_IMAGE_LAYOUT_GENERAL, VK_FILTER_NEAREST, "samplerDepth");
			shader.aliasAttachment("scratch", this, VK_IMAGE_LAYOUT_GENERAL, VK_FILTER_NEAREST, "imageBright");

			// focus distance: a float written by the pass before the downsample, read by the downsample and upsample
			{
				const float zeros[4] = {};
				this->postprocesses.dof.focus.initialize( (const void*) zeros, sizeof(zeros), ext::vulkan::enums::Buffer::STORAGE );
				shader.aliasBuffer("dofFocus", this->postprocesses.dof.focus);
			}
		}

		if ( settings::pipelines::dof ) {
			limen::stl::string computeShaderFilename = limen::io::resolveURI(limen::io::root+"/shaders/display/dof/up.comp.spv");
			blitter.material.metadata.autoInitializeUniformBuffers = false;
			blitter.material.attachShader(computeShaderFilename, ext::vulkan::enums::Shader::COMPUTE, "dof-up");
			blitter.material.metadata.autoInitializeUniformBuffers = true;

			auto& shader = blitter.material.getShader("compute", "dof-up");

			shader.aliasAttachment("color", this, VK_IMAGE_LAYOUT_GENERAL);
			shader.aliasAttachment("depth_resolved", this, VK_IMAGE_LAYOUT_GENERAL, VK_FILTER_NEAREST, "samplerDepth");
			shader.aliasAttachment("scratch", this, VK_IMAGE_LAYOUT_GENERAL, VK_FILTER_LINEAR, "samplerDof");

			{
				auto& shaderDown = blitter.material.getShader("compute", "dof-down");
				auto& ubo = shaderDown.getUniformBuffer("UBO");

				shader.aliasBuffer("ubo", ubo);
				shader.aliasBuffer("dofFocus", this->postprocesses.dof.focus);
			}
		}

		if ( settings::pipelines::dof ) {
			limen::stl::string computeShaderFilename = limen::io::resolveURI(limen::io::root+"/shaders/display/dof/focus.comp.spv");
			blitter.material.metadata.autoInitializeUniformBuffers = false;
			blitter.material.attachShader(computeShaderFilename, ext::vulkan::enums::Shader::COMPUTE, "dof-focus");
			blitter.material.metadata.autoInitializeUniformBuffers = true;

			auto& shader = blitter.material.getShader("compute", "dof-focus");

			shader.aliasAttachment("depth_resolved", this, VK_IMAGE_LAYOUT_GENERAL, VK_FILTER_NEAREST, "samplerDepth");

			{
				auto& shaderDown = blitter.material.getShader("compute", "dof-down");
				auto& ubo = shaderDown.getUniformBuffer("UBO");

				shader.aliasBuffer("ubo", ubo);
				shader.aliasBuffer("dofFocus", this->postprocesses.dof.focus);
			}
		}

		// the exposure found from how bright the frame is: measured, then the frame scaled by it, before the bloom (a scene's light.adaptation; off: nothing)
		{
			blitter.material.attachShader( limen::io::resolveURI( limen::io::root + "/shaders/display/exposure/comp.spv" ), ext::vulkan::enums::Shader::COMPUTE, "exposure" );
			auto& shader = blitter.material.getShader( "compute", "exposure" );
			shader.aliasAttachment( "color", this, VK_IMAGE_LAYOUT_GENERAL );
			const float none[4] = {};
			this->exposure.initialize( (const void*) none, sizeof(none), ext::vulkan::enums::Buffer::STORAGE );
			shader.aliasBuffer( "exposure", this->exposure );
		}

		if ( settings::pipelines::occlusion ) {
			limen::stl::string computeShaderFilename = limen::io::resolveURI(limen::io::root+"/shaders/display/depth-pyramid/comp.spv");
			blitter.material.attachShader(computeShaderFilename, ext::vulkan::enums::Shader::COMPUTE, "depth-pyramid");

			auto& shader = blitter.material.getShader("compute", "depth-pyramid");

			shader.aliasAttachment("depth_resolved", this, VK_IMAGE_LAYOUT_GENERAL, VK_FILTER_NEAREST, "samplerDepth");

			// atomic counter buffer
			this->postprocesses.depthPyramid.atomicCounter.initialize( (const void*) nullptr, sizeof(::AtomicCounter) * 1, ext::vulkan::enums::Buffer::STORAGE | VK_BUFFER_USAGE_TRANSFER_DST_BIT  );
			shader.aliasBuffer("spdCounter", this->postprocesses.depthPyramid.atomicCounter);
		}

		// the post passes: the renderer's, then the scene's
		posts.clear();
		for ( const auto* list : { &ext::vulkan::configuration.post, &viewPosts } ) for ( const auto& entry : *list ) {
			if ( entry.name.empty() ) continue;
			auto* post = this->post( entry.name );
			if ( !post ) { post = &posts.emplace_back(); post->name = entry.name; }
			if ( !entry.shader.empty() ) post->shader = entry.shader;
			if ( !entry.stage.empty() ) post->stage = entry.stage;
			if ( entry.enabled >= 0 ) post->enabled = entry.enabled > 0;
			for ( const auto& [ key, values ] : entry.params ) post->params[key] = values;
		}
		for ( auto& post : posts ) {
			const auto filename = limen::io::resolveURI( post.shader.starts_with( "/" ) ? limen::io::root + post.shader : post.shader );
			if ( post.stage != "lit" && post.stage != "final" ) { LIMEN_MSG_ERROR( "post {}: no stage {} (lit, final)", post.name, post.stage ); continue; }
			if ( !limen::io::exists( filename ) ) { LIMEN_MSG_ERROR( "post {}: no shader at {}", post.name, filename ); continue; }
			const auto pipeline = "post-" + post.name;
			blitter.material.attachShader( filename, ext::vulkan::enums::Shader::COMPUTE, pipeline );
			auto& shader = blitter.material.getShader( "compute", pipeline );
			post.usable = true;
			for ( const auto& binding : ::bindingsOf( shader ) ) switch ( binding.type ) {
				case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
				case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
				case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE: {
					const auto attachment = ext::vulkan::attachmentOf( binding.name );
					if ( !this->hasAttachment( attachment ) ) { LIMEN_MSG_ERROR( "post {}: {} is no attachment ({})", post.name, binding.name, attachment ); post.usable = false; break; }
					// (the geometry's are multisampled with MSAA, a pass reads them as one sample each)
					if ( this->getAttachment( attachment ).descriptor.samples > 1 ) { LIMEN_MSG_ERROR( "post {}: {} is multisampled", post.name, attachment ); post.usable = false; break; }
					shader.aliasAttachment( attachment, this, binding.type == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED, VK_FILTER_NEAREST, binding.name );
				} break;
				case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
				case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC:
				case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:
				case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC: break; // (the graph's are bound when it is built)
				default: LIMEN_MSG_ERROR( "post {}: {} is of a kind it cannot be given", post.name, binding.name ); post.usable = false; break;
			}
		}
	#if LIMEN_USE_OPENVR
		if ( ext::openvr::enabled ) {
			limen::stl::string vertexShaderFilename = limen::io::resolveURI(limen::io::root+"/shaders/display/vr/stereo.vert.spv");
			limen::stl::string fragmentShaderFilename = limen::io::resolveURI(limen::io::root+"/shaders/display/vr/stereo.frag.spv");
			blitter.material.attachShader(vertexShaderFilename, ext::vulkan::enums::Shader::VERTEX, "vr");
			blitter.material.attachShader(fragmentShaderFilename, ext::vulkan::enums::Shader::FRAGMENT, "vr");

			auto& shader = blitter.material.getShader("fragment", "vr");
			shader.aliasAttachment("output", this, VK_IMAGE_LAYOUT_UNDEFINED, VK_FILTER_NEAREST, "samplerColor");
		}
	#endif
	}

	static bool registered = false;
	if ( !registered ) {
		registered = true;
		limen::console::registerCommand( "post", "The post passes (`engine.ext.vulkan.post`, a scene's `post`): `post` (each: its stage, whether it is on), `post <name> on|off`, `post <name> set <member> <json>`", []( const limen::stl::vector<limen::stl::string>& arguments ) -> limen::stl::string {
			if ( !ext::vulkan::hasRenderMode( "", true ) || ext::vulkan::getRenderMode( "", true ).getType() != "Deferred" ) return "error: no deferred render mode";
			auto& mode = (ext::vulkan::DeferredRenderMode&) ext::vulkan::getRenderMode( "", true );
			if ( arguments.empty() || arguments[0].empty() ) {
				limen::stl::string out;
				for ( const auto& post : mode.posts ) {
					limen::stl::string params;
					for ( const auto& [ key, values ] : post.params ) params += FMT_FORMAT( "{}{}={}", params.empty() ? "" : " ", key, limen::string::join( values, "," ) );
					out += FMT_FORMAT( "{}{} ({}, {}{}) {}", out.empty() ? "" : "\n", post.name, post.stage, post.enabled ? "on" : "off", post.usable ? "" : ", unusable", params );
				}
				return out.empty() ? "none" : out;
			}
			if ( !mode.post( arguments[0] ) ) return "error: no post pass " + arguments[0];
			if ( arguments.size() >= 2 && ( arguments[1] == "on" || arguments[1] == "off" ) ) { mode.postEnable( arguments[0], arguments[1] == "on" ); return arguments[0] + " " + arguments[1]; }
			if ( arguments.size() >= 4 && arguments[1] == "set" ) {
				limen::stl::string text;
				for ( size_t i = 3; i < arguments.size(); ++i ) text += ( i > 3 ? " " : "" ) + arguments[i];
				// numbers, comma or space separated (true/false: 1/0)
				limen::stl::vector<double> values;
				for ( auto part : limen::string::split( limen::string::replace( limen::string::replace( limen::string::replace( text, "[", " " ), "]", " " ), ",", " " ), " " ) ) {
					if ( part.empty() ) continue;
					if ( part == "true" || part == "false" ) { values.emplace_back( part == "true" ? 1.0 : 0.0 ); continue; }
					char* end = nullptr;
					const double v = std::strtod( part.c_str(), &end );
					if ( !end || *end ) return "error: not a number: " + part;
					values.emplace_back( v );
				}
				mode.postSet( arguments[0], arguments[2], values );
				return arguments[0] + " " + arguments[2] + " = " + limen::string::join( values, "," );
			}
			return "invalid invocation: post | post <name> on|off | post <name> set <member> <json>";
		});
	}

	this->build(true);
}

void ext::vulkan::DeferredRenderMode::build( bool resized ) {
	ext::vulkan::RenderMode::build();

	uint32_t width = this->width > 0 ? this->width : (ext::vulkan::settings::width * this->scale);
	uint32_t height = this->height > 0 ? this->height : (ext::vulkan::settings::height * this->scale);
	auto mips = limen::vector::mips( pod::Vector2ui{ width, height } );

	// if resized (or initialized)
	if ( resized ) {
	#if LIMEN_USE_FFX_FSR || LIMEN_USE_FFX_SDK
		if ( settings::pipelines::fsr && ext::fsr::frameUpscale ) {
			auto& shader = blitter.material.getShader("fragment");
			shader.textures.clear();
			shader.addTexture( "samplerColor" ).aliasTexture( ext::fsr::getRenderTarget() );
		}
	#endif

		if ( settings::pipelines::bloom ) {
			auto& shader = blitter.material.getShader("compute", "bloom-down");
			shader.setSpecializationConstants({
				{ "MIPS", mips },
			});
			shader.setDescriptorCounts({
				{ "outImage", mips },
			});
						
			ext::vulkan::Texture2D source;
			source.aliasAttachment( this->getAttachment("scratch") );
			::buildMippedViews( shader, source, this->postprocesses.bloom.views, mips );
		}

		if ( settings::pipelines::bloom ) {
			auto& shader = blitter.material.getShader("compute", "bloom-up");
			shader.setSpecializationConstants({
				{ "MIPS", mips },
			});
			shader.setDescriptorCounts({
				{ "outImage", mips },
			});

			ext::vulkan::Texture2D source;
			source.aliasAttachment( this->getAttachment("scratch") );
			::buildMippedViews( shader, source, this->postprocesses.bloom.viewsUp, mips );
		}

		if ( settings::pipelines::dof ) {
			auto& shader = blitter.material.getShader("compute", "dof-down");
			shader.setSpecializationConstants({
				{ "MIPS", mips },
			});
			shader.setDescriptorCounts({
				{ "outImage", mips },
			});
						
			ext::vulkan::Texture2D source;
			source.aliasAttachment( this->getAttachment("scratch") );
			::buildMippedViews( shader, source, this->postprocesses.dof.views, mips );
		}

		if ( settings::pipelines::dof ) {
			auto& shader = blitter.material.getShader("compute", "dof-up");
			shader.setSpecializationConstants({
				{ "MIPS", mips },
			});
			shader.setDescriptorCounts({
				{ "outImage", mips },
			});

			ext::vulkan::Texture2D source;
			source.aliasAttachment( this->getAttachment("scratch") );
			::buildMippedViews( shader, source, this->postprocesses.dof.viewsUp, mips );
		}

		if ( settings::pipelines::occlusion ) {
			auto& shader = blitter.material.getShader("compute", "depth-pyramid");
			shader.setSpecializationConstants({
				{ "MIPS", mips },
			});
			shader.setDescriptorCounts({
				{ "outImage", mips },
			});

			shader.textures.clear();

			this->depthPyramid.destroy(true);
			this->depthPyramid.fromBuffers( NULL, 0, VK_FORMAT_R32_SFLOAT, width, height, 1, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT, VK_IMAGE_LAYOUT_GENERAL );

			ext::vulkan::Texture2D& source = this->depthPyramid;
			source.sampler.descriptor.reduction.enabled = true;
			source.sampler.descriptor.reduction.mode = VK_SAMPLER_REDUCTION_MODE_MIN;
			::buildMippedViews( shader, source, this->postprocesses.depthPyramid.views, mips );
		}
	}

	if ( blitter.material.hasShader("compute", "pt-filter") ) {
		auto& shader = blitter.material.getShader("compute", "pt-filter");
		shader.metadata.aliases.buffers.clear();
		shader.aliasBuffer( "ptTemporal", this->pt.temporal );
		shader.aliasBuffer( "ptFilter", this->pt.filter );
		shader.aliasBuffer( "ptAux", this->pt.aux );
	}

	for ( const char* shaderName : { "deferred", "deferred-gi", "gi", "pt-paths", "bake" } ) if ( blitter.material.hasShader("compute", shaderName) ) {
		auto& shader = blitter.material.getShader("compute", shaderName);

		::aliasArrays( shader, *this );
	}

	// a post pass's buffers: the graph's it names (its own uniforms are its shader's)
	for ( auto& post : posts ) {
		if ( !post.usable ) continue;
		auto& shader = blitter.material.getShader( "compute", "post-" + post.name );
		shader.metadata.aliases.buffers.clear();
		for ( const auto& binding : ::bindingsOf( shader ) ) {
			const bool uniform = binding.type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER || binding.type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
			if ( !uniform && binding.type != VK_DESCRIPTOR_TYPE_STORAGE_BUFFER && binding.type != VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC ) continue;
			if ( auto* buffer = ::graphBufferOf( this->scene, binding.name ) ) shader.aliasBuffer( binding.name, *buffer );
			else if ( uniform && shader.hasUniform( binding.block ) ) continue;
			else { LIMEN_MSG_ERROR( "post {}: {} is no buffer it can be given", post.name, binding.name ); post.usable = false; break; }
		}
		post.writes = ext::vulkan::swapchain.buffers;
	}

	// (re)initialize pipelines
	{
		ext::vulkan::GraphicDescriptor descriptor = blitter.descriptor;

		blitter.update( blitter.descriptor );

		descriptor.renderMode = this->getName();
		descriptor.bind.width = width;
		descriptor.bind.height = height;
		descriptor.bind.depth = 1;

		if ( settings::pipelines::deferred && blitter.material.hasShader("compute", "deferred") ) {
			descriptor.pipeline = "deferred";
			descriptor.subpass = 0;
			descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
			blitter.update( descriptor );
			// shading with the GI and the passes that make its field are compiled on workers together
			if ( blitter.material.hasShader("compute", "gi") && blitter.material.hasShader("compute", "deferred-gi") ) {
				ext::vulkan::GraphicDescriptor shading = descriptor, passes = descriptor;
				shading.pipeline = "deferred-gi";
				passes.pipeline = "gi";
				if ( !giReady && !giPending && !giFailed ) {
					this->giStart( shading, passes );
					if ( ext::vulkan::async::wait( this, 80 ) ) ext::vulkan::async::poll();
				}
				if ( giReady ) {
					blitter.update( shading );
					blitter.update( passes );
				}
			}
		}

		if ( blitter.material.hasShader("compute", "pt-filter") ) {
			descriptor.aux = {};
			descriptor.pipeline = "pt-filter";
			descriptor.subpass = 0;
			descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
			blitter.update( descriptor );
		}

		if ( blitter.material.hasShader("compute", "pt-paths") ) {
			descriptor.aux = {};
			descriptor.pipeline = "pt-paths";
			descriptor.subpass = 0;
			descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
			blitter.update( descriptor );
		}

		if ( blitter.material.hasShader("compute", "bake") ) {
			descriptor.aux = {};
			descriptor.pipeline = "bake";
			descriptor.subpass = 0;
			descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
			blitter.update( descriptor );
		}

		if ( blitter.material.hasShader( "compute", "exposure" ) ) {
			descriptor.aux = {};
			descriptor.pipeline = "exposure";
			descriptor.subpass = 0;
			descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
			blitter.update( descriptor );
		}

		if ( settings::pipelines::bloom ) {
			descriptor.aux = mips;
			descriptor.pipeline = "bloom-down";
			descriptor.subpass = 0;
			descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
			blitter.update( descriptor );
		}

		if ( settings::pipelines::bloom ) {
			descriptor.aux = {};
			descriptor.pipeline = "bloom-up";
			descriptor.subpass = 0;
			descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
			blitter.update( descriptor );
		}

		if ( settings::pipelines::dof ) {
			descriptor.aux = {};
			descriptor.pipeline = "dof-focus";
			descriptor.subpass = 0;
			descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
			blitter.update( descriptor );
		}

		if ( settings::pipelines::dof ) {
			descriptor.aux = mips;
			descriptor.pipeline = "dof-down";
			descriptor.subpass = 0;
			descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
			blitter.update( descriptor );
		}

		if ( settings::pipelines::dof ) {
			descriptor.aux = {};
			descriptor.pipeline = "dof-up";
			descriptor.subpass = 0;
			descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
			blitter.update( descriptor );
		}

		if ( settings::pipelines::occlusion ) {
			descriptor.aux = mips;
			descriptor.pipeline = "depth-pyramid";
			descriptor.subpass = 0;
			descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
			blitter.update( descriptor );
		}

		for ( const auto& post : posts ) if ( post.usable ) {
			descriptor.aux = {};
			descriptor.pipeline = "post-" + post.name;
			descriptor.subpass = 0;
			descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
			blitter.update( descriptor );
		}
	#if LIMEN_USE_OPENVR
		if ( ext::openvr::enabled ) {
			auto descriptor = blitter.descriptor;
			descriptor.pipeline = "vr";
			descriptor.renderMode = "VR";
			descriptor.bind.point = VK_PIPELINE_BIND_POINT_GRAPHICS;
			descriptor.depth.test = false;
			descriptor.cullMode = ext::vulkan::enums::CullMode::NONE;
			blitter.update( descriptor );
		}
	#endif
	}
	// write the pipeline cache now, not only on close, a start given up on never does
	if ( this->device ) this->device->savePipelineCacheAsync();
}
void ext::vulkan::DeferredRenderMode::giStart( const GraphicDescriptor& shading, const GraphicDescriptor& passes ) {
	giPending = true;
	giFailed = false;
	giTasks = 2;
	giStarted = std::chrono::steady_clock::now();
	// `engine.scenes.gi.debug.compile delay` in ms: a slow compile, to see the frame before the swap
	const size_t delay = limen::scene::settings.gi.debug.compileDelay;
	for ( const auto& descriptor : { shading, passes } ) {
		ext::vulkan::async::schedule( this, FMT_FORMAT("pipeline {}", descriptor.pipeline ), [this, descriptor, delay]{
			if ( delay > 0 ) std::this_thread::sleep_for( std::chrono::milliseconds( delay ) );
			return blitter.initializePipeline( descriptor ).pipeline != VK_NULL_HANDLE;
		}, [this]( bool succeeded ){ this->giDone( succeeded ); } );
	}
}
void ext::vulkan::DeferredRenderMode::giDone( bool succeeded ) {
	if ( !succeeded ) giFailed = true;
	if ( giTasks > 0 && --giTasks > 0 ) return;
	giPending = false;
	if ( giFailed ) {
		LIMEN_MSG_ERROR("The GI's pipelines could not be made: it is not drawn with");
		return;
	}
	giReady = true;
	if ( this->device ) this->device->savePipelineCacheAsync();
	this->rebuild = true;
	limen::gi::warmFrames = std::max<uint32_t>( limen::gi::warmFrames, limen::gi::WARM_FRAMES );
	LIMEN_MSG_DEBUG_IN(Render, "The GI's pipelines are compiled ({} ms): it is drawn with", std::chrono::duration_cast<std::chrono::milliseconds>( std::chrono::steady_clock::now() - giStarted ).count());
}

void ext::vulkan::DeferredRenderMode::tick() {
	ext::vulkan::async::poll();
	ext::vulkan::RenderMode::tick();
	
	bool resized = (this->width == 0 && this->height == 0 && ext::vulkan::states::resized) || this->resized;
	bool rebuild = resized || ext::vulkan::states::rebuild || this->rebuild;

	uint32_t width = this->width > 0 ? this->width : (ext::vulkan::settings::width * this->scale);
	uint32_t height = this->height > 0 ? this->height : (ext::vulkan::settings::height * this->scale);
	auto mips = limen::vector::mips( pod::Vector2ui{ width, height } );

	// grid light is computed for one pixel in four, 16 bytes each; a larger frame is a new buffer and rebinds
	if ( limen::gi::screenOn() && this->gi.screen.buffer ) {
		if ( this->gi.screen.update( nullptr, VkDeviceSize( ( width + limen::gi::screenFactor() - 1 ) / limen::gi::screenFactor() ) * VkDeviceSize( ( height + limen::gi::screenFactor() - 1 ) / limen::gi::screenFactor() ) * 16 ) ) rebuild = true;
	}
	// what reflections find on the frame: each pixel's colour and depth, two frames of 8 bytes
	if ( limen::scene::settings.gi.enabled && ext::vulkan::settings::msaa <= 1 && this->gi.history.buffer ) {
		if ( this->gi.history.update( nullptr, VkDeviceSize( width ) * VkDeviceSize( height ) * VkDeviceSize( metadata.eyes ) * 16 ) ) rebuild = true;
	}

	// path history of a still view (`rt.accumulate`): a float per channel per pixel kept across frames, a buffer not an image since render target images are cleared each frame
	// a larger frame is a new buffer, shaders are bound again
	if ( ext::vulkan::settings::pipelines::rt && ext::vulkan::settings::msaa <= 1 && this->pt.history.buffer && limen::scene::settings.rt.accumulate ) {
		if ( this->pt.history.update( nullptr, VkDeviceSize( width ) * VkDeviceSize( height ) * VkDeviceSize( metadata.eyes ) * 16 ) ) rebuild = true;
	}

	if ( ext::vulkan::settings::pipelines::rt && ext::vulkan::settings::msaa <= 1 && this->pt.temporal.buffer && limen::scene::settings.rt.temporal > 0 ) {
		if ( this->pt.temporal.update( nullptr, VkDeviceSize( width ) * VkDeviceSize( height ) * VkDeviceSize( metadata.eyes ) * 32 ) ) rebuild = true;
		if ( this->pt.filter.update( nullptr, VkDeviceSize( width ) * VkDeviceSize( height ) * VkDeviceSize( metadata.eyes ) * 16 ) ) rebuild = true;
		if ( this->pt.aux.update( nullptr, VkDeviceSize( width ) * VkDeviceSize( height ) * VkDeviceSize( metadata.eyes ) * 4 ) ) rebuild = true;
		if ( this->pt.specular.update( nullptr, VkDeviceSize( width ) * VkDeviceSize( height ) * VkDeviceSize( metadata.eyes ) * 16 ) ) rebuild = true;
		// the pass that makes paths for some pixels: 16 bytes for each of the n by n of the frame
		const size_t screen = std::clamp<size_t>( limen::scene::settings.rt.sparse, 1, 4 );
		if ( screen > 1 ) {
			const VkDeviceSize cellsX = ( width + screen - 1 ) / screen, cellsY = ( height + screen - 1 ) / screen;
			if ( this->pt.sparse.update( nullptr, ( cellsX * cellsY + ( ( cellsX + 15 ) / 16 ) * ( ( cellsY + 15 ) / 16 ) ) * 16 ) ) rebuild = true;
		}
	}

	// rebuild rendertarget
	if ( resized ) {
		this->resized = false;
		rebuild = true;

		renderTarget.initialize( *renderTarget.device );
		

		forwardRenderTarget.width = renderTarget.width;
		forwardRenderTarget.height = renderTarget.height;
		forwardRenderTarget.scale = renderTarget.scale;
		forwardRenderTarget.attachments.clear();
		::premultiplied( forwardRenderTarget, forwardRenderTarget.aliasAttachment(this->getAttachment("color")) );
		forwardRenderTarget.aliasAttachment(this->getAttachment("depth_resolved"));
		forwardRenderTarget.initialize( *forwardRenderTarget.device );
	}

	// bake shading, display/deferred/comp/bake*.comp and common/bake.slangh: created when a bake first has texels to shade,
	// with rays where the device traces; its images and band are the bake's set
	if ( settings::pipelines::deferred && blitter.initialized && !blitter.material.hasShader( "compute", "bake" ) ) {
		const auto baking = ext::vulkan::bakeShading( this->scene );
		if ( baking.width ) {
			// without rays: the static field, once the renderer has built it
			const bool field = !baking.traces && giReady && limen::scene::settings.gi.enabled;
			const limen::stl::string filename = limen::io::root + "/shaders/display/deferred/comp/" + ( baking.traces ? "bake.rt.comp.spv" : field ? "bake.gi.comp.spv" : "bake.comp.spv" );
			blitter.material.attachShader( limen::io::resolveURI( filename ), ext::vulkan::enums::Shader::COMPUTE, "bake" );
			auto& shader = blitter.material.getShader( "compute", "bake" );
			shader.setSpecializationConstants({
				{ "TEXTURES", limen::scene::settings.max.textures2D },
				{ "CUBEMAPS", limen::scene::settings.max.texturesCube },
			});
			::aliasShadingAttachments( shader, *this, 1 );
			LIMEN_MSG_DEBUG_IN(Render, "Using bake shader: {}", filename);
			rebuild = true;
		}
	}

	// update blitter descriptor set
	if ( rebuild && blitter.initialized ) {
		this->build( resized );
	}

	// a post pass's params into its uniforms, one frame's each tick until each frame's has them
	for ( auto& post : posts ) {
		if ( !post.usable || !post.enabled || post.writes == 0 ) continue;
		auto& shader = blitter.material.getShader( "compute", "post-" + post.name );
		for ( const auto& [ name, definition ] : shader.metadata.definitions.uniforms ) {
			if ( ::graphBufferOf( this->scene, definition.variable ) ) continue;
			limen::stl::vector<uint8_t> bytes( definition.size, 0 );
			::pack( definition, post.params, bytes );
			shader.updateBuffer( (const void*) bytes.data(), bytes.size(), shader.getUniformBuffer( name ) );
		}
		--post.writes;
	}
}

ext::vulkan::DeferredRenderMode::Post* ext::vulkan::DeferredRenderMode::post( const limen::stl::string& name ) {
	for ( auto& post : posts ) if ( post.name == name ) return &post;
	return NULL;
}
void ext::vulkan::DeferredRenderMode::postEnable( const limen::stl::string& name, bool enabled ) {
	auto* post = this->post( name );
	if ( !post || post->enabled == enabled ) return;
	post->enabled = enabled;
	post->writes = ext::vulkan::swapchain.buffers;
	this->rerecord = true;
}
void ext::vulkan::DeferredRenderMode::postSet( const limen::stl::string& name, const limen::stl::string& key, const limen::stl::vector<double>& values ) {
	auto* post = this->post( name );
	if ( !post ) return;
	const auto found = post->params.find( key );
	if ( found != post->params.end() && found->second == values ) return;
	post->params[key] = values;
	post->writes = ext::vulkan::swapchain.buffers;
}
// slot by slot: what it has recorded, none of a bake's tile (whose shading is told once the frame that drew it is done)
bool ext::vulkan::DeferredRenderMode::recordsBySlot() const {
	if ( this->bakeRecorded ) return false;
	return this->commands.has( this->mostRecentCommandPoolId ) && const_cast<DeferredRenderMode*>( this )->getCommands( this->mostRecentCommandPoolId ).size() == ext::vulkan::swapchain.buffers;
}
void ext::vulkan::DeferredRenderMode::render() {
	if ( this->commands.container().empty() ) return;

	VK_COMMAND_BUFFER_CALLBACK( EXECUTE_BEGIN, VkCommandBuffer{}, 0, {} );

	// wait on the slot's previous deferred submit so its fence can be re-signaled
	VK_CHECK_RESULT(vkWaitForFences( *device, 1, &fences[states::currentBuffer], VK_TRUE, VK_DEFAULT_FENCE_TIMEOUT ));
	VK_CHECK_RESULT(vkResetFences( *device, 1, &fences[states::currentBuffer] ));
	// (its commands, stale since what it draws changed (a portal's view came or went), recorded again now it is not in use)
	if ( this->stale & ( 1u << states::currentBuffer ) ) this->recordSlot( states::currentBuffer );

	// (queue() waits for the uploads: the TLAS built from the copied instances, the draws, a bake's tile)
	VkSubmitInfo submitInfo = this->queue();
	{
		Device::UploadsSubmit* uploads = &this->uploads;
		device->submitFrame( QueueEnum::GRAPHICS, &submitInfo, &uploads, 1, fences[states::currentBuffer] );
	}
	if ( this->bakeRecorded ) ext::vulkan::bakeShaded( this->scene );
	
	VK_COMMAND_BUFFER_CALLBACK( EXECUTE_END, VkCommandBuffer{}, 0, {} );

	this->executed = true;
}
void ext::vulkan::DeferredRenderMode::destroy() {
	ext::vulkan::async::cancel( this );
	giPending = giReady = giFailed = false;
	forwardRenderTarget.destroy();

	// cleanup
	this->postprocesses.depthPyramid.atomicCounter.destroy(false);
	this->postprocesses.dof.focus.destroy(false);
	this->exposure.destroy(false);
	for ( auto* buffer : { &this->gi.screen, &this->gi.history, &this->pt.history, &this->pt.temporal, &this->pt.filter, &this->pt.aux, &this->pt.sparse, &this->pt.specular } ) buffer->destroy(false);
	this->depthPyramid.destroy(false);

	for ( auto* views : { &this->postprocesses.bloom.viewsUp, &this->postprocesses.dof.viewsUp } ) {
		for ( auto& view : *views ) {
			vkDestroyImageView(device->logicalDevice, view, nullptr);
			VK_UNREGISTER_HANDLE(view);
		}
		views->clear();
	}

	for ( auto& view : this->postprocesses.bloom.views ) {

		vkDestroyImageView(device->logicalDevice, view, nullptr);
		VK_UNREGISTER_HANDLE(view);
	}
	this->postprocesses.bloom.views.clear();

	for ( auto& view : this->postprocesses.dof.views ) {

		vkDestroyImageView(device->logicalDevice, view, nullptr);
		VK_UNREGISTER_HANDLE(view);
	}
	this->postprocesses.dof.views.clear();

	for ( auto& view : this->postprocesses.depthPyramid.views ) {

		vkDestroyImageView(device->logicalDevice, view, nullptr);
		VK_UNREGISTER_HANDLE(view);
	}
	this->postprocesses.depthPyramid.views.clear();
	
	ext::vulkan::RenderMode::destroy();
}

ext::vulkan::GraphicDescriptor ext::vulkan::DeferredRenderMode::bindGraphicDescriptor( const ext::vulkan::GraphicDescriptor& reference, size_t pass ) {
	ext::vulkan::GraphicDescriptor descriptor = ext::vulkan::RenderMode::bindGraphicDescriptor(reference, pass);
	if ( descriptor.renderMode != this->getName() ) descriptor.invalidated = true;
	return descriptor;
}
void ext::vulkan::DeferredRenderMode::createCommandBuffers( const limen::stl::vector<ext::vulkan::Graphic*>& graphics ) {
	uint32_t width = this->width > 0 ? this->width : (ext::vulkan::settings::width * this->scale);
	uint32_t height = this->height > 0 ? this->height : (ext::vulkan::settings::height * this->scale);

	VkCommandBufferBeginInfo cmdBufInfo = ext::vulkan::initializers::commandBufferBeginInfo();
	cmdBufInfo.flags = VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT;
	this->bakeRecorded = false;

	VkImageMemoryBarrier imageMemoryBarrier = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
	imageMemoryBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; // ext::vulkan::device.queueFamilyIndices.graphics; //VK_QUEUE_FAMILY_IGNORED
	imageMemoryBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; // ext::vulkan::device.queueFamilyIndices.graphics; //VK_QUEUE_FAMILY_IGNORED
	imageMemoryBarrier.subresourceRange.baseMipLevel = 0;
	imageMemoryBarrier.subresourceRange.levelCount = 1;
	imageMemoryBarrier.subresourceRange.baseArrayLayer = 0;
	imageMemoryBarrier.subresourceRange.layerCount = 1;
	imageMemoryBarrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;

	limen::stl::vector<RenderMode*> layers = ext::vulkan::getRenderModes(limen::stl::vector<limen::stl::string>{"RenderTarget", "Compute"}, false);
	
	auto& scene = limen::scene::current();
	const auto& grid = limen::graph::ofCurrentScene<limen::gi::SceneGrid>(); // read on recording threads: created with the scene, so the lookup never adds one

	auto& commands = getCommands( this->onlySlot >= 0 ? this->mostRecentCommandPoolId : limen::thread::current_id() );

	float depthClear = limen::matrix::reverseInfiniteProjection ? 0.0f : 1.0f;
	for ( auto graphic : graphics ) {
		auto descriptor = bindGraphicDescriptor(graphic->descriptor);
		depthClear = descriptor.depth.max;
		break;
	}
	limen::stl::vector<VkClearValue> clearValues;
	limen::stl::vector<pod::Vector4f> clears; // none: black
	limen::property::get( scene, "system.renderer.clear values", clears );
	for ( auto& attachment : renderTarget.attachments ) {
		pod::Vector4f clearColor = clearValues.size() < clears.size() ? clears[clearValues.size()] : pod::Vector4f{0, 0, 0, 0};
		auto& clearValue = clearValues.emplace_back();
		if ( attachment.descriptor.usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT ) {
			clearValue.color.float32[0] = clearColor[0];
			clearValue.color.float32[1] = clearColor[1];
			clearValue.color.float32[2] = clearColor[2];
			clearValue.color.float32[3] = clearColor[3];
		} else if ( attachment.descriptor.usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT ) {
			clearValue.depthStencil = { depthClear, 0 };
		}
	}
	bool shouldRecord = true;
	// the post passes of a stage, in their order
	const auto recordPosts = [&]( VkCommandBuffer commandBuffer, size_t frame, const limen::stl::string& stage ) {
		bool any = false;
		for ( const auto& post : posts ) {
			const auto pipeline = "post-" + post.name;
			if ( !post.usable || !post.enabled || post.stage != stage || !blitter.material.hasShader( "compute", pipeline ) ) continue;
			auto& shader = blitter.material.getShader( "compute", pipeline );
			ext::vulkan::GraphicDescriptor descriptor = blitter.descriptor;
			descriptor.renderMode = this->getName();
			descriptor.pipeline = pipeline;
			descriptor.bind.width = width;
			descriptor.bind.height = height;
			descriptor.bind.depth = metadata.eyes;
			descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
			descriptor.subpass = 0;

			::computeBarrier( commandBuffer );
			device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, FMT_FORMAT( "post[{}]", post.name ) );
			::transitionAttachmentsTo( this, shader, commandBuffer, frame );
			blitter.record( commandBuffer, descriptor );
			::transitionAttachmentsFrom( this, shader, commandBuffer, frame );
			any = true;
		}
		if ( any ) this->gpuMark( commandBuffer, frame, stage == "lit" ? "post lit" : "post final" );
	};
	for (size_t frame = 0; frame < commands.size(); ++frame) {
		if ( this->onlySlot >= 0 && frame != (size_t) this->onlySlot ) continue;
		auto commandBuffer = commands[frame];
		VK_CHECK_RESULT( vkBeginCommandBuffer(commandBuffer, &cmdBufInfo) );
		this->gpuTimestamp( commandBuffer, frame, true );
		device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::BEGIN, "begin" );

		// Fill GBuffer
		{
			VkRenderPassBeginInfo renderPassBeginInfo = {};
			renderPassBeginInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
			renderPassBeginInfo.pNext = nullptr;
			renderPassBeginInfo.renderArea.offset.x = 0;
			renderPassBeginInfo.renderArea.offset.y = 0;
			renderPassBeginInfo.renderArea.extent.width = width;
			renderPassBeginInfo.renderArea.extent.height = height;
			renderPassBeginInfo.clearValueCount = clearValues.size();
			renderPassBeginInfo.pClearValues = &clearValues[0];
			renderPassBeginInfo.renderPass = renderTarget.renderPass;
			renderPassBeginInfo.framebuffer = renderTarget.framebuffers[frame];

			// Update dynamic viewport state
			VkViewport viewport = {};
			viewport.width = (float) width;
			viewport.height = (float) height;
			viewport.minDepth = (float) 0.0f;
			viewport.maxDepth = (float) 1.0f;
			
			// Update dynamic scissor state
			VkRect2D scissor = {};
			scissor.extent.width = width;
			scissor.extent.height = height;
			scissor.offset.x = 0;
			scissor.offset.y = 0;
			
			size_t currentSubpass = 0;

		#if 1
			for ( auto& attachment : renderTarget.attachments ) {
				// transition attachments to general attachments for imageStore
				VkImageSubresourceRange subresourceRange;
				subresourceRange.baseMipLevel = 0;
				subresourceRange.baseArrayLayer = 0;
				subresourceRange.levelCount = attachment.descriptor.mips;
				subresourceRange.layerCount = renderTarget.views;
				subresourceRange.aspectMask = attachment.descriptor.usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				ext::vulkan::Texture::setImageLayout( commandBuffer, attachment.getImage(frame), VK_IMAGE_LAYOUT_UNDEFINED, attachment.descriptor.layout, subresourceRange );
			}
		#endif

			for ( auto& pipeline : metadata.pipelines ) {
				if ( pipeline == metadata.pipeline ) continue;
				if ( pipeline == "deferred" ) continue;
				for ( auto graphic : graphics ) {
					if ( graphic->descriptor.renderMode != this->getTarget() || ( metadata.offscreen && graphic->descriptor.aux == 2 ) ) continue; // (a feed draws no view model)
					ext::vulkan::GraphicDescriptor descriptor = bindGraphicDescriptor(graphic->descriptor, currentSubpass);
					descriptor.pipeline = pipeline;
					if ( pipeline == ext::vulkan::settings::pipelines::names::culling ) {
						descriptor.bind.width = graphic->descriptor.inputs.indirect.count;
						descriptor.bind.height = 1;
						descriptor.bind.depth = 1;
						descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
						descriptor.constant = 2;
						VkMemoryBarrier before = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
						before.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
						before.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
						vkCmdPipelineBarrier( commandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &before, 0, nullptr, 0, nullptr );
					} else if ( pipeline == "skinning" ) {
						descriptor.bind.width = graphic->descriptor.inputs.vertex.count;
						descriptor.bind.height = 1;
						descriptor.bind.depth = 1;
						descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
					} else if ( pipeline == "particles" ) {
						// particles moved on the GPU (ext::vulkan::particles): a thread a place (its quads' vertices, four a place); its pipeline made the first time
						if ( !graphic->material.hasShader( "compute", "particles" ) ) continue;
						descriptor.bind.width = graphic->descriptor.inputs.vertex.count / 4;
						descriptor.bind.height = 1;
						descriptor.bind.depth = 1;
						descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
						if ( !graphic->hasPipeline( descriptor ) ) graphic->update( descriptor );
						// (the frame before drew them and moved them: both done first)
						VkMemoryBarrier before = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
						before.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
						before.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
						vkCmdPipelineBarrier( commandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &before, 0, nullptr, 0, nullptr );
					}
					device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, FMT_FORMAT("graphic[{}]", pipeline) );
					graphic->record( commandBuffer, descriptor, 0, metadata.eyes, frame );
				}
			}

			{
				VkMemoryBarrier barrier = {};
				barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
				barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
				barrier.dstAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_SHADER_READ_BIT;

				vkCmdPipelineBarrier(
					commandBuffer,
					VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
					VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
					0, 1, &barrier, 0, nullptr, 0, nullptr
				);
			}

			// acceleration structures that follow what moves (skinned, refit from this frame's skinning) and the scene's from the host's instances (rays: the shading's, or a bake's)
			if ( ext::vulkan::tracing() ) {
				VkMemoryBarrier skinned = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
				skinned.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
				skinned.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
				vkCmdPipelineBarrier( commandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, 0, 1, &skinned, 0, nullptr, 0, nullptr );
				for ( auto graphic : graphics ) {
					if ( graphic->descriptor.renderMode != this->getTarget() || ( metadata.offscreen && graphic->descriptor.aux == 2 ) ) continue; // (a feed draws no view model)
					graphic->recordBottomAccelerationStructures( commandBuffer );
				}
				blitter.recordTopAccelerationStructure( commandBuffer );
			}

			// pre-renderpass commands
			VK_COMMAND_BUFFER_CALLBACK( CALLBACK_BEGIN, commandBuffer, frame, {
				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "callback[begin]" );
			} );

			device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::BEGIN, "renderPass[begin]" ) ;
			vkCmdBeginRenderPass(commandBuffer, &renderPassBeginInfo, VK_SUBPASS_CONTENTS_INLINE);
				vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
				vkCmdSetScissor(commandBuffer, 0, 1, &scissor);

				// render to geometry buffers
				{		
					size_t currentPass = 0;
					size_t currentDraw = 0;
					// skybox depth is a band of its own just before nothing, so the world still covers it
					static constexpr float SKY_DEPTH = 1.0e-6f;
					const bool skyBand = depthClear == 0.0f;
					VkViewport skyViewport = viewport;
					if ( skyBand ) skyViewport.maxDepth = SKY_DEPTH;
					vkCmdSetViewport(commandBuffer, 0, 1, &skyViewport);
					for ( auto graphic : graphics ) {
						if ( graphic->descriptor.renderMode != this->getTarget() || ( metadata.offscreen && graphic->descriptor.aux == 2 ) ) continue; // (a feed draws no view model)
						if ( graphic->descriptor.renderTarget != 0 /*this->getName()*/ ) continue;
						if ( graphic->descriptor.aux != 1 ) continue;
						ext::vulkan::GraphicDescriptor descriptor = bindGraphicDescriptor(graphic->descriptor, currentSubpass);
						device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, FMT_FORMAT("graphic[skybox][{}]", currentDraw) );
						graphic->record( commandBuffer, descriptor, 0, currentDraw++, frame );
					}
					// and as each view through a portal sees it (SKY_AUX and up: from its sky camera), each kept to where its opening is seen
					static constexpr uint32_t SKY_AUX = 32;
					for ( uint32_t portal = 0; portal < this->portalViews; ++portal ) {
						for ( auto graphic : graphics ) {
							if ( graphic->descriptor.renderMode != this->getTarget() || ( metadata.offscreen && graphic->descriptor.aux == 2 ) ) continue; // (a feed draws no view model)
							if ( graphic->descriptor.renderTarget != 0 ) continue;
							if ( graphic->descriptor.aux != 1 ) continue;
							ext::vulkan::GraphicDescriptor descriptor = bindGraphicDescriptor(graphic->descriptor, currentSubpass);
							descriptor.constant = SKY_AUX + portal;
							device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, FMT_FORMAT("graphic[skybox portal {}][{}]", portal, currentDraw) );
							graphic->record( commandBuffer, descriptor, 0, currentDraw++, frame );
						}
					}
					vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
					// clear depth buffer
					if ( currentDraw > 0 && !skyBand ) {
						VkClearAttachment clearDepth = {};
						clearDepth.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
						clearDepth.clearValue.depthStencil = { depthClear, 0 };

						VkClearRect clearRect = {};
						clearRect.rect.offset = { 0, 0 };
						clearRect.rect.extent = { width, height };
						clearRect.baseArrayLayer = 0;
						clearRect.layerCount = 1;

						vkCmdClearAttachments(commandBuffer, 1, &clearDepth, 1, &clearRect);
					}
					// render normal geometry
					for ( auto graphic : graphics ) {
						// only draw graphics that are assigned to this type of render mode
						if ( graphic->descriptor.renderMode != this->getTarget() || ( metadata.offscreen && graphic->descriptor.aux == 2 ) ) continue; // (a feed draws no view model)
						if ( graphic->descriptor.renderTarget != 0 /*this->getName()*/ ) continue;
						if ( graphic->descriptor.aux != 0 ) continue;
						ext::vulkan::GraphicDescriptor descriptor = bindGraphicDescriptor(graphic->descriptor, currentSubpass);
						device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, FMT_FORMAT("graphic[{}]", currentDraw) );
						graphic->record( commandBuffer, descriptor, 0, currentDraw++, frame );
					}
					// the views through portals: the same geometry by each one's eye (its `aux`, PORTAL_AUX and up), each kept to its opening by the shaders, in the
					// same depth (a way through a portal is as long as it is in the world)
					static constexpr uint32_t PORTAL_AUX = 16;
					for ( uint32_t portal = 0; portal < this->portalViews; ++portal ) {
						for ( auto graphic : graphics ) {
							if ( graphic->descriptor.renderMode != this->getTarget() || ( metadata.offscreen && graphic->descriptor.aux == 2 ) ) continue; // (a feed draws no view model)
							if ( graphic->descriptor.renderTarget != 0 ) continue;
							if ( graphic->descriptor.aux != 0 ) continue;
							ext::vulkan::GraphicDescriptor descriptor = bindGraphicDescriptor(graphic->descriptor, currentSubpass);
							descriptor.constant = PORTAL_AUX + portal;
							device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, FMT_FORMAT("graphic[portal {}][{}]", portal, currentDraw) );
							graphic->record( commandBuffer, descriptor, 0, currentDraw++, frame );
						}
					}
					// what is halfway through one, again where it comes out (GHOST_AUX and up): its drawable's draws alone, of which the shaders keep its object,
					// turned through (not the scene's: a ghost was every vertex of the map again)
					static constexpr uint32_t GHOST_AUX = 24;
					for ( uint32_t ghost = 0; ghost < this->portalGhosts; ++ghost ) {
						const auto* drawn = ext::vulkan::drawableGraphic( this->portalGhostDrawables[ghost] );
						if ( !drawn ) continue;
						for ( auto graphic : graphics ) {
							if ( graphic != drawn ) continue;
							if ( graphic->descriptor.renderMode != this->getTarget() || ( metadata.offscreen && graphic->descriptor.aux == 2 ) ) continue; // (a feed draws no view model)
							if ( graphic->descriptor.renderTarget != 0 ) continue;
							if ( graphic->descriptor.aux != 0 ) continue;
							ext::vulkan::GraphicDescriptor descriptor = bindGraphicDescriptor(graphic->descriptor, currentSubpass);
							descriptor.constant = GHOST_AUX + ghost;
							device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, FMT_FORMAT("graphic[ghost {}][{}]", ghost, currentDraw) );
							graphic->record( commandBuffer, descriptor, 0, currentDraw++, frame );
						}
					}
					// view models last, in a band of depth of their own nearest the eye: over everything, never into a wall
					static constexpr float VIEW_DEPTH = 0.01f;
					VkViewport viewViewport = viewport;
					if ( skyBand ) viewViewport.minDepth = 1.0f - VIEW_DEPTH; else viewViewport.maxDepth = VIEW_DEPTH;
					bool viewed = false;
					for ( auto graphic : graphics ) {
						if ( graphic->descriptor.renderMode != this->getTarget() || ( metadata.offscreen && graphic->descriptor.aux == 2 ) ) continue; // (a feed draws no view model)
						if ( graphic->descriptor.renderTarget != 0 ) continue;
						if ( graphic->descriptor.aux != 2 ) continue;
						if ( !viewed ) { vkCmdSetViewport(commandBuffer, 0, 1, &viewViewport); viewed = true; }
						ext::vulkan::GraphicDescriptor descriptor = bindGraphicDescriptor(graphic->descriptor, currentSubpass);
						device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, FMT_FORMAT("graphic[view][{}]", currentDraw) );
						graphic->record( commandBuffer, descriptor, 0, currentDraw++, frame );
					}
					if ( viewed ) vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
				}
			device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::END, "renderPass[end]" );
			vkCmdEndRenderPass(commandBuffer);
			this->gpuMark( commandBuffer, frame, "geometry" );

		#if 1
			if ( settings::pipelines::deferred && blitter.material.hasShader("compute", "deferred") ) {
				VkMemoryBarrier computeBarrier = {};
				computeBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
				computeBarrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
				computeBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
				vkCmdPipelineBarrier( commandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &computeBarrier, 0, nullptr, 0, nullptr );

				const char* shadingName = giReady ? "deferred-gi" : "deferred";
				auto& shader = blitter.material.getShader("compute", shadingName);
				ext::vulkan::GraphicDescriptor descriptor = blitter.descriptor;
				descriptor.renderMode = this->getName();
				descriptor.pipeline = shadingName;
				descriptor.bind.width = width;
				descriptor.bind.height = height;
				descriptor.bind.depth = metadata.eyes;
				descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
				descriptor.subpass = 0;

				// transition attachments to general attachments for imageStore
				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsTo( this, shader, commandBuffer, frame );

				// radiance of the world's grid for this frame's lights and shadow maps
				if ( giReady && limen::scene::settings.gi.enabled && grid.pass.surface > 0 ) {
					const uint32_t P = limen::gi::GI_CASCADE_PROBES;
					const bool dynamicNow = limen::gi::dynamicOn() && limen::gi::dynamicActive;
					// dynamic bricks with any voxels, passes take GI_DYNAMIC_POOL threads and step on
					const uint32_t dynamicBricks = dynamicNow ? limen::gi::GI_DYNAMIC_POOL * 512 : 1, dynamicTriangles = dynamicNow ? std::max( 1u, std::min( limen::gi::dynamicTriangles, limen::gi::GI_DYNAMIC_TRIANGLES ) ) * limen::gi::GI_DYNAMIC_LANES : 1;
					const auto dynamicLevel = [&]( uint32_t level ) { return dynamicNow ? ( limen::gi::GI_DYNAMIC_VOXELS >> ( 3 * level ) ) : 1u; };
					const uint32_t threads[limen::gi::GI_LIGHT_DONE_PASS] = { dynamicNow ? limen::gi::GI_DYNAMIC_BRICKS : 1, dynamicTriangles, dynamicBricks, grid.pass.surface, dynamicBricks, grid.pass.bricks * 73, grid.pass.lattice[0], grid.pass.lattice[1], grid.pass.lattice[2], grid.pass.lattice[3], dynamicNow ? limen::gi::GI_DYNAMIC_POOL * 73 : 1, dynamicLevel( 4 ), dynamicLevel( 5 ), dynamicLevel( 6 ), limen::gi::PROXIES * 6 * limen::gi::GI_PROXY_FACE, limen::gi::GI_CASCADE_PROBE_COUNT, ( P >> 3 ) * ( P >> 3 ) * ( P >> 3 ) * 1024, ( P >> 2 ) * ( P >> 2 ) * ( P >> 2 ) * 256, ( P >> 1 ) * ( P >> 1 ) * ( P >> 1 ) * 64, P * P * P * 16, ( ( width + limen::gi::screenFactor() - 1 ) / limen::gi::screenFactor() ) * ( ( height + limen::gi::screenFactor() - 1 ) / limen::gi::screenFactor() ), ( limen::gi::GI_LIGHT_BUDGET + limen::gi::GI_LIGHT_ASK_FRAME ) * 8 * limen::gi::lightWordsMax() /* (22, the light masks: a thread for 4 lights of each voxel that has its turn in a frame, and of each one asked for, for the most words the masks can have: the buffer says how many it has, and its threads past them find no voxel, so the dispatch is the same whatever buffer the frame was recorded with) */, limen::gi::GI_LIGHT_BUDGET + limen::gi::GI_LIGHT_ASK_FRAME /* (23: the voxels that had their turn or were asked for) */ };
					// passes in groups with no reads of another's writes: one barrier per group, may overlap
					// 1 to 3 voxelize, 4 light static, 5 + 16 moving and probes, 15 shapes, 6 to 10 static levels, 11 to 14 dynamic, 17 to 20 cascades, 21 the
					// screen's, then 22 and 23 the light masks: those the screen's pixels and the moving voxels asked for are made before the shading reads them
					static const uint32_t groups[][3] = { { 1, 0, 0 }, { 2, 0, 0 }, { 3, 0, 0 }, { 4, 0, 0 }, { 5, 16, 0 }, { 15, 0, 0 }, { 6, 11, 17 }, { 7, 12, 18 }, { 8, 13, 19 }, { 9, 14, 20 }, { 10, 0, 0 }, { 21, 0, 0 }, { 22, 0, 0 }, { 23, 0, 0 } };
					const uint32_t last = limen::gi::GI_PASSES + ( limen::gi::cascadesOn() ? limen::gi::GI_CASCADE_PASSES : 0 );
					for ( const auto& group : groups ) {
						uint32_t recorded[3] = { 0, 0, 0 }, count = 0;
						for ( uint32_t pass : group ) {
							if ( pass == 0 ) continue;
							if ( pass == limen::gi::GI_SCREEN_PASS ) { if ( !limen::gi::screenOn() ) continue; } // after the cascades, which it reads
							else if ( pass == limen::gi::GI_LIGHT_PASS || pass == limen::gi::GI_LIGHT_DONE_PASS ) { if ( !limen::gi::lightMasksOn() ) continue; }
							else if ( last < pass ) continue;
							if ( !dynamicNow && ( pass <= 3 || pass == 5 || ( 11 <= pass && pass <= 14 ) ) ) continue;
							if ( pass == 15 && !limen::scene::settings.gi.debug.proxies ) continue;
							recorded[count++] = pass;
						}
						if ( count == 0 ) continue;
						VkMemoryBarrier giBarrier = {};
						giBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
						giBarrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
						giBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
						vkCmdPipelineBarrier( commandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &giBarrier, 0, nullptr, 0, nullptr );
						for ( uint32_t k = 0; k < count; ++k ) {
							const uint32_t pass = recorded[k];
							ext::vulkan::GraphicDescriptor giDescriptor = descriptor;
							giDescriptor.pipeline = "gi";
							giDescriptor.constant = pass;
							giDescriptor.bind.width = limen::gi::GI_PASS_WIDTH;
							giDescriptor.bind.height = std::max<uint32_t>( 1, ( threads[pass - 1] + limen::gi::GI_PASS_WIDTH - 1 ) / limen::gi::GI_PASS_WIDTH );
							if ( pass == limen::gi::GI_SCREEN_PASS ) { giDescriptor.bind.width = ( width + limen::gi::screenFactor() - 1 ) / limen::gi::screenFactor(); giDescriptor.bind.height = ( height + limen::gi::screenFactor() - 1 ) / limen::gi::screenFactor(); }
							giDescriptor.bind.depth = 1;
							device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "gi" );
							blitter.record(commandBuffer, giDescriptor, 0, 0, frame);
						}
						// `profile summary` zones: what moves voxelized (1 to 3), static voxels lit (4), what moves with the probes (5), levels with cascades (6 to 14, 17 to 20)
						switch ( recorded[0] ) {
							case 1: this->gpuMark( commandBuffer, frame, "gi dynamic clear" ); break;
							case 2: this->gpuMark( commandBuffer, frame, "gi dynamic triangles" ); break;
							case 3: this->gpuMark( commandBuffer, frame, "gi dynamic resolve" ); break;
							case 22: this->gpuMark( commandBuffer, frame, "gi light masks" ); break;
							case 4: this->gpuMark( commandBuffer, frame, "gi static radiance" ); break;
							case 5: case 16: this->gpuMark( commandBuffer, frame, "gi dynamic radiance and probes" ); break;
							case 10: this->gpuMark( commandBuffer, frame, "gi levels and cascades" ); break;
							case 21: this->gpuMark( commandBuffer, frame, "gi screen" ); break;
						}
					}
					VkMemoryBarrier giDone = {};
					giDone.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
					giDone.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
					giDone.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
					vkCmdPipelineBarrier( commandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &giDone, 0, nullptr, 0, nullptr );
				}

				// paths of one pixel in `rt.sparse` by `rt.sparse`, before the shading
				if ( blitter.material.hasShader("compute", "pt-paths") ) {
					const uint32_t screen = std::clamp<uint32_t>( limen::scene::settings.rt.sparse, 2, 4 );
					VkMemoryBarrier pathsBarrier = {};
					pathsBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
					pathsBarrier.srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
					pathsBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
					vkCmdPipelineBarrier( commandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &pathsBarrier, 0, nullptr, 0, nullptr );
					ext::vulkan::GraphicDescriptor pathsDescriptor = descriptor;
					pathsDescriptor.pipeline = "pt-paths";
					pathsDescriptor.bind.width = ( width + screen - 1 ) / screen;
					pathsDescriptor.bind.height = ( height + screen - 1 ) / screen;
					pathsDescriptor.bind.depth = 1;
					device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "pt[paths]" );
					blitter.record(commandBuffer, pathsDescriptor, 0, 0, frame);
					this->gpuMark( commandBuffer, frame, "pt paths" );
					VkMemoryBarrier pathsDone = {};
					pathsDone.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
					pathsDone.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
					pathsDone.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
					vkCmdPipelineBarrier( commandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &pathsDone, 0, nullptr, 0, nullptr );
				}

				// the bake's band, from its set
				const auto baking = ext::vulkan::bakeShading( this->scene );
				ext::vulkan::GraphicDescriptor bakeDescriptor = descriptor;
				bakeDescriptor.pipeline = "bake";
				bakeDescriptor.bind.width = baking.width;
				bakeDescriptor.bind.height = baking.height;
				bakeDescriptor.bind.depth = 1;
				if ( baking.width && blitter.material.hasShader( "compute", "bake" ) && blitter.hasPipeline( bakeDescriptor ) ) {
					VkMemoryBarrier before = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
					before.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
					before.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
					vkCmdPipelineBarrier( commandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &before, 0, nullptr, 0, nullptr );
					device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "bake" );
					blitter.record( commandBuffer, bakeDescriptor, 0, 0, frame );
					this->gpuMark( commandBuffer, frame, "bake" );
					this->bakeRecorded = true;
				}

				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "deferred" );
				blitter.record(commandBuffer, descriptor, 0, 0, frame);
				this->gpuMark( commandBuffer, frame, "deferred shading" );

				// transition attachments back to shader read layouts
				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsFrom( this, shader, commandBuffer, frame );
			}

			// filter of the paths' light: a pass per tap spread (1, 2, 4 pixels apart), the last puts the light in the frame
			if ( blitter.material.hasShader("compute", "pt-filter") ) {
				auto& shader = blitter.material.getShader("compute", "pt-filter");
				ext::vulkan::GraphicDescriptor descriptor = blitter.descriptor;
				descriptor.renderMode = this->getName();
				descriptor.pipeline = "pt-filter";
				descriptor.bind.width = width;
				descriptor.bind.height = height;
				descriptor.bind.depth = metadata.eyes;
				descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
				descriptor.subpass = 0;

				::computeBarrier( commandBuffer );
				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsTo( this, shader, commandBuffer, frame );
				const uint32_t passes = std::min<uint32_t>( limen::scene::settings.rt.filter, 3 );
				for ( uint32_t pass = 0; pass < passes; ++pass ) {
					descriptor.constant = pass | ( pass + 1 == passes ? 0x100u : 0u );
					device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "pt[filter]" );
					blitter.record( commandBuffer, descriptor );
					::computeBarrier( commandBuffer );
				}
				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsFrom( this, shader, commandBuffer, frame );
				this->gpuMark( commandBuffer, frame, "pt filter" );
			}

			// construct depth pyramid, forward writes blended depth which hides nothing, next frame culls by it
			if ( settings::pipelines::occlusion && blitter.material.hasShader("compute", "depth-pyramid") ) {
				auto& shader = blitter.material.getShader("compute", "depth-pyramid");
				auto mips = limen::vector::mips( pod::Vector2ui{ width, height } );

				uint32_t dispatchX = (width + 63) / 64;
				uint32_t dispatchY = (height + 63) / 64;
				uint32_t numWorkGroups = dispatchX * dispatchY;
				auto& pushConstant = shader.pushConstants.front().get<::PushConstants>();
				pushConstant = {
					.mips = mips,
					.numWorkGroups = numWorkGroups,
					.workGroupOffset = 0,
				};

				ext::vulkan::GraphicDescriptor descriptor = blitter.descriptor;
				descriptor.renderMode = this->getName();
				descriptor.aux = mips;
				descriptor.pipeline = "depth-pyramid";
				descriptor.bind.width = dispatchX * 256;
				descriptor.bind.height = dispatchY;
				descriptor.bind.depth = metadata.eyes;
				descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
				descriptor.subpass = 0;

				// reset counter buffer
				vkCmdFillBuffer(commandBuffer, this->postprocesses.depthPyramid.atomicCounter.buffer, 0, 4, 0);
				VkMemoryBarrier counterBarrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
				counterBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
				counterBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
				vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &counterBarrier, 0, nullptr, 0, nullptr);

				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsTo( this, shader, commandBuffer, frame );

				blitter.record(commandBuffer, descriptor);

				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsFrom( this, shader, commandBuffer, frame );
				this->gpuMark( commandBuffer, frame, "depth pyramid" );
			}

			// forward+
			{
				{
					// what the GI's passes wrote this frame, which its fragments light by
					VkMemoryBarrier giBarrier = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
					giBarrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
					giBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
					vkCmdPipelineBarrier( commandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 1, &giBarrier, 0, nullptr, 0, nullptr );

					device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "forward:setImageLayout" );

					// Transition Color
					VkImageSubresourceRange colorRange = {};
					colorRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
					colorRange.baseMipLevel = 0;
					colorRange.levelCount = 1;
					colorRange.baseArrayLayer = 0;
					colorRange.layerCount = metadata.eyes;

					ext::vulkan::Texture::setImageLayout(
						commandBuffer,
						forwardRenderTarget.attachments[0].getImage(frame),
						VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
						VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
						colorRange
					);

					// Transition Depth
					VkImageSubresourceRange depthRange = colorRange;
					depthRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;

					ext::vulkan::Texture::setImageLayout(
						commandBuffer,
						forwardRenderTarget.attachments[1].getImage(frame),
						VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
						VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
						depthRange
					);
				}

				renderPassBeginInfo.clearValueCount = 0;
				renderPassBeginInfo.pClearValues = NULL;
				renderPassBeginInfo.renderPass = forwardRenderTarget.renderPass;
				renderPassBeginInfo.framebuffer = forwardRenderTarget.framebuffers[frame];

				vkCmdBeginRenderPass(commandBuffer, &renderPassBeginInfo, VK_SUBPASS_CONTENTS_INLINE);
					vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
					vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
					// render to geometry buffers
					{		
						size_t currentPass = 0;
						size_t currentDraw = 0;
						// what is a view model's (a muzzle's flash) in their band of depth, as the geometry pass drew them: hidden by the gun in front of it
						VkViewport viewViewport = viewport;
						if ( depthClear == 0.0f ) viewViewport.minDepth = 1.0f - 0.01f; else viewViewport.maxDepth = 0.01f; // (VIEW_DEPTH, its band: the far end of a reversed depth)
						for ( auto graphic : graphics ) {
							// only draw graphics that are assigned to this type of render mode
							if ( graphic->descriptor.renderMode != this->getTarget() || ( metadata.offscreen && graphic->descriptor.aux == 2 ) ) continue; // (a feed draws no view model)
							if ( graphic->descriptor.renderTarget != 1 /*"forward"*/ ) continue;
							//if ( graphic->descriptor.pipeline != "forward" ) continue;
							ext::vulkan::GraphicDescriptor descriptor = bindGraphicDescriptor(graphic->descriptor, currentSubpass);
							//descriptor.renderTarget = 1;
							device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, FMT_FORMAT("graphic[{}]", currentDraw) );
							const bool viewed = graphic->descriptor.aux == 2;
							if ( viewed ) vkCmdSetViewport( commandBuffer, 0, 1, &viewViewport );
							graphic->record( commandBuffer, descriptor, 0, currentDraw++, frame );
							if ( viewed ) vkCmdSetViewport( commandBuffer, 0, 1, &viewport );
						}
						// and by each portal's view, as the geometry pass: what reads the portals' views (graphs, sprites, world text: their shaders keep it to its
						// opening; the rest, debug lines, have none)
						if ( this->portalViews > 0 ) {
							for ( uint32_t portal = 0; portal < this->portalViews; ++portal ) for ( auto graphic : graphics ) {
								if ( graphic->descriptor.renderMode != this->getTarget() || ( metadata.offscreen && graphic->descriptor.aux == 2 ) ) continue; // (a feed draws no view model)
								if ( graphic->descriptor.renderTarget != 1 || graphic->descriptor.aux != 0 ) continue;
								if ( !graphic->material.hasShader( "vertex" ) || !graphic->material.getShader( "vertex" ).hasUniform( "Portals" ) ) continue;
								ext::vulkan::GraphicDescriptor descriptor = bindGraphicDescriptor(graphic->descriptor, currentSubpass);
								descriptor.constant = 16 + portal; // (PORTAL_AUX)
								device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, FMT_FORMAT("graphic[forward portal {}][{}]", portal, currentDraw) );
								graphic->record( commandBuffer, descriptor, 0, currentDraw++, frame );
							}
						}
					}
				vkCmdEndRenderPass(commandBuffer);
				this->gpuMark( commandBuffer, frame, "forward" );
			}

			recordPosts( commandBuffer, frame, "lit" );

			// the exposure: measured (one group), then the frame scaled by it
			if ( blitter.material.hasShader( "compute", "exposure" ) ) {
				auto& shader = blitter.material.getShader( "compute", "exposure" );
				ext::vulkan::GraphicDescriptor descriptor = blitter.descriptor;
				descriptor.renderMode = this->getName();
				descriptor.pipeline = "exposure";
				descriptor.bind.depth = 1;
				descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
				descriptor.subpass = 0;
				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsTo( this, shader, commandBuffer, frame );
				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "exposure" );
				descriptor.constant = 0;
				descriptor.bind.width = 16;
				descriptor.bind.height = 16;
				blitter.record( commandBuffer, descriptor );
				::computeBarrier( commandBuffer );
				descriptor.constant = 1;
				descriptor.bind.width = width;
				descriptor.bind.height = height;
				blitter.record( commandBuffer, descriptor );
				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsFrom( this, shader, commandBuffer, frame );
				::computeBarrier( commandBuffer );
				this->gpuMark( commandBuffer, frame, "exposure" );
			}

			if ( settings::pipelines::bloom && blitter.material.hasShader("compute", "bloom-down") ) {
				auto& shader = blitter.material.getShader("compute", "bloom-down");
				auto mips = limen::vector::mips( pod::Vector2ui{ width, height } );

				auto& pushConstant = shader.pushConstants.front().get<::PushConstants>();
				pushConstant = {
					.mips = 2,
					.numWorkGroups = 0,
					.workGroupOffset = 0,
				};

				// a thread per texel of the first level, 16x16 group is 32x32 of the frame
				ext::vulkan::GraphicDescriptor descriptor = blitter.descriptor;
				descriptor.renderMode = this->getName();
				descriptor.aux = mips;
				descriptor.pipeline = "bloom-down";
				descriptor.bind.width = std::max<uint32_t>( width >> 1, 1 );
				descriptor.bind.height = std::max<uint32_t>( height >> 1, 1 );
				descriptor.bind.depth = metadata.eyes;
				descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
				descriptor.subpass = 0;

				// transition attachments to general attachments for imageStore
				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsTo( this, shader, commandBuffer, frame );

				// dispatch compute shader				
				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "bloom[down]" );
				blitter.record( commandBuffer, descriptor );
				this->gpuMark( commandBuffer, frame, "bloom down" );
			
			/*
				ext::vulkan::Texture2D source;
				source.aliasAttachment( this->getAttachment("scratch") );
				source.generateMipmaps( commandBuffer );
			*/

				// transition attachments back to shader read layouts
				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsFrom( this, shader, commandBuffer, frame );
			}

			if ( settings::pipelines::bloom && blitter.material.hasShader("compute", "bloom-up") ) {
				auto& shader = blitter.material.getShader("compute", "bloom-up");
				ext::vulkan::GraphicDescriptor descriptor = blitter.descriptor;
				descriptor.renderMode = this->getName();
				descriptor.pipeline = "bloom-up";
				descriptor.bind.width = width;
				descriptor.bind.height = height;
				descriptor.bind.depth = metadata.eyes;
				descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
				descriptor.subpass = 0;

				// transition attachments to general attachments for imageStore
				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsTo( this, shader, commandBuffer, frame );

				// dispatch compute shader				
				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "bloom[up]" );
				{
					// levels after the first from the one above (one dispatch each), then the chain from the coarsest, then the frame's
					const uint32_t levels = std::min<uint32_t>( limen::vector::mips( pod::Vector2ui{ width, height } ) - 1, ::postprocesses::BLOOM_LEVELS );
					for ( uint32_t level = 2; level <= levels; ++level ) {
						descriptor.constant = ::postprocesses::UP_DOWN + level;
						descriptor.bind.width = std::max<uint32_t>( width >> level, 1 );
						descriptor.bind.height = std::max<uint32_t>( height >> level, 1 );
						blitter.record( commandBuffer, descriptor );
						::computeBarrier( commandBuffer );
					}
					for ( uint32_t level = levels; level >= 1; --level ) {
						descriptor.constant = level;
						descriptor.bind.width = std::max<uint32_t>( width >> level, 1 );
						descriptor.bind.height = std::max<uint32_t>( height >> level, 1 );
						blitter.record( commandBuffer, descriptor );
						::computeBarrier( commandBuffer );
					}
					descriptor.constant = ::postprocesses::UP_FINAL;
					descriptor.bind.width = width;
					descriptor.bind.height = height;
					blitter.record( commandBuffer, descriptor );
				}

				// transition attachments back to shader read layouts
				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsFrom( this, shader, commandBuffer, frame );
				this->gpuMark( commandBuffer, frame, "bloom up" );
			}

			// where the eye focuses: one group, before the downsample that reads it
			if ( settings::pipelines::dof && blitter.material.hasShader("compute", "dof-focus") ) {
				auto& shader = blitter.material.getShader("compute", "dof-focus");
				ext::vulkan::GraphicDescriptor descriptor = blitter.descriptor;
				descriptor.renderMode = this->getName();
				descriptor.pipeline = "dof-focus";
				descriptor.bind.width = 64;
				descriptor.bind.height = 1;
				descriptor.bind.depth = 1;
				descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
				descriptor.subpass = 0;

				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsTo( this, shader, commandBuffer, frame );
				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "dof[focus]" );
				blitter.record( commandBuffer, descriptor );
				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsFrom( this, shader, commandBuffer, frame );
				::computeBarrier( commandBuffer );
			}

			if ( settings::pipelines::dof && blitter.material.hasShader("compute", "dof-down") ) {
				auto& shader = blitter.material.getShader("compute", "dof-down");
				auto mips = limen::vector::mips( pod::Vector2ui{ width, height } );

				auto& pushConstant = shader.pushConstants.front().get<::PushConstants>();
				pushConstant = {
					.mips = 2,
					.numWorkGroups = 0,
					.workGroupOffset = 0,
				};

				// a thread per texel of the first level, 16x16 group is 32x32 of the frame
				ext::vulkan::GraphicDescriptor descriptor = blitter.descriptor;
				descriptor.renderMode = this->getName();
				descriptor.aux = mips;
				descriptor.pipeline = "dof-down";
				descriptor.bind.width = std::max<uint32_t>( width >> 1, 1 );
				descriptor.bind.height = std::max<uint32_t>( height >> 1, 1 );
				descriptor.bind.depth = metadata.eyes;
				descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
				descriptor.subpass = 0;

				// transition attachments to general attachments for imageStore
				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsTo( this, shader, commandBuffer, frame );

				// dispatch compute shader				
				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "dof[down]" );
				blitter.record( commandBuffer, descriptor );
				this->gpuMark( commandBuffer, frame, "dof down" );
			
			/*
				ext::vulkan::Texture2D source;
				source.aliasAttachment( this->getAttachment("scratch") );
				source.generateMipmaps( commandBuffer );
			*/

				// transition attachments back to shader read layouts
				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsFrom( this, shader, commandBuffer, frame );
			}

			if ( settings::pipelines::dof && blitter.material.hasShader("compute", "dof-up") ) {
				auto& shader = blitter.material.getShader("compute", "dof-up");
				ext::vulkan::GraphicDescriptor descriptor = blitter.descriptor;
				descriptor.renderMode = this->getName();
				descriptor.pipeline = "dof-up";
				descriptor.bind.width = width;
				descriptor.bind.height = height;
				descriptor.bind.depth = metadata.eyes;
				descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
				descriptor.subpass = 0;

				// transition attachments to general attachments for imageStore
				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsTo( this, shader, commandBuffer, frame );

				// dispatch compute shader				
				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "dof[up]" );
				{
					const uint32_t top = std::min<uint32_t>( limen::vector::mips( pod::Vector2ui{ width, height } ) - 1, ::postprocesses::DOF_LEVELS );
					for ( uint32_t level = 2; level <= top; ++level ) {
						descriptor.constant = ::postprocesses::UP_DOWN + level;
						descriptor.bind.width = std::max<uint32_t>( width >> level, 1 );
						descriptor.bind.height = std::max<uint32_t>( height >> level, 1 );
						blitter.record( commandBuffer, descriptor );
						::computeBarrier( commandBuffer );
					}
					for ( uint32_t level = top - 1; level >= 1; --level ) {
						descriptor.constant = level;
						descriptor.bind.width = std::max<uint32_t>( width >> level, 1 );
						descriptor.bind.height = std::max<uint32_t>( height >> level, 1 );
						blitter.record( commandBuffer, descriptor );
						::computeBarrier( commandBuffer );
					}
					descriptor.constant = ::postprocesses::UP_FINAL;
					descriptor.bind.width = width;
					descriptor.bind.height = height;
					blitter.record( commandBuffer, descriptor );
				}

				// transition attachments back to shader read layouts
				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsFrom( this, shader, commandBuffer, frame );
				this->gpuMark( commandBuffer, frame, "dof up" );
			}

			recordPosts( commandBuffer, frame, "final" );

			// post-renderpass commands
			VK_COMMAND_BUFFER_CALLBACK( CALLBACK_END, commandBuffer, frame, {
				device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "callback[end]" );
			} );
		#endif
		}

	#if LIMEN_USE_OPENVR
		if ( metadata.eyes == 2 ) {
			if ( ext::vulkan::hasRenderMode("VR") ) {
			/*
			// transition outputs
				auto& outputAttachment = this->getAttachment("output");

				VkImageSubresourceRange range = {};
				range.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
				range.baseMipLevel = 0;
				range.levelCount = 1;
				range.baseArrayLayer = 0;
				range.layerCount = metadata.eyes;

				ext::vulkan::Texture::setImageLayout( commandBuffer, outputAttachment.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, range );
			*/
			} else {
			// OpenVR does not respect layered images
				auto& outputAttachment = this->getAttachment("left");
				auto& scratchAttachment = this->getAttachment("right");

				VkImageSubresourceRange outRange = {};
				outRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
				outRange.baseMipLevel = 0;
				outRange.levelCount = 1;
				outRange.baseArrayLayer = 0;
				outRange.layerCount = metadata.eyes;

				VkImageSubresourceRange scratchRange = outRange;
				scratchRange.layerCount = 1;

				ext::vulkan::Texture::setImageLayout( commandBuffer, outputAttachment.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, outRange );
				ext::vulkan::Texture::setImageLayout( commandBuffer, scratchAttachment.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, scratchRange );

				VkImageCopy copy = {};
				copy.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
				copy.srcSubresource.baseArrayLayer = 1;
				copy.srcSubresource.layerCount = 1;
				copy.srcSubresource.mipLevel = 0;

				copy.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
				copy.dstSubresource.baseArrayLayer = 0;
				copy.dstSubresource.layerCount = 1;
				copy.dstSubresource.mipLevel = 0;

				copy.extent = { width, height, 1 };

				vkCmdCopyImage( commandBuffer, outputAttachment.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, scratchAttachment.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy );

				ext::vulkan::Texture::setImageLayout( commandBuffer, scratchAttachment.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, scratchRange );
			}
		}
	#endif

		device->LIMEN_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::END, "end" );
		this->gpuTimestamp( commandBuffer, frame, false );
		VK_CHECK_RESULT(vkEndCommandBuffer(commandBuffer));
	}
}

#endif
