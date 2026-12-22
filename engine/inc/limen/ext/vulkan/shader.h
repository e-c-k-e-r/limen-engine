#pragma once 	

#include <limen/ext/vulkan/device.h>
#include <limen/ext/vulkan/swapchain.h>
#include <limen/ext/vulkan/initializers.h>
#include <limen/ext/vulkan/texture.h>
#include <limen/utils/mesh/mesh.h>

#define IS_DYNAMIC(name) true
 // name.ends_with("_d")

namespace ext {
	namespace vulkan {
		typedef limen::Userdata userdata_t;

		ext::json::Value definitionToJson(/*const*/ ext::json::Value& definition );
		ext::vulkan::userdata_t jsonToUserdata( const ext::json::Value& payload, const ext::json::Value& definition );

		struct RenderMode;

		// an image a shader's binding is given, by the name of the variable it is for (another for the same variable: its array's next)
		struct NamedTexture {
			limen::stl::string variable = "";
			Texture2D texture;
		};
		// the attachment a variable is named after, when none is aliased for it: imageColor, samplerColor: `color`; samplerDepthResolved: `depth_resolved`
		limen::stl::string LIMEN_API attachmentOf( const limen::stl::string& variable );

		struct LIMEN_API Shader : public Buffers {
			bool aliased = false;

			Device* device = NULL;
			limen::stl::string filename = "";

			VkShaderModule module = VK_NULL_HANDLE;
			VkPipelineShaderStageCreateInfo descriptor = {};
			limen::stl::map<size_t, limen::stl::vector<VkDescriptorSetLayoutBinding>> descriptorSetLayoutBindings;
			limen::stl::vector<VkSpecializationMapEntry> specializationMapEntries;
			VkSpecializationInfo specializationInfo = {};

			struct Metadata {
				limen::Serializer json;
				
				limen::stl::string pipeline = "";
				limen::stl::string type = "";
				bool autoInitializeUniformBuffers = true;
				bool autoInitializeUniformUserdatas = false;

				struct Definition {
					limen::stl::string name = "";
					uint32_t index = 0;
					uint32_t set = 0;
					uint32_t binding = 0;
					uint32_t size = 0;
				//	 int32_t buffer = -1;
					ext::vulkan::enums::Image::viewType_t type{};
					// a uniform's: where each of its members is, to be written by name
					struct Member {
						limen::stl::string name = "";
						uint32_t offset = 0;
						uint32_t components = 1; // a vector's, a matrix's (its columns', each 16 bytes on)
						uint32_t count = 1; // an array's elements,
						uint32_t stride = 0; // this far apart
						char kind = 0; // 'f', 'i', 'u' (a struct's: 0, not written)
					};
					limen::stl::vector<Member> members;
					// the shader's variable (a uniform's name above is its block's): what a buffer binding is given by, the alias of that name
					limen::stl::string variable = "";
				};
				struct Definitions {
					// unused?
					typedef Metadata::Definition InOut;
					typedef Metadata::Definition Texture;
					typedef Metadata::Definition Uniform;
					typedef Metadata::Definition Storage;
					typedef Metadata::Definition AccelerationStructure;
					typedef Metadata::Definition PushConstant;

					struct SpecializationConstants {
						limen::stl::string name = "";
						uint32_t index = 0;
						limen::stl::string type = "";
						bool validate = false;
						union {
							int32_t i;
							uint32_t ui;
							float f;
						} value;
					};

					limen::stl::unordered_map<limen::stl::string, InOut> inputs;
					limen::stl::unordered_map<limen::stl::string, InOut> outputs;
					limen::stl::unordered_map<limen::stl::string, Texture> textures;
					limen::stl::unordered_map<limen::stl::string, Uniform> uniforms;
					limen::stl::unordered_map<limen::stl::string, Storage> storage;
					limen::stl::unordered_map<limen::stl::string, AccelerationStructure> accelerationStructure;
					limen::stl::unordered_map<limen::stl::string, PushConstant> pushConstants;
					limen::stl::unordered_map<limen::stl::string, SpecializationConstants> specializationConstants;

					pod::Vector3ui localSize{};
				} definitions;

