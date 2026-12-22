#if LIMEN_USE_VULKAN

#include <limen/ext/vulkan/graphic.h>
#include <limen/engine/scene/settings.h>
#include <limen/ext/vulkan/sharedsets.h>
#include <limen/ext/vulkan/shader.h>
#include <limen/ext/vulkan/initializers.h>
#include <limen/ext/vulkan/vulkan.h>
#include <limen/ext/openvr/openvr.h>
#include <limen/utils/memory/memcpy.h>
#include <limen/engine/ext.h>
#include <cctype>

#include <spirv_cross/spirv_cross.hpp>
#include <spirv_cross/spirv_glsl.hpp>
#include <fstream>
#include <regex>
#include <cstring>

#define VK_DEBUG_VALIDATION_MESSAGE(...)\
	//VK_VALIDATION_MESSAGE(__VA_ARGS__);

namespace {
	// slang appends the layout to block names (UBO -> UBO_std140), strip it
	limen::stl::string normalizeResourceName( const limen::stl::string& name ) {
		static const char* suffixes[] = { "_std140", "_std430", "_scalar" };
		for ( auto* suffix : suffixes ) {
			size_t length = strlen(suffix);
			if ( name.size() > length && name.compare( name.size() - length, length, suffix ) == 0 ) return name.substr( 0, name.size() - length );
		}
		return name;
	}
}

