#include <limen/engine/game/game.h>
#include <limen/engine/property/property.h>
#include <limen/engine/description/description.h>
#include <limen/engine/asset/asset.h>
#include <limen/engine/asset/pack.h>
#include <limen/engine/addon/addon.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/io/file.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/init/init.h>

#include <algorithm>

const limen::property::Table& pod::Playable::properties() {
	using Self = pod::Playable;
	static const auto table = limen::property::table<Self>( "game", {
		LIMEN_PROPERTY( name, "game.name", "what New Game lists it as; none: its folder's name" ),
		LIMEN_PROPERTY( icon, "game.icon", "its image in New Game" ).file(),
		LIMEN_PROPERTY( maps, "game.maps", "a template's maps, patterns (./maps/*.bsp, valve://maps/*.bsp, game://Data/*.MIS): an entry each" ),
		LIMEN_PROPERTY( addon, "game.addon", "the add-on it is the game mode of (source, dark): listed only while that is on; none: always" ),
	} );
	return table;
}
const limen::property::Table& pod::Game::properties() {
	using Self = pod::Game;
	static const auto table = limen::property::table<Self>( "game entry", {
		LIMEN_PROPERTY( name, "name", "what it is listed as" ),
		LIMEN_PROPERTY( icon, "icon", "its image; none: none" ),
		LIMEN_PROPERTY( scene, "scene", "the scene loaded" ),
		LIMEN_PROPERTY( map, "map", "its template's map; none: the scene's own" ),
		LIMEN_PROPERTY( of, "of", "the template's game a map is of" ),
	} );
	return table;
}
namespace {
	// path only: read from a scene's description as New Game lists it
	static limen::init::Registration playableProperties( []{
		limen::property::bind( { .table = &pod::Playable::properties(), .of = []( limen::Entity& ) -> void* { return nullptr; }, .recorded = false } );
	} );

	// a map's export's icon, packed or a folder; "" if it has none
	limen::stl::string exportIcon( const limen::stl::string& map ) {
		for ( const bool packed : { true, false } ) {
			auto exported = limen::asset::exportOf( map, packed );
			if ( !packed && !exported.empty() ) { exported = limen::io::directory( exported ); if ( !exported.empty() ) exported.pop_back(); } // (graph.json's folder)
			limen::pack::Manifest manifest;
			if ( exported.empty() || !limen::vfs::exists( packed ? exported : exported + "/pack.json" ) || !limen::pack::manifestOf( exported, manifest ) || manifest.icon.empty() ) continue;
			return exported + "/" + manifest.icon;
		}
		return "";
	}
	// a template's file for a map, <map>.json beside it, that names the map (and says more: one that only named it is gone); "" if none
	limen::stl::string fileOf( const limen::stl::string& map, const limen::stl::string& folder ) {
		const auto name = limen::io::basename( map );
		for ( const auto& file : { folder + name + ".json", folder + limen::string::lowercase( name ) + ".json" } ) {
			if ( !limen::vfs::exists( file ) ) continue;
			const auto* description = limen::description::load( file );
			if ( !description ) continue;
			for ( const auto* link : description->chain() ) for ( const auto& asset : link->assets ) if ( limen::io::normalize( asset.uri ) == limen::io::normalize( map ) ) return file;
		}
		return "";
	}
}

