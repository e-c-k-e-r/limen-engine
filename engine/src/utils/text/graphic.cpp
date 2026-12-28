#include <limen/utils/text/glyph.h>
#include <limen/utils/text/graphic.h>
#include <limen/utils/io/file.h>


namespace {
	struct {
	#if LIMEN_ENV_DREAMCAST
		pod::Vector2ui size = { 640, 480 };
	#else
		pod::Vector2ui size = { 1920, 1080 };
	#endif
	} defaults;
}


namespace {
	struct {
	#if LIMEN_USE_TRUETYPE
		limen::stl::unordered_map<limen::stl::string, ext::truetype::Font> faces; // one a font: a glyph of one font must not come from another's
		limen::stl::unordered_map<limen::stl::string, limen::stl::unordered_map<size_t, pod::Glyph>> cache;
	#else
		char glyph;
		limen::stl::unordered_map<limen::stl::string, limen::stl::unordered_map<size_t, char>> cache;
	#endif
	} glyphs;

#if LIMEN_USE_TRUETYPE
	ext::truetype::Font& face( const limen::stl::string& font ) {
		auto it = ::glyphs.faces.find( font );
		if ( it != ::glyphs.faces.end() ) return it->second;
		auto& loaded = ::glyphs.faces[font];
		const bool whole = !font.empty() && ( font[0] == '/' || ( font.size() > 1 && font[1] == ':' ) ); // (a path of its own: a game's font)
		ext::truetype::initialize( loaded, whole ? font : limen::io::root + "/fonts/" + font );
		return loaded;
	}
#endif

	float hexToFloat( const limen::stl::string& str ) {
		return std::strtol( str.c_str(), NULL, 16 ) / 255.0f;
	}

	// default to left
	pod::Vector2f parseAnchor( const limen::stl::string& anchor, const pod::Vector2f& def = {0.0f, 0.0f} ) {
		if ( anchor == "top-center" || anchor == "top" ) return {0.5f, 0.0f};
		if ( anchor == "top-left" ) return {0.0f, 0.0f};
		if ( anchor == "top-right" ) return {1.0f, 0.0f};

		if ( anchor == "center" ) return {0.5f, 0.5f};
		if ( anchor == "center-left" || anchor == "left" ) return {0.0f, 0.5f};
		if ( anchor == "center-right" || anchor == "right" ) return {1.0f, 0.5f};

		if ( anchor == "bottom-center" || anchor == "bottom" ) return {0.5f, 1.0f};
		if ( anchor == "bottom-left" ) return {0.0f, 1.0f};
		if ( anchor == "bottom-right" ) return {1.0f, 1.0f};

		return def;
	}
}

size_t limen::glyph::hashSettings( uint64_t c, const pod::GlyphSettings& metadata ) {
	size_t seed{};
	limen::hash( seed, c, metadata.padding[0], metadata.padding[1], metadata.spread, metadata.size, metadata.font, metadata.sharp );
	return seed;
}
size_t limen::glyph::hashSettings( const limen::stl::string& c, const pod::GlyphSettings& metadata ) {
	size_t seed{};
	limen::hash( seed, c, metadata.padding[0], metadata.padding[1], metadata.spread, metadata.size, metadata.font, metadata.sharp );
	return seed;
}