#define LIMEN_SHADER_PARSE_AS_JSON 0
#if LIMEN_SHADER_PARSE_AS_JSON
ext::json::Value ext::vulkan::definitionToJson(/*const*/ ext::json::Value& definition ) {
	ext::json::Value member;
	// is object
	if ( !ext::json::isNull(definition["members"]) ) {
		ext::json::forEach(definition["members"], [&](/*const*/ ext::json::Value& value){
			limen::stl::string key = limen::string::split(value["name"].as<limen::stl::string>(), " ").back();
			member[key] = ext::vulkan::definitionToJson(value);
		});
	// is primitive
	} else if ( !ext::json::isNull(definition["value"]) ) {
		// is array of structs
		if ( definition["struct"].as<bool>() ) {
			ext::json::forEach(definition["value"], [&](/*const*/ ext::json::Value& value){
				ext::json::Value parsed;
				parsed["name"] = definition["name"];
				parsed["size"] = definition["size"];
				parsed["struct"] = definition["struct"];
				parsed["members"] = value;
				parsed = ext::vulkan::definitionToJson(parsed);
				member.emplace_back(parsed);
			});
		} else {
			member = definition["value"];
		}
	}
	return member;
}
ext::vulkan::userdata_t ext::vulkan::jsonToUserdata( const ext::json::Value& payload, const ext::json::Value& definition ) {
	size_t bufferLen = definition["size"].as<size_t>();
	
	ext::vulkan::userdata_t userdata;
	userdata.create(bufferLen);

	uint8_t* byteBuffer = (uint8_t*) (void*) userdata;
	uint8_t* byteBufferStart = byteBuffer;
	uint8_t* byteBufferEnd = byteBuffer + bufferLen;

#if LIMEN_JSON_NLOHMANN_ORDERED
	// JSON is ordered, we can just push directly
#define LIMEN_SHADER_TRACK_NAMES 0
#if LIMEN_SHADER_TRACK_NAMES
	limen::stl::vector<limen::stl::string> variableName;	
#endif
	std::function<void(const ext::json::Value&)> parse = [&]( const ext::json::Value& value ){
		// is array or object
	#if LIMEN_SHADER_TRACK_NAMES
		if ( ext::json::isObject(value) ) {
			ext::json::forEach(value, [&]( const limen::stl::string& name, const ext::json::Value& member ){
			#if LIMEN_SHADER_TRACK_NAMES
				variableName.emplace_back(name);
			#endif
				parse(member);
			});
			#if LIMEN_SHADER_TRACK_NAMES
				if ( !variableName.empty() ) variableName.pop_back();
			#endif
			return;
		}
		if ( ext::json::isArray(value) ) {
			ext::json::forEach(value, [&]( size_t i, const ext::json::Value& element ){
				variableName.emplace_back(FMT_FORMAT("[{}]", i));
				parse(element);
			});
			#if LIMEN_SHADER_TRACK_NAMES
				if ( !variableName.empty() ) variableName.pop_back();
			#endif
			return;
		}
	#else
		if ( ext::json::isArray(value) || ext::json::isObject(value) ) {
			ext::json::forEach(value, parse);
			return;
		}
	#endif
	#if LIMEN_SHADER_TRACK_NAMES
		limen::stl::string path = limen::string::join(variableName, ".");
		path = limen::string::replace( path, ".[", "[" );
		//VK_VALIDATION_MESSAGE("[" << (byteBuffer - byteBufferStart) << " / "<< (byteBufferEnd - byteBuffer) <<"]\tInserting: " << path << " = " << value.dump());
	#endif
		// is strictly an int
		if ( value.is<int>(true) ) {
			size_t size = sizeof(int32_t);
			auto get = value.as<int32_t>();
			limen::stl::memcpy( byteBuffer, &get, size );
			byteBuffer += size;
		// is strictly an unsigned int
		} else if ( value.is<size_t>(true) ) {
			size_t size = sizeof(uint32_t);
			auto get = value.as<uint32_t>();
			limen::stl::memcpy( byteBuffer, &get, size );
			byteBuffer += size;
		// is strictly a float
		} else if ( value.is<float>(true) ) {
			size_t size = sizeof(float);
			auto get = value.as<float>();
			limen::stl::memcpy( byteBuffer, &get, size );
			byteBuffer += size;
		}
	#if LIMEN_SHADER_TRACK_NAMES
		if ( !variableName.empty() ) variableName.pop_back();
	#endif
	};
#if LIMEN_SHADER_TRACK_NAMES
	//VK_VALIDATION_MESSAGE("Updating {} in {}", name, filename);
//	VK_VALIDATION_MESSAGE("Iterator: " << (void*) byteBuffer << "\t" << (void*) byteBufferEnd << "\t" << (byteBufferEnd - byteBuffer));
#endif
	parse(payload);
#if LIMEN_SHADER_TRACK_NAMES
//	VK_VALIDATION_MESSAGE("Iterator: " << (void*) byteBuffer << "\t" << (void*) byteBufferEnd << "\t" << (byteBufferEnd - byteBuffer));
#endif
#else
	auto pushValue = [&]( const limen::stl::string& primitive, const ext::json::Value& input ){
		if ( primitive == "bool" ) {
			size_t size = sizeof(bool); // v["size"].as<size_t>();
			if ( byteBufferEnd < byteBuffer + size ) return false; // overflow
			auto get = input.as<bool>();
			limen::stl::memcpy( byteBuffer, &get, size );
			byteBuffer += size;
		} else if ( primitive == "int8_t" ) {
			size_t size = sizeof(int8_t); // v["size"].as<size_t>();
			if ( byteBufferEnd < byteBuffer + size ) return false; // overflow
	
		//	auto get = input.as<int8_t>();
		//	limen::stl::memcpy( byteBuffer, &get, size );
			byteBuffer += size;
		} else if ( primitive == "uint8_t" ) {
			size_t size = sizeof(uint8_t); // v["size"].as<size_t>();
			if ( byteBufferEnd < byteBuffer + size ) return false; // overflow
		//	auto get = input.as<uint8_t>();
		//	limen::stl::memcpy( byteBuffer, &get, size );
			byteBuffer += size;
		} else if ( primitive == "int16_t" ) {
			size_t size = sizeof(int16_t); // v["size"].as<size_t>();
			if ( byteBufferEnd < byteBuffer + size ) return false; // overflow
		//	auto get = input.as<int16_t>();
		//	limen::stl::memcpy( byteBuffer, &get, size );
			byteBuffer += size;
		} else if ( primitive == "uint16_t" ) {
			size_t size = sizeof(uint16_t); // v["size"].as<size_t>();
			if ( byteBufferEnd < byteBuffer + size ) return false; // overflow
		//	auto get = input.as<uint16_t>();
		//	limen::stl::memcpy( byteBuffer, &get, size );
			byteBuffer += size;
		} else if ( primitive == "int32_t" ) {
			size_t size = sizeof(int32_t); // v["size"].as<size_t>();
			if ( byteBufferEnd < byteBuffer + size ) return false; // overflow
			auto get = input.as<int32_t>();
			limen::stl::memcpy( byteBuffer, &get, size );
			byteBuffer += size;
		} else if ( primitive == "uint32_t" ) {
			size_t size = sizeof(uint32_t); // v["size"].as<size_t>();
			if ( byteBufferEnd < byteBuffer + size ) return false; // overflow
			auto get = input.as<int32_t>();
			limen::stl::memcpy( byteBuffer, &get, size );
			byteBuffer += size;
		} else if ( primitive == "int64_t" ) {
			size_t size = sizeof(int64_t); // v["size"].as<size_t>();
			if ( byteBufferEnd < byteBuffer + size ) return false; // overflow
			auto get = input.as<uint64_t>();
			limen::stl::memcpy( byteBuffer, &get, size );
			byteBuffer += size;
		} else if ( primitive == "uint64_t" ) {
			size_t size = sizeof(uint64_t); // v["size"].as<size_t>();
			if ( byteBufferEnd < byteBuffer + size ) return false; // overflow
			auto get = input.as<uint64_t>();
			limen::stl::memcpy( byteBuffer, &get, size );
			byteBuffer += size;
		} else if ( primitive == "half" ) {
			size_t size = sizeof(float); // v["size"].as<size_t>();
			if ( byteBufferEnd < byteBuffer + size ) return false; // overflow
		//	auto get = input.as<float>();
		//	limen::stl::memcpy( byteBuffer, &get, size );
			byteBuffer += size;
		} else if ( primitive == "float" ) {
			size_t size = sizeof(float); // v["size"].as<size_t>();
			if ( byteBufferEnd < byteBuffer + size ) return false; // overflow
			auto get = input.as<float>();
			limen::stl::memcpy( byteBuffer, &get, size );
			byteBuffer += size;
		} else if ( primitive == "double" ) {
			auto get = input.as<double>();
			size_t size = sizeof(double); // v["size"].as<size_t>();
			if ( byteBufferEnd < byteBuffer + size ) return false; // overflow
			limen::stl::memcpy( byteBuffer, &get, size );
			byteBuffer += size;
		}
		return true;
	};
	#define LIMEN_SHADER_TRACK_NAMES 0
	#if LIMEN_SHADER_TRACK_NAMES
		bool SKIP_ADD = false;
		limen::stl::vector<limen::stl::string> variableName;
	#endif
	std::function<void(const ext::json::Value&, const ext::json::Value&)> parseDefinition = [&](const ext::json::Value& input, const ext::json::Value& definition ){
	#if LIMEN_SHADER_TRACK_NAMES
		if ( SKIP_ADD ) {
			SKIP_ADD = false;
		} else {
			auto split = limen::string::split(definition["name"].as<limen::stl::string>(), " ");
			limen::stl::string type = split.front();
			limen::stl::string name = split.back();
			variableName.emplace_back(name);
		}
	#endif
		// is object
		if ( !ext::json::isNull(definition["members"]) ) {
			ext::json::forEach(definition["members"], [&](const ext::json::Value& member){
				limen::stl::string key = limen::string::split(member["name"].as<limen::stl::string>(), " ").back();
				parseDefinition(input[key], member);
			});
		// is array or primitive
		} else if ( !ext::json::isNull(definition["value"]) ) {
			// is object
			auto split = limen::string::split(definition["name"].as<limen::stl::string>(), " ");
			limen::stl::string type = split.front();
			limen::stl::string name = split.back();
			std::regex regex("^(?:(.+?)\\<)?(.+?)(?:\\>)?(?:\\[(\\d+)\\])?$");
			std::smatch match;
			if ( !std::regex_search( type, match, regex ) ) {
				LIMEN_MSG_ERROR("Ill formatted typename: {}", definition["name"].as<limen::stl::string>());
				return;
			}
			limen::stl::string vectorMatrix = match[1].str();
			limen::stl::string primitive = match[2].str();
			limen::stl::string arraySize = match[3].str();	
			if ( ext::json::isObject(input) ) {
				ext::json::Value cloned;
				cloned["name"] = definition["name"];
				cloned["size"] = definition["size"].as<size_t>() / definition["value"].size();
				cloned["members"] = definition["value"][0];
				parseDefinition( input, cloned );
			}
			// is array
			else if ( ext::json::isArray(input) ) {
				ext::json::forEach( input, [&]( size_t i, const ext::json::Value& value){
				#if LIMEN_SHADER_TRACK_NAMES
					variableName.emplace_back(FMT_FORMAT("[{}]", i));
					SKIP_ADD = true;
				#endif
					parseDefinition(input[i], definition);
				});
			}
			// is primitive
			else {
			#if LIMEN_SHADER_TRACK_NAMES
				limen::stl::string path = limen::string::join(variableName, ".");
				path = limen::string::replace( path, ".[", "[" );
				//VK_VALIDATION_MESSAGE("[" << (byteBuffer - byteBufferStart) << " / "<< (byteBufferEnd - byteBuffer) <<"]\tInserting: " << path << " = (" << primitive << ") " << input.dump());
			#endif
				pushValue( primitive, input );
			}
		}
	#if LIMEN_SHADER_TRACK_NAMES
		if ( !variableName.empty() ) variableName.pop_back();
	#endif
	};
	auto& definitions = metadata.json["definitions"]["uniforms"][name];
#if LIMEN_SHADER_TRACK_NAMES
	//VK_VALIDATION_MESSAGE("Updating " << name << " in " << filename);
	//VK_VALIDATION_MESSAGE("Iterator: " << (void*) byteBuffer << "\t" << (void*) byteBufferEnd << "\t" << (byteBufferEnd - byteBuffer));
#endif
	parseDefinition(payload, definitions);
#if LIMEN_SHADER_TRACK_NAMES
	//VK_VALIDATION_MESSAGE("Iterator: " << (void*) byteBuffer << "\t" << (void*) byteBufferEnd << "\t" << (byteBufferEnd - byteBuffer));
#endif
#endif
	return userdata;
}
#endif
void ext::vulkan::Shader::initialize( ext::vulkan::Device& device, const limen::stl::string& filename, VkShaderStageFlagBits stage ) {
	struct LoadLog {
		const limen::stl::string& name;
		bool big = false;
		std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
		~LoadLog() { if ( big ) LIMEN_MSG_DEBUG_IN(Render, "Loaded shader {} in {} ms", name, std::chrono::duration_cast<std::chrono::milliseconds>( std::chrono::steady_clock::now() - started ).count()); }
	} loadLog{ filename };
	this->device = &device;
	ext::vulkan::Buffers::initialize( device );
	
	limen::stl::string spirv;
	limen::io::readAsString( spirv, this->filename = filename );
	if ( spirv.empty() ) LIMEN_EXCEPTION("Error: Could not open shader file: {}", filename);
	LIMEN_ASSERT(spirv.size() > 0);
	if ( ( loadLog.big = spirv.size() > 128 * 1024 ) ) LIMEN_MSG_DEBUG_IN(Render, "Loading shader {} ({} KiB)", filename, spirv.size() / 1024);
	
	{
	
		VkShaderModuleCreateInfo moduleCreateInfo = {};
		moduleCreateInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
		moduleCreateInfo.codeSize = spirv.size();
		moduleCreateInfo.pCode = (uint32_t*) spirv.data();

		VK_CHECK_RESULT(vkCreateShaderModule(device, &moduleCreateInfo, NULL, &module));
		VK_REGISTER_HANDLE( module );
		//LIMEN_MSG_DEBUG("Shader: {}", filename);
	}
	
	{
		descriptor.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
		descriptor.stage = stage;
		descriptor.module = module;
		descriptor.pName = "main";

		assert(descriptor.module != VK_NULL_HANDLE);
	}
	// set up metadata
	{
		metadata.json["filename"] = filename;
		metadata.type = "";
	}
	// do reflection
	{
		spirv_cross::Compiler comp( (uint32_t*) &spirv[0], spirv.size() / 4 );
		spirv_cross::ShaderResources res = comp.get_shader_resources();

		for ( auto i = 0; i < 3; ++i ) 
			metadata.definitions.localSize[i] = comp.get_execution_mode_argument( spv::ExecutionModeLocalSize, i );

	#if LIMEN_SHADER_PARSE_AS_JSON
		std::function<ext::json::Value(spirv_cross::TypeID)> parseMembers = [&]( spirv_cross::TypeID type_id ) {
			auto parseMember = [&]( auto type_id ){
				limen::Serializer payload;
				
				auto type = comp.get_type(type_id);

				limen::stl::string name = "";
				size_t size = 1;
				ext::json::Value value;
				switch ( type.basetype ) {
					case spirv_cross::SPIRType::BaseType::Boolean: 		name = "bool"; 		size = sizeof(bool); 		value = (bool) 0; 		break;
					case spirv_cross::SPIRType::BaseType::SByte: 		name = "int8_t"; 	size = sizeof(int8_t); 		value = (int8_t) 0; 	break;
					case spirv_cross::SPIRType::BaseType::UByte: 		name = "uint8_t"; 	size = sizeof(uint8_t); 	value = (uint8_t) 0; 	break;
					case spirv_cross::SPIRType::BaseType::Short: 		name = "int16_t"; 	size = sizeof(int16_t); 	value = (int16_t) 0; 	break;
					case spirv_cross::SPIRType::BaseType::UShort: 		name = "uint16_t";	size = sizeof(uint16_t); 	value = (uint16_t) 0; 	break;
					case spirv_cross::SPIRType::BaseType::Int: 			name = "int32_t"; 	size = sizeof(int32_t); 	value = (int32_t) 0; 	break;
					case spirv_cross::SPIRType::BaseType::UInt: 		name = "uint32_t";	size = sizeof(uint32_t); 	value = (uint32_t) 0; 	break;
					case spirv_cross::SPIRType::BaseType::Int64: 		name = "int64_t"; 	size = sizeof(int64_t); 	value = (int64_t) 0; 	break;
					case spirv_cross::SPIRType::BaseType::UInt64: 		name = "uint64_t";	size = sizeof(uint64_t); 	value = (uint64_t) 0; 	break;
					case spirv_cross::SPIRType::BaseType::Half: 		name = "half"; 		size = sizeof(float)/2; 	value = (float) 0; 		break;
					case spirv_cross::SPIRType::BaseType::Float: 		name = "float"; 	size = sizeof(float); 		value = (float) 0; 		break;
					case spirv_cross::SPIRType::BaseType::Double: 		name = "double"; 	size = sizeof(double); 		value = (double) 0; 		break;
					case spirv_cross::SPIRType::BaseType::Image: 		name = "image2D"; 	break;
					case spirv_cross::SPIRType::BaseType::SampledImage: name = "sampler2D"; break;
					case spirv_cross::SPIRType::BaseType::Sampler: 		name = "sampler"; 	break;
					default:
						name = comp.get_name(type_id);
						size = comp.get_declared_struct_size(type);
					break;
				}
				if ( name == "" ) name = comp.get_name(type.type_alias);
				if ( name == "" ) name = comp.get_name(type.type_alias);
				if ( name == "" ) name = comp.get_name(type.parent_type);
				if ( name == "" ) name = comp.get_fallback_name(type_id);
				if ( type.vecsize > 1 ) {
					if ( type.columns > 1 ) name = FMT_FORMAT( "Matrix{}x{}<{}>", type.vecsize, type.columns, name );
					else name = FMT_FORMAT("Vector{}<{}>", type.vecsize, name )
				}
				{
					ext::json::Value source = value;
					value = ext::json::array();
					for ( size_t i = 0; i < type.vecsize * type.columns; ++i ) {
						value.emplace_back(source);
					}
					size *= type.columns * type.vecsize;
				}
				for ( auto arraySize : type.array ) {
					if ( arraySize > 1 ) {
						ext::json::Value source = value;
						value = ext::json::array();
						for ( size_t i = 0; i < arraySize; ++i ) {
							value.emplace_back(source);
						}
						name += FMT_FORMAT("[{}]", arraySize);
						size *= arraySize;
					}
				}
				if ( ext::json::isArray(value) && value.size() == 1 ) {
					value = value[0];
				}
				payload["name"] = name;
				payload["size"] = size;
				payload["value"] = value;
				return payload;
			};
			limen::Serializer payload = ext::json::array();
			const auto& type = comp.get_type(type_id);
			if ( type.member_types.empty() ) {
				payload = parseMember( type_id );
			} else for ( auto& member_type_id : type.member_types ) {
				const auto& member_type = comp.get_type(member_type_id);
				limen::stl::string name = comp.get_member_name(type.type_alias, payload.size());
				if ( name == "" ) name = comp.get_member_name(type.parent_type, payload.size());
				if ( name == "" ) name = comp.get_member_name(type_id, payload.size());
				
				auto& entry = payload.emplace_back();
				auto parsed = parseMember(member_type_id);
				limen::stl::string type_name = parsed["name"];
				entry["name"] = type_name + " " + name; 
				if ( member_type.basetype == spirv_cross::SPIRType::BaseType::Struct ) {
					entry["struct"] = true;
					auto parsed = parseMembers(member_type_id);
					if ( !member_type.array.empty() && member_type.array[0] > 1 ) {
						size_t size = comp.get_declared_struct_size(member_type);
						for ( auto arraySize : member_type.array ) {
							ext::json::Value source = parsed;
							parsed = ext::json::array();
							for ( size_t i = 0; i < arraySize; ++i ) {
								parsed.emplace_back(source);
							}
							size = size * arraySize;
						}
						entry["size"] = size;
						entry["value"] = parsed;
					} else {
						entry["size"] = comp.get_declared_struct_size(member_type);
						entry["members"] = parsed;
					}
				} else {
					entry["size"] = parsed["size"];
					entry["value"] = parsed["value"];
				}
			}
			return payload;
		};
	#endif
		// (false: a shared set's buffer, its owner's: not one of the shader's own, which are counted in their order without it)
		auto parseResource = [&]( const spirv_cross::Resource& resource, VkDescriptorType descriptorType, size_t index ) -> bool {
			const auto& type = comp.get_type(resource.type_id);
			const auto& base_type = comp.get_type(resource.base_type_id);
			const auto set = comp.get_decoration(resource.id, spv::DecorationDescriptorSet);
			const auto binding = comp.get_decoration(resource.id, spv::DecorationBinding);
			const bool buffer = descriptorType == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER || descriptorType == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC || descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER || descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
			if ( buffer && ext::vulkan::isSharedSet( set ) ) {
				descriptorSetLayoutBindings[set].emplace_back( ext::vulkan::initializers::descriptorSetLayoutBinding( descriptorType, stage, binding, 1 ) );
				return false;
			}

			limen::stl::string name = normalizeResourceName( resource.name );
			if ( descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER && !comp.get_name( resource.id ).empty() ) name = comp.get_name( resource.id );
			const limen::stl::string variable = comp.get_name( resource.id ).empty() ? name : comp.get_name( resource.id );
			size_t arraySize = 1;
			if ( !type.array.empty() ) {
				arraySize = type.array[0];
				// a runtime array has no length in the shader: it has `engine.scenes.textures.max` until `setDescriptorCounts` gives another
				if ( arraySize == 0 ) {
					const auto& max = limen::scene::settings.max;
					switch ( type.image.dim ) {
						case spv::Dim::DimCube: arraySize = max.texturesCube; break;
						case spv::Dim::Dim3D: arraySize = max.textures3D; break;
						default: arraySize = max.textures2D; break;
					}
				}
			}
			
			switch ( descriptorType ) {
				case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
				case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
				case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE: {
					limen::stl::string tname = "";
					ext::vulkan::enums::Image::viewType_t etype{};
					switch ( type.image.dim ) {
						case spv::Dim::Dim1D: tname = "1D"; etype = ext::vulkan::enums::Image::VIEW_TYPE_1D; break;
						case spv::Dim::Dim2D: tname = "2D"; etype = ext::vulkan::enums::Image::VIEW_TYPE_2D; break;
						case spv::Dim::Dim3D: tname = "3D"; etype = ext::vulkan::enums::Image::VIEW_TYPE_3D; break;
						case spv::Dim::DimCube: tname = "Cube"; etype = ext::vulkan::enums::Image::VIEW_TYPE_CUBE; break;
						case spv::Dim::DimRect: tname = "Rect"; break;
						case spv::Dim::DimBuffer: tname = "Buffer"; break;
						case spv::Dim::DimSubpassData: tname = "SubpassData"; break;
					}
					limen::stl::string key = FMT_FORMAT("{}", binding);
				#if LIMEN_SHADER_PARSE_AS_JSON
					metadata.json["definitions"]["textures"][key]["name"] = name;
					metadata.json["definitions"]["textures"][key]["index"] = index;
					metadata.json["definitions"]["textures"][key]["set"] = set;
					metadata.json["definitions"]["textures"][key]["binding"] = binding;
					metadata.json["definitions"]["textures"][key]["size"] = arraySize;
					metadata.json["definitions"]["textures"][key]["type"] = tname;
				#endif

					metadata.definitions.textures[name] = Shader::Metadata::Definition/*::Texture*/{
						.name = name,
						.index = index,
						.set = set,
						.binding = binding,
						.size = arraySize,
						.type = etype,
						.variable = variable,
					};
				} break;
				// (a sampler is given the sampler of the image of its name; an input reads the subpass's input of its index)
				case VK_DESCRIPTOR_TYPE_SAMPLER:
				case VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT: {
					metadata.definitions.textures[name] = Shader::Metadata::Definition{
						.name = name,
						.index = descriptorType == VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT ? comp.get_decoration( resource.id, spv::DecorationInputAttachmentIndex ) : (uint32_t) index,
						.set = set,
						.binding = binding,
						.size = arraySize,
						.variable = variable,
					};
				} break;
				case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
				case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC: {
					size_t bufferSize = comp.get_declared_struct_size(base_type);
					if ( bufferSize <= 0 ) break;
					if ( bufferSize > device.properties.limits.maxUniformBufferRange ) {
						VK_DEBUG_VALIDATION_MESSAGE("Invalid uniform buffer length of {} for shader {}", bufferSize, filename);
						bufferSize = device.properties.limits.maxUniformBufferRange;
					}

					bufferSize = ALIGNED_SIZE( bufferSize, device.properties.limits.minUniformBufferOffsetAlignment );

					{
						VK_DEBUG_VALIDATION_MESSAGE("Uniform size of {} for shader {}", bufferSize, filename);
					//	auto& uniform = uniforms.emplace_back();
					//	uniform.create( bufferSize );
					}
					// generate definition to JSON
				#if LIMEN_SHADER_PARSE_AS_JSON
					{
						metadata.json["definitions"]["uniforms"][name]["name"] = name;
						metadata.json["definitions"]["uniforms"][name]["index"] = index;
						metadata.json["definitions"]["uniforms"][name]["set"] = set;
						metadata.json["definitions"]["uniforms"][name]["binding"] = binding;
						metadata.json["definitions"]["uniforms"][name]["size"] = bufferSize;
						metadata.json["definitions"]["uniforms"][name]["members"] = parseMembers(resource.type_id);
					}
				#endif
					// generate definition to unordered_map
					metadata.definitions.uniforms[name] = Shader::Metadata::Definition/*::Uniform*/{
						.name = name,
						.index = index,
						.set = set,
						.binding = binding,
						.size = bufferSize,
						.variable = variable,
					};
					auto& members = metadata.definitions.uniforms[name].members;
					for ( uint32_t i = 0; i < base_type.member_types.size(); ++i ) {
						auto& m = members.emplace_back();
						m.name = comp.get_member_name( resource.base_type_id, i );
						m.offset = comp.type_struct_member_offset( base_type, i );
						// (Slang puts an array in a struct of it alone)
						const spirv_cross::SPIRType* parent = &base_type;
						uint32_t index = i;
						while ( comp.get_type( parent->member_types[index] ).basetype == spirv_cross::SPIRType::BaseType::Struct && comp.get_type( parent->member_types[index] ).member_types.size() == 1 && comp.get_type( parent->member_types[index] ).array.empty() ) {
							parent = &comp.get_type( parent->member_types[index] );
							index = 0;
							m.offset += comp.type_struct_member_offset( *parent, 0 );
						}
						const auto& member = comp.get_type( parent->member_types[index] );
						m.components = member.vecsize * member.columns;
						if ( !member.array.empty() ) {
							m.count = member.array[0];
							m.stride = comp.type_struct_member_array_stride( *parent, index );
						}
						switch ( member.basetype ) {
							case spirv_cross::SPIRType::BaseType::Float: m.kind = 'f'; break;
							case spirv_cross::SPIRType::BaseType::Int: m.kind = 'i'; break;
							case spirv_cross::SPIRType::BaseType::UInt: case spirv_cross::SPIRType::BaseType::Boolean: m.kind = 'u'; break;
							default: break;
						}
					}

					if ( VK_UBO_USE_N_BUFFERS && IS_DYNAMIC(name) ) {
						descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
						metadata.dynamicRanges.emplace_back( bufferSize );
					}
				} break;
				case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:
				case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC: {
					// generate definition to JSON
				#if LIMEN_SHADER_PARSE_AS_JSON
					{
						metadata.json["definitions"]["storage"][name]["name"] = name;
						metadata.json["definitions"]["storage"][name]["index"] = index;
						metadata.json["definitions"]["storage"][name]["set"] = set;
						metadata.json["definitions"]["storage"][name]["binding"] = binding;
					//	metadata.json["definitions"]["storage"][name]["size"] = bufferSize;
						metadata.json["definitions"]["storage"][name]["members"] = parseMembers(resource.type_id);
					}
				#endif
					metadata.definitions.storage[name] = Shader::Metadata::Definition/*::Storage*/{
						.name = name,
						.index = index,
						.set = set,
						.binding = binding,
						.variable = variable,
					};
				} break;
				case VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR: {
					// generate definition to JSON
				#if LIMEN_SHADER_PARSE_AS_JSON
					{
						metadata.json["definitions"]["accelerationStructure"][name]["name"] = name;
						metadata.json["definitions"]["accelerationStructure"][name]["index"] = index;
						metadata.json["definitions"]["accelerationStructure"][name]["set"] = set;
						metadata.json["definitions"]["accelerationStructure"][name]["binding"] = binding;
						metadata.json["definitions"]["accelerationStructure"][name]["members"] = parseMembers(resource.type_id);
					}
				#endif
					metadata.definitions.accelerationStructure[name] = Shader::Metadata::Definition/*::AccelerationStructure*/{
						.name = name,
						.index = index,
						.set = set,
						.binding = binding,
						.variable = variable,
					};
				} break;
			}
			descriptorSetLayoutBindings[set].emplace_back( ext::vulkan::initializers::descriptorSetLayoutBinding( descriptorType, stage, binding, arraySize ) );
			return true;
		};	

		//for ( const auto& resource : res.key ) {

		#define LOOP_RESOURCES( key, type ) for ( size_t i = 0, own = 0; i < res.key.size(); ++i ) {\
			const auto& resource = res.key[i];\
			VK_DEBUG_VALIDATION_MESSAGE("[{}] Found resource: {} with binding: {}", filename, #type, comp.get_decoration(resource.id, spv::DecorationBinding));\
			if ( parseResource( resource, type, own ) ) ++own;\
		}
		LOOP_RESOURCES( sampled_images, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER );
		LOOP_RESOURCES( separate_images, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE );
		LOOP_RESOURCES( storage_images, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE );
		LOOP_RESOURCES( separate_samplers, VK_DESCRIPTOR_TYPE_SAMPLER );
		LOOP_RESOURCES( subpass_inputs, VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT );
		LOOP_RESOURCES( uniform_buffers, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER );
		LOOP_RESOURCES( storage_buffers, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER );
		LOOP_RESOURCES( acceleration_structures, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR );
		#undef LOOP_RESOURCES
	
		{
			uniforms.reserve( metadata.definitions.uniforms.size() );
			limen::stl::vector<limen::stl::string> remap( metadata.definitions.uniforms.size() );
			for ( auto pair : metadata.definitions.uniforms ) {
				remap[pair.second.index] = pair.second.name;
			}
			for ( auto& name : remap ) {
				auto& definition = metadata.definitions.uniforms[name];

				if ( metadata.autoInitializeUniformBuffers ) {
					initializeBuffer(
						NULL,
						definition.size,
						VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT
					);
				}
				if ( metadata.autoInitializeUniformUserdatas ) {
					auto& userdata = uniforms.emplace_back();
					userdata.create( definition.size, nullptr );
				}
			}
		}
	
		for ( auto i = 0; i < res.stage_inputs.size(); ++i ) {
			const auto& resource = res.stage_inputs[i];
			const auto& type = comp.get_type(resource.type_id);
			const auto& base_type = comp.get_type(resource.base_type_id);
			const size_t binding = comp.get_decoration(resource.id, spv::DecorationBinding);
			const limen::stl::string name = resource.name;
			size_t size = 0; // comp.get_declared_struct_size(type);
			// generate definition to JSON
		#if LIMEN_SHADER_PARSE_AS_JSON
			{
				metadata.json["definitions"]["inputs"][name]["name"] = name;
				metadata.json["definitions"]["inputs"][name]["index"] = i;
				metadata.json["definitions"]["inputs"][name]["binding"] = binding;
				metadata.json["definitions"]["inputs"][name]["size"] = size;
				metadata.json["definitions"]["inputs"][name]["members"] = parseMembers(resource.type_id);
			}
		#endif
			// generate definition to unordered_map
			{
				metadata.definitions.inputs[name] = Shader::Metadata::Definition/*::InOut*/{
					name,
					i,
					binding,
					size,
				};
			}
		}
		for ( auto i = 0; i < res.stage_outputs.size(); ++i ) {
			const auto& resource = res.stage_outputs[i];
			const auto& type = comp.get_type(resource.type_id);
			const auto& base_type = comp.get_type(resource.base_type_id);
			const size_t binding = comp.get_decoration(resource.id, spv::DecorationBinding);
			const limen::stl::string name = resource.name;
			size_t size = 0; // comp.get_declared_struct_size(type);
			// generate definition to JSON
		#if LIMEN_SHADER_PARSE_AS_JSON
			{
				metadata.json["definitions"]["outputs"][name]["name"] = name;
				metadata.json["definitions"]["outputs"][name]["index"] = i;
				metadata.json["definitions"]["outputs"][name]["binding"] = binding;
				metadata.json["definitions"]["outputs"][name]["size"] = size;
				metadata.json["definitions"]["outputs"][name]["members"] = parseMembers(resource.type_id);
			}
		#endif
			// generate definition to unordered_map
			{
				metadata.definitions.outputs[name] = Shader::Metadata::Definition/*::InOut*/{
					name,
					i,
					binding,
					size
				};
			}
		}
		for ( const auto& resource : res.push_constant_buffers ) {
			const auto& type = comp.get_type(resource.type_id);
			const auto& base_type = comp.get_type(resource.base_type_id);
			const size_t binding = comp.get_decoration(resource.id, spv::DecorationBinding);
			const limen::stl::string name = resource.name;
			size_t size = comp.get_declared_struct_size(type);
			if ( size <= 0 ) continue;
			// not a multiple of 4, for some reason
			if ( size % 4 != 0 ) {
				VK_DEBUG_VALIDATION_MESSAGE("Invalid push constant length of {} for shader {}, must be multiple of 4, correcting...", size, filename);
				size /= 4;
				++size; 
				size *= 4;
			}
			if ( size > device.properties.limits.maxPushConstantsSize ) {
				VK_DEBUG_VALIDATION_MESSAGE("Invalid push constant length of {} for shader {}", size, filename);
				//VK_DEBUG_VALIDATION_MESSAGE("Invalid push constant length of " << size << " for shader " << filename);
				size = device.properties.limits.maxPushConstantsSize;
			}
			VK_DEBUG_VALIDATION_MESSAGE("Push constant size of {} for shader {},", size, filename);
			{
				auto& pushConstant = pushConstants.emplace_back();
				pushConstant.create( size );
			}
			// generate definition to JSON
		#if LIMEN_SHADER_PARSE_AS_JSON
			{
				metadata.json["definitions"]["pushConstants"][name]["name"] = name;
				metadata.json["definitions"]["pushConstants"][name]["index"] = pushConstants.size() - 1;
				metadata.json["definitions"]["pushConstants"][name]["binding"] = binding;
				metadata.json["definitions"]["pushConstants"][name]["size"] = size;
				metadata.json["definitions"]["pushConstants"][name]["members"] = parseMembers(resource.type_id);
			}
		#endif
			// generate definition to unordered_map
			{
				metadata.definitions.pushConstants[name] = Shader::Metadata::Definition/*::PushConstant*/{
					name,
					pushConstants.size() - 1,
					binding,
					size
				};
			}
		}
		
		size_t specializationSize = 0;
		limen::stl::vector<VkSpecializationMapEntry> specializationRemap;
		specializationRemap.resize( comp.get_specialization_constants().size() );

		for ( const auto& constant : comp.get_specialization_constants() ) {
			const auto& value = comp.get_constant(constant.id);
			const auto& type = comp.get_type(value.constant_type);
			limen::stl::string name = comp.get_name (constant.id);
			size_t size = 4; //comp.get_declared_struct_size(type);

			auto& specializationMapEntry = specializationRemap[constant.constant_id];
			specializationMapEntry.constantID = constant.constant_id;
			specializationMapEntry.size = size;
			specializationMapEntry.offset = specializationSize;
			specializationSize += size;
		}
		if ( specializationSize > 0 ) {			
			specializationRemap.reserve( specializationRemap.size() );
			for ( auto& specializationMapEntry : specializationRemap ) {
				specializationMapEntries.emplace_back(specializationMapEntry);
			}
			specializationConstants.create( specializationSize );
			VK_DEBUG_VALIDATION_MESSAGE("Specialization constants size of {} for shader {}", specializationSize, filename);

			uint8_t* s = (uint8_t*) (void*) specializationConstants;
			size_t offset = 0;
		#if LIMEN_SHADER_PARSE_AS_JSON
			metadata.json["specializationConstants"] = ext::json::array();
		#endif
			for ( const auto& constant : comp.get_specialization_constants() ) {
				const auto& value = comp.get_constant(constant.id);
				const auto& type = comp.get_type(value.constant_type);
				limen::stl::string name = comp.get_name (constant.id);


				size_t size = 4;
				uint8_t buffer[size];
				memset( &buffer[0], 0, size );
				
				auto& definition = metadata.definitions.specializationConstants[name];
				definition.name = name;
				definition.index = offset / size;
			#if LIMEN_SHADER_PARSE_AS_JSON
				ext::json::Value member;
			#endif
				switch ( type.basetype ) {
					case spirv_cross::SPIRType::UInt: {
						auto v = value.scalar();
					#if LIMEN_SHADER_PARSE_AS_JSON
						member["type"] = "uint32_t";
						member["value"] = v;
						member["validate"] = true;
					#endif
						limen::stl::memcpy( &buffer[0], &v, sizeof(v) );

						definition.type = "uint32_t";
						definition.value.ui = v;
						definition.validate = true;
					} break;
					case spirv_cross::SPIRType::Int: {
						auto v = value.scalar_i32();
					#if LIMEN_SHADER_PARSE_AS_JSON
						member["type"] = "int32_t";
						member["value"] = v;
					#endif
						limen::stl::memcpy( &buffer[0], &v, sizeof(v) );

						definition.type = "int32_t";
						definition.value.i = v;
						definition.validate = false;
					} break;
					case spirv_cross::SPIRType::Float: {
						auto v = value.scalar_f32();
					#if LIMEN_SHADER_PARSE_AS_JSON
						member["type"] = "float";
						member["value"] = v;
					#endif
						limen::stl::memcpy( &buffer[0], &v, sizeof(v) );

						definition.type = "float";
						definition.value.f = v;
						definition.validate = false;
					} break;
					case spirv_cross::SPIRType::Boolean: {
						auto v = value.scalar()!=0;
					#if LIMEN_SHADER_PARSE_AS_JSON
						member["type"] = "bool";
						member["value"] = v;
					#endif
						limen::stl::memcpy( &buffer[0], &v, sizeof(v) );

						definition.type = "bool";
						definition.value.ui = v;
						definition.validate = false;
					} break;
					default: {
						VK_DEBUG_VALIDATION_MESSAGE("Unregistered specialization constant type at offset {} for shader {}", offset, filename );
					} break;
				}
			#if LIMEN_SHADER_PARSE_AS_JSON
				member["name"] = name;
				member["size"] = size;
				member["default"] = member["value"];
				metadata.json["specializationConstants"].emplace_back(member);
				//VK_DEBUG_VALIDATION_MESSAGE("Specialization constant: " << member["type"].as<limen::stl::string>() << " " << name << " = " << member["value"].dump() << "; at offset " << offset << " for shader " << filename );
			#endif

				limen::stl::memcpy( &s[offset], &buffer, size );
				offset += size;
			}
		}
		// set specialization info
		specializationInfo = {};
		specializationInfo.mapEntryCount = specializationMapEntries.size();
		specializationInfo.pMapEntries = specializationMapEntries.data();
		specializationInfo.dataSize = specializationConstants.size();
		specializationInfo.pData = (void*) specializationConstants;
		
		descriptor.pSpecializationInfo = &specializationInfo;
	/*
	*/
	//	LOOP_RESOURCES( stage_inputs, VkVertexInputAttributeDescription );
	//	LOOP_RESOURCES( stage_outputs, VkPipelineColorBlendAttachmentState );
	}

	// organize layouts
	for ( auto& [setIndex, bindings] : descriptorSetLayoutBindings ) {
		std::sort( bindings.begin(), bindings.end(), [&]( const VkDescriptorSetLayoutBinding& l, const VkDescriptorSetLayoutBinding& r ){
			return l.binding < r.binding;
		} );
	}
}

