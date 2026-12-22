#include <limen/utils/text/world.h>

#if LIMEN_USE_VULKAN || ( ( LIMEN_USE_OPENGL || LIMEN_USE_PVR ) && LIMEN_USE_TRUETYPE )
#include <limen/engine/scene/scene.h>
#include <limen/utils/text/graphic.h>
#include <limen/utils/camera/camera.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/renderer/renderer.h>

#include <algorithm>
#include <cmath>

// the frame's texts laid out as glyphs in the world (or on the screen) for the renderer, which turns them to the eye and draws their signed distances with an outline
namespace {
	const pod::GlyphSettings SETTINGS = { .alignment = "center", .font = "Coolvetica.ttf", .size = 64, .spread = 6, .padding = { 6, 6 } };

	limen::stl::vector<limen::text::World> texts; // the frame's
	pod::Atlas glyphs; // all of them: one font
	limen::renderer::TextureId atlas = 0;
}

void limen::text::lost() { ::atlas = 0; }
void limen::text::drawWorld( const World& text ) {
	if ( text.string.empty() || text.size <= 0.0f ) return;
	::texts.emplace_back( text );
}

void limen::text::drawWorlds( float dt ) {
	if ( limen::scene::scenes.empty() || ( ::texts.empty() && !::atlas ) ) { ::texts.clear(); return; } // (the atlas is created with the first text)
	auto& scene = limen::scene::current();
	auto& camera = scene.getCamera( scene.getController() );
	const auto eye = limen::transform::flatten( camera.transform ).position;
	const float pixels = (float) SETTINGS.size;
	const auto reference = limen::glyph::referenceSize();
	const pod::Vector2f screen = { (float) limen::renderer::settings::width, (float) limen::renderer::settings::height };

	bool dirty = false;
	if ( ::glyphs.image.pixels.empty() ) {
		limen::stl::string ascii;
		for ( char c = 32; c < 127; ++c ) ascii += c;
		auto tokens = limen::glyph::parseTextTokens( ascii, { 0, 0, 0, 0 } );
		limen::glyph::generateAtlas( limen::glyph::calculateLayout( tokens, SETTINGS ), SETTINGS, ::glyphs );
		dirty = true;
	}

	struct Placed { pod::GlyphBox glyph; bool screen = false, depth = true; };
	limen::stl::vector<Placed> placed;
	for ( const auto& text : ::texts ) {
		const float distance = limen::vector::distance( text.position, eye );
		if ( text.range > 0.0f && distance > text.range ) continue;
		auto tokens = limen::glyph::parseTextTokens( text.string, text.color );
		auto boxes = limen::glyph::calculateLayout( tokens, SETTINGS );
		float size = text.size;
		if ( !text.screen && text.width > 0.0f ) {
			float wide = 0.0f;
			for ( const auto& g : boxes ) wide = std::max( wide, std::abs( g.box.x + g.box.w ) * (float) reference.x / pixels * 2.0f );
			if ( wide * size > text.width ) size = text.width / wide;
		}
		const float x = (float) reference.x / pixels * size, y = (float) reference.y / pixels * size;
		for ( auto g : boxes ) {
			if ( text.screen ) { g.box.x *= x / ( screen.x * 0.5f ); g.box.w *= x / ( screen.x * 0.5f ); g.box.y *= y / ( screen.y * 0.5f ); g.box.h *= y / ( screen.y * 0.5f ); }
			else { g.box.x *= x; g.box.w *= x; g.box.y *= y; g.box.h *= y; }
			g.anchor = text.position;
			placed.emplace_back( Placed{ g, text.screen, text.depth } );
		}
	}
	::texts.clear();
	{
		limen::stl::vector<pod::GlyphBox> wanted;
		for ( const auto& p : placed ) wanted.emplace_back( p.glyph );
		dirty = limen::glyph::generateAtlas( wanted, SETTINGS, ::glyphs ) || dirty;
	}
	if ( dirty || !::atlas ) {
		if ( ::atlas ) limen::renderer::updateTexture( ::atlas, ::glyphs.image );
		else ::atlas = limen::renderer::createTexture( ::glyphs.image, limen::renderer::TextureUsage::COVERAGE );
	}

	limen::stl::vector<limen::renderer::WorldGlyph> glyphs;
	glyphs.reserve( placed.size() );
	for ( const auto& p : placed ) {
		const auto& g = p.glyph;
		const auto hash = FMT_FORMAT( "{}", limen::glyph::hashSettings( g.code, SETTINGS ) );
		const auto a = limen::atlas::mapUv( ::glyphs, pod::Vector2f{ 0, 0 }, hash ), b = limen::atlas::mapUv( ::glyphs, pod::Vector2f{ 1, 1 }, hash );
		glyphs.emplace_back( limen::renderer::WorldGlyph{ g.anchor, { g.box.x, g.box.y, g.box.w, g.box.h }, { a.x, a.y, b.x, b.y }, g.color, p.screen, p.depth } );
	}
	const auto view = limen::camera::view( camera ), projection = limen::camera::projection( camera );
	limen::renderer::worldText( limen::renderer::WorldText{ glyphs, ::atlas, view, projection } );
}
#else
void limen::text::drawWorld( const World& ) {}
void limen::text::drawWorlds( float ) {}
#endif
