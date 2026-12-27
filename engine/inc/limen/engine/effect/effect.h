#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/renderer/backend.h>
#include <limen/utils/memory/vector.h>
#include <functional>

// pictures in the world for a while (Source's sprites, decals and tracers): an explosion's fire, a bullet's hole, its streak; the current scene's, gone with it
namespace limen {
	namespace effect {
		struct LIMEN_API Sprite {
			limen::stl::string image; // its picture, a file (a Source sprite's VTF frames are its animation; a VMT is its $basetexture); `effect://disk` the engine's soft white disk
			pod::Vector3f at = {};
			pod::Vector3f normal = {}; // lying on a surface that faces this way (a decal); none: turned to the eye
			float size = 1.0f; // metres across; 0: its picture's width times `texel`
			float texel = 0.0f; // metres a texel of its picture is (Source's sprite scale), when it has no size
			float roll = 0.0f; // radians about its facing
			pod::Vector4f color = { 1, 1, 1, 1 };
			float seconds = 1.0f; // how long it shows; its frames go by over it, its last quarter fades (one held: none of it); 0 the next frame only (one given each tick)
			float fps = 0.0f; // one held: frames a second, round and round; 0 its first
			uint8_t blend = 0; // limen::renderer::WorldSprite::Blend: over what is behind by its alpha, added to it (fire, light), or darkening it (a bullet's hole)
			bool depth = true; // hidden behind what is in front of it
			bool view = false; // its gun's view model's: drawn as it is, hidden by the gun where it is in front, over the world (a muzzle's flash)
			bool glow = false; // one held: drawn over what is in front of it while its middle is seen from the eye, fading in and out (Source's glows)
			std::function<bool( pod::Vector3f& )> follow; // where it is as it is drawn (a muzzle's flash on its moving gun); false: where it last was
			float grow = 0.0f; // metres across at its end, from its size at its start (a shock ring); 0 none
			// one held: its path behind it for `seconds`, a streak of this picture `width` across, fading to its tail (Source's SpriteTrail); none none
			struct { limen::stl::string image; float seconds = 0.0f, width = 0.0f; } trail;
		};
		constexpr size_t DECALS = 128; // the most lying on surfaces at once: the oldest go first
		// a picture's frames as textures, made the first time it is asked for (a VTF's frames each one; `effect://disk` the engine's soft white disk): its
		// width over its height and in texels; none there: NULL
		struct LIMEN_API Picture { limen::stl::vector<limen::renderer::TextureId> frames; float aspect = 1.0f, width = 0.0f; bool tried = false; };
		const Picture* LIMEN_API picture( const limen::stl::string& image );
		void LIMEN_API add( const Sprite& );
		// one shown on an entity while it is there (a glow, an energy ball): `at` from its place; again: its sprite changed
		void LIMEN_API hold( size_t uid, const Sprite& );
		void LIMEN_API release( size_t uid ); // (a sprite or a strip)
		// a strip through points (a rope, a cable): from each to the next a quad `width` across turned to the eye along it, its picture along it a texel
		// every `texel` metres (0: once a quad), each point's colour (none: white), over what is behind by its alpha; held on an entity while it is there
		struct LIMEN_API Strip {
			limen::stl::vector<pod::Vector3f> points; // in the world
			limen::stl::vector<pod::Vector4f> colors;
			limen::stl::string image;
			float width = 0.05f, texel = 0.0f;
		};
		void LIMEN_API holdStrip( size_t uid, Strip&& );
		// a streak from `from` to `to` (a tracer), `width` metres across, turned to the eye along it
		void LIMEN_API streak( const pod::Vector3f& from, const pod::Vector3f& to, const limen::stl::string& image, float width, const pod::Vector4f& color, float seconds );
		// each frame: their ages, what of them shows given to the renderer
		void LIMEN_API draw( float dt );
		size_t LIMEN_API count();
		void LIMEN_API lost(); // a restart: its pictures went with the renderer, made again as they are next shown
	}
}