void ext::vulkan::Shader::destroy() {
	if ( !device ) return;

	ext::vulkan::Buffers::destroy();

	if ( module != VK_NULL_HANDLE ) {
		vkDestroyShaderModule( *device, module, nullptr );
		VK_UNREGISTER_HANDLE( module );
		module = VK_NULL_HANDLE;
		descriptor = {};
	}
//	for ( auto& userdata : uniforms ) userdata.destroy();
//	for ( auto& userdata : pushConstants ) userdata.destroy();
	uniforms.clear();
	pushConstants.clear();
}

bool ext::vulkan::Shader::validate() {
	// check if uniforms match buffer size
	bool valid = true;
	auto it = uniforms.begin();
	for ( auto& buffer : buffers ) {
		if ( !(buffer.usage & ext::vulkan::enums::Buffer::UNIFORM) ) continue;
		if ( it == uniforms.end() ) break;
		auto& uniform = *(it++);
		if ( uniform.data().len != buffer.allocationInfo.size ) {
			VK_DEBUG_VALIDATION_MESSAGE("Uniform size mismatch: Expected {}, got {}; fixing...", buffer.allocationInfo.size, uniform.data().len);
			uniform.destroy();
			uniform.create(buffer.allocationInfo.size);
			valid = false;
		}
	}
	return valid;
}