// parses a text for special tokens, associating strings with color
// should maybe be utf8, but in theory it shouldn't matter since tags are ASCII
limen::stl::vector<pod::TextToken> limen::glyph::parseTextTokens( const limen::stl::string& text, const pod::Vector4f& color ) {
	limen::stl::vector<pod::TextToken> tokens;

	auto tagLength = 12; // hard-coded cringe
	bool colorChanged = false;
	size_t currentPos = 0;
	size_t textLength = text.length();

	pod::TextToken currentToken;
	currentToken.color = color;

	while ( currentPos < textLength ) {
		size_t tagStart = text.find("${#", currentPos);

		if ( tagStart == limen::stl::string::npos ) {
			currentToken.text += text.substr(currentPos);
			if ( !currentToken.text.empty() || colorChanged ) {
				tokens.emplace_back(currentToken);
			}
			break;
		}

		if ( tagStart > currentPos ) {
			currentToken.text += text.substr( currentPos, tagStart - currentPos ); // append everything up to the tag
			tokens.emplace_back( currentToken ); // commit token
			currentToken.text = ""; // reset text
		}

		// validate tag
		if ( tagStart + tagLength <= textLength && text[tagStart + tagLength - 1] == '}' ) {
			limen::stl::string rHex = text.substr(tagStart + 3, 2);
			limen::stl::string gHex = text.substr(tagStart + 5, 2);
			limen::stl::string bHex = text.substr(tagStart + 7, 2);
			limen::stl::string aHex = text.substr(tagStart + 9, 2);

			// change color
			currentToken.color = { hexToFloat(rHex), hexToFloat(gHex), hexToFloat(bHex), hexToFloat(aHex) };
			colorChanged = true;

			// advance past the tag
			currentPos = tagStart + tagLength;
		} else {
			currentToken.text += "${#"; // treat it as normal text
			currentPos = tagStart + 3;
		}
	}

	return tokens;
}

pod::Vector2ui limen::glyph::referenceSize() { return ::defaults.size; }

// compute the boxes for a given string and settings
limen::stl::vector<pod::GlyphBox> limen::glyph::calculateLayout( const limen::stl::vector<pod::TextToken>& tokens, const pod::GlyphSettings& metadata ) {
	limen::stl::vector<pod::GlyphBox> layout;
	auto& cache = ::glyphs.cache[metadata.font];

	auto& face = ::face( metadata.font );

	pod::Vector2f anchor = ::parseAnchor( metadata.alignment );
	pod::Vector2f cursor = { 0.0f, 0.0f };
	float maxTextWidth = 0.0f;
	float maxTextHeight = 0.0f;
	float tallestGlyphY = 0.0f;
	float averageTabWidth = 0.0f;
	float totalWidth = 0.0f;
	int charCount = 0;

	// generate glyph and line height
	for ( const auto& token : tokens ) {
		for ( char raw_c : token.text ) {
			uint64_t c = (uint8_t)(raw_c); // Safely cast byte
			if ( c == '\n' || c == '\t' ) continue;

			auto key = limen::glyph::hashSettings(c, metadata);
			auto& glyph = cache[key];

			// generate glyph
			if ( glyph.buffer.empty() ) {
				glyph.padding = { metadata.padding[0], metadata.padding[1] };
				glyph.spread = metadata.spread;
				glyph.sharp = metadata.sharp;
				limen::glyph::generate( glyph, face, c, metadata.size );
			}

			float g_y = (float)(glyph.size.y);
			if (g_y > tallestGlyphY) tallestGlyphY = g_y;

			totalWidth += (float)(glyph.size.x);
			charCount++;
		}
	}

	if ( charCount > 0 ) averageTabWidth = (totalWidth / (float)(charCount)) * 4.0f;
	// a space advances by the font's space glyph (it was a quarter of a tab of the string's average glyph: as wide as a letter)
	float spaceWidth = averageTabWidth / 4.0f;
	if ( const auto* space = limen::glyph::metrics( ' ', metadata ); space && space->advance.x > 0 ) spaceWidth = (float) space->advance.x;
	const float tabWidth = spaceWidth * 4.0f;
	cursor.y = tallestGlyphY;

	// calculate positions
	for ( const auto& token : tokens ) {
		for ( char raw_c : token.text ) {
			uint64_t c = (uint8_t)(raw_c);

			// advance cursor on special characters
			if ( c == '\n' ) {
				cursor.y += tallestGlyphY;
				cursor.x = 0;
				continue;
			} else if ( c == '\t' ) {
				if ( tabWidth > 0.0f ) cursor.x = ((int)(cursor.x / tabWidth) + 1) * tabWidth;
				continue;
			} else if ( c == ' ' ) {
				cursor.x += spaceWidth;
				continue;
			}

			// retrieve glyph
			auto key = limen::glyph::hashSettings(c, metadata);
			auto& glyph = cache[key];

			pod::GlyphBox newBox;
			newBox.box.x = cursor.x + (float)(glyph.bearing.x);
			newBox.box.y = cursor.y - (float)(glyph.bearing.y);
			newBox.box.w = (float)(glyph.size.x);
			newBox.box.h = (float)(glyph.size.y);
			newBox.box.z = 0.0f;
			newBox.color = token.color;
			newBox.anchor = anchor;
			newBox.code = c;

			layout.emplace_back(newBox);
			pod::GlyphBox& g = layout.back();

			// advance cursor
			cursor.x += (float)(glyph.advance.x);

			// advance bounding box manually
			float right = g.box.x + g.box.w;
			if (right > maxTextWidth) maxTextWidth = right;

			float bottom = g.box.y + g.box.h;
			if (bottom > maxTextHeight) maxTextHeight = bottom;
		}
	}

	// calculate offset based on anchor
	float offsetX = maxTextWidth * anchor.x;
	float offsetY = maxTextHeight * anchor.y;

	// adjust all glyphs for our offset
	for ( auto& g : layout ) {
		g.box.x -= offsetX;
		g.box.y -= offsetY;

		// normalize
		g.box.x /= (float)(::defaults.size.x);
		g.box.w /= (float)(::defaults.size.x);
		g.box.y /= (float)(::defaults.size.y);
		g.box.h /= (float)(::defaults.size.y);
	}

	return layout;
}

