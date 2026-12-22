#include <uf/engine/game/game.h>
#include <uf/engine/property/property.h>
#include <uf/engine/description/description.h>
#include <uf/engine/asset/asset.h>
#include <uf/engine/asset/pack.h>
#include <uf/utils/io/vfs.h>
#include <uf/utils/io/file.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/singletons/pre_main.h>

#include <algorithm>

const uf::property::Table& pod::Playable::properties() {
	using Self = pod::Playable;
	static const auto table = uf::property::table<Self>( "game", {
		UF_PROPERTY( name, "game.name", "what New Game lists it as; none: its folder's name" ),
		UF_PROPERTY( icon, "game.icon", "its image in New Game" ).file(),
		UF_PROPERTY( maps, "game.maps", "a template's maps, patterns (./maps/*.bsp, valve://maps/*.bsp, game://Data/*.MIS): an entry each" ),
	} );
	return table;
}
const uf::property::Table& pod::Game::properties() {
	using Self = pod::Game;
	static const auto table = uf::property::table<Self>( "game entry", {
		UF_PROPERTY( name, "name", "what it is listed as" ),
		UF_PROPERTY( icon, "icon", "its image; none: none" ),
		UF_PROPERTY( scene, "scene", "the scene loaded" ),
		UF_PROPERTY( map, "map", "its template's map; none: the scene's own" ),
		UF_PROPERTY( of, "of", "the template's game a map is of" ),
	} );
	return table;
}
namespace {
	// path only: read from a scene's description as New Game lists it
	static uf::StaticInitialization playableProperties( []{
		uf::property::bind( { .table = &pod::Playable::properties(), .of = []( uf::Entity& ) -> void* { return nullptr; }, .recorded = false } );
	} );

	// a map's export's icon, packed or a folder; "" if it has none
	uf::stl::string exportIcon( const uf::stl::string& map ) {
		for ( const bool packed : { true, false } ) {
			auto exported = uf::asset::exportOf( map, packed );
			if ( !packed && !exported.empty() ) { exported = uf::io::directory( exported ); if ( !exported.empty() ) exported.pop_back(); } // (graph.json's folder)
			uf::pack::Manifest manifest;
			if ( exported.empty() || !uf::vfs::exists( packed ? exported : exported + "/pack.json" ) || !uf::pack::manifestOf( exported, manifest ) || manifest.icon.empty() ) continue;
			return exported + "/" + manifest.icon;
		}
		return "";
	}
	// a template's file for a map, <map>.json beside it, that names the map (and says more: one that only named it is gone); "" if none
	uf::stl::string fileOf( const uf::stl::string& map, const uf::stl::string& folder ) {
		const auto name = uf::io::basename( map );
		for ( const auto& file : { folder + name + ".json", folder + uf::string::lowercase( name ) + ".json" } ) {
			if ( !uf::vfs::exists( file ) ) continue;
			const auto* description = uf::description::load( file );
			if ( !description ) continue;
			for ( const auto* link : description->chain() ) for ( const auto& asset : link->assets ) if ( uf::io::normalize( asset.uri ) == uf::io::normalize( map ) ) return file;
		}
		return "";
	}
}

