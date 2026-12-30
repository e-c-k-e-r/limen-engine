#pragma once 	

#include <atomic>
#include <limen/ext/vulkan/device.h>
#include <limen/ext/vulkan/swapchain.h>
#include <limen/ext/vulkan/initializers.h>
#include <limen/ext/vulkan/texture.h>
#include <limen/ext/vulkan/shader.h>
#include <limen/utils/mesh/mesh.h>
#include <limen/ext/vulkan/graphicdescriptor.h>
#include <limen/utils/memory/unordered_map.h>

namespace ext {
	namespace vulkan {
		struct Graphic;

		struct LIMEN_API Pipeline : public Buffers {
			// USE_SHARED_PIPELINES: real pipelines, one per state, a Graphic's entry aliases one
			static limen::stl::unordered_map<size_t, Pipeline> pipelines;
			static void destroyShared();

			bool aliased = false;

			Device* device = NULL;

			VkPipeline pipeline = VK_NULL_HANDLE;
			VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
			limen::stl::vector<VkDescriptorSetLayout> descriptorSetLayouts;
			GraphicDescriptor descriptor = {};

			void initialize( const Graphic& graphic );
			void initialize( const Graphic& graphic, const GraphicDescriptor& descriptor );
			void record( const Graphic& graphic, VkCommandBuffer, size_t = 0, size_t = 0, size_t = 0, uint32_t constant = 0xFFFFFFFFu ) const;
			void destroy();
		};

		struct LIMEN_API DescriptorSets : public Buffers {
			bool aliased = false;

			Device* device = NULL;

			limen::stl::vector<VkDescriptorSet> descriptorSets;
			GraphicDescriptor descriptor = {};

			struct {
				bool built = false;
				bool process = true;
			} metadata;

			void initialize( const Graphic& graphic );
			void initialize( const Graphic& graphic, const GraphicDescriptor& descriptor );
			void update( const Graphic& graphic );
			void update( const Graphic& graphic, const GraphicDescriptor& descriptor, const limen::stl::vector<Shader::Metadata::Definition>& = {} );
			void record( const Graphic& graphic, VkCommandBuffer, size_t = 0, size_t = 0, size_t = 0 ) const;
			void record( const Graphic& graphic, const GraphicDescriptor& descriptor, VkCommandBuffer, size_t = 0, size_t = 0, size_t = 0 ) const;
			void destroy();
		};

		struct LIMEN_API Material {
			bool aliased = false;
			Device* device = NULL;

			limen::stl::vector<NamedTexture> textures; // (its shaders' bindings of those variables')
			limen::stl::vector<Shader> shaders;

			struct Metadata {
				ext::json::Value json;
				bool autoInitializeUniformBuffers = true;
				bool autoInitializeUniformUserdatas = false;
				limen::stl::unordered_map<limen::stl::string, size_t> shaders;
				limen::stl::unordered_map<limen::stl::string, size_t> hashes;
			} metadata;

			void initialize( Device& device );
			void destroy();

			void attachShader( const limen::stl::string&, VkShaderStageFlagBits, const limen::stl::string& pipeline = "" );
			// an image for its shaders' bindings of the variable (another: its array's next)
			Texture2D& addTexture( const limen::stl::string& variable );
			void initializeShaders( const limen::stl::vector<std::pair<limen::stl::string, VkShaderStageFlagBits>>&, const limen::stl::string& pipeline = "" );

			bool hasShader( const limen::stl::string& type, const limen::stl::string& pipeline = "" ) const;
			Shader& getShader( const limen::stl::string& type, const limen::stl::string& pipeline = "" );
			const Shader& getShader( const limen::stl::string& type, const limen::stl::string& pipeline = "" ) const;

			limen::stl::vector<const Shader*> getShaders( const limen::stl::string& = "" ) const;
			void getShaders( const limen::stl::string&, limen::stl::vector<const Shader*>& out ) const;

			bool validate();
		};

		struct LIMEN_API Graphic : public Buffers {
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
			
			limen::stl::unordered_map<GraphicDescriptor, Pipeline> pipelines;
			limen::stl::unordered_map<GraphicDescriptor, DescriptorSets> descriptorSets;

			struct {
				limen::stl::unordered_map<limen::stl::string, size_t> buffers;
			} metadata;

			struct {
				limen::stl::vector<ext::vulkan::AccelerationStructure> bottoms;
				limen::stl::vector<ext::vulkan::AccelerationStructure> tops;

				// BLASes that follow what moves (skinned, built to be refit) and what each is refit from, in order of `bottoms`
				struct Refit {
					VkAccelerationStructureGeometryKHR geometry{};
					VkAccelerationStructureBuildRangeInfoKHR range{};
				};
				limen::stl::vector<Refit> refits;

				// TLAS has room for `capacity` instances, built from the first `instances` each frame
				size_t capacity = 0;
				uint32_t instances = 0;
			} accelerationStructures;

			~Graphic();
			void initialize( const limen::stl::string& = "" );
			void initialize( const GraphicDescriptor& );
			void update();
			void update( const GraphicDescriptor& );
			void destroy();

			// raster
			void initializeMesh( limen::Mesh& mesh, bool buffer = true );
			// its mesh's buffers written again (true: one was made bigger, its draws are to be recorded again); `writes`: what fits added to them instead,
			// for ext::vulkan::updateBuffers to write with others in one copy
			bool updateMesh( limen::Mesh& mesh, limen::stl::vector<ext::vulkan::BufferWrite>* writes = NULL );
			// raytrace; skinned: `copies` of the skinned vertices one after another (an object's each), a BLAS of each draw for each, draw-major
			void generateBottomAccelerationStructures( size_t copies = 1 );
			// the scene's one TLAS, created empty with room for `capacity` so readers always have one and grown when needed
			void initializeTopAccelerationStructure( size_t capacity );
			void updateTopAccelerationStructure( const limen::stl::vector<ext::vulkan::Graphic*>&, const limen::stl::vector<pod::Instance>&, const limen::stl::vector<pod::Matrix4f>&, const limen::stl::vector<int32_t>& notOpaque );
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
			size_t updateDescriptorSets( const limen::stl::string& pipeline, const limen::stl::vector<Shader::Metadata::Definition>& filter = {} );
			// rewrite every set of every pipeline from what the graphic holds now, returns how many
			size_t updateAllDescriptorSets();
			size_t releaseRenderMode( const limen::stl::string& name ); // (a render mode that is gone: its pipelines and sets dropped)
			
			void record( VkCommandBuffer commandBuffer, size_t pass = 0, size_t draw = 0, size_t offset = 0 ) const;
			void record( VkCommandBuffer commandBuffer, const GraphicDescriptor& descriptor, size_t pass = 0, size_t draw = 0, size_t offset = 0 ) const;

		};

		typedef limen::stl::unordered_map<limen::stl::string, Graphic> Graphics;
	}
}