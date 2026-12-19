#if UF_USE_OPENGL

#include <uf/ext/opengl/graphic.h>
#include <uf/ext/opengl/initializers.h>
#include <uf/ext/opengl/opengl.h>
#include <uf/ext/opengl/commands.h>
#include <uf/ext/openvr/openvr.h>
#include <uf/engine/graph/graph.h>
#include <uf/utils/camera/camera.h>

#define GL_DEBUG_VALIDATION_MESSAGE(x)\
	GL_VALIDATION_MESSAGE(x);

void ext::opengl::Pipeline::initialize( const Graphic& graphic ) {
	return this->initialize( graphic, graphic.descriptor );
}
void ext::opengl::Pipeline::initialize( const Graphic& graphic, const GraphicDescriptor& descriptor ) {
	this->device = graphic.device;
	//this->descriptor = descriptor;
	Device& device = *graphic.device;
#if !UF_USE_OPENGL_FIXED_FUNCTION
	{
		pipeline = glCreateProgram();
		for ( auto& shader : graphic.material.shaders ) {
			GL_ERROR_CHECK(glAttachShader(pipeline, shader.module));
		}
		GL_ERROR_CHECK(glLinkProgram(pipeline));
	}
	{
		size_t len = 1024;
		GLint status;
		GLbyte log[len];
		GL_ERROR_CHECK(glGetProgramiv(pipeline, GL_LINK_STATUS, &status));
		if ( !status ) {
			GL_ERROR_CHECK(glGetProgramInfoLog(pipeline, len, NULL, log));
			GL_VALIDATION_MESSAGE(log);
		}
	}
	{
		GL_ERROR_CHECK(glGenVertexArrays(1, &vertexArray));
		GL_ERROR_CHECK(glBindVertexArray(vertexArray));
		for ( size_t i = 0; i < descriptor.inputs.vertex.attributes.size(); ++i ) {
			auto& attribute = descriptor.inputs.vertex.attributes[i];

			GL_ERROR_CHECK(glEnableVertexAttribArray(i));
			GL_ERROR_CHECK(glVertexAttribPointer(0, attribute.descriptor.components, attribute.descriptor.type, false, descriptor.inputs.vertex.size, attribute.descriptor.offset));
		}
		GL_ERROR_CHECK(glBindVertexArray(0));
	}
	{
		descriptor.pipeline = pipeline;
		descriptor.vertexArray = vertexArray;
	}
#endif
//	graphic.process = true;
}
void ext::opengl::Pipeline::record( const Graphic& graphic, CommandBuffer& commandBuffer, size_t pass, size_t draw ) const {
#if !UF_USE_OPENGL_FIXED_FUNCTION
	return record( graphic, descriptor, commandBuffer, pass, draw );
#endif
}
void ext::opengl::Pipeline::record( const Graphic& graphic, const GraphicDescriptor& descriptor, CommandBuffer& commandBuffer, size_t pass, size_t draw ) const {
#if !UF_USE_OPENGL_FIXED_FUNCTION
	CommandBuffer::InfoPipeline pipelineCommandInfo = {};
	pipelineCommandInfo.type = ext::opengl::enums::Command::BIND_BUFFER;
	pipelineCommandInfo.descriptor.pipeline = descriptor.pipeline;
	pipelineCommandInfo.descriptor.vertexArray = descriptor.vertexArray;
	commandBuffer.record(pipelineCommandInfo);
#endif
}
void ext::opengl::Pipeline::update( const Graphic& graphic ) {
	return this->update( graphic, graphic.descriptor );
}
void ext::opengl::Pipeline::update( const Graphic& graphic, const GraphicDescriptor& descriptor ) {
}
void ext::opengl::Pipeline::destroy() {
	if ( aliased ) return;
#if !UF_USE_OPENGL_FIXED_FUNCTION
	if ( pipeline != GL_NULL_HANDLE ) {
		GL_ERROR_CHECK(glDeleteProgram(pipeline));
	}
	if ( vertexArray != GL_NULL_HANDLE ) {
		GL_ERROR_CHECK(glDeleteVertexArrays(1, &vertexArray));
	}
#endif
	descriptor = {};
}
uf::stl::vector<ext::opengl::Shader*> ext::opengl::Pipeline::getShaders( uf::stl::vector<ext::opengl::Shader>& shaders ) {
	uf::stl::unordered_map<uf::stl::string, ext::opengl::Shader*> map;
	uf::stl::vector<ext::opengl::Shader*> res;
	bool isCompute = false;
	for ( auto& shader : shaders ) {
		if ( shader.metadata.pipeline != "" && shader.metadata.pipeline != metadata.type ) continue;
	//	if ( shader.descriptor.stage == VK_SHADER_STAGE_COMPUTE_BIT ) isCompute = true;
	}
	for ( auto& shader : shaders ) {
		if ( shader.metadata.pipeline != "" && shader.metadata.pipeline != metadata.type ) continue;
	//	if ( isCompute && shader.descriptor.stage != VK_SHADER_STAGE_COMPUTE_BIT ) continue;
		map[shader.metadata.type] = &shader;
	}
	for ( auto pair : map ) res.insert( res.begin(), pair.second);
	return res;
}
uf::stl::vector<const ext::opengl::Shader*> ext::opengl::Pipeline::getShaders( const uf::stl::vector<ext::opengl::Shader>& shaders ) const {
	uf::stl::unordered_map<uf::stl::string, const ext::opengl::Shader*> map;
	uf::stl::vector<const ext::opengl::Shader*> res;
	bool isCompute = false;
	for ( auto& shader : shaders ) {
		if ( shader.metadata.pipeline != "" && shader.metadata.pipeline != metadata.type ) continue;
	//	if ( shader.descriptor.stage == VK_SHADER_STAGE_COMPUTE_BIT ) isCompute = true;
	}
	for ( auto& shader : shaders ) {
		if ( shader.metadata.pipeline != "" && shader.metadata.pipeline != metadata.type ) continue;
	//	if ( isCompute && shader.descriptor.stage != VK_SHADER_STAGE_COMPUTE_BIT ) continue;
		map[shader.metadata.type] = &shader;
	}
	for ( auto pair : map ) res.insert( res.begin(), pair.second);
	return res;
}
void ext::opengl::Material::initialize( Device& device ) {
	this->device = &device;
}
void ext::opengl::Material::destroy() {
	if ( aliased ) return;

	for ( auto& texture : textures ) texture.destroy();
	for ( auto& shader : shaders ) shader.destroy();
	for ( auto& sampler : samplers ) sampler.destroy();

	shaders.clear();
	textures.clear();
	samplers.clear();
}
void ext::opengl::Material::attachShader( const uf::stl::string& filename, enums::Shader::type_t stage, const uf::stl::string& pipeline ) {
	auto& shader = shaders.emplace_back();
	shader.metadata.autoInitializeUniformBuffers = metadata.autoInitializeUniformBuffers;
	shader.metadata.autoInitializeUniformUserdatas = metadata.autoInitializeUniformUserdatas;
	shader.initialize( *device, filename, stage );
	
	uf::stl::string type = "unknown";
	switch ( stage ) {
		case ext::opengl::enums::Shader::VERTEX: type = "vertex"; break;
		case ext::opengl::enums::Shader::FRAGMENT: type = "fragment"; break;
		case ext::opengl::enums::Shader::COMPUTE: type = "compute"; break;
	}
	shader.metadata.pipeline = pipeline;
	shader.metadata.type = type;

	metadata.json["shaders"][pipeline][type]["index"] = shaders.size() - 1;
	metadata.json["shaders"][pipeline][type]["filename"] = filename;
	metadata.shaders[pipeline+":"+type] = shaders.size() - 1;
}
void ext::opengl::Material::initializeShaders( const uf::stl::vector<std::pair<uf::stl::string, enums::Shader::type_t>>& layout, const uf::stl::string& pipeline ) {
	shaders.clear(); shaders.reserve( layout.size() );
	for ( auto& request : layout ) {
		attachShader( request.first, request.second, pipeline );
	}
}
bool ext::opengl::Material::hasShader( const uf::stl::string& type, const uf::stl::string& pipeline ) const {
#if 1
	return metadata.shaders.count(pipeline+":"+type) > 0;
#else
#if !UF_USE_OPENGL_FIXED_FUNCTION
//	return !ext::json::isNull( metadata["shaders"][type] );
	return metadata.shaders.count(pipeline+":"+type) > 0;
#else
//	if ( ext::json::isNull( metadata["shaders"][type] ) ) return false;
	if ( metadata.shaders.count(pipeline+":"+type) == 0 ) return false;
	auto& shader = shaders.at(metadata.shaders.at(pipeline+":"+type));
	return (bool) shader.module;
#endif
#endif
}
ext::opengl::Shader& ext::opengl::Material::getShader( const uf::stl::string& type, const uf::stl::string& pipeline ) {
	UF_ASSERT( hasShader(type, pipeline) );
	return shaders.at( metadata.shaders[pipeline+":"+type] );
}
const ext::opengl::Shader& ext::opengl::Material::getShader( const uf::stl::string& type, const uf::stl::string& pipeline ) const {
	UF_ASSERT( hasShader(type, pipeline) );
	return shaders.at( metadata.shaders.at(pipeline+":"+type) );
}
bool ext::opengl::Material::validate() {
	bool was = true;
	for ( auto& shader : shaders ) if ( !shader.validate() ) was = false;
	return was;
}
ext::opengl::Graphic::~Graphic() {
	this->destroy();
}
void ext::opengl::Graphic::initialize( const uf::stl::string& renderModeName ) {
	RenderMode& renderMode = ext::opengl::getRenderMode(renderModeName, true);

	this->descriptor.renderMode = renderModeName;
	auto* device = renderMode.device;
	if ( !device ) device = &ext::opengl::device;

	material.initialize( *device );

	ext::opengl::Buffers::initialize( *device );
}
void ext::opengl::Graphic::initializePipeline() {
	initializePipeline( this->descriptor, false );
}
ext::opengl::Pipeline& ext::opengl::Graphic::initializePipeline( const GraphicDescriptor& descriptor, bool update ) {
	auto& pipeline = pipelines[descriptor.hash()];

//	auto previous = this->descriptor;
//	this->descriptor = descriptor;
	pipeline.initialize(*this, descriptor);
	pipeline.update(*this, descriptor);
//	if ( !update ) this->descriptor = previous;

	process = true;
	initialized = true;
	material.validate();

	return pipeline;
}
void ext::opengl::Graphic::initializeMesh( uf::Mesh& mesh, bool buffer ) {
	// generate indices if not found
//	if ( mesh.index.count == 0 ) mesh.generateIndices();
	// generate indirect data if not found
//	if ( mesh.indirect.count == 0  ) mesh.generateIndirect();
	// ensure our descriptors are proper
	mesh.updateDescriptor();

	// copy descriptors
	descriptor.inputs.vertex = mesh.vertex;
	descriptor.inputs.index = mesh.index;
	descriptor.inputs.instance = mesh.instance;
	descriptor.inputs.indirect = mesh.indirect;

	bool alias = false;
	buffer = false;
	// create buffer if not set and requested
	if ( buffer ) {
		// ensures each buffer index reflects nicely
		struct Queue {
			void* data;
			size_t size;
			GLenum usage;
		};
		uf::stl::vector<Queue> queue;
		descriptor.inputs.bufferOffset = buffers.size(); // buffers.empty() ? 0 : buffers.size() - 1;

		#define PARSE_INPUT_INITIALIZE(NAME, USAGE){\
			for ( size_t i = 0; i < descriptor.inputs.NAME.attributes.size(); ++i ) {\
				auto& attribute = descriptor.inputs.NAME.attributes[i];\
				auto& buffer = mesh.buffers[attribute.buffer];\
				if ( !buffer.empty() ) {\
					attribute.buffer = initializeBuffer( (const void*) buffer.data(), buffer.size(), USAGE, alias );\
					this->metadata.buffers[#NAME"["+attribute.descriptor.name+"]"] = attribute.buffer;\
				} else attribute.buffer = -1;\
			}\
		}
		// allocate buffers
		PARSE_INPUT_INITIALIZE(vertex, ext::opengl::enums::Buffer::VERTEX )
		PARSE_INPUT_INITIALIZE(index, ext::opengl::enums::Buffer::INDEX )
		PARSE_INPUT_INITIALIZE(instance, ext::opengl::enums::Buffer::VERTEX )
		PARSE_INPUT_INITIALIZE(indirect, ext::opengl::enums::Buffer::INDIRECT )
	}

	if ( mesh.instance.count == 0 && mesh.instance.attributes.empty() ) {
		descriptor.inputs.instance.count = 1;
	}
}
bool ext::opengl::Graphic::updateMesh( uf::Mesh& mesh ) {
	// generate indices if not found
//	if ( mesh.index.count == 0 ) mesh.generateIndices();
	// generate indirect data if not found
//	if ( mesh.indirect.count == 0  ) mesh.generateIndirect();
	// ensure our descriptors are proper
	mesh.updateDescriptor();

	// its draws are made of the mesh's own arrays when it is recorded (pointers and counts): moved or of another count, recorded again
	auto instance = mesh.instance;
	if ( instance.count == 0 && instance.attributes.empty() ) instance.count = 1;
	const auto same = []( const uf::Mesh::Input& a, const uf::Mesh::Input& b ) {
		if ( a.count != b.count || a.first != b.first || a.attributes.size() != b.attributes.size() ) return false;
		for ( size_t i = 0; i < a.attributes.size(); ++i ) if ( a.attributes[i].pointer != b.attributes[i].pointer || a.attributes[i].length != b.attributes[i].length ) return false;
		return true;
	};
	const bool moved = !same( descriptor.inputs.vertex, mesh.vertex ) || !same( descriptor.inputs.index, mesh.index ) || !same( descriptor.inputs.instance, instance ) || !same( descriptor.inputs.indirect, mesh.indirect );

	// copy descriptors
	descriptor.inputs.vertex = mesh.vertex;
	descriptor.inputs.index = mesh.index;
	descriptor.inputs.instance = instance;
	descriptor.inputs.indirect = mesh.indirect;

	// create buffer if not set and requested
	// ensures each buffer index reflects nicely
	struct Queue {
		void* data;
		size_t size;
		ext::opengl::enums::Buffer::type_t usage;
	};
	uf::stl::vector<Queue> queue;

	#define PARSE_INPUT_UPDATE(NAME, USAGE){\
		for ( size_t i = 0; i < descriptor.inputs.NAME.attributes.size(); ++i ) {\
			auto& attribute = descriptor.inputs.NAME.attributes[i];\
			auto& buffer = mesh.buffers[attribute.buffer];\
			if ( !buffer.empty() ) {\
				rebuild |= updateBuffer( (const void*) buffer.data(), buffer.size(), this->metadata.buffers[#NAME"["+attribute.descriptor.name+"]"] );\
			} else attribute.buffer = -1;\
		}\
	}

	// to-do: deduce if the "buffer" would resize to trigger a command buffer invalidation
	bool rebuild = false;
	//ext::opengl::states::rebuild = true;
	// we actually don't buffer anything directly at the moment so this will always fail
	// as vertex data is directly read from the mesh object
	/*
	bool rebuild = false;
	PARSE_INPUT_UPDATE(vertex, ext::opengl::enums::Buffer::VERTEX)
	PARSE_INPUT_UPDATE(index, ext::opengl::enums::Buffer::INDEX)
	PARSE_INPUT_UPDATE(instance, ext::opengl::enums::Buffer::VERTEX)
	PARSE_INPUT_UPDATE(indirect, ext::opengl::enums::Buffer::INDIRECT)
	*/

	return rebuild || moved;
}
bool ext::opengl::Graphic::hasPipeline( const GraphicDescriptor& descriptor ) const {
	return pipelines.count( descriptor.hash() ) > 0;
}
ext::opengl::Pipeline& ext::opengl::Graphic::getPipeline() {
	return getPipeline( descriptor );
}
ext::opengl::Pipeline& ext::opengl::Graphic::getPipeline( const GraphicDescriptor& descriptor ) {
	if ( !hasPipeline(descriptor) ) return initializePipeline( descriptor );
	return pipelines[descriptor.hash()];
}
const ext::opengl::Pipeline& ext::opengl::Graphic::getPipeline( const GraphicDescriptor& descriptor ) const {
	UF_ASSERT( hasPipeline(descriptor) ); //return initializePipeline( descriptor );
	return pipelines.at(descriptor.hash());
}
void ext::opengl::Graphic::update() {
	for ( auto pair : this->pipelines ) {
		pair.second.update( *this );
	}
}
void ext::opengl::Graphic::record( CommandBuffer& commandBuffer, size_t pass, size_t draw ) const {
	return this->record( commandBuffer, descriptor, pass, draw );
}

void ext::opengl::Graphic::record( CommandBuffer& commandBuffer, const GraphicDescriptor& descriptor, size_t pass, size_t draw ) const {
	if ( !process ) return;
	uf::stl::vector<ext::opengl::Buffer::Descriptor> uniformBuffers;
	uf::stl::vector<ext::opengl::Buffer::Descriptor> storageBuffers;

	auto& pipeline = this->getPipeline( descriptor );
	auto shaders = pipeline.getShaders( material.shaders );

	uf::stl::unordered_map<uf::stl::string, ext::opengl::Buffer::Descriptor> bufferMap;

	for ( auto shader : shaders ) {
		// bind aliased buffers
		for ( auto& descriptor : shader->metadata.aliases.buffers ) {
			uf::stl::string name = descriptor.name;
			int view = -1;
			size_t bOpen = name.find_last_of('[');
			size_t bClose = name.find_last_of(']');

			if ( bOpen != uf::stl::string::npos && bClose != uf::stl::string::npos && bClose > bOpen ) {
				view = std::stoi(name.substr(bOpen + 1, bClose - bOpen - 1));
				name = name.substr(0, bOpen);
			}
			const ext::opengl::Buffer* buffer = &descriptor.fallback;
			if ( descriptor.renderMode ) {
				if ( descriptor.renderMode->hasBuffer(name) ) 
					buffer = &descriptor.renderMode->getBuffer(name);
			}/* else if ( renderMode.hasBuffer(name) ) {
				buffer = &renderMode.getBuffer(name);
			}*/

			if ( !buffer ) continue;

			if ( buffer->usage & ext::opengl::enums::Buffer::UNIFORM ) uniformBuffers.emplace_back(buffer->descriptor);
			if ( buffer->usage & ext::opengl::enums::Buffer::STORAGE ) storageBuffers.emplace_back(buffer->descriptor);

			// if ( descriptor.name != "" ) bufferMap[descriptor.name] = buffer->descriptor;
		}
		// bind shader
		for ( auto& buffer : shader->buffers ) {
			if ( buffer.usage & ext::opengl::enums::Buffer::UNIFORM ) { uniformBuffers.emplace_back(buffer.descriptor); }
			if ( buffer.usage & ext::opengl::enums::Buffer::STORAGE ) { storageBuffers.emplace_back(buffer.descriptor); }
		}
		/*
		// add per-pipeline buffers
		for ( auto& buffer : this->buffers ) {
			if ( buffer.usage & ext::opengl::enums::Buffer::UNIFORM ) infos.uniform.emplace_back(buffer.descriptor);
			if ( buffer.usage & ext::opengl::enums::Buffer::STORAGE ) infos.storage.emplace_back(buffer.descriptor);
		//	if ( buffer.usage & VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR ) infos.accelerationStructure.emplace_back(buffer.descriptor);
		}
		// add per-graphics buffers
		for ( auto& buffer : graphic.buffers ) {
			if ( buffer.usage & ext::opengl::enums::Buffer::UNIFORM ) infos.uniform.emplace_back(buffer.descriptor);
			if ( buffer.usage & ext::opengl::enums::Buffer::STORAGE ) infos.storage.emplace_back(buffer.descriptor);
		//	if ( buffer.usage & VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR ) infos.accelerationStructure.emplace_back(buffer.descriptor);
		}
		*/
	}

	auto uniformBufferIt = uniformBuffers.begin();
	auto uniformBuffer = (*uniformBufferIt).buffer;
	auto uniformBufferSize = (*uniformBufferIt).range;
	pod::Camera::Viewports* viewports = (pod::Camera::Viewports*) device->getBuffer( uniformBuffer );
	pod::Uniform* uniforms = (pod::Uniform*) device->getBuffer( uniformBuffer );

	CommandBuffer::InfoDraw drawCommandInfoBase = {};
	drawCommandInfoBase.type = ext::opengl::enums::Command::DRAW;
	drawCommandInfoBase.descriptor = descriptor;

	if ( descriptor.inputs.index.count ) drawCommandInfoBase.attributes.index = descriptor.inputs.index.attributes.front();

	for ( auto& attribute : descriptor.inputs.vertex.attributes ) {
		if ( attribute.descriptor.name == "position" ) drawCommandInfoBase.attributes.position = attribute;
		else if ( attribute.descriptor.name == "uv" ) drawCommandInfoBase.attributes.uv = attribute;
		else if ( attribute.descriptor.name == "st" ) drawCommandInfoBase.attributes.st = attribute;
		else if ( attribute.descriptor.name == "normal" ) drawCommandInfoBase.attributes.normal = attribute;
		else if ( attribute.descriptor.name == "color" ) drawCommandInfoBase.attributes.color = attribute;
	}

	if ( uniformBufferSize == sizeof(pod::Camera::Viewports) ) {
		auto viewIndex = descriptor.aux * 2;
		drawCommandInfoBase.matrices.view = &viewports->matrices[viewIndex].view;
		drawCommandInfoBase.matrices.projection = &viewports->matrices[viewIndex].projection;
	} else if ( uniformBufferSize == sizeof(pod::Uniform) ) {
		drawCommandInfoBase.matrices.model = &uniforms->modelView;
		drawCommandInfoBase.matrices.projection = &uniforms->projection;

		drawCommandInfoBase.color.pointer = &uniforms->color;
		drawCommandInfoBase.color.value = uniforms->color;
		drawCommandInfoBase.color.enabled = true; // drawCommandInfoBase.color.value != pod::Vector4f{1.0f, 1.0f, 1.0f, 1.0f};
	}

	struct {
		uf::stl::vector<CommandBuffer::InfoDraw> opaques;
		uf::stl::vector<CommandBuffer::InfoDraw> translucents;
	} drawCommandInfos;

	if ( descriptor.inputs.indirect.count ) {
		auto& indirectAttribute = descriptor.inputs.indirect.attributes.front();

		auto storageBufferIt = storageBuffers.begin();

		auto _instanceBuffer = (*storageBufferIt++).buffer;
		auto objectBuffer = (*storageBufferIt++).buffer;
		auto jointBuffer = (*storageBufferIt++).buffer;

		auto drawCommandsBuffer = (*storageBufferIt++).buffer;
		auto instanceBuffer = (*storageBufferIt++).buffer;
		auto instanceAddressBuffer = (*storageBufferIt++).buffer;
		auto materialBuffer = (*storageBufferIt++).buffer;
		auto textureBuffer = (*storageBufferIt++).buffer;

	/*
		auto _instanceBuffer = bufferMap["instance"].buffer;
		auto jointBuffer = bufferMap["joint"].buffer;
		auto objectBuffer = bufferMap["object"].buffer;

		auto drawCommandsBuffer = bufferMap["drawCommands"].buffer;
		auto instanceBuffer = bufferMap["instance"].buffer;
		auto instanceAddressBuffer = bufferMap["instanceAddress"].buffer;
		auto materialBuffer = bufferMap["material"].buffer;
		auto textureBuffer = bufferMap["texture"].buffer;
	*/

		
		pod::DrawCommand* drawCommands = (pod::DrawCommand*) indirectAttribute.pointer;
		pod::Instance* instances = (pod::Instance*) device->getBuffer( instanceBuffer );
		pod::Instance::Object* objects = (pod::Instance::Object*) device->getBuffer( objectBuffer );
		pod::Material* materials = (pod::Material*) device->getBuffer( materialBuffer );
		pod::Texture* textures = (pod::Texture*) device->getBuffer( textureBuffer );

	//	const bool optimize = false;
		uf::stl::unordered_map<size_t, uf::stl::vector<CommandBuffer::InfoDraw>> pool;
		for ( auto drawID = 0; drawID < descriptor.inputs.indirect.count; ++drawID ) {
			auto& drawCommand = drawCommands[drawID];
			for ( auto instanceOffset = 0; instanceOffset < drawCommand.instances; ++instanceOffset ) {
				auto instanceID = drawCommand.instanceID + instanceOffset;

				auto& instance = instances[instanceID];

				auto objectID = instance.objectID;
				auto materialID = instance.materialID;
				auto lightmapID = instance.lightmapID;

				auto& object = objects[objectID];

				auto& material = materials[materialID];
				auto textureID = material.indexAlbedo;

				uint32_t drawHash = ( (uint32_t)(textureID & 0xFFFF) ) | ( ((uint32_t)(lightmapID & 0xFFFF)) << 16 );

				auto& infos = pool[drawHash];
				CommandBuffer::InfoDraw& drawCommandInfo = infos.emplace_back( drawCommandInfoBase );
			//	CommandBuffer::InfoDraw drawCommandInfo = drawCommandInfoBase;

				drawCommandInfo.descriptor.inputs.index.first = drawCommand.indexID;
				drawCommandInfo.descriptor.inputs.index.count = drawCommand.indices;
				
				drawCommandInfo.descriptor.inputs.vertex.first = drawCommand.vertexID;
				drawCommandInfo.descriptor.inputs.vertex.count = drawCommand.vertices;

				drawCommandInfo.attributes.instance.pointer = (uint8_t*) (void*) &instance;
				drawCommandInfo.attributes.instance.length = sizeof(instance);

				drawCommandInfo.attributes.indirect.pointer = (uint8_t*) (void*) &drawCommand;
				drawCommandInfo.attributes.indirect.length = sizeof(drawCommand);

				drawCommandInfo.matrices.model = &object.model;

				if ( instance.jointID >= 0 ) {
					auto skin = this->skinned.find( instanceID );
					if ( skin != this->skinned.end() && skin->second.size() >= (size_t) drawCommand.vertexID + drawCommand.vertices ) {
						auto& position = drawCommandInfo.attributes.position;
						position.pointer = (uint8_t*) skin->second.data();
						position.stride = sizeof( pod::Vector3f );
						position.length = skin->second.size() * sizeof( pod::Vector3f );
						position.descriptor.type = uf::renderer::enums::Type::FLOAT;
						position.descriptor.components = 3;
						position.descriptor.size = sizeof( pod::Vector3f );
					}
				}

				drawCommandInfo.blend.modeAlpha = material.modeAlpha;
				drawCommandInfo.blend.alphaCutoff = material.factorAlphaCutoff;

				drawCommandInfo.color.value = object.color * material.colorBase; // to-do: blend properly
				drawCommandInfo.color.enabled = drawCommandInfo.color.value != pod::Vector4f{1.0f, 1.0f, 1.0f, 1.0f};

				if ( drawCommandInfo.color.value.w == 0.0f ) {
					infos.pop_back();
					continue;
				}

				if ( 0 <= textureID ) {
					auto texture2DID = textures[textureID].index;
					if ( 0 <= texture2DID && texture2DID < this->material.textures.size() ) drawCommandInfo.textures.primary = this->material.textures.at(texture2DID).descriptor;
				}
				if ( 0 <= lightmapID ) {
					auto textureID = lightmapID;
					auto texture2DID = textures[lightmapID].index;
					if ( 0 <= texture2DID && texture2DID < this->material.textures.size() ) drawCommandInfo.textures.secondary = this->material.textures.at(texture2DID).descriptor;
				}
				if ( drawCommandInfo.blend.modeAlpha == pod::Material::AlphaMode::BLEND || drawCommandInfo.blend.modeAlpha == pod::Material::AlphaMode::ADDITIVE ) {
					drawCommandInfo.descriptor.renderTarget = 1;
				}
				// toward its blend texture where its vertices are painted (their alpha: Vulkan's blend, its mask not read here): a second draw over the first,
				// blended by it, its lightmap as the first's (what is drawn: the two textures by the paint, times the lightmap), its vertices' colours read
				// (not its object's: GL takes one or the other)
				if ( 0 <= material.indexBlendAlbedo && drawCommandInfo.attributes.color.pointer && drawCommandInfo.descriptor.renderTarget == 0 ) {
					const auto blendID = textures[material.indexBlendAlbedo].index;
					if ( 0 <= blendID && blendID < this->material.textures.size() ) {
						CommandBuffer::InfoDraw blendInfo = drawCommandInfo; // (copied before another is added: one of the same hash would move it)
						blendInfo.textures.primary = this->material.textures.at( blendID ).descriptor;
						blendInfo.blend.modeAlpha = pod::Material::AlphaMode::BLEND;
						blendInfo.color.enabled = false;
						blendInfo.descriptor.depth.write = false;
						blendInfo.descriptor.renderTarget = 1;
						const uint32_t blendHash = ( (uint32_t)(material.indexBlendAlbedo & 0xFFFF) ) | ( ((uint32_t)(lightmapID & 0xFFFF)) << 16 ) | 0x80000000u;
						pool[blendHash].emplace_back( std::move( blendInfo ) );
					}
				}
			}
		}
		// (what is drawn over what is there after the rest: a blend's, an additive's, a blend texture's; the pool's own order is its hashes')
		for ( uint32_t over = 0; over < 2; ++over ) for ( auto& [ drawHash, infos ] : pool ) {
			for ( auto& info : infos ) if ( ( info.descriptor.renderTarget != 0 ) == ( over == 1 ) ) commandBuffer.record( info );
		}
	} else {		
		CommandBuffer::InfoDraw drawCommandInfo = drawCommandInfoBase;

		if ( !material.textures.empty() ) {
			auto& texture = material.textures.front();
			drawCommandInfo.textures.primary = texture.descriptor;
			switch ( texture.format ) {
				case enums::Format::R8G8_UNORM:
				case enums::Format::R8G8_SRGB:
				case enums::Format::R4G4B4A4_UNORM_PACK16:
			//	case enums::Format::R4G4B4A4_UNORM_PSRGB:
				case enums::Format::R8G8B8A8_UNORM:
				case enums::Format::R8G8B8A8_SRGB:
					drawCommandInfo.blend.modeAlpha = 1;
					drawCommandInfo.blend.alphaCutoff = 0.0001f; // material.factorAlphaCutoff;
				break;
			}
		}
	
		commandBuffer.record( drawCommandInfo );
	/*
		switch ( drawCommandInfo.blend.modeAlpha ) {
			case 0: drawCommandInfos.opaques.emplace_back(drawCommandInfo); break;
			default: drawCommandInfos.translucents.emplace_back(drawCommandInfo); break;
		}
	*/
	}
}
void ext::opengl::Graphic::destroy() {
	for ( auto& pair : pipelines ) pair.second.destroy();
	pipelines.clear();

	material.destroy();

	ext::opengl::Buffers::destroy();

	ext::opengl::states::rebuild = true;
}

#include <uf/utils/string/hash.h>
void ext::opengl::GraphicDescriptor::parse( ext::json::Value& metadata ) {
	if ( metadata["front face"].is<uf::stl::string>() ) {
		if ( metadata["front face"].as<uf::stl::string>() == "ccw" ) frontFace = ext::opengl::enums::Face::CCW;
		else if ( metadata["front face"].as<uf::stl::string>() == "cw" ) frontFace = ext::opengl::enums::Face::CW;
	}
	if ( metadata["cull mode"].is<uf::stl::string>() ) {
		if ( metadata["cull mode"].as<uf::stl::string>() == "back" ) cullMode = ext::opengl::enums::CullMode::BACK;
		else if ( metadata["cull mode"].as<uf::stl::string>() == "front" ) cullMode = ext::opengl::enums::CullMode::FRONT;
		else if ( metadata["cull mode"].as<uf::stl::string>() == "none" ) cullMode = ext::opengl::enums::CullMode::NONE;
		else if ( metadata["cull mode"].as<uf::stl::string>() == "both" ) cullMode = ext::opengl::enums::CullMode::BOTH;
	}

	if ( ext::json::isObject(metadata["depth bias"]) ) {
		depth.bias.enable = true;
		depth.bias.constant = metadata["depth bias"]["constant"].as<float>();
		depth.bias.slope = metadata["depth bias"]["slope"].as<float>();
		depth.bias.clamp = metadata["depth bias"]["clamp"].as<float>();
	}

	depth.test = metadata["depth test"].as<bool>( depth.test );
	depth.write = metadata["depth write"].as<bool>( depth.write );
}
ext::opengl::GraphicDescriptor::hash_t ext::opengl::GraphicDescriptor::hash() const {
	size_t hash{};

	hash += std::hash<decltype(subpass)>{}(subpass);
	if ( settings::invariant::individualPipelines )
		hash += std::hash<decltype(renderMode)>{}(renderMode);
	
	hash += std::hash<decltype(renderTarget)>{}(renderTarget);
	hash += std::hash<decltype(pipeline)>{}(pipeline);

	for ( auto i = 0; i < inputs.vertex.attributes.size(); ++i ) {
		hash += std::hash<decltype(inputs.vertex.attributes[i].descriptor.format)>{}(inputs.vertex.attributes[i].descriptor.format);
		hash += std::hash<decltype(inputs.vertex.attributes[i].descriptor.offset)>{}(inputs.vertex.attributes[i].descriptor.offset);
	}
	for ( auto i = 0; i < inputs.index.attributes.size(); ++i ) {
		hash += std::hash<decltype(inputs.index.attributes[i].descriptor.format)>{}(inputs.index.attributes[i].descriptor.format);
		hash += std::hash<decltype(inputs.index.attributes[i].descriptor.offset)>{}(inputs.index.attributes[i].descriptor.offset);
	}
	for ( auto i = 0; i < inputs.instance.attributes.size(); ++i ) {
		hash += std::hash<decltype(inputs.instance.attributes[i].descriptor.format)>{}(inputs.instance.attributes[i].descriptor.format);
		hash += std::hash<decltype(inputs.instance.attributes[i].descriptor.offset)>{}(inputs.instance.attributes[i].descriptor.offset);
	}
/*
	for ( auto i = 0; i < inputs.indirect.attributes.size(); ++i ) {
		hash += std::hash<decltype(inputs.indirect.attributes[i].descriptor.format)>{}(inputs.indirect.attributes[i].descriptor.format);
		hash += std::hash<decltype(inputs.indirect.attributes[i].descriptor.offset)>{}(inputs.indirect.attributes[i].descriptor.offset);
	}
*/
/*
	hash += std::hash<decltype(topology)>{}(topology);
	hash += std::hash<decltype(cullMode)>{}(cullMode);
	hash += std::hash<decltype(fill)>{}(fill);
	hash += std::hash<decltype(lineWidth)>{}(lineWidth);
	hash += std::hash<decltype(frontFace)>{}(frontFace);
	hash += std::hash<decltype(depth.test)>{}(depth.test);
	hash += std::hash<decltype(depth.write)>{}(depth.write);
	hash += std::hash<decltype(depth.operation)>{}(depth.operation);
	hash += std::hash<decltype(depth.bias.enable)>{}(depth.bias.enable);
	hash += std::hash<decltype(depth.bias.constant)>{}(depth.bias.constant);
	hash += std::hash<decltype(depth.bias.slope)>{}(depth.bias.slope);
	hash += std::hash<decltype(depth.bias.clamp)>{}(depth.bias.clamp);
*/

	return hash;
}
#endif