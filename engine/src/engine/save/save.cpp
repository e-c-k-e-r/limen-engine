#include <uf/engine/save/save.h>
#include <uf/engine/game/game.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/record/archive.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/graph/spawn.h>
#include <uf/engine/description/description.h>
#include <uf/engine/object/behavior.h>
#include <uf/engine/property/property.h>
#include <uf/engine/asset/pack.h>
#include <uf/utils/renderer/backend.h>
#include <uf/utils/image/image.h>
#include <uf/utils/hook/hook.h>
#include <uf/utils/hook/payloads.h>
#include <uf/utils/io/console.h>
#include <uf/utils/io/vfs.h>
#include <uf/utils/io/file.h>
#include <uf/utils/io/fmt.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/time/time.h>
#include <uf/utils/memory/unordered_set.h>
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/singletons/pre_main.h>
#include "../ext/region/world/behavior.h"

#include <fmt/chrono.h>
#include <algorithm>
#include <ctime>

const uf::property::Table& pod::Save::properties() {
	using Self = pod::Save;
	static const auto table = uf::property::table<Self>( "save", {
		UF_PROPERTY( file, "file", "its file" ),
		UF_PROPERTY( name, "name", "what it is of: a map's name, or the scene's game's" ),
		UF_PROPERTY( scene, "scene", "the scene it loads" ),
		UF_PROPERTY( map, "map", "and that scene's map" ),
		UF_PROPERTY( icon, "icon", "its picture: the frame at save time" ),
		UF_PROPERTY( time, "time", "when, seconds since 1970" ),
		UF_PROPERTY( date, "date", "when, local time" ),
	} );
	return table;
}
const uf::property::Table& pod::SaveReport::properties() {
	using Self = pod::SaveReport;
	static const auto table = uf::property::table<Self>( "save report", {
		UF_PROPERTY( save.file, "save.file", "its file; none: not written" ),
		UF_PROPERTY( save.name, "save.name", "what it is of" ),
		UF_PROPERTY( save.scene, "save.scene", "the scene it loads" ),
		UF_PROPERTY( save.map, "save.map", "and that scene's map" ),
		UF_PROPERTY( save.icon, "save.icon", "its picture" ),
		UF_PROPERTY( save.time, "save.time", "when, seconds since 1970" ),
		UF_PROPERTY( save.date, "save.date", "when, local time" ),
		UF_PROPERTY( why, "why", "why it was not written" ),
		UF_PROPERTY( records, "records", "how many records it holds" ),
		UF_PROPERTY( spawned, "spawned", "how many spawned entities it makes again" ),
		UF_PROPERTY( unsaid, "unsaid", "how many entities hold what a record cannot say, left as the scene loads them, or cannot be made again" ),
		UF_PROPERTY( reasons, "reasons", "those, their names by why" ),
	} );
	return table;
}

namespace {
	constexpr uint32_t ICON_WIDTH = 320; // at most, halved down to it
	constexpr double SCRIPTS_GRACE = 3.0; // seconds an entity's scripts have to say what they hold before its record is given as it is
	constexpr double LOADS_GRACE = 10.0; // its assets have to come in
	constexpr double REFERENCES_GRACE = 10.0; // and what its record refers to has to come in, else those references are none
	constexpr uint8_t SPAWNED = 1; // the spawned list's version

	// a load's records waiting for their entities, and the spawns to make again
	struct Pending {
		bool active = false;
		uf::stl::string file, scene, map;
		size_t from = 0; // the scene current when it was asked: the load's comes after
		uf::stl::vector<uf::description::Spawn> spawns;
		uf::stl::vector<uf::record::Entry> entries;
		uf::stl::vector<uint8_t> player;
		bool playerGiven = false;
		double started = -1, spawned = -1, checked = -1;
		uf::stl::unordered_map<size_t, double> found; // an entity's uid: when it was first found
		size_t given = 0, kept = 0, made = 0, unmade = 0;
	} pending;

