#include <limen/engine/gui/gui.h>
#include <limen/engine/settings/settings.h>
#include <limen/engine/gui/panel.h>
#include "common.h"
#include <limen/engine/scene/scene.h>
#include <limen/utils/time/time.h>
#include <limen/utils/io/console.h>
#include <limen/utils/io/file.h>
#include <limen/utils/string/ext.h>
#include <limen/engine/asset/asset.h>
#include <limen/engine/ext.h>

#include <algorithm>
#include <limen/utils/memory/map.h>
#include <mutex>

namespace {
	bool initialized = false; // (the renderer draws what it is given: limen::renderer::overlay)
	limen::stl::vector<std::pair<limen::stl::string, std::function<void()>>> overlays;
	double cardUntil = 0.0;
	float fixedScale = 0.0f; // 0: auto
	void releaseImmediate(); // the immediate layer's graphic

	struct Shown { limen::stl::string text; limen::gui::Notice kind; double until = 0.0; size_t count = 1; };
	limen::stl::vector<Shown> notices;
	std::mutex noticing; // (a notice may come from any thread)
	// the notices, newest nearest their corner; each fades over its last half second
	void drawNotices() {
		limen::stl::vector<Shown> shown;
		{
			std::lock_guard<std::mutex> lock( ::noticing );
			std::erase_if( ::notices, []( const Shown& n ) { return n.until <= limen::time::current; } );
			shown = ::notices;
		}
		if ( shown.empty() ) return;
		const auto screen = limen::gui::screen();
		const float pad = 10.0f, gap = 6.0f, margin = 12.0f, top = 48.0f, widest = std::max( 200.0f, screen.x * 0.4f );
		const limen::gui::Style style = { .size = 17.0f };
		float y[2] = { top, screen.y - margin }; // the top right's next top, the bottom right's next bottom
		for ( auto it = shown.rbegin(); it != shown.rend(); ++it ) {
			const bool high = it->kind != limen::gui::Notice::INFO;
			const float fade = (float) std::clamp( ( it->until - limen::time::current ) / 0.5, 0.0, 1.0 );
			const auto text = it->count > 1 ? FMT_FORMAT( "{} ({})", it->text, it->count ) : it->text;
			const auto size = limen::gui::measure( text, style );
			const float w = std::min( size.x, widest ) + pad * 2, h = size.y + pad * 2;
			const pod::Vector4f box = { screen.x - margin - w, high ? y[0] : y[1] - h, w, h };
			if ( high ) y[0] += h + gap; else y[1] -= h + gap;
			const pod::Vector4f ground = it->kind == limen::gui::Notice::FAIL ? pod::Vector4f{ 0.45f, 0.1f, 0.1f, 0.92f } : it->kind == limen::gui::Notice::WARN ? pod::Vector4f{ 0.45f, 0.32f, 0.08f, 0.92f } : pod::Vector4f{ 0.1f, 0.11f, 0.14f, 0.92f };
			limen::gui::rounded( box, { ground.x, ground.y, ground.z, ground.w * fade }, 4.0f );
			limen::gui::clip( { box.x + pad, box.y, box.z - pad * 2, box.w } );
			limen::gui::text( { box.x + pad, box.y + pad }, text, { .size = style.size, .color = { 1, 1, 1, fade } } );
			limen::gui::unclip();
		}
	}

	// rects, both fonts, an outline and a clipped block
	void card() {
		const auto size = limen::gui::screen();
		const pod::Vector4f panel = { 32, 32, 520, 300 };
		limen::gui::rect( panel, { 0.05f, 0.06f, 0.09f, 0.85f } );
		limen::gui::rect( { panel.x, panel.y, panel.z, 4 }, { 0.9f, 0.6f, 0.2f, 1 } );
		float y = panel.y + 12;
		y += limen::gui::text( { panel.x + 12, y }, "Gui test card", { .size = 32 } ).y;
		y += limen::gui::text( { panel.x + 12, y }, "Proportional: The quick brown fox jumps over the lazy dog.", { .size = 18 } ).y;
		y += limen::gui::text( { panel.x + 12, y }, "Monospace:    0123456789 {}[]()<>=+-*/ ;:'\",.?!@#$%^&|~`", { .size = 18, .color = { 0.6f, 0.9f, 0.6f, 1 }, .mono = true } ).y;
		y += limen::gui::text( { panel.x + 12, y }, "Outlined", { .size = 28, .color = { 1, 0.8f, 0.3f, 1 }, .outline = 1.0f } ).y;
		const pod::Vector4f box = { panel.x + 12, y + 6, 240, 48 };
		limen::gui::rect( box, { 1, 1, 1, 0.1f } );
		limen::gui::clip( box );
		limen::gui::text( { box.x - 20, box.y - 6 }, "clipped clipped clipped clipped\nclipped clipped clipped", { .size = 24, .mono = true } );
		limen::gui::unclip();
		const auto measured = limen::gui::measure( "measured", { .size = 24 } );
		limen::gui::rect( { panel.x + 280, y + 6, measured.x, measured.y }, { 0.2f, 0.4f, 1, 0.4f } );
		limen::gui::text( { panel.x + 280, y + 6 }, "measured", { .size = 24 } );
		limen::gui::text( { size.x - 220, size.y - 40 }, FMT_FORMAT( "{}x{}", size.x, size.y ), { .size = 20, .mono = true } );
	}
}

