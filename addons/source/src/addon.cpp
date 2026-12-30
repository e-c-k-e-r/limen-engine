#if LIMEN_USE_VALVE
#include <limen/ext/valve/addon.h>
#include <limen/ext/valve/vpk.h>
#include <limen/ext/valve/items.h>
#include <limen/ext/valve/sentences.h>
#include <limen/ext/ext.h>
#include <limen/engine/ext.h>
#include <limen/ext/json/json.h>
#include <limen/utils/init/init.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/io/file.h>
#include <limen/engine/addon/addon.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/string/ext.h>
#include <limen/ext/valve/keyvalues.h>
#include <algorithm>
#include <cstring>
#include <mutex>

namespace {
	// what it mounted, each with the folder of the game it is of (a VPK's folder, a game's folder itself: "Portal/portal"); valve-item:// is of none
	struct Mounted {
		limen::vfs::Mount mount;
		limen::stl::string game;
	};
	limen::stl::vector<Mounted> mounts;
	constexpr int PRIORITY = 10; // (ext::valve::mountVpk's)
	// a game's folder's name ("Portal/portal": portal), as its gameinfo.txt names the games it reads
	limen::stl::string nameOf( const limen::stl::string& game ) {
		limen::stl::string name = game;
		while ( !name.empty() && ( name.back() == '/' || name.back() == '\\' ) ) name.pop_back();
		const auto slash = name.find_last_of( "/\\" );
		return limen::string::lowercase( slash == limen::stl::string::npos ? name : name.substr( slash + 1 ) );
	}
	// the folder of the game a config entry is of: a VPK's folder, else the folder itself
	limen::stl::string gameOf( const limen::stl::string& uri ) {
		if ( !limen::string::lowercase( uri ).ends_with( ".vpk" ) ) return uri;
		const auto slash = uri.find_last_of( "/\\" );
		return slash == limen::stl::string::npos ? limen::stl::string() : uri.substr( 0, slash );
	}
	// the games a game reads, in its order: its gameinfo.txt's FileSystem/SearchPaths "game" entries by the folder each is in (Portal's: portal, hl2);
	// itself alone without one. Read once
	std::mutex searchedMutex;
	limen::stl::unordered_map<limen::stl::string, limen::stl::vector<limen::stl::string>> searched;
	limen::stl::vector<limen::stl::string> searchedBy( const limen::stl::string& game ) {
		std::lock_guard<std::mutex> lock( ::searchedMutex );
		if ( auto found = ::searched.find( game ); found != ::searched.end() ) return found->second;
		limen::stl::vector<limen::stl::string> order = { ::nameOf( game ) };
		limen::stl::string text;
		const auto path = limen::io::inSteamLibraries( game + "/gameinfo.txt" );
		ext::valve::KeyValues root;
		const ext::valve::KeyValues* paths = NULL;
		if ( !path.empty() && limen::io::readAsString( text, path ) && ext::valve::parseKeyValues( root, text ) ) {
			const auto* info = root.find( "GameInfo" );
			const auto* system = info ? info->find( "FileSystem" ) : NULL;
			paths = system ? system->find( "SearchPaths" ) : NULL;
		}
		if ( paths ) for ( const auto& entry : paths->children ) {
			if ( entry.block ) continue;
			const auto kinds = limen::string::split( limen::string::lowercase( entry.key ), "+" );
			if ( std::find( kinds.begin(), kinds.end(), "game" ) == kinds.end() ) continue;
			limen::stl::string value = entry.value;
			for ( const char* macro : { "|all_source_engine_paths|", "|gameinfo_path|" } ) if ( value.starts_with( macro ) ) value = value.substr( strlen( macro ) );
			const auto name = value.empty() || value == "." ? ::nameOf( game ) : limen::string::lowercase( value.substr( 0, value.find_first_of( "/\\" ) ) );
			if ( std::find( order.begin(), order.end(), name ) == order.end() ) order.emplace_back( name );
		}
		return ::searched[game] = order;
	}
}

limen::stl::string ext::valve::preferGameOf( const limen::stl::string& map ) {
	const size_t holder = limen::vfs::mountOf( map );
	limen::stl::string game;
	for ( const auto& mounted : ::mounts ) if ( holder && mounted.mount.hash == holder ) { game = mounted.game; break; }
	const auto order = game.empty() ? limen::stl::vector<limen::stl::string>{} : ::searchedBy( game );
	for ( const auto& mounted : ::mounts ) {
		if ( mounted.game.empty() ) continue;
		const auto at = std::find( order.begin(), order.end(), ::nameOf( mounted.game ) );
		limen::vfs::setPriority( mounted.mount, at == order.end() ? ::PRIORITY : ::PRIORITY + (int) ( order.end() - at ) );
	}
	return game;
}

void ext::valve::mountAll() {
	const auto games = limen::config["engine"]["ext"]["valve"]["games"], vpks = limen::config["engine"]["ext"]["valve"]["vpks"];
	for ( const auto& uri : games ) ::mounts.emplace_back( Mounted{ ext::valve::mountGame( uri.get<limen::stl::string>() ) } );
	// a list is one VPK of several places (Garry's Mod's own or its dedicated server's): the first in Steam's libraries, else the first
	for ( const auto& entry : vpks ) {
		limen::stl::string uri;
		if ( entry.is_array() ) {
			for ( const auto& place : entry ) if ( !limen::io::inSteamLibraries( place.get<limen::stl::string>() ).empty() ) { uri = place.get<limen::stl::string>(); break; }
			if ( uri.empty() && !entry.empty() ) uri = entry[0].get<limen::stl::string>();
		} else uri = entry.get<limen::stl::string>();
		if ( !uri.empty() ) ::mounts.emplace_back( Mounted{ ext::valve::mountVpk( uri ), ::gameOf( uri ) } );
	}
	::mounts.emplace_back( Mounted{ ext::valve::mountItems() } ); // valve-item://<class>.json: Source's items as descriptions
	::mounts.emplace_back( Mounted{ ext::valve::mountSentences() } ); // valve-sentence://<name>[@<speaker>].wav: Half-Life 2's sentences as waves
}
void ext::valve::unmountAll() {
	for ( const auto& mounted : ::mounts ) limen::vfs::unmount( mounted.mount );
	::mounts.clear();
	std::lock_guard<std::mutex> lock( ::searchedMutex );
	::searched.clear();
}

#if !LIMEN_ADDON_GAME
// linked into the engine (GAMES_LINKED=1): its addon folder is its content, its library (one an addon build left) never loaded
static limen::init::Registration linkedAddon( []{ limen::addon::linked( "source" ); } );
#else
namespace {
	void registerAll( limen::init::Service& service ) { service.add( &ext::valve::mountAll, &ext::valve::unmountAll ); }
}
extern "C" LIMEN_MODULE_EXPORT const ext::Entry* limen_ext_entry() {
	static ext::Entry entry;
	entry.version = 1;
	entry.name = "source";
	entry.registerAll = &registerAll;
	return &entry;
}
#endif
#endif
