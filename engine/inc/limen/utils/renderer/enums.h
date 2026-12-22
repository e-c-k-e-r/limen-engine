#pragma once

#include <limen/config.h>
#include <cstdint>
#include <cstddef>

// what engine data holds, the same whichever backend draws it: a format is VkFormat's number (a backend maps it to its own), a scalar type the engine's
namespace limen {
	namespace renderer {
		namespace enums {
			namespace Format {
				typedef uint32_t type_t;
				#include "enums/format.inl"

				static const type_t HDR = R32G32B32A32_SFLOAT;
				static const type_t SDR = R16G16B16A16_SFLOAT;
			}
			namespace Type {
				typedef size_t type_t;
				static const type_t BYTE = 1;
				static const type_t UBYTE = 2;

				static const type_t SHORT = 3;
				static const type_t USHORT = 4;
				
				static const type_t INT = 5;
				static const type_t UINT = 6;

				static const type_t HALF = 7;
				static const type_t FLOAT = 8;
				static const type_t DOUBLE = 9;
				static const type_t FIXED = 10;
				
				static const type_t FLOAT16 = 7;
				static const type_t BFLOAT16 = 11;
				static const type_t BFLOAT = 11;
			}
		}
		template<typename T>
		enums::Type::type_t typeToEnum() {
			if ( TYPE(T) == TYPE(int8_t) ) return enums::Type::BYTE;
			if ( TYPE(T) == TYPE(uint8_t) ) return enums::Type::UBYTE;
			if ( TYPE(T) == TYPE(int16_t) ) return enums::Type::SHORT;
			if ( TYPE(T) == TYPE(uint16_t) ) return enums::Type::USHORT;
			if ( TYPE(T) == TYPE(int32_t) ) return enums::Type::INT;
			if ( TYPE(T) == TYPE(uint32_t) ) return enums::Type::UINT;
			if ( TYPE(T) == TYPE(float) ) return enums::Type::FLOAT;
		#if LIMEN_USE_FLOAT16
			if ( TYPE(T) == TYPE(float16) ) return enums::Type::HALF;
		#endif
		#if LIMEN_USE_BFLOAT16
			if ( TYPE(T) == TYPE(bfloat16) ) return enums::Type::BFLOAT16;
		#endif
			if ( TYPE(T) == TYPE(double) ) return enums::Type::DOUBLE;
			return 0;
		}
	}
}