void limen::gui::initialize() {
	if ( ::initialized ) return;
	::initialized = true;
	limen::settings::declare( { "engine.gui.scale", "how big the Gui is: a number, or \"auto\" (the height over 1080)" }, []( limen::settings::Changed& changed ){
		const auto scale = limen::settings::get( changed.name );
		limen::gui::scale( scale.is<float>() ? scale.as<float>() : 0.0f );
	} );
	limen::settings::declare( { "engine.gui.skin", "how the panels look: skins/<name>.json" }, []( limen::settings::Changed& changed ){
		const auto skin = limen::settings::get( changed.name ).as<limen::stl::string>( "" );
		if ( !limen::gui::useSkin( skin ) ) LIMEN_MSG_WARNING( "settings: no skin at skins/{}.json", skin );
	} );
	if ( const auto scale = limen::settings::get( "engine.gui.scale" ); scale.is<float>() ) limen::gui::scale( scale.as<float>() );
	if ( const auto skin = limen::settings::get( "engine.gui.skin" ); skin.is<limen::stl::string>() ) limen::gui::useSkin( skin.as<limen::stl::string>() );

	limen::console::registerCommand( "perf", "The frame's and the threads' cost on screen (F3): `perf [off|on|timeline]`", []( const limen::stl::vector<limen::stl::string>& arguments ) -> limen::stl::string {
		const auto& what = arguments.empty() ? limen::stl::string() : arguments[0];
		limen::gui::perf::show( what == "off" ? 0 : what == "timeline" ? 2 : what == "on" ? 1 : ( limen::gui::perf::shown() + 1 ) % 3 );
		const char* names[] = { "off", "on", "timeline" };
		return FMT_FORMAT( "perf {}", names[limen::gui::perf::shown()] );
	});
	limen::console::registerCommand( "gui", "The Gui: `gui scale [n|auto]`, `gui card [seconds]` (a test card), `gui console [open|close|toggle]`, `gui [panels]` (the panels' Guis: each panel's box), `gui open <file>` (a Gui entity into the scene), `gui skin [name]` (the panels' default look: skins/<name>.json, read again), `gui imgui` (imgui's demo in a panel, or closed)", []( const limen::stl::vector<limen::stl::string>& arguments ) -> limen::stl::string {
		if ( !arguments.empty() && arguments[0] == "console" ) {
			const auto& how = arguments.size() > 1 ? arguments[1] : limen::stl::string();
			if ( how == "open" || how == "close" ) limen::gui::console::show( how == "open" );
			else if ( how == "toggle" ) limen::gui::console::show( !limen::gui::console::opened() );
			return limen::gui::console::opened() ? "the console is open" : "the console is closed";
		}
		if ( !arguments.empty() && arguments[0] == "scale" ) {
			if ( arguments.size() > 1 ) limen::gui::scale( arguments[1] == "auto" ? 0.0f : (float) std::atof( arguments[1].c_str() ) );
			return FMT_FORMAT( "scale {:.2f}{}", limen::gui::scale(), ::fixedScale > 0.0f ? "" : " (auto)" );
		}
		if ( arguments.empty() || arguments[0].empty() || arguments[0] == "panels" ) return limen::gui::describe();
		if ( arguments[0] == "skin" ) {
			if ( arguments.size() > 1 && !limen::gui::useSkin( arguments[1] ) ) return "error: no skin at skins/" + arguments[1] + ".json";
			limen::stl::string read;
			for ( const auto& name : limen::gui::skins() ) read += ( read.empty() ? "" : ", " ) + name;
			return FMT_FORMAT( "skin {} (read: {})", limen::gui::skin().name, read );
		}
		if ( arguments.size() > 1 && arguments[0] == "open" ) {
			if ( limen::scene::scenes.empty() ) return "error: no scene";
			auto* opened = limen::scene::current().loadChildPointer( arguments[1], true );
			return opened ? FMT_FORMAT( "opened {} ({})", opened->name(), opened->uid() ) : "error: could not open " + arguments[1];
		}
		if ( arguments[0] == "imgui" ) return limen::gui::imguiDemo();
		if ( !arguments.empty() && arguments[0] == "card" ) {
			::cardUntil = limen::time::current + ( arguments.size() > 1 ? std::atof( arguments[1].c_str() ) : 10.0 );
			return "drawing the test card";
		}
		return "error: no `gui " + arguments[0] + "`";
	});
}
void limen::gui::overlay( const limen::stl::string& name, const std::function<void()>& draw ) {
	auto it = std::find_if( ::overlays.begin(), ::overlays.end(), [&]( const auto& o ) { return o.first == name; } );
	if ( !draw ) { if ( it != ::overlays.end() ) ::overlays.erase( it ); return; }
	if ( it != ::overlays.end() ) it->second = draw;
	else ::overlays.emplace_back( name, draw );
}
void limen::gui::notice( const limen::stl::string& text, Notice kind ) {
	if ( text.empty() ) return;
	if ( kind == Notice::FAIL ) { LIMEN_MSG_ERROR( "{}", text ); }
	else if ( kind == Notice::WARN ) { LIMEN_MSG_WARNING( "{}", text ); }
	else { LIMEN_MSG_INFO( "{}", text ); }
	const double until = limen::time::current + ( kind == Notice::INFO ? 4.0 : 7.0 );
	std::lock_guard<std::mutex> lock( ::noticing );
	for ( auto& n : ::notices ) if ( n.text == text && n.kind == kind ) { ++n.count; n.until = until; return; }
	::notices.push_back( { text, kind, until } );
	if ( ::notices.size() > 8 ) ::notices.erase( ::notices.begin() );
}
void limen::gui::tick() {
	if ( !::initialized ) return;
	limen::gui::panels();
	for ( auto& [ _, draw ] : ::overlays ) draw();
	::drawNotices();
	if ( limen::time::current < ::cardUntil ) ::card();
	limen::gui::perf::tick();
	limen::gui::console::tick();
}
void limen::gui::terminate() {
	if ( !::initialized ) return;
	::initialized = false;
	::releaseImmediate();
}

float limen::gui::scale() { return ::fixedScale > 0.0f ? ::fixedScale : std::max( 1.0f, (float) limen::renderer::settings::height / 1080.0f ); }
void limen::gui::scale( float scale ) { ::fixedScale = std::max( 0.0f, scale ); }
pod::Vector2f limen::gui::screen() { const float s = limen::gui::scale(); return { (float) limen::renderer::settings::width / s, (float) limen::renderer::settings::height / s }; }