bool ext::vulkan::Shader::hasAttachment( const limen::stl::string& name ) {
	for ( auto& attachment : metadata.aliases.attachments ) {
		if ( attachment.name == name ) return true;
	}
	return false;
}
void ext::vulkan::Shader::aliasAttachment( const ext::vulkan::Shader::Metadata::AttachmentDescriptor& descriptor ) {
	metadata.aliases.attachments.emplace_back(descriptor);
}
void ext::vulkan::Shader::aliasAttachment( const limen::stl::string& name, const ext::vulkan::RenderMode* renderMode, VkImageLayout layout, VkFilter filter, const limen::stl::string& variable ) {
	return aliasAttachment({ name, renderMode, layout, filter, variable });
}
ext::vulkan::Texture2D& ext::vulkan::Shader::addTexture( const limen::stl::string& variable ) {
	return textures.emplace_back( NamedTexture{ variable } ).texture;
}
limen::stl::string ext::vulkan::attachmentOf( const limen::stl::string& variable ) {
	limen::stl::string name = variable;
	for ( const limen::stl::string prefix : { "image", "sampler" } ) if ( name.size() > prefix.size() && name.starts_with( prefix ) && std::isupper( (unsigned char) name[prefix.size()] ) ) { name = name.substr( prefix.size() ); break; }
	limen::stl::string out;
	for ( size_t i = 0; i < name.size(); ++i ) {
		const unsigned char c = name[i];
		if ( std::isupper( c ) ) { if ( i > 0 ) out += '_'; out += (char) std::tolower( c ); } else out += (char) c;
	}
	return out;
}

