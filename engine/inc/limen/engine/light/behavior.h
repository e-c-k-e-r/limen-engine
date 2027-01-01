#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/math/shapes.h>
#include <limen/engine/property/property.h>

#include <atomic>

namespace limen {
	namespace LightBehavior {
		extern std::atomic<size_t> revision;
		// property change flags
		enum Changes : uint32_t { MAP = 1, REACH = 2 }; // its shadow map, its reach
		// `light.type`; pod::Light and the shaders read the number, negated for a light that moves
		enum Type : int32_t { NONE = 0, POINT = 1, SPOT = 2, DIRECTIONAL = 4 };
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			pod::Vector3f color = {1,1,1};
			pod::Vector2f radius = { 0.001f, 32.0f }; // reach, the far one: `range`, else bounded planes; set by reached()
			pod::Vector2f planes = { 0.001f, 32.0f }; // shadow camera near, far (`light.radius`); a far of 0 is infinite
			float range = 0.0f; // 0: the planes
			float power = 0.0f;
			float level = 1.0f; // scale on the authored power, set by a LightControl's switch or pattern
			float bias = 0.0f;
			bool shadows = false;
			bool cast = false; // casts now: its `shadows` and the scene's both on
			Type type = POINT;
			bool dynamic = false; // moves: not baked, sorted after static ones with a negative type
			bool global = false;
			float fov = 90.0f; // a spot's shadow map, and its cone unless that is set
			pod::Vector2ui resolution = {}; // shadow map size, 0: the renderer's
			// spot cone in degrees from its axis: none past outer, whole within inner, `exponent` between
			float coneOuter = 45.0f;
			float coneInner = 33.75f;
			float coneExponent = 1.0f;
			bool coneCosine = false; // its light goes as the cosine of its angle from its axis as well (Source's spots)
			// a sun's angular width in degrees, Source's SunSpreadAngle; softens its shadows
			float spread = 0.0f;
			// point or spot falloff, see pod::Light::attenuation; all 0 is the engine's own
			float attenuation[3] = { 0.0f, 0.0f, 0.0f };
			// cascade reach of a directional light in metres from the eye
			limen::stl::vector<float> cascades = { 6.0f, 20.0f, 60.0f, 180.0f };
			struct {
				limen::stl::string mode = "in-range";
				bool rendered = false;
				bool external = false;
			} renderer;
			// shadow map state: last drawn frame, light and cascade key, whether something changed in reach
			struct {
				uint64_t frame = 0;
				uint64_t key = 0;
				bool dirty = true;
			} drawn;
			// shadow map, created at start when the scene and the renderer cast shadows; see limen::renderer::Shadow
			struct {
				bool enabled = false;
				uint32_t views = 1;
				pod::Vector2ui size = {};
				float constant = 0.00005f, slope = 0.0f, clamp = 0.0f; // rasterizer depth bias, light.bias.*
			} map;

			static const limen::property::Table& properties();
		);
		inline void reached( State& m ) { m.radius = m.range > 0.0f ? pod::Vector2f{ 0.001f, m.range } : ( m.planes.x > 0.0f && m.planes.y > 0.0f ) ? m.planes : pod::Vector2f{ 0.001f, 32.0f }; }
		// draw never-drawn maps first, then changed ones starved `starve` frames, then the rest nearest first, up to `budget`
		struct ShadowCandidate {
			size_t index = 0;
			bool never = false; // not drawn yet
			bool dirty = false;
			uint64_t drawn = 0; // frame
		};
		void updateViews( limen::Entity& light );
		// a static sun during a bake: the box its map covers, the scene's shadow.world; else an empty box, min over max
		pod::AABB bakesTheWorld( limen::Entity& light );
		// whether a map not drawn on entering range (round robin, occlusion, once) is drawn this frame; updates its views when it is
		bool scheduled( limen::Entity& light );
		limen::stl::vector<size_t> chooseRedraws( const limen::stl::vector<ShadowCandidate>& candidates, size_t budget, uint64_t now, uint64_t starve );
		// a sun's cascades for an eye, snapped to map texels: same key within a texel; with `world`, all cover that box for a bake
		uint64_t cascadeKey( const limen::stl::vector<float>& cascades, const pod::Quaternion<>& orientation, const pod::Vector3f& eye, size_t resolution, const pod::AABB* world = NULL );
	}
}