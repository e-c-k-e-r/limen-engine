#pragma once

#include <limen/config.h>
#include <limen/utils/memory/vector.h>
#include <cstdint>
#include <cstddef>

// LZMA (the LZMA SDK's first format, LZMA1): a raw stream decoded by its five bytes of properties (lc, lp and pb in one, then the dictionary's
// size) into as many bytes as it is known to hold. What Valve's packed files are (scenes.image's scenes, a map's lumps: "LZMA" headed)
namespace limen {
	namespace lzma {
		// false: not one (its properties out of range, or the stream ends or runs back before what was decoded)
		bool LIMEN_API decode( const uint8_t properties[5], const uint8_t* in, size_t inSize, uint8_t* out, size_t outSize );
		// Valve's: "LZMA", the size it unpacks to, its packed size, its properties, the stream; false: none such
		bool LIMEN_API decodeValve( const uint8_t* in, size_t inSize, limen::stl::vector<uint8_t>& out );
	}
}
