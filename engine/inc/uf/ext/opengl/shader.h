#pragma once

#include <uf/ext/opengl/device.h>
#include <uf/ext/opengl/swapchain.h>
#include <uf/ext/opengl/initializers.h>
#include <uf/ext/opengl/texture.h>
#include <uf/ext/opengl/shader.h>
#include <uf/utils/mesh/mesh.h>

namespace ext {
	namespace opengl {
		typedef uf::Userdata userdata_t;

		struct Graphic;
		struct CommandBuffer;
		struct RenderMode;

		ext::json::Value definitionToJson(/*const*/ ext::json::Value& definition );
		ext::opengl::userdata_t jsonToUserdata( const ext::json::Value& payload, const ext::json::Value& definition );

		struct UF_API Shader : public Buffers {
			bool aliased = false;

			Device* device = NULL;
			uf::stl::string filename = "";

		#if !UF_USE_OPENGL_FIXED_FUNCTION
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
				uf::Serializer json;
				
				uf::stl::string pipeline = "";
				uf::stl::string type = "";
				bool autoInitializeUniformBuffers = true;
				bool autoInitializeUniformUserdatas = false;

				struct Definition {
					struct Texture {
						uf::stl::string name = "";
						uint32_t index = 0;
						uint32_t binding = 0;
						uint32_t size = 0;
						ext::opengl::enums::Image::viewType_t type{};
					};
					struct Uniform {
						uf::stl::string name = "";
						uint32_t index = 0;
						uint32_t binding = 0;
						uint32_t size = 0;
					};
					struct Storage {
						uf::stl::string name = "";
						uint32_t index = 0;
						uint32_t binding = 0;
						uint32_t size = 0;
					};
					struct PushConstant {
						uf::stl::string name = "";
						uint32_t index = 0;
						uint32_t binding = 0;
						uint32_t size = 0;
					};
					uf::stl::unordered_map<size_t, Texture> textures;
					uf::stl::unordered_map<uf::stl::string, Uniform> uniforms;
					uf::stl::unordered_map<uf::stl::string, Storage> storage;
					uf::stl::unordered_map<uf::stl::string, PushConstant> pushConstants;
				} definitions;

				// to automatically grab attachments from the target renderMode
				struct AttachmentDescriptor {
					uf::stl::string name{};
					const ext::opengl::RenderMode* renderMode{};
					GLenum layout = 0;
					GLenum filter = GL_LINEAR;
				};
				struct BufferDescriptor {
					uf::stl::string name{};
					ext::opengl::Buffer fallback;
					const ext::opengl::RenderMode* renderMode{};
					GLenum flags{};
				};
				struct {
					uf::stl::vector<AttachmentDescriptor> attachments;
					uf::stl::vector<BufferDescriptor> buffers;
				} aliases;
			} metadata;

			ext::opengl::userdata_t specializationConstants;
			uf::stl::vector<ext::opengl::userdata_t> pushConstants;
			uf::stl::vector<ext::opengl::userdata_t> uniforms;

			uf::stl::vector<Texture> textures;
		//	~Shader();
			void initialize( Device& device, const uf::stl::string&, enums::Shader::type_t stage );
			void destroy();
			bool validate();

			bool hasBuffer( const uf::stl::string& name );
			void aliasBuffer( const Metadata::BufferDescriptor& descriptor );
			void aliasBuffer( const ext::opengl::Buffer& buffer );
			void aliasBuffer( const uf::stl::string& name, const ext::opengl::Buffer& = {}, const ext::opengl::RenderMode* renderMode = NULL, GLenum = 0 );

			bool hasUniform( const uf::stl::string& name ) const;

			Buffer& getUniformBuffer( const uf::stl::string& name );
			const Buffer& getUniformBuffer( const uf::stl::string& name ) const;
			
			ext::opengl::userdata_t& getUniform( const uf::stl::string& name );
			const ext::opengl::userdata_t& getUniform( const uf::stl::string& name ) const;

			bool updateUniform( const uf::stl::string& name, const void*, size_t ) const;
			inline bool updateUniform( const uf::stl::string& name ) const {
				if ( !hasUniform(name) ) return false;
				return updateUniform(name, getUniform(name));
			}
			inline bool updateUniform( const uf::stl::string& name, const ext::opengl::userdata_t& userdata ) const {
				return updateUniform(name, (const void*) userdata, userdata.size() );
			}

			bool hasStorage( const uf::stl::string& name ) const;
			Buffer& getStorageBuffer( const uf::stl::string& name );
			const Buffer& getStorageBuffer( const uf::stl::string& name ) const;
			
			uf::Serializer getUniformJson( const uf::stl::string& name, bool cache = true );
			ext::opengl::userdata_t getUniformUserdata( const uf::stl::string& name, const ext::json::Value& payload );
			inline bool updateUniform( const uf::stl::string& name, const ext::json::Value& payload ) {
				if ( !hasUniform(name) ) return false;
				return updateUniform( name, getUniformUserdata( name, payload ) );
			}

			uf::Serializer getStorageJson( const uf::stl::string& name, bool cache = true );
			ext::opengl::userdata_t getStorageUserdata( const uf::stl::string& name, const ext::json::Value& payload );

		#if UF_USE_OPENGL_FIXED_FUNCTION
			static void bind( const uf::stl::string& name, const module_t& module ); // (a file whose path ends with `name` gets it)
			void execute( Graphic& graphic, void* = NULL ) const;
		#endif
		};
	#if UF_USE_OPENGL_FIXED_FUNCTION
		void UF_API bindModules(); // the engine's (modules.cpp)
	#endif
	}
}