namespace {
	limen::stl::vector<limen::stl::string> faces = { "Coolvetica.ttf", "consola.ttf" }; // the proportional, the monospace, then what skins name
}
int limen::gui::font( const limen::stl::string& file ) {
	if ( file.empty() ) return -1;
	for ( size_t i = 0; i < ::faces.size(); ++i ) if ( ::faces[i] == file ) return (int) i;
	const bool whole = file[0] == '/' || ( file.size() > 1 && file[1] == ':' ); // (a path of its own: a game's font)
	if ( !limen::io::exists( whole ? file : limen::io::root + "/fonts/" + file ) ) return -1;
	::faces.emplace_back( file );
	return (int) ::faces.size() - 1;
}

#if ( LIMEN_USE_VULKAN || LIMEN_USE_OPENGL || LIMEN_USE_PVR ) && LIMEN_USE_TRUETYPE
#include <limen/utils/text/glyph.h>
#include <limen/utils/text/graphic.h>
#include <limen/utils/image/atlas.h>
#include <limen/utils/image/image.h>


namespace {
	pod::GlyphSettings faceOf( int font ) { return { .alignment = "", .font = ::faces[font], .size = 64, .spread = 6, .padding = { 6, 6 } }; }
	const limen::stl::string WHITE = "gui white"; // the atlas' tile solids are drawn on (by a backend that only modulates a texture)

	struct Corner { pod::Vector2f p, uv; pod::Vector4f c; };
	struct Item {
		pod::Vector4f box; // pixels
		pod::Vector4f color;
		pod::Vector4f clip; // pixels, w < 0: none
		float outline = 0.0f;
		int font = -1; // -1: a solid rect
		uint16_t pixels = 0; // a glyph drawn at this size as it is (small text), 0: from the signed distances
		bool sharp = false; // (Style::sharp: unsmoothed)
		uint64_t code = 0;
		bool quad = false; // four corners of its own (a line, a turned box), not the box: cut to the clip as a polygon
		pod::Vector2f corners[4] = {};
		int image = -1; // an image's slot (from 1): its uvs, `uv` for a box, `uvs` for a quad's corners
		pod::Vector4f uv = {};
		pod::Vector2f uvs[4] = {};
		float round = 0.0f, ring = 0.0f; // corners' radius, an edge's width (0: filled): a round box
		bool shaded = false; // a quad's colour a corner (`colors`), not `color`
		pod::Vector4f colors[4] = {};
		int batch = -1; // triangles of their own (imgui's): ::batches'
	};
	struct Batch { limen::stl::vector<Corner> corners; limen::stl::vector<uint32_t> indices; };
	std::mutex mutex;
	limen::stl::vector<Item> frame;
	limen::stl::vector<Batch> batches; // the frame's
	pod::Vector4f clipping = { 0, 0, -1, -1 };

	pod::Atlas atlas; // the fonts' glyphs
	limen::renderer::TextureId glyphs = 0; // its texture, the overlay's first

	// images as they are: a texture each, created the first time one is drawn; those of a frame are the overlay's after the glyphs, a slot each (Vulkan's shader's IMAGES)
	constexpr size_t IMAGE_SLOTS = 256; // (a spawn menu's icons: the array is partially bound, as every pipeline's)
	struct Picture { limen::renderer::TextureId texture = 0; pod::Vector2f size = {}; bool tried = false; pod::Image given; }; // given: its pixels when they were handed over, not a file's (what a restart rebuilds it from)
	limen::stl::unordered_map<limen::stl::string, Picture> pictures;
	limen::stl::vector<limen::stl::string> framed; // this frame's, slot = index + 1
	// a picture by its file; `<file>#additive`: one that adds to what is behind it (Source's $additive sprites), its brightness its alpha
	constexpr const char* ADDITIVE = "#additive";
	void additive( pod::Image& image ) {
		if ( image.bpp != 32 && image.bpp != 24 ) return;
		const size_t channels = image.bpp / 8, count = (size_t) image.size.x * image.size.y;
		if ( image.pixels.size() < count * channels ) return;
		limen::stl::vector<uint8_t> out( count * 4 );
		for ( size_t i = 0; i < count; ++i ) {
			const uint8_t* in = image.pixels.data() + i * channels;
			const float a = channels == 4 ? in[3] / 255.0f : 1.0f;
			const float r = in[0] * a, g = in[1] * a, b = in[2] * a, most = std::max( { r, g, b } );
			out[i * 4 + 0] = most > 0.0f ? (uint8_t) std::min( 255.0f, r * 255.0f / most ) : 0;
			out[i * 4 + 1] = most > 0.0f ? (uint8_t) std::min( 255.0f, g * 255.0f / most ) : 0;
			out[i * 4 + 2] = most > 0.0f ? (uint8_t) std::min( 255.0f, b * 255.0f / most ) : 0;
			out[i * 4 + 3] = (uint8_t) std::min( 255.0f, most );
		}
		image.pixels = std::move( out );
		image.bpp = 32;
		image.channels = 4;
	}
	Picture* picture( const limen::stl::string& name ) {
		if ( name.empty() ) return NULL;
		auto& p = ::pictures[name];
		if ( !p.texture && !p.given.pixels.empty() ) p.texture = limen::renderer::createTexture( p.given );
		else if ( !p.tried ) {
			p.tried = true;
			const bool adds = name.ends_with( ADDITIVE );
			const auto filename = adds ? name.substr( 0, name.size() - limen::stl::string( ADDITIVE ).size() ) : name;
			pod::Image image;
			// what the image library reads, else an importer's reader (a game's VTF): its first frame
			const auto extension = limen::string::lowercase( limen::io::extension( filename ) );
			const bool common = extension == "png" || extension == "jpg" || extension == "jpeg" || extension == "tga" || extension == "bmp" || extension == "hdr" || extension == "gif" || extension == "psd" || extension == "dtex";
			bool read = common && limen::image::open( image, limen::io::resolveURI( filename ), false );
			if ( !common ) {
				auto payload = limen::asset::resolvePart( filename );
				payload.type = limen::asset::Type::IMAGE;
				const auto loaded = limen::asset::load( payload );
				if ( !loaded.empty() && limen::asset::has( loaded ) ) {
					image = limen::asset::get<pod::Image>( loaded );
					const size_t bytes = (size_t) image.size.x * image.size.y * ( image.bpp / 8 );
					if ( image.layers > 1 && bytes > 0 && image.pixels.size() >= bytes ) { image.pixels.resize( bytes ); image.layers = 1; }
					read = image.size.x > 0 && image.size.y > 0 && bytes > 0 && !image.pixels.empty();
					limen::asset::remove( loaded );
				}
			}
			if ( read ) {
				if ( adds ) ::additive( image );
				p.texture = limen::renderer::createTexture( image );
				const auto d = image.size;
				p.size = { (float) d.x, (float) d.y };
			} else LIMEN_MSG_ERROR( "gui: no image at {}", filename );
		}
		return p.size.x > 0.0f ? &p : NULL;
	}
	// an image's slot this frame (from 1), 0: no room (under ::mutex)
	int slotOf( const limen::stl::string& name ) {
		auto it = std::find( ::framed.begin(), ::framed.end(), name );
		if ( it != ::framed.end() ) return (int) ( it - ::framed.begin() ) + 1;
		if ( ::framed.size() + 1 >= ::IMAGE_SLOTS ) { static bool told = false; if ( !told ) { told = true; LIMEN_MSG_WARNING( "gui: more than {} images in a frame, the rest are not drawn", ::IMAGE_SLOTS - 1 ); } return 0; }
		::framed.emplace_back( name );
		return (int) ::framed.size();
	}
	size_t seeded = 0; // the faces whose printable ones are in it (with signed distances)
	struct Metrics { float cap = 0.0f, space = 0.0f; bool measured = false; };
	limen::stl::vector<Metrics> fonts;

