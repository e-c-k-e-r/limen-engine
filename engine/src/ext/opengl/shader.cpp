#if LIMEN_USE_OPENGL

#include <limen/ext/opengl/shader.h>
#include <limen/ext/opengl/initializers.h>
#include <limen/ext/opengl/commands.h>
#include <limen/ext/openvr/openvr.h>

#include <fstream>

namespace {
	uint32_t VERTEX_BUFFER_BIND_ID = 0;
#if LIMEN_USE_OPENGL_FIXED_FUNCTION
	limen::stl::unordered_map<limen::stl::string, ext::opengl::Shader::module_t> modules;
#endif
}

#if LIMEN_USE_OPENGL_FIXED_FUNCTION
void ext::opengl::Shader::bind( const limen::stl::string& name, const module_t& module ) {
	::modules[name] = module;
}
void ext::opengl::Shader::execute( ext::opengl::Graphic& graphic, void* userdata ) const {
	if ( module ) module( *this, graphic, userdata );
}
#endif

/*
ext::opengl::Shader::~Shader() {
	if ( !aliased ) destroy();
}
*/
void ext::opengl::Shader::initialize( ext::opengl::Device& device, const limen::stl::string& filename, enums::Shader::type_t stage ) {
	this->device = &device;
	descriptor.stage = stage;

	ext::opengl::Buffers::initialize( device );
	aliased = false;

	// set up metadata
	{
		metadata.json["filename"] = filename;
		metadata.type = "";
	}
// GPU-based shader execution
#if !LIMEN_USE_OPENGL_FIXED_FUNCTION
	limen::stl::string glsl;
	limen::io::readAsString( glsl, this->filename = filename );
	if ( glsl.empty() ) LIMEN_EXCEPTION("Error: Could not open shader file: {}", filename);
	LIMEN_ASSERT(glsl.size() > 0);
	{
		device.activateContext();
		module = glCreateShader(stage);
		GL_ERROR_CHECK(glShaderSource(module, 1, &glsl.c_str(), NULL));
		GL_ERROR_CHECK(glCompileShader(module));
	}
	{
		size_t len = 1024;
		GLint status;
		GLbyte log[len];
		GL_ERROR_CHECK(glGetShaderiv(module, GL_LINK_STATUS, &status));
		if ( !status ) {
			GL_ERROR_CHECK(glGetShaderInfoLog(module, len, NULL, log));
			GL_VALIDATION_MESSAGE(log);
		}
	}
// CPU-based shader execution
#else
	{
	//	GL_VALIDATION_MESSAGE(filename);
		for ( const auto& [ name, bound ] : ::modules ) {
			if ( filename.size() < name.size() || filename.compare( filename.size() - name.size(), name.size(), name ) != 0 ) continue;
			module = bound;
			break;
		}
	}
	if ( metadata.autoInitializeUniformBuffers ) {
		initializeBuffer( NULL, sizeof(pod::Uniform), ext::opengl::enums::Buffer::UNIFORM );
	}
#endif
}

void ext::opengl::Shader::destroy() {
	if ( aliased ) return;
	if ( !device ) return;

	ext::opengl::Buffers::destroy();
#if !LIMEN_USE_OPENGL_FIXED_FUNCTION
	if ( module != GL_NULL_HANDLE ) {
		GL_ERROR_CHECK(glDeleteShader( module ));
		module = GL_NULL_HANDLE;
		descriptor = {};
	}
#endif

//	for ( auto& userdata : uniforms ) userdata.destroy();
//	for ( auto& userdata : pushConstants ) userdata.destroy();
	uniforms.clear();
	pushConstants.clear();
}

bool ext::opengl::Shader::validate() {
	// check if uniforms match buffer size
	bool valid = true;

	return valid;
}
bool ext::opengl::Shader::hasUniform( const limen::stl::string& name ) const {
//	return metadata.definitions.uniforms.count(name) > 0;
	return true;
}

