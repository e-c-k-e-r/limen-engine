#pragma once

#include <limen/ext/opengl/device.h>
#include <limen/ext/opengl/swapchain.h>
#include <limen/ext/opengl/initializers.h>
#include <limen/ext/opengl/texture.h>
#include <limen/ext/opengl/shader.h>
#include <limen/utils/mesh/mesh.h>
#include <limen/utils/mesh/skinning.h>
#include <limen/ext/opengl/graphicdescriptor.h>
#include <limen/utils/memory/unordered_map.h>

namespace ext {
	namespace opengl {		
		struct LIMEN_API Pipeline {
			bool aliased = false;

			Device* device = NULL;
		#if !LIMEN_USE_OPENGL_FIXED_FUNCTION
			GLuint pipeline;
			GLuint vertexArray;
			limen::stl::vector<Buffer::Descriptor> descriptorSet;
		#endif

			struct Descriptor {
				GLuint pipeline;
				GLuint vertexArray;
			} descriptor;

			struct {
				ext::json::Value json;
				
				limen::stl::string type = "";
				bool process = true;
			} metadata;

			void initialize( const Graphic& graphic );
			void initialize( const Graphic& graphic, const GraphicDescriptor& descriptor );

			limen::stl::vector<ext::opengl::Shader*> getShaders( limen::stl::vector<ext::opengl::Shader>& shaders );
			limen::stl::vector<const ext::opengl::Shader*> getShaders( const limen::stl::vector<ext::opengl::Shader>& shaders ) const;

			void update( const Graphic& graphic );
			void update( const Graphic& graphic, const GraphicDescriptor& descriptor );
			void record( const Graphic& graphic, CommandBuffer&, size_t = 0, size_t = 0 ) const;
			void record( const Graphic& graphic, const GraphicDescriptor& descriptor, CommandBuffer&, size_t = 0, size_t = 0 ) const;
			void destroy();
		};
		struct LIMEN_API Material {
			bool aliased = false;
			Device* device;

			limen::stl::vector<Sampler> samplers;
			limen::stl::vector<Texture> textures;
			limen::stl::vector<Shader> shaders;
			struct Metadata {
				ext::json::Value json;
				limen::stl::unordered_map<limen::stl::string, size_t> shaders;
				bool autoInitializeUniformBuffers = true;
				bool autoInitializeUniformUserdatas = false;
			} metadata;

			void initialize( Device& device );
			void destroy();

			void attachShader( const limen::stl::string&, enums::Shader::type_t, const limen::stl::string& pipeline = "" );
			void initializeShaders( const limen::stl::vector<std::pair<limen::stl::string, enums::Shader::type_t>>&, const limen::stl::string& pipeline = "" );

			bool hasShader( const limen::stl::string& type, const limen::stl::string& pipeline = "" ) const;
			Shader& getShader( const limen::stl::string& type, const limen::stl::string& pipeline = "" );
			const Shader& getShader( const limen::stl::string& type, const limen::stl::string& pipeline = "" ) const;

			bool validate();
		};
		struct LIMEN_API Graphic : public Buffers {
			GraphicDescriptor descriptor;

			bool initialized = false;
			bool process = true;
			Material material;
			limen::stl::unordered_map<GraphicDescriptor::hash_t, Pipeline> pipelines;

			struct {
				limen::stl::unordered_map<limen::stl::string, size_t> buffers;
				pod::Uniform* uniforms = NULL;
			} metadata;
			// skinned by its CPU shader (modules.cpp): an instance's positions, as many as the mesh has vertices (its draws' filled), drawn instead of the mesh's
			limen::stl::unordered_map<uint32_t, limen::stl::vector<pod::Vector3f>> skinned;
			// what that reads, built once for the mesh
			limen::mesh::Skin skin;
			// a view model's (descriptor.aux 2): its field of view, radians up and down, and the eye's projection narrowed to it, drawn with
			float view = 0.0f;
			mutable pod::Matrix4f viewProjection; // (made as it is recorded)
			// its scene's images' averages, in their places (a detail that multiplies is drawn as its average); whether it writes the depth (a draw
			// of added light alone does not: DrawState::depthWrite)
			limen::stl::vector<pod::Vector4f> averages;
			bool depthWrite = true;

			~Graphic();
			void initialize( const limen::stl::string& = "" );
			void destroy();
			
			void initializeMesh( limen::Mesh& mesh, bool = true );
			bool updateMesh( limen::Mesh& mesh );

			bool hasPipeline( const GraphicDescriptor& descriptor ) const;
			void initializePipeline();
			Pipeline& initializePipeline( const GraphicDescriptor& descriptor, bool update = true );
			Pipeline& getPipeline();
			const Pipeline& getPipeline() const;
			Pipeline& getPipeline( const GraphicDescriptor& descriptor );
			const Pipeline& getPipeline( const GraphicDescriptor& descriptor ) const;
			void update();
			
			void record( CommandBuffer& commandBuffer, size_t pass = 0, size_t draw = 0 ) const;
			void record( CommandBuffer& commandBuffer, const GraphicDescriptor& descriptor, size_t pass = 0, size_t draw = 0 ) const;
		};

		typedef limen::stl::unordered_map<limen::stl::string, Graphic> Graphics;
	}
}