	// what each spawn is made from and under, as a save keeps them
	uf::stl::vector<uint8_t> bytesOf( const uf::stl::vector<uf::description::Spawn>& spawns ) {
		uf::record::Writer out;
		out.u8( ::SPAWNED );
		out.varint( spawns.size() );
		for ( const auto& spawn : spawns ) {
			out.varint( spawn.id );
			out.string( spawn.parent );
			out.string( spawn.source );
			out.varint( spawn.description.size() );
			out.bytes( spawn.description.data(), spawn.description.size() );
		}
		return out.data();
	}
	bool spawnsOf( const uf::stl::vector<uint8_t>& bytes, uf::stl::vector<uf::description::Spawn>& out ) {
		uf::record::Reader in( bytes );
		if ( in.u8() != ::SPAWNED ) return false;
		const uint64_t count = in.varint();
		if ( !in.ok() || count > in.remaining() ) return false;
		for ( uint64_t i = 0; i < count && in.ok(); ++i ) {
			auto& spawn = out.emplace_back();
			spawn.id = (uint32_t) in.varint();
			spawn.parent = in.string();
			spawn.source = in.string();
			const uint64_t size = in.varint();
			if ( !in.ok() || size > in.remaining() ) return false;
			spawn.description.resize( (size_t) size );
			if ( size > 0 && !in.bytes( spawn.description.data(), spawn.description.size() ) ) return false;
		}
		return in.ok() && in.remaining() == 0;
	}
	uf::stl::string last; // what the last load gave

