#pragma once

#include <limen/config.h>
#include <cstdint>
#include <cstddef>

// the PVR's video memory, where its textures are: KallistiOS's on the Dreamcast, an arena in RAM on the PC that the reference reads as the PVR would
namespace ext {
	namespace pvr {
		namespace vram {
			constexpr uint32_t NONE = ~0u;
			constexpr size_t SIZE = 8 * 1024 * 1024;

			void LIMEN_API initialize();
			void LIMEN_API destroy(); // all of it let go
			uint32_t LIMEN_API allocate( size_t bytes ); // its offset in video memory, a multiple of 32; NONE: no room
			void LIMEN_API release( uint32_t offset );
			void LIMEN_API write( uint32_t offset, const void* data, size_t bytes ); // (bytes: a multiple of 2)
			const uint8_t* LIMEN_API memory(); // all of it, as the PVR reads it (the PC's); NULL on the Dreamcast
			size_t LIMEN_API available(); // free, in total
			size_t LIMEN_API used(); // what this has taken
		}
	}
}