	// small text without an outline is drawn from glyphs rasterized at its size (signed distances blur and thin out there)
	const float BITMAP_BELOW = 20.5f;
	pod::GlyphSettings settingsOf( int font, uint16_t pixels, bool sharp = false ) {
		pod::GlyphSettings settings = ::faceOf( font );
		if ( pixels ) { settings.size = pixels; settings.spread = 0; settings.padding = { 1, 1 }; settings.sharp = sharp; }
		return settings;
	}
	const Metrics& metricsOf( int font ) {
		if ( ::fonts.size() < ::faces.size() ) ::fonts.resize( ::faces.size() );
		auto& m = ::fonts[font];
		if ( m.measured ) return m;
		m.measured = true;
		const auto face = ::faceOf( font );
		if ( const auto* h = limen::glyph::metrics( 'H', face ) ) m.cap = (float) h->bearing.y;
		if ( const auto* s = limen::glyph::metrics( ' ', face ) ) m.space = (float) s->advance.x;
		if ( m.cap <= 0.0f ) m.cap = face.size * 0.7f;
		if ( m.space <= 0.0f ) m.space = face.size * 0.3f;
		return m;
	}
	// lays out a string from `at`; with `out` the glyphs are added to it. Returns its size
	pod::Vector2f layout( const pod::Vector2f& at, const limen::stl::string& string, const limen::gui::Style& style, limen::stl::vector<Item>* out ) {
		const int font = style.font >= 0 && style.font < (int) ::faces.size() ? style.font : style.mono ? 1 : 0;
		const auto& m = metricsOf( font );
		const float scale = style.size / (float) ::faceOf( font ).size;
		const float line = std::ceil( style.size * 1.25f );
		const float cap = m.cap * scale;
		// (a backend with no signed distances has every glyph rasterized at its size)
		const uint16_t pixels = ( !limen::renderer::caps().overlayShapes || ( style.outline <= 0.0f && ( style.size < BITMAP_BELOW || style.sharp ) ) ) ? (uint16_t) std::max( 6l, std::lround( style.size ) ) : 0;
		const auto settings = settingsOf( font, pixels, style.sharp );
		const float glyphScale = style.size / (float) settings.size;
		float x = at.x, baseline = at.y + ( line - cap ) * 0.5f + cap, width = 0.0f;
		size_t lines = 1;
		const size_t first = out ? out->size() : 0;
		for ( char raw : string ) {
			uint64_t c = (uint8_t) raw;
			if ( c == '\n' ) { width = std::max( width, x - at.x ); x = at.x; baseline += line; ++lines; continue; }
			if ( c == '\t' ) { x += m.space * scale * 4.0f; continue; }
			if ( c == ' ' ) { x += m.space * scale; continue; }
			if ( c < 32 || c > 126 ) c = '?';
			const auto* g = limen::glyph::metrics( c, settings );
			if ( !g ) continue;
			if ( out ) {
				Item item;
				// the glyph's image is padded on every side: its top-left is the padding before where the font puts the glyph
				pod::Vector2f corner = { x + ( g->bearing.x - (float) settings.padding[0] ) * glyphScale, baseline - ( g->bearing.y + (float) settings.padding[1] ) * glyphScale };
				if ( pixels ) corner = { std::round( corner.x ), std::round( corner.y ) };
				item.box = { corner.x, corner.y, g->size.x * glyphScale, g->size.y * glyphScale };
				item.color = style.color; item.clip = clipping; item.font = font; item.pixels = pixels; item.sharp = style.sharp && pixels; item.code = c;
				out->emplace_back( item );
			}
			x += g->advance.x * glyphScale;
		}
		width = std::max( width, x - at.x );
		// an outline is drawn under every glyph of the string, or each glyph's edge covers its neighbour's fill
		if ( out && style.outline > 0.0f ) {
			const size_t last = out->size();
			for ( size_t i = first; i < last; ++i ) { Item edge = (*out)[i]; edge.outline = style.outline; out->emplace_back( edge ); }
			std::rotate( out->begin() + first, out->begin() + last, out->end() );
		}
		return { width, line * lines };
	}
	// cuts a convex shape's corners (and their uvs) to the clip, a half-plane at a time: what is left, 0 to n + 4 corners
	limen::stl::vector<Corner> cutPolygon( const Corner* corners, size_t n, const pod::Vector4f& clip ) {
		limen::stl::vector<Corner> poly( corners, corners + n ), next;
		if ( clip.z < 0.0f ) return poly;
		// (inside: x >= clip.x, x <= clip.x + w, y >= clip.y, y <= clip.y + h)
		const auto side = [&]( const Corner& c, int edge ) {
			switch ( edge ) { case 0: return c.p.x - clip.x; case 1: return clip.x + clip.z - c.p.x; case 2: return c.p.y - clip.y; default: return clip.y + clip.w - c.p.y; }
		};
		for ( int edge = 0; edge < 4 && !poly.empty(); ++edge ) {
			next.clear();
			for ( size_t i = 0; i < poly.size(); ++i ) {
				const auto& a = poly[i];
				const auto& b = poly[( i + 1 ) % poly.size()];
				const float da = side( a, edge ), db = side( b, edge );
				if ( da >= 0.0f ) next.emplace_back( a );
				if ( ( da >= 0.0f ) != ( db >= 0.0f ) ) {
					const float t = da / ( da - db );
					next.emplace_back( Corner{ a.p + ( b.p - a.p ) * t, a.uv + ( b.uv - a.uv ) * t, a.c + ( b.c - a.c ) * t } );
				}
			}
			poly.swap( next );
		}
		return poly;
	}
	// cuts a box (and its uvs) to the clip; false when nothing is left
	bool cut( pod::Vector4f& box, pod::Vector4f& uv, const pod::Vector4f& clip ) {
		if ( clip.z < 0.0f ) return true;
		const float x0 = std::max( box.x, clip.x ), y0 = std::max( box.y, clip.y );
		const float x1 = std::min( box.x + box.z, clip.x + clip.z ), y1 = std::min( box.y + box.w, clip.y + clip.w );
		if ( x1 <= x0 || y1 <= y0 ) return false;
		const float u0 = uv.x + ( uv.z - uv.x ) * ( x0 - box.x ) / box.z, u1 = uv.x + ( uv.z - uv.x ) * ( x1 - box.x ) / box.z;
		const float v0 = uv.y + ( uv.w - uv.y ) * ( y0 - box.y ) / box.w, v1 = uv.y + ( uv.w - uv.y ) * ( y1 - box.y ) / box.w;
		box = { x0, y0, x1 - x0, y1 - y0 }; uv = { u0, v0, u1, v1 };
		return true;
	}
	void releaseImmediate() {
		limen::renderer::destroyTexture( ::glyphs ); ::glyphs = 0;
		for ( auto& [ _, p ] : ::pictures ) limen::renderer::destroyTexture( p.texture );
		::pictures.clear(); ::framed.clear();
	}
}