	// the pose its description layers place it at, which a record is taken against
	pod::Transform<> placedAt( uf::Object& entity ) {
		const auto* origin = uf::description::originOf( entity );
		return origin ? uf::description::placed( origin->layers() ) : pod::Transform<>{};
	}
	// the root whose nodes the scene's regions hold records of (taken away with their region), NULL if none
	uf::Object* regionsOf( uf::Object& scene ) {
		return scene.hasComponent<ext::WorldRegionBehavior::Metadata>() ? ext::WorldRegionBehavior::rootOf( scene ) : NULL;
	}
	// what its records belong to: what loading it loads
	uf::stl::string scopeOf( const uf::stl::string& scene, const uf::stl::string& map ) { return map.empty() ? scene : scene + " " + map; }
	// what a save is of: its map's name, else the game its own file names, else the scene's name
	uf::stl::string nameOf( uf::Scene& scene, const uf::SceneBehavior::Metadata& loaded ) {
		if ( !loaded.map.empty() ) return uf::io::basename( loaded.map );
		pod::Playable playable;
		const auto* origin = uf::description::originOf( scene );
		if ( origin && origin->description && uf::description::load( { origin->description }, pod::Playable::properties(), &playable ) > 0 && !playable.name.empty() ) return playable.name;
		return loaded.name;
	}
	// a file name of it: letters, digits, `.` and `-`
	uf::stl::string fileNameOf( uf::stl::string text ) {
		for ( auto& c : text ) if ( !( ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) || ( c >= '0' && c <= '9' ) || c == '.' || c == '-' ) ) c = '_';
		return text;
	}
	uf::stl::string dateOf( uint64_t time ) { return time ? FMT_FORMAT( "{:%Y-%m-%d %H:%M}", ::fmt::localtime( (std::time_t) time ) ) : uf::stl::string(); }
	// the scene's frame as it is drawn, scaled down, as a PNG; empty when nothing is drawn
	uf::stl::vector<uint8_t> iconOf() {
		pod::Image shot = uf::renderer::screenshot( uf::renderer::Capture::SCENE );
		if ( shot.pixels.empty() || shot.channels == 0 || shot.bpp != shot.channels * 8 ) return {};
		while ( shot.size.x > ICON_WIDTH ) shot = uf::image::halve( shot );
		if ( shot.channels == 4 ) for ( size_t i = 3; i < shot.pixels.size(); i += 4 ) shot.pixels[i] = 255; // (what the scene's target leaves clear is not see-through)
		uf::stl::vector<uint8_t> png;
		uf::image::save( shot, png, false, "png" );
		return png;
	}

	// the records of the scene's entities, by persistent ID: each one that differs from how it was placed, an instance's nodes the game removed, and
	// the placed entities it removed; what each spawn is made from and under, with its record; not the player's
	struct Gathered {
		uf::stl::vector<uf::record::Entry> entries;
		uf::stl::vector<uf::description::Spawn> spawns;
		size_t unsaid = 0;
		uf::stl::map<uf::stl::string, uf::stl::vector<uf::stl::string>> reasons;
	};
	void gather( uf::Scene& scene, Gathered& out ) {
		auto* regions = ::regionsOf( scene );
		uf::stl::unordered_set<uf::stl::string> seen;
		uf::stl::unordered_set<const uf::Entity*> unmakeable; // spawns a load cannot make again
		const auto take = [&]( const uf::stl::string& id, const uf::stl::string& name, uf::record::Capture&& capture ) {
			if ( capture.kind == uf::record::Kind::COMPLEX ) { ++out.unsaid; out.reasons[capture.why].emplace_back( name ); return; }
			if ( capture.kind == uf::record::Kind::PRISTINE ) return;
			out.entries.emplace_back( uf::record::Entry{ id, name, std::move( capture.bytes ) } );
		};
		const auto underUnmakeable = [&]( const uf::Entity& entity ) {
			if ( unmakeable.empty() ) return false;
			for ( const uf::Entity* at = entity.hasParent() ? &entity.getParent() : nullptr; at; at = at->hasParent() ? &at->getParent() : nullptr ) if ( unmakeable.count( at ) ) return true;
			return false;
		};
		uf::stl::vector<uf::Object*> roots;
		scene.process( [&]( uf::Entity* each ) {
			auto& entity = each->as<uf::Object>();
			const bool instance = uf::graph::instanceOf( std::as_const( entity ) ) != NULL;
			// the scene: what of its tables changed (its behaviors hold what a record cannot)
			if ( (uf::Entity*) &entity == (uf::Entity*) &scene ) {
				if ( instance ) roots.emplace_back( &entity );
				if ( auto id = uf::description::idOf( entity ); !id.empty() && seen.insert( id ).second ) take( id, entity.getName(), uf::record::captureRoot( entity ) );
				return;
			}
			if ( uf::record::ofPlayer( entity ) || underUnmakeable( entity ) ) return;
			// a spawn: what it is made from and under; under one with no ID, left out with all under it
			const auto* origin = uf::description::originOf( entity );
			uf::description::Spawn spawn;
			const bool spawned = origin && origin->spawn;
			if ( spawned && !uf::description::spawnOf( entity, spawn ) ) { unmakeable.insert( &entity ); ++out.unsaid; out.reasons["spawned under an entity with no persistent ID"].emplace_back( entity.getName() ); return; }
			uf::Object* root = NULL;
			const bool node = uf::graph::nodeOf( entity, &root ) != NULL;
			if ( instance ) roots.emplace_back( &entity );
			if ( node && root == regions ) return; // the regions say their root's nodes, those away too
			auto id = uf::description::idOf( entity );
			if ( id.empty() || !seen.insert( id ).second ) return;
			// its record as the game spawned it: where it is always said, what is not said left out
			if ( spawned ) {
				out.spawns.emplace_back( std::move( spawn ) );
				take( id, entity.getName(), uf::record::captureSpawned( entity ) );
				return;
			}
			auto capture = uf::record::capture( entity, ::placedAt( entity ) );
			// a whole file's instance that holds more: what of its tables changed, the rest unsaid
			if ( capture.kind == uf::record::Kind::COMPLEX && instance && !node ) { ++out.unsaid; out.reasons[capture.why].emplace_back( entity.getName() ); capture = uf::record::captureRoot( entity ); }
			take( id, entity.getName(), std::move( capture ) );
		} );
		// what the game removed of each instance, and the regions' nodes as they hold them
		for ( auto* root : roots ) {
			const auto& model = uf::graph::modelOf( *root );
			for ( int32_t node = 0, count = (int32_t) model.nodes.size(); node < count; ++node ) {
				const bool gone = uf::graph::gone( *root, node );
				if ( !gone && root != regions ) continue;
				const auto id = uf::description::idOf( *root, node );
				if ( id.empty() || !seen.insert( id ).second ) continue;
				if ( gone ) out.entries.emplace_back( uf::record::Entry{ id, uf::graph::nameOf( model, node ), uf::record::gone() } );
				else take( id, uf::graph::nameOf( model, node ), ext::WorldRegionBehavior::recordOf( scene, node ) );
			}
		}
		// placed entities the game removed
		for ( const auto& id : uf::record::goneOf( scene ) ) if ( seen.insert( id ).second ) out.entries.emplace_back( uf::record::Entry{ id, "", uf::record::gone() } );
	}

	// the scene's entities by persistent ID now: those a record is given to (not the player's), the roots of instances, and every ID, the player's too
	struct Present {
		uf::stl::unordered_map<uf::stl::string, uf::Object*> byId, roots;
		uf::stl::unordered_set<uf::stl::string> ids;
	};
	Present presentIn( uf::Scene& scene ) {
		Present present;
		scene.process( [&]( uf::Entity* each ) {
			auto& entity = each->as<uf::Object>();
			auto id = uf::description::idOf( entity );
			if ( id.empty() ) return;
			present.ids.insert( id );
			if ( uf::record::ofPlayer( entity ) ) return;
			if ( uf::graph::instanceOf( std::as_const( entity ) ) ) present.roots.emplace( id, &entity );
			present.byId.emplace( std::move( id ), &entity );
		} );
		return present;
	}
	// its assets in: a model, which a body is fitted to as it comes in, would undo a pose given before it
	bool loaded( uf::Object& entity ) {
		if ( !entity.hasComponent<uf::ObjectBehavior::Metadata>() ) return true;
		const auto& load = entity.getComponent<uf::ObjectBehavior::Metadata>().system.load;
		return load.progress >= load.total;
	}
	// whether what a record refers to is in
	bool referred( const uf::stl::vector<uint8_t>& bytes, const Present& present ) {
		for ( const auto& id : uf::record::referencesOf( bytes ) ) if ( !present.ids.count( id ) ) return false;
		return true;
	}

	// the save's spawns made again with their IDs, each once what it is under is in (the scene, a placed entity, another spawn)
	void respawn( uf::Scene& scene, Pending& p ) {
		uf::stl::unordered_map<uf::stl::string, uf::Object*> byId;
		scene.process( [&]( uf::Entity* each ) { if ( auto id = uf::description::idOf( *each ); !id.empty() ) byId.emplace( std::move( id ), &each->as<uf::Object>() ); } );
		for ( bool made = true; made && !p.spawns.empty(); ) {
			made = false;
			std::erase_if( p.spawns, [&]( const uf::description::Spawn& spawn ) {
				const auto parent = byId.find( spawn.parent );
				if ( parent == byId.end() ) return false;
				auto* entity = uf::description::respawn( *parent->second, spawn );
				if ( !entity ) {
					UF_MSG_WARNING( "Save: spawn r{} was not made again: what it was made from ({}) is not there", spawn.id, spawn.source.empty() ? uf::stl::string( "its description" ) : spawn.source );
					++p.unmade;
					return true;
				}
				if ( auto id = uf::description::idOf( *entity ); !id.empty() ) byId.emplace( std::move( id ), entity );
				++p.made;
				made = true;
				return true;
			} );
		}
	}

	// the records whose entities are in, each given once its scripts have run and what it refers to is in; a node away with its region kept by the
	// regions for its return
	void give( uf::Scene& scene, Pending& p, double now, const Present& present ) {
		const auto& byId = present.byId;
		const auto& roots = present.roots;
		auto* regions = ::regionsOf( scene );
		std::erase_if( p.entries, [&]( const uf::record::Entry& entry ) {
			const bool gone = uf::record::isGone( entry.bytes );
			uf::Object* root = NULL;
			int32_t node = -1;
			if ( const auto found = byId.find( entry.id ); found != byId.end() ) {
				auto& entity = *found->second;
				if ( uf::graph::nodeOf( entity, &root ) && root ) node = uf::graph::nodeIn( *root, entity );
				if ( !gone ) {
					const double since = p.found.emplace( entity.getUid(), now ).first->second;
					if ( !uf::record::ready( entity ) && now - since <= ::SCRIPTS_GRACE ) return false;
					if ( !::loaded( entity ) && now - since <= ::LOADS_GRACE ) return false;
					if ( !::referred( entry.bytes, present ) && now - since <= ::REFERENCES_GRACE ) return false;
					uf::record::apply( entity, entry.bytes );
					uf::record::settle( entity, entry.bytes );
					++p.given;
					return true;
				}
				// a placed one removed by the game: stays removed
				if ( node < 0 ) {
					entity.queueDeletion();
					uf::record::mark( scene, entry.id );
					++p.given;
					return true;
				}
			} else {
				// a node with no entity in: by its root's ID
				const auto [ scope, key ] = uf::description::split( entry.id );
				const auto at = key.empty() ? roots.end() : roots.find( scope );
				if ( at == roots.end() ) return false;
				root = at->second;
				node = uf::graph::nodeOf( uf::graph::modelOf( *root ), key );
				if ( node < 0 ) return false;
				if ( !gone ) {
					if ( root == regions && ext::WorldRegionBehavior::keep( scene, node, entry.bytes ) ) { ++p.kept; return true; }
					return false;
				}
			}
			// a node removed by the game: despawned, never respawned
			if ( uf::graph::entityOf( *root, node ) ) uf::graph::despawn( *root, node );
			if ( auto* instance = uf::graph::instanceOf( *root ) ) instance->gone.insert( uf::graph::keyOf( uf::graph::modelOf( *root ), node ) );
			++p.given;
			return true;
		} );
	}
}