limen::stl::vector<limen::stl::string> limen::game::mapsOf( const pod::Playable& playable, const limen::stl::string& folder ) {
	limen::stl::vector<limen::stl::string> maps;
	for ( const auto& pattern : playable.maps ) {
		const auto at = limen::io::resolveURI( pattern, folder );
		const auto slash = at.find_last_of( '/' );
		if ( slash == limen::stl::string::npos ) continue;
		const auto directory = at.substr( 0, slash + 1 ), wanted = at.substr( slash + 1 );
		limen::stl::string prefix, relative;
		limen::io::splitUri( directory, prefix, relative );
		// listed by the pattern's extension when it has one of its own (*.bsp)
		const auto dot = wanted.find_last_of( '.' );
		const auto extension = dot != limen::stl::string::npos && wanted.find_first_of( "*?", dot ) == limen::stl::string::npos ? wanted.substr( dot ) : limen::stl::string();
		for ( const auto& listed : limen::vfs::list( directory, extension ) ) {
			const auto uri = limen::io::normalize( prefix + listed );
			if ( !limen::string::globbed( limen::io::filename( uri ), wanted ) ) continue;
			if ( std::find( maps.begin(), maps.end(), uri ) == maps.end() ) maps.emplace_back( uri );
		}
	}
	std::stable_sort( maps.begin(), maps.end(), []( const limen::stl::string& a, const limen::stl::string& b ) { return limen::string::lowercase( limen::io::filename( a ) ) < limen::string::lowercase( limen::io::filename( b ) ); } );
	return maps;
}

limen::stl::vector<pod::Game> limen::game::list() {
	limen::stl::vector<pod::Game> games, maps; // (the templates' maps after the rest)
	// each folder's scene.json, from every mount of scenes/
	limen::stl::vector<limen::stl::string> folders;
	for ( const auto& listed : limen::vfs::list( "scene://", "scene.json", true ) ) {
		const auto parts = limen::string::split( listed, '/' );
		if ( parts.size() != 2 || parts[1] != "scene.json" || parts[0].empty() || parts[0].starts_with( "zz_" ) ) continue;
		if ( std::find( folders.begin(), folders.end(), parts[0] ) == folders.end() ) folders.emplace_back( parts[0] );
	}
	std::sort( folders.begin(), folders.end() );
	for ( const auto& folder : folders ) {
		const auto* description = limen::description::load( limen::io::resolveURI( "/" + folder + "/scene.json" ) );
		if ( !description ) continue;
		// its own file says so: a scene that imports a playable one (a variant, a test) is not itself listed
		pod::Playable playable;
		if ( limen::description::load( { description }, pod::Playable::properties(), &playable ) == 0 ) continue;
		if ( !playable.addon.empty() && !limen::addon::enabled( playable.addon ) ) continue; // (an add-on's game mode, its add-on off)
		const auto root = limen::io::directory( description->source );
		const auto name = playable.name.empty() ? folder : playable.name;
		const auto icon = playable.icon.empty() ? limen::stl::string() : limen::io::resolveURI( playable.icon, root );
		if ( playable.maps.empty() ) {
			games.emplace_back( pod::Game{ .name = name, .icon = icon, .scene = folder } );
			continue;
		}
		for ( const auto& map : limen::game::mapsOf( playable, root ) ) {
			pod::Game game{ .name = limen::io::basename( map ), .icon = ::exportIcon( map ), .scene = folder, .map = map, .of = name };
			if ( game.icon.empty() ) game.icon = icon;
			if ( const auto file = ::fileOf( map, root ); !file.empty() ) game.map = file;
			maps.emplace_back( std::move( game ) );
		}
	}
	// scene packs, scenes/<name>.pack, by their manifests
	limen::stl::vector<limen::stl::string> packs;
	for ( const auto& listed : limen::vfs::list( "scene://", LIMEN_PACK_SUFFIX ) ) {
		const auto file = limen::io::filename( listed );
		if ( listed != file || file.starts_with( "zz_" ) || std::find( packs.begin(), packs.end(), file ) != packs.end() ) continue;
		packs.emplace_back( file );
	}
	std::sort( packs.begin(), packs.end() );
	for ( const auto& file : packs ) {
		const auto uri = "scene://" + file;
		limen::pack::Manifest manifest;
		if ( !limen::pack::manifestOf( uri, manifest ) || manifest.scene.empty() ) continue;
		games.emplace_back( pod::Game{ .name = manifest.name.empty() ? limen::io::basename( file ) : manifest.name, .icon = manifest.icon.empty() ? limen::stl::string() : uri + "/" + manifest.icon, .scene = file } );
	}
	games.insert( games.end(), std::make_move_iterator( maps.begin() ), std::make_move_iterator( maps.end() ) );
	return games;
}
