#include <limen/engine/gui/gui.h>
#include <limen/utils/io/console.h>
#include <limen/utils/io/inputs.h>
#include <limen/utils/time/time.h>
#include <limen/utils/string/ext.h>

#include <algorithm>

// the drop-down console: the log's tail and a line to type into, over everything, on the backquote key
namespace {
	struct {
		bool open = false;
		limen::stl::string line;
		size_t caret = 0; // bytes into the line
		limen::stl::vector<limen::stl::string> history; // what was typed here (limen::console::history has the socket's too)
		int browsing = -1; // where in the history Up/Down is
		limen::stl::string draft; // the line before browsing
		size_t scroll = 0; // lines up from the newest
		double typed = 0.0; // the caret shows while typing
		bool toggling = false; // the toggle's key is down: what it types is not typed
	} state;
	const void* OWNER = &state;
	const limen::gui::Style TEXT = { .size = 16.0f, .color = { 0.86f, 0.87f, 0.9f, 1 }, .mono = true };

	bool isKey( const limen::inputs::Event& e, const char* name ) { return e.type == limen::inputs::Event::KEY && limen::string::lowercase( e.text ) == limen::string::lowercase( name ); }
	// UTF-8: a character's start before / after a byte
	size_t back( const limen::stl::string& s, size_t at ) { if ( !at ) return 0; do --at; while ( at > 0 && ( (uint8_t) s[at] & 0xC0 ) == 0x80 ); return at; }
	size_t forward( const limen::stl::string& s, size_t at ) { if ( at >= s.size() ) return s.size(); do ++at; while ( at < s.size() && ( (uint8_t) s[at] & 0xC0 ) == 0x80 ); return at; }

	void complete() {
		const size_t space = state.line.find( ' ' );
		if ( space != limen::stl::string::npos && space < state.caret ) return; // only the command's name
		const auto prefix = state.line.substr( 0, state.caret );
		limen::stl::vector<limen::stl::string> matches;
		for ( const auto& [ name, _ ] : limen::console::commands ) if ( name.rfind( prefix, 0 ) == 0 ) matches.emplace_back( name );
		if ( matches.empty() ) return;
		std::sort( matches.begin(), matches.end() );
		limen::stl::string common = matches.front();
		for ( const auto& m : matches ) { size_t i = 0; while ( i < common.size() && i < m.size() && common[i] == m[i] ) ++i; common.resize( i ); }
		if ( matches.size() == 1 ) common += " ";
		else {
			limen::stl::string list;
			for ( const auto& m : matches ) list += ( list.empty() ? "" : "  " ) + m;
			limen::console::print( list );
		}
		state.line = common + state.line.substr( std::min( state.caret, state.line.size() ) );
		state.caret = common.size();
	}
	void browse( int step ) {
		const auto& history = state.history;
		if ( history.empty() ) return;
		if ( state.browsing < 0 ) { if ( step > 0 ) return; state.draft = state.line; state.browsing = (int) history.size(); }
		state.browsing = std::clamp( state.browsing + step, 0, (int) history.size() );
		state.line = state.browsing == (int) history.size() ? state.draft : history[state.browsing];
		if ( state.browsing == (int) history.size() ) state.browsing = -1;
		state.caret = state.line.size();
	}

	// what is shown of a log line, and its colour: a level's tag and the message, without where it was logged from
	void shown( const limen::stl::string& raw, limen::stl::string& text, pod::Vector4f& color ) {
		text = raw; color = TEXT.color;
		if ( raw.rfind( "> ", 0 ) == 0 ) { color = { 0.45f, 0.85f, 1.0f, 1 }; return; }
		if ( raw.rfind( "< ", 0 ) == 0 ) { color = { 0.65f, 0.75f, 0.65f, 1 }; return; }
		if ( raw.empty() || raw[0] != '[' ) return;
		const size_t tag = raw.find( ']' );
		const size_t message = raw.find( "]: " );
		const limen::stl::string level = tag != limen::stl::string::npos ? raw.substr( 1, tag - 1 ) : "";
		if ( message != limen::stl::string::npos ) text = raw.substr( message + 3 );
		if ( level.rfind( "ERROR", 0 ) == 0 ) { color = { 1.0f, 0.45f, 0.4f, 1 }; text = "error: " + text; }
		else if ( level.rfind( "WARNING", 0 ) == 0 ) { color = { 1.0f, 0.8f, 0.35f, 1 }; text = "warning: " + text; }
		else if ( level.rfind( "DEBUG", 0 ) == 0 ) color = { 0.55f, 0.57f, 0.62f, 1 };
	}
}

bool limen::gui::console::opened() { return ::state.open; }
void limen::gui::console::show( bool open ) {
	::state.open = open;
	if ( open ) limen::inputs::focus( OWNER );
	else limen::inputs::release( OWNER );
}