uf::stl::vector<uf::stl::string> uf::game::mapsOf( const pod::Playable& playable, const uf::stl::string& folder ) {
	uf::stl::vector<uf::stl::string> maps;
	for ( const auto& pattern : playable.maps ) {
		const auto at = uf::io::resolveURI( pattern, folder );
		const auto slash = at.find_last_of( '/' );
		if ( slash == uf::stl::string::npos ) continue;
		const auto directory = at.substr( 0, slash + 1 ), wanted = at.substr( slash + 1 );
		uf::stl::string prefix, relative;
		uf::io::splitUri( directory, prefix, relative );
		// listed by the pattern's extension when it has one of its own (*.bsp)
		const auto dot = wanted.find_last_of( '.' );
		const auto extension = dot != uf::stl::string::npos && wanted.find_first_of( "*?", dot ) == uf::stl::string::npos ? wanted.substr( dot ) : uf::stl::string();
		for ( const auto& listed : uf::vfs::list( directory, extension ) ) {
			const auto uri = uf::io::normalize( prefix + listed );
			if ( !uf::string::globbed( uf::io::filename( uri ), wanted ) ) continue;
			if ( std::find( maps.begin(), maps.end(), uri ) == maps.end() ) maps.emplace_back( uri );
		}
	}
	std::stable_sort( maps.begin(), maps.end(), []( const uf::stl::string& a, const uf::stl::string& b ) { return uf::string::lowercase( uf::io::filename( a ) ) < uf::string::lowercase( uf::io::filename( b ) ); } );
	return maps;
}

uf::stl::vector<pod::Game> uf::game::list() {
	uf::stl::vector<pod::Game> games, maps; // (the templates' maps after the rest)
	// each folder's scene.json, from every mount of scenes/
	uf::stl::vector<uf::stl::string> folders;
	for ( const auto& listed : uf::vfs::list( "scene://", "scene.json", true ) ) {
		const auto parts = uf::string::split( listed, '/' );
		if ( parts.size() != 2 || parts[1] != "scene.json" || parts[0].empty() || parts[0].starts_with( "zz_" ) ) continue;
		if ( std::find( folders.begin(), folders.end(), parts[0] ) == folders.end() ) folders.emplace_back( parts[0] );
	}
	std::sort( folders.begin(), folders.end() );
	for ( const auto& folder : folders ) {
		const auto* description = uf::description::load( uf::io::resolveURI( "/" + folder + "/scene.json" ) );
		if ( !description ) continue;
		// its own file says so: a scene that imports a playable one (a variant, a test) is not itself listed
		pod::Playable playable;
		if ( uf::description::load( { description }, pod::Playable::properties(), &playable ) == 0 ) continue;
		const auto root = uf::io::directory( description->source );
		const auto name = playable.name.empty() ? folder : playable.name;
		const auto icon = playable.icon.empty() ? uf::stl::string() : uf::io::resolveURI( playable.icon, root );
		if ( playable.maps.empty() ) {
			games.emplace_back( pod::Game{ .name = name, .icon = icon, .scene = folder } );
			continue;
		}
		for ( const auto& map : uf::game::mapsOf( playable, root ) ) {
			pod::Game game{ .name = uf::io::basename( map ), .icon = ::exportIcon( map ), .scene = folder, .map = map, .of = name };
			if ( game.icon.empty() ) game.icon = icon;
			if ( const auto file = ::fileOf( map, root ); !file.empty() ) game.map = file;
			maps.emplace_back( std::move( game ) );
		}
	}
	// scene packs, scenes/<name>.pack, by their manifests
	uf::stl::vector<uf::stl::string> packs;
	for ( const auto& listed : uf::vfs::list( "scene://", ".pack" ) ) {
		const auto file = uf::io::filename( listed );
		if ( listed != file || file.starts_with( "zz_" ) || std::find( packs.begin(), packs.end(), file ) != packs.end() ) continue;
		packs.emplace_back( file );
	}
	std::sort( packs.begin(), packs.end() );
	for ( const auto& file : packs ) {
		const auto uri = "scene://" + file;
		uf::pack::Manifest manifest;
		if ( !uf::pack::manifestOf( uri, manifest ) || manifest.scene.empty() ) continue;
		games.emplace_back( pod::Game{ .name = manifest.name.empty() ? uf::io::basename( file ) : manifest.name, .icon = manifest.icon.empty() ? uf::stl::string() : uri + "/" + manifest.icon, .scene = file } );
	}
	games.insert( games.end(), std::make_move_iterator( maps.begin() ), std::make_move_iterator( maps.end() ) );
	return games;
}
