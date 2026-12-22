#if LIMEN_USE_VULKAN

#include "graphic_internal.h"

limen::stl::vector<const ext::vulkan::Shader*> ext::vulkan::Material::getShaders( const limen::stl::string& type ) const {
	limen::stl::vector<const ext::vulkan::Shader*> res;
	this->getShaders( type, res );
	return res;
}
// shaders by type (last attached wins), sorted so the same set is the same list, shared pipelines key on it
void ext::vulkan::Material::getShaders( const limen::stl::string& type, limen::stl::vector<const ext::vulkan::Shader*>& res ) const {
	res.clear();
	bool isCompute = false;
	for ( auto& shader : shaders ) {
		if ( shader.metadata.pipeline != "" && shader.metadata.pipeline != type ) continue;
		if ( shader.descriptor.stage == VK_SHADER_STAGE_COMPUTE_BIT ) isCompute = true;
	}
	for ( auto& shader : shaders ) {
		if ( shader.metadata.pipeline != "" && shader.metadata.pipeline != type ) continue;
		if ( isCompute && shader.descriptor.stage != VK_SHADER_STAGE_COMPUTE_BIT ) continue;
		auto at = std::lower_bound( res.begin(), res.end(), &shader, []( const ext::vulkan::Shader* a, const ext::vulkan::Shader* b ){ return a->metadata.type < b->metadata.type; } );
		if ( at != res.end() && (*at)->metadata.type == shader.metadata.type ) *at = &shader;
		else res.insert( at, &shader );
	}
}
void ext::vulkan::Material::initialize( Device& device ) {
	this->device = &device;
}
void ext::vulkan::Material::destroy() {
	if ( aliased ) return;

	for ( auto& named : textures ) named.texture.destroy();
	for ( auto& shader : shaders ) shader.destroy();

	shaders.clear();
	textures.clear();
}
ext::vulkan::Texture2D& ext::vulkan::Material::addTexture( const limen::stl::string& variable ) {
	return textures.emplace_back( NamedTexture{ variable } ).texture;
}
void ext::vulkan::Material::attachShader( const limen::stl::string& filename, VkShaderStageFlagBits stage, const limen::stl::string& pipeline ) {
	auto& shader = shaders.emplace_back();
	shader.metadata.json = metadata.json["shader"];
	shader.metadata.autoInitializeUniformBuffers = metadata.autoInitializeUniformBuffers;
	shader.metadata.autoInitializeUniformUserdatas = metadata.autoInitializeUniformUserdatas;
	shader.initialize( *device, filename, stage );

	// repoint our specialization info descriptor because our shaders will change memory locations when attaching one by one

	for ( auto& shader : shaders ) {
		shader.specializationInfo.mapEntryCount = shader.specializationMapEntries.size();
		shader.specializationInfo.pMapEntries = shader.specializationMapEntries.data();
		shader.specializationInfo.dataSize = shader.specializationConstants.size();
		shader.specializationInfo.pData = (void*) shader.specializationConstants;
		shader.descriptor.pSpecializationInfo = &shader.specializationInfo;
	}

	// check how many samplers requested
	/*
	for ( auto& layout : shader.descriptorSetLayoutBindings ) {
		if ( layout.descriptorType != VK_DESCRIPTOR_TYPE_SAMPLER ) continue;
		Sampler& sampler = samplers.emplace_back();
		sampler.initialize( *device );
	}
	*/
	
	limen::stl::string type = "unknown";
	switch ( stage ) {
		case VK_SHADER_STAGE_VERTEX_BIT: type = "vertex"; break;
		case VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT: type = "tessellation:control"; break;
		case VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT: type = "tessellation:evaluation"; break;
		case VK_SHADER_STAGE_GEOMETRY_BIT: type = "geometry"; break;
		case VK_SHADER_STAGE_FRAGMENT_BIT: type = "fragment"; break;
		case VK_SHADER_STAGE_COMPUTE_BIT: type = "compute"; break;
		case VK_SHADER_STAGE_ALL_GRAPHICS: type = "all:graphics"; break;
		case VK_SHADER_STAGE_ALL: type = "all"; break;
	}
	shader.metadata.pipeline = pipeline;
	shader.metadata.type = type;

	metadata.json["shaders"][pipeline][type]["index"] = shaders.size() - 1;
	metadata.json["shaders"][pipeline][type]["filename"] = filename;
	metadata.shaders[pipeline+":"+type] = shaders.size() - 1;

	limen::hash( metadata.hashes[pipeline], filename );
}
void ext::vulkan::Material::initializeShaders( const limen::stl::vector<std::pair<limen::stl::string, VkShaderStageFlagBits>>& layout, const limen::stl::string& pipeline ) {
	shaders.clear(); shaders.reserve( layout.size() );
	for ( auto& request : layout ) {
		attachShader( request.first, request.second, pipeline );
	}
}
bool ext::vulkan::Material::hasShader( const limen::stl::string& type, const limen::stl::string& pipeline ) const {
	return metadata.shaders.count(pipeline+":"+type) > 0;
}
ext::vulkan::Shader& ext::vulkan::Material::getShader( const limen::stl::string& type, const limen::stl::string& pipeline ) {
	LIMEN_ASSERT( hasShader(type, pipeline) );
	return shaders.at( metadata.shaders[pipeline+":"+type] );
}
const ext::vulkan::Shader& ext::vulkan::Material::getShader( const limen::stl::string& type, const limen::stl::string& pipeline ) const {
	LIMEN_ASSERT( hasShader(type, pipeline) );
	return shaders.at( metadata.shaders.at(pipeline+":"+type) );
}
bool ext::vulkan::Material::validate() {
	bool was = true;
	for ( auto& shader : shaders ) if ( !shader.validate() ) was = false;
	return was;
}

#endif