// asked in Gui pixels, kept in the screen's (a glyph is rasterized at the size it is drawn at)
namespace {
	limen::gui::Style scaled( const limen::gui::Style& style, float s ) { auto out = style; out.size *= s; return out; }
}
void limen::gui::rect( const pod::Vector4f& box, const pod::Vector4f& color ) {
	if ( box.z <= 0.0f || box.w <= 0.0f || color.w <= 0.0f ) return;
	const float s = limen::gui::scale();
	std::lock_guard<std::mutex> lock( ::mutex );
	Item item; item.box = box * s; item.color = color; item.clip = ::clipping;
	::frame.emplace_back( item );
}
void limen::gui::rounded( const pod::Vector4f& box, const pod::Vector4f& color, float radius, float width ) {
	if ( radius <= 0.0f && width <= 0.0f ) return limen::gui::rect( box, color );
	if ( box.z <= 0.0f || box.w <= 0.0f || color.w <= 0.0f ) return;
	const float s = limen::gui::scale();
	std::lock_guard<std::mutex> lock( ::mutex );
	Item item; item.box = box * s; item.color = color; item.clip = ::clipping;
	item.round = std::min( std::max( 0.0f, radius ) * s, std::min( item.box.z, item.box.w ) * 0.5f ); item.ring = std::max( 0.0f, width ) * s;
	::frame.emplace_back( item );
}
void limen::gui::quad( const pod::Vector2f& a, const pod::Vector2f& b, const pod::Vector2f& c, const pod::Vector2f& d, const pod::Vector4f& color ) {
	if ( color.w <= 0.0f ) return;
	const float s = limen::gui::scale();
	std::lock_guard<std::mutex> lock( ::mutex );
	Item item; item.quad = true; item.color = color; item.clip = ::clipping;
	item.corners[0] = a * s; item.corners[1] = b * s; item.corners[2] = c * s; item.corners[3] = d * s;
	::frame.emplace_back( item );
}
void limen::gui::gradient( const pod::Vector4f& box, const pod::Vector4f colors[4] ) {
	if ( box.z <= 0.0f || box.w <= 0.0f ) return;
	const float s = limen::gui::scale();
	std::lock_guard<std::mutex> lock( ::mutex );
	Item item; item.quad = true; item.shaded = true; item.clip = ::clipping;
	item.corners[0] = pod::Vector2f{ box.x, box.y } * s; item.corners[1] = pod::Vector2f{ box.x + box.z, box.y } * s;
	item.corners[2] = pod::Vector2f{ box.x + box.z, box.y + box.w } * s; item.corners[3] = pod::Vector2f{ box.x, box.y + box.w } * s;
	for ( int i = 0; i < 4; ++i ) item.colors[i] = colors[i];
	::frame.emplace_back( item );
}
void limen::gui::line( const pod::Vector2f& a, const pod::Vector2f& b, float width, const pod::Vector4f& color ) {
	const pod::Vector2f along = b - a;
	const float length = std::sqrt( along.x * along.x + along.y * along.y );
	if ( length <= 1.0e-4f ) return;
	const pod::Vector2f side = pod::Vector2f{ -along.y, along.x } * ( width * 0.5f / length );
	limen::gui::quad( a + side, b + side, b - side, a - side, color );
}
void limen::gui::image( const pod::Vector4f& box, const limen::stl::string& filename, const pod::Vector4f& uv, const pod::Vector4f& color, float turn, const pod::Vector2f& pivot ) {
	if ( box.z <= 0.0f || box.w <= 0.0f || color.w <= 0.0f || !::picture( filename ) ) return;
	const float s = limen::gui::scale();
	std::lock_guard<std::mutex> lock( ::mutex );
	const int slot = ::slotOf( filename );
	if ( !slot ) return;
	Item item; item.color = color; item.clip = ::clipping; item.image = slot; item.uv = uv;
	if ( turn == 0.0f ) { item.box = box * s; ::frame.emplace_back( item ); return; }
	// turned about its pivot: a quad
	const float r = turn * 3.14159265358979f / 180.0f, c = std::cos( r ), sn = std::sin( r );
	const pod::Vector2f centre = { box.x + box.z * pivot.x, box.y + box.w * pivot.y };
	const pod::Vector2f corners[4] = { { box.x, box.y }, { box.x + box.z, box.y }, { box.x + box.z, box.y + box.w }, { box.x, box.y + box.w } };
	const pod::Vector2f uvs[4] = { { uv.x, uv.y }, { uv.z, uv.y }, { uv.z, uv.w }, { uv.x, uv.w } };
	item.quad = true;
	for ( int i = 0; i < 4; ++i ) {
		const pod::Vector2f d = corners[i] - centre;
		item.corners[i] = pod::Vector2f{ centre.x + d.x * c - d.y * sn, centre.y + d.x * sn + d.y * c } * s;
		item.uvs[i] = uvs[i];
	}
	::frame.emplace_back( item );
}
void limen::gui::lost() {
	std::lock_guard<std::mutex> lock( ::mutex );
	::glyphs = 0;
	for ( auto& [ _, p ] : ::pictures ) { p.texture = 0; if ( p.given.pixels.empty() ) p.tried = false; }
}
pod::Vector2f limen::gui::imageSize( const limen::stl::string& filename ) {
	const auto* p = ::picture( filename );
	return p ? p->size : pod::Vector2f{};
}
void limen::gui::image( const limen::stl::string& name, const uint8_t* rgba, const pod::Vector2ui& size ) {
	if ( name.empty() || !rgba || size.x == 0 || size.y == 0 ) return;
	auto& p = ::pictures[name];
	limen::image::load( p.given, rgba, size, 8, 4 );
	if ( p.texture ) limen::renderer::updateTexture( p.texture, p.given ); // (a frame in flight keeps the one it draws)
	else p.texture = limen::renderer::createTexture( p.given );
	p.size = { (float) size.x, (float) size.y };
	p.tried = true;
}
void limen::gui::triangles( const limen::stl::vector<Vertex>& vertices, const limen::stl::vector<uint32_t>& indices, const limen::stl::string& image, const pod::Vector4f& clip ) {
	if ( vertices.empty() || indices.size() < 3 ) return;
	if ( !image.empty() && !::picture( image ) ) return;
	std::lock_guard<std::mutex> lock( ::mutex );
	Item item;
	// cut to both
	const auto& a = clip, & b = ::clipping;
	if ( a.z < 0.0f ) item.clip = b;
	else if ( b.z < 0.0f ) item.clip = a;
	else {
		const float x0 = std::max( a.x, b.x ), y0 = std::max( a.y, b.y ), x1 = std::min( a.x + a.z, b.x + b.z ), y1 = std::min( a.y + a.w, b.y + b.w );
		item.clip = { x0, y0, std::max( 0.0f, x1 - x0 ), std::max( 0.0f, y1 - y0 ) };
	}
	if ( !image.empty() && !( item.image = ::slotOf( image ) ) ) return;
	item.batch = (int) ::batches.size();
	auto& batch = ::batches.emplace_back();
	batch.corners.reserve( vertices.size() );
	for ( const auto& v : vertices ) batch.corners.emplace_back( Corner{ v.position, image.empty() ? pod::Vector2f{ -1, -1 } : v.uv, v.color } );
	batch.indices = indices;
	::frame.emplace_back( item );
}
pod::Vector2f limen::gui::text( const pod::Vector2f& at, const limen::stl::string& string, const Style& style ) {
	const float s = limen::gui::scale();
	std::lock_guard<std::mutex> lock( ::mutex );
	return ::layout( at * s, string, ::scaled( style, s ), &::frame ) / s;
}
pod::Vector2f limen::gui::measure( const limen::stl::string& string, const Style& style ) {
	const float s = limen::gui::scale();
	std::lock_guard<std::mutex> lock( ::mutex );
	return ::layout( {}, string, ::scaled( style, s ), NULL ) / s;
}
float limen::gui::lineHeight( const Style& style ) { const float s = limen::gui::scale(); return std::ceil( style.size * s * 1.25f ) / s; }
void limen::gui::clip( const pod::Vector4f& box ) { const float s = limen::gui::scale(); std::lock_guard<std::mutex> lock( ::mutex ); ::clipping = box * s; }
void limen::gui::unclip() { std::lock_guard<std::mutex> lock( ::mutex ); ::clipping = { 0, 0, -1, -1 }; }
pod::Vector4f limen::gui::clipping() { const float s = limen::gui::scale(); std::lock_guard<std::mutex> lock( ::mutex ); return ::clipping.z < 0.0f ? ::clipping : ::clipping / s; }

