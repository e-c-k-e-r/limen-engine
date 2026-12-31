// over the scene: captions and hints, words in the lower middle each for a while (limen::gui::caption, hint), and fades (limen::gui::fade)
#include <limen/engine/gui/gui.h>
#include <limen/engine/gui/panel.h>
#include <limen/utils/time/time.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/init/init.h>
#include <limen/utils/io/inputs.h>

#include <algorithm>
#include <cstdlib>
#include <mutex>

namespace {
	struct Run { limen::stl::string text; pod::Vector4f color = { 1, 1, 1, 1 }; bool breaks = false; };
	struct Caption { limen::stl::vector<Run> runs; double until = 0.0; };
	std::mutex captioning;
	limen::stl::vector<Caption> captions;
	struct { limen::stl::string text; double until = -1.0; } shownHint; // (until < 0: until taken away)
	// a fade: its colour, from when, how long to it (or from it, held first), held, kept
	struct Fade { pod::Vector4f color; double start = 0.0; float seconds = 0.0f, hold = 0.0f; bool in = false, stays = false; };
	limen::stl::vector<Fade> fades;
	// how much of its colour covers the screen now; < 0: done (Source's view_effects.cpp's FadeCalculate)
	float coverOf( const Fade& f, double now ) {
		const double t = now - f.start;
		if ( f.in ) {
			if ( t < f.hold ) return 1.0f;
			if ( t >= f.hold + f.seconds ) return -1.0f;
			return f.seconds > 0.0f ? 1.0f - (float) ( ( t - f.hold ) / f.seconds ) : -1.0f;
		}
		if ( t < f.seconds ) return f.seconds > 0.0f ? (float) ( t / f.seconds ) : 1.0f;
		if ( f.stays || t < f.seconds + f.hold ) return 1.0f;
		return -1.0f;
	}
	// %+action%: the key bound to it, as the device in use names it
	limen::stl::string promptsOf( limen::stl::string text ) {
		for ( size_t at = text.find( "%+" ); at != limen::stl::string::npos; at = text.find( "%+", at + 1 ) ) {
			const size_t end = text.find( '%', at + 2 );
			if ( end == limen::stl::string::npos ) break;
			const auto action = "+" + limen::string::lowercase( text.substr( at + 2, end - at - 2 ) );
			limen::stl::string key;
			for ( const auto& [ bound, command ] : limen::inputs::binds() ) if ( limen::string::lowercase( command ) == action ) { key = limen::inputs::label( bound ); break; }
			if ( key.empty() ) key = action.substr( 1 );
			text.replace( at, end - at + 1, "[" + key + "]" );
		}
		return text;
	}

	// Source's caption tags: <clr:r,g,b> (and <playerclr:a:b>, its first) colours what follows, <cr> breaks the line, the rest are dropped
	limen::stl::vector<Run> runsOf( const limen::stl::string& text ) {
		limen::stl::vector<Run> runs( 1 );
		for ( size_t i = 0; i < text.size(); ) {
			if ( text[i] != '<' ) { runs.back().text += text[i++]; continue; }
			const size_t close = text.find( '>', i );
			if ( close == limen::stl::string::npos ) { runs.back().text += text.substr( i ); break; }
			const auto tag = limen::string::lowercase( text.substr( i + 1, close - i - 1 ) );
			i = close + 1;
			if ( tag == "cr" ) { auto color = runs.back().color; runs.push_back( { "", color, true } ); continue; }
			if ( tag.starts_with( "clr:" ) || tag.starts_with( "playerclr:" ) ) {
				const auto parts = limen::string::split( tag.substr( tag.find( ':' ) + 1 ), "," );
				if ( parts.size() >= 3 ) {
					const pod::Vector4f color = { std::atoi( parts[0].c_str() ) / 255.0f, std::atoi( parts[1].c_str() ) / 255.0f, std::atoi( parts[2].c_str() ) / 255.0f, 1.0f };
					runs.push_back( { "", color, false } );
				}
			}
		}
		return runs;
	}
	// words laid out in lines no wider than `widest`, each word its run's colour; returns the lines' words with their places
	struct Word { limen::stl::string text; pod::Vector4f color; float x = 0.0f; };
	limen::stl::vector<limen::stl::vector<Word>> layout( const limen::stl::vector<Run>& runs, float widest, const limen::gui::Style& style ) {
		limen::stl::vector<limen::stl::vector<Word>> lines( 1 );
		const float space = limen::gui::measure( " ", style ).x;
		float x = 0.0f;
		for ( const auto& run : runs ) {
			if ( run.breaks && !lines.back().empty() ) { lines.emplace_back(); x = 0.0f; }
			for ( const auto& word : limen::string::split( run.text, " " ) ) {
				if ( word.empty() ) continue;
				const float w = limen::gui::measure( word, style ).x;
				if ( x > 0.0f && x + w > widest ) { lines.emplace_back(); x = 0.0f; }
				lines.back().push_back( { word, run.color, x } );
				x += w + space;
			}
		}
		return lines;
	}
	float widthOf( const limen::stl::vector<Word>& line, const limen::gui::Style& style ) { return line.empty() ? 0.0f : line.back().x + limen::gui::measure( line.back().text, style ).x; }

