#include <uf/utils/text/world.h>

#if UF_USE_VULKAN || ( ( UF_USE_OPENGL || UF_USE_PVR ) && UF_USE_TRUETYPE )
#include <uf/engine/scene/scene.h>
#include <uf/utils/text/graphic.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/renderer/renderer.h>

#include <algorithm>
#include <cmath>

// the frame's texts laid out as glyphs in the world (or on the screen) for the renderer, which turns them to the eye and draws their signed distances with an outline
namespace {
	const pod::GlyphSettings SETTINGS = { .alignment = "center", .font = "Coolvetica.ttf", .size = 64, .spread = 6, .padding = { 6, 6 } };

	uf::stl::vector<uf::text::World> texts; // the frame's
	pod::Atlas glyphs; // all of them: one font
	uf::renderer::TextureId atlas = 0;
}

void uf::text::lost() { ::atlas = 0; }
void uf::text::drawWorld( const World& text ) {
	if ( text.string.empty() || text.size <= 0.0f ) return;
	::texts.emplace_back( text );
}

void uf::text::drawWorlds( float dt ) {
	if ( uf::scene::scenes.empty() || ( ::texts.empty() && !::atlas ) ) { ::texts.clear(); return; } // (the atlas is created with the first text)
	auto& scene = uf::scene::current();
	auto& camera = scene.getCamera( scene.getController() );
	const auto eye = uf::transform::flatten( camera.transform ).position;
	const float pixels = (float) SETTINGS.size;
	const auto reference = uf::glyph::referenceSize();
	const pod::Vector2f screen = { (float) uf::renderer::settings::width, (float) uf::renderer::settings::height };

	bool dirty = false;
	if ( ::glyphs.image.pixels.empty() ) {
		uf::stl::string ascii;
		for ( char c = 32; c < 127; ++c ) ascii += c;
		auto tokens = uf::glyph::parseTextTokens( ascii, { 0, 0, 0, 0 } );
		uf::glyph::generateAtlas( uf::glyph::calculateLayout( tokens, SETTINGS ), SETTINGS, ::glyphs );
		dirty = true;
	}

	struct Placed { pod::GlyphBox glyph; bool screen = false, depth = true; };
	uf::stl::vector<Placed> placed;
	for ( const auto& text : ::texts ) {
		const float distance = uf::vector::distance( text.position, eye );
		if ( text.range > 0.0f && distance > text.range ) continue;
		auto tokens = uf::glyph::parseTextTokens( text.string, text.color );
		auto boxes = uf::glyph::calculateLayout( tokens, SETTINGS );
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
		uf::stl::vector<pod::GlyphBox> wanted;
		for ( const auto& p : placed ) wanted.emplace_back( p.glyph );
		dirty = uf::glyph::generateAtlas( wanted, SETTINGS, ::glyphs ) || dirty;
	}
	if ( dirty || !::atlas ) {
		if ( ::atlas ) uf::renderer::updateTexture( ::atlas, ::glyphs.image );
		else ::atlas = uf::renderer::createTexture( ::glyphs.image, uf::renderer::TextureUsage::COVERAGE );
	}

	uf::stl::vector<uf::renderer::WorldGlyph> glyphs;
	glyphs.reserve( placed.size() );
	for ( const auto& p : placed ) {
		const auto& g = p.glyph;
		const auto hash = FMT_FORMAT( "{}", uf::glyph::hashSettings( g.code, SETTINGS ) );
		const auto a = uf::atlas::mapUv( ::glyphs, pod::Vector2f{ 0, 0 }, hash ), b = uf::atlas::mapUv( ::glyphs, pod::Vector2f{ 1, 1 }, hash );
		glyphs.emplace_back( uf::renderer::WorldGlyph{ g.anchor, { g.box.x, g.box.y, g.box.w, g.box.h }, { a.x, a.y, b.x, b.y }, g.color, p.screen, p.depth } );
	}
	const auto view = uf::camera::view( camera ), projection = uf::camera::projection( camera );
	uf::renderer::worldText( uf::renderer::WorldText{ glyphs, ::atlas, view, projection } );
}
#else
void uf::text::drawWorld( const World& ) {}
void uf::text::drawWorlds( float ) {}
#endif
