#if LIMEN_USE_VALVE
#include <limen/ext/valve/scheme.h>
#include <limen/ext/valve/vpk.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/io/file.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/init/init.h>
#include <limen/engine/gui/panel.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace {
	using ext::valve::KeyValues;
	bool same( const limen::stl::string& a, const limen::stl::string& b ) { return limen::string::lowercase( a ) == limen::string::lowercase( b ); }
	// a scheme block, Colors, BaseSettings or Fonts, under its Scheme block or at its root
	const KeyValues* section( const KeyValues& root, const char* name ) {
		if ( const auto* scheme = root.find( "Scheme" ) ) if ( const auto* s = scheme->find( name ) ) return s;
		return root.find( name );
	}
	bool numbers( const limen::stl::string& text, pod::Vector4f& out ) {
		float c[4] = { 0, 0, 0, 255 };
		int n = 0;
		const char* at = text.c_str();
		while ( n < 4 ) {
			char* end = NULL;
			const float f = std::strtof( at, &end );
			if ( end == at ) break;
			c[n++] = f; at = end;
		}
		while ( *at == ' ' || *at == '\t' ) ++at;
		if ( n < 3 || *at ) return false;
		out = { c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f, c[3] / 255.0f };
		return true;
	}
	// a setting's colour: its numbers, a Colors name, or another setting's
	bool colour( const KeyValues& root, const limen::stl::string& value, pod::Vector4f& out, int depth = 0 ) {
		if ( numbers( value, out ) ) return true;
		if ( depth > 8 ) return false;
		for ( const char* from : { "Colors", "BaseSettings" } ) if ( const auto* s = section( root, from ) ) {
			const auto named = s->get( value );
			if ( !named.empty() && colour( root, named, out, depth + 1 ) ) return true;
		}
		return false;
	}
	// a later file's blocks appended to an earlier's: KeyValues::get takes the last pair
	void merge( KeyValues& into, const KeyValues& from ) {
		for ( const auto& c : from.children ) {
			KeyValues* found = NULL;
			if ( c.block ) for ( auto& d : into.children ) if ( d.block && ::same( d.key, c.key ) ) { found = &d; break; }
			if ( found ) ::merge( *found, c );
			else into.children.emplace_back( c );
		}
	}
	limen::stl::string directoryOf( const limen::stl::string& path ) { const auto at = path.find_last_of( '/' ); return at == limen::stl::string::npos ? limen::stl::string( "." ) : path.substr( 0, at ); }
	bool whole( const limen::stl::string& path ) { return !path.empty() && ( path[0] == '/' || ( path.size() > 1 && path[1] == ':' ) ); }
	// a file on disk as written, else with its name lowercased: the game finds its files in any case
	limen::stl::string onDisk( const limen::stl::string& path ) {
		if ( limen::io::exists( path ) ) return path;
		const auto at = path.find_last_of( '/' );
		const auto lower = at == limen::stl::string::npos ? limen::string::lowercase( path ) : path.substr( 0, at + 1 ) + limen::string::lowercase( path.substr( at + 1 ) );
		return limen::io::exists( lower ) ? lower : limen::stl::string();
	}
	// a file's text: from the VFS, or under a Steam library's games; `where`: where it was
	bool readText( const limen::stl::string& path, limen::stl::string& text, limen::stl::string& where ) {
		if ( whole( path ) ) {
			where = onDisk( path );
			return !where.empty() && limen::io::readAsString( text, where );
		}
		limen::stl::vector<uint8_t> bytes;
		if ( limen::vfs::exists( path ) && limen::vfs::read( path, bytes ) ) { text.assign( bytes.begin(), bytes.end() ); where = path; return true; }
		for ( const auto& library : ext::valve::steamLibraries() ) {
			// the game folder as written, the rest lowercased
			const auto slash = path.find( '/' );
			for ( const auto& tried : { path, slash == limen::stl::string::npos ? path : path.substr( 0, slash + 1 ) + limen::string::lowercase( path.substr( slash + 1 ) ) } ) {
				where = onDisk( library + "/" + tried );
				if ( !where.empty() && limen::io::readAsString( text, where ) ) return true;
			}
		}
		return false;
	}
	// a scheme over its #base files, bases first; the game searches each file's parent folder, hl2/, platform/
	bool gather( const limen::stl::string& path, limen::stl::vector<KeyValues>& files, limen::stl::vector<limen::stl::string>& searched, int depth ) {
		limen::stl::string text, where;
		if ( depth > 4 || !readText( path, text, where ) ) return false;
		KeyValues root;
		ext::valve::parseKeyValues( root, text );
		const auto dir = directoryOf( where );
		for ( const auto& c : root.children ) if ( !c.block && ::same( c.key, "#base" ) ) {
			// beside it, or in platform/resource where source keeps SourceSchemeBase.res
			bool found = false;
			for ( const auto& tried : { dir + "/" + c.value, directoryOf( directoryOf( dir ) ) + "/platform/resource/" + c.value } ) {
				if ( whole( tried ) || limen::io::exists( directoryOf( tried ) ) ) found = gather( tried, files, searched, depth + 1 );
				if ( found ) break;
			}
			if ( !found ) LIMEN_MSG_WARNING( "valve: the scheme {} is over {}, which is not there", where, c.value );
		}
		const auto parent = directoryOf( dir );
		if ( std::find( searched.begin(), searched.end(), parent ) == searched.end() ) searched.emplace_back( parent );
		files.emplace_back( std::move( root ) );
		return true;
	}
}