	void draw() {
		// the fades first, under the words: each its colour as much as it covers
		{
			limen::stl::vector<Fade> covering;
			{
				std::lock_guard<std::mutex> lock( ::captioning );
				std::erase_if( ::fades, []( const Fade& f ) { return ::coverOf( f, limen::time::current ) < 0.0f; } );
				covering = ::fades;
			}
			const auto screen = limen::gui::screen();
			for ( const auto& f : covering ) {
				const float cover = std::clamp( ::coverOf( f, limen::time::current ), 0.0f, 1.0f ) * f.color.w;
				if ( cover > 0.0f ) limen::gui::rect( { 0, 0, screen.x, screen.y }, { f.color.x, f.color.y, f.color.z, cover } );
			}
		}
		limen::stl::vector<Caption> shown;
		limen::stl::string hint;
		{
			std::lock_guard<std::mutex> lock( ::captioning );
			std::erase_if( ::captions, []( const Caption& c ) { return c.until <= limen::time::current; } );
			shown = ::captions;
			if ( ::shownHint.until >= 0.0 && ::shownHint.until <= limen::time::current ) ::shownHint = {};
			hint = ::shownHint.text;
		}
		const auto screen = limen::gui::screen();
		const limen::gui::Style style = { .size = 22.0f, .outline = 0.6f };
		const float pad = 12.0f, line = limen::gui::lineHeight( style ), widest = std::max( 300.0f, screen.x * 0.6f );
		// the captions: one box over all of them, the newest at its bottom; none over a menu (a modal Gui owns the screen: the log book, the pause
		// menu, a dialogue's own box), their time running on beneath it
		if ( !shown.empty() && !limen::gui::modal() ) {
			limen::stl::vector<limen::stl::vector<Word>> lines;
			for ( const auto& caption : shown ) for ( auto& each : ::layout( caption.runs, widest, style ) ) if ( !each.empty() ) lines.emplace_back( std::move( each ) );
			if ( lines.size() > 6 ) lines.erase( lines.begin(), lines.end() - 6 );
			float w = 0.0f;
			for ( const auto& each : lines ) w = std::max( w, ::widthOf( each, style ) );
			const float h = line * lines.size();
			const pod::Vector4f box = { ( screen.x - w ) * 0.5f - pad, screen.y * 0.86f - h - pad, w + pad * 2, h + pad * 2 };
			limen::gui::rounded( box, { 0, 0, 0, 0.55f }, 6.0f );
			float y = box.y + pad;
			for ( const auto& each : lines ) {
				const float left = ( screen.x - ::widthOf( each, style ) ) * 0.5f;
				for ( const auto& word : each ) limen::gui::text( { left + word.x, y }, word.text, { .size = style.size, .color = word.color, .outline = style.outline } );
				y += line;
			}
		}
		// the hint, above where the captions are
		if ( !hint.empty() ) {
			const limen::gui::Style small = { .size = 20.0f, .color = { 1.0f, 0.85f, 0.4f, 1.0f }, .outline = 0.6f };
			const auto size = limen::gui::measure( hint, small );
			const pod::Vector4f box = { ( screen.x - size.x ) * 0.5f - pad, screen.y * 0.62f, size.x + pad * 2, size.y + pad };
			limen::gui::rounded( box, { 0, 0, 0, 0.45f }, 6.0f );
			limen::gui::text( { box.x + pad, box.y + pad * 0.5f }, hint, small );
		}
	}
	// drawn each frame from the start (what asks for one may be on any thread: the overlays are the Gui's)
	static limen::init::Registration captionsOverlay( []{ limen::gui::overlay( "captions", ::draw ); }, []{ limen::gui::overlay( "captions", {} ); } );
}

void limen::gui::caption( const limen::stl::string& text, float seconds ) {
	if ( text.empty() ) return;
	{
		std::lock_guard<std::mutex> lock( ::captioning );
		::captions.push_back( { ::runsOf( text ), limen::time::current + std::max( 0.5f, seconds ) } );
		if ( ::captions.size() > 4 ) ::captions.erase( ::captions.begin() );
	}
}
void limen::gui::hint( const limen::stl::string& text, float seconds ) {
	{
		std::lock_guard<std::mutex> lock( ::captioning );
		::shownHint.text = ::promptsOf( text );
		::shownHint.until = text.empty() || seconds <= 0.0f ? -1.0 : limen::time::current + seconds;
	}
}
void limen::gui::clearShown() {
	std::lock_guard<std::mutex> lock( ::captioning );
	::captions.clear();
	::shownHint = {};
	std::erase_if( ::fades, []( const Fade& f ) { return !f.stays; } );
}
void limen::gui::fade( const pod::Vector4f& color, float seconds, float hold, bool in, bool stays ) {
	std::lock_guard<std::mutex> lock( ::captioning );
	if ( in ) std::erase_if( ::fades, []( const Fade& f ) { return f.stays; } ); // (what fades in ends what was kept faded out)
	::fades.push_back( { color, limen::time::current, std::max( 0.0f, seconds ), std::max( 0.0f, hold ), in, stays } );
	if ( ::fades.size() > 8 ) ::fades.erase( ::fades.begin() );
}