pod::SaveReport uf::save::write( const uf::stl::string& wanted ) {
	pod::SaveReport report;
	if ( uf::scene::scenes.empty() ) { report.why = "there is no scene"; return report; }
	auto& scene = uf::scene::getCurrentScene();
	const auto& loaded = scene.getComponent<uf::SceneBehavior::Metadata>();
	if ( loaded.name.empty() ) { report.why = "the scene has no name to be loaded again by"; return report; }
	if ( ::pending.active ) { report.why = "a save is still being given to the scene"; return report; }

	const uint64_t now = (uint64_t) std::time( nullptr );
	pod::Save save;
	save.name = ::nameOf( scene, loaded );
	save.scene = loaded.name;
	save.map = loaded.map;
	save.time = now;
	save.date = ::dateOf( now );
	save.file = "user://saves/" + ::fileNameOf( wanted.empty() ? FMT_FORMAT( "{}-{:%Y%m%d-%H%M%S}", save.name, ::fmt::localtime( (std::time_t) now ) ) : wanted ) + ".pack";

	::Gathered gathered;
	::gather( scene, gathered );
	report.records = gathered.entries.size();
	report.spawned = gathered.spawns.size();
	report.unsaid = gathered.unsaid;
	report.reasons = gathered.reasons;

	uf::pack::Manifest manifest;
	manifest.name = save.name;
	manifest.scene = save.scene;
	manifest.map = save.map;
	manifest.time = save.time;
	uf::pack::Writer writer;
	writer.add( "records", uf::record::archive( ::scopeOf( save.scene, save.map ), gathered.entries ) );
	if ( !gathered.spawns.empty() ) writer.add( "spawned", ::bytesOf( gathered.spawns ) );
	// the player: where it is, its look, what its behaviors say
	if ( auto& player = scene.getPlayer(); (uf::Entity*) &player != (uf::Entity*) &scene ) {
		auto capture = uf::record::captureSpawned( player.as<uf::Object>() );
		if ( capture.kind == uf::record::Kind::DIRTY ) writer.add( "player", capture.bytes );
	}
	if ( const auto icon = ::iconOf(); !icon.empty() ) {
		manifest.icon = "icon.png";
		writer.add( manifest.icon, icon );
		save.icon = save.file + "/" + manifest.icon;
	}
	writer.add( "pack.json", uf::pack::bytesOf( manifest ), uf::pack::Format::NATIVE );
	uf::io::mkdir( "user://saves/" );
	if ( !writer.write( save.file ) ) { report.why = "it could not be written to " + save.file; return report; }
	report.save = std::move( save );
	return report;
}

