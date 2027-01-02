#pragma once

#include <limen/config.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/unordered_map.h>

namespace ext {
	namespace valve {
		// one of the emit_surface world lights VRAD makes of a face with a texture light (lights.rad): a patch of it, at the patch's centre, its
		// light what the patch sends (the ambient cube and model lighting take it as intensity * cos at the face * cos at the receiver / d^2)
		struct SurfaceEmitter {
			pod::Vector3f origin, normal, intensity;
		};
		// a face one may lie on: its outline, its outward normal, its area, and what it is drawn with
		struct EmittingFace {
			limen::stl::vector<pod::Vector3f> points;
			pod::Vector3f normal;
			float area = 0.0f;
			int32_t key = -1;
		};
		// the radiance of each key's faces that sends what the emitters on them send: pi times their intensity over their area (a surface of
		// radiance L gives a receiver L times the cosine-weighted solid angle it fills, as the patches give intensity * cos / d^2 over it);
		// emitters on no face (a brush entity's, moved from where its faces are) are counted in `unplaced`
		limen::stl::unordered_map<int32_t, pod::Vector3f> textureLights( const limen::stl::vector<EmittingFace>& faces, const limen::stl::vector<SurfaceEmitter>& emitters, size_t* unplaced = NULL );
		// a texture light as an area light (limen::LightBehavior::AREA): a rectangle about `centre` facing `normal`, `across` and `along` half its
		// sides (`across` along the longer), sending `radiance`
		struct LightRectangle {
			pod::Vector3f centre, normal, across, along, radiance;
			int32_t key = -1;
		};
		// the rectangles of the faces with a radiance (by their key): a face's is the one about it along its longest edge, its radiance scaled by how
		// much of that it is (a rectangle sends what the face did); the faces of one plane and radiance that make a rectangle together are one
		limen::stl::vector<LightRectangle> lightRectangles( const limen::stl::vector<EmittingFace>& faces, const limen::stl::unordered_map<int32_t, pod::Vector3f>& radiance );
	}
}