bool ext::vulkan::Shader::hasBuffer( const limen::stl::string& name ) {
	for ( auto& attachment : metadata.aliases.buffers ) {
		if ( attachment.name == name ) return true;
	}
	return false;
}
void ext::vulkan::Shader::aliasBuffer( const ext::vulkan::Shader::Metadata::BufferDescriptor& descriptor ) {
	metadata.aliases.buffers.emplace_back(descriptor);
}
// aliases by name
void ext::vulkan::Shader::aliasBuffer( const limen::stl::string& name, const ext::vulkan::Buffer& fallback, const ext::vulkan::RenderMode* renderMode, VkBufferUsageFlags flags ) {
	return aliasBuffer({ name, fallback.alias(), renderMode, flags });
}
// aliases directly
void ext::vulkan::Shader::aliasBuffer( const ext::vulkan::Buffer& buffer ) {
	return aliasBuffer({ "", buffer.alias(), NULL, buffer.usage });
}

bool ext::vulkan::Shader::hasUniform( const limen::stl::string& name ) const {
	return metadata.definitions.uniforms.count(name) > 0;
}
ext::vulkan::Buffer& ext::vulkan::Shader::getUniformBuffer( const limen::stl::string& name ) {
	LIMEN_ASSERT( hasUniform(name) );
	size_t uniformIndex = metadata.definitions.uniforms[name].index;
	for ( size_t bufferIndex = 0, uniformCounter = 0; bufferIndex < buffers.size(); ++bufferIndex ) {
		if ( !(buffers[bufferIndex].usage & ext::vulkan::enums::Buffer::UNIFORM) ) continue;
		if ( uniformCounter++ != uniformIndex ) continue;
		return buffers[bufferIndex];
	}
	LIMEN_EXCEPTION("buffer not found: {}", name);
}
const ext::vulkan::Buffer& ext::vulkan::Shader::getUniformBuffer( const limen::stl::string& name ) const {
	LIMEN_ASSERT( hasUniform(name) );
	size_t uniformIndex = metadata.definitions.uniforms.at(name).index;
	for ( size_t bufferIndex = 0, uniformCounter = 0; bufferIndex < buffers.size(); ++bufferIndex ) {
		if ( !(buffers.at(bufferIndex).usage & ext::vulkan::enums::Buffer::UNIFORM) ) continue;
		if ( uniformCounter++ != uniformIndex ) continue;
		return buffers.at(bufferIndex);
	}
	LIMEN_EXCEPTION("buffer not found: {}", name);
}
ext::vulkan::userdata_t& ext::vulkan::Shader::getUniform( const limen::stl::string& name ) {
	LIMEN_EXCEPTION("[DEPRECATED] {} {}", filename, name);
	LIMEN_ASSERT( hasUniform(name) );
	return uniforms[metadata.definitions.uniforms[name].index];
}
const ext::vulkan::userdata_t& ext::vulkan::Shader::getUniform( const limen::stl::string& name ) const {
	LIMEN_EXCEPTION("[DEPRECATED] {} {}", filename, name);
	LIMEN_ASSERT( hasUniform(name) );
	return uniforms.at(metadata.definitions.uniforms.at(name).index);
}
bool ext::vulkan::Shader::updateUniform( const limen::stl::string& name, const void* data, size_t size ) const {
	if ( !hasUniform(name) ) return false;
	updateBuffer( data, size, getUniformBuffer(name) );
	return true;
}
//
bool ext::vulkan::Shader::hasStorage( const limen::stl::string& name ) const {
	return metadata.definitions.storage.count(name) > 0;
}
bool ext::vulkan::Shader::hasTexture( const limen::stl::string& name ) const {
	return metadata.definitions.textures.count(name) > 0;
}
ext::vulkan::Buffer& ext::vulkan::Shader::getStorageBuffer( const limen::stl::string& name ) {
	LIMEN_ASSERT( hasStorage(name) );
	size_t storageIndex = metadata.definitions.storage[name].index;
	for ( size_t bufferIndex = 0, storageCounter = 0; bufferIndex < buffers.size(); ++bufferIndex ) {
		if ( !(buffers[bufferIndex].usage & ext::vulkan::enums::Buffer::STORAGE) ) continue;
		if ( storageCounter++ != storageIndex ) continue;
		return buffers[bufferIndex];
	}
	LIMEN_EXCEPTION("buffer not found: {}", name);
}
const ext::vulkan::Buffer& ext::vulkan::Shader::getStorageBuffer( const limen::stl::string& name ) const {
	LIMEN_ASSERT( hasStorage(name) );
	size_t storageIndex = metadata.definitions.storage.at(name).index;
	for ( size_t bufferIndex = 0, storageCounter = 0; bufferIndex < buffers.size(); ++bufferIndex ) {
		if ( !(buffers.at(bufferIndex).usage & ext::vulkan::enums::Buffer::STORAGE) ) continue;
		if ( storageCounter++ != storageIndex ) continue;
		return buffers.at(bufferIndex);
	}
	LIMEN_EXCEPTION("buffer not found: {}", name);
}
bool ext::vulkan::Shader::updateStorage( const limen::stl::string& name, const void* data, size_t size ) const {
	if ( !hasStorage(name) ) return false;
	updateBuffer( data, size, getStorageBuffer(name) );
	return true;
}