uf::stl::string uf::save::load( const uf::stl::string& name ) {
	auto file = name.find( "://" ) == uf::stl::string::npos ? "user://saves/" + name : name;
	if ( !file.ends_with( ".pack" ) ) file += ".pack";
	if ( !uf::vfs::exists( file ) ) return "there is no save at " + file;
	uf::pack::Manifest manifest;
	if ( !uf::pack::manifestOf( file, manifest ) || manifest.scene.empty() ) return file + " is not a save";
	uf::pack::Reader reader;
	if ( !reader.open( file ) ) return file + ": " + reader.why;
	uf::stl::vector<uint8_t> records, player;
	const auto* entry = reader.find( "records" );
	if ( !entry || !reader.read( *entry, records ) ) return file + " has no records";
	if ( const auto* own = reader.find( "player" ) ) reader.read( *own, player );
	uf::stl::vector<uf::record::Entry> entries;
	uf::stl::string why;
	if ( !uf::record::unarchive( records, ::scopeOf( manifest.scene, manifest.map ), entries, &why ) ) return file + " is not usable: " + why;
	uf::stl::vector<uf::description::Spawn> spawns;
	if ( const auto* made = reader.find( "spawned" ) ) {
		uf::stl::vector<uint8_t> bytes;
		if ( !reader.read( *made, bytes ) || !::spawnsOf( bytes, spawns ) ) return file + " is not usable: its spawned entities cannot be read";
	}

	::pending = {};
	::pending.active = true;
	::pending.file = file;
	::pending.scene = manifest.scene;
	::pending.map = manifest.map;
	::pending.from = uf::scene::scenes.empty() ? 0 : uf::scene::getCurrentScene().getUid();
	::pending.spawns = std::move( spawns );
	::pending.entries = std::move( entries );
	::pending.player = std::move( player );
	pod::payloads::sceneLoad load;
	load.scene = manifest.scene;
	load.map = manifest.map;
	uf::hooks.call( "game:Scene.Load", load );
	return "";
}

