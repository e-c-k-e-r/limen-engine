#if LIMEN_USE_VULKAN

#include "graphic_internal.h"
#include <limen/ext/vulkan/sharedsets.h>
#include "backend.h"
#include <limen/utils/memory/unordered_set.h>
#include <mutex>

VkDescriptorSetLayout ext::vulkan::sharedSetLayout( uint32_t set ) {
	if ( set == ext::vulkan::TEXTURE_SET ) return ext::vulkan::textureTable().layout;
	if ( set == ext::vulkan::BAKE_SET ) return ext::vulkan::bakeSetLayout();
	return VK_NULL_HANDLE;
}
VkDescriptorSet ext::vulkan::sharedSetOf( VkDescriptorSetLayout layout ) {
	if ( layout == VK_NULL_HANDLE ) return VK_NULL_HANDLE;
	if ( layout == ext::vulkan::textureTable().layout ) return ext::vulkan::textureTable().handle();
	if ( layout == ext::vulkan::bakeSetLayout() ) return ext::vulkan::bakeSet();
	return VK_NULL_HANDLE;
}
namespace {
	// (a shader's binding: true the first time its error is reported, so each is logged once)
	bool firstReport( const ext::vulkan::Shader& shader, uint32_t set, uint32_t binding ) {
		static std::mutex mutex;
		static limen::stl::unordered_set<limen::stl::string> reported;
		std::lock_guard<std::mutex> lock( mutex );
		return reported.emplace( FMT_FORMAT( "{}:{}:{}", shader.filename, set, binding ) ).second;
	}
	// the definition of a shader's binding (its variable's name, what it is given by)
	const ext::vulkan::Shader::Metadata::Definition* definitionAt( const limen::stl::unordered_map<limen::stl::string, ext::vulkan::Shader::Metadata::Definition>& definitions, uint32_t set, uint32_t binding ) {
		for ( const auto& [ _, definition ] : definitions ) if ( definition.set == set && definition.binding == binding ) return &definition;
		return NULL;
	}
	// what a binding's image is in kind (a 2D array's view is told as 2D: the two are one here)
	VkImageViewType kindOf( VkImageViewType type ) { return type == VK_IMAGE_VIEW_TYPE_2D_ARRAY ? VK_IMAGE_VIEW_TYPE_2D : type; }
	bool knownKind( VkImageViewType type ) { type = ::kindOf( type ); return type == VK_IMAGE_VIEW_TYPE_2D || type == VK_IMAGE_VIEW_TYPE_3D || type == VK_IMAGE_VIEW_TYPE_CUBE; }
	const VkDescriptorImageInfo& emptyOf( VkImageViewType type ) {
		type = ::kindOf( type );
		return type == VK_IMAGE_VIEW_TYPE_3D ? ext::vulkan::Texture3D::empty.descriptor : type == VK_IMAGE_VIEW_TYPE_CUBE ? ext::vulkan::TextureCube::empty.descriptor : ext::vulkan::Texture2D::empty.descriptor;
	}
	// an image as it is to be written, and its kind
	struct Image { VkDescriptorImageInfo info; VkImageViewType type; };
	// whether an attachment it aliases is for a variable: one aliased for it, else one it is named after (see ext::vulkan::attachmentOf; `name[layer]`: its layer's)
	bool aliasedFor( const ext::vulkan::Shader::Metadata::AttachmentDescriptor& alias, const limen::stl::string& variable ) {
		if ( !alias.variable.empty() ) return alias.variable == variable;
		const size_t bracket = alias.name.find( '[' );
		return ( bracket == limen::stl::string::npos ? alias.name : alias.name.substr( 0, bracket ) ) == ext::vulkan::attachmentOf( variable );
	}
	// the images a shader's image binding is given, by the name of its variable, into `out` (where they begin is returned): the attachments aliased for it, its own
	// images for it, its material's for it (an array's elements in that order), the rest (and one not created yet) the empty image of its kind; none for it, or one of
	// another kind: logged once
	size_t imagesOf( const ext::vulkan::Shader& shader, const ext::vulkan::Graphic& graphic, const limen::stl::vector<::Image>& attached, uint32_t set, const VkDescriptorSetLayoutBinding& layout, limen::stl::vector<VkDescriptorImageInfo>& out ) {
		const auto* definition = ::definitionAt( shader.metadata.definitions.textures, set, layout.binding );
		const limen::stl::string variable = definition ? definition->variable : "";
		const VkImageViewType wanted = definition ? (VkImageViewType) definition->type : VK_IMAGE_VIEW_TYPE_2D;
		const bool sampler = layout.descriptorType == VK_DESCRIPTOR_TYPE_SAMPLER;
		const size_t first = out.size();
		size_t named = 0, otherKind = 0;
		const auto take = [&]( const VkDescriptorImageInfo& info, VkImageViewType type ) {
			++named;
			if ( !sampler && ::knownKind( wanted ) && ::kindOf( type ) != ::kindOf( wanted ) ) { ++otherKind; return; }
			// (one not created yet: the empty one of its kind)
			if ( out.size() - first < layout.descriptorCount ) out.emplace_back( info.imageView || sampler ? info : ::emptyOf( wanted ) );
		};
		if ( definition ) {
			const auto& aliases = shader.metadata.aliases.attachments;
			for ( size_t i = 0; i < aliases.size() && i < attached.size(); ++i ) if ( ::aliasedFor( aliases[i], variable ) ) take( attached[i].info, attached[i].type );
			for ( const auto& own : shader.textures ) if ( own.variable == variable ) take( own.texture.descriptor, own.texture.viewType );
			for ( const auto& material : graphic.material.textures ) if ( material.variable == variable ) take( material.texture.descriptor, material.texture.viewType );
		}
		if ( ( named == 0 || otherKind > 0 ) && ::firstReport( shader, set, layout.binding ) ) {
			if ( named == 0 ) { LIMEN_MSG_ERROR( "{}: binding {} of set {} ({}) is given no image: none is aliased for it or named after it", shader.filename, layout.binding, set, variable.empty() ? "no variable" : variable ); }
			else { LIMEN_MSG_ERROR( "{}: binding {} of set {} ({}) is given an image of another kind", shader.filename, layout.binding, set, variable ); }
		}
		while ( out.size() - first < layout.descriptorCount ) out.emplace_back( ::emptyOf( wanted ) );
		return first;
	}
	// the buffer a shader's binding is given, by the name of its variable: the one aliased by that name (its render mode's buffer of that name if it has one, else the
	// one given), else the shader's own uniform of it, else the graphic's buffer of that name; none: NULL, logged once
	const ext::vulkan::Buffer* bufferOf( const ext::vulkan::Shader& shader, const ext::vulkan::RenderMode& renderMode, const ext::vulkan::Graphic& graphic, uint32_t set, uint32_t binding ) {
		const auto* definition = ::definitionAt( shader.metadata.definitions.uniforms, set, binding );
		const bool uniform = definition != NULL;
		if ( !definition ) definition = ::definitionAt( shader.metadata.definitions.storage, set, binding );
		const limen::stl::string name = definition ? definition->variable : "";
		if ( definition ) {
			for ( const auto& alias : shader.metadata.aliases.buffers ) {
				if ( alias.name != name ) continue;
				const ext::vulkan::RenderMode& mode = alias.renderMode ? *alias.renderMode : renderMode;
				return mode.hasBuffer( name ) ? &mode.getBuffer( name ) : &alias.fallback;
			}
			// (its own are created in the order of the uniforms' indices)
			if ( uniform ) for ( size_t i = 0, uniforms = 0; i < shader.buffers.size(); ++i ) {
				if ( !( shader.buffers[i].usage & ext::vulkan::enums::Buffer::UNIFORM ) ) continue;
				if ( uniforms++ == definition->index ) return &shader.buffers[i];
			}
			if ( auto it = graphic.metadata.buffers.find( name ); it != graphic.metadata.buffers.end() && it->second < graphic.buffers.size() ) return &graphic.buffers[it->second];
		}
		if ( ::firstReport( shader, set, binding ) ) LIMEN_MSG_ERROR( "{}: binding {} of set {} ({}) is given no buffer: none is aliased by its name", shader.filename, binding, set, name.empty() ? "no variable" : name );
		return NULL;
	}
}

