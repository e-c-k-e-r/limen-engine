#if LIMEN_USE_LGS
#include <limen/ext/lgs/addon.h>
#include <limen/ext/lgs/mis.h>
#include <limen/ext/ext.h>
#include <limen/utils/init/init.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/fmt.h>
#include <limen/ext/zlib/zlib.h>
#include <limen/ext/json/json.h>
#include <limen/engine/ext.h>
#include <limen/engine/addon/addon.h>

namespace {
	limen::vfs::Mount objects;
	limen::stl::vector<limen::vfs::Mount> mounts;
	// a Dark game's archives, by the schemes their files are named by (a mission read mounts them as well, sharing these)
	constexpr const char* ARCHIVES[][2] = { { "FAM://", "FAM.CRF" }, { "OBJ://", "MESH.CRF" }, { "OBJ://", "BITMAP.CRF" }, { "OBJ://", "OBJ.CRF" }, { "MOT://", "MOTIONS.CRF" },
		{ "STR://", "STRINGS.CRF" }, { "SND://", "SND.CRF" }, { "SND://", "SND2.CRF" }, { "SND://", "SONG.CRF" }, { "PAL://", "PAL.CRF" } };
}

// while it is on: its games' folders (engine.ext.dark.games, in Steam's libraries or as written) as game://, their archives, and dark-object://<id>.json,
// the games' archetypes as descriptions; what is read without a mission (a pack's exported map, its models left to the add-on) is there
void ext::lgs::mountAll() {
	for ( const auto& game : limen::config["engine"]["ext"]["dark"]["games"] ) {
		const auto name = game.get<limen::stl::string>();
		auto path = limen::io::inSteamLibraries( name );
		if ( path.empty() && limen::io::exists( name ) ) path = name;
		if ( path.empty() ) { LIMEN_MSG_ERROR( "Failed to mount game: {}", name ); continue; }
		::mounts.emplace_back( limen::vfs::mount( limen::vfs::createDiskMount( "game://" + path, 11 ) ) );
	}
	for ( const auto& [ prefix, archive ] : ::ARCHIVES ) {
		const limen::stl::string file = limen::stl::string( "game://Data/res/" ) + archive;
		if ( limen::io::exists( file ) ) ::mounts.emplace_back( limen::vfs::mount( ext::zlib::createZipMount( prefix, file, 1000 ) ) );
	}
	::objects = ext::lgs::mountObjects();
}
void ext::lgs::unmountAll() {
	limen::vfs::unmount( ::objects );
	::objects = {};
	for ( auto it = ::mounts.rbegin(); it != ::mounts.rend(); ++it ) limen::vfs::unmount( *it );
	::mounts.clear();
}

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