// generate the mesh and texture atlas
bool limen::glyph::generateAtlas( const limen::stl::vector<pod::GlyphBox>& layout, const pod::GlyphSettings& metadata, pod::Atlas& atlas ) {
	bool dirty = false;
	auto& cache = ::glyphs.cache[metadata.font];

#if LIMEN_USE_TRUETYPE
	// generate atlas
	for ( const auto& g : layout ) {
		auto key = limen::glyph::hashSettings( g.code, metadata );
		auto hash = FMT_FORMAT( "{}", key );
		auto& glyph = cache[key];

		// already in atlas map
		if ( limen::atlas::has( atlas, hash ) ) continue;
		dirty = true;

		pod::Image image;
		if ( metadata.spread > 0 ) {
			limen::image::load( image, glyph.buffer.data(), glyph.size, 8, 1 );
		} else {
			const uint8_t* buffer = glyph.buffer.data();
			pod::Image::container_t pixels;
			size_t len = glyph.size.x * glyph.size.y;
			pixels.resize(len * 4);
			for ( auto i = 0; i < len; ++i ) {
				pixels[i * 4 + 0] = buffer[i]; // R
				pixels[i * 4 + 1] = buffer[i]; // G
				pixels[i * 4 + 2] = buffer[i]; // B
				pixels[i * 4 + 3] = buffer[i]; // A
			}
			limen::image::load( image, &pixels[0], glyph.size, 8, 4 );
		}
		limen::atlas::add( atlas, image, hash );
	}
	// (packed again only for what is new: it is every glyph's, each frame text was drawn it was a few ms)
	if ( dirty || atlas.image.pixels.empty() ) limen::atlas::generate( atlas );
#endif
	return dirty;
}
const pod::Glyph* limen::glyph::metrics( uint64_t c, const pod::GlyphSettings& metadata ) {
#if LIMEN_USE_TRUETYPE
	auto& face = ::face( metadata.font );
	auto& glyph = ::glyphs.cache[metadata.font][limen::glyph::hashSettings( c, metadata )];
	if ( glyph.buffer.empty() && glyph.advance.x == 0 ) {
		glyph.padding = { (int) metadata.padding[0], (int) metadata.padding[1] };
		glyph.spread = metadata.spread;
		glyph.sharp = metadata.sharp;
		limen::glyph::generate( glyph, face, c, metadata.size );
	}
	return &glyph;
#else
	return NULL;
#endif
}