namespace {
	// a round box's outline from its top left corner's arc on, `segments` a corner (screen y is down: the top left's goes from left to up)
	void roundOutline( const pod::Vector4f& box, float radius, size_t segments, limen::stl::vector<pod::Vector2f>& out ) {
		out.clear();
		radius = std::min( std::max( 0.0f, radius ), std::min( box.z, box.w ) * 0.5f );
		const pod::Vector2f centres[4] = { { box.x + radius, box.y + radius }, { box.x + box.z - radius, box.y + radius }, { box.x + box.z - radius, box.y + box.w - radius }, { box.x + radius, box.y + box.w - radius } };
		for ( int c = 0; c < 4; ++c ) for ( size_t k = 0; k <= segments; ++k ) {
			const float a = ( 180.0f + 90.0f * c + 90.0f * k / segments ) * 3.14159265358979f / 180.0f;
			out.emplace_back( centres[c] + pod::Vector2f{ std::cos( a ), std::sin( a ) } * radius );
		}
	}
}
// the frame's items as triangles for the renderer's overlay: what it cannot draw itself (signed distances, round boxes) as plain ones
void limen::gui::flush() {
	limen::stl::vector<Item> items;
	limen::stl::vector<Batch> batches;
	limen::stl::vector<limen::stl::string> images;
	{
		std::lock_guard<std::mutex> lock( ::mutex );
		items.swap( ::frame );
		batches.swap( ::batches );
		::clipping = { 0, 0, -1, -1 };
		images.swap( ::framed );
	}
	if ( !::initialized ) return;
	const bool shapes = limen::renderer::caps().overlayShapes;

	// every glyph asked for in the atlas (with signed distances the printable ones up front, so it is rarely rebuilt), and the white tile
	bool dirty = false;
	if ( !limen::atlas::has( ::atlas, ::WHITE ) ) {
		pod::Image white;
		const limen::stl::vector<uint8_t> texels( 4 * 4 * 4, 255 );
		limen::image::load( white, texels.data(), { 4, 4 }, 8, 4 );
		limen::atlas::add( ::atlas, white, ::WHITE );
		dirty = true;
	}
	limen::stl::map<std::tuple<int, uint16_t, bool>, limen::stl::vector<pod::GlyphBox>> wanted; // by font and size (and sharpness)
	if ( shapes ) for ( int font = (int) ::seeded; font < (int) ::faces.size(); ++font ) for ( uint64_t c = 33; c < 127; ++c ) { pod::GlyphBox g; g.code = c; wanted[{ font, 0, false }].emplace_back( g ); limen::glyph::metrics( c, ::faceOf( font ) ); }
	::seeded = ::faces.size();
	for ( const auto& item : items ) if ( item.font >= 0 ) { pod::GlyphBox g; g.code = item.code; wanted[{ item.font, item.pixels, item.sharp }].emplace_back( g ); }
	bool packed = false;
	for ( const auto& [ key, boxes ] : wanted ) { const bool generated = limen::glyph::generateAtlas( boxes, settingsOf( std::get<0>( key ), std::get<1>( key ), std::get<2>( key ) ), ::atlas ); packed = packed || generated; }
	if ( dirty && !packed ) limen::atlas::generate( ::atlas );
	if ( dirty || packed || !::glyphs ) {
		if ( ::glyphs ) limen::renderer::updateTexture( ::glyphs, ::atlas.image );
		else ::glyphs = limen::renderer::createTexture( ::atlas.image, limen::renderer::TextureUsage::COVERAGE );
	}
	limen::stl::vector<limen::renderer::TextureId> textures = { ::glyphs };
	for ( const auto& name : images ) { auto it = ::pictures.find( name ); textures.emplace_back( it != ::pictures.end() ? it->second.texture : 0 ); }

	const pod::Vector2f white = limen::atlas::mapUv( ::atlas, pod::Vector2f{ 0.5f, 0.5f }, ::WHITE );
	limen::stl::vector<limen::renderer::OverlayVertex> vertices;
	limen::stl::vector<uint32_t> indices;
	vertices.reserve( items.size() * 4 ); indices.reserve( items.size() * 6 );
	const auto fan = [&]( const limen::stl::vector<Corner>& poly, const pod::Vector2f& style ) {
		if ( poly.size() < 3 ) return;
		const uint32_t i = (uint32_t) vertices.size();
		for ( const auto& k : poly ) vertices.emplace_back( limen::renderer::OverlayVertex{ k.p, k.uv, k.c, style, {} } );
		for ( uint32_t k = 1; k + 1 < (uint32_t) poly.size(); ++k ) indices.insert( indices.end(), { i, i + k, i + k + 1 } ); // (a fan: what is left of a convex shape is convex)
	};
	const auto box = [&]( pod::Vector4f b, pod::Vector4f uv, const pod::Vector4f& color, const pod::Vector4f& clip, const pod::Vector2f& style, const pod::Vector4f& shape ) {
		if ( !::cut( b, uv, clip ) ) return;
		const uint32_t i = (uint32_t) vertices.size();
		vertices.emplace_back( limen::renderer::OverlayVertex{ { b.x, b.y }, { uv.x, uv.y }, color, style, shape } );
		vertices.emplace_back( limen::renderer::OverlayVertex{ { b.x + b.z, b.y }, { uv.z, uv.y }, color, style, shape } );
		vertices.emplace_back( limen::renderer::OverlayVertex{ { b.x + b.z, b.y + b.w }, { uv.z, uv.w }, color, style, shape } );
		vertices.emplace_back( limen::renderer::OverlayVertex{ { b.x, b.y + b.w }, { uv.x, uv.w }, color, style, shape } );
		indices.insert( indices.end(), { i, i + 1, i + 2, i, i + 2, i + 3 } );
	};
	limen::stl::vector<pod::Vector2f> outer, inner;
	for ( const auto& item : items ) {
		const pod::Vector2f imaged = item.image > 0 ? pod::Vector2f{ 4.0f, (float) item.image } : pod::Vector2f{ 0, 0 };
		if ( item.batch >= 0 ) {
			const auto& batch = batches[item.batch];
			const auto& c = item.clip;
			const auto in = [&]( const Corner& k ) { return c.z < 0.0f || ( k.p.x >= c.x && k.p.y >= c.y && k.p.x <= c.x + c.z && k.p.y <= c.y + c.w ); };
			for ( size_t t = 0; t + 2 < batch.indices.size(); t += 3 ) {
				Corner tri[3] = { batch.corners[batch.indices[t]], batch.corners[batch.indices[t + 1]], batch.corners[batch.indices[t + 2]] };
				if ( item.image <= 0 ) for ( auto& k : tri ) k.uv = white;
				// (most are inside their clip: as they are)
				if ( in( tri[0] ) && in( tri[1] ) && in( tri[2] ) ) {
					const uint32_t i = (uint32_t) vertices.size();
					for ( const auto& k : tri ) vertices.emplace_back( limen::renderer::OverlayVertex{ k.p, k.uv, k.c, imaged, {} } );
					indices.insert( indices.end(), { i, i + 1, i + 2 } );
					continue;
				}
				fan( ::cutPolygon( tri, 3, c ), imaged );
			}
			continue;
		}
		if ( item.quad ) {
			Corner corners[4];
			for ( int k = 0; k < 4; ++k ) corners[k] = { item.corners[k], item.image > 0 ? item.uvs[k] : white, item.shaded ? item.colors[k] : item.color };
			fan( ::cutPolygon( corners, 4, item.clip ), imaged );
			continue;
		}
		if ( item.round > 0.0f || item.ring > 0.0f ) {
			// its uvs from its middle, in pixels (cut with it): the backend's shape
			if ( shapes ) { box( item.box, { -item.box.z * 0.5f, -item.box.w * 0.5f, item.box.z * 0.5f, item.box.w * 0.5f }, item.color, item.clip, { 5.0f, 0.0f }, { item.box.z * 0.5f, item.box.w * 0.5f, item.round, item.ring } ); continue; }
			// cut into triangles: a fan when filled, a quad a step of its edge when a ring (each convex, so each can be cut to the clip)
			const size_t segments = item.round < 0.5f ? 1 : (size_t) std::min( 8.0f, std::max( 2.0f, std::ceil( item.round / 3.0f ) ) );
			::roundOutline( item.box, item.round, segments, outer );
			const pod::Vector4f hole = { item.box.x + item.ring, item.box.y + item.ring, item.box.z - item.ring * 2.0f, item.box.w - item.ring * 2.0f };
			limen::stl::vector<Corner> poly;
			if ( item.ring <= 0.0f || hole.z <= 0.0f || hole.w <= 0.0f ) {
				for ( const auto& p : outer ) poly.emplace_back( Corner{ p, white, item.color } );
				fan( ::cutPolygon( poly.data(), poly.size(), item.clip ), { 0, 0 } );
				continue;
			}
			::roundOutline( hole, item.round - item.ring, segments, inner );
			for ( size_t k = 0; k < outer.size(); ++k ) {
				const size_t n = ( k + 1 ) % outer.size();
				const Corner quad[4] = { { outer[k], white, item.color }, { outer[n], white, item.color }, { inner[n], white, item.color }, { inner[k], white, item.color } };
				fan( ::cutPolygon( quad, 4, item.clip ), { 0, 0 } );
			}
			continue;
		}
		if ( item.font >= 0 ) {
			const auto hash = FMT_FORMAT( "{}", limen::glyph::hashSettings( item.code, settingsOf( item.font, item.pixels, item.sharp ) ) );
			const auto a = limen::atlas::mapUv( ::atlas, pod::Vector2f{ 0, 0 }, hash ), b = limen::atlas::mapUv( ::atlas, pod::Vector2f{ 1, 1 }, hash );
			const pod::Vector4f uv = { a.x, a.y, b.x, b.y };
			if ( shapes || item.outline <= 0.0f ) { box( item.box, uv, item.color, item.clip, { item.pixels ? 3.0f : item.outline > 0.0f ? 2.0f : 1.0f, item.outline }, {} ); continue; }
			// the dark edge with no signed distances: the glyph again around it, as far as the shader's edge reaches (2.4 texels of 64 an outline)
			const float o = std::max( 1.0f, std::round( item.outline * 2.4f * item.pixels / 64.0f ) );
			const pod::Vector4f dark = { 0, 0, 0, item.color.w };
			for ( int dy = -1; dy <= 1; ++dy ) for ( int dx = -1; dx <= 1; ++dx ) if ( dx || dy ) box( { item.box.x + dx * o, item.box.y + dy * o, item.box.z, item.box.w }, uv, dark, item.clip, { 3.0f, 0.0f }, {} );
			continue;
		}
		if ( item.image > 0 ) { box( item.box, item.uv, item.color, item.clip, imaged, {} ); continue; }
		box( item.box, { white.x, white.y, white.x, white.y }, item.color, item.clip, { 0, 0 }, {} );
	}
	limen::renderer::overlay( limen::renderer::Overlay{ vertices, indices, textures } );
}
#else
void limen::gui::rect( const pod::Vector4f&, const pod::Vector4f& ) {}
void limen::gui::rounded( const pod::Vector4f&, const pod::Vector4f&, float, float ) {}
void limen::gui::gradient( const pod::Vector4f&, const pod::Vector4f[4] ) {}
void limen::gui::quad( const pod::Vector2f&, const pod::Vector2f&, const pod::Vector2f&, const pod::Vector2f&, const pod::Vector4f& ) {}
void limen::gui::line( const pod::Vector2f&, const pod::Vector2f&, float, const pod::Vector4f& ) {}
pod::Vector2f limen::gui::text( const pod::Vector2f&, const limen::stl::string&, const Style& ) { return {}; }
pod::Vector2f limen::gui::measure( const limen::stl::string&, const Style& ) { return {}; }
float limen::gui::lineHeight( const Style& style ) { return style.size * 1.25f; }
void limen::gui::clip( const pod::Vector4f& ) {}
void limen::gui::unclip() {}
pod::Vector4f limen::gui::clipping() { return { 0, 0, -1, -1 }; }
void limen::gui::flush() {}
void limen::gui::image( const pod::Vector4f&, const limen::stl::string&, const pod::Vector4f&, const pod::Vector4f&, float, const pod::Vector2f& ) {}
pod::Vector2f limen::gui::imageSize( const limen::stl::string& ) { return {}; }
void limen::gui::image( const limen::stl::string&, const uint8_t*, const pod::Vector2ui& ) {}
void limen::gui::triangles( const limen::stl::vector<Vertex>&, const limen::stl::vector<uint32_t>&, const limen::stl::string&, const pod::Vector4f& ) {}
namespace { void releaseImmediate() {} }
#endif
