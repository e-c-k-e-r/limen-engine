#pragma once

// animated textures: a texture's frames, images each shown so long, played round, back and forth or once, and its uv moving so much a second
// an importer says them as its graph's `textures.animated`, exported with it; the scene plays them each tick on the CPU: the frame's image slot is
// the texture's pod::Texture::index and the scroll its pod::Texture::lerp, which the renderers read as they draw (the scroll: Vulkan's samples)

#include <limen/engine/graph/graph.h>

namespace limen {
	namespace graph {
		struct LIMEN_API TextureAnimation {
			enum Mode : uint8_t { LOOP, BOUNCE, ONCE };
			limen::stl::string texture; // its key
			limen::stl::vector<limen::stl::string> frames; // image keys in order, the first the texture's own
			float seconds = 0.25f; // a frame's
			uint8_t mode = LOOP;
			bool reverse = false;
			pod::Vector2f scroll = {}; // uv a second
			int32_t frame = -1; // the frame it shows until told another (limen::graph::holdFrame); -1: it plays
			static const limen::property::Table& properties();
		};
		// a graph's, `textures.animated`; on a holder the scene's, added as its instances enter, with each one's frame slots as played
		struct LIMEN_API TextureAnimations {
			limen::stl::vector<TextureAnimation> list;
			static const limen::property::Table& properties();

			struct Played {
				TextureAnimation animation;
				limen::stl::vector<int32_t> slots; // its frames' image slots, -1 its own
				pod::Texture own; // as placed
				bool ready = false;
				int32_t held = -1; // the frame it is held at, -1: played by time
			};
			limen::stl::unordered_map<limen::stl::string, Played> played; // by texture key
			size_t images = SIZE_MAX; // the registry's image count its slots were found at, SIZE_MAX: to find
		};

		// a material's colour swung as Source's Sine proxy swings it: a channel of its base colour (0 to 2 red, green, blue, 3 alpha; -1 all three of
		// its colour) between `min` and `max` and back over `period` seconds from `offset`, times `scale` (what else multiplies it there: its $color2)
		struct LIMEN_API MaterialAnimation {
			limen::stl::string material; // its key
			int32_t channel = -1;
			float min = 0.0f, max = 1.0f, period = 1.0f, offset = 0.0f, scale = 1.0f;
			static const limen::property::Table& properties();
		};
		// a graph's, `materials.animated`; on a holder the scene's, added as its instances enter
		struct LIMEN_API MaterialAnimations {
			limen::stl::vector<MaterialAnimation> list;
			static const limen::property::Table& properties();
			limen::stl::unordered_map<limen::stl::string, limen::stl::vector<MaterialAnimation>> played; // by material key
		};
		// the value a Sine swings to `time` seconds in
		float LIMEN_API swingAt( const MaterialAnimation&, double time );
		// a graph's played by its holder's from now, a material's first graph wins; registry locked
		void LIMEN_API addAnimations( MaterialAnimations& to, const MaterialAnimations& from );
		// each playing material's colour as it is now, into the registry's; true: one changed (send them); registry locked
		bool LIMEN_API animateMaterials( MaterialAnimations&, limen::graph::Resources&, double time );
		// the registry's materials to the renderer (as sendDraws gives them)
		void LIMEN_API sendMaterials( limen::graph::Drawn&, limen::graph::Resources& );

		// images that show a feed (limen::FeedBehavior: a camera drawn into a texture): a graph's `images.feeds`, an image's key -> the feed's texture key
		// (Source's _rt_Camera); on a holder the scene's, with each feed's texture as it is drawn now (none: the image's own)
		struct LIMEN_API ImageFeeds {
			limen::stl::unordered_map<limen::stl::string, limen::stl::string> shows;
			limen::stl::unordered_map<limen::stl::string, limen::renderer::TextureId> drawn;
			static const limen::property::Table& properties();
		};

		// the frame shown `time` seconds in
		size_t LIMEN_API frameAt( const TextureAnimation&, double time );
		// a graph's animations played by its holder's from now, a texture's first said wins; registry locked
		void LIMEN_API addAnimations( TextureAnimations& to, const TextureAnimations& from );
		// the animation playing on a texture, NULL none
		const TextureAnimation* LIMEN_API animationOf( const TextureAnimations&, const limen::stl::string& texture );
		// each texture at its frame and scroll `time` seconds in, true when one changed; a texture gone is dropped; registry locked
		bool LIMEN_API animateTextures( TextureAnimations&, limen::graph::Resources&, double time );
		// the registry's textures alone to its renderer scene; registry locked
		void LIMEN_API sendTextures( limen::graph::Drawn&, limen::graph::Resources& );
		// a texture held at a frame (past its last: its last), -1 played by time again; its frame count, 0 when it has no animation
		void LIMEN_API holdFrame( TextureAnimations&, const limen::stl::string& texture, int32_t frame );
		size_t LIMEN_API framesOf( const TextureAnimations&, const limen::stl::string& texture );
	}
}
