#pragma once 	

#include <atomic>
#include <uf/ext/vulkan/device.h>
#include <uf/ext/vulkan/swapchain.h>
#include <uf/ext/vulkan/initializers.h>
#include <uf/ext/vulkan/texture.h>
#include <uf/ext/vulkan/shader.h>
#include <uf/utils/mesh/mesh.h>
#include <uf/ext/vulkan/graphicdescriptor.h>
#include <uf/utils/memory/unordered_map.h>

namespace ext {
	namespace vulkan {
		struct Graphic;

		struct UF_API Pipeline : public Buffers {
			// USE_SHARED_PIPELINES: real pipelines, one per state, a Graphic's entry aliases one
			static uf::stl::unordered_map<size_t, Pipeline> pipelines;
			static void destroyShared();

			bool aliased = false;

			Device* device = NULL;

			VkPipeline pipeline = VK_NULL_HANDLE;
			VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
			uf::stl::vector<VkDescriptorSetLayout> descriptorSetLayouts;
			GraphicDescriptor descriptor = {};

			void initialize( const Graphic& graphic );
			void initialize( const Graphic& graphic, const GraphicDescriptor& descriptor );
			void record( const Graphic& graphic, VkCommandBuffer, size_t = 0, size_t = 0, size_t = 0, uint32_t constant = 0xFFFFFFFFu ) const;
			void destroy();
		};

		struct UF_API DescriptorSets : public Buffers {
			bool aliased = false;

			Device* device = NULL;

			uf::stl::vector<VkDescriptorSet> descriptorSets;
			GraphicDescriptor descriptor = {};

			struct {
				bool built = false;
				bool process = true;
			} metadata;

			void initialize( const Graphic& graphic );
			void initialize( const Graphic& graphic, const GraphicDescriptor& descriptor );
			void update( const Graphic& graphic );
			void update( const Graphic& graphic, const GraphicDescriptor& descriptor, const uf::stl::vector<Shader::Metadata::Definition>& = {} );
			void record( const Graphic& graphic, VkCommandBuffer, size_t = 0, size_t = 0, size_t = 0 ) const;
			void record( const Graphic& graphic, const GraphicDescriptor& descriptor, VkCommandBuffer, size_t = 0, size_t = 0, size_t = 0 ) const;
			void destroy();
		};

		struct UF_API Material {
			bool aliased = false;
			Device* device = NULL;

			uf::stl::vector<NamedTexture> textures; // (its shaders' bindings of those variables')
			uf::stl::vector<Shader> shaders;

			struct Metadata {
				uf::Serializer json;
				bool autoInitializeUniformBuffers = true;
				bool autoInitializeUniformUserdatas = false;
				uf::stl::unordered_map<uf::stl::string, size_t> shaders;
				uf::stl::unordered_map<uf::stl::string, size_t> hashes;
			} metadata;

			void initialize( Device& device );
			void destroy();

			void attachShader( const uf::stl::string&, VkShaderStageFlagBits, const uf::stl::string& pipeline = "" );
			// an image for its shaders' bindings of the variable (another: its array's next)
			Texture2D& addTexture( const uf::stl::string& variable );
			void initializeShaders( const uf::stl::vector<std::pair<uf::stl::string, VkShaderStageFlagBits>>&, const uf::stl::string& pipeline = "" );

			bool hasShader( const uf::stl::string& type, const uf::stl::string& pipeline = "" ) const;
			Shader& getShader( const uf::stl::string& type, const uf::stl::string& pipeline = "" );
			const Shader& getShader( const uf::stl::string& type, const uf::stl::string& pipeline = "" ) const;

			uf::stl::vector<const Shader*> getShaders( const uf::stl::string& = "" ) const;
			void getShaders( const uf::stl::string&, uf::stl::vector<const Shader*>& out ) const;

			bool validate();
		};

		struct UF_API Graphic : public Buffers {
			GraphicDescriptor descriptor = {};