void ext::vulkan::Shader::setSpecializationConstants( const limen::stl::unordered_map<limen::stl::string, uint32_t>& values ) {
	uint32_t* specializationConstants = (uint32_t*) (void*) this->specializationConstants;
	for ( auto pair : this->metadata.definitions.specializationConstants ) {
		auto& sc = pair.second;
		if ( values.count(sc.name) == 0 ) continue;
		sc.value.ui = (specializationConstants[sc.index] = values.at(sc.name));
	}
}
void ext::vulkan::Shader::setDescriptorCounts( const limen::stl::unordered_map<limen::stl::string, uint32_t>& values ) {
	// to-do: expand for all descriptors, but technically only textures are used for this
	for ( auto& [ _, tx ] : this->metadata.definitions.textures ) {
		if ( values.count(tx.name) == 0 ) continue;
		for ( auto& [setIndex, bindings] : this->descriptorSetLayoutBindings ) {
			if ( setIndex != tx.set ) continue;
			for ( auto& layout : bindings ) {
				if ( layout.binding != tx.binding ) continue;
				layout.descriptorCount = values.at(tx.name);
			}
		}
	}
}

ext::vulkan::Shader::Metadata::Definition ext::vulkan::Shader::getDefinition( const limen::stl::string& name ) {
	#define SEARCH_DEFINITION(definition) for ( auto& [ _, def ] : definition ) if ( def.name == name ) return def;

	SEARCH_DEFINITION(metadata.definitions.inputs);
	SEARCH_DEFINITION(metadata.definitions.outputs);
	SEARCH_DEFINITION(metadata.definitions.textures);
	SEARCH_DEFINITION(metadata.definitions.uniforms);
	SEARCH_DEFINITION(metadata.definitions.storage);
	SEARCH_DEFINITION(metadata.definitions.accelerationStructure);
	SEARCH_DEFINITION(metadata.definitions.pushConstants);

	return {};
}

// JSON shit
#endif