void ext::vulkan::DescriptorSets::initialize( const Graphic& graphic ) {
	initialize( graphic, graphic.descriptor );
}
void ext::vulkan::DescriptorSets::initialize( const Graphic& graphic, const GraphicDescriptor& descriptor ) {
	if ( !descriptorSets.empty() ) return;

	this->device = graphic.device;
	this->descriptor = descriptor;

	auto& pipeline = graphic.getPipeline( descriptor );
	descriptorSets.resize(pipeline.descriptorSetLayouts.size());

	for( auto i = 0; i < pipeline.descriptorSetLayouts.size(); ++i ) {
		if ( pipeline.descriptorSetLayouts[i] == VK_NULL_HANDLE ) continue;
		if ( ext::vulkan::sharedSetLayout( i ) == pipeline.descriptorSetLayouts[i] ) continue; // (its owner's)
		LIMEN_ASSERT(device->descriptorAllocator.allocate( &descriptorSets[i], pipeline.descriptorSetLayouts[i] ));
	}
}
void ext::vulkan::DescriptorSets::record( const Graphic& graphic, VkCommandBuffer commandBuffer, size_t pass, size_t draw, size_t offset ) const {
	return record( graphic, descriptor, commandBuffer, pass, draw, offset );
}
void ext::vulkan::DescriptorSets::record( const Graphic& graphic, const GraphicDescriptor& descriptor, VkCommandBuffer commandBuffer, size_t pass, size_t draw, size_t offset ) const {
	STATIC_THREAD_LOCAL(limen::stl::vector<const Shader*>, shaders);
	graphic.material.getShaders( descriptor.pipeline, shaders );
	auto& pipeline = graphic.getPipeline( descriptor );

	// create dynamic offset ranges
	STATIC_THREAD_LOCAL(limen::stl::vector<uint32_t>, dynamicOffsets);
	static thread_local std::map<uint32_t, uint32_t> bindingStrides; bindingStrides.clear();

	RenderMode& renderMode = ext::vulkan::getRenderMode(descriptor.renderMode, true);

	bool bound = false;
	for ( auto* shader : shaders ) {
		// compute shaders
		if ( shader->descriptor.stage == VK_SHADER_STAGE_COMPUTE_BIT ) {
			if ( descriptor.bind.point == VK_PIPELINE_BIND_POINT_COMPUTE ) bound = true;
			else continue;
		// anything else
		} else {
			if ( descriptor.bind.point == VK_PIPELINE_BIND_POINT_GRAPHICS ) bound = true;
			else continue;
		}

		if ( VK_UBO_USE_N_BUFFERS ) {
			for ( const auto& [name, uniform] : shader->metadata.definitions.uniforms ) {
				if ( IS_DYNAMIC(name) ) {
					bindingStrides[uniform.binding] = uniform.size;
				}
			}		
		}		
	}

	for ( const auto& [binding, stride] : bindingStrides ) {
		dynamicOffsets.emplace_back( stride * offset );
	}

	// no matching bind point for shaders, skip
	if ( !bound ) {
		LIMEN_MSG_DEBUG_IN(Render, "No shaders found to bind...: {} | {}", shaders.size(), descriptor.pipeline);
	}

	STATIC_THREAD_LOCAL(limen::stl::vector<VkDescriptorSet>, sets);
	sets.assign( descriptorSets.begin(), descriptorSets.end() );
	for ( size_t i = 0; i < sets.size() && i < pipeline.descriptorSetLayouts.size(); ++i ) if ( VkDescriptorSet shared = ext::vulkan::sharedSetOf( pipeline.descriptorSetLayouts[i] ) ) sets[i] = shared;

	// Bind descriptor sets describing shader binding points
	vkCmdBindDescriptorSets(commandBuffer, (VkPipelineBindPoint) descriptor.bind.point, pipeline.pipelineLayout, 0, sets.size(), sets.data(), dynamicOffsets.size(), dynamicOffsets.data());
}
void ext::vulkan::DescriptorSets::update( const Graphic& graphic ) {
	return this->update( graphic, descriptor );
}
void ext::vulkan::DescriptorSets::update( const Graphic& graphic, const GraphicDescriptor& descriptor, const limen::stl::vector<Shader::Metadata::Definition>& filter ) {
	//
	if ( descriptorSets.empty() ) this->initialize( graphic, descriptor );
	this->descriptor = descriptor;

	RenderMode& renderMode = ext::vulkan::getRenderMode(descriptor.renderMode, true);
	auto& renderTarget = renderMode.getRenderTarget(/*descriptor.renderTarget*/);

	auto shaders = graphic.material.getShaders( descriptor.pipeline );
	
	STATIC_THREAD_LOCAL(limen::stl::vector<VkWriteDescriptorSet>, writeDescriptorSets);

	struct Infos {
		limen::stl::vector<VkDescriptorBufferInfo> buffers; // (each binding's, by its name)
		limen::stl::vector<VkDescriptorImageInfo> images; // (each binding's, by its name)
		limen::stl::vector<::Image> attached; // (the attachments it aliases, in that order)
		limen::stl::vector<VkDescriptorBufferInfo> accelerationStructure;
		limen::stl::vector<VkWriteDescriptorSetAccelerationStructureKHR> accelerationStructureInfos;
		limen::stl::vector<VkDescriptorImageInfo> input; // (the subpass's inputs, by their index)
		limen::stl::vector<ext::vulkan::AccelerationStructure> tlases;
	};
	STATIC_THREAD_LOCAL(limen::stl::vector<Infos>, INFOS);
	INFOS.reserve( shaders.size() );

	for ( auto* shader : shaders ) {
		auto& infos = INFOS.emplace_back();

		if ( descriptor.subpass < renderTarget.passes.size() ) {
			auto& subpass = renderTarget.passes[descriptor.subpass];
			for ( auto& input : subpass.inputs ) {
				infos.input.emplace_back(ext::vulkan::initializers::descriptorImageInfo( 
					renderTarget.attachments[input.attachment].views[subpass.layer],
					ext::vulkan::Texture::remapRenderpassLayout( input.layout )
				));
			}
		}

		// the attachments it aliases, as the images they are now
		for ( auto& descriptor : shader->metadata.aliases.attachments ) {
			auto texture = Texture2D::empty.alias();
			texture.sampler.descriptor.filter.min = descriptor.filter;
			texture.sampler.descriptor.filter.mag = descriptor.filter;

			limen::stl::string name = descriptor.name;
			int view = -1;
			size_t bOpen = name.find_last_of('[');
			size_t bClose = name.find_last_of(']');

			if ( bOpen != limen::stl::string::npos && bClose != limen::stl::string::npos && bClose > bOpen ) {
				view = std::stoi(name.substr(bOpen + 1, bClose - bOpen - 1));
				name = name.substr(0, bOpen);
			}
			const ext::vulkan::RenderTarget::Attachment* attachment = NULL;
			if ( descriptor.renderMode ) {
				if ( descriptor.renderMode->hasAttachment(name) ) 
					attachment = &descriptor.renderMode->getAttachment(name);
			} else if ( renderMode.hasAttachment(name) ) {
				attachment = &renderMode.getAttachment(name);
			}

			if ( attachment ) {
				// subscript on name will grab the view # from attachment->views 
				if ( 0 <= view ) {
					texture.aliasAttachment( *attachment, (size_t) view );
				} else {
					texture.aliasAttachment( *attachment );
				}
			}

			if ( descriptor.layout != VK_IMAGE_LAYOUT_UNDEFINED ) {
				texture.layout = descriptor.layout;
				texture.descriptor.imageLayout = descriptor.layout;
			} else {
				texture.layout = ext::vulkan::Texture::remapRenderpassLayout( texture.layout );
				texture.descriptor.imageLayout = ext::vulkan::Texture::remapRenderpassLayout( texture.layout );

			}
			
			infos.attached.emplace_back( ::Image{ texture.descriptor, texture.viewType } );
		}

		// (as many as its image bindings take: what is written points into it)
		size_t images = 0;
		for ( const auto& [setIndex, bindings] : shader->descriptorSetLayoutBindings ) if ( !ext::vulkan::isSharedSet( setIndex ) ) for ( auto& layout : bindings ) images += layout.descriptorCount;
		infos.images.reserve( images );

		if ( !graphic.accelerationStructures.tops.empty() )  {
			auto tlas = graphic.accelerationStructures.tops.front();
			if ( tlas.handle != VK_NULL_HANDLE ) infos.tlases.emplace_back(tlas);
		}

		if ( infos.accelerationStructure.empty() ) {
			auto& blitter = ext::vulkan::getRenderMode("", true).getBlitter();
			if ( !blitter.accelerationStructures.tops.empty() ) {
				infos.tlases.emplace_back(blitter.accelerationStructures.tops.front());
			}
		}

		for ( auto& tlas : infos.tlases ) {
			infos.accelerationStructure.emplace_back(tlas.buffer.descriptor);

			auto& descriptorAccelerationStructureInfo = infos.accelerationStructureInfos.emplace_back();
			descriptorAccelerationStructureInfo.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
			descriptorAccelerationStructureInfo.accelerationStructureCount = 1;
			descriptorAccelerationStructureInfo.pAccelerationStructures = &tlas.handle;
		}
		
		// (as many as its buffer bindings take: what is written points into it)
		size_t buffers = 0;
		for ( const auto& [setIndex, bindings] : shader->descriptorSetLayoutBindings ) if ( !ext::vulkan::isSharedSet( setIndex ) ) for ( auto& layout : bindings ) buffers += layout.descriptorCount;
		infos.buffers.reserve( buffers );
		auto accelerationStructureInfo = infos.accelerationStructure.begin();
		auto accelerationStructureInfos = infos.accelerationStructureInfos.begin();
		

		for ( const auto& [setIndex, bindings] : shader->descriptorSetLayoutBindings ) {
			if ( ext::vulkan::isSharedSet( setIndex ) ) continue; // (its owner's)
			VkDescriptorSet descriptorSet = descriptorSets[setIndex];
			LIMEN_ASSERT( descriptorSet != VK_NULL_HANDLE );

			for ( auto& layout : bindings ) {
				// an empty array has nothing to write
				if ( layout.descriptorCount == 0 ) continue;
				bool shouldWrite = filter.empty() || filter.end() != std::find_if( filter.begin(), filter.end(), [&]( auto d ) {
					return d.set == setIndex && d.binding == layout.binding;
				});

				switch ( layout.descriptorType ) {
					// the images its variable names (an array's, then the empty image of its kind); a sampler: theirs
					case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
					case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
					case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:
					case VK_DESCRIPTOR_TYPE_SAMPLER: {
						const size_t first = ::imagesOf( *shader, graphic, infos.attached, setIndex, layout, infos.images );
						if ( shouldWrite ) writeDescriptorSets.emplace_back(ext::vulkan::initializers::writeDescriptorSet(
							descriptorSet,
							layout.descriptorType,
							layout.binding,
							&infos.images[first],
							layout.descriptorCount
						));
					} break;
					// the subpass's input of its index
					case VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT: {
						const auto* definition = ::definitionAt( shader->metadata.definitions.textures, setIndex, layout.binding );
						if ( !definition || definition->index + layout.descriptorCount > infos.input.size() ) {
							if ( ::firstReport( *shader, setIndex, layout.binding ) ) LIMEN_MSG_ERROR( "{}: binding {} of set {} reads an input the subpass does not have", shader->filename, layout.binding, setIndex );
							break;
						}
						if ( shouldWrite ) writeDescriptorSets.emplace_back(ext::vulkan::initializers::writeDescriptorSet(
							descriptorSet,
							layout.descriptorType,
							layout.binding,
							&infos.input[definition->index],
							layout.descriptorCount
						));
					} break;
					// the buffer its variable names (one not created yet, a scene's before it is there: zeros)
					case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
					case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC:
					case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:
					case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC: {
						const bool uniform = layout.descriptorType == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER || layout.descriptorType == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
						const Buffer* buffer = ::bufferOf( *shader, renderMode, graphic, setIndex, layout.binding );
						if ( buffer && buffer->buffer && !( buffer->usage & ( uniform ? ext::vulkan::enums::Buffer::UNIFORM : ext::vulkan::enums::Buffer::STORAGE ) ) ) {
							if ( ::firstReport( *shader, setIndex, layout.binding ) ) LIMEN_MSG_ERROR( "{}: binding {} of set {} is a {} buffer, and what is aliased by its name is not", shader->filename, layout.binding, setIndex, uniform ? "uniform" : "storage" );
							buffer = NULL;
						}
						if ( !buffer || !buffer->buffer ) buffer = &Buffer::empty;
						const size_t first = infos.buffers.size();
						for ( size_t i = 0; i < layout.descriptorCount; ++i ) infos.buffers.emplace_back( buffer->descriptor );
						if ( shouldWrite ) writeDescriptorSets.emplace_back(ext::vulkan::initializers::writeDescriptorSet(
							descriptorSet,
							layout.descriptorType,
							layout.binding,
							&infos.buffers[first],
							layout.descriptorCount
						));
					} break;
					case VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR: {
						LIMEN_ASSERT_BREAK_MSG( accelerationStructureInfo != infos.accelerationStructure.end(), "Filename: {}\tCount: {}", shader->filename, layout.descriptorCount )
						if ( shouldWrite ) {
							auto& writeDescriptorSet = writeDescriptorSets.emplace_back(ext::vulkan::initializers::writeDescriptorSet(
								descriptorSet,
								layout.descriptorType,
								layout.binding,
								&(*accelerationStructureInfo),
								layout.descriptorCount
							));
							writeDescriptorSet.pNext = &(*accelerationStructureInfos);
						}

						accelerationStructureInfo += layout.descriptorCount;
						accelerationStructureInfos += layout.descriptorCount;
					} break;
				}
			}
		}
	}

	// validate writeDescriptorSets
	for ( auto& descriptor : writeDescriptorSets ) {
		for ( size_t i = 0; i < descriptor.descriptorCount; ++i ) {
			if ( descriptor.pBufferInfo ) {
				if ( descriptor.pBufferInfo[i].offset % device->properties.limits.minUniformBufferOffsetAlignment != 0 ) {
					VK_DEBUG_VALIDATION_MESSAGE("Invalid descriptor for buffer: {} (Offset: {}, Range: {}), invalidating...", (void*) descriptor.pBufferInfo[i].buffer, descriptor.pBufferInfo[i].offset,  descriptor.pBufferInfo[i].range);
					goto PIPELINE_UPDATE_INVALID;
				}
			}
			if ( descriptor.pImageInfo ) {
				if (  	descriptor.descriptorType == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER ||
						descriptor.descriptorType == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE ||
						descriptor.descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE ||
						descriptor.descriptorType == VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT
				 ) {
					if ( descriptor.pImageInfo[i].imageView == VK_NULL_HANDLE || descriptor.pImageInfo[i].imageLayout == VK_IMAGE_LAYOUT_UNDEFINED ) {
						VK_DEBUG_VALIDATION_MESSAGE("Null image view or layout is undefined (an image not made yet is the empty one: see imagesOf)");
					}
				}
				if ( descriptor.descriptorType == VK_DESCRIPTOR_TYPE_SAMPLER || descriptor.descriptorType == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER ) {
					if ( !descriptor.pImageInfo[i].sampler ) {
						VK_DEBUG_VALIDATION_MESSAGE("Image descriptor type is VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, yet lacks a sampler, adding default sampler...");
						auto pointer = const_cast<VkDescriptorImageInfo*>(&descriptor.pImageInfo[i]);
						pointer->sampler = Texture2D::empty.sampler.sampler;
					}
				}
			}
		}
	}
	if ( this->metadata.built ) { renderMode.synchronize(); ext::vulkan::synchronizeBatched(); }
	vkUpdateDescriptorSets( *device, writeDescriptorSets.size(), writeDescriptorSets.data(), 0, NULL );
	renderMode.rerecord = true;
	this->metadata.built = true;
	return;

PIPELINE_UPDATE_INVALID:
//	graphic.process = false;
	VK_DEBUG_VALIDATION_MESSAGE("Pipeline update invalid, updating next tick...");
	limen::thread::queue( limen::thread::get(limen::thread::mainThreadName), [&]{
		this->update( graphic, descriptor );
	});
	return;
}
void ext::vulkan::DescriptorSets::destroy() {
	// no-op
}

#endif
