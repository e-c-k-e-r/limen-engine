#pragma once

#include <limen/ext/pvr/stream.h>
#include <limen/utils/raster/raster.h>

// the PC's PVR: draws a frame of TA parameters as the PVR would, with limen::raster (its background at 1/w 0, as the device sets the PVR's)
// what it does: strips (every other triangle turned, so a strip winds one way), depth on 1/w, culling as wound on the screen, the opaque list,
// then punch-through (alpha against the reference), then translucent (sorted for each pixel, or as sent); textures read from video memory
// (16-bit texels, twiddled or not, VQ, mipmapped ones at the nearest level to a pixel's size; nearest or bilinear), the four shading modes, the offset colour, fog, blending,
// the opaque list's inclusion modifier volumes as cheap shadow
// not yet: trilinear, exclusion and translucent modifier volumes, two-parameter volumes, palettes, YUV, bump maps, sprites, intensity colours, 16-bit UVs, user clipping
namespace ext {
	namespace pvr {
		namespace reference {
			// out: ARGB, frame.width x frame.height; vram: video memory as the PVR reads it (vram::memory())
			void LIMEN_API draw( const Frame& frame, const uint8_t* vram, limen::raster::Buffer<uint32_t>& out );
		}
	}
}
