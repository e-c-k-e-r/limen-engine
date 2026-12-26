// where Steam keeps its games: what the game add-ons read their games' files from (a Source game's archives, a Dark game's folder)
#include <limen/utils/io/file.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/string/ext.h>
#if LIMEN_ENV_WINDOWS
	#include <limen/spec/windows.h> // (Win32's: windows.h, its clashing macros undone)
#endif

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>

namespace {
	// the quoted strings of a KeyValues text (libraryfolders.vdf) in order, its escapes undone
	limen::stl::vector<limen::stl::string> quoted( const std::string& text ) {
		limen::stl::vector<limen::stl::string> out;
		for ( size_t at = 0; ( at = text.find( '"', at ) ) != std::string::npos; ) {
			limen::stl::string value;
			for ( ++at; at < text.size() && text[at] != '"'; ++at ) {
				if ( text[at] == '\\' && at + 1 < text.size() ) ++at;
				value += text[at];
			}
			out.emplace_back( value );
			++at;
		}
		return out;
	}
}

limen::stl::vector<limen::stl::string> limen::io::steamLibraries() {
	limen::stl::vector<limen::stl::string> libraries;
#if LIMEN_ENV_DREAMCAST
	return libraries;
#else
	limen::stl::string steam;
	#if LIMEN_ENV_WINDOWS
	HKEY key;
	if ( RegOpenKeyExA( HKEY_CURRENT_USER, "Software\\Valve\\Steam", 0, KEY_READ, &key ) == ERROR_SUCCESS ) {
		char path[MAX_PATH];
		DWORD size = sizeof( path );
		if ( RegQueryValueExA( key, "SteamPath", nullptr, nullptr, (LPBYTE) path, &size ) == ERROR_SUCCESS ) steam = path;
		RegCloseKey( key );
	}
	#else
	if ( const char* home = std::getenv( "HOME" ) ) {
		#if defined(__APPLE__)
		steam = limen::stl::string( home ) + "/Library/Application Support/Steam";
		#else
		steam = limen::stl::string( home ) + "/.steam/steam"; // (or ~/.local/share/Steam, which this links to)
		#endif
	}
	#endif
	if ( steam.empty() ) {
		LIMEN_MSG_WARNING( "Could not locate base Steam installation." );
		return libraries;
	}
	libraries.emplace_back( steam + "/steamapps/common" );
	// its other libraries: each `"path" "<folder>"` of libraryfolders.vdf
	std::ifstream file( ( steam + "/steamapps/libraryfolders.vdf" ).c_str() );
	if ( !file.is_open() ) return libraries;
	const auto strings = ::quoted( std::string( std::istreambuf_iterator<char>( file ), std::istreambuf_iterator<char>() ) );
	for ( size_t i = 0; i + 1 < strings.size(); ++i ) {
		if ( limen::string::lowercase( strings[i] ) != "path" ) continue;
		limen::stl::string folder = strings[++i];
		std::replace( folder.begin(), folder.end(), '\\', '/' );
		folder = limen::string::replace( folder, "//", "/" );
		const auto library = folder + "/steamapps/common";
		if ( std::find( libraries.begin(), libraries.end(), library ) == libraries.end() ) libraries.emplace_back( library );
	}
	return libraries;
#endif
}
limen::stl::string limen::io::inSteamLibraries( const limen::stl::string& path ) {
	for ( const auto& library : limen::io::steamLibraries() ) if ( limen::io::exists( library + "/" + path ) ) return library + "/" + path;
	return "";
}