				// to automatically grab attachments from the target renderMode
				struct AttachmentDescriptor {
					limen::stl::string name{};
					const ext::vulkan::RenderMode* renderMode{};
					VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
					VkFilter filter = VK_FILTER_NEAREST;
					limen::stl::string variable{}; // the shader's variable it is given to (none: the one named after it, see attachmentOf)
				};
				struct BufferDescriptor {
					limen::stl::string name{};
					ext::vulkan::Buffer fallback;
					const ext::vulkan::RenderMode* renderMode{};
					VkBufferUsageFlags flags{};
				};
				struct {
					limen::stl::vector<AttachmentDescriptor> attachments;
					limen::stl::vector<BufferDescriptor> buffers;
				} aliases;

				limen::stl::vector<uint32_t> dynamicRanges;
			} metadata;

			ext::vulkan::userdata_t specializationConstants;
			limen::stl::vector<ext::vulkan::userdata_t> pushConstants;
			limen::stl::vector<ext::vulkan::userdata_t> uniforms;

			// its own images (a bloom pass's mips), each for a variable
			limen::stl::vector<NamedTexture> textures;

		//	~Shader();
			void initialize( Device& device, const limen::stl::string&, VkShaderStageFlagBits );
			void destroy();
			bool validate();

			bool hasAttachment( const limen::stl::string& name );
			void aliasAttachment( const Metadata::AttachmentDescriptor& descriptor );
			void aliasAttachment( const limen::stl::string& name, const ext::vulkan::RenderMode* renderMode = NULL, VkImageLayout = VK_IMAGE_LAYOUT_UNDEFINED, VkFilter filter = VK_FILTER_NEAREST, const limen::stl::string& variable = "" );
			// an image of its own for the variable's binding (another: its array's next)
			Texture2D& addTexture( const limen::stl::string& variable );

			bool hasBuffer( const limen::stl::string& name );
			void aliasBuffer( const Metadata::BufferDescriptor& descriptor );
			void aliasBuffer( const ext::vulkan::Buffer& buffer );
			void aliasBuffer( const limen::stl::string& name, const ext::vulkan::Buffer& = {}, const ext::vulkan::RenderMode* renderMode = NULL, VkBufferUsageFlags = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT );

			bool hasUniform( const limen::stl::string& name ) const;

			Buffer& getUniformBuffer( const limen::stl::string& name );
			const Buffer& getUniformBuffer( const limen::stl::string& name ) const;

			ext::vulkan::userdata_t& getUniform( const limen::stl::string& name );
			const ext::vulkan::userdata_t& getUniform( const limen::stl::string& name ) const ;
			
			bool updateUniform( const limen::stl::string& name, const void*, size_t ) const;
			inline bool updateUniform( const limen::stl::string& name ) const {
				if ( !hasUniform(name) ) return false;
				return updateUniform(name, getUniform(name));
			}
			inline bool updateUniform( const limen::stl::string& name, const ext::vulkan::userdata_t& userdata ) const {
				return updateUniform(name, (const void*) userdata, userdata.size() );
			}

			bool hasStorage( const limen::stl::string& name ) const;
			bool hasTexture( const limen::stl::string& name ) const;

			Buffer& getStorageBuffer( const limen::stl::string& name );
			const Buffer& getStorageBuffer( const limen::stl::string& name ) const;
			
			bool updateStorage( const limen::stl::string& name, const void*, size_t ) const;
			inline bool updateStorage( const limen::stl::string& name, const ext::vulkan::userdata_t& userdata ) const {
				return updateStorage(name, (const void*) userdata, userdata.size() );
			}

			void setSpecializationConstants( const limen::stl::unordered_map<limen::stl::string, uint32_t>& values );
			void setDescriptorCounts( const limen::stl::unordered_map<limen::stl::string, uint32_t>& values );

			Metadata::Definition getDefinition( const limen::stl::string& );

		/*
			limen::Serializer getUniformJson( const limen::stl::string& name, bool cache = true );
			bool updateUniform( const limen::stl::string& name, const ext::json::Value& payload );
			ext::vulkan::userdata_t getUniformUserdata( const limen::stl::string& name, const ext::json::Value& payload );

			limen::Serializer getStorageJson( const limen::stl::string& name, bool cache = true );
			ext::vulkan::userdata_t getStorageUserdata( const limen::stl::string& name, const ext::json::Value& payload );
		*/
		};
	}
}