void limen::gui::console::tick() {
	for ( const auto& e : limen::inputs::events() ) {
		if ( isKey( e, "Tilde" ) ) {
			::state.toggling = e.pressed;
			if ( e.pressed && !e.repeat ) show( !::state.open );
			continue;
		}
		if ( !::state.open || limen::inputs::focused() != OWNER ) continue;
		if ( e.type == limen::inputs::Event::TEXT ) {
			// the toggle's own character (it can come a frame later, and repeats while the key is held)
			if ( ::state.toggling && ( e.text == "`" || e.text == "~" ) ) continue;
			::state.line.insert( std::min( ::state.caret, ::state.line.size() ), e.text );
			::state.caret += e.text.size(); ::state.browsing = -1; ::state.typed = limen::time::current;
			continue;
		}
		if ( !e.pressed ) continue;
		::state.typed = limen::time::current;
		auto& line = ::state.line; auto& caret = ::state.caret;
		if ( isKey( e, "Escape" ) ) show( false );
		else if ( isKey( e, "Enter" ) ) {
			if ( !line.empty() ) { if ( ::state.history.empty() || ::state.history.back() != line ) ::state.history.emplace_back( line ); limen::console::execute( line ); }
			line.clear(); caret = 0; ::state.browsing = -1; ::state.scroll = 0;
		}
		else if ( isKey( e, "BackSpace" ) ) { if ( caret > 0 ) { const size_t from = back( line, caret ); line.erase( from, caret - from ); caret = from; } }
		else if ( isKey( e, "Delete" ) ) { if ( caret < line.size() ) line.erase( caret, forward( line, caret ) - caret ); }
		else if ( isKey( e, "Left" ) ) caret = back( line, caret );
		else if ( isKey( e, "Right" ) ) caret = forward( line, caret );
		else if ( isKey( e, "Home" ) ) caret = 0;
		else if ( isKey( e, "End" ) ) caret = line.size();
		else if ( isKey( e, "Up" ) ) browse( -1 );
		else if ( isKey( e, "Down" ) ) browse( 1 );
		else if ( isKey( e, "PageUp" ) ) ::state.scroll += 10;
		else if ( isKey( e, "PageDown" ) ) ::state.scroll = ::state.scroll > 10 ? ::state.scroll - 10 : 0;
		else if ( isKey( e, "Tab" ) ) complete();
		else if ( e.ctrl && isKey( e, "U" ) ) { line.clear(); caret = 0; }
		else if ( e.ctrl && isKey( e, "L" ) ) limen::console::clear();
	}
	if ( !::state.open ) return;

	// drawing: the panel, the log from the bottom up, the line
	const auto size = limen::gui::screen();
	const float lineHeight = limen::gui::lineHeight( TEXT ), pad = 10.0f;
	const pod::Vector4f panel = { 0, 0, size.x, std::floor( size.y * 0.45f ) };
	limen::gui::rect( panel, { 0.035f, 0.04f, 0.055f, 0.92f } );
	limen::gui::rect( { 0, panel.w - 2, size.x, 2 }, { 0.9f, 0.6f, 0.2f, 1 } );

	const float inputY = panel.w - lineHeight - pad;
	limen::gui::rect( { 0, inputY - 4, size.x, lineHeight + 8 }, { 1, 1, 1, 0.05f } );
	const float promptWidth = limen::gui::text( { pad, inputY }, "> ", { .size = TEXT.size, .color = { 0.9f, 0.6f, 0.2f, 1 }, .mono = true } ).x;
	limen::gui::clip( { pad, inputY - 4, size.x - pad * 2, lineHeight + 8 } );
	limen::gui::text( { pad + promptWidth, inputY }, ::state.line, TEXT );
	if ( limen::time::current - ::state.typed < 0.6 || std::fmod( limen::time::current, 1.0 ) < 0.55 ) {
		const float x = pad + promptWidth + limen::gui::measure( ::state.line.substr( 0, ::state.caret ), TEXT ).x;
		limen::gui::rect( { x, inputY + 2, 2, lineHeight - 4 }, { 0.9f, 0.6f, 0.2f, 1 } );
	}
	limen::gui::unclip();

	// the log's tail, a line a row (an entry can be several)
	const size_t rows = (size_t) std::max( 1.0f, std::floor( ( inputY - pad * 2 ) / lineHeight ) );
	limen::stl::vector<limen::stl::string> lines;
	size_t total = 0;
	{
		std::lock_guard<std::mutex> lock( limen::console::logMutex() );
		const auto& log = limen::console::log;
		for ( size_t i = log.size(); i > 0 && lines.size() < rows + ::state.scroll; --i ) {
			auto parts = limen::string::split( log[i - 1], "\n" );
			for ( size_t j = parts.size(); j > 0 && lines.size() < rows + ::state.scroll; --j ) if ( !parts[j - 1].empty() ) lines.emplace_back( parts[j - 1] );
		}
		total = log.size();
	}
	::state.scroll = std::min( ::state.scroll, lines.size() > rows ? lines.size() - rows : 0 );
	limen::gui::clip( { pad, pad, size.x - pad * 2, inputY - pad * 2 } );
	float y = inputY - pad - lineHeight;
	for ( size_t i = ::state.scroll; i < lines.size() && y > -lineHeight; ++i, y -= lineHeight ) {
		limen::stl::string text; pod::Vector4f color;
		shown( lines[i], text, color );
		limen::gui::text( { pad, y }, text, { .size = TEXT.size, .color = color, .mono = true } );
	}
	limen::gui::unclip();
	if ( ::state.scroll > 0 ) {
		const auto note = FMT_FORMAT( "-- {} newer (PgDn) --", ::state.scroll );
		const auto w = limen::gui::measure( note, TEXT ).x;
		limen::gui::text( { size.x - w - pad, inputY - pad - lineHeight }, note, { .size = TEXT.size, .color = { 0.9f, 0.6f, 0.2f, 1 }, .mono = true } );
	}
	(void) total;
}
