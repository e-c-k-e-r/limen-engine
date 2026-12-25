#if LIMEN_USE_LGS
#include <limen/ext/lgs/addon.h>
#include <limen/ext/lgs/mis.h>
#include <limen/ext/ext.h>
#include <limen/utils/init/init.h>
#include <limen/utils/io/vfs.h>
#include <limen/engine/addon/addon.h>

namespace {
	limen::vfs::Mount objects;
}

void ext::lgs::mountAll() { ::objects = ext::lgs::mountObjects(); } // dark-object://<id>.json: the Dark games' archetypes as descriptions
void ext::lgs::unmountAll() { limen::vfs::unmount( ::objects ); ::objects = {}; }

#if !LIMEN_ADDON_GAME
// linked into the engine (GAMES_LINKED=1): its addon folder is its content, its library (one an addon build left) never loaded
static limen::init::Registration linkedAddon( []{ limen::addon::linked( "dark" ); } );
#else
namespace {
	void registerAll( limen::init::Service& service ) { service.add( &ext::lgs::mountAll, &ext::lgs::unmountAll ); }
}
extern "C" LIMEN_MODULE_EXPORT const ext::Entry* limen_ext_entry() {
	static ext::Entry entry;
	entry.version = 1;
	entry.name = "dark";
	entry.registerAll = &registerAll;
	return &entry;
}
#endif
#endif