			// atomic bool: was a data race between render mode tasks (TSAN)
			struct AtomicFlag {
				std::atomic<bool> value{ false };
				AtomicFlag() = default;
				AtomicFlag( bool v ) : value( v ) {}
				AtomicFlag( const AtomicFlag& other ) : value( other.value.load() ) {}
				AtomicFlag& operator=( const AtomicFlag& other ) { value.store( other.value.load() ); return *this; }
				AtomicFlag& operator=( bool v ) { value.store( v ); return *this; }
				operator bool() const { return value.load(); }
			} initialized;
			bool process = true;
			Material material = {};
			
			uf::stl::unordered_map<GraphicDescriptor, Pipeline> pipelines;
			uf::stl::unordered_map<GraphicDescriptor, DescriptorSets> descriptorSets;

			struct {
				uf::stl::unordered_map<uf::stl::string, size_t> buffers;
			} metadata;

			struct {
				uf::stl::vector<ext::vulkan::AccelerationStructure> bottoms;
				uf::stl::vector<ext::vulkan::AccelerationStructure> tops;

				// BLASes that follow what moves (skinned, built to be refit) and what each is refit from, in order of `bottoms`
				struct Refit {
					VkAccelerationStructureGeometryKHR geometry{};
					VkAccelerationStructureBuildRangeInfoKHR range{};
				};
				uf::stl::vector<Refit> refits;

				// TLAS has room for `capacity` instances, built from the first `instances` each frame
				size_t capacity = 0;
				uint32_t instances = 0;
			} accelerationStructures;

			~Graphic();
			void initialize( const uf::stl::string& = "" );
			void initialize( const GraphicDescriptor& );
			void update();
			void update( const GraphicDescriptor& );
			void destroy();

			// raster
			void initializeMesh( uf::Mesh& mesh, bool buffer = true );
			bool updateMesh( uf::Mesh& mesh );
			// raytrace; skinned: `copies` of the skinned vertices one after another (an object's each), a BLAS of each draw for each, draw-major
			void generateBottomAccelerationStructures( size_t copies = 1 );
			// the scene's one TLAS, created empty with room for `capacity` so readers always have one and grown when needed
			void initializeTopAccelerationStructure( size_t capacity );
			void updateTopAccelerationStructure( const uf::stl::vector<ext::vulkan::Graphic*>&, const uf::stl::vector<pod::Instance>&, const uf::stl::vector<pod::Matrix4f>&, const uf::stl::vector<int32_t>& notOpaque );
			void recordBottomAccelerationStructures( VkCommandBuffer ) const;
			void recordTopAccelerationStructure( VkCommandBuffer ) const;

			void initializePipeline();
			Pipeline& initializePipeline( const GraphicDescriptor& descriptor );

			bool hasPipeline( const GraphicDescriptor& descriptor ) const;
			Pipeline& getPipeline();
			const Pipeline& getPipeline() const;
			Pipeline& getPipeline( const GraphicDescriptor& descriptor );
			const Pipeline& getPipeline( const GraphicDescriptor& descriptor ) const;

			void initializeDescriptorSet();
			DescriptorSets& initializeDescriptorSet( const GraphicDescriptor& descriptor );
			bool hasDescriptorSet( const GraphicDescriptor& descriptor ) const;
			DescriptorSets& getDescriptorSet();
			const DescriptorSets& getDescriptorSet() const;
			DescriptorSets& getDescriptorSet( const GraphicDescriptor& descriptor );
			const DescriptorSets& getDescriptorSet( const GraphicDescriptor& descriptor ) const;
			size_t updateDescriptorSets( const uf::stl::string& pipeline, const uf::stl::vector<Shader::Metadata::Definition>& filter = {} );
			// rewrite every set of every pipeline from what the graphic holds now, returns how many
			size_t updateAllDescriptorSets();
			size_t releaseRenderMode( const uf::stl::string& name ); // (a render mode that is gone: its pipelines and sets dropped)
			
			void record( VkCommandBuffer commandBuffer, size_t pass = 0, size_t draw = 0, size_t offset = 0 ) const;
			void record( VkCommandBuffer commandBuffer, const GraphicDescriptor& descriptor, size_t pass = 0, size_t draw = 0, size_t offset = 0 ) const;

		};

		typedef uf::stl::unordered_map<uf::stl::string, Graphic> Graphics;
	}
}