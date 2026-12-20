#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/math/shapes.h>
#include <uf/engine/property/property.h>

#include <atomic>

namespace ext {
	namespace LightBehavior {
		extern std::atomic<size_t> revision;
		// what a change of a property makes again (uf::property)
		enum Changes : uint32_t { MAP = 1, REACH = 2 }; // its shadow map, its reach
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			pod::Vector3f color = {1,1,1};
			pod::Vector2f radius = { 0.001f, 32.0f }; // its reach, the larger: `range`, else its planes when both are bounded (set by reached())
			pod::Vector2f planes = { 0.001f, 32.0f }; // its shadow camera's (`light.radius`, as the projection takes them: a far of 0 is at infinity)
			float range = 0.0f; // how far it reaches (0: as its planes say)
			float power = 0.0f;
			float level = 1.0f; // what its power is lit at now (a switch's, a pattern's: a LightControl's), its power the authored one
			float bias = 0.0f;
			bool shadows = false;
			bool cast = false; // (it casts shadows now: its `shadows` and its scene's both on)
			int32_t type = 1; // 1 point, 2 spot, 4 directional
			bool dynamic = false; // it moves: not baked, after the ones that stay (the scene's lights give it a negative type)
			bool global = false;
			float fov = 90.0f; // a spot's shadow map's, and its cone's unless that is set
			pod::Vector2ui resolution = {}; // its shadow map's (none: the renderer's)
			// spot cone in degrees from its axis: none past outer, whole within inner, `exponent` between
			float coneOuter = 45.0f;
			float coneInner = 33.75f;
			float coneExponent = 1.0f;
			// how wide a sun looks in degrees (source's SunSpreadAngle), softens its shadows
			float spread = 0.0f;
			// a point or spot light's falloff (see pod::Light::attenuation): all 0 is the engine's own
			float attenuation[3] = { 0.0f, 0.0f, 0.0f };
			// cascade reach of a directional light in metres from the eye
			uf::stl::vector<float> cascades = { 6.0f, 20.0f, 60.0f, 180.0f };
			struct {
				uf::stl::string mode = "in-range";
				bool rendered = false;
				bool external = false;
			} renderer;
			// shadow map state: last drawn frame, light and cascade key, whether something changed in reach
			struct {
				uint64_t frame = 0;
				uint64_t key = 0;
				bool dirty = true;
			} drawn;
			// its shadow map, if it has one (created at its start when the scene and the renderer cast shadows; the backend's, see uf::renderer::Shadow): its views, size, and the rasterizer's depth bias
			struct {
				bool enabled = false;
				uint32_t views = 1;
				pod::Vector2ui size = {};
				float constant = 0.00005f, slope = 0.0f, clamp = 0.0f; // the rasterizer's depth bias (light.bias.*)
			} map;

			static const uf::property::Table& properties();
			void reached() { radius = range > 0.0f ? pod::Vector2f{ 0.001f, range } : ( planes.x > 0.0f && planes.y > 0.0f ) ? planes : pod::Vector2f{ 0.001f, 32.0f }; }
		);
		// draw never-drawn maps first, then changed ones starved `starve` frames, then the rest nearest first, up to `budget`
		struct ShadowCandidate {
			size_t index = 0;
			bool never = false; // not drawn yet
			bool dirty = false;
			uint64_t drawn = 0; // when it was (a frame)
		};
		// makes the views of the light's shadow map
		void updateViews( uf::Entity& light );
		// a sun that stays, while a bake goes on: the world's box its map is of (the scene's shadow.world); else none (min over max)
		pod::AABB bakesTheWorld( uf::Entity& light );
		// whether the map of a light that is not drawn as it comes in range (its renderer mode: round robin, occlusion, once) is drawn this frame, its views updated when it is
		bool scheduled( uf::Entity& light );
		uf::stl::vector<size_t> chooseRedraws( const uf::stl::vector<ShadowCandidate>& candidates, size_t budget, uint64_t now, uint64_t starve );
		// where a sun's cascades are for an eye, snapped to map texels: same key within a texel; with `world`, every one is of that box (a bake's, see the scene's shadow.world)
		uint64_t cascadeKey( const uf::stl::vector<float>& cascades, const pod::Quaternion<>& orientation, const pod::Vector3f& eye, size_t resolution, const pod::AABB* world = NULL );
	}
}