ext::json::Value ext::valve::schemeToSkin( const KeyValues& root, const limen::stl::vector<limen::stl::string>& fonts ) {
	ext::json::Value skin;
	skin["style"] = "bevel";
	if ( const auto* settings = section( root, "BaseSettings" ) ) {
		const std::pair<const char*, const char*> named[] = {
			{ "ground", "Frame.BgColor" }, { "title", "FrameTitleBar.BgColor" }, { "accent", "ListPanel.SelectedBgColor" }, { "text", "Label.TextColor" },
			{ "dim", "Label.DisabledFgColor1" }, { "lit", "Label.TextBrightColor" }, { "button", "Button.BgColor" }, { "hover", "Button.ArmedBgColor" },
			{ "press", "Button.DepressedBgColor" }, { "field", "TextEntry.BgColor" }, { "selection", "ListPanel.SelectedBgColor" }, { "chosen", "ListPanel.SelectedTextColor" },
			{ "light", "Border.Bright" }, { "shade", "Border.Dark" },
		};
		for ( const auto& [ key, setting ] : named ) {
			pod::Vector4f c;
			const auto value = settings->get( setting );
			if ( value.empty() || !::colour( root, value, c ) ) continue;
			// source shows hover and press by borders over a Blank ground, so the skin keeps its own grounds
			if ( ( !std::strcmp( key, "hover" ) || !std::strcmp( key, "press" ) ) && c.w <= 0.0f ) continue;
			ext::json::Value v;
			for ( float f : { c.x, c.y, c.z, c.w } ) v.emplace_back( f );
			skin["colors"][key] = v;
		}
	}
	// its Default font: the first of its sizes, its name as a font file, then the game's own
	const auto* typefaces = section( root, "Fonts" );
	const auto* defaults = typefaces ? typefaces->find( "Default" ) : NULL;
	const KeyValues* first = NULL;
	if ( defaults ) for ( const auto& c : defaults->children ) if ( c.block ) { first = &c; break; }
	ext::json::Value files;
	if ( first && !first->get( "name" ).empty() ) files.emplace_back( limen::string::lowercase( first->get( "name" ) ) + ".ttf" );
	for ( const auto& file : fonts ) files.emplace_back( file );
	if ( !files.empty() ) skin["font"] = files;
	if ( first && !first->get( "tall" ).empty() ) skin["size"] = (float) std::atof( first->get( "tall" ).c_str() );
	return skin;
}

ext::json::Value ext::valve::loadScheme( const limen::stl::string& path ) {
	limen::stl::vector<KeyValues> files;
	limen::stl::vector<limen::stl::string> searched;
	if ( !::gather( path, files, searched, 0 ) ) return {};
	KeyValues scheme;
	scheme.block = true;
	for ( const auto& file : files ) ::merge( scheme, file );
	// its custom fonts that exist: a regular sans face stands in for the Default font
	limen::stl::vector<limen::stl::string> fonts;
	if ( const auto* custom = section( scheme, "CustomFontFiles" ) ) for ( const auto& c : custom->children ) {
		const auto file = c.block ? c.get( "font" ) : c.value;
		const auto name = limen::string::lowercase( file.substr( file.find_last_of( '/' ) + 1 ) );
		if ( name.find( "sans" ) == limen::stl::string::npos || name.find( "bold" ) != limen::stl::string::npos || name.find( "oblique" ) != limen::stl::string::npos || name.find( "italic" ) != limen::stl::string::npos ) continue;
		for ( const auto& folder : searched ) {
			const auto found = ::whole( folder ) ? ::onDisk( folder + "/" + file ) : limen::stl::string();
			if ( !found.empty() && std::find( fonts.begin(), fonts.end(), found ) == fonts.end() ) { fonts.emplace_back( found ); break; }
		}
	}
	return ext::valve::schemeToSkin( scheme, fonts );
}
// a Gui skin's `scheme` of a Source game's .res
static limen::init::Registration schemeReader( []{ limen::gui::registerScheme( "res", &ext::valve::loadScheme ); }, []{ limen::gui::unregisterScheme( "res" ); } );
#endif