uf::stl::vector<pod::Save> uf::save::list() {
	uf::stl::vector<pod::Save> saves;
	for ( const auto& listed : uf::vfs::list( "user://saves/", ".pack" ) ) {
		const auto file = "user://saves/" + uf::io::filename( listed );
		if ( std::any_of( saves.begin(), saves.end(), [&]( const pod::Save& s ) { return s.file == file; } ) ) continue;
		uf::pack::Manifest manifest;
		if ( !uf::pack::manifestOf( file, manifest ) || manifest.scene.empty() ) continue;
		pod::Save save;
		save.file = file;
		save.name = manifest.name;
		save.scene = manifest.scene;
		save.map = manifest.map;
		save.icon = manifest.icon.empty() ? "" : file + "/" + manifest.icon;
		save.time = manifest.time;
		save.date = ::dateOf( manifest.time );
		saves.emplace_back( std::move( save ) );
	}
	std::stable_sort( saves.begin(), saves.end(), []( const pod::Save& a, const pod::Save& b ) { return a.time != b.time ? a.time > b.time : a.file > b.file; } );
	return saves;
}

uf::stl::string uf::save::status() {
	if ( !::pending.active ) return ::last.empty() ? "no save loaded" : ::last;
	return FMT_FORMAT( "{}: {} spawned to make, {} made, {} records to give, {} given, {} kept for entities away{}", ::pending.file, ::pending.spawns.size(), ::pending.made, ::pending.entries.size(), ::pending.given, ::pending.kept, ::pending.player.empty() ? "" : ", the player's to give" );
}

