#pragma once

#include <uf/config.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/memory/string.h>

namespace uf {
	namespace text {
		// text in the world drawn by the forward pass, signed distance billboards, asked for each frame
		struct UF_API World {
			uf::stl::string string;
			pod::Vector3f position = {}; // the middle of the text
			pod::Vector4f color = { 1, 1, 1, 1 };
			// size: with `screen` unset an em in metres (smaller the farther), set it is pixels whatever the distance
			float size = 0.5f;
			bool screen = false;
			// tested against the depth of the world (what is in front of it hides it)
			bool depth = true;
			// not drawn when it is farther than this from the camera (metres; 0: any)
			float range = 0.0f;
			// no wider than this in the world (metres, 0: as wide as it is)
			float width = 0.0f;
		};
		void UF_API drawWorld( const World& text );
		void UF_API drawWorlds( float dt = 0 );
		void UF_API lost(); // a restart: its atlas went with the renderer, rebuilt with the next text
	}
}
