#pragma once

#include <limen/config.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/image/atlas.h>
#include <limen/utils/mesh/mesh.h>

namespace pod {
	struct Glyph;

	struct GlyphBox {
		struct {
			float x = 0, y = 0, w = 0, h = 0, z = 0;
		} box = {};
		
		pod::Vector4f color = { 1, 1, 1, 1 };
		pod::Vector3f anchor = { 0, 0, 0 };
		uint64_t code = 0;
	};

	struct TextToken {
		limen::stl::string text;
		pod::Vector4f color;
	};

	struct GlyphSettings {
		limen::stl::string alignment = "";
		limen::stl::string font = "Coolvetica.ttf";
		size_t size = 96;
		size_t spread = 0;
		pod::Vector2ui padding = { 8, 8 };
		bool sharp = false; // (pod::Glyph::sharp)
	};
}

namespace limen {
	namespace glyph {
		// layout boxes are in fractions of this (x by 1920, y by 1080)
		pod::Vector2ui LIMEN_API referenceSize();
		size_t LIMEN_API hashSettings( uint64_t c, const pod::GlyphSettings& metadata );
		size_t LIMEN_API hashSettings( const limen::stl::string& c, const pod::GlyphSettings& metadata );

		limen::stl::vector<pod::TextToken> LIMEN_API parseTextTokens( const limen::stl::string& text, const pod::Vector4f& color = {1,1,1,1} );
		limen::stl::vector<pod::GlyphBox> LIMEN_API calculateLayout( const limen::stl::vector<pod::TextToken>& tokens, const pod::GlyphSettings& metadata );
		bool LIMEN_API generateAtlas( const limen::stl::vector<pod::GlyphBox>& layout, const pod::GlyphSettings& metadata, pod::Atlas& atlas );
		// a glyph's size, bearing and advance in pixels at metadata.size, loaded if it isn't yet (null without a font backend)
		const pod::Glyph* LIMEN_API metrics( uint64_t c, const pod::GlyphSettings& metadata );
	}
}