#if LIMEN_USE_VALVE
#include <limen/ext/valve/addon.h>
#include <limen/ext/valve/vpk.h>
#include <limen/ext/valve/items.h>
#include <limen/ext/ext.h>
#include <limen/engine/ext.h>
#include <limen/ext/json/json.h>
#include <limen/utils/init/init.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/io/file.h>
#include <limen/engine/addon/addon.h>
#include <limen/utils/memory/vector.h>

namespace {
	limen::stl::vector<limen::vfs::Mount> mounts;
}

void ext::valve::mountAll() {
	const auto games = limen::config["engine"]["ext"]["valve"]["games"], vpks = limen::config["engine"]["ext"]["valve"]["vpks"];
	for ( const auto& uri : games ) ::mounts.emplace_back( ext::valve::mountGame( uri.get<limen::stl::string>() ) );
	// a list is one VPK of several places (Garry's Mod's own or its dedicated server's): the first in Steam's libraries, else the first
	for ( const auto& entry : vpks ) {
		limen::stl::string uri;
		if ( entry.is_array() ) {
			for ( const auto& place : entry ) if ( !limen::io::inSteamLibraries( place.get<limen::stl::string>() ).empty() ) { uri = place.get<limen::stl::string>(); break; }
			if ( uri.empty() && !entry.empty() ) uri = entry[0].get<limen::stl::string>();
		} else uri = entry.get<limen::stl::string>();
		if ( !uri.empty() ) ::mounts.emplace_back( ext::valve::mountVpk( uri ) );
	}
	::mounts.emplace_back( ext::valve::mountItems() ); // valve-item://<class>.json: Source's items as descriptions
}
void ext::valve::unmountAll() {
	for ( const auto& mount : ::mounts ) limen::vfs::unmount( mount );
	::mounts.clear();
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