void ext::opengl::Shader::aliasBuffer( const ext::opengl::Shader::Metadata::BufferDescriptor& descriptor ) {
	metadata.aliases.buffers.emplace_back(descriptor);
}
// aliases by name
void ext::opengl::Shader::aliasBuffer( const limen::stl::string& name, const ext::opengl::Buffer& fallback, const ext::opengl::RenderMode* renderMode, GLenum flags ) {
	return aliasBuffer({ name, fallback.alias(), renderMode, flags });
}
// aliases directly
void ext::opengl::Shader::aliasBuffer( const ext::opengl::Buffer& buffer ) {
	return aliasBuffer({ "", buffer.alias(), NULL, buffer.usage });
}

ext::opengl::Buffer& ext::opengl::Shader::getUniformBuffer( const limen::stl::string& name ) {
	LIMEN_ASSERT( hasUniform(name) );
	size_t uniformIndex = 0; // metadata.definitions.uniforms[name].index;
	for ( size_t bufferIndex = 0, uniformCounter = 0; bufferIndex < buffers.size(); ++bufferIndex ) {
		if ( !(buffers[bufferIndex].usage & ext::opengl::enums::Buffer::UNIFORM) ) continue;
		if ( uniformCounter++ != uniformIndex ) continue;
		return buffers[bufferIndex];
	}
	LIMEN_EXCEPTION("buffer not found: {}", name);
}
const ext::opengl::Buffer& ext::opengl::Shader::getUniformBuffer( const limen::stl::string& name ) const {
	LIMEN_ASSERT( hasUniform(name) );
	size_t uniformIndex = 0; // metadata.definitions.uniforms.at(name).index;
	for ( size_t bufferIndex = 0, uniformCounter = 0; bufferIndex < buffers.size(); ++bufferIndex ) {
		if ( !(buffers.at(bufferIndex).usage & ext::opengl::enums::Buffer::UNIFORM) ) continue;
		if ( uniformCounter++ != uniformIndex ) continue;
		return buffers.at(bufferIndex);
	}
	LIMEN_EXCEPTION("buffer not found: {}", name);
}
ext::opengl::userdata_t& ext::opengl::Shader::getUniform( const limen::stl::string& name ) {
	LIMEN_ASSERT( hasUniform(name) );
	return uniforms[0/*metadata.definitions.uniforms[name].index*/];
}
const ext::opengl::userdata_t& ext::opengl::Shader::getUniform( const limen::stl::string& name ) const {
	LIMEN_ASSERT( hasUniform(name) );
	return uniforms.at(0/*metadata.definitions.uniforms.at(name).index*/);
}
bool ext::opengl::Shader::updateUniform( const limen::stl::string& name, const void* data, size_t size ) const {
	if ( !hasUniform(name) ) return false;
	auto& bufferObject = getUniformBuffer(name);
//	size = MAX(metadata.definitions.uniforms.at(name).size, bufferObject.allocationInfo.size);
	updateBuffer( data, size, bufferObject );
	return true;
}

bool ext::opengl::Shader::hasStorage( const limen::stl::string& name ) const {
//	return metadata.definitions.storage.count(name) > 0;
	return true;
}

ext::opengl::Buffer& ext::opengl::Shader::getStorageBuffer( const limen::stl::string& name ) {
	LIMEN_ASSERT( hasStorage(name) );
	size_t storageIndex = 0; // metadata.definitions.storage[name].index;
	for ( size_t bufferIndex = 0, storageCounter = 0; bufferIndex < buffers.size(); ++bufferIndex ) {
		if ( !(buffers[bufferIndex].usage & ext::opengl::enums::Buffer::STORAGE) ) continue;
		if ( storageCounter++ != storageIndex ) continue;
		return buffers[bufferIndex];
	}
	LIMEN_EXCEPTION("buffer not found: {}", name);
}
const ext::opengl::Buffer& ext::opengl::Shader::getStorageBuffer( const limen::stl::string& name ) const {
	LIMEN_ASSERT( hasStorage(name) );
	size_t storageIndex = 0; // metadata.definitions.storage.at(name).index;
	for ( size_t bufferIndex = 0, storageCounter = 0; bufferIndex < buffers.size(); ++bufferIndex ) {
		if ( !(buffers.at(bufferIndex).usage & ext::opengl::enums::Buffer::STORAGE) ) continue;
		if ( storageCounter++ != storageIndex ) continue;
		return buffers.at(bufferIndex);
	}
	LIMEN_EXCEPTION("buffer not found: {}", name);
}
// JSON shit
#endif