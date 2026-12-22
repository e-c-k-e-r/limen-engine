#pragma once

#include <limen/ext/opengl/device.h>
#include <limen/ext/opengl/swapchain.h>
#include <limen/ext/opengl/initializers.h>
#include <limen/ext/opengl/texture.h>
#include <limen/ext/opengl/shader.h>
#include <limen/utils/mesh/mesh.h>

namespace ext {
	namespace opengl {
		typedef limen::Userdata userdata_t;

		struct Graphic;
		struct CommandBuffer;
		struct RenderMode;

		ext::json::Value definitionToJson(/*const*/ ext::json::Value& definition );
		ext::opengl::userdata_t jsonToUserdata( const ext::json::Value& payload, const ext::json::Value& definition );

		struct LIMEN_API Shader : public Buffers {
			bool aliased = false;

			Device* device = NULL;
			limen::stl::string filename = "";

		#if !LIMEN_USE_OPENGL_FIXED_FUNCTION
			GLuint module = GL_NULL_HANDLE;
		#else
			// a shader of the CPU's (fixed function has none): run once a frame for each graphic it is attached to (ext::opengl::tick), keyed by its file
			typedef std::function<void(const Shader&, Graphic&, void*)> module_t;
			module_t module;
		#endif
			struct Descriptor {
				GLuint module;
				enums::Shader::type_t stage;
			} descriptor;

			struct Metadata {
				limen::Serializer json;
				
				limen::stl::string pipeline = "";
				limen::stl::string type = "";
				bool autoInitializeUniformBuffers = true;
				bool autoInitializeUniformUserdatas = false;

				struct Definition {
					struct Texture {
						limen::stl::string name = "";
						uint32_t index = 0;
						uint32_t binding = 0;
						uint32_t size = 0;
						ext::opengl::enums::Image::viewType_t type{};
					};
					struct Uniform {
						limen::stl::string name = "";
						uint32_t index = 0;
						uint32_t binding = 0;
						uint32_t size = 0;
					};
					struct Storage {
						limen::stl::string name = "";
						uint32_t index = 0;
						uint32_t binding = 0;
						uint32_t size = 0;
					};
					struct PushConstant {
						limen::stl::string name = "";
						uint32_t index = 0;
						uint32_t binding = 0;
						uint32_t size = 0;
					};
					limen::stl::unordered_map<size_t, Texture> textures;
					limen::stl::unordered_map<limen::stl::string, Uniform> uniforms;
					limen::stl::unordered_map<limen::stl::string, Storage> storage;
					limen::stl::unordered_map<limen::stl::string, PushConstant> pushConstants;
				} definitions;

				// to automatically grab attachments from the target renderMode
				struct AttachmentDescriptor {
					limen::stl::string name{};
					const ext::opengl::RenderMode* renderMode{};
					GLenum layout = 0;
					GLenum filter = GL_LINEAR;
				};
				struct BufferDescriptor {
					limen::stl::string name{};
					ext::opengl::Buffer fallback;
					const ext::opengl::RenderMode* renderMode{};
					GLenum flags{};
				};
				struct {
					limen::stl::vector<AttachmentDescriptor> attachments;
					limen::stl::vector<BufferDescriptor> buffers;
				} aliases;
			} metadata;

			ext::opengl::userdata_t specializationConstants;
			limen::stl::vector<ext::opengl::userdata_t> pushConstants;
			limen::stl::vector<ext::opengl::userdata_t> uniforms;

			limen::stl::vector<Texture> textures;
		//	~Shader();
			void initialize( Device& device, const limen::stl::string&, enums::Shader::type_t stage );
			void destroy();
			bool validate();

			bool hasBuffer( const limen::stl::string& name );
			void aliasBuffer( const Metadata::BufferDescriptor& descriptor );
			void aliasBuffer( const ext::opengl::Buffer& buffer );
			void aliasBuffer( const limen::stl::string& name, const ext::opengl::Buffer& = {}, const ext::opengl::RenderMode* renderMode = NULL, GLenum = 0 );

			bool hasUniform( const limen::stl::string& name ) const;

			Buffer& getUniformBuffer( const limen::stl::string& name );
			const Buffer& getUniformBuffer( const limen::stl::string& name ) const;
			
			ext::opengl::userdata_t& getUniform( const limen::stl::string& name );
			const ext::opengl::userdata_t& getUniform( const limen::stl::string& name ) const;

			bool updateUniform( const limen::stl::string& name, const void*, size_t ) const;
			inline bool updateUniform( const limen::stl::string& name ) const {
				if ( !hasUniform(name) ) return false;
				return updateUniform(name, getUniform(name));
			}
			inline bool updateUniform( const limen::stl::string& name, const ext::opengl::userdata_t& userdata ) const {
				return updateUniform(name, (const void*) userdata, userdata.size() );
			}

			bool hasStorage( const limen::stl::string& name ) const;
			Buffer& getStorageBuffer( const limen::stl::string& name );
			const Buffer& getStorageBuffer( const limen::stl::string& name ) const;
			
			limen::Serializer getUniformJson( const limen::stl::string& name, bool cache = true );
			ext::opengl::userdata_t getUniformUserdata( const limen::stl::string& name, const ext::json::Value& payload );
			inline bool updateUniform( const limen::stl::string& name, const ext::json::Value& payload ) {
				if ( !hasUniform(name) ) return false;
				return updateUniform( name, getUniformUserdata( name, payload ) );
			}

			limen::Serializer getStorageJson( const limen::stl::string& name, bool cache = true );
			ext::opengl::userdata_t getStorageUserdata( const limen::stl::string& name, const ext::json::Value& payload );

		#if LIMEN_USE_OPENGL_FIXED_FUNCTION
			static void bind( const limen::stl::string& name, const module_t& module ); // (a file whose path ends with `name` gets it)
			void execute( Graphic& graphic, void* = NULL ) const;
		#endif
		};
	#if LIMEN_USE_OPENGL_FIXED_FUNCTION
		void LIMEN_API bindModules(); // the engine's (modules.cpp)
	#endif
	}
}