void uf::save::tick() {
	auto& p = ::pending;
	if ( !p.active || uf::scene::scenes.empty() ) return;
	auto& scene = uf::scene::getCurrentScene();
	if ( scene.getUid() == p.from ) return; // not in yet
	const auto& loaded = scene.getComponent<uf::SceneBehavior::Metadata>();
	if ( loaded.name != p.scene || loaded.map != p.map ) {
		::last = FMT_FORMAT( "{} was not given: {} {} was loaded in its place", p.file, loaded.name, loaded.map );
		UF_MSG_WARNING( "Save: {}", ::last );
		p = {};
		return;
	}
	const double now = uf::time::current;
	if ( p.started < 0 ) {
		p.started = now;
		// the scene's runtime IDs counted from above the save's spawns, before a script spawns another
		auto& spawns = scene.getComponent<uf::description::Spawns>();
		for ( const auto& spawn : p.spawns ) spawns.highest = std::max( spawns.highest, spawn.id );
	}
	if ( now - p.checked < 0.25 ) return;
	p.checked = now;
	// the spawns made again first: the records are given to them as to any
	if ( !p.spawns.empty() ) ::respawn( scene, p );
	const auto present = ::presentIn( scene );
	// the player's once it spawns, its scripts have run and what it refers to is in
	auto& player = scene.getPlayer();
	if ( (uf::Entity*) &player != (uf::Entity*) &scene ) {
		if ( p.spawned < 0 ) p.spawned = now;
		auto& object = player.as<uf::Object>();
		const bool ready = uf::record::ready( object ) || now - p.spawned > ::SCRIPTS_GRACE;
		const bool loaded = ::loaded( object ) || now - p.spawned > ::LOADS_GRACE;
		const bool referred = ::referred( p.player, present ) || now - p.spawned > ::REFERENCES_GRACE;
		if ( !p.player.empty() && ready && loaded && referred ) {
			uf::record::apply( object, p.player );
			uf::record::settle( object, p.player );
			p.player.clear();
			p.playerGiven = true;
		}
	}
	if ( !p.entries.empty() ) ::give( scene, p, now, present );
	// all made and given, or what is left has had the time the scene takes to come in (its delayed files, its instances' models): none of it is there
	const bool settled = p.spawned >= 0 ? now - p.spawned > 15.0 : now - p.started > 30.0;
	if ( !( p.entries.empty() && p.player.empty() && p.spawns.empty() ) && !settled ) return;
	::last = FMT_FORMAT( "{}: {} spawned made again{}, {} records given, {} kept for entities away, {} with no entity{}", p.file, p.made, ( p.unmade + p.spawns.size() ) > 0 ? FMT_FORMAT( " ({} not)", p.unmade + p.spawns.size() ) : uf::stl::string(), p.given, p.kept, p.entries.size(), p.playerGiven ? ", the player's given" : p.player.empty() ? "" : ", the player's not (no player)" );
	if ( p.entries.empty() && p.player.empty() && p.spawns.empty() && !p.unmade ) { UF_MSG_INFO( "Save: {}", ::last ); }
	else { UF_MSG_WARNING( "Save: {}{}", ::last, p.entries.empty() ? uf::stl::string() : ", the first " + p.entries.front().id ); }
	p = {};
}

namespace {
	uf::stl::string command( const uf::stl::vector<uf::stl::string>& arguments ) {
		const uf::stl::string verb = arguments.empty() ? "" : arguments[0];
		if ( verb == "load" ) {
			if ( arguments.size() < 2 ) return "usage: save load <name|file>";
			const auto why = uf::save::load( arguments[1] );
			return why.empty() ? "loading " + arguments[1] : "error: " + why;
		}
		if ( verb == "list" ) {
			uf::stl::string out;
			for ( const auto& save : uf::save::list() ) out += FMT_FORMAT( "{}{}  {}  {}{}", out.empty() ? "" : "\n", save.date, save.name, save.file, save.icon.empty() ? "" : " (pictured)" );
			return out.empty() ? "no saves" : out;
		}
		if ( verb == "status" ) return uf::save::status();
		const auto report = uf::save::write( verb );
		if ( report.save.file.empty() ) return "error: " + report.why;
		auto out = FMT_FORMAT( "saved records={} spawned={} not_said={} to {}", report.records, report.spawned, report.unsaid, report.save.file );
		for ( const auto& [ why, names ] : report.reasons ) out += FMT_FORMAT( "\n  {} {}: {}", names.size(), why, uf::string::join( names, ", " ) );
		return out;
	}
	static uf::StaticInitialization saveCommand( []{
		uf::console::registerCommand( "save", "Saved games (user://saves/): `save [name]` the scene as it is (the records it holds, and the entities that hold what a record cannot say, by why), `save load <name|file>`, `save list`, `save status` (what the last load gave)", []( const uf::stl::vector<uf::stl::string>& arguments ) -> uf::stl::string { return ::command( arguments ); } );
	} );
}
